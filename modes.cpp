// GO-GO — modes module (split 1:1 from v15 monolith).
#include "gogo.h"

bool outputWantsOsc() {
  return gatewayOutputMode == OUT_OSC;
}

bool outputWantsBle() {
  return gatewayOutputMode == OUT_BLE;
}

bool bleOutputActive() {
  return controlMode == MODE_BLE_HID || (controlMode == MODE_LORA_GATEWAY && outputWantsBle());
}

// ============================================================================
// Mode init / reset
// ============================================================================
bool initSelectedMode(bool allowWifiPortal) {
  stopBLEMode();
  if (!isLoRaMode()) stopLoRa();

  if (controlMode == MODE_OSC_WIFI) {
    WiFi.mode(WIFI_STA);
    return connectWiFiWithDisplay(allowWifiPortal);
  }

  if (controlMode == MODE_BLE_HID) {
    if (WiFi.getMode() != WIFI_OFF) {
      WiFi.disconnect(true, true);
      WiFi.mode(WIFI_OFF);
    }
    startBLEMode();
    return true;
  }

  if (controlMode == MODE_LORA_REMOTE) {
    if (WiFi.getMode() != WIFI_OFF) {
      WiFi.disconnect(true, true);
      WiFi.mode(WIFI_OFF);
    }
    bool ok = initLoRa();
    linkOK = false;
    lastPingTime = 0;
    lastLinkSeen = 0;
    lastPeerId = 0;
    rxPacketCount = 0;
    txPacketCount = 0;
    return ok;
  }

  if (controlMode == MODE_LORA_GATEWAY) {
    bool ok = initLoRa();

    if (outputWantsOsc()) {
      // RX -> OSC tries saved WiFi only unless user explicitly opens WiFi Setup.
      // No long captive portal during normal mode changes.
      stopBLEMode();
      WiFi.mode(WIFI_STA);
      gatewayWifiReady = connectWiFiWithDisplay(allowWifiPortal);
      if (gatewayWifiReady) udp.begin(0);
    } else {
      WiFi.disconnect(true, true);
      WiFi.mode(WIFI_OFF);
      gatewayWifiReady = false;
    }

    if (outputWantsBle()) {
      startBLEMode();
    }

    return ok;
  }

  return false;
}

void clearAllSettings() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  drawCenteredText("RESET", 16, 2);
  drawCenteredText("Erasing config", 40, 1);
  display.display();

  // STA must be up or ESP-IDF skips erasing STA NVS when WiFi was OFF (BLE mode).
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);  // wifioff=true, eraseap=true

  // Also clear WiFiManager's persisted params (its portal briefly enables
  // WiFi.persistent(true) to save a freshly entered network).
  WiFiManager wm;
  wm.resetSettings();

  // Only Preferences namespaces used by this firmware ("osc", "system", "radio").
  const char* ns[] = {"osc", "system", "radio"};
  for (const char* name : ns) {
    if (prefs.begin(name, false)) {
      prefs.clear();
      prefs.end();
    }
  }
  if (bleStarted) NimBLEDevice::deleteAllBonds();
}

void factoryReset() {
  clearAllSettings();
  delay(1200);
  ESP.restart();
}

// LoRa must never transmit on an unchosen default region on first setup, and a
// failed WiFi join must not skip region selection. Non-LoRa modes never need it.
// Returns true when switching to SCREEN_REGION_SELECT; confirmRegionSelection()
// brings LoRa and mode outputs up on the chosen region afterwards.
static bool beginRegionSelectIfNeeded() {
  if (!isLoRaMode() || regionConfigured) return false;
  selectedRegion = (radioCfg.region < regionCount()) ? radioCfg.region : 0;
  previousScreen = SCREEN_GO;
  setScreen(SCREEN_REGION_SELECT);
  drawRegionSelect();
  return true;
}

void startModeNow(uint8_t mode) {
  if (mode == MODE_LORA_GATEWAY) {
    selectedOutputMode = gatewayOutputMode;
    setScreen(SCREEN_OUTPUT_SELECT);
    return;
  }

  saveControlMode(mode);
  controlMode = (ControlMode)mode;
  selectedMode = (ControlMode)mode;
  modeConfigured = true;

  showSimpleMessage("Mode saved", modeLabel(mode), 500);
  if (beginRegionSelectIfNeeded()) return;
  bool ready = initSelectedMode(mode == MODE_OSC_WIFI);

  // Important UX rule: after choosing LoRa TX, immediately choose/pair the RX.
  // Do not drop the user to the GO screen before target selection.
  if (mode == MODE_LORA_REMOTE && ready) {
    selectedPeerIndex = 0;
    setScreen(SCREEN_PAIR_SELECT);
    return;
  }

  if (ready) {
    setScreen(SCREEN_GO);
  } else {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
  }
}

void startRxNow(uint8_t out) {
  gatewayOutputMode = out;
  selectedOutputMode = out;
  saveControlModeAndOutput(MODE_LORA_GATEWAY, out);
  controlMode = MODE_LORA_GATEWAY;
  selectedMode = MODE_LORA_GATEWAY;
  modeConfigured = true;

  String msg = String("RX -> ") + String(outputFullLabel(out));
  showSimpleMessage("Mode saved", msg.c_str(), 500);

  if (beginRegionSelectIfNeeded()) return;

  bool ready = false;
  if (out == OUT_OSC) {
    // Explicit first-time setup path for RX->OSC:
    // 1) start LoRa receiver, 2) try saved WiFi briefly, 3) if missing,
    // open the web panel on our own AP.
    stopBLEMode();
    bool radioOk = initLoRa();
    WiFi.mode(WIFI_STA);
    if (WiFi.status() != WL_CONNECTED) {
      bool quickConnect = connectWiFiWithDisplay(false);
      // configureWiFi() blocks until the portal finishes (connected,
      // cancelled, or timed out) - its return value IS the real answer,
      // not just "the user is somewhere else now".
      if (!quickConnect) quickConnect = configureWiFi(false);
    }
    gatewayWifiReady = (WiFi.status() == WL_CONNECTED);
    if (gatewayWifiReady) udp.begin(0);
    ready = radioOk && gatewayWifiReady;
  } else {
    ready = initSelectedMode(false);
  }

  if (ready) {
    setScreen(SCREEN_GO);
  } else {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
  }
}

void restartIntoMode(uint8_t mode) {
  // v11: switch mode in-place. No forced reboot unless user chooses Reboot.
  if (mode == MODE_LORA_GATEWAY) {
    selectedOutputMode = gatewayOutputMode;
    setScreen(SCREEN_OUTPUT_SELECT);
    return;
  }
  saveControlMode(mode);
  controlMode = (ControlMode)mode;
  selectedMode = (ControlMode)mode;
  modeConfigured = true;
  showSimpleMessage("Mode saved", modeLabel(mode), 500);
  if (beginRegionSelectIfNeeded()) return;
  bool ready = initSelectedMode(mode == MODE_OSC_WIFI);
  if (mode == MODE_LORA_REMOTE && ready) {
    selectedPeerIndex = 0;
    setScreen(SCREEN_PAIR_SELECT);
  } else {
    setScreen(ready ? SCREEN_GO : SCREEN_NO_CONNECTION);
    messageTime = millis();
  }
}

void restartIntoRxOutput(uint8_t out) {
  // v11: change RX output in-place. No forced reboot.
  saveControlModeAndOutput(MODE_LORA_GATEWAY, out);
  gatewayOutputMode = out;
  selectedOutputMode = out;
  controlMode = MODE_LORA_GATEWAY;
  selectedMode = MODE_LORA_GATEWAY;
  modeConfigured = true;
  showSimpleMessage("RX output", outputFullLabel(out), 500);
  if (beginRegionSelectIfNeeded()) return;
  bool ready = false;
  if (out == OUT_OSC) {
    // Explicit setup path when switching RX output to OSC from the menu.
    stopBLEMode();
    bool radioOk = initLoRa();
    WiFi.mode(WIFI_STA);
    if (WiFi.status() != WL_CONNECTED) {
      bool quickConnect = connectWiFiWithDisplay(false);
      if (!quickConnect) quickConnect = configureWiFi(false);
    }
    gatewayWifiReady = (WiFi.status() == WL_CONNECTED);
    if (gatewayWifiReady) udp.begin(0);
    ready = radioOk && gatewayWifiReady;
  } else {
    ready = initSelectedMode(false);
  }
  setScreen(ready ? SCREEN_GO : SCREEN_NO_CONNECTION);
  messageTime = millis();
}

void afterBoot() {
  DBGLN("[BOOT] afterBoot()");

  // Emergency mode selector: hold the hardware button while booting.
  // This is the second way to change mode if the saved mode is inconvenient.
  if (digitalRead(BUTTON_PIN) == LOW) {
    selectedMode = modeConfigured ? controlMode : MODE_OSC_WIFI;
    setScreen(SCREEN_MODE_SELECT);
    drawModeSelect();
    return;
  }

  if (!modeConfigured) {
    selectedMode = MODE_OSC_WIFI;
    setScreen(SCREEN_MODE_SELECT);
    drawModeSelect();
    return;
  }

  DBG("[MODE] saved: "); DBGLN(modeLabel(controlMode));

  if (beginRegionSelectIfNeeded()) return;

  // Saved mode must boot fast. Do not open long WiFi portals automatically.
  // If WiFi is missing, show NO WIFI; user can click retry or open menu -> WiFi Setup.
  bool ready = initSelectedMode(false);

  // If the saved mode is LoRa TX and no RX is paired yet, go straight to Pair RX.
  if (controlMode == MODE_LORA_REMOTE && pairedRxId == 0 && ready) {
    selectedPeerIndex = 0;
    setScreen(SCREEN_PAIR_SELECT);
    drawPairSelect();
    return;
  }

  if (ready) setScreen(SCREEN_GO);
  else {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
  }
}

// ============================================================================
// Actions
// ============================================================================
bool isConnectionReady() {
  if (controlMode == MODE_OSC_WIFI) return WiFi.status() == WL_CONNECTED;
  if (controlMode == MODE_BLE_HID) return bleConnected;
  if (controlMode == MODE_LORA_REMOTE) return loraInitialized;
  if (controlMode == MODE_LORA_GATEWAY) {
    return loraInitialized;
  }
  return false;
}

void performGO() {
  if (rangeTestIsActive()) rangeTestStopNow(RT_REASON_USER_STOP);
  DBGLN("[ACTION] GO");

  if (!isConnectionReady()) {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
    return;
  }

  if (controlMode == MODE_OSC_WIFI) {
    sendOSC(config.osc_address);
    ackOk = true;
  } else if (controlMode == MODE_BLE_HID) {
    sendKeyPress(goKeyCode);
    ackOk = true;
  } else if (isLoRaRemote()) {
    // 3 initial copies plus background ACK retries; ackOk becomes true on gateway ACK.
    waitingForAck = false;
    ackOk = false;
    sendCommand(PKT_GO, pairedRxId ? pairedRxId : 0xFFFFFFFF);
  } else if (isLoRaGateway()) {
    emitGatewayAction(PKT_GO, deviceId);
    ackOk = true;
  }

  blinkLedOnce();
  setScreen(SCREEN_GO_SENT);
  messageTime = millis();
}

void performPanic() {
  if (rangeTestIsActive()) rangeTestStopNow(RT_REASON_USER_STOP);
  DBGLN("[ACTION] PANIC");

  if (!isConnectionReady()) {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
    return;
  }

  if (controlMode == MODE_OSC_WIFI) {
    sendOSC(config.panic_address);
    ackOk = true;
  } else if (controlMode == MODE_BLE_HID) {
    sendKeyPress(panicKeyCode);
    ackOk = true;
  } else if (isLoRaRemote()) {
    // 3 initial copies plus background ACK retries; ackOk becomes true on gateway ACK.
    waitingForAck = false;
    ackOk = false;
    sendCommand(PKT_PANIC, pairedRxId ? pairedRxId : 0xFFFFFFFF);
  } else if (isLoRaGateway()) {
    emitGatewayAction(PKT_PANIC, deviceId);
    ackOk = true;
  }

  blinkLedOnce();
  setScreen(SCREEN_PANIC_SENT);
  messageTime = millis();
}

void powerOffDevice() {
  showSimpleMessage("Power Off", "press RESET to wake", 700);

  // Stop active radios before sleep. The physical RESET button is the normal wake path.
  stopBLEMode();
  stopLoRa();
  WiFi.disconnect(true, true);
  WiFi.mode(WIFI_OFF);

  ledWrite(false);
  display.clearDisplay();
  display.display();
  display.ssd1306_command(SSD1306_DISPLAYOFF);

  // The hold action fires while the button is still down: wait for release,
  // otherwise ext0 (wake on LOW) would wake us up immediately.
  while (digitalRead(BUTTON_PIN) == LOW) delay(10);

  // Keep the BOOT/user button as an optional wake source as well.
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BUTTON_PIN, 0);
  delay(100);
  esp_deep_sleep_start();
}

void handleMenuSelect() {
  uint8_t item = activeMenuItem();

  switch (item) {
    case MENU_MODE:
      selectedMode = controlMode;
      setScreen(SCREEN_MODE_SELECT);
      drawModeSelect();
      break;

    case MENU_SETUP:
      if (controlMode == MODE_OSC_WIFI || (controlMode == MODE_LORA_GATEWAY && outputWantsOsc())) {
        bool ok = configureWiFi(false);  // blocking WiFiManager portal
        setScreen(ok ? SCREEN_GO : SCREEN_NO_CONNECTION);
        messageTime = millis();
      } else {
        setScreen(SCREEN_MODE_INFO);
      }
      break;

    case MENU_STATUS:
      previousScreen = SCREEN_MENU;
      setScreen(SCREEN_STATUS);
      break;

    case MENU_LORA_FREQ:
      cycleFrequency();
      setScreen(SCREEN_MENU);
      break;

    case MENU_REGION:
      selectedRegion = radioCfg.region;
      previousScreen = SCREEN_MENU;
      setScreen(SCREEN_REGION_SELECT);
      break;

    case MENU_SPECTRUM:
      enterSpectrum();
      setScreen(SCREEN_SPECTRUM);
      break;

    case MENU_WEB:
      startWebSetup();
      setScreen(SCREEN_WEB_SETUP);
      break;

    case MENU_GO_KEY:
      cycleGoKey();
      setScreen(SCREEN_MENU);
      break;

    case MENU_PANIC_KEY:
      cyclePanicKey();
      setScreen(SCREEN_MENU);
      break;

    case MENU_PAIR:
      selectedPeerIndex = 0;
      setScreen(SCREEN_PAIR_SELECT);
      break;

    case MENU_OUTPUT:
      selectedOutputMode = gatewayOutputMode;
      setScreen(SCREEN_OUTPUT_SELECT);
      break;

    case MENU_RESET:
      factoryReset();
      break;

    case MENU_POWER_OFF:
      powerOffDevice();
      break;

    case MENU_BACK:
      setScreen(SCREEN_GO);
      break;
  }
}

// v16.4: hold-to-select actions fire while the button is held (like PANIC),
// with a progress bar on screen. No extra confirmation screens.
void handleModeSelectHold() {
  if (!modeConfigured) {
    startModeNow(selectedMode);
  } else if (selectedMode == controlMode) {
    if (selectedMode == MODE_LORA_GATEWAY) {
      selectedOutputMode = gatewayOutputMode;
      setScreen(SCREEN_OUTPUT_SELECT);
    } else {
      setScreen(SCREEN_MENU);
    }
  } else {
    // Getting here already took a deliberate hold; that IS the confirmation.
    restartIntoMode(selectedMode);
  }
}

void handleOutputSelectHold() {
  if (!modeConfigured || controlMode != MODE_LORA_GATEWAY) {
    startRxNow(selectedOutputMode);
  } else {
    restartIntoRxOutput(selectedOutputMode);
  }
}

void handlePairSelectHold() {
  int count = discoveredPeerCount();
  if (count > 0) {
    int idx = discoveredIndexByVisibleOrder(selectedPeerIndex);
    if (idx >= 0) savePairedRxId(discoveredPeers[idx].id);
    showSimpleMessage("RX paired", peerTargetString().c_str(), 800);
  } else {
    savePairedRxId(0);
    showSimpleMessage("Pair cleared", "Target: ANY", 800);
  }
  setScreen(SCREEN_GO);
}

void confirmRegionSelection() {
  radioCfg.region = selectedRegion;
  radioCfg.chan = 0;
  radioCfg.tuneKhz = 0;
  applyRadioFreq();
  regionConfigured = true;
  saveRadioConfig();
  if (previousScreen == SCREEN_MENU) {
    restartLoRa();
    showSimpleMessage("Region saved", currentRegion().name, 600);
    setScreen(SCREEN_MENU);
    return;
  }
  // Region chosen before first LoRa start: now bring up LoRa and mode outputs.
  bool ready = initSelectedMode(false);
  showSimpleMessage("Region saved", currentRegion().name, 600);
  if (ready && isLoRaRemote()) {
    selectedPeerIndex = 0;
    setScreen(SCREEN_PAIR_SELECT);
  } else if (ready && isLoRaGateway() && outputWantsOsc() && WiFi.status() != WL_CONNECTED) {
    // Click retries with WiFiManager portal; hold opens the menu (Web Setup etc.).
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
  } else if (ready) {
    setScreen(SCREEN_GO);
  } else {
    setScreen(SCREEN_NO_CONNECTION);
    messageTime = millis();
  }
}

void retryConnection() {
  if (controlMode == MODE_OSC_WIFI) {
    bool ok = connectWiFiWithDisplay(true);
    setScreen(ok ? SCREEN_GO : SCREEN_NO_CONNECTION);
    messageTime = millis();
  } else if (controlMode == MODE_BLE_HID) {
    startBLEMode();
    setScreen(bleConnected ? SCREEN_GO : SCREEN_NO_CONNECTION);
    messageTime = millis();
  } else if (isLoRaRemote()) {
    if (!loraInitialized) initLoRa();
    sendPacket(PKT_PING, pairedRxId ? pairedRxId : 0xFFFFFFFF, 0);
    setScreen(SCREEN_GO);
  } else if (isLoRaGateway()) {
    if (!loraInitialized) initLoRa();
    if (outputWantsOsc() && WiFi.status() != WL_CONNECTED) connectWiFiWithDisplay(true);
    if (outputWantsBle()) startBLEMode();
    setScreen(loraInitialized ? SCREEN_GO : SCREEN_NO_CONNECTION);
  }
}
