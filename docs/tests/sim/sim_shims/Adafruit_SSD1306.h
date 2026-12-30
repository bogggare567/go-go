// Pixel-exact host SSD1306 shim: page buffer (x + (y/8)*WIDTH, bit 1<<(y&7)),
// real Adafruit_GFX charBounds/getTextBounds/write/drawChar algorithms, INVERSE via XOR,
// and layout detectors (textOverflow, textVerticalOverflow, missingGlyph, textInkOverlap).
#pragma once
#include <stdint.h>
#include "Arduino.h"
#include "Adafruit_GFX.h"

#define SSD1306_BLACK 0
#define SSD1306_WHITE 1
#define SSD1306_INVERSE 2
#define SSD1306_SWITCHCAPVCC 0x02
#define SSD1306_DISPLAYOFF 0xAE

class TwoWire;

class Adafruit_SSD1306 {
 public:
  Adafruit_SSD1306(int16_t w = 128, int16_t h = 64, TwoWire* twi = nullptr, int8_t rst = -1);

  bool begin(uint8_t switchvcc = SSD1306_SWITCHCAPVCC, uint8_t i2caddr = 0x3C);
  void clearDisplay();
  void display();
  void ssd1306_command(uint8_t c) { (void)c; }

  int16_t width() const { return _width; }
  int16_t height() const { return _height; }

  void drawPixel(int16_t x, int16_t y, uint16_t color);
  void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
  void fillScreen(uint16_t color);
  void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color);
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color);
  void drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color);
  void fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color);

  void setCursor(int16_t x, int16_t y);
  void setTextSize(uint8_t s);
  void setTextSize(uint8_t sx, uint8_t sy);
  void setTextColor(uint16_t c);
  void setTextColor(uint16_t c, uint16_t bg);
  void setFont(const GFXfont* f);

  void getTextBounds(const char* str, int16_t x, int16_t y, int16_t* x1, int16_t* y1, uint16_t* w, uint16_t* h);
  void getTextBounds(const String& str, int16_t x, int16_t y, int16_t* x1, int16_t* y1, uint16_t* w, uint16_t* h) {
    getTextBounds(str.c_str(), x, y, x1, y1, w, h);
  }

  size_t print(const char* s);
  size_t print(char c);
  size_t print(const String& s) { return print(s.c_str()); }
  size_t print(int v);
  size_t print(unsigned int v);
  size_t print(long v);
  size_t print(unsigned long v);
  size_t print(long long v);
  size_t print(unsigned long long v);
  size_t print(double v, int digits = 2);

  const uint8_t* pageBuffer() const { return buffer_; }
  void copyGray8(uint8_t* out8192) const;

  struct InkBox { int l, t, r, b; bool any; };

 private:
  int16_t _width, _height;
  int16_t cursor_x, cursor_y;
  uint8_t textsize_x, textsize_y;
  uint16_t textcolor, textbgcolor;
  bool wrap, _cp437, _utf8;
  const GFXfont* gfxFont;
  uint8_t buffer_[1024];

  size_t writeStringDet(const char* s);
  void charBounds(uint16_t c, int16_t* x, int16_t* y, int16_t* minx, int16_t* miny, int16_t* maxx, int16_t* maxy);
  void drawGlyph(uint16_t c, uint16_t color, int16_t size_x, int16_t size_y, int16_t x, int16_t y, InkBox& ink);
  void writeLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
  void rawPixel(int16_t x, int16_t y, uint16_t color);
};
