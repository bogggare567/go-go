// In-memory NVS Preferences shim (per-board instance state in simRt().nvs).
#pragma once
#include "Arduino.h"

class Preferences {
 public:
  bool begin(const char* name, bool readOnly = false);
  void end();
  void clear();
  bool isKey(const char* key);

  size_t putBool(const char* key, bool v);
  size_t putChar(const char* key, int8_t v);
  size_t putUChar(const char* key, uint8_t v);
  size_t putInt(const char* key, int v);
  size_t putUInt(const char* key, uint32_t v);
  size_t putUShort(const char* key, uint16_t v);
  size_t putFloat(const char* key, float v);
  size_t putString(const char* key, const char* v);
  size_t putString(const char* key, const String& v) { return putString(key, v.c_str()); }

  bool getBool(const char* key, bool def = false);
  int8_t getChar(const char* key, int8_t def = 0);
  uint8_t getUChar(const char* key, uint8_t def = 0);
  int getInt(const char* key, int def = 0);
  uint32_t getUInt(const char* key, uint32_t def = 0);
  uint16_t getUShort(const char* key, uint16_t def = 0);
  float getFloat(const char* key, float def = 0.0f);
  String getString(const char* key, const String& def = String());
};
