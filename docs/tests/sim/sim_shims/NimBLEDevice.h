// NimBLE shim sufficient for real ble_hid.cpp, modes.cpp and .ino to compile & run on host.
#pragma once
#include "Arduino.h"
#include "sim_runtime.h"
#include <string>
#include <vector>

class NimBLEUUID {
 public:
  NimBLEUUID(const char* = "") {}
  NimBLEUUID getUUID() const { return *this; }
};

class NimBLEConnInfo {};
class NimBLEServer;
class NimBLEAdvertising;
class NimBLEHIDDevice;
class NimBLECharacteristic;

class NimBLEServerCallbacks {
 public:
  virtual ~NimBLEServerCallbacks() = default;
  virtual void onConnect(NimBLEServer*, NimBLEConnInfo&) {}
  virtual void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {}
};

class NimBLECharacteristic {
 public:
  void setValue(uint8_t* data, size_t len) {
    lastLen_ = len < sizeof(last_) ? len : sizeof(last_);
    for (size_t i = 0; i < lastLen_; ++i) last_[i] = data[i];
  }
  void notify() {
    if (lastLen_ >= 3) simRt().hidKeyLog.push_back(last_[2]);
  }
 private:
  uint8_t last_[16] = {0};
  size_t lastLen_ = 0;
};

class NimBLEServer {
 public:
  void setCallbacks(NimBLEServerCallbacks* cb) { cb_ = cb; }
  void stopAdvertising() {}
  uint16_t getConnectedCount() const { return simRt().bleConnectedCountForServer; }
 private:
  NimBLEServerCallbacks* cb_ = nullptr;
};

class NimBLEHIDDevice {
 public:
  explicit NimBLEHIDDevice(NimBLEServer*) {}
  NimBLECharacteristic* getInputReport(int) { return &in_; }
  void setReportMap(uint8_t*, size_t) {}
  void setManufacturer(const char*) {}
  void setPnp(uint8_t, uint16_t, uint16_t, uint16_t) {}
  void setHidInfo(uint8_t, uint8_t) {}
  void startServices() {}
  NimBLEUUID* getHidService() { static NimBLEUUID u("1812"); return &u; }
 private:
  NimBLECharacteristic in_;
};

class NimBLEAdvertising {
 public:
  void addServiceUUID(NimBLEUUID) {}
  void setAppearance(uint16_t) {}
  void setMinInterval(uint16_t) {}
  void setMaxInterval(uint16_t) {}
  bool start() { return true; }
};

class NimBLEDevice {
 public:
  static void init(const char*) {}
  static void deinit() {}
  static void setSecurityAuth(bool, bool, bool) {}
  static void deleteAllBonds() {}
  static void startAdvertising() {}
  static NimBLEServer* createServer() { static NimBLEServer srv; return &srv; }
  static NimBLEAdvertising* getAdvertising() { static NimBLEAdvertising adv; return &adv; }
};
