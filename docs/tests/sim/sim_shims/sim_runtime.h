// Host simulation runtime state shared by the shim headers (one instance per .so).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>
#include <deque>
#include <map>

struct SimDetEvent {
  int type;        // 1=textOverflow, 2=textVerticalOverflow, 3=missingGlyph, 4=textInkOverlap
  int cursorX;
  int cursorY;
  int textWidth;
  int textHeight;
  int inkL, inkT, inkR, inkB;
  int charCode;
  char text[96];
};

struct SimTextRun {
  int cursorX, cursorY;
  int advanceW, fontH;
  int inkL, inkT, inkR, inkB;
  bool wrapped;
  bool hasInk;
  char text[96];
};

struct SimUdpRec {
  uint16_t len;
  uint8_t b[40];
  uint32_t timeMs;
};

struct SimRuntime {
  void* instTag = nullptr;
  uint32_t (*nowFn)(void* instTag) = nullptr;
  void (*delayFn)(void* instTag, uint32_t ms) = nullptr;
  uint32_t localMillis = 0;
  uint64_t efuseMac = 0x112233445566ULL;
  uint32_t heapFreeBytes = 320000;
  long liveStringObjects = 0;
  long long liveStringHeapBytes = 0;

  int pinLevel[64];
  uint32_t analogMv = 828;  // ~4.06V after ~4.9 divider -> ~80% LiPo via firmware updateBattery()
  uint32_t restartCount = 0;
  uint32_t deepSleepCount = 0;
  uint64_t totalDelayMs = 0;
  uint64_t loopCount = 0;

  // Preferences (in-memory NVS per instance)
  std::map<std::string, std::map<std::string, std::string> > nvs;
  std::string prefsNs;
  bool prefsReadOnly = false;

  // WiFi simulated state
  int wifiStatus = 3;       // WL_CONNECTED
  int wifiMode = 1;         // WIFI_STA
  int wifiRssi = -55;
  std::string wifiIp = "192.168.1.80";
  std::string wifiSsidStr = "VenueSimNet";
  std::string wifiPskStr = "venuepass";

  // LoRa radio shim state
  void (*loraTxHook)(void* instTag, const uint8_t*, size_t, uint32_t) = nullptr;
  std::deque<std::vector<uint8_t> > loraRxQ;
  float loraRssi = -64.0f;
  float loraSnr = 9.0f;
  float loraFreq = 868.1f;
  float loraBw = 125.0f;
  uint8_t loraSf = 7;
  uint8_t loraCr = 5;
  bool loraReceiving = true;
  uint32_t loraTxAirtimeCount = 0;

  // UDP / OSC socket state (real sendto on localhost)
  int udpSockFd = -1;
  uint16_t udpTestPort = 0;
  uint32_t udpPacketsSent = 0;
  uint32_t udpSendFailures = 0;
  char udpLastDest[24] = {0};
  int udpLastPort = 0;
  std::vector<SimUdpRec> udpLog;

  // BLE HID notifications log (keycodes actually notified by real ble_hid.cpp)
  std::vector<uint8_t> hidKeyLog;
  uint8_t bleConnectedCountForServer = 0;
  void (*webLoopHook)(void* tag) = nullptr;
  void* webLoopHookTag = nullptr;
  int (*pinWaveFn)(uint32_t nowMs, void* tag) = nullptr;
  void* pinWaveTag = nullptr;

  // Display / detector state
  std::vector<SimDetEvent> detEvents;
  std::vector<SimTextRun> frameTextRuns;
  uint8_t savedFrame[8192];
  bool hasSavedFrame = false;

  SimRuntime();
  uint32_t nowMs() const;
  void advanceDelay(uint32_t ms);
};

SimRuntime& simRt();
