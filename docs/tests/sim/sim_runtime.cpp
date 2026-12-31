// Host runtime implementation for the firmware shims (compiled once per board .so).
#include "Arduino.h"
#include "Wire.h"
#include "WiFi.h"
#include "WiFiUdp.h"
#include "Preferences.h"
#include "RadioLib.h"
#include "Adafruit_SSD1306.h"
#include "esp_sleep.h"
#include "sim_runtime.h"
#include "glcdfont_real.h"
#include "gogo.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>

HardwareSerial Serial;
TwoWire Wire;
WiFiClass WiFi;
ESPClass ESP;

SimRuntime::SimRuntime() {
  for (int i = 0; i < 64; ++i) pinLevel[i] = HIGH;
  udpLog.reserve(20000);
  hidKeyLog.reserve(200000);
  detEvents.reserve(8192);
  frameTextRuns.reserve(128);
  memset(savedFrame, 0, sizeof(savedFrame));
}

uint32_t SimRuntime::nowMs() const {
  if (nowFn) return nowFn(instTag);
  return localMillis;
}

void SimRuntime::advanceDelay(uint32_t ms) {
  totalDelayMs += ms;
  if (delayFn) delayFn(instTag, ms);
  else localMillis += ms;
}

SimRuntime& simRt() {
  static SimRuntime rt;
  return rt;
}

unsigned long millis() { return (unsigned long)simRt().nowMs(); }
uint32_t micros() { return (uint32_t)((uint64_t)simRt().nowMs() * 1000ULL); }
void delay(unsigned long ms) { simRt().advanceDelay((uint32_t)ms); }
void delayMicroseconds(unsigned int us) { simRt().advanceDelay((us + 999u) / 1000u); }
void yield() {}

void pinMode(int pin, int mode) { (void)pin; (void)mode; }
int digitalRead(int pin) {
  if (pin == BUTTON_PIN && simRt().pinWaveFn) return simRt().pinWaveFn((uint32_t)millis(), simRt().pinWaveTag);
  return (pin >= 0 && pin < 64) ? simRt().pinLevel[pin] : HIGH;
}
void digitalWrite(int pin, int val) { if (pin >= 0 && pin < 64) simRt().pinLevel[pin] = val ? HIGH : LOW; }
void analogReadResolution(int bits) { (void)bits; }
uint32_t analogReadMilliVolts(int pin) { (void)pin; return simRt().analogMv; }

static uint32_t g_rng = 0x12345678u;
void randomSeed(unsigned long seed) { g_rng = (uint32_t)seed ? (uint32_t)seed : 1u; }
static uint32_t nextRand() {
  g_rng = g_rng * 1664525u + 1013904223u;
  return g_rng ^ (g_rng >> 16);
}
long random(long howbig) {
  if (howbig <= 0) return 0;
  return (long)(nextRand() % (uint32_t)howbig);
}
long random(long howsmall, long howbig) {
  if (howbig <= howsmall) return howsmall;
  return howsmall + random(howbig - howsmall);
}

uint64_t ESPClass::getEfuseMac() { return simRt().efuseMac; }
void simStringTrack(long d) { simRt().liveStringObjects += d; }
void simStringBytesTrack(long long d) { simRt().liveStringHeapBytes += d; }

uint32_t ESPClass::getFreeHeap() { return simRt().heapFreeBytes; }
void ESPClass::restart() { simRt().restartCount++; }

int esp_sleep_enable_ext0_wakeup(gpio_num_t pin, int level) { (void)pin; (void)level; return 0; }
void esp_deep_sleep_start() { simRt().deepSleepCount++; }

// ---------------- Preferences ----------------
bool Preferences::begin(const char* name, bool readOnly) {
  simRt().prefsNs = name ? name : "";
  simRt().prefsReadOnly = readOnly;
  return true;
}
void Preferences::end() {}
void Preferences::clear() { simRt().nvs[simRt().prefsNs].clear(); }
bool Preferences::isKey(const char* key) {
  auto& ns = simRt().nvs[simRt().prefsNs];
  return ns.find(key ? key : "") != ns.end();
}

static size_t putVal(const char* key, const std::string& val) {
  if (!simRt().prefsReadOnly) simRt().nvs[simRt().prefsNs][key ? key : ""] = val;
  return val.size();
}
size_t Preferences::putBool(const char* k, bool v) { return putVal(k, v ? "1" : "0"); }
size_t Preferences::putChar(const char* k, int8_t v) { char b[16]; snprintf(b, 16, "%d", (int)v); return putVal(k, b); }
size_t Preferences::putUChar(const char* k, uint8_t v) { char b[16]; snprintf(b, 16, "%u", (unsigned)v); return putVal(k, b); }
size_t Preferences::putInt(const char* k, int v) { char b[24]; snprintf(b, 24, "%d", v); return putVal(k, b); }
size_t Preferences::putUInt(const char* k, uint32_t v) { char b[24]; snprintf(b, 24, "%lu", (unsigned long)v); return putVal(k, b); }
size_t Preferences::putUShort(const char* k, uint16_t v) { char b[16]; snprintf(b, 16, "%u", (unsigned)v); return putVal(k, b); }
size_t Preferences::putFloat(const char* k, float v) { char b[32]; snprintf(b, 32, "%.6f", (double)v); return putVal(k, b); }
size_t Preferences::putString(const char* k, const char* v) { return putVal(k, v ? v : ""); }

static bool getValStr(const char* key, std::string& out) {
  auto& ns = simRt().nvs[simRt().prefsNs];
  auto it = ns.find(key ? key : "");
  if (it == ns.end()) return false;
  out = it->second;
  return true;
}
bool Preferences::getBool(const char* k, bool def) { std::string s; return getValStr(k, s) ? (strtol(s.c_str(), nullptr, 10) != 0) : def; }
int8_t Preferences::getChar(const char* k, int8_t def) { std::string s; return getValStr(k, s) ? (int8_t)strtol(s.c_str(), nullptr, 10) : def; }
uint8_t Preferences::getUChar(const char* k, uint8_t def) { std::string s; return getValStr(k, s) ? (uint8_t)strtoul(s.c_str(), nullptr, 10) : def; }
int Preferences::getInt(const char* k, int def) { std::string s; return getValStr(k, s) ? (int)strtol(s.c_str(), nullptr, 10) : def; }
uint32_t Preferences::getUInt(const char* k, uint32_t def) { std::string s; return getValStr(k, s) ? (uint32_t)strtoul(s.c_str(), nullptr, 10) : def; }
uint16_t Preferences::getUShort(const char* k, uint16_t def) { std::string s; return getValStr(k, s) ? (uint16_t)strtoul(s.c_str(), nullptr, 10) : def; }
float Preferences::getFloat(const char* k, float def) { std::string s; return getValStr(k, s) ? (float)strtod(s.c_str(), nullptr) : def; }
String Preferences::getString(const char* k, const String& def) { std::string s; return getValStr(k, s) ? String(s) : def; }

// ---------------- WiFi ----------------
int WiFiClass::status() { return simRt().wifiStatus; }
wifi_mode_t WiFiClass::getMode() { return (wifi_mode_t)simRt().wifiMode; }
void WiFiClass::mode(wifi_mode_t m) { simRt().wifiMode = (int)m; if (m == WIFI_OFF) simRt().wifiStatus = WL_DISCONNECTED; }
void WiFiClass::mode(int m) { mode((wifi_mode_t)m); }
void WiFiClass::persistent(bool) {}
void WiFiClass::disconnect(bool wifioff, bool eraseap) {
  (void)wifioff; (void)eraseap;
  simRt().wifiStatus = WL_DISCONNECTED;
}
void WiFiClass::begin(const char* ssid, const char* pass) {
  simRt().wifiSsidStr = ssid ? ssid : "";
  simRt().wifiPskStr = pass ? pass : "";
}
void WiFiClass::reconnect() {}
void WiFiClass::setAutoReconnect(bool) {}
void WiFiClass::setSleep(bool) {}
int WiFiClass::RSSI() { return simRt().wifiRssi; }
int WiFiClass::RSSI(int) { return simRt().wifiRssi; }
String WiFiClass::SSID() { return String(simRt().wifiSsidStr); }
String WiFiClass::SSID(int) { return String(simRt().wifiSsidStr); }
String WiFiClass::psk() { return String(simRt().wifiPskStr); }
int WiFiClass::channel(int) { return 1; }
int WiFiClass::encryptionType(int) { return 4; }
int WiFiClass::scanNetworks() { return 0; }
void WiFiClass::scanDelete() {}
bool WiFiClass::softAP(const char*, const char*) { return true; }
IPAddress WiFiClass::softAPIP() { return IPAddress(0x0104A8C0u); }
bool WiFiClass::softAPdisconnect(bool) { return true; }
IPAddress WiFiClass::localIP() {
  unsigned a = 192, b = 168, c = 1, d = 80;
  sscanf(simRt().wifiIp.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d);
  return IPAddress(a | (b << 8) | (c << 16) | (d << 24));
}

// ---------------- WiFiUDP (real sendto to loopback test port) ----------------
static int ensureUdpSocket() {
  if (simRt().udpSockFd >= 0) return simRt().udpSockFd;
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
  simRt().udpSockFd = fd;
  return fd;
}

bool WiFiUDP::begin(uint16_t port) { (void)port; ensureUdpSocket(); return true; }
bool WiFiUDP::beginPacket(const char* ip, uint16_t port) {
  strncpy(destIp_, ip ? ip : "", sizeof(destIp_) - 1);
  destIp_[sizeof(destIp_) - 1] = 0;
  destPort_ = port;
  len_ = 0;
  return true;
}
bool WiFiUDP::beginPacket(uint32_t ip, uint16_t port) {
  char b[24];
  snprintf(b, sizeof(b), "%u.%u.%u.%u", (unsigned)(ip & 255), (unsigned)((ip >> 8) & 255),
           (unsigned)((ip >> 16) & 255), (unsigned)((ip >> 24) & 255));
  return beginPacket(b, port);
}
size_t WiFiUDP::write(const uint8_t* data, size_t len) {
  size_t room = sizeof(buf_) - len_;
  size_t n = len < room ? len : room;
  if (n) memcpy(buf_ + len_, data, n);
  len_ += n;
  return n;
}
int WiFiUDP::endPacket() {
  simRt().udpPacketsSent++;
  strncpy(simRt().udpLastDest, destIp_, sizeof(simRt().udpLastDest) - 1);
  simRt().udpLastPort = destPort_;
  SimUdpRec rec{};
  rec.len = (uint16_t)(len_ < sizeof(rec.b) ? len_ : sizeof(rec.b));
  rec.timeMs = (uint32_t)millis();
  memcpy(rec.b, buf_, rec.len);
  if (simRt().udpLog.size() < 50000) simRt().udpLog.push_back(rec);

  if (simRt().udpTestPort != 0) {
    int fd = ensureUdpSocket();
    if (fd >= 0) {
      struct sockaddr_in sa{};
      sa.sin_family = AF_INET;
      sa.sin_port = htons(simRt().udpTestPort);
      sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      ssize_t r = sendto(fd, buf_, len_, 0, (struct sockaddr*)&sa, sizeof(sa));
      if (r < 0) simRt().udpSendFailures++;
    }
  }
  len_ = 0;
  return 1;
}

// ---------------- RadioLib SX1262 ----------------
uint32_t SX1262::airtimeUs(size_t payloadLen) const {
  double tsymUs = pow(2.0, (double)sf_) * 1e6 / (bw_ * 1000.0);
  double de = (sf_ >= 11) ? 1.0 : 0.0;
  double numer = 8.0 * (double)payloadLen - 4.0 * (double)sf_ + 28.0 + 16.0;
  double denom = 4.0 * ((double)sf_ - 2.0 * de);
  double ceilTerm = ceil(fmax(numer, 0.0) / denom);
  double crFactor = (cr_ >= 5 && cr_ <= 8) ? (double)cr_ : 5.0;
  double payloadSymb = 8.0 + ceilTerm * crFactor;
  double totalSymb = 12.25 + payloadSymb;
  return (uint32_t)ceil(totalSymb * tsymUs);
}

int SX1262::begin(float freq, float bw, uint8_t sf, uint8_t cr) {
  freq_ = freq; bw_ = bw; sf_ = sf; cr_ = cr;
  simRt().loraFreq = freq; simRt().loraBw = bw; simRt().loraSf = sf; simRt().loraCr = cr;
  return RADIOLIB_ERR_NONE;
}
int SX1262::setOutputPower(int p) { (void)p; return RADIOLIB_ERR_NONE; }
int SX1262::startReceive() { receiving_ = true; simRt().loraReceiving = true; return RADIOLIB_ERR_NONE; }
int SX1262::standby() { receiving_ = false; simRt().loraReceiving = false; return RADIOLIB_ERR_NONE; }
int SX1262::sleep() { receiving_ = false; simRt().loraReceiving = false; return RADIOLIB_ERR_NONE; }

int SX1262::transmit(uint8_t* data, size_t len) {
  uint32_t airUs = airtimeUs(len);
  uint32_t airMs = (airUs + 999u) / 1000u;
  if (airMs == 0) airMs = 1;
  simRt().loraTxAirtimeCount += airMs;
  receiving_ = false;
  simRt().loraReceiving = false;
  if (simRt().loraTxHook) simRt().loraTxHook(simRt().instTag, data, len, airMs);
  delay(airMs);
  receiving_ = true;
  simRt().loraReceiving = true;
  return RADIOLIB_ERR_NONE;
}

int SX1262::readData(uint8_t* out, size_t len) {
  if (simRt().loraRxQ.empty()) return RADIOLIB_ERR_RX_TIMEOUT;
  std::vector<uint8_t> f = simRt().loraRxQ.front();
  simRt().loraRxQ.pop_front();
  memset(out, 0, len);
  size_t n = f.size() < len ? f.size() : len;
  if (n) memcpy(out, f.data(), n);
  loraEventFlag = !simRt().loraRxQ.empty();
  return RADIOLIB_ERR_NONE;
}
float SX1262::getRSSI(bool packet) { (void)packet; return simRt().loraRssi; }
float SX1262::getSNR() { return simRt().loraSnr; }
int16_t SX1262::setFrequency(float mhz) { freq_ = mhz; simRt().loraFreq = mhz; return RADIOLIB_ERR_NONE; }

// ---------------- Adafruit_SSD1306 pixel-exact shim ----------------
Adafruit_SSD1306::Adafruit_SSD1306(int16_t w, int16_t h, TwoWire* twi, int8_t rst)
    : _width(w), _height(h), cursor_x(0), cursor_y(0), textsize_x(1), textsize_y(1),
      textcolor(SSD1306_WHITE), textbgcolor(SSD1306_WHITE), wrap(true), _cp437(false),
      _utf8(false), gfxFont(NULL) {
  (void)twi; (void)rst;
  memset(buffer_, 0, sizeof(buffer_));
}

bool Adafruit_SSD1306::begin(uint8_t switchvcc, uint8_t i2caddr) {
  (void)switchvcc; (void)i2caddr;
  clearDisplay();
  return true;
}

void Adafruit_SSD1306::clearDisplay() {
  memset(buffer_, 0, sizeof(buffer_));
  simRt().frameTextRuns.clear();
}

void Adafruit_SSD1306::display() {}

void Adafruit_SSD1306::rawPixel(int16_t x, int16_t y, uint16_t color) {
  if (x < 0 || x >= _width || y < 0 || y >= _height) return;
  uint8_t* p = &buffer_[(size_t)x + ((size_t)y / 8u) * (size_t)_width];
  uint8_t m = (uint8_t)(1u << (y & 7));
  if (color == SSD1306_WHITE) *p |= m;
  else if (color == SSD1306_BLACK) *p &= (uint8_t)~m;
  else if (color == SSD1306_INVERSE) *p ^= m;
}

void Adafruit_SSD1306::drawPixel(int16_t x, int16_t y, uint16_t color) { rawPixel(x, y, color); }

void Adafruit_SSD1306::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  for (int16_t yy = 0; yy < h; ++yy)
    for (int16_t xx = 0; xx < w; ++xx)
      rawPixel(x + xx, y + yy, color);
}

void Adafruit_SSD1306::fillScreen(uint16_t color) { fillRect(0, 0, _width, _height, color); }
void Adafruit_SSD1306::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) { fillRect(x, y, w, 1, color); }
void Adafruit_SSD1306::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) { fillRect(x, y, 1, h, color); }

void Adafruit_SSD1306::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  drawFastHLine(x, y, w, color);
  drawFastHLine(x, y + h - 1, w, color);
  drawFastVLine(x, y, h, color);
  drawFastVLine(x + w - 1, y, h, color);
}

void Adafruit_SSD1306::writeLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) {
  int16_t steep = abs(y1 - y0) > abs(x1 - x0);
  if (steep) { int16_t t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
  if (x0 > x1) { int16_t t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
  int16_t dx = x1 - x0, dy = abs(y1 - y0);
  int16_t err = dx / 2, ystep = (y0 < y1) ? 1 : -1;
  for (; x0 <= x1; x0++) {
    if (steep) rawPixel(y0, x0, color); else rawPixel(x0, y0, color);
    err -= dy;
    if (err < 0) { y0 += ystep; err += dx; }
  }
}

void Adafruit_SSD1306::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) {
  if (x0 == x1) {
    if (y0 > y1) { int16_t t = y0; y0 = y1; y1 = t; }
    drawFastVLine(x0, y0, y1 - y0 + 1, color);
    return;
  }
  if (y0 == y1) {
    if (x0 > x1) { int16_t t = x0; x0 = x1; x1 = t; }
    drawFastHLine(x0, y0, x1 - x0 + 1, color);
    return;
  }
  writeLine(x0, y0, x1, y1, color);
}

void Adafruit_SSD1306::drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color) {
  int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
  drawPixel(x0, y0 + r, color);
  drawPixel(x0, y0 - r, color);
  drawPixel(x0 + r, y0, color);
  drawPixel(x0 - r, y0, color);
  while (x < y) {
    if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
    x++; ddF_x += 2; f += ddF_x;
    drawPixel(x0 + x, y0 + y, color); drawPixel(x0 - x, y0 + y, color);
    drawPixel(x0 + x, y0 - y, color); drawPixel(x0 - x, y0 - y, color);
    drawPixel(x0 + y, y0 + x, color); drawPixel(x0 - y, y0 + x, color);
    drawPixel(x0 + y, y0 - x, color); drawPixel(x0 - y, y0 - x, color);
  }
}

static void fillCircleHelperImpl(Adafruit_SSD1306* self, int16_t x0, int16_t y0, int16_t r, uint16_t color) {
  int16_t f = 1 - r, ddF_x = 1, ddF_y = -2 * r, x = 0, y = r;
  int16_t px = x, py = y;
  while (x < y) {
    if (f >= 0) { y--; ddF_y += 2; f += ddF_y; }
    x++; ddF_x += 2; f += ddF_x;
    if (x < (y + 1)) {
      self->drawFastVLine(x0 + x, y0 - y, 2 * y + 1, color);
      self->drawFastVLine(x0 - x, y0 - y, 2 * y + 1, color);
    }
    if (y != py) {
      self->drawFastVLine(x0 + py, y0 - px, 2 * px + 1, color);
      self->drawFastVLine(x0 - py, y0 - px, 2 * px + 1, color);
      py = y;
    }
    px = x;
  }
}

void Adafruit_SSD1306::fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color) {
  drawFastVLine(x0, y0 - r, 2 * r + 1, color);
  fillCircleHelperImpl(this, x0, y0, r, color);
}

void Adafruit_SSD1306::setCursor(int16_t x, int16_t y) { cursor_x = x; cursor_y = y; }
void Adafruit_SSD1306::setTextSize(uint8_t s) { setTextSize(s, s); }
void Adafruit_SSD1306::setTextSize(uint8_t sx, uint8_t sy) { textsize_x = sx > 0 ? sx : 1; textsize_y = sy > 0 ? sy : 1; }
void Adafruit_SSD1306::setTextColor(uint16_t c) { textcolor = textbgcolor = c; }
void Adafruit_SSD1306::setTextColor(uint16_t c, uint16_t bg) { textcolor = c; textbgcolor = bg; }
void Adafruit_SSD1306::setFont(const GFXfont* f) { gfxFont = f; }

void Adafruit_SSD1306::charBounds(uint16_t c, int16_t* x, int16_t* y, int16_t* minx, int16_t* miny, int16_t* maxx, int16_t* maxy) {
  if (gfxFont) {
    if (c == '\n') { *x = 0; *y += textsize_y * gfxFont->yAdvance; }
    else if (c != '\r') {
      uint16_t first = gfxFont->first, last = gfxFont->last;
      if (c >= first && c <= last) {
        const GFXglyph* g = &gfxFont->glyph[c - first];
        uint8_t gw = g->width, gh = g->height, xa = g->xAdvance;
        int8_t xo = g->xOffset, yo = g->yOffset;
        if (wrap && ((*x + (((int16_t)xo + gw) * textsize_x)) > _width)) {
          *x = 0; *y += textsize_y * gfxFont->yAdvance;
        }
        int16_t tsx = textsize_x, tsy = textsize_y;
        int16_t x1 = *x + xo * tsx, y1 = *y + yo * tsy, x2 = x1 + gw * tsx - 1, y2 = y1 + gh * tsy - 1;
        if (x1 < *minx) *minx = x1;
        if (y1 < *miny) *miny = y1;
        if (x2 > *maxx) *maxx = x2;
        if (y2 > *maxy) *maxy = y2;
        *x += xa * tsx;
      }
    }
  } else {
    if (c == '\n') { *x = 0; *y += textsize_y * 8; }
    else if (c != '\r') {
      if (wrap && ((*x + textsize_x * 6) > _width)) { *x = 0; *y += textsize_y * 8; }
      int x2 = *x + textsize_x * 6 - 1, y2 = *y + textsize_y * 8 - 1;
      if (x2 > *maxx) *maxx = x2;
      if (y2 > *maxy) *maxy = y2;
      if (*x < *minx) *minx = *x;
      if (*y < *miny) *miny = *y;
      *x += textsize_x * 6;
    }
  }
}

void Adafruit_SSD1306::getTextBounds(const char* str, int16_t x, int16_t y, int16_t* x1, int16_t* y1, uint16_t* w, uint16_t* h) {
  int16_t minx = 0x7FFF, miny = 0x7FFF, maxx = -1, maxy = -1;
  int16_t bx = x, by = y;
  uint16_t bw = 0, bh = 0;
  uint16_t c;
  while ((c = (uint8_t)*str++)) charBounds(c, &x, &y, &minx, &miny, &maxx, &maxy);
  if (maxx >= minx) { bx = minx; bw = maxx - minx + 1; }
  if (maxy >= miny) { by = miny; bh = maxy - miny + 1; }
  if (x1) *x1 = bx;
  if (y1) *y1 = by;
  if (w) *w = bw;
  if (h) *h = bh;
}

static void updateInk(Adafruit_SSD1306::InkBox* ink, int px, int py, bool on) {
  if (!on) return;
  if (!ink->any) { ink->l = ink->r = px; ink->t = ink->b = py; ink->any = true; return; }
  if (px < ink->l) ink->l = px;
  if (px > ink->r) ink->r = px;
  if (py < ink->t) ink->t = py;
  if (py > ink->b) ink->b = py;
}

void Adafruit_SSD1306::drawGlyph(uint16_t c, uint16_t color, int16_t size_x, int16_t size_y, int16_t x, int16_t y, InkBox& ink) {
  if (!gfxFont) {
    if ((x >= _width) || (y >= _height) || ((x + 6 * size_x - 1) < 0) || ((y + 8 * size_y - 1) < 0)) return;
    if (!_cp437 && (c >= 176)) c++;
    uint16_t bg = textbgcolor;
    for (int8_t i = 0; i < 5; i++) {
      uint8_t line = SIM_GLCD_FONT[c * 5 + i];
      for (int8_t j = 0; j < 8; j++, line >>= 1) {
        bool on = (line & 1) != 0;
        int16_t bx = x + i * size_x, by = y + j * size_y;
        if (on) {
          for (int sy = 0; sy < size_y; ++sy)
            for (int sx = 0; sx < size_x; ++sx) {
              rawPixel(bx + sx, by + sy, color);
              updateInk(&ink, bx + sx, by + sy, true);
            }
        } else if (bg != color) {
          for (int sy = 0; sy < size_y; ++sy)
            for (int sx = 0; sx < size_x; ++sx) rawPixel(bx + sx, by + sy, bg);
        }
      }
    }
    if (bg != color) {
      for (int sy = 0; sy < size_y * 8; ++sy)
        for (int sx = 0; sx < size_x; ++sx) rawPixel(x + 5 * size_x + sx, y + sy, bg);
    }
  } else {
    c -= gfxFont->first;
    const GFXglyph* g = &gfxFont->glyph[c];
    uint16_t bo = g->bitmapOffset;
    uint8_t w = g->width, h = g->height;
    int8_t xo = g->xOffset, yo = g->yOffset;
    int16_t xo16 = 0, yo16 = 0;
    if (size_x > 1 || size_y > 1) { xo16 = xo; yo16 = yo; }
    int16_t gx = x + xo * size_x, gy = y + yo * size_y;
    if ((gx >= _width) || (gy >= _height) || ((gx + w * size_x - 1) < 0) || ((gy + h * size_y - 1) < 0)) return;
    uint8_t bits = 0, bit = 0;
    for (uint8_t yy = 0; yy < h; yy++) {
      for (uint8_t xx = 0; xx < w; xx++) {
        if (!(bit++ & 7)) bits = gfxFont->bitmap[bo++];
        if (bits & 0x80) {
          int16_t px0 = (size_x == 1 && size_y == 1) ? (x + xo + xx) : (x + (xo16 + xx) * size_x);
          int16_t py0 = (size_x == 1 && size_y == 1) ? (y + yo + yy) : (y + (yo16 + yy) * size_y);
          for (int sy = 0; sy < size_y; ++sy)
            for (int sx = 0; sx < size_x; ++sx) {
              rawPixel(px0 + sx, py0 + sy, color);
              updateInk(&ink, px0 + sx, py0 + sy, true);
            }
        }
        bits <<= 1;
      }
    }
  }
}

static void pushDet(SimDetEvent ev) {
  if (simRt().detEvents.size() < 200000) simRt().detEvents.push_back(ev);
}

static void sanitizeLabel(char* dst, size_t cap, const char* src) {
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 5 < cap; ++i) {
    uint8_t c = (uint8_t)src[i];
    if (c >= 32 && c < 127) dst[j++] = (char)c;
    else {
      int n = snprintf(dst + j, cap - j, "<%02X>", (unsigned)c);
      j += (n > 0) ? (size_t)n : 0;
    }
  }
  dst[j < cap ? j : cap - 1] = '\0';
}

size_t Adafruit_SSD1306::writeStringDet(const char* s) {
  if (!s) return 0;
  SimTextRun run{};
  run.cursorX = cursor_x;
  run.cursorY = cursor_y;
  run.wrapped = false;
  run.hasInk = false;
  InkBox ink{0, 0, -1, -1, false};
  int fullAdvance = 0;
  bool wrappedByWidth = false;

  for (size_t i = 0; s[i]; ++i) {
    uint16_t c = (uint8_t)s[i];
    if (!gfxFont) {
      if (c == '\n') {
        cursor_x = 0; cursor_y += textsize_y * 8; run.wrapped = true;
      } else if (c != '\r') {
        if (wrap && ((cursor_x + textsize_x * 6) > _width)) {
          cursor_x = 0; cursor_y += textsize_y * 8; run.wrapped = true; wrappedByWidth = true;
        }
        drawGlyph(c, textcolor, textsize_x, textsize_y, cursor_x, cursor_y, ink);
        cursor_x += textsize_x * 6;
        fullAdvance += textsize_x * 6;
      }
    } else {
      if (c == '\n') {
        cursor_x = 0; cursor_y += textsize_y * (uint8_t)gfxFont->yAdvance; run.wrapped = true;
      } else if (c != '\r') {
        uint16_t first = gfxFont->first, last = gfxFont->last;
        if (c >= first && c <= last) {
          const GFXglyph* g = &gfxFont->glyph[c - first];
          uint8_t w = g->width, h = g->height;
          int8_t xo = g->xOffset;
          if ((w > 0) && (h > 0)) {
            if (wrap && ((cursor_x + textsize_x * (xo + w)) > _width)) {
              cursor_x = 0; cursor_y += textsize_y * (uint8_t)gfxFont->yAdvance; run.wrapped = true; wrappedByWidth = true;
            }
            drawGlyph(c, textcolor, textsize_x, textsize_y, cursor_x, cursor_y, ink);
          }
          cursor_x += (uint8_t)g->xAdvance * (int16_t)textsize_x;
          fullAdvance += (uint8_t)g->xAdvance * (int16_t)textsize_x;
        } else {
          SimDetEvent ev{};
          ev.type = 3;
          ev.cursorX = cursor_x; ev.cursorY = cursor_y;
          ev.textWidth = 0; ev.textHeight = 0;
          ev.inkL = ev.inkT = ev.inkR = ev.inkB = 0;
          ev.charCode = (int)c;
          sanitizeLabel(ev.text, sizeof(ev.text), s);
          pushDet(ev);
        }
      }
    }
  }

  run.advanceW = fullAdvance;
  run.fontH = gfxFont ? (int)(textsize_y * gfxFont->yAdvance) : (int)(textsize_y * 8);
  run.hasInk = ink.any;
  if (ink.any) { run.inkL = ink.l; run.inkT = ink.t; run.inkR = ink.r; run.inkB = ink.b; }
  sanitizeLabel(run.text, sizeof(run.text), s);

  auto fillEv = [&](SimDetEvent& ev, int type) {
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.cursorX = run.cursorX; ev.cursorY = run.cursorY;
    ev.textWidth = run.advanceW; ev.textHeight = run.fontH;
    ev.inkL = run.inkL; ev.inkT = run.inkT; ev.inkR = run.inkR; ev.inkB = run.inkB;
    strncpy(ev.text, run.text, sizeof(ev.text) - 1);
  };

  if (run.cursorX + run.advanceW > _width || wrappedByWidth || (run.hasInk && (run.inkL < 0 || run.inkR >= _width))) {
    SimDetEvent ev; fillEv(ev, 1); pushDet(ev);
  }
  if (run.cursorY < 0 || run.cursorY + run.fontH > _height || (run.hasInk && (run.inkT < 0 || run.inkB >= _height))) {
    SimDetEvent ev; fillEv(ev, 2); pushDet(ev);
  }

  if (run.hasInk) {
    for (const auto& prev : simRt().frameTextRuns) {
      if (!prev.hasInk) continue;
      int ol = run.inkL > prev.inkL ? run.inkL : prev.inkL;
      int orr = run.inkR < prev.inkR ? run.inkR : prev.inkR;
      int ot = run.inkT > prev.inkT ? run.inkT : prev.inkT;
      int ob = run.inkB < prev.inkB ? run.inkB : prev.inkB;
      if (ol <= orr && ot <= ob && (orr - ol + 1) >= 2 && (ob - ot + 1) >= 2) {
        SimDetEvent ev; fillEv(ev, 4);
        ev.inkL = ol; ev.inkT = ot; ev.inkR = orr; ev.inkB = ob;
        snprintf(ev.text, sizeof(ev.text), "%.40s | %.40s", prev.text, run.text);
        pushDet(ev);
        break;
      }
    }
  }

  simRt().frameTextRuns.push_back(run);
  return strlen(s);
}

size_t Adafruit_SSD1306::print(const char* s) { return writeStringDet(s); }
size_t Adafruit_SSD1306::print(char c) { char b[2] = {c, 0}; return writeStringDet(b); }
size_t Adafruit_SSD1306::print(int v) { char b[32]; snprintf(b, 32, "%d", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(unsigned int v) { char b[32]; snprintf(b, 32, "%u", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(long v) { char b[32]; snprintf(b, 32, "%ld", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(unsigned long v) { char b[32]; snprintf(b, 32, "%lu", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(long long v) { char b[40]; snprintf(b, 40, "%lld", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(unsigned long long v) { char b[40]; snprintf(b, 40, "%llu", v); return writeStringDet(b); }
size_t Adafruit_SSD1306::print(double v, int digits) { char b[48]; snprintf(b, 48, "%.*f", digits, v); return writeStringDet(b); }

void Adafruit_SSD1306::copyGray8(uint8_t* out8192) const {
  if (simRt().hasSavedFrame) {
    memcpy(out8192, simRt().savedFrame, 8192);
    return;
  }
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 128; ++x) {
      uint8_t b = buffer_[x + (y / 8) * 128];
      out8192[y * 128 + x] = (b & (1u << (y & 7))) ? 255 : 0;
    }
  }
}
