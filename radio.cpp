// GO-GO — radio module (split 1:1 from v15 monolith).
#include "gogo.h"

struct PeerState {
  uint32_t senderId;
  uint16_t lastCounter;
  uint32_t seenMask;       // sliding window: bit k = counter (lastCounter - k) already seen
  unsigned long lastSeen;
  bool used;
};
PeerState peerTable[8];

static bool peerAckCapable = false;
static uint8_t noAckCmdStreak = 0;
static const uint8_t LEGACY_NO_ACK_STREAK = 3;

void IRAM_ATTR loraSetFlag() {
  loraEventFlag = true;
}

// --- auto-frequency state (logic lives near the end of this file) ---
static uint8_t autoGridIdx = 0;
static bool searchActive = false;
static bool searchDwelling = false;
static uint8_t searchIdx = 0;
static unsigned long searchDwellStart = 0;
static float searchFreqNow = 0;
static bool spectrumActive = false;
static void tuneTo(float f);
static uint8_t pickCleanestBin();
static void masterAdoptBin(uint8_t idx);

String peerTargetString() {
  if (pairedRxId == 0) return String("ANY");
  return shortIdString(pairedRxId);
}

int discoveredPeerCount() {
  int n = 0;
  unsigned long now = millis();
  for (auto &p : discoveredPeers) {
    if (p.used && (now - p.lastSeen < 10000)) n++;
  }
  return n;
}

int discoveredIndexByVisibleOrder(int visibleIndex) {
  int n = 0;
  unsigned long now = millis();
  for (int i = 0; i < 6; i++) {
    if (discoveredPeers[i].used && (now - discoveredPeers[i].lastSeen < 10000)) {
      if (n == visibleIndex) return i;
      n++;
    }
  }
  return -1;
}

void rememberDiscoveredPeer(uint32_t id, int16_t rssi, float snr) {
  if (id == 0 || id == deviceId) return;
  unsigned long now = millis();

  for (auto &p : discoveredPeers) {
    if (p.used && p.id == id) {
      p.rssi = rssi;
      p.snr = snr;
      p.lastSeen = now;
      return;
    }
  }

  for (auto &p : discoveredPeers) {
    if (!p.used) {
      p.used = true;
      p.id = id;
      p.rssi = rssi;
      p.snr = snr;
      p.lastSeen = now;
      return;
    }
  }

  // Replace the oldest entry if the list is full.
  int oldest = 0;
  for (int i = 1; i < 6; i++) {
    if (discoveredPeers[i].lastSeen < discoveredPeers[oldest].lastSeen) oldest = i;
  }
  discoveredPeers[oldest] = {id, rssi, snr, now, true};
}

bool loraPeerFound() {
  if (!isLoRaMode() || !loraInitialized) return false;
  if (lastPeerId == 0) return false;
  if (millis() - lastLinkSeen > LINK_TIMEOUT) return false;
  if (isLoRaRemote() && pairedRxId != 0 && lastPeerId != pairedRxId) return false;
  return true;
}

// ============================================================================
// LoRa
// ============================================================================
bool isLoRaMode() {
  return controlMode == MODE_LORA_REMOTE || controlMode == MODE_LORA_GATEWAY;
}

bool isLoRaRemote() {
  return controlMode == MODE_LORA_REMOTE;
}

bool isLoRaGateway() {
  return controlMode == MODE_LORA_GATEWAY;
}

bool initLoRa() {
  rangeTestStopNow(RT_REASON_RESET);
  if (loraInitialized) return true;

  DBGLN("[LORA] begin");
#if defined(RADIOLIB_VERSION_MAJOR) && RADIOLIB_VERSION_MAJOR >= 8
  // RadioLib 8 uses ConfigLoRa_t with frequency/bandwidth in Hz (not MHz/kHz).
  ConfigLoRa_t cfg;
  cfg.frequency = (uint32_t)(radioCfg.freq * 1000000.0f + 0.5f);
  cfg.bandwidth = (uint32_t)(radioCfg.bw * 1000.0f + 0.5f);
  cfg.spreadingFactor = radioCfg.sf;
  cfg.codingRate = radioCfg.cr;
  cfg.syncWord = RADIOLIB_LORA_SYNC_WORD_PRIVATE;
  cfg.power = radioCfg.power;
  cfg.preambleLength = 8;
  int state = lora.begin(cfg);
#else
  int state = lora.begin(radioCfg.freq, radioCfg.bw, radioCfg.sf, radioCfg.cr);
#endif
  if (state != RADIOLIB_ERR_NONE) {
    DBG("[LORA] begin failed: ");
    DBGLN(state);
    loraInitialized = false;
    loraInitFailed = true;
    return false;
  }

  lora.setOutputPower(radioCfg.power);
  lora.setDio1Action(loraSetFlag);
  state = lora.startReceive();
  if (state != RADIOLIB_ERR_NONE) {
    DBG("[LORA] RX failed: ");
    DBGLN(state);
    loraInitialized = false;
    loraInitFailed = true;
    return false;
  }

  loraInitialized = true;
  loraInitFailed = false;
  lastLinkSeen = millis();

  // Auto frequency: the gateway (master) starts on the cleanest bin it can
  // find; remotes will locate it by scanning the same grid.
  if (freqAuto && isLoRaGateway()) {
    masterAdoptBin(pickCleanestBin());
  } else if (freqAuto && isLoRaRemote()) {
    searchActive = false;
    lastLinkSeen = 0;  // start the grid search on the first loop pass
  }
  peerAckCapable = false;
  noAckCmdStreak = 0;
  return true;
}

void stopLoRa() {
  rangeTestStopNow(RT_REASON_MODE);
  if (!loraInitialized) return;
  lora.sleep();
  loraInitialized = false;
  loraInitFailed = false;
}

void restartLoRa() {
  stopLoRa();
  delay(50);
  initLoRa();
}

bool canSendNow() {
  return (millis() - lastTxTimestamp) >= 100;
}

// Build and transmit one packet with an explicit counter value.
// The counter is NOT persisted here: loadRadioConfig() reserves a block on
// boot, so per-packet NVS writes (flash wear, TX latency) are avoided.
static bool transmitPacket(uint8_t type, uint32_t targetId, uint8_t ackCmd, uint16_t counter) {
  if (!loraInitialized) return false;
  lastTxTimestamp = millis();

  LoRaPacket p{};
  p.version = 1;
  p.type = type;
  p.senderId = deviceId;
  p.targetId = targetId;
  p.counter = counter;
  p.ackCommand = ackCmd;
  p.crc = crc16_ccitt((const uint8_t*)&p, offsetof(LoRaPacket, crc));

  int state = lora.transmit((uint8_t*)&p, sizeof(p));
  lora.startReceive();

  if (state != RADIOLIB_ERR_NONE) {
    DBG("[LORA] TX failed: ");
    DBGLN(state);
    return false;
  }

  txPacketCount++;
  return true;
}

bool sendPacket(uint8_t type, uint32_t targetId, uint8_t ackCmd) {
  if (!loraInitialized) return false;
  if (!canSendNow()) return false;
  return transmitPacket(type, targetId, ackCmd, radioCfg.counter++);
}

static uint16_t pendingCommandCounter = 0;

bool sendCommand(uint8_t type, uint32_t targetId) {
  // Command path: 3 immediate copies with one shared counter for low-latency first hit,
  // then background ACK retries in retryPendingAck() with the same counter if needed.
  if (!loraInitialized) return false;
  uint16_t counter = radioCfg.counter++;
  bool ok = false;
  for (int i = 0; i < 3; i++) {
    if (transmitPacket(type, targetId, 0, counter)) ok = true;
    if (i < 2) delay(8);
  }
  if (!peerAckCapable && noAckCmdStreak >= LEGACY_NO_ACK_STREAK) {
    // Peer never ACKs (legacy v16.20 gateway): keep pure legacy 3-copy burst and
    // do not flood the half-duplex channel with retries that also deafen us to PONG.
    waitingForAck = false;
    ackOk = ok;
    retryCount = 0;
    return ok;
  }
  waitingForAck = ok;
  ackOk = false;
  pendingCommand = type;
  pendingTarget = targetId;
  pendingCommandCounter = counter;
  retryCount = 0;
  lastTxTime = (unsigned long)millis();
  return ok;
}

// ---------------------------------------------------------------------------
// Service range/response tester: isolated packet types, static memory only.
// Never touches combat dedupe (acceptNewPacket only runs for PKT_GO/PKT_PANIC),
// never advances radioCfg.counter, never calls emitGatewayAction/OSC/HID output.
// ---------------------------------------------------------------------------
static bool rtActive = false;
static bool rtProbeInFlight = false;
static uint8_t rtTargetN = 0;
static uint8_t rtDone = 0;
static uint8_t rtOkCount = 0;
static uint16_t rtSeqCounter = 0;
static uint8_t rtCurrentSeq8 = 0;
static uint32_t rtProbeStartMs = 0;
static uint32_t rtLastTxStartMs = 0;
static uint32_t rtSessionStartMs = 0;
static uint32_t rtLastProgressMs = 0;
static uint32_t rtRttBuf[RANGE_TEST_MAX_N];
static uint32_t rtMedRttMs = 0, rtMinRttMs = 0, rtMaxRttMs = 0;
static int16_t rtLastRssi = 0, rtLastGwRssi = 0;
static int16_t rtLastSnrQ = 0, rtLastGwSnrQ = 0;  // quarter-dB units (exact RadioLib SNR resolution)
static bool rtHasMetrics = false;
static uint32_t rtResultId = 0;
static uint8_t rtReason = RT_REASON_NONE;

static void formatQ4Signed(char* dst, size_t cap, int16_t q4) {
  int v = (int)q4;
  if (v < 0) v = -v;
  snprintf(dst, cap, "%s%d.%02d", q4 < 0 ? "-" : "", v / 4, (v % 4) * 25);
}

bool rangeTestTimeoutExpired(uint32_t nowMs, uint32_t sessionStartMs, uint32_t lastProgressMs) {
  return (uint32_t)(nowMs - sessionStartMs) >= RANGE_TEST_IDLE_TIMEOUT_MS ||
         (uint32_t)(nowMs - lastProgressMs) >= RANGE_TEST_NO_PROGRESS_TIMEOUT_MS;
}

bool rangeTestIsActive() { return rtActive; }

void rangeTestStopNow(uint8_t reason) {
  if (reason != RT_REASON_RESET) {
    if (reason != RT_REASON_MODE || rtActive) rtReason = reason;
  } else {
    rtReason = RT_REASON_NONE;
  }
  rtActive = false;
  rtProbeInFlight = false;
  if (reason == RT_REASON_RESET) {
    rtTargetN = 0; rtDone = 0; rtOkCount = 0; rtHasMetrics = false;
  }
}

static void rangeTestFinishRun() {
  uint32_t tmp[RANGE_TEST_MAX_N];
  for (uint8_t i = 0; i < rtOkCount; i++) tmp[i] = rtRttBuf[i];
  for (uint8_t i = 1; i < rtOkCount; i++) {
    uint32_t v = tmp[i];
    int j = (int)i - 1;
    while (j >= 0 && tmp[j] > v) { tmp[j + 1] = tmp[j]; j--; }
    tmp[j + 1] = v;
  }
  if (rtOkCount > 0) {
    rtMinRttMs = tmp[0];
    rtMaxRttMs = tmp[rtOkCount - 1];
    rtMedRttMs = (rtOkCount & 1) ? tmp[rtOkCount / 2]
                                 : (uint32_t)(((uint64_t)tmp[rtOkCount / 2 - 1] + tmp[rtOkCount / 2] + 1ULL) / 2ULL);
  } else {
    rtMinRttMs = rtMaxRttMs = rtMedRttMs = 0;
  }
  rtActive = false;
  rtProbeInFlight = false;
  rtReason = RT_REASON_DONE;
  rtResultId++;
}

bool rangeTestStart(uint8_t totalProbes) {
  if (totalProbes == 0 || totalProbes > RANGE_TEST_MAX_N) return false;
  if (!loraInitialized || controlMode != MODE_LORA_REMOTE || spectrumActive || waitingForAck) return false;
  if (pairedRxId == 0) return false;
  uint32_t now = (uint32_t)millis();
  memset(rtRttBuf, 0, sizeof(rtRttBuf));
  rtTargetN = totalProbes;
  rtDone = 0;
  rtOkCount = 0;
  rtProbeInFlight = false;
  rtHasMetrics = false;
  rtMedRttMs = rtMinRttMs = rtMaxRttMs = 0;
  rtLastRssi = rtLastGwRssi = 0;
  rtLastSnrQ = rtLastGwSnrQ = 0;
  rtSessionStartMs = now;
  rtLastProgressMs = now;
  rtLastTxStartMs = now - RANGE_TEST_PERIOD_MS;
  rtReason = RT_REASON_START;
  rtActive = true;
  return true;
}

static void rangeTestHandleProbe(const LoRaPacket& p, int16_t gwRssi, float gwSnr) {
  if (!isLoRaGateway() || p.type != PKT_RANGE_TEST || p.targetId != deviceId) return;
  if (!loraInitialized || spectrumActive || currentScreen == SCREEN_SPECTRUM || !canSendNow()) return;
  int r = (int)lroundf((float)gwRssi);
  if (r < -128) r = -128; else if (r > 127) r = 127;
  int sq = (int)lroundf(gwSnr * 4.0f);
  if (sq < -128) sq = -128; else if (sq > 127) sq = 127;
  uint16_t cntWord = (uint16_t)(((uint16_t)(uint8_t)sq << 8) | (uint8_t)(p.counter & 0xFF));
  transmitPacket(PKT_RANGE_TEST_ACK, p.senderId, (uint8_t)(int8_t)r, cntWord);
}

static void rangeTestHandleReply(const LoRaPacket& p, int16_t rxRssi, float rxSnr, uint32_t nowRxMs) {
  if (!rtActive || !rtProbeInFlight) return;
  if ((uint8_t)(p.counter & 0xFF) != rtCurrentSeq8) return;
  uint32_t rtt = (uint32_t)(nowRxMs - rtProbeStartMs);
  rtProbeInFlight = false;
  if (rtOkCount < RANGE_TEST_MAX_N) rtRttBuf[rtOkCount++] = rtt;
  rtLastRssi = rxRssi;
  rtLastSnrQ = (int16_t)lroundf(rxSnr * 4.0f);
  int gq = (int)(int8_t)(uint8_t)(p.counter >> 8);
  rtLastGwSnrQ = (int16_t)gq;
  rtLastGwRssi = (int16_t)(int8_t)p.ackCommand;
  rtHasMetrics = true;
  rtDone++;
  rtLastProgressMs = (uint32_t)millis();
  if (rtDone >= rtTargetN) rangeTestFinishRun();
}

void serviceRangeTest() {
  if (!rtActive) return;
  if (!loraInitialized || !isLoRaRemote() || spectrumActive || currentScreen == SCREEN_SPECTRUM) {
    rangeTestStopNow(RT_REASON_MODE);
    return;
  }
  uint32_t now = (uint32_t)millis();
  if (rangeTestTimeoutExpired(now, rtSessionStartMs, rtLastProgressMs)) {
    rangeTestStopNow(RT_REASON_TIMEOUT);
    return;
  }
  if (rtProbeInFlight && (uint32_t)(now - rtProbeStartMs) >= RANGE_TEST_REPLY_TIMEOUT_MS) {
    rtProbeInFlight = false;
    rtDone++;
    rtLastProgressMs = now;
    if (rtDone >= rtTargetN) { rangeTestFinishRun(); return; }
  }
  if (!rtProbeInFlight && rtDone < rtTargetN && !waitingForAck && canSendNow()) {
    if ((uint32_t)(now - rtLastTxStartMs) >= RANGE_TEST_PERIOD_MS) {
      uint8_t seq8 = (uint8_t)(rtSeqCounter & 0xFF);
      rtSeqCounter = (uint16_t)(rtSeqCounter + 1);
      rtCurrentSeq8 = seq8;
      rtProbeStartMs = (uint32_t)millis();
      rtLastTxStartMs = rtProbeStartMs;
      bool ok = transmitPacket(PKT_RANGE_TEST, pairedRxId, 0, (uint16_t)seq8);
      rtLastProgressMs = (uint32_t)millis();
      if (ok) {
        rtProbeInFlight = true;
      } else {
        rtDone++;
        if (rtDone >= rtTargetN) { rangeTestFinishRun(); return; }
      }
    }
  }
}

void rangeTestFormatStatusJson(char* out, size_t cap) {
  if (!out || cap == 0) return;
  char snrB[16], gsnrB[16];
  formatQ4Signed(snrB, sizeof(snrB), rtLastSnrQ);
  formatQ4Signed(gsnrB, sizeof(gsnrB), rtLastGwSnrQ);
  uint8_t lost = (rtDone >= rtOkCount) ? (uint8_t)(rtDone - rtOkCount) : 0;
  int loss10 = (rtDone > 0) ? (int)((1000UL * (unsigned long)lost) / (unsigned long)rtDone) : 0;
  uint8_t complete = (rtTargetN > 0 && rtDone >= rtTargetN && rtReason == RT_REASON_DONE) ? 1 : 0;
  const char* rsn = "none";
  switch (rtReason) {
    case RT_REASON_START: rsn = "start"; break;
    case RT_REASON_DONE: rsn = "done"; break;
    case RT_REASON_USER_STOP: rsn = "stop"; break;
    case RT_REASON_BUTTON: rsn = "button"; break;
    case RT_REASON_TIMEOUT: rsn = "timeout"; break;
    case RT_REASON_MODE: rsn = "mode"; break;
    default: break;
  }
  uint8_t canStart = (loraInitialized && controlMode == MODE_LORA_REMOTE && pairedRxId != 0 &&
                      !spectrumActive && !waitingForAck) ? 1 : 0;
  snprintf(out, cap,
    "{\"active\":%d,\"done\":%u,\"total\":%u,\"ok\":%u,\"lost\":%u,\"lossPct\":%d.%d,"
    "\"rttMed\":%lu,\"rttMin\":%lu,\"rttMax\":%lu,"
    "\"hasMetrics\":%d,\"rssi\":%d,\"snr\":%s,\"gwRssi\":%d,\"gwSnr\":%s,"
    "\"complete\":%u,\"resultId\":%lu,\"reason\":\"%s\",\"canStart\":%d,\"paired\":%d}",
    rtActive ? 1 : 0, (unsigned)rtDone, (unsigned)rtTargetN, (unsigned)rtOkCount, (unsigned)lost,
    loss10 / 10, loss10 % 10,
    (unsigned long)rtMedRttMs, (unsigned long)rtMinRttMs, (unsigned long)rtMaxRttMs,
    rtHasMetrics ? 1 : 0, (int)rtLastRssi, snrB, (int)rtLastGwRssi, gsnrB,
    (unsigned)complete, (unsigned long)rtResultId, rsn, (int)canStart, pairedRxId ? 1 : 0);
}

bool acceptNewPacket(uint32_t sender, uint16_t counter) {
  uint32_t now = (uint32_t)millis();
  for (auto &peer : peerTable) {
    if (peer.used && peer.senderId == sender) {
      peer.lastSeen = now;
      int16_t diff = (int16_t)((int)counter - (int)peer.lastCounter);
      if (diff > 0) {
        uint32_t shift = ((uint32_t)diff >= 32u) ? 32u : (uint32_t)diff;
        peer.seenMask = (shift >= 32u) ? 1u : ((peer.seenMask << shift) | 1u);
        peer.lastCounter = counter;
        return true;
      }
      if (diff == 0) return false;
      uint32_t age = (uint32_t)(-(int32_t)diff);
      if (age >= 32u) return false;
      uint32_t bit = 1u << age;
      if (peer.seenMask & bit) return false;
      peer.seenMask |= bit;
      return true;
    }
  }
  int slot = -1;
  for (int i = 0; i < 8; ++i) {
    if (!peerTable[i].used) { slot = i; break; }
  }
  if (slot < 0) {
    // Full peer table: evict the least recently heard peer instead of disabling dedupe.
    slot = 0;
    for (int i = 1; i < 8; ++i) {
      if ((uint32_t)(now - (uint32_t)peerTable[i].lastSeen) >
          (uint32_t)(now - (uint32_t)peerTable[slot].lastSeen)) slot = i;
    }
  }
  peerTable[slot].used = true;
  peerTable[slot].senderId = sender;
  peerTable[slot].lastCounter = counter;
  peerTable[slot].seenMask = 1u;
  peerTable[slot].lastSeen = now;
  return true;
}

void emitGatewayAction(uint8_t type, uint32_t fromSender) {
  lastLinkSeen = millis();
  linkOK = true;

  const char* cmd = (type == PKT_GO) ? "GO" : "PANIC";

  if (DEBUG_SERIAL) {
    DBG("[RX LORA] ");
    DBG(cmd);
    DBG(" from ");
    DBGLN(shortIdString(fromSender));
  }


  if (outputWantsOsc() && WiFi.status() == WL_CONNECTED) {
    sendOSC((type == PKT_GO) ? config.osc_address : config.panic_address);
  }

  if (outputWantsBle() && bleConnected) {
    sendKeyPress((type == PKT_GO) ? goKeyCode : panicKeyCode);
  }

  blinkLedOnce();
}

static bool gatewayAckPending = false;
static uint32_t gatewayAckTarget = 0;
static uint8_t gatewayAckCode = 0;   // bit7: 1=PANIC / 0=GO, bits6..0: low 7 bits of command counter
static uint32_t gatewayAckDueAt = 0;

static inline uint8_t makeAckCode(uint8_t cmdType, uint16_t cmdCounter) {
  return (uint8_t)(((cmdType == PKT_PANIC) ? 0x80u : 0x00u) | (uint8_t)(cmdCounter & 0x7Fu));
}

void processLoRaPacket() {
  if (!loraEventFlag || !loraInitialized) return;
  loraEventFlag = false;

  LoRaPacket p{};
  int state = lora.readData((uint8_t*)&p, sizeof(p));
  if (state != RADIOLIB_ERR_NONE) return;

  uint16_t calc = crc16_ccitt((const uint8_t*)&p, offsetof(LoRaPacket, crc));
  if (calc != p.crc || p.version != 1) return;
  if (p.targetId != 0xFFFFFFFF && p.targetId != deviceId) return;

  bool isCommand = (p.type == PKT_GO || p.type == PKT_PANIC);
  // Only commands advance the dedupe window: PING/BEACON/HOP traffic must never
  // consume sequence numbers and drop a delayed or reordered command.
  bool isNewCmd = isCommand ? acceptNewPacket(p.senderId, p.counter) : true;

  lastPacket = p;
  uint32_t nowRx = (uint32_t)millis();

  if (isLoRaGateway()) {
    lastPeerId = p.senderId;
    lastPeerRssi = (int16_t)lora.getRSSI();
    lastPeerSnr = lora.getSNR();
    rememberDiscoveredPeer(p.senderId, lastPeerRssi, lastPeerSnr);
    lastLinkSeen = nowRx;
    linkOK = true;
    rxPacketCount++;

    if (p.type == PKT_PING) {
      sendPacket(PKT_PONG, p.senderId, 0);
    } else if (p.type == PKT_RANGE_TEST && p.targetId == deviceId) {
      // Service probe: reply with probe number and RX RSSI/SNR only, never GO/PANIC.
      rangeTestHandleProbe(p, lastPeerRssi, lastPeerSnr);
    } else if (isCommand) {
      // Schedule one ACK after a short quiet gap so it is sent once per burst and
      // arrives when the remote has finished transmitting and is listening.
      gatewayAckTarget = p.senderId;
      gatewayAckCode = makeAckCode(p.type, p.counter);
      gatewayAckDueAt = nowRx + 110u;
      gatewayAckPending = true;
      if (isNewCmd) {
        lastRxCommand = p.type;
        lastCommandSeen = nowRx;
        emitGatewayAction(p.type, p.senderId);
        setScreen((p.type == PKT_GO) ? SCREEN_GO_SENT : SCREEN_PANIC_SENT);
        messageTime = (unsigned long)millis();
      }
    }
  } else if (isLoRaRemote()) {
    bool fromPaired = (pairedRxId == 0 || pairedRxId == p.senderId);
    if (fromPaired) {
      lastPeerId = p.senderId;
      lastPeerRssi = (int16_t)lora.getRSSI();
      lastPeerSnr = lora.getSNR();
      lastLinkSeen = nowRx;
      linkOK = true;
    }
    rememberDiscoveredPeer(p.senderId, (int16_t)lora.getRSSI(), lora.getSNR());
    rxPacketCount++;

    if (p.type == PKT_RANGE_TEST_ACK && fromPaired && p.targetId == deviceId) {
      rangeTestHandleReply(p, lastPeerRssi, lastPeerSnr, nowRx);
    } else if (p.type == PKT_PONG || p.type == PKT_BEACON) {
      // linkOK / lastLinkSeen already updated above only for the paired gateway
    } else if (p.type == PKT_HOP && freqAuto) {
      if (fromPaired && p.ackCommand < gridCount()) {
        radioCfg.freq = gridFreq(p.ackCommand);
        tuneTo(radioCfg.freq);
        lastLinkSeen = nowRx;
        linkOK = true;
      }
    } else if (p.type == PKT_ACK && fromPaired) {
      peerAckCapable = true;
      noAckCmdStreak = 0;
      if (waitingForAck && p.targetId == deviceId &&
          p.ackCommand == makeAckCode(pendingCommand, pendingCommandCounter)) {
        waitingForAck = false;
        retryCount = 0;
        ackOk = true;
        messageTime = (unsigned long)millis();
        if (currentScreen == SCREEN_GO_SENT || currentScreen == SCREEN_PANIC_SENT) {
          setScreen((pendingCommand == PKT_GO) ? SCREEN_GO_SENT : SCREEN_PANIC_SENT);
        }
      }
    }
  }
}

void sendHeartbeat() {
  if (!isLoRaRemote() || !loraInitialized) return;
  if (searchActive) return;  // don't spray pings across bins while scanning
  uint32_t now = (uint32_t)millis();

  // Jittered interval: a fixed 2 s cycle drifts into alignment with the
  // gateway's 2 s beacon and the packets then collide in bursts.
  static unsigned long pingJitter = 0;
  // Never transmit a background PING over a command ACK, during debounce, or inside the click window.
  bool quietAroundButton = debEdgePending || (rtActive && rtProbeInFlight) || (uint32_t)(now - lastButtonReleaseRawMs) < 320UL;
  if (!waitingForAck && !quietAroundButton && (uint32_t)(now - (uint32_t)lastPingTime) >= PING_INTERVAL + pingJitter) {
    pingJitter = (unsigned long)random(0, 500);
    if (sendPacket(PKT_PING, pairedRxId ? pairedRxId : 0xFFFFFFFF, 0)) {
      lastPingTime = now;
    }
  }

  if (lastLinkSeen == 0 || (uint32_t)(now - (uint32_t)lastLinkSeen) > LINK_TIMEOUT) {
    linkOK = false;
  }
}

void sendGatewayBeacon() {
  if (!isLoRaGateway() || !loraInitialized) return;
  uint32_t now = (uint32_t)millis();
  // Beacon is a discovery aid. While a remote is actively pinging us there
  // is nothing to discover, and beaconing only risks colliding with pings.
  bool linkAlive = (lastPeerId != 0) && ((uint32_t)(now - (uint32_t)lastLinkSeen) < 3000);
  if (!linkAlive && (uint32_t)(now - (uint32_t)lastBeaconTime) >= BEACON_INTERVAL) {
    if (sendPacket(PKT_BEACON, 0xFFFFFFFF, 0)) {
      lastBeaconTime = now;
    }
  }
  if (lastLinkSeen == 0 || (uint32_t)(now - (uint32_t)lastLinkSeen) > LINK_TIMEOUT) {
    linkOK = false;
  }
}

void serviceGatewayAck() {
  if (!gatewayAckPending || !isLoRaGateway() || !loraInitialized) return;
  uint32_t now = (uint32_t)millis();
  // Due check in unsigned wrap-safe form (dueAt is always only ~110 ms in the future).
  if ((uint32_t)(now - gatewayAckDueAt) > 0x7FFFFFFFu) return;
  gatewayAckPending = false;
  // Use the gateway's own monotonic counter in p.counter (same space as PONG/BEACON)
  // so v16.20 remotes never see a foreign counter sequence from the gateway senderId.
  transmitPacket(PKT_ACK, gatewayAckTarget, gatewayAckCode, radioCfg.counter++);
}

void retryPendingAck() {
  if (!waitingForAck || !isLoRaRemote()) return;

  uint32_t now = (uint32_t)millis();
  if ((uint32_t)(now - (uint32_t)lastTxTime) < ACK_TIMEOUT) return;

  if (retryCount < MAX_RETRIES) {
    retryCount++;
    // One retry copy with the same counter (gateway dedupes and re-ACKs).
    // Bounded retry budget keeps worst-case command delay short on stage.
    transmitPacket(pendingCommand, pendingTarget, 0, pendingCommandCounter);
    lastTxTime = (unsigned long)millis();
    return;
  }

  // Exhausted retries: report command delivery failure honestly on the command
  // screen without forcing linkOK=false (link health is judged by heartbeats).
  waitingForAck = false;
  ackOk = false;
  retryCount = 0;
  if (!peerAckCapable && noAckCmdStreak < 255) noAckCmdStreak++;
  if (currentScreen == SCREEN_GO_SENT || currentScreen == SCREEN_PANIC_SENT) {
    messageTime = (unsigned long)millis();
    setScreen((pendingCommand == PKT_GO) ? SCREEN_GO_SENT : SCREEN_PANIC_SENT);
  }
}

// ============================================================================
// Region frequency plans
// ============================================================================
// EU868 keeps the legacy v15 channel list, so an updated device still hears
// devices running the old firmware without any reconfiguration.
static const float CH_EU868[] = {868.0f, 868.1f, 868.3f, 868.5f, 869.0f};
static const float CH_RU864[] = {864.1f, 864.3f, 864.5f, 864.7f, 864.9f};
static const float CH_US915[] = {903.9f, 906.5f, 909.1f, 911.7f, 914.2f};
static const float CH_AU915[] = {915.2f, 916.8f, 918.4f, 920.0f, 921.6f};
static const float CH_AS923[] = {923.2f, 923.4f, 923.6f, 923.8f, 924.0f};
static const float CH_IN865[] = {865.0625f, 865.4025f, 865.985f};
static const float CH_KR920[] = {922.1f, 922.3f, 922.5f, 922.7f, 922.9f};
static const float CH_CN470[] = {470.3f, 471.9f, 473.5f, 475.1f, 476.7f};

static const RegionPlan REGIONS[] = {
  {"EU868", CH_EU868, 5, 14, 863.0f, 870.0f},
  {"RU864", CH_RU864, 5, 14, 864.0f, 870.0f},
  {"US915", CH_US915, 5, 22, 902.0f, 928.0f},
  {"AU915", CH_AU915, 5, 22, 915.0f, 928.0f},
  {"AS923", CH_AS923, 5, 16, 920.0f, 925.0f},
  {"IN865", CH_IN865, 3, 20, 865.0f, 867.0f},
  {"KR920", CH_KR920, 5, 14, 920.9f, 923.3f},
  {"CN470", CH_CN470, 5, 17, 470.0f, 490.0f},  // needs the 470-510 MHz hardware variant
};

uint8_t regionCount() {
  return sizeof(REGIONS) / sizeof(REGIONS[0]);
}

const RegionPlan& regionPlan(uint8_t idx) {
  return REGIONS[idx < regionCount() ? idx : 0];
}

const RegionPlan& currentRegion() {
  return regionPlan(radioCfg.region);
}

void applyRadioFreq() {
  if (radioCfg.region >= regionCount()) radioCfg.region = 0;
  const RegionPlan& r = currentRegion();
  // Manual channel = a bin of the full 0.2 MHz grid (v16.7); the curated
  // channels[] list remains only as boot candidates for the auto master.
  if (radioCfg.chan >= gridCount()) radioCfg.chan = 0;
  // Always run at the region's legal maximum (owner request: max safe power).
  radioCfg.power = r.maxPower;
  radioCfg.freq = gridFreq(radioCfg.chan);
}

void cycleFrequency() {
  // Auto -> bin0 -> bin1 -> ... -> last -> Auto over the FULL grid. Picking
  // a fixed channel disables all hopping/searching (manual override).
  if (freqAuto) {
    freqAuto = false;
    radioCfg.chan = 0;
    applyRadioFreq();
  } else if (radioCfg.chan + 1 < gridCount()) {
    radioCfg.chan++;
    applyRadioFreq();
  } else {
    freqAuto = true;
  }
  saveRadioConfig();
  restartLoRa();
}

// ============================================================================
// Spectrum view: sweep the region band, sample instantaneous RSSI per bin.
// ============================================================================

void enterSpectrum() {
  rangeTestStopNow(RT_REASON_MODE);
  if (!loraInitialized) initLoRa();
  spectrumActive = true;
  spectrumPos = 0;
  memset(spectrumLevels, 0, sizeof(spectrumLevels));
}

void exitSpectrum() {
  spectrumActive = false;
  if (loraInitialized) {
    lora.standby();
    setLoraFrequencyMhz(radioCfg.freq);
    lora.startReceive();
  }
  // Re-link fast: the remote pings immediately instead of waiting a cycle.
  lastPingTime = 0;
}

// ============================================================================
// Auto frequency: master/slave on a dense grid
// ============================================================================
// Grid: 0.2 MHz steps across the region band, inset 0.1 MHz from the edges.
// A LoRa signal is 125 kHz wide, so a finer grid would just overlap itself.
uint8_t gridCount() {
  return gridCountForRegion(radioCfg.region);
}

uint8_t gridCountForRegion(uint8_t regionIdx) {
  const RegionPlan& r = regionPlan(regionIdx);
  return gogo::gridCountForSpan(r.scanFrom, r.scanTo);
}

float gridFreq(uint8_t idx) {
  return gridFreqForRegion(radioCfg.region, idx);
}

float gridFreqForRegion(uint8_t regionIdx, uint8_t idx) {
  const RegionPlan& r = regionPlan(regionIdx);
  return r.scanFrom + 0.1f + 0.2f * idx;
}

int16_t setLoraFrequencyMhz(float mhz) {
#if defined(RADIOLIB_VERSION_MAJOR) && RADIOLIB_VERSION_MAJOR >= 8
  return lora.setFrequency((uint32_t)(mhz * 1000000.0f + 0.5f));
#else
  return lora.setFrequency(mhz);
#endif
}

// master hop hysteresis: 6 s of sustained noise, quiet link, >=60 s between hops
static float noiseWin[20];
static uint8_t noiseCount = 0, noiseIdx = 0;
static unsigned long lastNoiseSample = 0;
static unsigned long lastHopTime = 0;

bool slaveSearching() { return searchActive; }
float searchStatusFreq() { return searchFreqNow; }

static void tuneTo(float f) {
  lora.standby();
  setLoraFrequencyMhz(f);
  lora.startReceive();
}

// The master picks the quietest bin of the FULL region grid (owner request:
// check all channels). Scoring takes the worst of 3 samples, so continuously
// busy segments (wireless audio at 863-865) and bursty interferers both look
// bad and are avoided.
static uint8_t pickCleanestBin() {
  uint8_t best = 0;
  float bestRssi = 1000.0f;
  for (uint8_t i = 0; i < gridCount(); i++) {
    lora.standby();
    setLoraFrequencyMhz(gridFreq(i));
    lora.startReceive();
    // Worst of 3 samples: a bursty interferer OFF during one sample must
    // not make a channel look clean.
    float worst = -200.0f;
    for (int k = 0; k < 3; k++) {
      delay(4);
      float rssi = lora.getRSSI(false);
      if (rssi > worst) worst = rssi;
    }
    if (worst < bestRssi) {
      bestRssi = worst;
      best = i;
    }
  }
  return best;
}

// Master: park on a grid bin (boot / after hop decision).
static void masterAdoptBin(uint8_t idx) {
  autoGridIdx = idx;
  radioCfg.freq = gridFreq(idx);
  tuneTo(radioCfg.freq);
}

static void masterAnnounceAndHop(uint8_t newIdx) {
  // Announce on the old channel several times, then move. A slave that
  // misses every copy simply re-finds us with its grid scan.
  uint16_t counter = radioCfg.counter++;
  for (int i = 0; i < 5; i++) {
    LoRaPacket p{};
    p.version = 1;
    p.type = PKT_HOP;
    p.senderId = deviceId;
    p.targetId = 0xFFFFFFFF;
    p.counter = counter;
    p.ackCommand = newIdx;
    p.crc = crc16_ccitt((const uint8_t*)&p, offsetof(LoRaPacket, crc));
    lora.transmit((uint8_t*)&p, sizeof(p));
    delay(60);
  }
  masterAdoptBin(newIdx);
  lastHopTime = millis();
  noiseCount = 0;
  DBG("[HOP] moved to "); DBGLN(radioCfg.freq);
}

static void gatewayAutoStep() {
  unsigned long now = millis();

  // A working link is sacred: while a remote is pinging us we NEVER retune,
  // no matter how the channel looks (owner rule: no ether experiments
  // during a show). Hops happen only when nobody is talking to us anyway.
  bool linkAlive = (lastPeerId != 0) && (now - lastLinkSeen < 8000);
  if (linkAlive) {
    noiseCount = 0;
    return;
  }

  if (now - lastNoiseSample < 300) return;
  lastNoiseSample = now;

  noiseWin[noiseIdx] = lora.getRSSI(false);
  noiseIdx = (noiseIdx + 1) % 20;
  if (noiseCount < 20) { noiseCount++; return; }

  // Noise floor = the QUIETEST sample in the window: stray packets spike
  // single samples, but the floor between packets stays low on a healthy
  // channel.
  float floorRssi = 0;
  for (int i = 0; i < 20; i++) floorRssi = (i == 0 || noiseWin[i] < floorRssi) ? noiseWin[i] : floorRssi;

  bool sustainedNoise = floorRssi > -85.0f;
  bool cooledDown = (lastHopTime == 0) || (now - lastHopTime > 60000);

  if (sustainedNoise && cooledDown) {
    uint8_t candidate = pickCleanestBin();
    tuneTo(gridFreq(autoGridIdx));  // back to the old bin to announce
    if (candidate != autoGridIdx) masterAnnounceAndHop(candidate);
    else noiseCount = 0;
  }
}

uint8_t gridIndexOf(float freq) {
  const RegionPlan& r = currentRegion();
  int idx = (int)((freq - r.scanFrom - 0.1f) / 0.2f + 0.5f);
  if (idx < 0) idx = 0;
  if (idx >= gridCount()) idx = gridCount() - 1;
  return (uint8_t)idx;
}

// Active search: the master's beacon fills only ~1.5% of airtime, so passive
// sniffing (CAD) almost always misses it. Instead the slave ASKS: it sends a
// PING on each bin and listens for the PONG the gateway always returns.
// Starts at the last known bin, so a reconnect is typically instant.
static void slaveAutoStep() {
  uint32_t now = (uint32_t)millis();

  if (linkOK) {
    if (searchActive) {
      // Locked onto the master on this bin.
      radioCfg.freq = searchFreqNow;
      searchActive = false;
      searchDwelling = false;
      ledPlayMorseGo();
    }
    return;
  }

  if (!searchActive) {
    // Give the normal ping/pong 6 s to recover before we start hunting.
    if (lastLinkSeen != 0 && (uint32_t)(now - (uint32_t)lastLinkSeen) < 6000) return;
    searchActive = true;
    searchDwelling = false;
    searchIdx = gridIndexOf(radioCfg.freq);
  }

  static uint32_t searchPauseStart = 0;
  static bool searchPauseActive = false;
  if (searchPauseActive) {
    if ((uint32_t)(now - searchPauseStart) < 700u) return;
    searchPauseActive = false;
  }

  if (searchDwelling) {
    if ((uint32_t)(now - (uint32_t)searchDwellStart) < 250u) return;  // PONG listen window
    searchDwelling = false;
    searchIdx = (searchIdx + 1) % gridCount();
    // Full pass done without an answer: breathe briefly, then retry.
    if (searchIdx == gridIndexOf(radioCfg.freq)) {
      searchPauseStart = (uint32_t)now;
      searchPauseActive = true;
    }
    return;
  }

  searchFreqNow = gridFreq(searchIdx);
  lora.standby();
  setLoraFrequencyMhz(searchFreqNow);
  lora.startReceive();
  transmitPacket(PKT_PING, pairedRxId ? pairedRxId : 0xFFFFFFFF, 0, radioCfg.counter++);
  searchDwelling = true;
  searchDwellStart = now;
}

void radioAutoStep() {
  if (!freqAuto || !loraInitialized) return;
  if (isLoRaGateway()) gatewayAutoStep();
  else if (isLoRaRemote()) slaveAutoStep();
}

void spectrumSweepStep() {
  if (!spectrumActive || !loraInitialized) return;
  const RegionPlan& r = currentRegion();
  // A few bins per loop pass keeps the button responsive.
  for (int i = 0; i < 8; i++) {
    float f = r.scanFrom + (r.scanTo - r.scanFrom) * spectrumPos / 63.0f;
    lora.standby();
    setLoraFrequencyMhz(f);
    lora.startReceive();
    delay(2);
    float rssi = lora.getRSSI(false);   // instantaneous, not packet RSSI
    int h = (int)((rssi + 130.0f) * (40.0f / 70.0f));  // -130..-60 dBm -> 0..40 px
    if (h < 0) h = 0;
    if (h > 40) h = 40;
    spectrumLevels[spectrumPos] = (uint8_t)h;
    spectrumPos = (spectrumPos + 1) % 64;
  }
}

void cycleOutput() {
  gatewayOutputMode = (gatewayOutputMode + 1) % 2;
  saveGatewayOutputMode();
  if (controlMode == MODE_LORA_GATEWAY) {
    // Re-init so exactly one RX output is active: BLE HID OR OSC WiFi.
    initSelectedMode(false);
  }
}
