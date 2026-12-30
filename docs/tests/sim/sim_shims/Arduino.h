// Minimal Arduino core shim for compiling production firmware modules on host.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <cmath>
#include <string>
#include <vector>
#include <deque>
#include <map>
#include <algorithm>

#define PROGMEM
#define IRAM_ATTR
#define DRAM_ATTR
#define F(x) (x)
#define pgm_read_byte(a) (*(const uint8_t*)(a))
#define pgm_read_word(a) (*(const uint16_t*)(a))
#define pgm_read_dword(a) (*(const uint32_t*)(a))
#define pgm_read_pointer(a) (*(void* const*)(a))

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define RISING 1
#define FALLING 2
#define CHANGE 3
#define LED_BUILTIN 25

#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#endif
#ifndef constrain
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#endif
#ifndef abs
#define abs(x) ((x) > 0 ? (x) : -(x))
#endif

// Arduino String backed by std::string (host only; heap usage measured separately on real code).
class String {
 public:
  String() = default;
  String(const char* s) : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  String(char c) : s_(1, c) {}
  String(int v) { char b[32]; snprintf(b, sizeof(b), "%d", v); s_ = b; }
  String(unsigned int v) { char b[32]; snprintf(b, sizeof(b), "%u", v); s_ = b; }
  String(long v) { char b[32]; snprintf(b, sizeof(b), "%ld", v); s_ = b; }
  String(unsigned long v) { char b[32]; snprintf(b, sizeof(b), "%lu", v); s_ = b; }
  String(long long v) { char b[40]; snprintf(b, sizeof(b), "%lld", v); s_ = b; }
  String(unsigned long long v) { char b[40]; snprintf(b, sizeof(b), "%llu", v); s_ = b; }
  String(float v, unsigned char decimals = 2) { char b[48]; snprintf(b, sizeof(b), "%.*f", (int)decimals, (double)v); s_ = b; }
  String(double v, unsigned char decimals) { char b[48]; snprintf(b, sizeof(b), "%.*f", (int)decimals, v); s_ = b; }

  const char* c_str() const { return s_.c_str(); }
  size_t length() const { return s_.size(); }
  bool isEmpty() const { return s_.empty(); }
  void reserve(size_t n) { s_.reserve(n); }
  void clear() { s_.clear(); }
  bool equalsIgnoreCase(const String& o) const {
    if (s_.size() != o.s_.size()) return false;
    for (size_t i = 0; i < s_.size(); ++i) {
      char a = s_[i], b = o.s_[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      if (b >= 'A' && b <= 'Z') b += 32;
      if (a != b) return false;
    }
    return true;
  }
  bool startsWith(const String& p) const { return s_.rfind(p.s_, 0) == 0; }

  String& operator+=(const String& o) { s_ += o.s_; return *this; }
  String& operator+=(const char* c) { if (c) s_ += c; return *this; }
  String& operator+=(char c) { s_ += c; return *this; }
  String& operator=(const char* c) { s_ = c ? c : ""; return *this; }
  String operator+(const String& o) const { return String(s_ + o.s_); }
  String operator+(const char* c) const { return String(s_ + (c ? c : "")); }
  bool operator==(const String& o) const { return s_ == o.s_; }
  bool operator==(const char* c) const { return s_ == (c ? c : ""); }
  bool operator!=(const String& o) const { return s_ != o.s_; }
  bool operator!=(const char* c) const { return s_ != (c ? c : ""); }
  char operator[](size_t i) const { return s_[i]; }

 private:
  std::string s_;
};

inline String operator+(const char* a, const String& b) { return String(a ? a : "") + b; }

class IPAddress {
 public:
  IPAddress() : ip_(0) {}
  explicit IPAddress(uint32_t v) : ip_(v) {}
  String toString() const {
    char b[20];
    snprintf(b, sizeof(b), "%u.%u.%u.%u", (unsigned)(ip_ & 0xFF), (unsigned)((ip_ >> 8) & 0xFF),
             (unsigned)((ip_ >> 16) & 0xFF), (unsigned)((ip_ >> 24) & 0xFF));
    return String(b);
  }
 private:
  uint32_t ip_;
};

class HardwareSerial {
 public:
  void begin(unsigned long) {}
  int available() { return 0; }
  int read() { return -1; }
  void flush() {}
  template <typename T> void print(const T&) {}
  template <typename T> void println(const T&) {}
  void println() {}
  int printf(const char*, ...) { return 0; }
};
extern HardwareSerial Serial;

unsigned long millis();
uint32_t micros();
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);
void yield();
inline long map(long x, long in_min, long in_max, long out_min, long out_max) { return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min; }
void pinMode(int pin, int mode);
int digitalRead(int pin);
void digitalWrite(int pin, int val);
void analogReadResolution(int bits);
uint32_t analogReadMilliVolts(int pin);
long random(long howbig);
long random(long howsmall, long howbig);
void randomSeed(unsigned long seed);

class ESPClass {
 public:
  uint64_t getEfuseMac();
  uint32_t getFreeHeap();
  void restart();
};
extern ESPClass ESP;
