// RadioLib shim (RadioLib 7 API path) with realistic LoRa airtime delay via sim delay hook
// and per-instance RX FIFO injected by the host channel model.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <math.h>

#define RADIOLIB_VERSION_MAJOR 7
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_ERR_RX_TIMEOUT (-1)
#define RADIOLIB_LORA_SYNC_WORD_PRIVATE 0x12

class Module {
 public:
  Module(int nss, int dio1, int rst, int busy) { (void)nss; (void)dio1; (void)rst; (void)busy; }
};

class SX1262 {
 public:
  SX1262(Module* mod) { (void)mod; }

  int begin(float freq, float bw, uint8_t sf, uint8_t cr);
  int setOutputPower(int p);
  void setDio1Action(void (*fn)(void)) { (void)fn; }
  int startReceive();
  int standby();
  int sleep();
  int transmit(uint8_t* data, size_t len);
  int readData(uint8_t* out, size_t len);
  float getRSSI(bool packet = true);
  float getSNR();
  int16_t setFrequency(float mhz);

  uint32_t airtimeUs(size_t payloadLen) const;

 private:
  float freq_ = 868.0f, bw_ = 125.0f;
  uint8_t sf_ = 7, cr_ = 5;
  bool receiving_ = true;
};
