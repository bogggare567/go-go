// Pure C/POD interface between the host simulator driver and per-board firmware .so modules.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "sim_shims/sim_runtime.h"

enum SimStatKey {
  ST_SCREEN = 0,
  ST_BUTTON_PRESSED,
  ST_LONG_FIRED,
  ST_SHORT_PRESS_COUNT,
  ST_TX_PACKETS,
  ST_RX_PACKETS,
  ST_RESTARTS,
  ST_DEEP_SLEEP,
  ST_UDP_SENT,
  ST_TOTAL_DELAY_MS,
  ST_WAITING_ACK,
  ST_ACK_OK,
  ST_RETRY_COUNT,
  ST_LINK_OK,
  ST_LORA_INIT,
  ST_RADIO_COUNTER,
  ST_LAST_PEER_ID,
  ST_BLE_CONNECTED,
  ST_WIFI_CONNECTED,
  ST_LOOP_COUNT,
  ST_MESSAGE_TIME,
  ST_DEVICE_ID,
  ST_CURRENT_MENU_INDEX,
  ST_SCREEN_CHANGED_AT,
  ST_LAST_LINK_SEEN,
  ST_LAST_TX_TIMESTAMP,
  ST_HID_NONZERO
};

enum OledScenarioId {
  O_SCEN_BOOT = 0,
  O_SCEN_GO_OSC,
  O_SCEN_GO_OSC_WAIT,
  O_SCEN_GO_BLE,
  O_SCEN_GO_BLE_WAIT,
  O_SCEN_GO_LORA_TX,
  O_SCEN_GO_LORA_RX,
  O_SCEN_GO_LORA_TX_LOSS,
  O_SCEN_GO_SENT_OSC,
  O_SCEN_GO_SENT_LORA_FAIL,
  O_SCEN_PANIC_SENT,
  O_SCEN_NO_CONN_WIFI,
  O_SCEN_NO_CONN_BLE,
  O_SCEN_NO_CONN_LORA_TX,
  O_SCEN_NO_CONN_LORA_RX_WIFI,
  O_SCEN_LORA_SEARCH,
  O_SCEN_LORA_LINK_OK,
  O_SCEN_LORA_LINK_LOST,
  O_SCEN_MENU_OSC_TOP,
  O_SCEN_MENU_LORA_PAGE1,
  O_SCEN_MENU_LORA_PAGE2,
  O_SCEN_MENU_BLE_KEYS,
  O_SCEN_MODE_SELECT_OSC,
  O_SCEN_MODE_SELECT_LORA,
  O_SCEN_MODE_SELECT_RX,
  O_SCEN_OUTPUT_SELECT_OSC,
  O_SCEN_OUTPUT_SELECT_BLE,
  O_SCEN_PAIR_EMPTY,
  O_SCEN_PAIR_FOUND,
  O_SCEN_REGION_SELECT,
  O_SCEN_STATUS_OSC,
  O_SCEN_STATUS_BLE,
  O_SCEN_STATUS_LORA_TX,
  O_SCEN_STATUS_LORA_RX,
  O_SCEN_MODE_INFO_BLE,
  O_SCEN_MODE_INFO_LORA_TX,
  O_SCEN_WEB_SETUP_AP,
  O_SCEN_SPECTRUM,
  O_SCEN_COUNT
};

struct SimBoardApi {
  void (*setHooks)(void* instTag, uint32_t (*nowFn)(void*), void (*delayFn)(void*, uint32_t), void (*loraTxFn)(void*, const uint8_t*, size_t, uint32_t));
  void (*setup)(void);
  void (*initScenarioMode)(int mode, int outMode, int linkReady);
  void (*loopOnce)(void);
  void (*setButtonLevel)(int highLevel);
  void (*setLinks)(int wifiConnected, int bleConnected, int loraReady);
  void (*setBatteryPercentRaw)(int present, int percent);
  void (*injectLora)(const uint8_t* data, size_t len);
  size_t (*loraRxPending)(void);
  int64_t (*getStat)(int key);
  int64_t (*countHidKey)(int keyCode);
  void (*setUdpTestPort)(uint16_t port);
  int (*udpLogCount)(void);
  uint16_t (*getUdpRec)(int idx, uint8_t* out40);
  uint32_t (*getUdpRecTimeMs)(int idx);
  void (*clearUdpLog)(void);

  void (*setMac)(uint64_t mac);
  void (*setPairedRxId)(uint32_t id);
  void (*setPeerLink)(uint32_t peerId, int rssi);
  void (*setAutoFreq)(int enabled);
  int (*getLoraFreqKhz)(void);
  int (*isLoraReceiving)(void);

  void (*openMenuDirect)(void);
  void (*setMenuIndex)(int idx);
  int (*activeMenuItemId)(void);
  void (*setScreenDirect)(int screenId);
  void (*callMenuSelect)(void);
  void (*callPerformGO)(void);
  void (*callPerformPanic)(void);
  void (*simSetWebAp)(int active);
  void (*drawScreenByOledScenario)(int scenId, uint8_t* outGray8192, int* outW, int* outH);

  int (*detCount)(void);
  void (*getDet)(int idx, SimDetEvent* out);
  void (*clearDet)(void);
  void (*setWebLoopHook)(void (*fn)(void*), void* tag);
  void (*setButtonWaveHook)(int (*fn)(uint32_t nowMs, void* tag), void* tag);
  long (*getLiveStringCount)(void);
  long long (*getLiveStringBytes)(void);
  int (*rangeTestStartSim)(int count);
  void (*rangeTestStopSim)(void);
  int (*rangeTestActiveSim)(void);
  void (*rangeTestStatusJsonSim)(char* out, int cap);
  void (*setSimRssiSnr)(float rssi, float snr);
  int (*rangeTestTimeoutExpiredSim)(uint32_t nowMs, uint32_t sessionStartMs, uint32_t lastProgressMs);
};

typedef SimBoardApi* (*SimGetApiFn)(void);
