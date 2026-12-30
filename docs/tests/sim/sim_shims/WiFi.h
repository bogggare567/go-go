// WiFi shim: controllable link state per simulated board.
#pragma once
#include "Arduino.h"

#define WL_CONNECTED 3
#define WL_DISCONNECTED 6
#define WL_IDLE_STATUS 0
#define WIFI_AUTH_OPEN 0

enum wifi_mode_t { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };

class WiFiClass {
 public:
  int status();
  wifi_mode_t getMode();
  void mode(wifi_mode_t m);
  void mode(int m);
  void persistent(bool);
  void disconnect(bool wifioff = false, bool eraseap = false);
  void begin(const char*, const char*);
  void reconnect();
  void setAutoReconnect(bool v);
  void setSleep(bool);
  int RSSI();
  int RSSI(int);
  String SSID();
  String SSID(int);
  String psk();
  int channel(int);
  int encryptionType(int);
  int scanNetworks();
  void scanDelete();
  bool softAP(const char*, const char*);
  IPAddress softAPIP();
  bool softAPdisconnect(bool);
  IPAddress localIP();
};
extern WiFiClass WiFi;
