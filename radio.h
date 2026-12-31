// LoRa link: init, packet protocol, heartbeat/beacon, pairing helpers.
#pragma once
#include "config.h"

bool isLoRaMode();
bool isLoRaRemote();
bool isLoRaGateway();

// Region frequency plans. TX and RX must use the same region/channel/tune.
struct RegionPlan {
  const char* name;
  const float* channels;  // MHz
  uint8_t numChannels;
  int8_t maxPower;        // dBm cap for the region; TX always runs at this
  float scanFrom;         // spectrum scan range, MHz
  float scanTo;
};
uint8_t regionCount();
const RegionPlan& regionPlan(uint8_t idx);
const RegionPlan& currentRegion();
void applyRadioFreq();    // recompute radioCfg.freq from region/chan

// Live spectrum view (also the base for the auto channel scan)
void enterSpectrum();
void exitSpectrum();
void spectrumSweepStep();

// Auto frequency (master/slave): dense 0.2 MHz grid across the region band.
// RX (master) picks the cleanest bin and announces hops with PKT_HOP;
// TX (slave) finds its master by CAD-scanning the grid for beacons.
uint8_t gridCount();
float gridFreq(uint8_t idx);
uint8_t gridCountForRegion(uint8_t regionIdx);       // grid size for any region, not radioCfg.region
float gridFreqForRegion(uint8_t regionIdx, uint8_t idx);
int16_t setLoraFrequencyMhz(float mhz);   // RadioLib 7 (MHz) / 8 (Hz) unit bridge
uint8_t gridIndexOf(float freq);
void radioAutoStep();     // call from loop(); dispatches master/slave logic
float searchStatusFreq(); // frequency currently being probed by the slave scan
bool slaveSearching();

bool initLoRa();
void stopLoRa();
void restartLoRa();
bool canSendNow();
bool sendPacket(uint8_t type, uint32_t targetId, uint8_t ackCmd = 0);
bool sendCommand(uint8_t type, uint32_t targetId);
bool acceptNewPacket(uint32_t sender, uint16_t counter);
void emitGatewayAction(uint8_t type, uint32_t fromSender);
void processLoRaPacket();
void sendHeartbeat();
void sendGatewayBeacon();
void retryPendingAck();
void serviceGatewayAck();
void cycleFrequency();
void cycleOutput();

// Service range tester (LoRa remote initiates; gateway only replies to PKT_RANGE_TEST).
enum RangeTestReason : uint8_t {
  RT_REASON_NONE = 0, RT_REASON_START = 1, RT_REASON_DONE = 2, RT_REASON_USER_STOP = 3,
  RT_REASON_BUTTON = 4, RT_REASON_TIMEOUT = 5, RT_REASON_MODE = 6, RT_REASON_RESET = 7
};
bool rangeTestStart(uint8_t totalProbes);
void rangeTestStopNow(uint8_t reason);
bool rangeTestIsActive();
void serviceRangeTest();
bool rangeTestTimeoutExpired(uint32_t nowMs, uint32_t sessionStartMs, uint32_t lastProgressMs);
void rangeTestFormatStatusJson(char* out, size_t cap);

bool loraPeerFound();
String peerTargetString();
int discoveredPeerCount();
int discoveredIndexByVisibleOrder(int visibleIndex);
void rememberDiscoveredPeer(uint32_t id, int16_t rssi, float snr);
