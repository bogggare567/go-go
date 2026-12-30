// OSC 1.0 message serializer matching CNMAT OSCMessage wire format:
// address string NUL-terminated and aligned to 4 bytes, typetag string starting
// with ',' and NUL-padded to 4 bytes, args big-endian in exact tag order.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>

class OSCMessage {
 public:
  explicit OSCMessage(const char* addr) : addr_(addr ? addr : ""), tags_(",") {}
  OSCMessage() : tags_(",") {}

  void add(const char* s) {
    tags_ += "s";
    ordered_.push_back(0);
    strs_.push_back(s ? s : "");
  }
  void add(float f) {
    tags_ += "f";
    ordered_.push_back(1);
    uint32_t u;
    memcpy(&u, &f, 4);
    nums_.push_back(u);
  }
  void add(int i) {
    tags_ += "i";
    ordered_.push_back(2);
    nums_.push_back((uint32_t)i);
  }

  template <typename StreamT>
  size_t send(StreamT& s) const {
    std::vector<uint8_t> out;
    pushStr(out, addr_);
    pushStr(out, tags_);
    size_t nIdx = 0, sIdx = 0;
    for (int kind : ordered_) {
      if (kind == 0) {
        pushStr(out, strs_[sIdx++]);
      } else {
        uint32_t u = nums_[nIdx++];
        out.push_back((uint8_t)(u >> 24));
        out.push_back((uint8_t)(u >> 16));
        out.push_back((uint8_t)(u >> 8));
        out.push_back((uint8_t)u);
      }
    }
    return s.write(out.data(), out.size());
  }

  void empty() {
    tags_ = ",";
    ordered_.clear();
    strs_.clear();
    nums_.clear();
  }

 private:
  std::string addr_, tags_;
  std::vector<int> ordered_;
  std::vector<std::string> strs_;
  std::vector<uint32_t> nums_;

  static void pushStr(std::vector<uint8_t>& out, const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) out.push_back((uint8_t)s[i]);
    out.push_back(0);
    while (out.size() % 4 != 0) out.push_back(0);
  }
};
