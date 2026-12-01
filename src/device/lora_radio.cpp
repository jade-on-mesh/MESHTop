// crowpanel7_lora build: the panel IS the MeshCore radio. MeshCore's own companion radio code
// (third_party/MeshCore, examples/companion_radio) drives the SX1262 in the wireless module slot on its
// own task, and talks the companion protocol to MESHtop through two in-memory queues instead of
// Bluetooth. This file implements the same interface as ble_radio.cpp (namespace bleradio, ble_radio.h),
// so main.cpp, core/companion.cpp and the UI work unchanged; platformio.ini builds one or the other.
//
// Hardware: the CrowPanel Advance 7" wireless module slot shares its SPI pins with the microSD card.
// The switches on the back must be on WM (S1 = 0, S0 = 1), and the memory card can't be used.
#ifdef MESHTOP_INTERNAL_RADIO  // only in the crowpanel7_lora build
#include "ble_radio.h"

#include <Arduino.h>
#include <Mesh.h>
#include <SPI.h>
#include <SPIFFS.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <new>

#include "MyMesh.h"  // third_party/MeshCore/examples/companion_radio
#include "lora/target.h"

// ---------------------------------------------------------------- MeshCore's globals (see lora/target.h)
CrowPanelLoraBoard board;
static SPIClass loraSpi(HSPI);
static CustomSX1262 lora = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, loraSpi);
WRAPPER_CLASS radio_driver(lora, board);
ESP32RTCClock rtc_clock;
SensorManager sensors;

static DataStore mc_store(SPIFFS, rtc_clock);
static StdRNG fast_rng;
static SimpleMeshTables tables;
// MeshCore's companion object holds every contact, channel and queued message: about 120 KB. As a plain
// global it would sit in the ESP32-S3's internal RAM, which Wi-Fi, TLS and the display can't spare (the panel
// ran out and restarted), so it's made in external RAM when the radio task starts. MeshCore declares an
// `extern MyMesh the_mesh`, but none of the code built into the panel uses it.
static MyMesh *mcMesh = nullptr;

bool radio_init() {
  // rtc_clock.begin() resets the system clock to a fixed seed after a cold boot. MESHtop sets the clock from
  // the internet, so only seed it if nothing has set it yet.
  time_t now;
  time(&now);
  if (now < 1735689600) rtc_clock.begin();  // before 2025-01-01: not set
  loraSpi.begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI, P_LORA_NSS);
  return lora.std_init(&loraSpi);
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(lora);
  return mesh::LocalIdentity(&rng);
}

namespace bleradio {

static QueueHandle_t evQ, wrQ;
static std::atomic<bool> appOn{false};  // MESHtop's "radio on" switch = the app being connected
static std::atomic<uint32_t> dropped{0};
// Power saver: a 22 dBm LoRa burst draws over 100 mA. While on, transmit at most POWER_SAVE_DBM; the radio's own
// setting is untouched and comes back when the saver goes off.
static constexpr int POWER_SAVE_DBM = 17;
static std::atomic<bool> psWant{false};
void setPowerSave(bool on) { psWant = on; }

static void post(Event *e) {
  if (xQueueSend(evQ, &e, pdMS_TO_TICKS(20)) != pdTRUE) {
    delete e;
    dropped++;
  }
}
static void status(st::RadioState s, const std::string &t) {
  Event *e = new Event();
  e->type = BE_STATUS;
  e->state = s;
  e->text = t;
  post(e);
}

// MeshCore's side of the link: frames it sends become BE_FRAME events, frames MESHtop writes come back
// through checkRecvFrame. Runs on the radio task only.
class Loopback : public BaseSerialInterface {
  bool enabled_ = false;

 public:
  void enable() override { enabled_ = true; }
  void disable() override { enabled_ = false; }
  bool isEnabled() const override { return enabled_; }
  bool isConnected() const override { return enabled_ && appOn; }
  bool isWriteBusy() const override { return uxQueueSpacesAvailable(evQ) < 8; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    if (!isConnected() || len == 0 || len > MAX_FRAME_SIZE) return 0;
    Event *e = new Event();
    e->type = BE_FRAME;
    e->data.assign(src, src + len);
    post(e);
    return len;
  }
  size_t checkRecvFrame(uint8_t dest[]) override {
    std::vector<uint8_t> *f;
    if (xQueueReceive(wrQ, &f, 0) != pdTRUE) return 0;
    size_t n = std::min<size_t>(f->size(), MAX_FRAME_SIZE);
    memcpy(dest, f->data(), n);
    delete f;
    return n;
  }
};
static Loopback loopback;

static void task(void *) {
  status(st::R_CONNECTING, "Starting the built-in radio...");
  board.begin();
  if (!radio_init()) {
    status(st::R_ERROR,
           "No LoRa module found. Fit the SX1262 module with its antenna, set the switches on the back to WM "
           "(S1 = 0, S0 = 1), and restart.");
    Serial.println("[lora] SX1262 init failed");
    vTaskDelete(nullptr);
    return;
  }
  void *mem = heap_caps_malloc(sizeof(MyMesh), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) {
    status(st::R_ERROR, "Not enough memory for the built-in radio. Restart the panel.");
    vTaskDelete(nullptr);
    return;
  }
  mcMesh = new (mem) MyMesh(radio_driver, fast_rng, rtc_clock, tables, mc_store);
  MyMesh &the_mesh = *mcMesh;
  fast_rng.begin(radio_driver.getRngSeed());
  if (!SPIFFS.begin(true, "/spiffs", 10, "spiffs")) Serial.println("[lora] SPIFFS mount failed");
  mc_store.begin();
  the_mesh.begin();
  the_mesh.setBLEPin(0);
  loopback.enable();
  the_mesh.startInterface(loopback);
  Serial.printf("[lora] MeshCore %s up, %.3f MHz; internal RAM free %u, stack left %u\n", FIRMWARE_VERSION,
                (double)the_mesh.getNodePrefs()->freq, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)uxTaskGetStackHighWaterMark(nullptr));

  bool wasOn = false;
  int psApplied = -1;
  for (;;) {
    {
      int want = psWant ? 1 : 0;
      int pref = the_mesh.getNodePrefs()->tx_power_dbm;
      static int lastPref = -100;
      if (want != psApplied || (want && pref != lastPref)) {
        radio_driver.setTxPower(want ? std::min(pref, POWER_SAVE_DBM) : pref);
        psApplied = want;
        lastPref = pref;
        Serial.printf("[lora] transmit power %d dBm%s\n", want ? std::min(pref, POWER_SAVE_DBM) : pref, want ? " (power saver)" : "");
      }
    }
    bool on = appOn;
    if (on != wasOn) {
      wasOn = on;
      Event *e = new Event();
      if (on) {
        std::vector<uint8_t> *stale;
        while (xQueueReceive(wrQ, &stale, 0) == pdTRUE) delete stale;
        e->type = BE_CONNECTED;
        e->text = the_mesh.getNodePrefs()->node_name;
      } else {
        e->type = BE_DISCONNECTED;
        e->text = "radio switched off";
      }
      post(e);
    }
    the_mesh.loop();
    rtc_clock.tick();
    // Idle, look in every 10 ms: received packets wait in the SX1262 (its DIO1 interrupt sets a flag), so
    // nothing is lost. Waking 500 times a second, the loop's reads of MeshCore's state in PSRAM competed with
    // the display, which draws from PSRAM too, and slowed screen redraws.
    vTaskDelay(pdMS_TO_TICKS(the_mesh.hasPendingWork() ? 1 : 10));
  }
}

bool poll(Event *&e) { return evQ && xQueueReceive(evQ, &e, 0) == pdTRUE; }
uint32_t droppedFrames() { return dropped; }
void write(const std::vector<uint8_t> &f) {
  if (!wrQ || !appOn) return;
  auto *v = new std::vector<uint8_t>(f);
  if (xQueueSend(wrQ, &v, 0) != pdTRUE) delete v;
}
// No Bluetooth here: the PIN and name filter don't apply. "Off" only disconnects MESHtop from the radio;
// MeshCore keeps running and holds messages for when it is switched back on, like a companion whose
// app has gone away.
void configure(bool on, uint32_t, const std::string &) { appOn = on; }
void forget() {}  // nothing is paired

void start() {
  evQ = xQueueCreate(256, sizeof(Event *));
  wrQ = xQueueCreate(32, sizeof(std::vector<uint8_t> *));
  // Core 0, beside Wi-Fi; the UI and LVGL run on core 1.
  xTaskCreatePinnedToCore(task, "lora", 16384, nullptr, 2, nullptr, 0);
}

}  // namespace bleradio

#endif  // MESHTOP_INTERNAL_RADIO
