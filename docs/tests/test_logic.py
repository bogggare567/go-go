#!/usr/bin/env python3
"""Host-side tests for logic that doesn't need real hardware.

Two things get checked:

1. crc16_ccitt() / isValidIP() in util.cpp - reimplemented here in Python
   (util.cpp needs the full ESP32 Arduino toolchain to compile, which this
   script deliberately avoids depending on) and cross-checked against the
   actual constants in the source so an algorithm change doesn't silently
   go untested.
2. The "press a key" HID_CODE map in web_html.h vs. the KEY_OPTIONS preset
   list in ble_hid.cpp - every preset the firmware/panel dropdown offers
   must also be reachable by pressing that physical key in a browser, or
   the two pickers would disagree with each other.

Usage: python3 docs/tests/test_logic.py  (run from anywhere)
"""
import json
import os
import re
import sys
from urllib.parse import urlparse

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
failures = []
total_checks = 0


def check(name, cond, detail=""):
    global total_checks
    total_checks += 1
    if cond:
        print(f"  ok   {name}")
    else:
        print(f"  FAIL {name}  {detail}")
        failures.append(name)


# ============================================================================
# 1. crc16_ccitt / isValidIP
# ============================================================================
print("util.cpp logic")

util_src = open(os.path.join(REPO, "util.cpp"), encoding="utf-8").read()

# Guard against silent algorithm drift: if someone changes the poly/init in
# util.cpp without updating this mirror, fail loudly instead of testing the
# wrong algorithm.
check("crc16_ccitt still uses init 0xFFFF, poly 0x1021 (mirrored below)",
      "crc = 0xFFFF" in util_src and "0x1021" in util_src,
      "util.cpp's CRC constants changed - update the Python mirror in this file")


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


check("crc16 of empty input is the init value", crc16_ccitt(b"") == 0xFFFF)
check("crc16 is deterministic", crc16_ccitt(b"GO-GO") == crc16_ccitt(b"GO-GO"))
check("crc16 differs for different inputs", crc16_ccitt(b"GO") != crc16_ccitt(b"PANIC"))
check("crc16 differs for a single flipped bit (catches non-avalanching bugs)",
      crc16_ccitt(bytes([0x01, 0x02, 0x03])) != crc16_ccitt(bytes([0x01, 0x02, 0x02])))
check("crc16 known vector '123456789' == 0x29B1 (standard CRC-16/CCITT-FALSE)",
      crc16_ccitt(b"123456789") == 0x29B1)


check("util.cpp isValidIP delegates to strict gogo::isValidIPv4 (no loose sscanf)",
      "return gogo::isValidIPv4(ip);" in util_src and "sscanf" not in util_src)


def is_valid_ip(ip: str) -> bool:
    # Mirrors gogo::isValidIPv4 in validation.h (native test_native.cpp tests the C++ itself).
    if not ip or len(ip) >= 16:
        return False
    parts = ip.split(".")
    if len(parts) != 4:
        return False
    for p in parts:
        if not (1 <= len(p) <= 3) or not all("0" <= ch <= "9" for ch in p):
            return False
        if len(p) > 1 and p[0] == "0":
            return False
        if int(p) > 255:
            return False
    return True


check("isValidIP accepts a normal address", is_valid_ip("192.168.1.100"))
check("isValidIP accepts edges 0 and 255", is_valid_ip("0.0.0.0") and is_valid_ip("255.255.255.255"))
check("isValidIP rejects an octet > 255", not is_valid_ip("192.168.1.999"))
check("isValidIP rejects too few octets", not is_valid_ip("192.168.1"))
check("isValidIP rejects garbage", not is_valid_ip("not an ip"))
check("isValidIP rejects empty string", not is_valid_ip(""))
check("isValidIP rejects trailing letters (sscanf regression)", not is_valid_ip("192.168.1.1abc"))
check("isValidIP rejects 5th octet", not is_valid_ip("1.2.3.4.5"))
check("isValidIP rejects leading zeros", not is_valid_ip("192.168.001.1"))
check("isValidIP rejects spaces", not is_valid_ip("192.168.1.1 "))

# ============================================================================
# 2. BLE key preset cross-check: ble_hid.cpp KEY_OPTIONS vs web_html.h's
#    browser-side HID_CODE capture map
# ============================================================================
print("\nBLE key preset <-> browser capture map")

ble_src = open(os.path.join(REPO, "ble_hid.cpp"), encoding="utf-8").read()
html_src = open(os.path.join(REPO, "web_html.h"), encoding="utf-8").read()

m = re.search(r"KEY_OPTIONS\[\]\s*=\s*\{(.*?)\};", ble_src, re.S)
check("found KEY_OPTIONS[] in ble_hid.cpp", m is not None)
presets = {}
if m:
    for pm in re.finditer(r"\{(0x[0-9A-Fa-f]+),\s*\"([^\"]+)\"\}", m.group(1)):
        presets[pm.group(2)] = int(pm.group(1), 16)
check(f"parsed {len(presets)} presets from KEY_OPTIONS", len(presets) > 0)

# Build the same code->HID map the browser JS computes, from web_html.h's
# literal table plus its generated letter/digit/F-key loops.
hid_code = {}
m = re.search(r"const HID_CODE=\{(.*?)\};", html_src, re.S)
check("found HID_CODE literal table in web_html.h", m is not None)
if m:
    for entry in re.findall(r"(\w+):(0x[0-9A-Fa-f]+)", m.group(1)):
        hid_code[entry[0]] = int(entry[1], 16)
for i in range(26):
    hid_code[f"Key{chr(65+i)}"] = 0x04 + i
for i in range(1, 10):
    hid_code[f"Digit{i}"] = 0x1E + (i - 1)
hid_code["Digit0"] = 0x27
for i in range(1, 13):
    hid_code[f"F{i}"] = 0x3A + (i - 1)

hid_values = set(hid_code.values())
for name, code in presets.items():
    check(f"preset '{name}' (0x{code:02X}) is reachable via browser key capture",
          code in hid_values, "no KeyboardEvent.code maps to this HID usage in web_html.h")

# ============================================================================
# 3. Version / manifest / web validation & factory reset structural guards
# ============================================================================
print("\nversion, manifest and web validation guards")

cfg_h = open(os.path.join(REPO, "config.h"), encoding="utf-8").read()
web_src = open(os.path.join(REPO, "web_ui.cpp"), encoding="utf-8").read()
modes_src = open(os.path.join(REPO, "modes.cpp"), encoding="utf-8").read()
settings_src = open(os.path.join(REPO, "settings.cpp"), encoding="utf-8").read()

mv = re.search(r'#define\s+GOGO_VERSION\s+"([^"]+)"', cfg_h)
check("config.h defines GOGO_VERSION", mv is not None)
code_ver = mv.group(1) if mv else ""
check("config.h GOGO_VERSION is v16.21-rc1 (candidate)", code_ver == "v16.21-rc1", code_ver)
check("DEBUG_SERIAL is 0 in release config", "#define DEBUG_SERIAL 0" in cfg_h)

vj_path = os.path.join(REPO, "firmware", "version.json")
vj = None
try:
    vj = json.loads(open(vj_path, encoding="utf-8").read())
except Exception as e:
    vj = None
    vj_err = str(e)
check("firmware/version.json is valid JSON (with spaces/newlines)", isinstance(vj, dict))
if isinstance(vj, dict):
    check("version.json keeps stable v16.20 while candidate version differs", vj.get("version") == "v16.20" and vj.get("version") != code_ver,
          f"{vj.get('version')} vs {code_ver}")
    u = urlparse(vj.get("url", "")) if isinstance(vj.get("url"), str) else None
    check("version.json url is https on soundkorb.ru/go-go app path",
          u is not None and u.scheme == "https" and u.hostname == "soundkorb.ru" and u.path == "/firmware/go-go/go-go.bin",
          vj.get("url"))
    check("version.json notes is a non-empty current-release string",
          isinstance(vj.get("notes"), str) and len(vj["notes"]) > 20 and "Cyrillic-capable" not in vj["notes"])
    check("version.json sha256/size present for verified OTA",
          isinstance(vj.get("sha256"), str) and len(vj["sha256"]) == 64 and isinstance(vj.get("size"), int) and vj["size"] > 0)

compact_vj = json.dumps(vj if vj is not None else {}, separators=(",", ":"))
try:
    parsed_compact = json.loads(compact_vj)
    check("compact (no-space) serialization of manifest parses in Python mirror",
          parsed_compact.get("version") == vj.get("version"))
except Exception:
    check("compact (no-space) serialization of manifest parses in Python mirror", False)

check("OTA_MANIFEST_URL points to soundkorb.ru version.json",
      '"https://soundkorb.ru/firmware/go-go/version.json"' in web_src)
check("web_ui.cpp uses shared strict JSON reader (not no-space indexOf pattern)",
      "gogo::jsonGetString(" in web_src and '"\\":\\""' not in web_src)

m_post = re.search(r"static void handleConfigPost\(\)\s*\{(.*?)\n\}\n", web_src, re.S)
check("found handleConfigPost body", m_post is not None)
if m_post:
    body = m_post.group(1)
    first_save = min(
        [i for i in (
            body.find("saveOscConfig()"), body.find("saveKeymap()"),
            body.find("saveWifiCreds()"), body.find("saveControlModeAndOutput("),
            body.find("saveRadioConfig()"), body.find("applyRadioFreq()"),
        ) if i >= 0] or [-1]
    )
    last_err = body.rfind("sendConfigError(")
    check("all validation errors precede every save*/applyRadioFreq mutation (atomic POST)",
          first_save != -1 and last_err != -1 and last_err < first_save)
    check("POST rejects channel index beyond new region grid via gridCountForRegion",
          "gridCountForRegion(newRegion)" in body and "parseLongStrict" in body)
    check("POST validates oscIp with strict gogo::isValidIPv4 and port with isValidPortText",
          "gogo::isValidIPv4(" in body and "gogo::isValidPortText(" in body)

check("factoryReset runs clearAllSettings then restarts",
      "void clearAllSettings()" in modes_src and "clearAllSettings();" in modes_src and "ESP.restart()" in modes_src)
m_clear = re.search(r"void clearAllSettings\(\)\s*\{(.*?)\n\}\n", modes_src, re.S)
if m_clear:
    cb = m_clear.group(1)
    check("clearAllSettings clears osc/system/radio Preferences namespaces",
          all(f'"{ns}"' in cb for ns in ("osc", "system", "radio")) and "prefs.clear()" in cb)
    check("clearAllSettings enables STA before WiFi.disconnect(true, true) and calls wm.resetSettings()",
          cb.find("WiFi.mode(WIFI_STA)") < cb.find("WiFi.disconnect(true, true)") and "wm.resetSettings()" in cb)

check("NVS load clamps mode/out/keycodes and radio region/bw/sf/cr",
      "gogo::isValidMode(value)" in settings_src and "gogo::isValidOutput(gatewayOutputMode)" in settings_src
      and "gogo::isValidKeyCode(goKeyCode)" in settings_src and "radioCfg.region >= regionCount()" in settings_src)

if failures:
    print(f"\nFAIL - {len(failures)} of {total_checks} check(s) failed: {failures}")
    sys.exit(1)
print(f"\nOK - all {total_checks} logic checks passed.")
