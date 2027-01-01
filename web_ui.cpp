// GO-GO — web configuration UI (see web_ui.h).
#include "gogo.h"
#include <WebServer.h>
#include <Update.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <strings.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include "web_html.h"
#include "web_font.h"

static WebServer server(80);
static DNSServer dns;   // captive portal: every AP lookup resolves to us (Web Setup panel AP)
static bool serverStarted = false;
static bool apRaised = false;
static bool webPausedBle = false;

// Online update manifest: our own HTTPS host first (fast and reachable from
// RU venue networks), GitHub raw as fallback. Binary URL inside the manifest
// must pass gogo::isAllowedOtaUrl() and match sha256 + exact size.
static const char* OTA_MANIFEST_URL =
  "https://soundkorb.ru/firmware/go-go/version.json";
static const char* OTA_MANIFEST_URL_FALLBACK =
  "https://raw.githubusercontent.com/bogggare567/go-go/main/firmware/version.json";

static String otaPendingUrl;
static String otaPendingSha;
static unsigned long otaPendingSize = 0;
static char s_manifestLatestVer[32] = {0};
static bool otaBusy = false;

static bool httpGetTextLimited(const char* url, String& out, int maxBytes) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(7000);
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != 200) { http.end(); return false; }
  int len = http.getSize();
  if (len > maxBytes) { http.end(); return false; }
  WiFiClient* stream = http.getStreamPtr();
  stream->setTimeout(5000);
  out = "";
  out.reserve(1024);
  uint8_t buf[512];
  unsigned long lastRead = millis();
  while (out.length() < (unsigned int)maxBytes) {
    int avail = stream->available();
    if (avail <= 0) {
      if (!http.connected() && !stream->connected()) break;
      if (millis() - lastRead > 10000UL) break;
      delay(10);
      continue;
    }
    int want = maxBytes - (int)out.length();
    int n = stream->readBytes(buf, (size_t)min((int)sizeof(buf), min(avail, want)));
    if (n <= 0) continue;
    for (int i = 0; i < n; ++i) out += (char)buf[i];
    lastRead = millis();
  }
  http.end();
  return out.length() > 0 && (int)out.length() < maxBytes;
}

bool webApActive() { return apRaised; }

String webApPass() { return String("password123"); }

String webUrl() {
  if (apRaised) return "http://192.168.4.1";
  if (WiFi.status() == WL_CONNECTED) return "http://" + WiFi.localIP().toString();
  return "";
}

// ---------------------------------------------------------------------------
// JSON helpers (tiny hand-rolled builder; no external dependencies)
// ---------------------------------------------------------------------------
static String jsonEscape(const char* s) {
  String out;
  for (const char* p = s; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '"' || c == '\\') { out += '\\'; out += (char)c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) {
      char buf[7];
      snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else {
      out += (char)c;
    }
  }
  return out;
}

static void handleStatus() {
  bool wifi = WiFi.status() == WL_CONNECTED;
  String peer = lastPeerId ? shortIdString(lastPeerId) : "";
  String j = "{";
  j += "\"name\":\"" + getUniqueName() + "\",";
  j += "\"ver\":\"" GOGO_VERSION "\",";
  j += "\"modeName\":\"" + String(modeLabel(controlMode)) + "\",";
  j += "\"mode\":" + String((int)controlMode) + ",";
  j += "\"out\":" + String((int)gatewayOutputMode) + ",";
  j += "\"osc\":\"" + jsonEscape(config.osc_ip) + ":" + String(config.osc_port) + "\",";
  j += "\"link\":" + String(loraPeerFound() ? "true" : "false") + ",";
  j += "\"region\":\"" + String(currentRegion().name) + "\",";
  j += "\"freq\":" + String(radioCfg.freq, 3) + ",";
  j += "\"auto\":" + String(freqAuto ? "true" : "false") + ",";
  j += "\"peer\":\"" + peer + "\",";
  j += "\"rssi\":" + String(lastPeerRssi) + ",";
  j += "\"snr\":" + String(lastPeerSnr, 1) + ",";
  j += "\"batt\":" + String(batteryPresent ? batteryPercent : -1) + ",";
  j += "\"ble\":" + String(bleConnected ? "true" : "false") + ",";
  j += "\"wifi\":" + String(wifi ? "true" : "false") + ",";
  j += "\"ip\":\"" + (wifi ? WiFi.localIP().toString() : String("")) + "\",";
  j += "\"goKey\":\"" + String(keyName(goKeyCode)) + "\",";
  j += "\"panicKey\":\"" + String(keyName(panicKeyCode)) + "\",";
  j += "\"tx\":" + String(txPacketCount) + ",";
  j += "\"rx\":" + String(rxPacketCount) + ",";
  j += "\"id\":\"" + shortIdString(deviceId) + "\"}";
  server.send(200, "application/json", j);
}

static void handleConfigGet() {
  String j = "{";
  j += "\"mode\":" + String((int)controlMode) + ",";
  j += "\"out\":" + String((int)gatewayOutputMode) + ",";
  j += "\"region\":" + String((int)radioCfg.region) + ",";
  j += "\"freqAuto\":" + String(freqAuto ? "true" : "false") + ",";
  j += "\"chan\":" + String((int)radioCfg.chan) + ",";
  j += "\"oscIp\":\"" + jsonEscape(config.osc_ip) + "\",";
  j += "\"oscPort\":" + String(config.osc_port) + ",";
  j += "\"go\":\"" + jsonEscape(config.osc_address) + "\",";
  j += "\"panic\":\"" + jsonEscape(config.panic_address) + "\",";
  j += "\"goKey\":" + String((int)goKeyCode) + ",";
  j += "\"panicKey\":" + String((int)panicKeyCode) + ",";
  j += "\"ssid\":\"" + jsonEscape(wifiSsid) + "\",";
  j += "\"regions\":[";
  for (uint8_t i = 0; i < regionCount(); i++) {
    if (i) j += ",";
    j += "\"" + String(regionPlan(i).name) + "\"";
  }
  j += "],\"channels\":[";
  for (uint8_t i = 0; i < gridCount(); i++) {
    if (i) j += ",";
    j += String(gridFreq(i), 4);
  }
  // Per-region grids so picking a new region in the panel lists its real channels.
  j += "],\"grids\":[";
  for (uint8_t r = 0; r < regionCount(); r++) {
    if (r) j += ",";
    j += "[";
    uint8_t n = gridCountForRegion(r);
    for (uint8_t i = 0; i < n; i++) {
      if (i) j += ",";
      j += String(gridFreqForRegion(r, i), 4);
    }
    j += "]";
  }
  j += "],\"keys\":[";
  for (int i = 0; i < keyOptionCount(); i++) {
    if (i) j += ",";
    uint8_t c = keyOptionCode(i);
    j += "{\"c\":" + String((int)c) + ",\"n\":\"" + String(keyName(c)) + "\"}";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

static void sendConfigError(const char* field) {
  String j = String("{\"err\":\"") + jsonEscape(field) + "\"}";
  server.send(400, "application/json", j);
}

static void handleConfigPost() {
  static_assert(MODE_OSC_WIFI == 0 && MODE_LORA_GATEWAY == 3, "mode validator range");
  static_assert(OUT_BLE == 0 && OUT_OSC == 1, "out validator range");

  // Stage everything in temporaries first. NO save*/config/radioCfg mutation
  // and no reboot can happen before every present field passes validation.
  char newIp[sizeof(config.osc_ip)];
  char newGo[sizeof(config.osc_address)];
  char newPan[sizeof(config.panic_address)];
  safeCopy(newIp, config.osc_ip, sizeof(newIp));
  safeCopy(newGo, config.osc_address, sizeof(newGo));
  safeCopy(newPan, config.panic_address, sizeof(newPan));
  int newPort = config.osc_port;

  bool hasIp = server.hasArg("oscIp");
  if (hasIp) {
    String v = server.arg("oscIp");
    if (!gogo::isValidIPv4(v.c_str())) { sendConfigError("oscIp"); return; }
    safeCopy(newIp, v.c_str(), sizeof(newIp));
  }
  bool hasPort = server.hasArg("oscPort");
  if (hasPort) {
    String v = server.arg("oscPort");
    if (!gogo::isValidPortText(v.c_str())) { sendConfigError("oscPort"); return; }
    long pv = 0;
    gogo::parseLongStrict(v.c_str(), 1, 65535, &pv);
    newPort = (int)pv;
  }
  bool hasGo = server.hasArg("goAddr");
  if (hasGo) {
    String v = server.arg("goAddr");
    if (!gogo::isValidOscAddress(v.c_str(), sizeof(newGo))) { sendConfigError("oscAddr"); return; }
    safeCopy(newGo, v.c_str(), sizeof(newGo));
  }
  bool hasPan = server.hasArg("panAddr");
  if (hasPan) {
    String v = server.arg("panAddr");
    if (!gogo::isValidOscAddress(v.c_str(), sizeof(newPan))) { sendConfigError("oscAddr"); return; }
    safeCopy(newPan, v.c_str(), sizeof(newPan));
  }

  uint8_t newGoKey = goKeyCode, newPanKey = panicKeyCode;
  bool hasGoKey = server.hasArg("gokey"), hasPanKey = server.hasArg("pankey");
  long lv = 0;
  if (hasGoKey) {
    if (!gogo::parseLongStrict(server.arg("gokey").c_str(), 1, 0xE7, &lv) || !gogo::isValidKeyCode((int)lv)) {
      sendConfigError("key"); return;
    }
    newGoKey = (uint8_t)lv;
  }
  if (hasPanKey) {
    if (!gogo::parseLongStrict(server.arg("pankey").c_str(), 1, 0xE7, &lv) || !gogo::isValidKeyCode((int)lv)) {
      sendConfigError("key"); return;
    }
    newPanKey = (uint8_t)lv;
  }

  uint8_t newMode = (uint8_t)controlMode, newOut = gatewayOutputMode;
  bool hasMode = server.hasArg("mode"), hasOut = server.hasArg("out");
  if (hasMode) {
    if (!gogo::parseLongStrict(server.arg("mode").c_str(), 0, 3, &lv) || !gogo::isValidMode((int)lv)) {
      sendConfigError("mode"); return;
    }
    newMode = (uint8_t)lv;
  }
  if (hasOut) {
    if (!gogo::parseLongStrict(server.arg("out").c_str(), 0, 1, &lv) || !gogo::isValidOutput((int)lv)) {
      sendConfigError("mode"); return;
    }
    newOut = (uint8_t)lv;
  }

  uint8_t newRegion = radioCfg.region, newChan = radioCfg.chan;
  bool newAuto = freqAuto;
  bool hasRegion = server.hasArg("region"), hasChan = server.hasArg("chan");
  if (hasRegion) {
    if (!gogo::parseLongStrict(server.arg("region").c_str(), 0, (long)regionCount() - 1, &lv)) {
      sendConfigError("region"); return;
    }
    newRegion = (uint8_t)lv;
  }
  if (hasChan) {
    String ch = server.arg("chan");
    if (ch == "auto") {
      newAuto = true;
      newChan = 0;
    } else {
      long cv = 0;
      // Channel index is validated against the grid of the NEW region, not radioCfg.region.
      uint8_t nGrid = gridCountForRegion(newRegion);
      if (nGrid == 0 || !gogo::parseLongStrict(ch.c_str(), 0, (long)nGrid - 1, &cv)) {
        sendConfigError("chan"); return;
      }
      newAuto = false;
      newChan = (uint8_t)cv;
    }
  }
  if (!newAuto && newChan >= gridCountForRegion(newRegion)) {
    sendConfigError("chan"); return;
  }

  char newSsid[sizeof(wifiSsid)], newPass[sizeof(wifiPass)];
  safeCopy(newSsid, wifiSsid, sizeof(newSsid));
  safeCopy(newPass, wifiPass, sizeof(newPass));
  bool hasSsid = server.hasArg("ssid"), hasWpass = server.hasArg("wpass");
  if (hasSsid) {
    String sv = server.arg("ssid");
    if (sv.length() >= sizeof(newSsid)) { sendConfigError("wifi"); return; }
    safeCopy(newSsid, sv.c_str(), sizeof(newSsid));
  }
  if (hasWpass && (hasSsid || server.arg("wpass").length())) {
    String wv = server.arg("wpass");
    if (wv.length() >= sizeof(newPass)) { sendConfigError("wifi"); return; }
    safeCopy(newPass, wv.c_str(), sizeof(newPass));
  }

  // ---- All inputs validated above: only now apply and persist. ----
  bool reboot = false;

  if (hasIp || hasPort || hasGo || hasPan) {
    safeCopy(config.osc_ip, newIp, sizeof(config.osc_ip));
    safeCopy(config.osc_address, newGo, sizeof(config.osc_address));
    safeCopy(config.panic_address, newPan, sizeof(config.panic_address));
    config.osc_port = newPort;
    saveOscConfig();
  }

  if (hasGoKey || hasPanKey) {
    goKeyCode = newGoKey;
    panicKeyCode = newPanKey;
    saveKeymap();
  }

  if (hasSsid) {
    safeCopy(wifiSsid, newSsid, sizeof(wifiSsid));
    safeCopy(wifiPass, newPass, sizeof(wifiPass));
    saveWifiCreds();
    reboot = true;
  }

  if ((hasMode || hasOut) &&
      (newMode != (uint8_t)controlMode || newOut != gatewayOutputMode)) {
    saveControlModeAndOutput(newMode, newOut);
    reboot = true;
  }

  if ((hasRegion || hasChan) &&
      (newRegion != radioCfg.region || newAuto != freqAuto ||
       (!newAuto && newChan != radioCfg.chan))) {
    radioCfg.region = newRegion;
    radioCfg.chan = newChan;
    freqAuto = newAuto;
    regionConfigured = true;
    applyRadioFreq();
    saveRadioConfig();
    reboot = true;
  }

  server.send(200, "application/json", String("{\"ok\":true,\"reboot\":") + (reboot ? "true" : "false") + "}");
  if (reboot) {
    delay(400);
    ESP.restart();
  }
}

static void handleFactoryReset() {
  // clearAllSettings() tears down WiFi, so send the confirmation over WiFi first
  // and let TCP flush before erasing NVS and restarting.
  server.send(200, "application/json", "{\"ok\":true}");
  delay(150);
  clearAllSettings();
  delay(300);
  ESP.restart();
}

static void handleSpectrumGet() {
  String j = "{\"active\":" + String(currentScreen == SCREEN_SPECTRUM ? "true" : "false");
  j += ",\"from\":" + String(currentRegion().scanFrom, 1);
  j += ",\"to\":" + String(currentRegion().scanTo, 1);
  j += ",\"freq\":" + String(radioCfg.freq, 3);
  j += ",\"levels\":[";
  for (int i = 0; i < 64; i++) {
    if (i) j += ",";
    j += String((int)spectrumLevels[i]);
  }
  j += "]}";
  server.send(200, "application/json", j);
}

static void handleSpectrumPost() {
  // Mirrors the on-device behavior: the OLED shows the sweep too.
  if (server.arg("on") == "1") {
    if (currentScreen != SCREEN_SPECTRUM) {
      enterSpectrum();
      setScreen(SCREEN_SPECTRUM);
    }
  } else {
    if (currentScreen == SCREEN_SPECTRUM) {
      exitSpectrum();
      setScreen(SCREEN_GO);
    }
  }
  server.send(200, "application/json", "{}");
}

// Manual upload (/update): never mark a partial or broken upload bootable.
static bool upWriteOk = false;
static bool upDoneOk = false;
static size_t upBytesWritten = 0;

static void handleOtaUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    if (Update.isRunning()) Update.abort();
    upWriteOk = Update.begin(UPDATE_SIZE_UNKNOWN);
    upDoneOk = false;
    upBytesWritten = 0;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!upWriteOk) return;
    if (upBytesWritten == 0 && (up.currentSize == 0 || up.buf[0] != 0xE9)) {
      upWriteOk = false;
      Update.abort();
      return;
    }
    size_t w = Update.write(up.buf, up.currentSize);
    if (w != up.currentSize) {
      upWriteOk = false;
      if (Update.isRunning()) Update.abort();
    } else {
      upBytesWritten += w;
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (upWriteOk && upBytesWritten >= 65536 && Update.end(true) && !Update.hasError()) {
      upDoneOk = true;
    } else {
      if (Update.isRunning()) Update.abort();
      upWriteOk = false;
      upDoneOk = false;
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    upWriteOk = false;
    upDoneOk = false;
  }
}

// ---------------------------------------------------------------------------
// Online update: the board fetches the manifest itself over HTTPS, checks the
// URL against an allowlist, then streams the binary and verifies exact size
// and SHA-256 before finalizing. The client only asks to install what check found.
// ---------------------------------------------------------------------------
static bool fetchOtaManifest() {
  String body;
  if (!httpGetTextLimited(OTA_MANIFEST_URL, body, 8192)) {
    if (!httpGetTextLimited(OTA_MANIFEST_URL_FALLBACK, body, 8192)) return false;
  }
  char ver[32], url[256], sha[65];
  if (!gogo::jsonGetString(body.c_str(), "version", ver, sizeof(ver)) || !ver[0]) return false;
  if (!gogo::jsonGetString(body.c_str(), "url", url, sizeof(url)) || !gogo::isAllowedOtaUrl(url)) return false;
  if (!gogo::jsonGetString(body.c_str(), "sha256", sha, sizeof(sha)) || !gogo::isSha256Hex(sha)) return false;
  unsigned long size = 0;
  if (!gogo::jsonGetUint(body.c_str(), "size", &size) || size < 65536) return false;

  otaPendingUrl = url;
  otaPendingSha = sha;
  otaPendingSize = size;
  safeCopy(s_manifestLatestVer, ver, sizeof(s_manifestLatestVer));
  return true;
}

static void handleOtaCheck() {
  if (WiFi.status() != WL_CONNECTED) {
    server.send(200, "application/json", "{\"err\":\"no internet (STA not connected)\"}");
    return;
  }
  if (!fetchOtaManifest()) {
    server.send(200, "application/json", "{\"err\":\"manifest fetch or verify failed\"}");
    return;
  }
  String j = String("{\"cur\":\"") + GOGO_VERSION + "\",\"latest\":\"" + jsonEscape(s_manifestLatestVer) +
             "\",\"size\":" + String(otaPendingSize) +
             ",\"newer\":" + (gogo::isRemoteFwNewer(s_manifestLatestVer, GOGO_VERSION) ? "true" : "false") + "}";
  server.send(200, "application/json", j);
}

static String sha256HexLower(const uint8_t* digest) {
  static const char* hex = "0123456789abcdef";
  String out = "";
  out.reserve(64);
  for (int i = 0; i < 32; ++i) {
    out += hex[(digest[i] >> 4) & 0xF];
    out += hex[digest[i] & 0xF];
  }
  return out;
}

static void handleOtaInstall() {
  if (otaBusy) {
    server.send(409, "application/json", "{\"err\":\"update already running\"}");
    return;
  }
  struct BusyGuard { BusyGuard() { otaBusy = true; } ~BusyGuard() { otaBusy = false; } } guard;

  if (WiFi.status() != WL_CONNECTED) {
    server.send(400, "application/json", "{\"err\":\"no internet\"}");
    return;
  }
  // Never trust a client-supplied URL: always install from our verified manifest.
  if (!fetchOtaManifest()) {
    server.send(400, "application/json", "{\"err\":\"manifest check failed\"}");
    return;
  }
  // Server-side guard: never auto-install a downgrade or same version over a newer/test build.
  if (!gogo::isRemoteFwNewer(s_manifestLatestVer, GOGO_VERSION)) {
    server.send(409, "application/json",
                "{\"ok\":false,\"error\":\"remote_version_not_newer\",\"err\":\"remote_version_not_newer\"}");
    return;
  }
  const esp_partition_t* nextPart = esp_ota_get_next_update_partition(NULL);
  if (!nextPart || otaPendingSize > nextPart->size || !gogo::isAllowedOtaUrl(otaPendingUrl.c_str())) {
    server.send(400, "application/json", "{\"err\":\"bad image size or url\"}");
    return;
  }

  showSimpleMessage("Updating...", "do not power off", 50);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(20000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, otaPendingUrl)) {
    showSimpleMessage("Update failed", "bad connection", 800);
    server.send(500, "application/json", "{\"err\":\"http begin failed\"}");
    return;
  }
  int code = http.GET();
  int contentLen = http.getSize();
  if (Update.isRunning()) Update.abort();  // clear any stale failed session before begin
  if (code != 200 || (contentLen > 0 && (unsigned long)contentLen != otaPendingSize) ||
      !Update.begin(otaPendingSize)) {
    http.end();
    if (Update.isRunning()) Update.abort();
    showSimpleMessage("Update failed", "download error", 800);
    server.send(500, "application/json", "{\"err\":\"download failed\"}");
    return;
  }

  WiFiClient* stream = http.getStreamPtr();
  stream->setTimeout(5000);
  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  uint8_t buf[1024];
  size_t written = 0;
  bool writeFailed = false;
  bool badMagic = false;
  unsigned long startMs = millis();
  unsigned long lastProgressMs = startMs;

  while (written < otaPendingSize) {
    if (millis() - startMs > 120000UL || millis() - lastProgressMs > 15000UL) break;
    int avail = stream->available();
    if (avail <= 0) {
      if (!stream->connected() && !http.connected()) break;
      delay(5);
      continue;
    }
    size_t want = otaPendingSize - written;
    if (want > sizeof(buf)) want = sizeof(buf);
    if (want > (size_t)avail) want = (size_t)avail;
    int n = stream->readBytes(buf, want);
    if (n <= 0) continue;
    if (written == 0 && buf[0] != 0xE9) { badMagic = true; break; }
    if (Update.write(buf, n) != (size_t)n) { writeFailed = true; break; }
    mbedtls_sha256_update(&shaCtx, buf, n);
    written += (size_t)n;
    lastProgressMs = millis();
  }
  http.end();

  uint8_t digest[32];
  mbedtls_sha256_finish(&shaCtx, digest);
  mbedtls_sha256_free(&shaCtx);
  String digestHex = sha256HexLower(digest);

  bool ok = false;
  const char* err = "";
  if (badMagic) {
    err = "not an esp32 image";
  } else if (writeFailed) {
    err = "flash write error";
  } else if (written != otaPendingSize) {
    err = "size mismatch";
  } else if (!digestHex.equalsIgnoreCase(otaPendingSha)) {
    err = "sha256 mismatch";
  } else if (!Update.end(false) || Update.hasError()) {
    err = "flash finalize failed";
  } else {
    ok = true;
  }
  if (!ok && Update.isRunning()) Update.abort();

  if (ok) {
    server.send(200, "application/json", "{\"ok\":true}");
    showSimpleMessage("Updated!", "rebooting...", 300);
    ESP.restart();
  } else {
    String j = String("{\"err\":\"") + err + "\"}";
    server.send(500, "application/json", j);
    showSimpleMessage("Update failed", "try again", 1000);
  }
}

// ---------------------------------------------------------------------------
// QLab bridge: the browser asks us over HTTP, we ask QLab over OSC and relay
// the raw JSON reply back. All rendering happens in the phone's browser.
// ---------------------------------------------------------------------------
static void handleQlabCmd() {
  String addr = server.arg("addr");
  if (WiFi.status() != WL_CONNECTED || !addr.startsWith("/")) {
    server.send(400, "application/json", "{\"err\":\"bad addr or no wifi\"}");
    return;
  }
  OSCMessage msg(addr.c_str());
  if (server.hasArg("s") && server.arg("s").length()) msg.add(server.arg("s").c_str());
  if (server.hasArg("f")) msg.add(server.arg("f").toFloat());
  udp.beginPacket(config.osc_ip, config.osc_port);
  msg.send(udp);
  udp.endPacket();
  msg.empty();
  server.send(200, "application/json", "{}");
}

static void handleQlabQuery() {
  String addr = server.arg("addr");
  if (WiFi.status() != WL_CONNECTED || !addr.startsWith("/")) {
    server.send(400, "application/json", "{\"err\":\"bad addr or no wifi\"}");
    return;
  }
  // Drop any stale datagrams, then ask.
  while (udp.parsePacket() > 0) { udp.flush(); }
  OSCMessage q(addr.c_str());
  udp.beginPacket(config.osc_ip, config.osc_port);
  q.send(udp);
  udp.endPacket();
  q.empty();

  // LAN OSC round-trip is normally <50ms; a long wait here just ties up the
  // single-threaded WebServer and makes every other panel action feel stuck
  // behind it (this was the real cause of the QLab tab feeling laggy).
  unsigned long start = millis();
  while (millis() - start < 400) {
    int size = udp.parsePacket();
    if (size > 0) {
      OSCMessage m;
      while (size--) m.fill(udp.read());
      char a[96] = {0};
      if (!m.hasError()) m.getAddress(a);
      if (strncmp(a, "/reply", 6) == 0 && m.isString(0)) {
        int len = m.getDataLength(0);
        char* buf = (char*)malloc(len + 2);
        if (buf) {
          m.getString(0, buf, len + 1);
          server.send(200, "application/json", buf);
          free(buf);
          return;
        }
      }
    }
    delay(5);
  }
  // Note: big workspaces can exceed one UDP datagram; TCP OSC is the roadmap fix.
  server.send(200, "application/json", "{\"err\":\"no reply from QLab\"}");
}

static void handleRangeTestGet() {
  char buf[512];
  rangeTestFormatStatusJson(buf, sizeof(buf));
  server.send(200, "application/json", buf);
}

static void handleRangeTestPost() {
  String act = server.arg("action");
  if (act == "stop") {
    rangeTestStopNow(RT_REASON_USER_STOP);
    server.send(200, "application/json", "{\"ok\":true}");
    return;
  }
  int n = 0;
  if (act == "single") n = 1;
  else if (act == "series") n = RANGE_TEST_SERIES_N;
  if (n == 0) {
    server.send(400, "application/json", "{\"ok\":false,\"err\":\"action\"}");
    return;
  }
  if (!rangeTestStart((uint8_t)n)) {
    server.send(409, "application/json", "{\"ok\":false,\"err\":\"notready\"}");
    return;
  }
  server.send(200, "application/json", "{\"ok\":true}");
}

static void startServer() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", WEB_PAGE);
  });
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/config", HTTP_GET, handleConfigGet);
  server.on("/api/config", HTTP_POST, handleConfigPost);
  server.on("/api/spectrum", HTTP_GET, handleSpectrumGet);
  server.on("/api/spectrum", HTTP_POST, handleSpectrumPost);
  server.on("/api/rangetest", HTTP_GET, handleRangeTestGet);
  server.on("/api/rangetest", HTTP_POST, handleRangeTestPost);
  server.on("/api/go", HTTP_POST, []() { performGO(); server.send(200, "application/json", "{}"); });
  server.on("/api/panic", HTTP_POST, []() { performPanic(); server.send(200, "application/json", "{}"); });
  server.on("/font.css", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "max-age=86400");
    server.send_P(200, "text/css", FONT_CSS);
  });
  server.on("/api/qlab/cmd", HTTP_POST, handleQlabCmd);
  server.on("/api/qlab/query", HTTP_GET, handleQlabQuery);
  server.on("/api/otacheck", HTTP_GET, handleOtaCheck);
  server.on("/api/otainstall", HTTP_POST, handleOtaInstall);
  server.on("/api/reboot", HTTP_POST, []() {
    server.send(200, "application/json", "{\"ok\":true}");
    delay(300);
    ESP.restart();
  });
  server.on("/api/factory-reset", HTTP_POST, handleFactoryReset);
  server.on("/update", HTTP_POST, []() {
    bool ok = upDoneOk && upWriteOk && !Update.hasError();
    server.sendHeader("Cache-Control", "no-store");
    server.send(ok ? 200 : 500, "text/plain",
                ok ? "OK" : "Upload incomplete or invalid .bin (choose OTA app binary)");
    if (ok) { delay(400); ESP.restart(); }
  }, handleOtaUpload);
  server.onNotFound([]() {
    if (apRaised) {
      // Captive-portal probe (generate_204, hotspot-detect.html, ...):
      // redirect to the panel so the join popup opens it automatically.
      server.sendHeader("Location", "http://192.168.4.1/", true);
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "not found");
    }
  });
  server.begin();
  serverStarted = true;
  DBGLN("[WEB] server started");
}

void startWebSetup() {
  // In OSC modes the STA link already carries the UI; otherwise raise an AP.
  if (WiFi.status() != WL_CONNECTED) {
    // BLE and WiFi share the single 2.4 GHz radio on the ESP32-S3 and fight
    // for airtime. Setup is a pause anyway: suspend BLE while the AP is up.
    if (bleStarted) {
      stopBLEMode();
      webPausedBle = true;
    }
    // Stop an in-flight join attempt before reconfiguring the interface,
    // and keep the modem awake: the power-save wake path crashes the chip
    // when the station is disconnected (Cache error in ppTask).
    WiFi.disconnect();
    delay(50);
    wifi_mode_t m = WiFi.getMode();
    WiFi.mode(m == WIFI_OFF ? WIFI_AP : (wifi_mode_t)(m | WIFI_AP));
    WiFi.setSleep(false);
    WiFi.softAP(getUniqueName().c_str(), webApPass().c_str());
    apRaised = true;
    // Captive portal: the OS probes a known URL right after joining; the DNS
    // catch-all + the 302 in onNotFound make the panel pop up by itself.
    dns.start(53, "*", WiFi.softAPIP());
  }
  if (!serverStarted) startServer();
}

void stopWebSetup() {
  if (apRaised) {
    dns.stop();
    WiFi.softAPdisconnect(true);
    apRaised = false;
    if (WiFi.status() != WL_CONNECTED && controlMode != MODE_OSC_WIFI &&
        !(controlMode == MODE_LORA_GATEWAY && outputWantsOsc())) {
      WiFi.mode(WIFI_OFF);
    }
  }
  if (webPausedBle) {
    webPausedBle = false;
    startBLEMode();
  }
}

void webLoop() {
  // Auto-serve on the venue LAN whenever the station link is up (OSC modes).
  if (!serverStarted && (WiFi.status() == WL_CONNECTED || apRaised)) startServer();

  // gogo.local on the venue LAN: no more remembering IP addresses.
  static bool mdnsUp = false;
  if (!mdnsUp && serverStarted && WiFi.status() == WL_CONNECTED) {
    if (MDNS.begin("gogo")) {
      MDNS.addService("http", "tcp", 80);
      mdnsUp = true;
    }
  }
  if (apRaised) dns.processNextRequest();
  if (serverStarted) server.handleClient();
}
