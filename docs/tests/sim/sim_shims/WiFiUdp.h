// WiFiUDP shim: board writes real datagram bytes; endPacket sends them with real POSIX sendto()
// to the local test receiver on 127.0.0.1:<simRt().udpTestPort> (loopback routing in host sim).
#pragma once
#include <stdint.h>
#include <stddef.h>

class WiFiUDP {
 public:
  bool begin(uint16_t port);
  bool beginPacket(const char* ip, uint16_t port);
  bool beginPacket(uint32_t ip, uint16_t port);
  size_t write(const uint8_t* data, size_t len);
  int endPacket();
  int parsePacket() { return 0; }
  int read() { return -1; }
  int read(uint8_t*, size_t) { return 0; }
  void flush() {}

 private:
  char destIp_[32] = {0};
  uint16_t destPort_ = 0;
  uint8_t buf_[2048];
  size_t len_ = 0;
};
