// WiFiManager shim: portal calls do not block host loop; controlled result via simRt().
#pragma once
#include "Arduino.h"

class WiFiManagerParameter {
 public:
  WiFiManagerParameter(const char* id, const char* label, const char* value, int len)
      : val_(value ? value : "") { (void)id; (void)label; (void)len; }
  String getValue() const { return val_; }
 private:
  std::string val_;
};

class WiFiManager {
 public:
  bool autoConnect(const char*, const char*) { return false; }
  bool startConfigPortal(const char*, const char*) { return false; }
  void resetSettings() {}
  void addParameter(WiFiManagerParameter*) {}
  void setCustomHeadElement(const char*) {}
  void setClass(const char*) {}
  void setTitle(const char*) {}
  void setAPCallback(void (*)(WiFiManager*)) {}
  void setConfigPortalTimeout(unsigned long) {}
  void setConnectRetries(int) {}
  void setConnectTimeout(int) {}
};
