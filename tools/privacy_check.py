"""Build-time privacy guard: nothing from the user's MeshCore radio may be sent to CoreScope or any
other internet service. Fails the build if
  1. radio-side code (src/core/companion.*, src/device/ble_radio.*) uses the network layer beyond
     the read-only wifiBusy() flag, or any HTTP/WebSocket client, or
  2. the network layer (src/device/net.cpp) gains an upload-style call (POST/PUT/PATCH/DELETE,
     WebSocket sends) or references the radio.
Runs automatically before every PlatformIO build (extra_scripts) and can be run by hand:
  python3 tools/privacy_check.py
"""
import os, re, sys

PIOENV = ""
try:  # run by hand
    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
except NameError:  # run by PlatformIO (SCons has no __file__)
    Import("env")  # noqa: F821
    ROOT = env.subst("$PROJECT_DIR")  # noqa: F821
    PIOENV = env.subst("$PIOENV")  # noqa: F821

if PIOENV == "crowpanel7_lora" and not os.path.isdir(os.path.join(ROOT, "third_party", "MeshCore", "src")):
    print("The crowpanel7_lora build needs MeshCore: run `git submodule update --init` in the project folder first.")
    sys.exit(1)


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def strip_comments(src):
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


problems = []
radio_files = ["src/core/companion.cpp", "src/core/companion.h", "src/device/ble_radio.cpp", "src/device/ble_radio.h",
               "src/device/lora_radio.cpp", "src/device/lora/target.h"]  # the last two: the crowpanel7_lora build
for rel in radio_files:
    code = strip_comments(read(rel))
    for m in re.finditer(r"net::(\w+)", code):
        if m.group(1) != "wifiBusy":
            problems.append(f"{rel}: radio code calls net::{m.group(1)} (only net::wifiBusy() is allowed)")
    for bad in ["HTTPClient", "WebSocketsClient", "NetworkClient", "WiFiClient", "esp_http_client"]:
        if bad in code:
            problems.append(f"{rel}: radio code uses {bad}")

# crowpanel7_lora: MeshCore's own code runs inside the panel. Its Wi-Fi companion interface and its Wi-Fi OTA
# server must stay switched off, and the MeshCore sources built in must not open network connections.
ini = read("platformio.ini")
lora_env = ini.split("[env:crowpanel7_lora]", 1)[1] if "[env:crowpanel7_lora]" in ini else ""
for flag in ("ENABLE_WIFI_INTERFACE", "ADMIN_PASSWORD", "ENABLE_USB_INTERFACE"):
    if re.search(r"^\s*-D\s*" + flag, lora_env, flags=re.M):
        problems.append(f"platformio.ini [env:crowpanel7_lora]: {flag} must not be set (MeshCore would reach the network or a second app)")
mc = os.path.join(ROOT, "third_party", "MeshCore")
# (without the submodule checked out there is nothing to check; the crowpanel7_lora build itself then stops
# on a missing MeshCore header, with `git submodule update --init` as the fix)
if lora_env and os.path.isdir(os.path.join(mc, "src")):
    built = []
    for sub in ("src", "src/helpers", "src/helpers/radiolib"):
        d = os.path.join(mc, sub)
        built += [os.path.join(sub, f) for f in os.listdir(d) if f.endswith(".cpp")]
    built += ["examples/companion_radio/MyMesh.cpp", "examples/companion_radio/DataStore.cpp"]
    for rel in built:
        with open(os.path.join(mc, rel), encoding="utf-8", errors="replace") as f:
            code = strip_comments(f.read())
        code = re.sub(r"#if(def)?\s+[^\n]*(ENABLE_WIFI_INTERFACE|ADMIN_PASSWORD)[^\n]*\n.*?#(else|endif)", "", code, flags=re.S)
        for bad in ["HTTPClient", "WebSocketsClient", "NetworkClient", "WiFiClient", "WiFiServer", "WiFiUDP", "esp_http_client"]:
            if bad in code:
                problems.append(f"third_party/MeshCore/{rel}: built into the panel but uses {bad}")

net = strip_comments(read("src/device/net.cpp"))
for pat, why in [
    (r"\.(POST|PUT|PATCH)\s*\(", "HTTP upload call"),
    (r"sendRequest\s*\(", "custom HTTP request"),
    (r"\bws\.(sendTXT|sendBIN|sendPing)\s*\(", "WebSocket send"),
    (r"bleradio::|Companion\b|companion\.h|ble_radio\.h", "network layer references the radio"),
]:
    for m in re.finditer(pat, net):
        line = net.count("\n", 0, m.start()) + 1
        problems.append(f"src/device/net.cpp:~{line}: {why} ({m.group(0).strip()})")

# Radio-only mode: CoreScope must be refused where every request to it starts (REST and live feed),
# so a radio-only panel can never contact it whatever else changes.
for fn in ("getJson", "startWs"):
    m = re.search(r"static\s+[\w:<>&\*\s]+\b" + fn + r"\s*\([^)]*\)\s*\{", net)
    head = net[m.end(): m.end() + 200] if m else ""
    if "coreScopeOff()" not in head:
        problems.append(f"src/device/net.cpp: {fn}() must refuse CoreScope first thing when it is switched off (radio only)")

if problems:
    print("PRIVACY CHECK FAILED - radio data must never reach the internet:")
    for p in problems:
        print("  - " + p)
    sys.exit(1)
print("privacy check: OK (radio code has no network path; CoreScope access is read-only and off in radio-only mode)")

