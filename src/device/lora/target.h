// crowpanel7_lora build: what MeshCore's companion radio code expects from a "variant" (<target.h>), for the
// SX1262 module in the CrowPanel Advance 7" wireless module slot. Only lora_radio.cpp and the MeshCore
// sources include this; the rest of MESHtop never sees these globals (MESHtop has its own `board` and
// `store` namespaces, which is why MeshCore's data store is called mc_store here).
#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/ESP32Board.h>
#include <helpers/SensorManager.h>
#include <helpers/radiolib/CustomSX1262Wrapper.h>
#include <helpers/radiolib/RadioLibWrappers.h>

class CrowPanelLoraBoard : public ESP32Board {
 public:
  // ESP32Board::begin() would start Wire on the panel's I2C bus, which LovyanGFX's touch driver already
  // owns, so it is deliberately not called.
  void begin() { startup_reason = BD_STARTUP_NORMAL; }
  const char *getManufacturerName() const override { return "MESHtop CrowPanel 7"; }
  uint16_t getBattMilliVolts() override { return 0; }  // USB powered, no battery sense
};

extern CrowPanelLoraBoard board;
extern WRAPPER_CLASS radio_driver;
extern ESP32RTCClock rtc_clock;
extern SensorManager sensors;

bool radio_init();
mesh::LocalIdentity radio_new_identity();
