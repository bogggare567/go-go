// GO-GO — theatre remote (Heltec WiFi LoRa 32 V3)
// v16: split the v15 monolith into modules 1:1, then re-applied the June
//      review fixes: no NVS write per packet (counter block reservation),
//      GO/PANIC sent 3x with shared counter bypassing the heartbeat throttle,
//      uint16 counter-wraparound-safe dedupe, calibrated battery ADC,
//      silent WiFi reconnect in loop, Reboot menu item renamed to Power Off.
// Modules: config.h (types/pins/state), util, settings, battery, osc_wifi,
// ble_hid, radio, modes, ui_screens. This file owns global state + setup/loop.
// v15: replace menu Reboot with Power Off, force RX->OSC WiFi setup, improve LED diagnostics.
// Goals: keep proven WiFi/OSC and BLE/HID, remove USB user mode,
// make LoRa TX/RX link state obvious on OLED and LED, avoid automatic
// long WiFi portals, and keep LoRa commands reliable via ACK retries without blocking GO.

#include "gogo.h"

// ============================================================================
// Global objects
// ============================================================================
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RST);
Preferences prefs;
WiFiUDP udp;
SX1262 lora = new Module(PIN_LORA_NSS, PIN_LORA_DIO1, PIN_LORA_RST, PIN_LORA_BUSY);

// ============================================================================
// Global state
// ============================================================================
OscConfig config;
RadioConfig radioCfg;
char wifiSsid[33] = "";
char wifiPass[65] = "";

uint8_t gatewayOutputMode = OUT_BLE;
uint8_t selectedOutputMode = OUT_BLE;

ControlMode controlMode = MODE_OSC_WIFI;
ControlMode selectedMode = MODE_OSC_WIFI;
bool modeConfigured = false;

Screen currentScreen = SCREEN_BOOT;
Screen previousScreen = SCREEN_GO;
unsigned long screenChangedAt = 0;

uint8_t currentMenuIndex = 0;
int menuScroll = 0;

bool buttonPressed = false;
bool longActionFired = false;
unsigned long pressStart = 0;
unsigned long lastScreenUpdate = 0;

static bool debouncedButton = false;
static uint32_t debEdgeStartAt = 0;
bool debEdgePending = false;
static uint32_t lastPinSampleAt = 0;
uint32_t lastButtonReleaseRawMs = 0;
static bool prevRawPinPressed = false;

static inline uint32_t msSince32(uint32_t nowMs, unsigned long prevMs) {
  return (uint32_t)(nowMs - (uint32_t)prevMs);
}

unsigned long lastShortPressTime = 0;
int shortPressCount = 0;
unsigned long messageTime = 0;

bool batteryPresent = false;
int batteryPercent = 0;
unsigned long lastBatteryRead = 0;

unsigned long lastLedToggle = 0;
bool ledState = false;
LedMode ledMode = LED_OFF;
LedMode lastAppliedLedMode = LED_OFF;
unsigned long lastLedModeUpdate = 0;

NimBLEHIDDevice *hid = nullptr;
NimBLECharacteristic *inputKeyboard = nullptr;
NimBLEServer *bleServer = nullptr;
bool bleStarted = false;
bool bleConnected = false;
volatile bool bleConnectionChanged = false;
uint8_t goKeyCode = 0x2C;     // Space
uint8_t panicKeyCode = 0x29;  // Esc

volatile bool loraEventFlag = false;
bool loraInitialized = false;
bool loraInitFailed = false;
uint32_t deviceId = 0;
LoRaPacket lastPacket = {};

bool linkOK = false;
unsigned long lastLinkSeen = 0;
unsigned long lastPingTime = 0;
unsigned long lastBeaconTime = 0;

uint32_t lastPeerId = 0;
int16_t lastPeerRssi = 0;
float lastPeerSnr = 0.0f;
uint32_t rxPacketCount = 0;
uint32_t txPacketCount = 0;
unsigned long lastTxTimestamp = 0;
uint8_t lastRxCommand = 0;
unsigned long lastCommandSeen = 0;

bool waitingForAck = false;
bool ackOk = false;
uint8_t pendingCommand = 0;
uint32_t pendingTarget = 0xFFFFFFFF;
int retryCount = 0;
unsigned long lastTxTime = 0;

bool gatewayWifiReady = false;

DiscoveredPeer discoveredPeers[6];
uint8_t selectedPeerIndex = 0;
uint32_t pairedRxId = 0;   // 0 = ANY RX on this channel

bool regionConfigured = false;
uint8_t selectedRegion = 0;
bool freqAuto = true;   // Auto by default: RX picks the channel, TX follows
uint8_t spectrumLevels[64] = {0};
uint8_t spectrumPos = 0;

// ============================================================================
// Setup / Loop
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(180);
  DBGLN("\n[BOOT] GO-GO Universal v15 poweroff-wifi-led-fix");

  // Never let the WiFi stack store its own copy of credentials: the network
  // must come exclusively from our Preferences (factory reset really resets).
  WiFi.persistent(false);

  VextON();
  delay(100);

  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    for (;;) {}
  }
  display.clearDisplay();
  display.display();

  pinMode(BUTTON_PIN, INPUT_PULLUP);
  debouncedButton = (digitalRead(BUTTON_PIN) == LOW);
  prevRawPinPressed = debouncedButton;
  lastPinSampleAt = (uint32_t)millis();
  lastButtonReleaseRawMs = lastPinSampleAt;
  debEdgePending = false;
  debEdgeStartAt = 0;
  pinMode(GO_LED_PIN, OUTPUT);
  pinMode(PIN_BATTERY_CTRL, OUTPUT);
  ledWrite(false);
  digitalWrite(PIN_BATTERY_CTRL, LOW);

  analogReadResolution(12);

  uint64_t mac = ESP.getEfuseMac();
  deviceId = hardwareId32();

  loadOscConfig();
  loadControlMode();
  loadRadioConfig();
  loadPairedRxId();

  updateBattery();
  lastBatteryRead = millis();

  setScreen(SCREEN_BOOT);
  startBootAnimation();
}

#if DEBUG_SERIAL
// Debug console (DEBUG_SERIAL builds only): drive the device over USB for
// hardware-in-the-loop testing without touching the button.
//   g=GO  p=PANIC  w=Web Setup  o=WiFi Setup portal  s=status  e=spectrum  q=wifi scan  r=reboot
void debugConsole() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    switch (c) {
      case 'g': performGO(); break;
      case 'p': performPanic(); break;
      case 'w': startWebSetup(); setScreen(SCREEN_WEB_SETUP); break;
      case 'o': connectWiFiWithDisplay(true); break;
      case 'r': ESP.restart(); break;
      case 's':
        Serial.printf("[DBG] mode=%s screen=%d freq=%.2f auto=%d region=%s ble=%d wifi=%d ip=%s heap=%u\n",
                      modeLabel(controlMode), (int)currentScreen, radioCfg.freq,
                      (int)freqAuto, currentRegion().name, (int)bleConnected,
                      WiFi.status() == WL_CONNECTED, WiFi.localIP().toString().c_str(),
                      (unsigned)ESP.getFreeHeap());
        break;
      case 'e': {  // sweep the LoRa band once and dump RSSI per grid bin
        bool wasInit = loraInitialized;
        if (!wasInit) initLoRa();
        Serial.printf("[SPECTRUM] region=%s %.1f-%.1f MHz\n",
                      currentRegion().name, currentRegion().scanFrom, currentRegion().scanTo);
        for (uint8_t i = 0; i < gridCount(); i++) {
          lora.standby();
          setLoraFrequencyMhz(gridFreq(i));
          lora.startReceive();
          float worst = -200.0f;
          for (int k = 0; k < 3; k++) {
            delay(4);
            float r = lora.getRSSI(false);
            if (r > worst) worst = r;
          }
          Serial.printf("[SPECTRUM] %.2f MHz  %.0f dBm\n", gridFreq(i), worst);
        }
        lora.standby();
        setLoraFrequencyMhz(radioCfg.freq);
        if (wasInit) lora.startReceive(); else stopLoRa();
        break;
      }
      case 'q': {  // scan 2.4 GHz networks and dump over serial
        bool wifiWasOff = (WiFi.getMode() == WIFI_OFF);
        Serial.println("[WSCAN] scanning...");
        int n = WiFi.scanNetworks();
        for (int i = 0; i < n; i++) {
          Serial.printf("[WSCAN] %-24s ch%-2d %d dBm %s\n",
                        WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i),
                        WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "open" : "sec");
        }
        WiFi.scanDelete();
        if (wifiWasOff) WiFi.mode(WIFI_OFF);
        break;
      }
      default: break;
    }
  }
}
#endif

void loop() {
  uint32_t now = (uint32_t)millis();

#if DEBUG_SERIAL
  debugConsole();
#endif

  if (currentScreen == SCREEN_BOOT) {
    updateBootAnimation();
    return;
  }

  // Live priority: button and critical command timers run first in every loop pass,
  // before HTTP web polling, radio RX/TX and screen redraws.

  // Debounce GPIO0 (edge-anchored at midpoint of the last sample interval):
  // confirm after 20 ms once the pin sits at the new level, and discard short noise
  // bursts that settle back to the old level within 40 ms.
  uint32_t prevPinSampleAt = lastPinSampleAt;
  now = (uint32_t)millis();
  bool rawNowPressed = (digitalRead(BUTTON_PIN) == LOW);
  if (rawNowPressed && rangeTestIsActive()) rangeTestStopNow(RT_REASON_BUTTON);
  lastPinSampleAt = now;
  if (rawNowPressed != prevRawPinPressed) {
    prevRawPinPressed = rawNowPressed;
    if (!rawNowPressed) lastButtonReleaseRawMs = now;
  }
  bool debEdgeFired = false;
  uint32_t debEventEdgeAt = 0;
  if (!debEdgePending && rawNowPressed != debouncedButton) {
    debEdgePending = true;
    // Edge happened inside [prevPinSampleAt, now]; midpoint stays accurate across blocking gaps.
    debEdgeStartAt = prevPinSampleAt + ((uint32_t)(now - prevPinSampleAt) >> 1);
  }
  if (debEdgePending) {
    uint32_t dt = msSince32(now, debEdgeStartAt);
    if (dt >= BUTTON_DEBOUNCE_MS && rawNowPressed != debouncedButton) {
      debouncedButton = rawNowPressed;
      debEventEdgeAt = debEdgeStartAt;
      debEdgeFired = true;
      debEdgePending = false;
    } else if (dt >= (BUTTON_DEBOUNCE_MS * 2)) {
      debEdgePending = false;
    }
  }

  bool state = debouncedButton;

  if (state && !buttonPressed) {
    buttonPressed = true;
    longActionFired = false;
    pressStart = debEdgeFired ? debEventEdgeAt : now;
  }

  // v16.4: ALL hold actions fire while the button is still held (like PANIC
  // always did), paired with the on-screen progress bar. Release after a
  // fired hold is ignored, so it never turns into an accidental click.
  if (state && buttonPressed && !longActionFired) {
    uint32_t held = msSince32(now, pressStart);

    if ((currentScreen == SCREEN_GO || currentScreen == SCREEN_LORA_LINK_OK) &&
        held >= PANIC_HOLD_MS) {
      longActionFired = true;
      shortPressCount = 0;
      performPanic();
    } else if (held >= HOLD_SELECT_MS) {
      switch (currentScreen) {
        case SCREEN_MODE_SELECT:   longActionFired = true; handleModeSelectHold(); break;
        case SCREEN_OUTPUT_SELECT: longActionFired = true; handleOutputSelectHold(); break;
        case SCREEN_PAIR_SELECT:   longActionFired = true; handlePairSelectHold(); break;
        case SCREEN_REGION_SELECT: longActionFired = true; confirmRegionSelection(); break;
        case SCREEN_MENU:          longActionFired = true; handleMenuSelect(); break;
        case SCREEN_STATUS:        longActionFired = true; setScreen(SCREEN_GO); break;
        case SCREEN_MODE_INFO:     longActionFired = true; setScreen(SCREEN_GO); break;
        case SCREEN_LORA_SEARCH:
        case SCREEN_LORA_LINK_LOST:
        case SCREEN_NO_CONNECTION:
          longActionFired = true;
          previousScreen = currentScreen;
          currentMenuIndex = 0;
          menuScroll = 0;
          setScreen(SCREEN_MENU);
          break;
        default:
          break;
      }
    }
  }

  if (!state && buttonPressed) {
    uint32_t releaseEdgeAt = debEdgeFired ? debEventEdgeAt : now;
    uint32_t dur = msSince32(releaseEdgeAt, pressStart);
    buttonPressed = false;
    DBG("[BTN] release dur="); DBGLN(dur);

    if (longActionFired) {
      longActionFired = false;
      return;
    }

    if (currentScreen == SCREEN_MODE_SELECT) {
      if (dur < HOLD_SELECT_MS) {
        selectedMode = (ControlMode)nextMode(selectedMode);
        drawModeSelect();
      }
    }

    else if (currentScreen == SCREEN_OUTPUT_SELECT) {
      if (dur < HOLD_SELECT_MS) {
        selectedOutputMode = nextOutput(selectedOutputMode);
        drawOutputSelect();
      }
    }

    else if (currentScreen == SCREEN_PAIR_SELECT) {
      if (dur < HOLD_SELECT_MS) {
        int count = discoveredPeerCount();
        if (count > 0) selectedPeerIndex = (selectedPeerIndex + 1) % count;
        drawPairSelect();
      }
    }

    else if (currentScreen == SCREEN_REGION_SELECT) {
      if (dur < HOLD_SELECT_MS) {
        selectedRegion = (uint8_t)((selectedRegion + 1) % regionCount());
        drawRegionSelect();
      }
    }

    else if (currentScreen == SCREEN_SPECTRUM) {
      if (dur < HOLD_SELECT_MS) {
        exitSpectrum();
        currentMenuIndex = 0;
        menuScroll = 0;
        setScreen(SCREEN_MENU);
      }
    }

    else if (currentScreen == SCREEN_WEB_SETUP) {
      if (dur < HOLD_SELECT_MS) {
        stopWebSetup();
        setScreen(SCREEN_GO);
      }
    }

    else if (currentScreen == SCREEN_GO || currentScreen == SCREEN_GO_SENT || currentScreen == SCREEN_PANIC_SENT) {
      if (dur < PANIC_HOLD_MS) {
        shortPressCount++;
        lastShortPressTime = releaseEdgeAt;
        // Open MENU immediately on the third fast click; do not wait for timeout.
        if (shortPressCount >= MENU_CLICK_COUNT) {
          shortPressCount = 0;
          previousScreen = currentScreen;
          currentMenuIndex = 0;
          menuScroll = 0;
          setScreen(SCREEN_MENU);
        }
      }
    }

    else if (currentScreen == SCREEN_STATUS) {
      if (dur < HOLD_SELECT_MS) {
        previousScreen = SCREEN_STATUS;
        currentMenuIndex = 0;
        menuScroll = 0;
        setScreen(SCREEN_MENU);
      }
    }

    else if (currentScreen == SCREEN_MENU) {
      if (dur < HOLD_SELECT_MS) {
        int count = activeMenuCount();
        currentMenuIndex = (currentMenuIndex + 1) % count;
      }
    }

    else if (currentScreen == SCREEN_MODE_INFO) {
      if (dur < HOLD_SELECT_MS) setScreen(SCREEN_MENU);
    }

    else if (currentScreen == SCREEN_LORA_LINK_OK) {
      if (dur < PANIC_HOLD_MS) {
        shortPressCount++;
        lastShortPressTime = releaseEdgeAt;
        // Open MENU immediately on the third fast click; do not wait for timeout.
        if (shortPressCount >= MENU_CLICK_COUNT) {
          shortPressCount = 0;
          previousScreen = currentScreen;
          currentMenuIndex = 0;
          menuScroll = 0;
          setScreen(SCREEN_MENU);
        }
      }
    }

    else if (currentScreen == SCREEN_LORA_SEARCH || currentScreen == SCREEN_LORA_LINK_LOST) {
      if (dur < HOLD_SELECT_MS) {
        retryConnection();
      }
    }

    else if (currentScreen == SCREEN_NO_CONNECTION) {
      if (dur < HOLD_SELECT_MS) {
        retryConnection();
      }
    }
  }

  // Short-click resolver runs AFTER press/release accounting on this pass so a release
  // being confirmed now is never pre-empted by a stale click count flush.
  // 1 click = GO, fast 3+ clicks = MENU. Never flush a pending click while the
  // finger is down (raw or filtered) on the next click of a sequence.
  if (shortPressCount > 0 && !debouncedButton && !rawNowPressed &&
      msSince32((uint32_t)millis(), lastShortPressTime) >= SHORT_PRESS_TIMEOUT) {
    if (currentScreen == SCREEN_GO || currentScreen == SCREEN_LORA_LINK_OK ||
        currentScreen == SCREEN_GO_SENT || currentScreen == SCREEN_PANIC_SENT) {
      if (shortPressCount >= MENU_CLICK_COUNT) {
        previousScreen = currentScreen;
        currentMenuIndex = 0;
        menuScroll = 0;
        setScreen(SCREEN_MENU);
      } else if (shortPressCount == 1) {
        performGO();
      }
      // 2 clicks are intentionally ignored to avoid accidental commands.
    }
    shortPressCount = 0;
  }

  // performGO() above blocks for LoRa airtime; refresh now before screen/ACK timers.
  now = (uint32_t)millis();
  // Confirmation screen returns to GO after MESSAGE_DURATION even while ACK retries
  // continue in the background, so the next cue is never blocked by the overlay screen.
  if ((currentScreen == SCREEN_GO_SENT || currentScreen == SCREEN_PANIC_SENT) &&
      (msSince32(now, messageTime) >= MESSAGE_DURATION)) {
    setScreen(SCREEN_GO);
  }

  // Safety net only: retryPendingAck() finishes long before 4.5 s and never jumps
  // to SCREEN_NO_CONNECTION for a single command ACK timeout (heartbeats own link state).
  if (waitingForAck && msSince32(now, messageTime) >= 4500) {
    waitingForAck = false;
    ackOk = false;
  }

  now = (uint32_t)millis();

  webLoop();

  if (msSince32(now, lastBatteryRead) >= BATTERY_READ_INTERVAL) {
    lastBatteryRead = now;
    updateBattery();
  }

  // Silent WiFi reconnect for OSC outputs: no captive portal, no UI blocking.
  // Paused while the setup AP is up - reconnect() would abort the scan/join
  // the user is doing on the onboarding page.
  static unsigned long lastWifiRetry = 0;
  if ((controlMode == MODE_OSC_WIFI || (controlMode == MODE_LORA_GATEWAY && outputWantsOsc())) &&
      !webApActive() && wifiSsid[0] &&
      WiFi.status() != WL_CONNECTED && msSince32(now, lastWifiRetry) >= 15000) {
    lastWifiRetry = now;
    WiFi.reconnect();
  }

  // Runtime mode checks
  if (bleOutputActive() && bleServer != nullptr) {
    bool newBleState = (bleServer->getConnectedCount() > 0);
    if (newBleState != bleConnected) {
      bleConnected = newBleState;
      bleConnectionChanged = true;
      if (!bleConnected) NimBLEDevice::startAdvertising();
    }
  }

  if (bleOutputActive() && bleConnectionChanged) {
    bleConnectionChanged = false;
    if (currentScreen == SCREEN_GO || currentScreen == SCREEN_STATUS || currentScreen == SCREEN_NO_CONNECTION) {
      // live redraw below
    }
  }

  if (currentScreen == SCREEN_SPECTRUM) {
    // The sweep retunes the radio constantly: pause normal LoRa traffic.
    spectrumSweepStep();
  } else {
    if (isLoRaMode() && loraInitialized && loraEventFlag) {
      processLoRaPacket();
    }

    if (isLoRaRemote()) {
      if (rangeTestIsActive()) serviceRangeTest();
      sendHeartbeat();
      retryPendingAck();
    }

    if (isLoRaGateway()) {
      sendGatewayBeacon();
      serviceGatewayAck();
      gatewayWifiReady = outputWantsOsc() && (WiFi.status() == WL_CONNECTED);
    }

    // Auto frequency: gateway watches the noise floor and hops when the
    // channel degrades (quiet link + cooldown); remote hunts for its master.
    radioAutoStep();
  }

  updateLoRaLinkScreen();
  now = (uint32_t)millis();
  if (msSince32(now, lastLedModeUpdate) >= 100) {
    lastLedModeUpdate = now;
    updateLedMode();
  }
  updateLed();

  // Live redraw (faster while the button is held, for the hold progress bar)
  if (msSince32(now, lastScreenUpdate) >= (buttonPressed ? 80UL : 200UL)) {
    lastScreenUpdate = now;

    switch (currentScreen) {
      case SCREEN_GO:
        drawGoScreen();
        break;
      case SCREEN_STATUS:
        drawStatusScreen();
        break;
      case SCREEN_MENU:
        drawMenu();
        break;
      case SCREEN_MODE_SELECT:
        drawModeSelect();
        break;
      case SCREEN_OUTPUT_SELECT:
        drawOutputSelect();
        break;
      case SCREEN_PAIR_SELECT:
        drawPairSelect();
        break;
      case SCREEN_LORA_SEARCH:
        drawLoraSearch();
        break;
      case SCREEN_LORA_LINK_OK:
        drawLoraLinkOK();
        break;
      case SCREEN_LORA_LINK_LOST:
        drawLoraLinkLost();
        break;
      case SCREEN_REGION_SELECT:
        drawRegionSelect();
        break;
      case SCREEN_SPECTRUM:
        drawSpectrum();
        break;
      case SCREEN_WEB_SETUP:
        drawWebSetup();
        break;
      case SCREEN_MODE_INFO:
        drawModeInfo();
        break;
      case SCREEN_GO_SENT:
        drawGoSent();
        break;
      case SCREEN_PANIC_SENT:
        drawPanicSent();
        break;
      case SCREEN_NO_CONNECTION:
        drawNoConnection();
        break;
      default:
        break;
    }
  }
}
