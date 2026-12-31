// Exports firmware functions/globals and deterministic scenario setups via POD C API.
#include "gogo.h"
#include "../sim_api.h"
#include <math.h>
#include <string.h>

extern void simSetWebApForTest(int active);
void setup();
void loop();

static void boardSetHooks(void* instTag, uint32_t (*nowFn)(void*), void (*delayFn)(void*, uint32_t), void (*loraTxFn)(void*, const uint8_t*, size_t, uint32_t)) {
  simRt().instTag = instTag;
  simRt().nowFn = nowFn;
  simRt().delayFn = delayFn;
  simRt().loraTxHook = loraTxFn;
  simRt().localMillis = 0;
}

static void boardSetup(void) {
  setup();
}

static void boardSetMac(uint64_t mac) {
  simRt().efuseMac = mac;
  deviceId = hardwareId32();
}

static void boardSetLinks(int wifiConnected, int bleConnected, int loraReady) {
  simRt().wifiStatus = wifiConnected ? WL_CONNECTED : WL_DISCONNECTED;
  bleConnected = bleConnected != 0;
  simRt().bleConnectedCountForServer = (uint8_t)(bleConnected ? 1 : 0);
  if (loraReady) {
    loraInitialized = true;
    loraInitFailed = false;
  }
}

static void boardSetBatteryPercentRaw(int present, int percent) {
  batteryPresent = present != 0;
  batteryPercent = percent;
}

static void boardInitScenarioMode(int mode, int outMode, int linkReady) {
  // Clean NVS and runtime inputs so each independent physical trial starts from factory defaults.
  simRt().nvs.clear();
  simRt().loraRxQ.clear();
  loraEventFlag = false;
  simSetWebApForTest(0);

  loadOscConfig();
  loadControlMode();
  loadRadioConfig();
  loadPairedRxId();

  controlMode = (ControlMode)mode;
  selectedMode = (ControlMode)mode;
  modeConfigured = true;
  gatewayOutputMode = (uint8_t)outMode;
  selectedOutputMode = (uint8_t)outMode;
  regionConfigured = true;
  selectedRegion = 0;
  freqAuto = false;
  radioCfg.region = 0;
  radioCfg.chan = 1;
  applyRadioFreq();

  goKeyCode = 0x2C;
  panicKeyCode = 0x29;
  simRt().analogMv = 828;
  updateBattery();

  loraInitialized = false;
  loraInitFailed = false;
  if (mode == MODE_LORA_REMOTE || mode == MODE_LORA_GATEWAY) {
    initLoRa();
    lora.standby();
    setLoraFrequencyMhz(radioCfg.freq);
    lora.startReceive();
  }

  if (mode == MODE_BLE_HID || (mode == MODE_LORA_GATEWAY && outMode == OUT_BLE)) {
    if (mode == MODE_BLE_HID) {
      WiFi.mode(WIFI_OFF);
    } else {
      WiFi.mode(WIFI_STA);
      udp.begin(0);
    }
    startBLEMode();
  } else {
    if (bleStarted) stopBLEMode();
    WiFi.mode(WIFI_STA);
    udp.begin(0);
  }

  uint32_t now = (uint32_t)millis();
  simRt().pinLevel[BUTTON_PIN] = HIGH;
  buttonPressed = false;
  longActionFired = false;
  pressStart = now;
  lastScreenUpdate = now;
  lastShortPressTime = now;
  shortPressCount = 0;
  messageTime = now;
  screenChangedAt = now;

  lastBatteryRead = now;
  lastLedModeUpdate = now;
  lastLedToggle = now;
  ledMode = LED_OFF;
  lastAppliedLedMode = LED_OFF;

  lastPingTime = now;
  lastBeaconTime = now;
  lastTxTimestamp = now;

  linkOK = false;
  lastLinkSeen = linkReady ? now : 0;
  lastPeerId = linkReady ? 0x3A91C2u : 0u;
  lastPeerRssi = -64;
  lastPeerSnr = 9.0f;
  pairedRxId = 0;
  memset(discoveredPeers, 0, sizeof(discoveredPeers));
  selectedPeerIndex = 0;

  waitingForAck = false;
  ackOk = false;
  pendingCommand = 0;
  pendingTarget = 0xFFFFFFFFu;
  retryCount = 0;
  lastTxTime = now;

  currentMenuIndex = 0;
  menuScroll = 0;

  simRt().webLoopHook = nullptr;
  simRt().webLoopHookTag = nullptr;
  simRt().pinWaveFn = nullptr;
  simRt().pinWaveTag = nullptr;
  simRt().udpLog.clear();
  simRt().udpPacketsSent = 0;
  simRt().udpSendFailures = 0;
  simRt().hidKeyLog.clear();
  simRt().restartCount = 0;
  simRt().deepSleepCount = 0;
  simRt().totalDelayMs = 0;
  simRt().loopCount = 0;
  simRt().detEvents.clear();
  simRt().frameTextRuns.clear();
  simRt().hasSavedFrame = false;
  txPacketCount = 0;
  rxPacketCount = 0;

  int wantWifi = (mode == MODE_OSC_WIFI || (mode == MODE_LORA_GATEWAY && outMode == OUT_OSC)) ? 1 : 0;
  int wantBleOut = (mode == MODE_BLE_HID || (mode == MODE_LORA_GATEWAY && outMode == OUT_BLE)) ? 1 : 0;
  boardSetLinks(wantWifi ? linkReady : 0, (wantBleOut && linkReady) ? 1 : 0,
                (mode == MODE_LORA_REMOTE || mode == MODE_LORA_GATEWAY) ? 1 : 0);
  if (mode == MODE_LORA_REMOTE || mode == MODE_LORA_GATEWAY) {
    linkOK = linkReady != 0;
    lastLinkSeen = linkReady ? now : 0;
    lastPeerId = linkReady ? 0x3A91C2u : 0u;
  }
  setScreen(SCREEN_GO);
  display.clearDisplay();
  display.display();
}

static void boardLoopOnce(void) {
  loop();
  simRt().loopCount++;
}

static void boardSetButtonLevel(int highLevel) {
  simRt().pinLevel[BUTTON_PIN] = highLevel ? HIGH : LOW;
}

static void boardInjectLora(const uint8_t* data, size_t len) {
  std::vector<uint8_t> v(data, data + len);
  simRt().loraRxQ.push_back(v);
  loraEventFlag = true;
}

static size_t boardLoraRxPending(void) { return simRt().loraRxQ.size(); }

static int64_t boardGetStat(int key) {
  switch (key) {
    case ST_SCREEN: return (int64_t)currentScreen;
    case ST_BUTTON_PRESSED: return (int64_t)buttonPressed;
    case ST_LONG_FIRED: return (int64_t)longActionFired;
    case ST_SHORT_PRESS_COUNT: return (int64_t)shortPressCount;
    case ST_TX_PACKETS: return (int64_t)txPacketCount;
    case ST_RX_PACKETS: return (int64_t)rxPacketCount;
    case ST_RESTARTS: return (int64_t)simRt().restartCount;
    case ST_DEEP_SLEEP: return (int64_t)simRt().deepSleepCount;
    case ST_UDP_SENT: return (int64_t)simRt().udpPacketsSent;
    case ST_TOTAL_DELAY_MS: return (int64_t)simRt().totalDelayMs;
    case ST_WAITING_ACK: return (int64_t)waitingForAck;
    case ST_ACK_OK: return (int64_t)ackOk;
    case ST_RETRY_COUNT: return (int64_t)retryCount;
    case ST_LINK_OK: return (int64_t)linkOK;
    case ST_LORA_INIT: return (int64_t)loraInitialized;
    case ST_RADIO_COUNTER: return (int64_t)radioCfg.counter;
    case ST_LAST_PEER_ID: return (int64_t)lastPeerId;
    case ST_BLE_CONNECTED: return (int64_t)bleConnected;
    case ST_WIFI_CONNECTED: return (int64_t)(WiFi.status() == WL_CONNECTED ? 1 : 0);
    case ST_LOOP_COUNT: return (int64_t)simRt().loopCount;
    case ST_MESSAGE_TIME: return (int64_t)messageTime;
    case ST_DEVICE_ID: return (int64_t)deviceId;
    case ST_CURRENT_MENU_INDEX: return (int64_t)currentMenuIndex;
    case ST_SCREEN_CHANGED_AT: return (int64_t)screenChangedAt;
    case ST_LAST_LINK_SEEN: return (int64_t)lastLinkSeen;
    case ST_LAST_TX_TIMESTAMP: return (int64_t)lastTxTimestamp;
    case ST_HID_NONZERO: { int64_t n = 0; for (uint8_t k : simRt().hidKeyLog) if (k != 0) n++; return n; }
    default: return 0;
  }
}

static int64_t boardCountHidKey(int keyCode) {
  int64_t n = 0;
  for (uint8_t k : simRt().hidKeyLog) {
    if (k == (uint8_t)keyCode) n++;
  }
  return n;
}

static void boardSetUdpTestPort(uint16_t port) { simRt().udpTestPort = port; }
static int boardUdpLogCount(void) { return (int)simRt().udpLog.size(); }
static uint16_t boardGetUdpRec(int idx, uint8_t* out40) {
  if (idx < 0 || idx >= (int)simRt().udpLog.size()) return 0;
  const SimUdpRec& r = simRt().udpLog[idx];
  memcpy(out40, r.b, 40);
  return r.len;
}
static uint32_t boardGetUdpRecTimeMs(int idx) { return (idx >= 0 && idx < (int)simRt().udpLog.size()) ? simRt().udpLog[idx].timeMs : 0u; }
static void boardClearUdpLog(void) { simRt().udpLog.clear(); }

static void boardSetPairedRxId(uint32_t id) { pairedRxId = id; }
static void boardSetPeerLink(uint32_t peerId, int rssi) {
  lastPeerId = peerId;
  lastPeerRssi = (int16_t)rssi;
  lastLinkSeen = (uint32_t)millis();
  linkOK = peerId != 0;
}
static void boardSetAutoFreq(int enabled) { freqAuto = enabled != 0; }
static int boardGetLoraFreqKhz(void) { return (int)(simRt().loraFreq * 1000.0f + 0.5f); }
static int boardIsLoraReceiving(void) { return simRt().loraReceiving ? 1 : 0; }

static void boardOpenMenuDirect(void) {
  previousScreen = currentScreen;
  currentMenuIndex = 0;
  menuScroll = 0;
  setScreen(SCREEN_MENU);
}
static void boardSetMenuIndex(int idx) { currentMenuIndex = (uint8_t)idx; }
static int boardActiveMenuItemId(void) { return (int)activeMenuItem(); }
static void boardSetScreenDirect(int screenId) { setScreen((uint8_t)screenId); }
static void boardCallMenuSelect(void) { handleMenuSelect(); }
static void boardCallPerformGO(void) { performGO(); }
static void boardCallPerformPanic(void) { performPanic(); }

static void resetOledBase() {
  simRt().hasSavedFrame = false;
  simSetWebApForTest(0);
  batteryPresent = true;
  batteryPercent = 78;
  simRt().wifiStatus = WL_CONNECTED;
  simRt().wifiRssi = -55;
  simRt().wifiIp = "192.168.1.80";
  loraInitialized = true;
  loraInitFailed = false;
  linkOK = true;
  uint32_t now = (uint32_t)millis();
  lastLinkSeen = now;
  lastPeerId = 0x3A91C2u;
  lastPeerRssi = -64;
  lastPeerSnr = 9.0f;
  pairedRxId = 0x3A91C2u;
  radioCfg.region = 0;
  radioCfg.chan = 0;
  freqAuto = true;
  applyRadioFreq();
  goKeyCode = 0x2C;
  panicKeyCode = 0x29;
  bleConnected = true;
  simRt().bleConnectedCountForServer = 1;
  buttonPressed = false;
  longActionFired = false;
  pressStart = now;
  messageTime = now;
  waitingForAck = false;
  ackOk = false;
  regionConfigured = true;
  selectedRegion = 0;
  currentMenuIndex = 0;
  menuScroll = 0;
  selectedPeerIndex = 0;
  selectedOutputMode = OUT_OSC;
  gatewayOutputMode = OUT_OSC;
  memset(discoveredPeers, 0, sizeof(discoveredPeers));
  simRt().loraRssi = -92.0f;
  simRt().detEvents.clear();
  simRt().frameTextRuns.clear();
  display.setFont(NULL);
  display.clearDisplay();
}

static int countWhitePixels(const uint8_t* pg) {
  int n = 0;
  for (int i = 0; i < 1024; ++i) n += __builtin_popcount(pg[i]);
  return n;
}

static void pageToGray(const uint8_t* pg, uint8_t* out) {
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 128; ++x)
      out[y * 128 + x] = (pg[x + (y / 8) * 128] & (1u << (y & 7))) ? 255 : 0;
}

static void boardDrawOledScenario(int scenId, uint8_t* outGray8192, int* outW, int* outH) {
  resetOledBase();
  if (outW) *outW = 128;
  if (outH) *outH = 64;

  switch (scenId) {
    case O_SCEN_BOOT: {
      simRt().loraReceiving = true;
      currentScreen = SCREEN_BOOT;
      setScreen(SCREEN_BOOT);
      startBootAnimation();
      int bestWhite = -1;
      for (int i = 0; i < 300; ++i) {
        updateBootAnimation();
        int w = countWhitePixels(display.pageBuffer());
        if (w > bestWhite) bestWhite = w;
        simRt().advanceDelay(20);
      }
      // Re-run deterministically to render exactly the first frame of peak brightness with clean detector events.
      resetOledBase();
      setScreen(SCREEN_BOOT);
      startBootAnimation();
      for (int i = 0; i < 300; ++i) {
        updateBootAnimation();
        if (countWhitePixels(display.pageBuffer()) == bestWhite) break;
        simRt().advanceDelay(20);
      }
      pageToGray(display.pageBuffer(), outGray8192);
      return;
    }
    case O_SCEN_GO_OSC:
      controlMode = selectedMode = MODE_OSC_WIFI;
      drawGoScreen();
      break;
    case O_SCEN_GO_OSC_WAIT:
      controlMode = selectedMode = MODE_OSC_WIFI;
      simRt().wifiStatus = WL_DISCONNECTED;
      drawGoScreen();
      break;
    case O_SCEN_GO_BLE:
      controlMode = selectedMode = MODE_BLE_HID;
      bleConnected = true;
      drawGoScreen();
      break;
    case O_SCEN_GO_BLE_WAIT:
      controlMode = selectedMode = MODE_BLE_HID;
      bleConnected = false;
      drawGoScreen();
      break;
    case O_SCEN_GO_LORA_TX:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      lastPeerId = pairedRxId;
      lastLinkSeen = (uint32_t)millis();
      drawGoScreen();
      break;
    case O_SCEN_GO_LORA_RX:
      controlMode = selectedMode = MODE_LORA_GATEWAY;
      gatewayOutputMode = OUT_OSC;
      drawGoScreen();
      break;
    case O_SCEN_GO_LORA_TX_LOSS:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      lastLinkSeen = (uint32_t)millis() - 30000;
      linkOK = false;
      drawGoScreen();
      break;
    case O_SCEN_GO_SENT_OSC:
      controlMode = selectedMode = MODE_OSC_WIFI;
      ackOk = true;
      setScreen(SCREEN_GO_SENT);
      drawGoSent();
      break;
    case O_SCEN_GO_SENT_LORA_FAIL:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      waitingForAck = false;
      ackOk = false;
      setScreen(SCREEN_GO_SENT);
      drawGoSent();
      break;
    case O_SCEN_PANIC_SENT:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      ackOk = true;
      setScreen(SCREEN_PANIC_SENT);
      drawPanicSent();
      break;
    case O_SCEN_NO_CONN_WIFI:
      controlMode = selectedMode = MODE_OSC_WIFI;
      simRt().wifiStatus = WL_DISCONNECTED;
      setScreen(SCREEN_NO_CONNECTION);
      drawNoConnection();
      break;
    case O_SCEN_NO_CONN_BLE:
      controlMode = selectedMode = MODE_BLE_HID;
      bleConnected = false;
      setScreen(SCREEN_NO_CONNECTION);
      drawNoConnection();
      break;
    case O_SCEN_NO_CONN_LORA_TX:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      linkOK = false;
      setScreen(SCREEN_NO_CONNECTION);
      drawNoConnection();
      break;
    case O_SCEN_NO_CONN_LORA_RX_WIFI:
      controlMode = selectedMode = MODE_LORA_GATEWAY;
      gatewayOutputMode = OUT_OSC;
      simRt().wifiStatus = WL_DISCONNECTED;
      linkOK = true;
      lastLinkSeen = (uint32_t)millis();
      setScreen(SCREEN_NO_CONNECTION);
      drawNoConnection();
      break;
    case O_SCEN_LORA_SEARCH:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      freqAuto = true;
      linkOK = false;
      lastLinkSeen = 0;
      setScreen(SCREEN_LORA_SEARCH);
      drawLoraSearch();
      break;
    case O_SCEN_LORA_LINK_OK:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      lastLinkSeen = (uint32_t)millis();
      setScreen(SCREEN_LORA_LINK_OK);
      drawLoraLinkOK();
      break;
    case O_SCEN_LORA_LINK_LOST:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      lastLinkSeen = (uint32_t)millis() - 20000;
      linkOK = false;
      setScreen(SCREEN_LORA_LINK_LOST);
      drawLoraLinkLost();
      break;
    case O_SCEN_MENU_OSC_TOP:
      controlMode = selectedMode = MODE_OSC_WIFI;
      currentMenuIndex = 0; menuScroll = 0;
      setScreen(SCREEN_MENU);
      drawMenu();
      break;
    case O_SCEN_MENU_LORA_PAGE1:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      currentMenuIndex = 6; menuScroll = 0;
      setScreen(SCREEN_MENU);
      drawMenu();
      break;
    case O_SCEN_MENU_LORA_PAGE2:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      currentMenuIndex = 9; menuScroll = 0;
      setScreen(SCREEN_MENU);
      drawMenu();
      break;
    case O_SCEN_MENU_BLE_KEYS:
      controlMode = selectedMode = MODE_BLE_HID;
      currentMenuIndex = 4; menuScroll = 0;
      setScreen(SCREEN_MENU);
      drawMenu();
      break;
    case O_SCEN_MODE_SELECT_OSC:
      modeConfigured = true; selectedMode = MODE_OSC_WIFI;
      setScreen(SCREEN_MODE_SELECT);
      drawModeSelect();
      break;
    case O_SCEN_MODE_SELECT_LORA:
      modeConfigured = true; selectedMode = MODE_LORA_REMOTE;
      setScreen(SCREEN_MODE_SELECT);
      drawModeSelect();
      break;
    case O_SCEN_MODE_SELECT_RX:
      modeConfigured = false; selectedMode = MODE_LORA_GATEWAY;
      setScreen(SCREEN_MODE_SELECT);
      drawModeSelect();
      break;
    case O_SCEN_OUTPUT_SELECT_OSC:
      selectedOutputMode = OUT_OSC;
      setScreen(SCREEN_OUTPUT_SELECT);
      drawOutputSelect();
      break;
    case O_SCEN_OUTPUT_SELECT_BLE:
      selectedOutputMode = OUT_BLE;
      setScreen(SCREEN_OUTPUT_SELECT);
      drawOutputSelect();
      break;
    case O_SCEN_PAIR_EMPTY:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      pairedRxId = 0;
      setScreen(SCREEN_PAIR_SELECT);
      drawPairSelect();
      break;
    case O_SCEN_PAIR_FOUND:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      rememberDiscoveredPeer(0xA1B2C3u, -58, 9.5f);
      rememberDiscoveredPeer(0xD4E5F6u, -71, 7.2f);
      rememberDiscoveredPeer(0x112233u, -83, 4.0f);
      selectedPeerIndex = 1;
      setScreen(SCREEN_PAIR_SELECT);
      drawPairSelect();
      break;
    case O_SCEN_REGION_SELECT:
      selectedRegion = 2;  // US915 wide band string
      regionConfigured = false;
      setScreen(SCREEN_REGION_SELECT);
      drawRegionSelect();
      break;
    case O_SCEN_STATUS_OSC:
      controlMode = selectedMode = MODE_OSC_WIFI;
      safeCopy(config.osc_ip, "192.168.100.123", sizeof(config.osc_ip));
      config.osc_port = 53000;
      setScreen(SCREEN_STATUS);
      drawStatusScreen();
      break;
    case O_SCEN_STATUS_BLE:
      controlMode = selectedMode = MODE_BLE_HID;
      bleConnected = true;
      setScreen(SCREEN_STATUS);
      drawStatusScreen();
      break;
    case O_SCEN_STATUS_LORA_TX:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      setScreen(SCREEN_STATUS);
      drawStatusScreen();
      break;
    case O_SCEN_STATUS_LORA_RX:
      controlMode = selectedMode = MODE_LORA_GATEWAY;
      gatewayOutputMode = OUT_OSC;
      setScreen(SCREEN_STATUS);
      drawStatusScreen();
      break;
    case O_SCEN_MODE_INFO_BLE:
      controlMode = selectedMode = MODE_BLE_HID;
      setScreen(SCREEN_MODE_INFO);
      drawModeInfo();
      break;
    case O_SCEN_MODE_INFO_LORA_TX:
      controlMode = selectedMode = MODE_LORA_REMOTE;
      setScreen(SCREEN_MODE_INFO);
      drawModeInfo();
      break;
    case O_SCEN_WEB_SETUP_AP:
      simSetWebApForTest(1);
      setScreen(SCREEN_WEB_SETUP);
      drawWebSetup();
      simSetWebApForTest(0);
      break;
    case O_SCEN_SPECTRUM:
      radioCfg.region = 0;
      applyRadioFreq();
      for (int i = 0; i < 64; ++i) {
        double v = 12.0 + 22.0 * (0.5 + 0.5 * sin(i * 0.37)) + ((i == 19 || i == 20) ? 10.0 : 0.0);
        if (v > 40.0) v = 40.0;
        spectrumLevels[i] = (uint8_t)v;
      }
      setScreen(SCREEN_SPECTRUM);
      drawSpectrum();
      break;
    default:
      drawGoScreen();
      break;
  }

  simRt().hasSavedFrame = false;
  display.copyGray8(outGray8192);
}

static int boardDetCount(void) { return (int)simRt().detEvents.size(); }
static void boardGetDet(int idx, SimDetEvent* out) {
  if (idx < 0 || idx >= (int)simRt().detEvents.size()) { memset(out, 0, sizeof(*out)); return; }
  *out = simRt().detEvents[idx];
}
static void boardClearDet(void) { simRt().detEvents.clear(); }
static void boardSetWebLoopHook(void (*fn)(void*), void* tag) { simRt().webLoopHook = fn; simRt().webLoopHookTag = tag; }
static void boardSetButtonWaveHook(int (*fn)(uint32_t, void*), void* tag) { simRt().pinWaveFn = fn; simRt().pinWaveTag = tag; }
static long boardGetLiveStringCount(void) { return simRt().liveStringObjects; }
static long long boardGetLiveStringBytes(void) { return simRt().liveStringHeapBytes; }
// Weak linkage: baseline v16.20 .so in paired runs has no tester functions and must still dlopen cleanly.
extern bool rangeTestStart(uint8_t n) __attribute__((weak));
extern void rangeTestStopNow(uint8_t reason) __attribute__((weak));
extern bool rangeTestIsActive(void) __attribute__((weak));
extern void rangeTestFormatStatusJson(char* out, size_t cap) __attribute__((weak));
extern bool rangeTestTimeoutExpired(uint32_t nowMs, uint32_t sMs, uint32_t pMs) __attribute__((weak));
static int boardRangeTestStartSim(int count) { return rangeTestStart ? (rangeTestStart((uint8_t)count) ? 1 : 0) : -1; }
static void boardRangeTestStopSim(void) { if (rangeTestStopNow) rangeTestStopNow(3); }
static int boardRangeTestActiveSim(void) { return rangeTestIsActive ? (rangeTestIsActive() ? 1 : 0) : 0; }
static void boardRangeTestStatusJsonSim(char* out, int cap) { if (out && cap > 0) { if (rangeTestFormatStatusJson) rangeTestFormatStatusJson(out, (size_t)cap); else out[0] = '\0'; } }
static void boardSetSimRssiSnr(float rssi, float snr) { simRt().loraRssi = rssi; simRt().loraSnr = snr; }
static int boardRangeTestTimeoutExpiredSim(uint32_t nowMs, uint32_t sMs, uint32_t pMs) { return rangeTestTimeoutExpired ? (rangeTestTimeoutExpired(nowMs, sMs, pMs) ? 1 : 0) : -1; }

extern "C" SimBoardApi* getSimApi(void) {
  static SimBoardApi api = {
    boardSetHooks,
    boardSetup,
    boardInitScenarioMode,
    boardLoopOnce,
    boardSetButtonLevel,
    boardSetLinks,
    boardSetBatteryPercentRaw,
    boardInjectLora,
    boardLoraRxPending,
    boardGetStat,
    boardCountHidKey,
    boardSetUdpTestPort,
    boardUdpLogCount,
    boardGetUdpRec,
    boardGetUdpRecTimeMs,
    boardClearUdpLog,
    boardSetMac,
    boardSetPairedRxId,
    boardSetPeerLink,
    boardSetAutoFreq,
    boardGetLoraFreqKhz,
    boardIsLoraReceiving,
    boardOpenMenuDirect,
    boardSetMenuIndex,
    boardActiveMenuItemId,
    boardSetScreenDirect,
    boardCallMenuSelect,
    boardCallPerformGO,
    boardCallPerformPanic,
    simSetWebApForTest,
    boardDrawOledScenario,
    boardDetCount,
    boardGetDet,
    boardClearDet,
    boardSetWebLoopHook,
    boardSetButtonWaveHook,
    boardGetLiveStringCount,
    boardGetLiveStringBytes,
    boardRangeTestStartSim,
    boardRangeTestStopSim,
    boardRangeTestActiveSim,
    boardRangeTestStatusJsonSim,
    boardSetSimRssiSnr,
    boardRangeTestTimeoutExpiredSim
  };
  return &api;
}
