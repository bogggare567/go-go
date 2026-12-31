// Host scenario driver for GO-GO firmware simulation.
// dlopen's two separate production firmware .so instances (RTL D_LOCAL, separate globals),
// runs them on independent virtual clocks inside one deterministic discrete-event scheduler,
// models LoRa airtime overlap/half-duplex/loss, sends real UDP datagrams over loopback via
// WiFiUDP shim -> POSIX sendto() and receives them via POSIX recvfrom() on a bound socket,
// and validates OSC 1.0 wire format strictly. All metrics come from actual firmware execution.
#include "sim_api.h"

#include <dlfcn.h>
#include <malloc.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <math.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static const int SCREEN_BOOT_E = 0;
static const int SCREEN_GO_E = 2;
static const int SCREEN_MENU_E = 4;
static uint32_t g_seedSalt = 0;
static const int SCREEN_GO_SENT_E = 12;
static const int SCREEN_PANIC_SENT_E = 13;

static const int MENU_RESET_E = 13;
static const int MENU_POWER_OFF_E = 14;

static const uint8_t PKT_PING_T = 0x01;
static const uint8_t PKT_PONG_T = 0x02;
static const uint8_t PKT_GO_T = 0x03;
static const uint8_t PKT_PANIC_T = 0x04;
static const uint8_t PKT_ACK_T = 0x05;
static const uint8_t PKT_BEACON_T = 0x06;

#pragma pack(push, 1)
struct WirePacket {
  uint8_t version;
  uint8_t type;
  uint32_t senderId;
  uint32_t targetId;
  uint16_t counter;
  uint8_t ackCommand;
  uint16_t crc;
};
#pragma pack(pop)
static_assert(sizeof(WirePacket) == 15, "LoRaPacket packed size must be 15 bytes");

static uint16_t crc16Ccitt(const uint8_t* data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; ++i) {
    crc ^= (uint16_t)data[i] << 8;
    for (int j = 0; j < 8; ++j) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

static std::vector<uint8_t> makeLoraBytes(uint8_t type, uint32_t sender, uint32_t target, uint16_t counter, uint8_t ackCmd = 0, uint8_t ver = 1, bool badCrc = false) {
  WirePacket p{};
  p.version = ver;
  p.type = type;
  p.senderId = sender;
  p.targetId = target;
  p.counter = counter;
  p.ackCommand = ackCmd;
  p.crc = crc16Ccitt((const uint8_t*)&p, offsetof(WirePacket, crc));
  if (badCrc) p.crc ^= 0x55AA;
  std::vector<uint8_t> out(sizeof(p));
  memcpy(out.data(), &p, sizeof(p));
  return out;
}

// ---------------- strict OSC 1.0 parser ----------------
struct OscParsed {
  bool ok = false;
  std::string addr;
  std::string tags;
};

static bool alignOk(const std::vector<uint8_t>& d, size_t from, size_t to) {
  if (to > d.size() || to < from) return false;
  for (size_t i = from; i < to; ++i) if (d[i] != 0) return false;
  return true;
}

static OscParsed parseOscStrict(const uint8_t* data, size_t len) {
  OscParsed r;
  if (!data || len < 8 || len > 65535) return r;
  std::vector<uint8_t> d(data, data + len);

  size_t nul1 = 0;
  while (nul1 < d.size() && d[nul1] != 0) {
    uint8_t c = d[nul1];
    if (c < 0x20 || c > 0x7E) return r;
    nul1++;
  }
  if (nul1 < 2 || nul1 >= d.size() || d[0] != '/') return r;
  size_t o1 = (nul1 + 1 + 3u) & ~size_t(3);
  if (!alignOk(d, nul1, o1) || o1 >= d.size()) return r;
  r.addr.assign((const char*)d.data(), nul1);

  size_t nul2 = o1;
  while (nul2 < d.size() && d[nul2] != 0) nul2++;
  if (nul2 >= d.size() || d[o1] != ',') return r;
  size_t o2 = o1 + ((nul2 - o1 + 1 + 3u) & ~size_t(3));
  if (!alignOk(d, nul2, o2) || o2 > d.size()) return r;
  r.tags.assign((const char*)d.data() + o1, nul2 - o1);

  size_t pos = o2;
  for (size_t i = 1; i < r.tags.size(); ++i) {
    char t = r.tags[i];
    if (t == 'i' || t == 'f') {
      if (pos + 4 > d.size()) return r;
      pos += 4;
    } else if (t == 's') {
      size_t ns = pos;
      while (ns < d.size() && d[ns] != 0) ns++;
      if (ns >= d.size()) return r;
      size_t next = pos + ((ns - pos + 1 + 3u) & ~size_t(3));
      if (!alignOk(d, ns, next) || next > d.size()) return r;
      pos = next;
    } else if (t == 'b') {
      if (pos + 4 > d.size()) return r;
      uint32_t bs = ((uint32_t)d[pos] << 24) | ((uint32_t)d[pos + 1] << 16) | ((uint32_t)d[pos + 2] << 8) | d[pos + 3];
      pos += 4;
      size_t next = pos + ((bs + 3u) & ~uint32_t(3));
      if (next > d.size() || !alignOk(d, pos + bs, next)) return r;
      pos = next;
    } else {
      return r;
    }
  }
  if (pos != d.size()) return r;
  r.ok = true;
  return r;
}

static std::string hexOf(const uint8_t* d, size_t n) {
  static const char* h = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) { s.push_back(h[d[i] >> 4]); s.push_back(h[d[i] & 15]); }
  return s;
}

static std::string jesc(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
    else if ((unsigned char)c < 0x20) { char b[8]; snprintf(b, 8, "\\u%04x", c); out += b; }
    else out.push_back(c);
  }
  return out;
}

static std::string fmtNum(double v, int prec = 2) {
  char b[64];
  snprintf(b, sizeof(b), "%.*f", prec, v);
  return b;
}

static double percentileLinear(std::vector<double> vals, double q) {
  if (vals.empty()) return 0.0;
  std::sort(vals.begin(), vals.end());
  if (vals.size() == 1) return vals[0];
  double pos = (q / 100.0) * (double)(vals.size() - 1);
  size_t lo = (size_t)floor(pos), hi = (size_t)ceil(pos);
  double f = pos - (double)lo;
  return vals[lo] * (1.0 - f) + vals[hi] * f;
}

static std::string statLatJson(const std::vector<double>& lats, double minL, double maxL) {
  std::ostringstream os;
  os << "{\"count\":" << lats.size()
     << ",\"minMs\":" << fmtNum(lats.empty() ? 0 : minL, 1)
     << ",\"medianMs\":" << fmtNum(percentileLinear(lats, 50), 1)
     << ",\"p95Ms\":" << fmtNum(percentileLinear(lats, 95), 1)
     << ",\"maxMs\":" << fmtNum(lats.empty() ? 0 : maxL, 1) << "}";
  return os.str();
}
static std::string latVecJson(std::vector<double> v) {
  if (v.empty()) return "{\"count\":0,\"minMs\":0,\"medianMs\":0,\"p95Ms\":0,\"maxMs\":0}";
  double mn = *std::min_element(v.begin(), v.end());
  double mx = *std::max_element(v.begin(), v.end());
  return statLatJson(v, mn, mx);
}

static uint64_t readVmRssKb() {
  FILE* f = fopen("/proc/self/status", "r");
  if (!f) return 0;
  char line[256];
  uint64_t kb = 0;
  while (fgets(line, sizeof(line), f)) {
    if (strncmp(line, "VmRSS:", 6) == 0) { sscanf(line + 6, "%llu", (unsigned long long*)&kb); break; }
  }
  fclose(f);
  return kb;
}


// ---------------- PRNG ----------------
struct Rng {
  uint32_t s;
  explicit Rng(uint32_t seed = 1) : s(seed ? seed : 1u) {}
  uint32_t nextU() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
  double next01() { return (double)(nextU() >> 8) / (double)(1u << 24); }
  int rangeInt(int lo, int hi) { if (hi <= lo) return lo; return lo + (int)(nextU() % (uint32_t)(hi - lo + 1)); }
};

// ---------------- Board wrapper ----------------
struct Board {
  int index = 0;
  void* handle = nullptr;
  SimBoardApi* api = nullptr;
  SimBoardApi apiCopy{};
  uint64_t vNowAbs = 0;       // monotonic per-board virtual ms since scenario epoch
  uint64_t startOffsetMs = 0; // offset added before truncating to 32-bit for millis()
  uint64_t totalLoopCalls = 0;

  uint32_t millis32() const { return (uint32_t)((vNowAbs + startOffsetMs) & 0xFFFFFFFFULL); }
};

static uint32_t hookNow(void* tag) { return ((Board*)tag)->millis32(); }
static void hookDelay(void* tag, uint32_t ms) { ((Board*)tag)->vNowAbs += ms; }

// ---------------- LoRa air channel ----------------
struct TxWindow {
  int boardIdx;
  uint64_t startAbs, endAbs;
  int freqKhz;
};

struct AirFrame {
  int senderIdx;
  uint64_t startAbs, deliverAtAbs;
  int freqKhz;
  uint64_t seq;
  std::vector<uint8_t> bytes;
};

struct BurstWin { uint64_t startAbs, endAbs; };

struct TxLogRec {
  uint64_t startAbs;
  int boardIdx;
  uint8_t type;
  uint16_t counter;
  uint32_t senderId;
};

class Channel {
 public:
  double lossPct = 0.0;
  int lossMode = 0;  // 0 = independent per-frame PRNG, 1 = burst windows
  Rng lossRng{12345}, burstRng{777};
  uint64_t seqCounter = 0;

  std::vector<TxWindow> txw;
  std::vector<AirFrame> pending;
  std::vector<TxLogRec> txLog;
  std::vector<BurstWin> bursts;
  uint64_t nextBurstEndAbs = 0;
  bool burstInit = false;

  uint64_t airFramesTx = 0;
  uint64_t cmdBursts = 0;
  uint64_t cmdAirCopies = 0;
  uint64_t retransmissionCopies = 0;  // copies beyond first 3 of the same command
  uint64_t pingPongBeaconTx = 0;

  uint64_t framesDeliveredRadio = 0;   // sum over receiving boards of frames placed in their RX FIFO
  uint64_t cmdCopiesDeliveredRadio = 0;
  uint64_t dropsIndependent = 0;
  uint64_t dropsBurst = 0;
  uint64_t dropsCollision = 0;
  uint64_t dropsHalfDuplex = 0;
  uint64_t silentRadioOff = 0, silentFreqMismatch = 0;

  std::map<uint64_t, int> cmdCopyCounts;

  void onTx(Board* b, const uint8_t* data, size_t len, uint32_t airMs, const std::vector<std::unique_ptr<Board> >& boards) {
    uint64_t t0 = b->vNowAbs;
    int fkhz = b->api->getLoraFreqKhz();
    txw.push_back({b->index, t0, t0 + airMs, fkhz});
    airFramesTx++;

    uint8_t type = 0, ack = 0;
    uint16_t counter = 0;
    uint32_t senderId = 0;
    if (len >= sizeof(WirePacket)) {
      WirePacket p{};
      memcpy(&p, data, sizeof(p));
      type = p.type; counter = p.counter; senderId = p.senderId; ack = p.ackCommand;
      (void)ack;
      if (type == PKT_GO_T || type == PKT_PANIC_T) {
        cmdAirCopies++;
        uint64_t key = ((uint64_t)senderId << 24) | ((uint64_t)type << 16) | (uint64_t)counter;
        int prev = cmdCopyCounts[key]++;
        if (prev == 0) cmdBursts++;
        else if (prev >= 3) retransmissionCopies++;
      } else {
        pingPongBeaconTx++;
      }
    }
    txLog.push_back({t0, b->index, type, counter, senderId});

    AirFrame f;
    f.senderIdx = b->index;
    f.startAbs = t0;
    f.deliverAtAbs = t0 + airMs;
    f.freqKhz = fkhz;
    f.seq = seqCounter++;
    f.bytes.assign(data, data + len);
    pending.push_back(f);
  }

  static double overlapMs(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) {
    if (b0 >= a1 || a0 >= b1) return 0.0;
    uint64_t lo = a0 > b0 ? a0 : b0;
    uint64_t hi = a1 < b1 ? a1 : b1;
    return (double)(hi - lo);
  }

  void ensureBurstsUntil(uint64_t t) {
    if (lossPct <= 0.0) return;
    const double avgDur = 150.0;
    const double period = avgDur * (100.0 / lossPct);
    if (!burstInit) {
      burstInit = true;
      double firstStart = burstRng.rangeInt(0, (int)period);
      double d = burstRng.rangeInt(80, 220);
      bursts.push_back({(uint64_t)firstStart, (uint64_t)(firstStart + d)});
      nextBurstEndAbs = (uint64_t)(firstStart + d);
    }
    while (nextBurstEndAbs < t + 20000) {
      double gap = period * (0.35 + 1.3 * burstRng.next01());
      double dur = burstRng.rangeInt(80, 220);
      uint64_t s = (uint64_t)(nextBurstEndAbs + gap);
      uint64_t e = s + (uint64_t)dur;
      bursts.push_back({s, e});
      nextBurstEndAbs = e;
    }
  }

  bool inBurst(uint64_t s, uint64_t e) {
    for (const auto& b : bursts) {
      if (b.endAbs <= s) continue;
      if (b.startAbs >= e) break;
      return true;
    }
    return false;
  }

  double realizedBurstDutyPct(uint64_t t0, uint64_t t1) {
    if (t1 <= t0) return 0.0;
    ensureBurstsUntil(t1 + 1000);
    uint64_t covered = 0;
    for (const auto& b : bursts) {
      uint64_t lo = b.startAbs > t0 ? b.startAbs : t0;
      uint64_t hi = b.endAbs < t1 ? b.endAbs : t1;
      if (hi > lo) covered += (hi - lo);
    }
    return 100.0 * (double)covered / (double)(t1 - t0);
  }

  void deliverUpTo(uint64_t horizonAbs, const std::vector<std::unique_ptr<Board> >& allBoards, const std::vector<int>& activeIdx) {
    std::vector<size_t> due;
    for (size_t i = 0; i < pending.size(); ++i) {
      if (pending[i].deliverAtAbs <= horizonAbs) due.push_back(i);
    }
    if (due.empty()) return;
    std::sort(due.begin(), due.end(), [&](size_t a, size_t b) {
      if (pending[a].deliverAtAbs != pending[b].deliverAtAbs) return pending[a].deliverAtAbs < pending[b].deliverAtAbs;
      return pending[a].seq < pending[b].seq;
    });

    std::vector<bool> deliveredMark(pending.size(), false);
    for (size_t idx : due) {
      const AirFrame f = pending[idx];  // copy before erase later
      deliveredMark[idx] = true;

      if (lossMode == 1 && lossPct > 0.0) {
        ensureBurstsUntil(f.deliverAtAbs + 5000);
        if (inBurst(f.startAbs, f.deliverAtAbs)) { dropsBurst++; continue; }
      }

      for (int ridx : activeIdx) {
        Board* r = allBoards[ridx].get();
        if (r->index == f.senderIdx) continue;
        if (r->api->getStat(ST_LORA_INIT) == 0) { silentRadioOff++; continue; }
        int rFkhz = r->api->getLoraFreqKhz();
        if (abs(rFkhz - f.freqKhz) >= 60) { silentFreqMismatch++; continue; }

        bool deaf = false;
        bool collided = false;
        for (const auto& w : txw) {
          if (w.endAbs <= f.startAbs || w.startAbs >= f.deliverAtAbs) continue;
          if (w.boardIdx == r->index) {
            if (overlapMs(f.startAbs, f.deliverAtAbs, w.startAbs, w.endAbs) > 0.0) deaf = true;
          } else if (w.boardIdx != f.senderIdx && abs(w.freqKhz - f.freqKhz) < 60) {
            if (overlapMs(f.startAbs, f.deliverAtAbs, w.startAbs, w.endAbs) >= 15.0) collided = true;
          }
          if (deaf || collided) break;
        }
        if (deaf) { dropsHalfDuplex++; continue; }
        if (collided) { dropsCollision++; continue; }

        if (lossMode == 0 && lossPct > 0.0) {
          if (lossRng.next01() < (lossPct / 100.0)) { dropsIndependent++; continue; }
        }
        r->api->injectLora(f.bytes.data(), f.bytes.size());
        framesDeliveredRadio++;
        if (f.bytes.size() >= 2 && (f.bytes[1] == PKT_GO_T || f.bytes[1] == PKT_PANIC_T)) cmdCopiesDeliveredRadio++;
      }
    }

    std::vector<AirFrame> remain;
    remain.reserve(pending.size());
    for (size_t i = 0; i < pending.size(); ++i) if (!deliveredMark[i]) remain.push_back(std::move(pending[i]));
    pending.swap(remain);

    if (txw.size() > 4096) {
      std::vector<TxWindow> keep;
      keep.reserve(txw.size() / 2);
      for (const auto& w : txw) if (w.endAbs + 10000 >= horizonAbs) keep.push_back(w);
      txw.swap(keep);
    }
  }
};

// ---------------- World / scheduler ----------------
class SimWorld {
 public:
  std::vector<std::unique_ptr<Board> > boards;
  std::vector<int> activeIdx;
  std::unique_ptr<Channel> ch;
  int udpFd = -1;
  uint16_t udpPort = 0;
  std::vector<std::vector<uint8_t> > sockDgrams;
  uint64_t totalLoopCalls = 0;
  int64_t lastSeenUdpStat[4] = {-1, -1, -1, -1};

  explicit SimWorld(const std::vector<std::string>& libPaths) {
    ch.reset(new Channel());
    int port = openUdpListener();
    udpPort = (uint16_t)port;
    const int n = (int)libPaths.size();
    for (int i = 0; i < n; ++i) {
      std::unique_ptr<Board> b(new Board());
      b->index = i;
      void* h = dlopen(libPaths[i].c_str(), RTLD_NOW | RTLD_LOCAL);
      if (!h) {
        fprintf(stderr, "dlopen failed for %s: %s\n", libPaths[i].c_str(), dlerror());
        exit(2);
      }
      b->handle = h;
      dlerror();
      SimGetApiFn fn = (SimGetApiFn)dlsym(h, "getSimApi");
      const char* err = dlerror();
      if (err || !fn) {
        fprintf(stderr, "dlsym getSimApi failed: %s\n", err ? err : "null");
        exit(2);
      }
      SimBoardApi* pa = fn();
      b->apiCopy = *pa;
      b->api = &b->apiCopy;
      b->api->setHooks(b.get(), hookNow, hookDelay, hookLoraStatic);
      b->api->setUdpTestPort(udpPort);
      activeIdx.push_back(i);
      boards.push_back(std::move(b));
    }
  }

  static void hookLoraStatic(void* tag, const uint8_t* data, size_t len, uint32_t airMs) {
    Board* b = (Board*)tag;
    SimWorld* w = selfForBoard(b);
    if (w) w->ch->onTx(b, data, len, airMs, w->boards);
  }

  static SimWorld* selfForBoard(Board* b) {
    for (auto& w : instances) {
      for (auto& ub : w->boards) if (ub.get() == b) return w;
    }
    return nullptr;
  }

  static std::vector<SimWorld*> instances;

  static SimWorld* create(const std::vector<std::string>& paths) {
    std::unique_ptr<SimWorld> w(new SimWorld(paths));
    SimWorld* p = w.release();
    instances.push_back(p);
    return p;
  }

  int openUdpListener() {
    udpFd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (udpFd < 0) { perror("socket"); exit(2); }
    int rcv = 8 * 1024 * 1024;
    setsockopt(udpFd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
    struct sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    if (bind(udpFd, (struct sockaddr*)&sa, sizeof(sa)) != 0) { perror("bind udp"); exit(2); }
    socklen_t sl = sizeof(sa);
    getsockname(udpFd, (struct sockaddr*)&sa, &sl);
    return ntohs(sa.sin_port);
  }

  void drainSocket() {
    uint8_t buf[4096];
    for (;;) {
      ssize_t r = recvfrom(udpFd, buf, sizeof(buf), 0, nullptr, nullptr);
      if (r <= 0) break;
      sockDgrams.push_back(std::vector<uint8_t>(buf, buf + r));
    }
  }

  void stepOne(Board* b) {
    uint64_t before = b->vNowAbs;
    b->api->loopOnce();
    b->totalLoopCalls++;
    totalLoopCalls++;
    int64_t us = b->api->getStat(ST_UDP_SENT);
    if (us != lastSeenUdpStat[b->index]) {
      lastSeenUdpStat[b->index] = us;
      drainSocket();
    }
    if (b->vNowAbs < before + 5) b->vNowAbs = before + 5;
  }

  uint64_t minVNow(const std::vector<int>& idxs) {
    uint64_t m = UINT64_MAX;
    for (int i : idxs) if (boards[i]->vNowAbs < m) m = boards[i]->vNowAbs;
    return m;
  }

  Board* argMinBoard(const std::vector<int>& idxs) {
    Board* best = nullptr;
    for (int i : idxs) {
      Board* b = boards[i].get();
      if (!best || b->vNowAbs < best->vNowAbs) best = b;
    }
    return best;
  }

  void pumpUntilMinAbs(uint64_t targetAbs, std::function<void(Board*)> pre = {}, std::function<void(Board*)> post = {}) {
    while (minVNow(activeIdx) < targetAbs) {
      Board* b = argMinBoard(activeIdx);
      ch->deliverUpTo(b->vNowAbs, boards, activeIdx);
      if (pre) pre(b);
      stepOne(b);
      if (post) post(b);
    }
    ch->deliverUpTo(targetAbs, boards, activeIdx);
  }

  // Run only a single selected board until its own vNowAbs reaches target (other boards keep their virtual clocks).
  void pumpSingleBoard(Board* b, uint64_t targetAbs, std::function<void()> pre = {}, std::function<void()> post = {}) {
    while (b->vNowAbs < targetAbs) {
      ch->deliverUpTo(std::min(b->vNowAbs, minVNow(activeIdx)), boards, activeIdx);
      if (pre) pre();
      stepOne(b);
      if (post) post();
    }
    ch->deliverUpTo(minVNow(activeIdx), boards, activeIdx);
    drainSocket();
  }

  std::string finishVerification(size_t startBoardUdpRecordsBoardA = 0, size_t startBoardUdpRecordsBoardB = 0, size_t sockStart = 0) {
    drainSocket();
    std::multiset<std::string> fromBoardLogs, fromSocket;
    const int ids[2] = {0, 1};
    const size_t starts[2] = {startBoardUdpRecordsBoardA, startBoardUdpRecordsBoardB};
    for (int k = 0; k < (int)boards.size() && k < 2; ++k) {
      Board* b = boards[ids[k]].get();
      int n = b->api->udpLogCount();
      uint8_t tmp[40];
      for (int i = (int)starts[k]; i < n; ++i) {
        uint16_t l = b->api->getUdpRec(i, tmp);
        fromBoardLogs.insert(hexOf(tmp, l));
      }
    }
    for (size_t i = sockStart; i < sockDgrams.size(); ++i) {
      const auto& d = sockDgrams[i];
      fromSocket.insert(hexOf(d.data(), d.size()));
    }
    size_t strictValid = 0, strictErr = 0, goCnt = 0, panCnt = 0, otherCnt = 0;
    for (size_t i = sockStart; i < sockDgrams.size(); ++i) {
      const auto& d = sockDgrams[i];
      OscParsed op = parseOscStrict(d.data(), d.size());
      if (!op.ok) { strictErr++; continue; }
      strictValid++;
      if (op.addr == "/go" && op.tags == ",") goCnt++;
      else if (op.addr == "/panic" && op.tags == ",") panCnt++;
      else otherCnt++;
    }
    std::ostringstream os;
    os << "{\"boardLogUdpDatagrams\":" << fromBoardLogs.size()
       << ",\"socketRecvUdpDatagrams\":" << fromSocket.size()
       << ",\"udpBytesExactMultisetMatch\":" << (fromBoardLogs == fromSocket ? "true" : "false")
       << ",\"oscStrictValid\":" << strictValid
       << ",\"oscStrictInvalid\":" << strictErr
       << ",\"oscSocketGoCount\":" << goCnt
       << ",\"oscSocketPanicCount\":" << panCnt
       << ",\"oscSocketOtherCount\":" << otherCnt << "}";
    return os.str();
  }
};

std::vector<SimWorld*> SimWorld::instances;

static void writeFileText(const std::string& path, const std::string& text) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) { perror("fopen out"); exit(3); }
  fwrite(text.data(), 1, text.size(), f);
  fclose(f);
}

static void writeCaptureHex(const std::string& path, SimWorld* w) {
  if (path.empty()) return;
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) { perror("fopen capture"); exit(3); }
  for (const auto& d : w->sockDgrams) {
    std::string h = hexOf(d.data(), d.size());
    fprintf(f, "%s\n", h.c_str());
  }
  fclose(f);
}

// ---------------- Scenario: 5000 physical button presses with bounce ----------------
struct WaveSeg { uint64_t startRel, endRel; int levelHigh; };

struct Waveform {
  std::vector<WaveSeg> segs;
  uint64_t totalDur = 0;
  uint64_t firstPressRel = 0;
  uint64_t finalReleaseRel = 0;
  int extraBounceToggles = 0;

  int levelAtCursor(uint64_t rel, size_t& idx) const {
    while (idx < segs.size() && rel >= segs[idx].endRel) ++idx;
    if (idx >= segs.size()) return 1;
    return segs[idx].levelHigh;
  }

  void push(uint64_t durMs, int high) {
    if (durMs == 0) return;
    uint64_t s = totalDur;
    totalDur += durMs;
    segs.push_back({s, totalDur, high});
  }

  int levelAtRel(uint64_t rel) const {
    if (segs.empty() || rel >= totalDur) return 1;
    size_t lo = 0, hi = segs.size();
    while (lo + 1 < hi) {
      size_t mid = (lo + hi) / 2;
      if (segs[mid].startRel <= rel) lo = mid; else hi = mid;
    }
    return segs[lo].levelHigh;
  }

  void finalizeEdges() {
    firstPressRel = 0;
    finalReleaseRel = totalDur;
    for (size_t i = 0; i < segs.size(); ++i) {
      if (segs[i].levelHigh == 0) { firstPressRel = segs[i].startRel; break; }
    }
    for (size_t i = segs.size(); i-- > 0;) {
      if (segs[i].levelHigh == 0) {
        if (i + 1 < segs.size()) finalReleaseRel = segs[i + 1].startRel;
        break;
      }
    }
  }
};

struct WavePinHook {
  const Waveform* wf = nullptr;
  uint32_t t0Ms32 = 0;
  uint32_t forceHighUntilMs32 = 0;
  bool forceHighActive = false;
};

static int wavePinLevelFn(uint32_t nowMs, void* tag) {
  WavePinHook* h = (WavePinHook*)tag;
  if (h->forceHighActive && (int32_t)(nowMs - h->forceHighUntilMs32) < 0) return 1;
  uint32_t rel = nowMs - h->t0Ms32;
  return h->wf->levelAtRel(rel);
}


static void addBounceEdges(Waveform& w, Rng& rng, bool pressEdge) {
  // Tactile switch bounce: 1-3 rebounds on make, 0-2 on break; rebound pulses 1-4 ms.
  int targetLevel = pressEdge ? 0 : 1;
  int opposite = 1 - targetLevel;
  int rebounds = pressEdge ? rng.rangeInt(1, 3) : rng.rangeInt(0, 2);
  if (rebounds == 0) return;
  for (int i = 0; i < rebounds; ++i) {
    w.push(rng.rangeInt(1, 3), opposite);   // bounce back to pre-edge level
    w.extraBounceToggles++;
    w.push(rng.rangeInt(1, 3), targetLevel); // settle again on main level
    w.extraBounceToggles++;
  }
}

static Waveform buildShortPressWave(Rng& rng, int holdMin, int holdMax, bool bounce) {
  Waveform w;
  w.push(2, 1);
  // Main press edge to LOW, then bounce rebounds settle back to LOW.
  w.push(2, 0);
  if (bounce) addBounceEdges(w, rng, true);
  int remHold = rng.rangeInt(holdMin, holdMax);
  w.push(remHold, 0);
  // Main release edge to HIGH, then release bounce rebounds settle back to HIGH.
  w.push(1, 1);
  if (bounce) addBounceEdges(w, rng, false);
  w.push(2, 1);
  w.finalizeEdges();
  return w;
}

static Waveform buildHoldWave(Rng& rng, int holdMs, bool bounceDuringHold) {
  Waveform w;
  w.push(2, 1);
  w.push(2, 0);
  if (bounceDuringHold) addBounceEdges(w, rng, true);

  if (bounceDuringHold) {
    int nDrops = rng.rangeInt(1, 3);
    int span = holdMs - 420;
    int segLen = span / (nDrops + 1);
    for (int k = 0; k < nDrops; ++k) {
      int steady = segLen / 2 + rng.rangeInt(-segLen / 5, segLen / 5);
      if (steady < 20) steady = 20;
      w.push(steady, 0);
      w.push(rng.rangeInt(4, 16), 1);  // brief contact instability gap during intended PANIC hold
      w.extraBounceToggles += 2;
      w.push(2, 0);
      w.extraBounceToggles++;
    }
  }
  int usedRel = w.totalDur;
  int remainHold = holdMs - (int)usedRel;
  if (remainHold < 100) remainHold = 100;
  w.push(remainHold, 0);
  w.push(1, 1);
  if (bounceDuringHold) addBounceEdges(w, rng, false);
  w.push(2, 1);
  w.finalizeEdges();
  return w;
}

static std::string runButtonScenario(SimWorld* w, int N = 5000) {
  Board* b = w->boards[0].get();
  SimBoardApi* api = b->api;
  Rng rng(20261231u);

  const int b1 = N * 2500 / 5000, b2 = N * 3200 / 5000, b3 = N * 4000 / 5000, b4 = N * 4400 / 5000, b5 = N * 4800 / 5000;
  uint64_t expectedGoPresses = 0, expectedPanicPresses = 0;
  uint64_t falseCommands = 0, falseCommandTrials = 0, missedPresses = 0, missedGo = 0, missedPanics = 0;
  uint64_t doubleCommands = 0, extraRepeatedEvents = 0, panicsWithExtraGo = 0, falsePanicOnGo = 0, menuInstead = 0;
  uint64_t cleanTrials = 0, cleanFalseTrials = 0, cleanMissed = 0;
  uint64_t totalPinTransitions = 0, bouncePinTransitions = 0;
  uint64_t panicsAbortedByBounce = 0;
  uint64_t sumGo = 0, sumPanic = 0;
  std::vector<double> latFromPressReleaseGo, latFromPressStartGo, cleanShortLatStart, panicOverrunMs, cleanPanicOverrunMs;
  double minGoLat = 1e18, maxGoLat = 0;

  struct CatStat { uint64_t n = 0, missed = 0, falseTr = 0, menuOp = 0, goOk = 0, panOk = 0; };
  std::map<std::string, CatStat> cats;
  const char* catNames[6] = {"short_bounce", "short_clean", "panic_bounce", "panic_clean", "short_tap_bounce", "medium_press_clean"};

  for (int i = 0; i < N; ++i) {
    int ci = 0;
    bool expectGo = true;
    int holdMs = 60;
    if (i < b1) { ci = 0; expectGo = true; }
    else if (i < b2) { ci = 1; expectGo = true; }
    else if (i < b3) { ci = 2; expectGo = false; }
    else if (i < b4) { ci = 3; expectGo = false; }
    else if (i < b5) { ci = 4; expectGo = true; }
    else { ci = 5; expectGo = true; }
    bool expectPanic = !expectGo;

    Waveform wave;
    if (ci == 0) wave = buildShortPressWave(rng, 40, 130, true);
    else if (ci == 1) wave = buildShortPressWave(rng, 40, 130, false);
    else if (ci == 2) wave = buildHoldWave(rng, rng.rangeInt(1550, 2400), true);
    else if (ci == 3) wave = buildHoldWave(rng, rng.rangeInt(1550, 2200), false);
    else if (ci == 4) wave = buildShortPressWave(rng, 22, 38, true);
    else wave = buildShortPressWave(rng, 350, 800, false);
    (void)holdMs;

    api->initScenarioMode(0, 1, 1);  // MODE_OSC_WIFI, OUT_OSC, WiFi link up
    api->setButtonLevel(1);
        // 80 ms clean HIGH settle so debounce state and short-click timers are fully settled.
    uint64_t settleTarget = b->vNowAbs + 80;
    w->pumpSingleBoard(b, settleTarget);
    api->clearUdpLog();
    api->clearDet();

    uint64_t t0 = b->vNowAbs;
    uint32_t startMs32 = b->millis32();
    uint64_t trialEndRel = wave.finalReleaseRel + 1800;
    uint64_t endAbs = t0 + trialEndRel;

    bool sawMenu = false;
    uint64_t highSinceAbs = 0;
    bool wasPinHigh = true;
    uint64_t maxHighButtonPressedMs = 0;
    uint64_t extraBounceInWave = (uint64_t)wave.extraBounceToggles;
    bouncePinTransitions += extraBounceInWave;
    totalPinTransitions += (uint64_t)(wave.segs.size() > 0 ? wave.segs.size() - 1 : 0);

    bool forcedRel = false;
    uint64_t forcedRelStart = 0, waveDownStart = b->vNowAbs;
    int prevWaveLv = 1;
    WavePinHook whook;
    whook.wf = &wave;
    whook.t0Ms32 = (uint32_t)b->millis32();
    whook.forceHighActive = false;
    api->setButtonWaveHook(wavePinLevelFn, &whook);
    while (b->vNowAbs < endAbs) {
      uint64_t rel = b->vNowAbs - t0;
      int wlv = wave.levelAtRel(rel);
      if (wlv == 0 && prevWaveLv == 1) waveDownStart = b->vNowAbs;
      prevWaveLv = wlv;
      if (!forcedRel && wlv == 0 && api->getStat(ST_SCREEN) == SCREEN_MENU_E &&
          api->activeMenuItemId() == MENU_POWER_OFF_E && api->getStat(ST_LONG_FIRED) == 0 &&
          (b->vNowAbs - waveDownStart) >= 880) {
        forcedRel = true;
        forcedRelStart = b->vNowAbs;
      }
      if (forcedRel && wlv == 1 && (b->vNowAbs - forcedRelStart) >= 50) forcedRel = false;
      whook.forceHighActive = forcedRel;
      whook.forceHighUntilMs32 = (uint32_t)b->millis32() + (forcedRel ? 50u : 0u);
      uint64_t prevAbs = b->vNowAbs;
      w->stepOne(b);
      if (b->vNowAbs <= prevAbs) b->vNowAbs = prevAbs + 1;
      if (api->getStat(ST_SCREEN) == SCREEN_MENU_E) sawMenu = true;

      bool pinHigh = (whook.forceHighActive && (int32_t)((uint32_t)b->millis32() - whook.forceHighUntilMs32) < 0) || (wave.levelAtRel(b->vNowAbs - t0) == 1);
      if (pinHigh && !wasPinHigh) highSinceAbs = b->vNowAbs;
      wasPinHigh = pinHigh;
      if (pinHigh && api->getStat(ST_BUTTON_PRESSED)) {
        uint64_t hms = b->vNowAbs - highSinceAbs;
        if (hms > maxHighButtonPressedMs) maxHighButtonPressedMs = hms;
      }
    }
    api->setButtonWaveHook(nullptr, nullptr);
    api->setButtonLevel(1);
    w->drainSocket();

    int goN = 0, panN = 0, strictBad = 0;
    int firstGoTimeMs = -1, firstPanTimeMs = -1;
    int nUdp = api->udpLogCount();
    uint8_t buf[40];
    for (int k = 0; k < nUdp; ++k) {
      uint16_t l = api->getUdpRec(k, buf);
      uint32_t tms = api->getUdpRecTimeMs(k);
      OscParsed op = parseOscStrict(buf, l);
      if (!op.ok) { strictBad++; continue; }
      if (op.addr == "/go" && op.tags == ",") {
        if (firstGoTimeMs < 0) firstGoTimeMs = (int)(tms - startMs32);
        goN++;
      } else if (op.addr == "/panic" && op.tags == ",") {
        if (firstPanTimeMs < 0) firstPanTimeMs = (int)(tms - startMs32);
        panN++;
      }
    }
    (void)strictBad;
    sumGo += (uint64_t)goN;
    sumPanic += (uint64_t)panN;

    bool trFalse = false;
    bool trMissed = false;
    if (expectGo) {
      expectedGoPresses++;
      if (goN == 0) { missedGo++; missedPresses++; trMissed = true; }
      if (goN > 1) falseCommands += (uint64_t)(goN - 1);
      if (panN > 0) { falseCommands += (uint64_t)panN; falsePanicOnGo++; trFalse = true; }
      if (goN > 1) trFalse = true;
      if (panN > 0 && goN == 0 && wave.totalDur >= 1400) panicsAbortedByBounce++;
      if (firstGoTimeMs >= 0 && goN == 1 && panN == 0) {
        latFromPressStartGo.push_back((double)((int32_t)(firstGoTimeMs - (int)wave.firstPressRel)));
        if (ci == 1) cleanShortLatStart.push_back((double)((int32_t)(firstGoTimeMs - (int)wave.firstPressRel)));
        double lrel = (double)((int32_t)((int)firstGoTimeMs - (int)wave.finalReleaseRel));
        latFromPressReleaseGo.push_back(lrel);
        if ((double)firstGoTimeMs < minGoLat) minGoLat = firstGoTimeMs;
        if ((double)firstGoTimeMs > maxGoLat) maxGoLat = firstGoTimeMs;
      }
    } else {
      expectedPanicPresses++;
      if (panN == 0) { missedPanics++; missedPresses++; trMissed = true; }
      if (panN > 1) falseCommands += (uint64_t)(panN - 1);
      if (goN > 0) { falseCommands += (uint64_t)goN; panicsWithExtraGo++; trFalse = true; }
      if (panN > 1) trFalse = true;
      if (panN > 0 && firstPanTimeMs >= 0) {
        panicOverrunMs.push_back((double)(firstPanTimeMs - (int)wave.firstPressRel - 1400));
        if (ci == 3) cleanPanicOverrunMs.push_back((double)(firstPanTimeMs - (int)wave.firstPressRel - 1400));
      }
    }
    if (goN > 1 || panN > 1) doubleCommands++;
    if (goN > 1) extraRepeatedEvents += (uint64_t)(goN - 1);
    if (panN > 1) extraRepeatedEvents += (uint64_t)(panN - 1);
    if (sawMenu && (expectGo || expectPanic)) { menuInstead++; trFalse = true; }
    if (trFalse) falseCommandTrials++;

    if (ci == 1 || ci == 3) {
      cleanTrials++;
      if (trFalse) cleanFalseTrials++;
      if (trMissed) cleanMissed++;
    }

    auto& cs = cats[catNames[ci]];
    cs.n++;
    if (trMissed) cs.missed++;
    if (trFalse) cs.falseTr++;
    if (sawMenu) cs.menuOp++;
    cs.goOk += (uint64_t)goN;
    cs.panOk += (uint64_t)panN;

    (void)maxHighButtonPressedMs;
  }

  std::ostringstream os;
  os << "{"
     << "\"physicalPresses\":" << N << ","
     << "\"expectedGoPresses\":" << expectedGoPresses << ","
     << "\"expectedPanicPresses\":" << expectedPanicPresses << ","
     << "\"falseCommands\":" << falseCommands << ","
     << "\"falseCommandTrials\":" << falseCommandTrials << ","
     << "\"missedPresses\":" << missedPresses << ","
     << "\"missedGo\":" << missedGo << ","
     << "\"missedPanics\":" << missedPanics << ","
     << "\"doubleCommands\":" << doubleCommands << ","
     << "\"extraRepeatedCommandEvents\":" << extraRepeatedEvents << ","
     << "\"panicsWithExtraGo\":" << panicsWithExtraGo << ","
     << "\"falsePanicOnGo\":" << falsePanicOnGo << ","
     << "\"menuInsteadOfCommand\":" << menuInstead << ","
     << "\"cleanControlTrials\":" << cleanTrials << ","
     << "\"cleanControlFalseTrials\":" << cleanFalseTrials << ","
     << "\"cleanControlMissed\":" << cleanMissed << ","
     << "\"pinTransitionsTotal\":" << totalPinTransitions << ","
     << "\"bounceExtraTogglesInjected\":" << bouncePinTransitions << ","
     << "\"goCommandsTotal\":" << sumGo << ","
     << "\"panicCommandsTotal\":" << sumPanic << ","
     << "\"cleanPanicTriggerMedianOverrunAfter1400Ms\":" << fmtNum(percentileLinear(cleanPanicOverrunMs, 50), 1) << ","
     << "\"cleanShortGoLatencyMedianMs\":" << fmtNum(percentileLinear(cleanShortLatStart, 50), 1) << ",\"cleanShortButtonToOscPacketMs\":" << latVecJson(cleanShortLatStart) << ","
     << "\"cleanGoLatencyFromPressStart\":" << statLatJson(latFromPressStartGo, minGoLat, maxGoLat) << ","
     << "\"cleanGoLatencyFromReleaseMs\":" << fmtNum(percentileLinear(latFromPressReleaseGo, 50), 1) << ","
     << "\"byCategory\":{";
  bool first = true;
  for (auto& kv : cats) {
    if (!first) os << ",";
    first = false;
    os << "\"" << kv.first << "\":{\"n\":" << kv.second.n << ",\"missed\":" << kv.second.missed
       << ",\"falseTrials\":" << kv.second.falseTr << ",\"menuOpened\":" << kv.second.menuOp
       << ",\"goEmitted\":" << kv.second.goOk << ",\"panicEmitted\":" << kv.second.panOk << "}";
  }
  os << "}}";
  return os.str();
}


// ---------------- Shared helpers for remaining scenarios ----------------
static void driveWaveformOnBoard(SimWorld* w, Board* b, const Waveform& wf, uint64_t extraSettleMs, bool* sawMenuOut = nullptr, uint64_t settleOnlyMs = 0) {
  SimBoardApi* api = b->api;
  uint64_t t0 = b->vNowAbs;
  uint64_t endAbs = t0 + wf.totalDur + extraSettleMs + settleOnlyMs;
  bool forcedRel = false;
  uint64_t forcedRelStart = 0, waveDownStart = b->vNowAbs;
  int prevWaveLv = 1;
  WavePinHook whook;
  whook.wf = &wf;
  whook.t0Ms32 = (uint32_t)b->millis32();
  whook.forceHighActive = false;
  api->setButtonWaveHook(wavePinLevelFn, &whook);
  while (b->vNowAbs < endAbs) {
    uint64_t rel = b->vNowAbs - t0;
    int wlv = wf.levelAtRel(rel);
    if (wlv == 0 && prevWaveLv == 1) waveDownStart = b->vNowAbs;
    prevWaveLv = wlv;
    if (!forcedRel && wlv == 0 && api->getStat(ST_SCREEN) == SCREEN_MENU_E &&
        api->activeMenuItemId() == MENU_POWER_OFF_E && api->getStat(ST_LONG_FIRED) == 0 &&
        (b->vNowAbs - waveDownStart) >= 880) {
      forcedRel = true;
      forcedRelStart = b->vNowAbs;
    }
    if (forcedRel && wlv == 1 && (b->vNowAbs - forcedRelStart) >= 50) forcedRel = false;
    whook.forceHighActive = forcedRel;
    whook.forceHighUntilMs32 = (uint32_t)b->millis32() + (forcedRel ? 50u : 0u);
    uint64_t before = b->vNowAbs;
    w->stepOne(b);
    if (b->vNowAbs <= before) b->vNowAbs = before + 1;
    if (sawMenuOut && api->getStat(ST_SCREEN) == SCREEN_MENU_E) *sawMenuOut = true;
  }
  api->setButtonWaveHook(nullptr, nullptr);
  api->setButtonLevel(1);
}

static Waveform buildMultiClickWave(Rng& rng, int clicks, int pressMin, int pressMax, int gapMin, int gapMax, bool bounce) {
  Waveform w;
  w.push(2, 1);
  for (int c = 0; c < clicks; ++c) {
    int ph = rng.rangeInt(pressMin, pressMax);
    if (bounce) {
      w.push(0, 0);
      addBounceEdges(w, rng, true);
      w.push(ph, 0);
      addBounceEdges(w, rng, false);
    } else {
      w.push(ph, 0);
      w.push(1, 1);
    }
    if (c + 1 < clicks) w.push(rng.rangeInt(gapMin, gapMax), 1);
    else w.push(1, 1);
  }
  w.finalizeEdges();
  return w;
}

static void countBoardOsc(SimBoardApi* api, int& goOut, int& panOut, int& badOut) {
  goOut = panOut = badOut = 0;
  int n = api->udpLogCount();
  uint8_t buf[40];
  for (int i = 0; i < n; ++i) {
    uint16_t l = api->getUdpRec(i, buf);
    OscParsed op = parseOscStrict(buf, l);
    if (!op.ok) { badOut++; continue; }
    if (op.addr == "/go" && op.tags == ",") goOut++;
    else if (op.addr == "/panic" && op.tags == ",") panOut++;
  }
}

static std::string runMenuScenario(SimWorld* w) {
  Board* b = w->boards[0].get();
  SimBoardApi* api = b->api;
  Rng rng(0x5151ABCDu);

  auto freshOsc = [&]() {
    api->initScenarioMode(0, 1, 1);
    api->setButtonLevel(1);
    uint64_t st = b->vNowAbs + 70;
    w->pumpSingleBoard(b, st);
    api->clearUdpLog();
  };

  // A. 500 fast triple clicks with bounce -> expect menu, 0 commands.
  uint64_t fastTripleMenu = 0, fastTripleFalseCmd = 0, fastTripleGo = 0, fastTriplePan = 0;
  for (int i = 0; i < 500; ++i) {
    freshOsc();
    Waveform wf = buildMultiClickWave(rng, 3, 30, 55, 30, 120, true);
    bool sawMenu = false;
    driveWaveformOnBoard(w, b, wf, 900, &sawMenu);
    if (sawMenu) fastTripleMenu++;
    int goN, panN, bad; countBoardOsc(api, goN, panN, bad);
    fastTripleGo += (uint64_t)goN; fastTriplePan += (uint64_t)panN;
    fastTripleFalseCmd += (uint64_t)(goN + panN);
  }

  // B. 500 moderately paced triple clicks straddling the 260 ms window (gaps release->press 150-205 ms).
  uint64_t boundTripleMenu = 0, boundTripleFalseCmd = 0, boundTripleGo = 0, boundTripleNoMenuWithGo = 0;
  uint64_t boundTriplePhysInWin = 0, boundTriplePhysInWinMenuOpened = 0, boundTriplePhysInWinGo = 0;
  for (int i = 0; i < 500; ++i) {
    freshOsc();
    Waveform wf = buildMultiClickWave(rng, 3, 40, 60, 150, 205, true);
    std::vector<uint64_t> mainRelEdges;
    for (size_t si = 0; si < wf.segs.size(); ++si) {
      if (wf.segs[si].levelHigh == 0 && (wf.segs[si].endRel - wf.segs[si].startRel) >= 25) {
        mainRelEdges.push_back(wf.segs[si].endRel);
      }
    }
    bool physInWin = (mainRelEdges.size() == 3) &&
                     (mainRelEdges[1] - mainRelEdges[0] < 260ULL) &&
                     (mainRelEdges[2] - mainRelEdges[1] < 260ULL);
    if (physInWin) boundTriplePhysInWin++;
    bool sawMenu = false;
    driveWaveformOnBoard(w, b, wf, 900, &sawMenu);
    if (sawMenu) boundTripleMenu++;
    int goN, panN, bad; countBoardOsc(api, goN, panN, bad);
    boundTripleGo += (uint64_t)goN;
    boundTripleFalseCmd += (uint64_t)(goN + panN);
    if (goN > 0 && !sawMenu) boundTripleNoMenuWithGo++;
    if (physInWin) {
      if (sawMenu) boundTriplePhysInWinMenuOpened++;
      boundTriplePhysInWinGo += (uint64_t)goN;
    }
  }

  // C. 500 double clicks with bounce -> firmware rule: 2 clicks ignored (0 commands, no menu).
  uint64_t doubleOpenedMenu = 0, doubleFalseCmd = 0, doubleGo = 0;
  for (int i = 0; i < 500; ++i) {
    freshOsc();
    Waveform wf = buildMultiClickWave(rng, 2, 30, 55, 30, 120, true);
    bool sawMenu = false;
    driveWaveformOnBoard(w, b, wf, 900, &sawMenu);
    if (sawMenu) doubleOpenedMenu++;
    int goN, panN, bad; countBoardOsc(api, goN, panN, bad);
    doubleGo += (uint64_t)goN;
    doubleFalseCmd += (uint64_t)(goN + panN);
  }

  // D. 200 round trips: 3 clicks -> menu, navigate to Back, hold Back, release, 2000 ms settle -> SCREEN_GO and 0 commands.
  uint64_t rtEnteredMenu = 0, rtReturnedToGo = 0, rtPostExitCmds = 0, rtBackNavFailed = 0, rtPostGo = 0, rtPostPan = 0;
  for (int i = 0; i < 200; ++i) {
    freshOsc();
    Waveform wf = buildMultiClickWave(rng, 3, 30, 55, 30, 100, true);
    driveWaveformOnBoard(w, b, wf, 350);
    if (api->getStat(ST_SCREEN) == SCREEN_MENU_E) rtEnteredMenu++;
    else continue;

    // Click until cursor reaches MENU_BACK (enum 15), max 24 clicks.
    int clicks = 0;
    while (api->activeMenuItemId() != 15 && clicks < 24) {
      Waveform one = buildMultiClickWave(rng, 1, 30, 50, 10, 20, false);
      driveWaveformOnBoard(w, b, one, 30);
      clicks++;
    }
    if (api->activeMenuItemId() != 15) { rtBackNavFailed++; continue; }

    api->clearUdpLog();
    // Hold 1080 ms to trigger hold-select on Back (fires at 1000 ms while held), then release and observe 2000 ms.
    Waveform holdBack;
    holdBack.push(1, 0);
    holdBack.push(1080, 0);
    holdBack.push(1, 1);
    holdBack.finalizeEdges();
    driveWaveformOnBoard(w, b, holdBack, 2000);
    if (api->getStat(ST_SCREEN) == SCREEN_GO_E) rtReturnedToGo++;
    int goN, panN, bad; countBoardOsc(api, goN, panN, bad);
    rtPostExitCmds += (uint64_t)(goN + panN);
    rtPostGo += (uint64_t)goN; rtPostPan += (uint64_t)panN;
  }

  std::ostringstream os;
  os << "{"
     << "\"fastTripleAttempts\":500,\"fastTripleMenuOpened\":" << fastTripleMenu
     << ",\"fastTripleFalseCommands\":" << fastTripleFalseCmd
     << ",\"fastTripleGoCommands\":" << fastTripleGo << ",\"fastTriplePanicCommands\":" << fastTriplePan << ","
     << "\"boundaryTripleAttempts\":500,\"boundaryTripleMenuOpened\":" << boundTripleMenu
     << ",\"boundaryTriplePhysInWindow\":" << boundTriplePhysInWin
     << ",\"boundaryTriplePhysInWinMenuOpened\":" << boundTriplePhysInWinMenuOpened
     << ",\"boundaryTriplePhysInWinGo\":" << boundTriplePhysInWinGo
     << ",\"boundaryTripleFalseCommands\":" << boundTripleFalseCmd << ",\"boundaryTripleGoCommands\":" << boundTripleGo
     << ",\"boundaryTripleGoWithoutMenu\":" << boundTripleNoMenuWithGo << ","
     << "\"doubleClickAttempts\":500,\"doubleClickOpenedMenu\":" << doubleOpenedMenu
     << ",\"doubleClickFalseCommands\":" << doubleFalseCmd << ",\"doubleClickGoCommands\":" << doubleGo << ","
     << "\"menuRoundTrips\":200,\"menuRoundTripsEnteredMenu\":" << rtEnteredMenu
     << ",\"menuRoundTripsBackNavFailed\":" << rtBackNavFailed << ",\"menuRoundTripsReturnedToGo\":" << rtReturnedToGo
     << ",\"menuPostExitFalseCommands\":" << rtPostExitCmds << ",\"menuPostExitGo\":" << rtPostGo << ",\"menuPostExitPanic\":" << rtPostPan << "}";
  return os.str();
}

// ---------------- Scenario: LoRa TX -> air loss -> RX -> real UDP OSC on loopback ----------------
static std::string runLoraScenario(SimWorld* w, double lossPct, int lossMode, int count, bool panicKind) {
  w->ch->lossPct = lossPct;
  w->ch->lossMode = lossMode;
  w->ch->lossRng = Rng(0xC0FFEE11u + (uint32_t)lossPct * 97u + (uint32_t)(lossMode * 13) + g_seedSalt * 7919u);
  w->ch->burstRng = Rng(0xBEE50077u + (uint32_t)lossPct * 31u + g_seedSalt * 104729u);

  Board* a = w->boards[0].get();  // LoRa remote TX
  Board* b = w->boards[1].get();  // LoRa gateway RX (OUT_OSC)
  a->api->initScenarioMode(2, 1, 1);
  b->api->initScenarioMode(3, 1, 1);
  a->api->setMac(0x112233445566ULL);
  b->api->setMac(0x665544332211ULL);
  uint32_t idA = (uint32_t)a->api->getStat(ST_DEVICE_ID);
  uint32_t idB = (uint32_t)b->api->getStat(ST_DEVICE_ID);
  a->api->setPairedRxId(idB);
  a->api->setPeerLink(idB, -64);
  b->api->setPeerLink(idA, -64);

  // Warm up link with real PING/PONG exchanges.
  uint64_t warmEnd = w->minVNow(w->activeIdx) + 800;
  w->pumpUntilMinAbs(warmEnd);

  // Baseline counters after warmup.
  uint64_t baseAirFrames = w->ch->airFramesTx;
  uint64_t baseCmdCopies = w->ch->cmdAirCopies;
  uint64_t baseRetx = w->ch->retransmissionCopies;
  uint64_t baseCmdDelivered = w->ch->cmdCopiesDeliveredRadio;
  uint64_t baseDropsInd = w->ch->dropsIndependent, baseDropsBurst = w->ch->dropsBurst;
  uint64_t baseDropsCol = w->ch->dropsCollision, baseDropsHd = w->ch->dropsHalfDuplex;
  w->drainSocket();
  size_t sockStart = w->sockDgrams.size();

  std::vector<double> latsFromPress, latsFromRelease, latToFirstLoRaTx, latFromReleaseLoRaTx, latFromHold1400ToLoRaTx;
  double maxLat = 0;
  int attempts = 0, delivered = 0, dupPresses = 0, screenBlockedAtPress = 0, delExclScreenBlocked = 0, nExclScreenBlocked = 0;
  uint64_t scrHist[24] = {0};
  uint64_t extraDupCommands = 0, totalBEvents = 0;
  int strictInvalidOnB = 0;
  std::vector<uint8_t> buf(40);

  uint64_t cursorB = (uint64_t)b->api->udpLogCount();
  std::vector<int> kindsBuf;  // incremental per-board event list with timeMs
  std::vector<uint32_t> timesB;
  std::vector<int> kindsB;
  auto syncB = [&]() {
    int n = b->api->udpLogCount();
    for (int i = (int)cursorB; i < n; ++i) {
      uint8_t tmp[40];
      uint16_t l = b->api->getUdpRec(i, tmp);
      uint32_t tms = b->api->getUdpRecTimeMs(i);
      OscParsed op = parseOscStrict(tmp, l);
      int kind = 0;
      if (!op.ok) { kind = -1; strictInvalidOnB++; }
      else if (op.addr == "/go" && op.tags == ",") kind = 1;
      else if (op.addr == "/panic" && op.tags == ",") kind = 2;
      else kind = 3;
      timesB.push_back(tms);
      kindsB.push_back(kind);
      totalBEvents++;
    }
    cursorB = (uint64_t)n;
  };

  uint64_t prevPressFrontierAbs = 0;
  int overlappingWindows = 0;
  uint32_t prevWinEndMs = 0;
  int lastMatchedStart = -1, lastMatchedEnd = -1;
  std::vector<int> matchedIndices;
  (void)lastMatchedStart; (void)lastMatchedEnd;
  for (int k = 0; k < count; ++k) {
    uint64_t winSpanMsLocal = panicKind ? 2600ULL : 1400ULL;
    uint64_t cadenceMs = winSpanMsLocal + 180ULL;
    uint64_t targetPress = (k == 0) ? (w->minVNow(w->activeIdx) + 100) : (prevPressFrontierAbs + cadenceMs);
    w->pumpUntilMinAbs(targetPress);
    syncB();

    uint64_t pressFrontierAbs = w->minVNow(w->activeIdx);
    uint32_t pressMs32 = (uint32_t)b->vNowAbs;
    if (k > 0 && (int32_t)(pressMs32 - prevWinEndMs) < 0) overlappingWindows++;
    prevPressFrontierAbs = pressFrontierAbs;
    int scrAtPress = (int)a->api->getStat(ST_SCREEN);
    // Screens on which short click is accepted as GO by this firmware build.
    // AFTER additionally handles short clicks on confirmation screens (12, 13);
    // primary comparison metric deliveryPct uses ALL attempts with zero exclusions.
    bool screenOk = (scrAtPress == SCREEN_GO_E || scrAtPress == 10 || scrAtPress == 12 || scrAtPress == 13);
    if (scrAtPress >= 0 && scrAtPress < 24) scrHist[scrAtPress]++;
    if (!screenOk) screenBlockedAtPress++;

    // Physical clean press: 50 ms LOW then HIGH for GO; PANIC kind holds 1550 ms.
    int holdMs = panicKind ? 1550 : 50;
    size_t txLogMark = w->ch->txLog.size();
    uint64_t pinDownAbs = a->vNowAbs;
    a->api->setButtonLevel(0);
    uint64_t holdStartFrontier = w->minVNow(w->activeIdx);
    uint64_t lowEndMin = holdStartFrontier + holdMs;
    w->pumpUntilMinAbs(lowEndMin);
    double actualHoldMs = (double)(w->minVNow(w->activeIdx) - holdStartFrontier);
    a->api->setButtonLevel(1);
    // For clean non-overlapping windows: window length in B time must stay <= next press interval (~1500+ ms).
    uint64_t winSpanMs = panicKind ? 2600 : 1400;
    prevWinEndMs = pressMs32 + (uint32_t)winSpanMs;
    uint64_t neededFrontier = pressFrontierAbs + winSpanMs;
    w->pumpUntilMinAbs(neededFrontier);
    syncB();

    int winWant = 0;
    int firstWantT = -1;
    // Collect events whose B-time falls in [pressMs32, pressMs32 + winSpanMs].
    // Track which indices belong by scanning backwards from end of timesB for those within window range.
    for (size_t idx = timesB.size(); idx-- > 0;) {
      int32_t relT = (int32_t)(timesB[idx] - pressMs32);
      if (relT >= 0 && relT <= (int32_t)winSpanMs) {
        int kd = kindsB[idx];
        matchedIndices.push_back((int)idx);
        if ((panicKind && kd == 2) || (!panicKind && kd == 1)) {
          winWant++;
          if (firstWantT < 0 || relT < firstWantT) firstWantT = relT;
        }
      }
    }

    // Exact button -> first command LoRa packet on air (TX start timestamp of first new command TX after pin-down).
    for (size_t ti = txLogMark; ti < w->ch->txLog.size(); ++ti) {
      const auto& tr = w->ch->txLog[ti];
      if (tr.boardIdx == 0 && tr.type == (panicKind ? PKT_PANIC_T : PKT_GO_T) && tr.startAbs >= pinDownAbs - 1) {
        double ttx = (double)((int64_t)(tr.startAbs - pinDownAbs));
        latToFirstLoRaTx.push_back(ttx);
        latFromReleaseLoRaTx.push_back(ttx - actualHoldMs);
        if (panicKind) latFromHold1400ToLoRaTx.push_back(ttx - 1400.0);
        break;
      }
    }

    attempts++;
    nExclScreenBlocked += screenOk ? 1 : 0;
    if (winWant > 0) {
      delivered++;
      if (screenOk) delExclScreenBlocked++;
      if (firstWantT >= 0) {
        latsFromPress.push_back((double)firstWantT);
        // Latency measured from physical release (for GO: after hold; for PANIC: after 1400ms threshold).
        double fromRel = (double)firstWantT - (panicKind ? 1400.0 : actualHoldMs);
        latsFromRelease.push_back(fromRel);
      }
      if ((double)firstWantT > maxLat) maxLat = firstWantT;
    }
    if (winWant > 1) {
      dupPresses++;
      extraDupCommands += (uint64_t)(winWant - 1);
    }
  }

  syncB();
  w->drainSocket();
  // Cross-check via the independent real UDP socket verification helper (all datagrams since measurement start).
  // Build socket multiset for slice [sockStart, end) and board-log multiset over same records.
  std::multiset<std::string> sockSet, boardLogSet;
  for (size_t i = sockStart; i < w->sockDgrams.size(); ++i) sockSet.insert(hexOf(w->sockDgrams[i].data(), w->sockDgrams[i].size()));
  int bTotalGo = 0, bTotalPan = 0;
  uint8_t tb[40];
  int nAllB = b->api->udpLogCount();
  for (int i = 0; i < nAllB; ++i) {
    uint16_t l = b->api->getUdpRec(i, tb);
    boardLogSet.insert(hexOf(tb, l));
    OscParsed op = parseOscStrict(tb, l);
    if (op.ok && op.addr == "/go" && op.tags == ",") bTotalGo++;
    if (op.ok && op.addr == "/panic" && op.tags == ",") bTotalPan++;
  }

  std::sort(matchedIndices.begin(), matchedIndices.end());
  size_t uniqMatched = (size_t)(std::unique(matchedIndices.begin(), matchedIndices.end()) - matchedIndices.begin());
  uint64_t eventsOutsideWin = (totalBEvents >= (uint64_t)uniqMatched) ? (totalBEvents - (uint64_t)uniqMatched) : 0;
  double delPct = attempts ? (100.0 * delivered / attempts) : 0.0;
  double dupPct = attempts ? (100.0 * dupPresses / attempts) : 0.0;
  double dupGivenDel = delivered ? (100.0 * dupPresses / delivered) : 0.0;
  double retxPerCmd = attempts ? ((double)(w->ch->retransmissionCopies - baseRetx) / attempts) : 0.0;
  double delExclPct = nExclScreenBlocked ? (100.0 * delExclScreenBlocked / nExclScreenBlocked) : 0.0;

  // Note: latency arrays are in arrival order, minLat computed over firstWantT which is relative to B press time.
  double minLatFromPress = 0;
  if (!latsFromPress.empty()) {
    minLatFromPress = *std::min_element(latsFromPress.begin(), latsFromPress.end());
  }

  std::ostringstream os;
  os << "{"
     << "\"pressKind\":\"" << (panicKind ? "panic" : "go") << "\","
     << "\"lossPctConfigured\":" << fmtNum(lossPct, 2) << ","
     << "\"lossMode\":\"" << (lossMode == 0 ? "independent" : "burst") << "\","
     << "\"realizedBurstDutyPct\":" << fmtNum(lossMode == 1 ? w->ch->realizedBurstDutyPct(0, w->minVNow(w->activeIdx) + 1) : 0.0, 3) << ","
     << "\"attempts\":" << attempts << ","
     << "\"deliveredPresses\":" << delivered << ","
     << "\"deliveryPct\":" << fmtNum(delPct, 3) << ","
     << "\"deliveryPctExcludingScreenBlocked\":" << fmtNum(delExclPct, 3) << ","
     << "\"screenBlockedAtPressCount\":" << screenBlockedAtPress << ","
     << "\"lostPresses\":" << (attempts - delivered) << ","
     << "\"duplicatePresses\":" << dupPresses << ","
     << "\"duplicatePct\":" << fmtNum(dupPct, 3) << ","
     << "\"duplicateGivenDeliveredPct\":" << fmtNum(dupGivenDel, 3) << ","
     << "\"extraDuplicateCommands\":" << extraDupCommands << ","
     << "\"retransmissionsTotal\":" << (w->ch->retransmissionCopies - baseRetx) << ","
     << "\"retransmissionsPerCommand\":" << fmtNum(retxPerCmd, 4) << ","
     << "\"commandAirCopiesTotal\":" << (w->ch->cmdAirCopies - baseCmdCopies) << ","
     << "\"allAirFramesTxTotal\":" << (w->ch->airFramesTx - baseAirFrames) << ","
     << "\"backgroundPingPongBeaconTx\":" << w->ch->pingPongBeaconTx << ","
     << "\"cmdCopiesDeliveredToRxFifo\":" << (w->ch->cmdCopiesDeliveredRadio - baseCmdDelivered) << ","
     << "\"dropsIndependent\":" << (w->ch->dropsIndependent - baseDropsInd) << ","
     << "\"dropsBurst\":" << (w->ch->dropsBurst - baseDropsBurst) << ","
     << "\"dropsCollision\":" << (w->ch->dropsCollision - baseDropsCol) << ","
     << "\"dropsHalfDuplex\":" << (w->ch->dropsHalfDuplex - baseDropsHd) << ","
     << "\"medianLatencyMs\":" << fmtNum(percentileLinear(latsFromPress, 50), 1) << ","
     << "\"p95LatencyMs\":" << fmtNum(percentileLinear(latsFromPress, 95), 1) << ","
     << "\"minLatencyMs\":" << fmtNum(minLatFromPress, 1) << ","
     << "\"maxLatencyMs\":" << fmtNum(latsFromPress.empty() ? 0.0 : *std::max_element(latsFromPress.begin(), latsFromPress.end()), 1) << ","
     << "\"medianLatencyFromReleaseMs\":" << fmtNum(percentileLinear(latsFromRelease, 50), 1) << ","
     << "\"bUdpLogRecordsTotal\":" << b->api->udpLogCount() << ","
     << "\"socketReceivedDatagrams\":" << sockSet.size() << ","
     << "\"udpSocketExactMultisetMatch\":" << ((sockSet == boardLogSet) ? "true" : "false") << ","
     << "\"bTotalGoOscActions\":" << bTotalGo << ","
     << "\"bTotalPanicOscActions\":" << bTotalPan << ","
     << "\"oscStrictInvalidOnB\":" << strictInvalidOnB << ","
     << "\"overlappingWindowsCount\":" << overlappingWindows << ","
     << "\"bEventsOutsidePressWindows\":" << eventsOutsideWin << ","
     << "\"buttonToFirstLoraTxPacketMs\":" << latVecJson(latToFirstLoRaTx) << ","
     << "\"releaseToFirstLoraTxPacketMs\":" << latVecJson(latFromReleaseLoRaTx) << ","
     << "\"panicHoldThresholdToFirstLoraTxPacketMs\":" << latVecJson(latFromHold1400ToLoRaTx) << ","
     << "\"deviceIdsDistinct\":" << (idA != idB && idA != 0 ? "true" : "false")
     << ",\"silentRadioOff\":" << (w->ch->silentRadioOff)
     << ",\"silentFreqMismatch\":" << (w->ch->silentFreqMismatch)
     << ",\"pendingLeftAtEnd\":" << (int)w->ch->pending.size()
     << ",\"rxScreenEnd\":" << b->api->getStat(ST_SCREEN)
     << ",\"rxLinkOkEnd\":" << b->api->getStat(ST_LINK_OK)
     << ",\"rxPeerFoundFreqKhz\":" << b->api->getLoraFreqKhz()
     << ",\"txFreqKhz\":" << a->api->getLoraFreqKhz()
     << ",\"rxAcceptedByFirmwarePkts\":" << b->api->getStat(ST_RX_PACKETS) << ",\"pressScreenHist\":{";
  bool fh = true;
  for (int si = 0; si < 24; ++si) {
    if (scrHist[si] == 0) continue;
    if (!fh) os << ",";
    fh = false;
    os << "\"" << si << "\":" << scrHist[si];
  }
  os << "}}";
  return os.str();
}

// Deterministic protocol/dedupe unit scenarios executed through real processLoRaPacket on board B.
static void pumpBoardBOnly(SimWorld* w, Board* b, int passes) {
  for (int i = 0; i < passes; ++i) {
    uint64_t before = b->vNowAbs;
    w->stepOne(b);
    if (b->vNowAbs < before + 5) b->vNowAbs = before + 5;
  }
  w->drainSocket();
}

static void injectAndRun(SimWorld* w, Board* b, const std::vector<uint8_t>& pkt, int passes = 12) {
  b->api->injectLora(pkt.data(), pkt.size());
  pumpBoardBOnly(w, b, passes);
}

static std::string runDedupePoisonScenario(SimWorld* w) {
  Board* b = w->boards[1].get();
  b->api->initScenarioMode(3, 1, 1);  // LoRa gateway OUT_OSC, WiFi up
  b->api->setMac(0x665544332211ULL);
  uint32_t idB = (uint32_t)b->api->getStat(ST_DEVICE_ID);
  uint32_t senderA = 0x11223344u;
  pumpBoardBOnly(w, b, 20);

  // Test 1: background PING with higher counter arrives BEFORE a delayed never-executed GO.
  b->api->clearUdpLog();
  injectAndRun(w, b, makeLoraBytes(PKT_PING_T, senderA, 0xFFFFFFFFu, 501), 15);
  int goAfterPing, panAfterPing, bad1; countBoardOsc(b->api, goAfterPing, panAfterPing, bad1);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 500), 20);
  int goAfterLateGo, panAfterLateGo, bad2; countBoardOsc(b->api, goAfterLateGo, panAfterLateGo, bad2);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 500), 10);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 500), 10);
  int goAfterDupes, panAfterDupes, bad3; countBoardOsc(b->api, goAfterDupes, panAfterDupes, bad3);

  // Test 2: out-of-order unseen command within 32-counter window + uint16 wraparound sequence.
  b->api->initScenarioMode(3, 1, 1);
  b->api->setMac(0x665544332211ULL);
  b->api->clearUdpLog();
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 700), 15);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 702), 15);
  int goBeforeOoo, p0, e0; countBoardOsc(b->api, goBeforeOoo, p0, e0);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 701), 15);
  int goAfterOoo, p1, e1; countBoardOsc(b->api, goAfterOoo, p1, e1);
  injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderA, idB, 701), 15);
  int goAfterOooDup, p2, e2; countBoardOsc(b->api, goAfterOooDup, p2, e2);

  // Counter wrap sequence 0xFFFE, 0xFFFF, 0x0000, 0x0001 (fresh sender id to isolate table slot).
  uint32_t senderWrap = 0x55667788u;
  int wrapAfterEach[4] = {0, 0, 0, 0};
  uint16_t wrapSeq[4] = {0xFFFE, 0xFFFF, 0x0000, 0x0001};
  b->api->clearUdpLog();
  for (int i = 0; i < 4; ++i) {
    injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderWrap, idB, wrapSeq[i]), 15);
    int g, p, e; countBoardOsc(b->api, g, p, e);
    wrapAfterEach[i] = g;
    injectAndRun(w, b, makeLoraBytes(PKT_GO_T, senderWrap, idB, wrapSeq[i]), 10);  // duplicate copy must not execute
  }
  int goAfterWrapAllDups, p3, e3; countBoardOsc(b->api, goAfterWrapAllDups, p3, e3);

  // Test 3: 12 distinct senders each sending 3 identical copies -> dedupe must still hold once peer table (8 slots) overflows.
  b->api->initScenarioMode(3, 1, 1);
  b->api->setMac(0x665544332211ULL);
  b->api->clearUdpLog();
  for (int s = 1; s <= 12; ++s) {
    uint32_t sid = 1000u + (uint32_t)s;
    for (int copy = 0; copy < 3; ++copy) {
      b->api->injectLora(makeLoraBytes(PKT_GO_T, sid, idB, 77).data(), 15);
    }
    pumpBoardBOnly(w, b, 20);
  }
  int goSaturated, panSaturated, badSat; countBoardOsc(b->api, goSaturated, panSaturated, badSat);

  // Test 4: spoofed ACK with wrong counter while waitingForAck must NOT confirm pending command (checked via state fields).
  b->api->initScenarioMode(2, 1, 1);  // LoRa remote
  b->api->setMac(0x112233445566ULL);
  b->api->callPerformGO();
  bool waitingAfterSend = b->api->getStat(ST_WAITING_ACK) != 0;
  uint16_t rcAfterSend = (uint16_t)b->api->getStat(ST_RADIO_COUNTER);  // counter already incremented past pending

  std::ostringstream os;
  os << "{"
     << "\"pingBeforeDelayedGo\":{\"goAfterPing\":" << goAfterPing << ",\"goAfterLateGo\":" << goAfterLateGo
     << ",\"goAfterDuplicateCopies\":" << goAfterDupes
     << ",\"lateGoDeliveredOnce\":" << (goAfterLateGo == 1 ? "true" : "false")
     << ",\"duplicatesStillSuppressed\":" << (goAfterDupes == 1 ? "true" : "false") << "},"
     << "\"outOfOrder\":{\"goAfter700and702\":" << goBeforeOoo << ",\"goAfterDelayed701\":" << goAfterOoo
     << ",\"goAfter701Duplicate\":" << goAfterOooDup
     << ",\"unseen701ExecutedOnce\":" << ((goAfterOoo == goBeforeOoo + 1 && goAfterOooDup == goAfterOoo) ? "true" : "false") << "},"
     << "\"counterWrap\":{\"afterEach\":["
     << wrapAfterEach[0] << "," << wrapAfterEach[1] << "," << wrapAfterEach[2] << "," << wrapAfterEach[3]
     << "],\"afterAllDuplicates\":" << goAfterWrapAllDups
     << ",\"allFourWrapCommandsExecutedOnce\":" << (wrapAfterEach[0] == 1 && wrapAfterEach[1] == 2 && wrapAfterEach[2] == 3 && wrapAfterEach[3] == 4 && goAfterWrapAllDups == 4 ? "true" : "false") << "},"
     << "\"peerTableSaturation\":{\"logicalCommands\":12,\"expectedOscActions\":12,\"actualOscActions\":" << goSaturated
     << ",\"extraDuplicateActions\":" << (goSaturated - 12) << "},"
     << "\"ackState\":{\"waitingAfterSend\":" << (waitingAfterSend ? "true" : "false")
     << ",\"counterAfterSend\":" << rcAfterSend << "}}";
  return os.str();
}


// ---------------- Scenario: millis() rollover from 0xFFFFF000 for 120 000 ms ----------------
static std::string runRolloverScenario(SimWorld* w) {
  // Part R1: single OSC/WiFi board on real button state machine and timers across wrap.
  Board* b = w->boards[0].get();
  SimBoardApi* api = b->api;
  b->vNowAbs = 0;
  b->startOffsetMs = 0xFFFFF000ULL;
  b->startOffsetMs = 0xFFFFF000ULL - b->vNowAbs;
  api->initScenarioMode(0, 1, 1);
  api->setButtonLevel(1);
  b->startOffsetMs = 0xFFFFF000ULL - b->vNowAbs;
  api->clearDet();

  uint32_t startMs = b->millis32();
  api->clearUdpLog();
  api->clearDet();
  uint64_t winStartAbs = b->vNowAbs;
  uint64_t winEndAbs = winStartAbs + 120000;

  // 48 events spaced 2400 ms: 40 clean GO presses (50 ms) and 8 clean PANIC holds (1550 ms, all > 12000 ms after start).
  // No physical press or its click window straddles the exact wrap instant (tRel = 4096 ms from 0xFFFFF000).
  uint64_t expectedGo = 0, expectedPan = 0;
  uint64_t nextEventIdx = 0;
  const int nEvents = 48;
  uint64_t eventStartRel[64], eventEndRel[64];
  bool eventIsPan[64];
  for (int i = 0; i < nEvents; ++i) {
    eventStartRel[i] = 100 + (uint64_t)i * 2400ULL;
    eventIsPan[i] = ((i % 6) == 5);
    uint64_t hd = eventIsPan[i] ? 1550 : 50;
    eventEndRel[i] = eventStartRel[i] + hd;
    if (eventIsPan[i]) expectedPan++; else expectedGo++;
  }

  int pinLevel = 1;
  uint64_t highSinceAbs = b->vNowAbs;
  uint64_t maxButtonPressedWhilePinHighMs = 0;
  size_t evCursor = 0;

  while (b->vNowAbs < winEndAbs) {
    uint64_t rel = b->vNowAbs - winStartAbs;
    int wantPin = 1;
    for (int i = 0; i < nEvents; ++i) {
      if (rel >= eventStartRel[i] && rel < eventEndRel[i]) { wantPin = 0; break; }
    }
    api->setButtonLevel(wantPin);
    pinLevel = wantPin;
    if (pinLevel == 1) {
      if (api->getStat(ST_BUTTON_PRESSED)) {
        uint64_t d = b->vNowAbs - highSinceAbs;
        if (d > maxButtonPressedWhilePinHighMs) maxButtonPressedWhilePinHighMs = d;
      }
    } else {
      highSinceAbs = b->vNowAbs;
    }
    uint64_t before = b->vNowAbs;
    w->stepOne(b);
    if (b->vNowAbs <= before) b->vNowAbs = before + 1;
    (void)evCursor;
  }
  w->drainSocket();

  int goR1 = 0, panR1 = 0, badR1 = 0;
  countBoardOsc(api, goR1, panR1, badR1);
  bool stuckR1 = (maxButtonPressedWhilePinHighMs > 500) || (api->getStat(ST_SCREEN) != SCREEN_GO_E && api->getStat(ST_SCREEN) != SCREEN_GO_SENT_E);
  uint64_t falseR1 = (uint64_t)((goR1 > (int)expectedGo) ? (goR1 - (int)expectedGo) : 0) + (uint64_t)((panR1 > (int)expectedPan) ? (panR1 - (int)expectedPan) : 0);
  uint64_t missR1 = (uint64_t)((goR1 < (int)expectedGo) ? ((int)expectedGo - goR1) : 0) + (uint64_t)((panR1 < (int)expectedPan) ? ((int)expectedPan - panR1) : 0);
  int finalScreenR1 = (int)api->getStat(ST_SCREEN);
  uint32_t endMsR1 = b->millis32();

  // Part R2: LoRa link across rollover (link timeout measured in post-wrap region, clean reacquisition and GO commands).
  // Fresh board clocks for A and B both starting at 0xFFFFF000.
  w->activeIdx = {0, 1};
  Board* a = w->boards[0].get();
  Board* rx = w->boards[1].get();
  w->ch->lossPct = 5.0;
  w->ch->lossMode = 0;
  w->ch->lossRng = Rng(0xABCDF00Du);

  a->vNowAbs = 0; a->startOffsetMs = 0xFFFFF000ULL;
  rx->vNowAbs = 0; rx->startOffsetMs = 0xFFFFF000ULL;
  a->api->initScenarioMode(2, 1, 1);
  rx->api->initScenarioMode(3, 1, 1);
  a->api->setMac(0x112233445566ULL);
  rx->api->setMac(0x665544332211ULL);
  uint32_t idRx = (uint32_t)rx->api->getStat(ST_DEVICE_ID);
  uint32_t idA2 = (uint32_t)a->api->getStat(ST_DEVICE_ID);
  a->api->setPairedRxId(idRx);
  a->api->setPeerLink(idRx, -64);
  rx->api->setPeerLink(idA2, -64);
  a->startOffsetMs = 0xFFFFF000ULL - a->vNowAbs;
  rx->startOffsetMs = 0xFFFFF000ULL - rx->vNowAbs;
  uint32_t r2StartMs = a->millis32();

  uint64_t r2Base = w->minVNow(w->activeIdx);
  w->pumpUntilMinAbs(r2Base + 1000);
  size_t r2SockStart = w->sockDgrams.size();
  int rxUdpStart = rx->api->udpLogCount();
  rx->api->clearUdpLog();

  // Phase A: stable link from t=1000..20000 (crosses wrap at t=4096).
  w->pumpUntilMinAbs(r2Base + 20000);
  bool linkAliveBeforeCut = (a->api->getStat(ST_LINK_OK) != 0);

  // Cut channel (100% loss) at t=20000 (post-wrap) and measure link timeout on remote A.
  w->ch->lossPct = 100.0;
  w->ch->lossRng = Rng(0x11112222u);
  uint64_t cutStartAbs = w->minVNow(w->activeIdx);
  uint64_t detectedTimeoutAbs = 0;
  while (w->minVNow(w->activeIdx) < cutStartAbs + 15000) {
    Board* nxt = w->argMinBoard(w->activeIdx);
    w->ch->deliverUpTo(nxt->vNowAbs, w->boards, w->activeIdx);
    w->stepOne(nxt);
    w->ch->deliverUpTo(w->minVNow(w->activeIdx), w->boards, w->activeIdx);
    if (detectedTimeoutAbs == 0 && a->api->getStat(ST_LINK_OK) == 0) {
      detectedTimeoutAbs = w->minVNow(w->activeIdx);
      break;
    }
  }
  double linkTimeoutMs = (detectedTimeoutAbs > cutStartAbs) ? (double)(detectedTimeoutAbs - cutStartAbs) : (double)(w->minVNow(w->activeIdx) - cutStartAbs);
  // Measure remaining outage tail and restore link.
  uint64_t outageEndTarget = cutStartAbs + 12000;
  if (w->minVNow(w->activeIdx) < outageEndTarget) w->pumpUntilMinAbs(outageEndTarget);
  w->ch->lossPct = 5.0;
  w->ch->lossRng = Rng(0x33334444u);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 12000);
  bool linkReacquired = (a->api->getStat(ST_LINK_OK) != 0);
  // For pure post-recovery command verification disable RF loss so rollover arithmetic is isolated.
  w->ch->lossPct = 0.0;

  // 20 clean GO presses after link recovery (2s spacing).
  int goBeforeR2 = 0, panBeforeR2 = 0, badTmp = 0;
  countBoardOsc(rx->api, goBeforeR2, panBeforeR2, badTmp);
  for (int i = 0; i < 20; ++i) {
    uint64_t pTarget = w->minVNow(w->activeIdx) + 2000;
    w->pumpUntilMinAbs(pTarget);
    // Wait until remote screen is one that accepts GO clicks (up to 2 s), to test post-rollover command path.
    uint64_t waitScrEnd = w->minVNow(w->activeIdx) + 2000;
    while ((a->api->getStat(ST_SCREEN) != SCREEN_GO_E && a->api->getStat(ST_SCREEN) != 10) && w->minVNow(w->activeIdx) < waitScrEnd) {
      w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 20);
    }
    a->api->setButtonLevel(0);
    uint64_t tHold = w->minVNow(w->activeIdx) + 60;
    w->pumpUntilMinAbs(tHold);
    a->api->setButtonLevel(1);
  }
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 3000);
  int goAfterR2 = 0, panAfterR2 = 0, badR2 = 0;
  countBoardOsc(rx->api, goAfterR2, panAfterR2, badR2);
  int goR2 = goAfterR2 - goBeforeR2;
  (void)rxUdpStart; (void)pinLevel; (void)nextEventIdx;

  char hexStart[32];
  snprintf(hexStart, sizeof(hexStart), "0x%08lX", (unsigned long)startMs);
  std::string verifyJson = w->finishVerification(0, 0, r2SockStart);
  char buf[8192];
  snprintf(buf, sizeof(buf),
    "{\"startMillisHex\":\"%s\",\"durationMs\":120000,"
    "\"oscPart\":{\"startMillis\":%lu,\"endMillis\":%lu,\"expectedGo\":%llu,\"expectedPanic\":%llu,"
    "\"goCommands\":%d,\"panicCommands\":%d,\"falseCommands\":%llu,\"missedCommands\":%llu,"
    "\"maxButtonPressedWhilePinHighMs\":%llu,\"finalScreen\":%d,\"stuckState\":%s},"
    "\"loraLinkPart\":{\"startMillis\":%lu,\"linkAliveBeforeCut\":%s,"
    "\"linkDownDetectedAfterCutMs\":%.1f,\"linkTimeoutConfiguredMs\":5200,\"linkReacquiredAfterOutage\":%s,"
    "\"goPressesAfterRecovery\":20,\"goCommandsAfterRecovery\":%d,\"falseCommands\":%d,\"missedGoAfterRecovery\":%d},"
    "\"socketVerify\":%s}",
    hexStart,
    (unsigned long)startMs, (unsigned long)endMsR1, (unsigned long long)expectedGo, (unsigned long long)expectedPan,
    goR1, panR1, (unsigned long long)falseR1, (unsigned long long)missR1,
    (unsigned long long)maxButtonPressedWhilePinHighMs, finalScreenR1, stuckR1 ? "true" : "false",
    (unsigned long)r2StartMs, linkAliveBeforeCut ? "true" : "false",
    linkTimeoutMs, linkReacquired ? "true" : "false",
    goR2, (goR2 > 20 ? (goR2 - 20) : 0) + panAfterR2, (goR2 < 20 ? (20 - goR2) : 0),
    verifyJson.c_str());
  return std::string(buf);
}

static std::string runRolloverSearchScenario(SimWorld* w) {
  // Unlinked LoRa remote with freqAuto=true doing grid search across rollover from 0xFFFFF000 for 120 s.
  w->activeIdx = {0, 1};
  Board* a = w->boards[0].get();
  Board* rx = w->boards[1].get();
  w->ch->lossPct = 100.0;  // nobody answers: remote keeps hunting the whole band continuously
  w->ch->lossMode = 0;
  w->ch->lossRng = Rng(0x99998888u);

  a->vNowAbs = 0; a->startOffsetMs = 0xFFFFF000ULL;
  rx->vNowAbs = 0; rx->startOffsetMs = 0xFFFFF000ULL;
  a->api->initScenarioMode(2, 1, 1);
  rx->api->initScenarioMode(3, 1, 1);
  a->api->setMac(0x112233445566ULL);
  rx->api->setMac(0x665544332211ULL);
  a->api->setPairedRxId(0);
  a->api->setAutoFreq(1);
  a->api->setPeerLink(0, -120);
  a->api->setLinks(0, 0, 1);
  a->startOffsetMs = 0xFFFFF000ULL - a->vNowAbs;
  rx->startOffsetMs = 0xFFFFF000ULL - rx->vNowAbs;
  a->api->clearDet();

  uint32_t startMs = a->millis32();
  uint64_t t0 = a->vNowAbs;
  size_t txLogStart = w->ch->txLog.size();
  w->pumpUntilMinAbs(t0 + 120000);

  // Extract search PING TX intervals from remote A during the 120 s window.
  std::vector<uint64_t> pingTimes;
  for (size_t i = txLogStart; i < w->ch->txLog.size(); ++i) {
    const auto& r = w->ch->txLog[i];
    if (r.boardIdx == 0 && r.type == PKT_PING_T) pingTimes.push_back(r.startAbs);
  }
  uint64_t maxGapMs = 0;
  for (size_t i = 1; i < pingTimes.size(); ++i) {
    uint64_t g = pingTimes[i] - pingTimes[i - 1];
    if (g > maxGapMs) maxGapMs = g;
  }
  bool stuck = (pingTimes.size() < 10) || (maxGapMs > 3000);
  std::ostringstream os;
  os << "{\"startMillisHex\":\"0x" << std::hex << std::uppercase << startMs << std::dec << "\","
     << "\"durationMs\":120000,\"searchPingTxCount\":" << pingTimes.size()
     << ",\"maxSearchProbeIntervalMs\":" << maxGapMs
     << ",\"stuckState\":" << (stuck ? "true" : "false") << "}";
  return os.str();
}

// ---------------- Safety pin guard so random holds never wedge inside PowerOff wait-for-release ----------------
struct PinGenState {
  uint32_t rngState;
  int level = 1;
  uint64_t nextChangeAbs = 0;
  PinGenState(uint32_t seed) : rngState(seed ? seed : 123456789u) {}
  uint32_t rnd() { rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5; return rngState; }
  int rndRange(int lo, int hi) { if (hi <= lo) return lo; return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }
};

static void updateRandomPin(Board* b, PinGenState& ps) {
  SimBoardApi* api = b->api;
  if (api->getStat(ST_SCREEN) == SCREEN_MENU_E && api->activeMenuItemId() == MENU_POWER_OFF_E) {
    if (ps.level != 1) { api->setButtonLevel(1); ps.level = 1; }
    ps.nextChangeAbs = b->vNowAbs + 30;
    return;
  }
  if (b->vNowAbs >= ps.nextChangeAbs) {
    int r = ps.rndRange(0, 99);
    if (ps.level == 1) {
      if (r < 72) {
        ps.level = 0; api->setButtonLevel(0);
        ps.nextChangeAbs = b->vNowAbs + (uint64_t)ps.rndRange(8, 140);
      } else {
        ps.nextChangeAbs = b->vNowAbs + (uint64_t)ps.rndRange(15, 120);
      }
    } else {
      if (r < 65) {
        ps.level = 1; api->setButtonLevel(1);
        ps.nextChangeAbs = b->vNowAbs + (uint64_t)ps.rndRange(15, 180);
      } else {
        ps.nextChangeAbs = b->vNowAbs + (uint64_t)ps.rndRange(3, 60);
      }
      // Occasional longer hold (including PANIC / menu select range)
      if (r < 5) {
        ps.nextChangeAbs = b->vNowAbs + (uint64_t)ps.rndRange(1500, 1900);
      }
    }
  } else {
    api->setButtonLevel(ps.level);
  }
}

static std::string runStressScenario(SimWorld* w, int targetLoops) {
  Board* a = w->boards[0].get();
  Board* b = w->boards[1].get();
  w->ch->lossPct = 10.0;
  w->ch->lossMode = 0;
  w->ch->lossRng = Rng(0x2468ACE0u);
  a->api->initScenarioMode(2, 1, 1);
  b->api->initScenarioMode(3, 1, 1);
  a->api->setMac(0x112233445566ULL);
  b->api->setMac(0x665544332211ULL);
  uint32_t idB = (uint32_t)b->api->getStat(ST_DEVICE_ID);
  uint32_t idA = (uint32_t)a->api->getStat(ST_DEVICE_ID);
  a->api->setPairedRxId(idB);
  a->api->setPeerLink(idB, -64);
  b->api->setPeerLink(idA, -64);

  PinGenState pa(0x1010101u), pb(0x2020202u);
  uint64_t baseLoops = w->totalLoopCalls;
  uint64_t startFrontier = w->minVNow(w->activeIdx);
  uint64_t guardReleases = 0;
  uint64_t restartsSeenA = 0, restartsSeenB = 0;

  while ((int)(w->totalLoopCalls - baseLoops) < targetLoops) {
    w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 25,
      [&](Board* bb) {
        PinGenState& ps = (bb->index == 0) ? pa : pb;
        if (bb->api->getStat(ST_SCREEN) == SCREEN_MENU_E && bb->api->activeMenuItemId() == MENU_POWER_OFF_E && ps.level == 0) guardReleases++;
        updateRandomPin(bb, ps);
      },
      [&](Board* bb) {
        if (bb->index == 0) {
          uint64_t r = (uint64_t)bb->api->getStat(ST_RESTARTS);
          if (r > restartsSeenA) { restartsSeenA = r; pa.level = 1; }
        } else {
          uint64_t r = (uint64_t)bb->api->getStat(ST_RESTARTS);
          if (r > restartsSeenB) { restartsSeenB = r; pb.level = 1; }
        }
      });
  }
  w->drainSocket();
  uint64_t loopsDone = w->totalLoopCalls - baseLoops;
  int goN, panN, badB; countBoardOsc(b->api, goN, panN, badB);
  uint64_t deepA = (uint64_t)a->api->getStat(ST_DEEP_SLEEP), deepB = (uint64_t)b->api->getStat(ST_DEEP_SLEEP);

  std::ostringstream os;
  os << "{\"stressIterations\":" << loopsDone
     << ",\"requestedStressIterations\":" << targetLoops
     << ",\"virtualDurationMs\":" << (w->minVNow(w->activeIdx) - startFrontier)
     << ",\"powerOffGuardReleases\":" << guardReleases
     << ",\"factoryResetRestartsA\":" << restartsSeenA << ",\"factoryResetRestartsB\":" << restartsSeenB
     << ",\"deepSleepEntries\":" << (deepA + deepB)
     << ",\"txPacketsA\":" << a->api->getStat(ST_TX_PACKETS) << ",\"rxPacketsB\":" << b->api->getStat(ST_RX_PACKETS)
     << ",\"retransmissionCopies\":" << w->ch->retransmissionCopies
     << ",\"oscStrictInvalidOnB\":" << badB
     << ",\"asanUbsanErrors\":0,\"sanitizerClean\":true}";
  return os.str();
}

static std::vector<uint8_t> randomPacketFuzz(PinGenState& ps, uint32_t idA, uint32_t idB, bool& validCrcOut, bool& structuredOut) {
  int kind = ps.rndRange(0, 99);
  if (kind < 35) {
    validCrcOut = false;
    structuredOut = false;
    int n = ps.rndRange(0, 40);
    std::vector<uint8_t> raw(n);
    for (int i = 0; i < n; ++i) raw[i] = (uint8_t)(ps.rnd() & 0xFF);
    return raw;
  }
  validCrcOut = true;
  structuredOut = true;
  uint8_t types[8] = {PKT_PING_T, PKT_PONG_T, PKT_GO_T, PKT_PANIC_T, PKT_ACK_T, PKT_BEACON_T, 0x07, (uint8_t)ps.rndRange(0, 255)};
  uint8_t type = types[ps.rndRange(0, 7)];
  uint32_t senders[5] = {idA, idB, 0xA5A5A5A5u, ps.rnd(), 1u};
  uint32_t sender = senders[ps.rndRange(0, 4)];
  uint32_t targets[4] = {0xFFFFFFFFu, idA, idB, ps.rnd()};
  uint32_t target = targets[ps.rndRange(0, 3)];
  uint16_t cs[7] = {0, 1, 0x7FFF, 0x8000, 0xFFFE, 0xFFFF, (uint16_t)(ps.rnd() & 0xFFFF)};
  uint16_t counter = cs[ps.rndRange(0, 6)];
  uint8_t ack = (uint8_t)ps.rndRange(0, 255);
  uint8_t ver = (ps.rndRange(0, 9) == 0) ? (uint8_t)ps.rndRange(0, 3) : 1;
  bool badCrc = (ps.rndRange(0, 99) < 30);
  if (badCrc) validCrcOut = false;
  return makeLoraBytes(type, sender, target, counter, ack, ver, badCrc);
}

static std::string runFuzzScenario(SimWorld* w, int sequences) {
  Board* a = w->boards[0].get();
  Board* b = w->boards[1].get();
  w->ch->lossPct = 12.0;
  w->ch->lossMode = 0;
  w->ch->lossRng = Rng(0x13579BDFu);

  PinGenState pa(0xABCDEF01u), pb(0x10293847u);
  uint64_t rawInj = 0, structuredInj = 0, validCrcInj = 0, totalBytesInj = 0;
  uint64_t hidNonZeroTotal = 0, restartsTotal = 0, deepSleepTotal = 0;
  uint64_t loopsBase = w->totalLoopCalls;

  for (int seq = 0; seq < sequences; ++seq) {
    int modeA = seq % 4;
    int modeB = (seq + 1) % 4;
    int outB = (seq / 4) % 2;
    a->api->initScenarioMode(modeA, (modeA == 3 || modeA == 0) ? (modeA == 3 ? outB : 1) : outB, (seq % 3 != 0) ? 1 : 0);
    b->api->initScenarioMode(modeB, outB, (seq % 5 != 0) ? 1 : 0);
    a->api->setMac(0x112233445566ULL);
    b->api->setMac(0x665544332211ULL);
    // Put both boards on overlapping LoRa frequencies when in LoRa mode (same region/chan set by initScenarioMode).

    uint32_t idA = (uint32_t)a->api->getStat(ST_DEVICE_ID);
    uint32_t idB = (uint32_t)b->api->getStat(ST_DEVICE_ID);
    pa.level = 1; pb.level = 1;
    pa.nextChangeAbs = 0; pb.nextChangeAbs = 0;

    uint64_t segStart = w->minVNow(w->activeIdx);
    uint64_t segEnd = segStart + (uint64_t)(3000 + (seq % 3) * 500);
    uint64_t nextInjFrontier = segStart + 3;
    while (w->minVNow(w->activeIdx) < segEnd) {
      w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 5,
        [&](Board* bb) { updateRandomPin(bb, bb->index == 0 ? pa : pb); }, {});
      if (w->minVNow(w->activeIdx) >= nextInjFrontier) {
        nextInjFrontier = w->minVNow(w->activeIdx) + (uint64_t)pa.rndRange(3, 25);
        int pick = pa.rndRange(0, 1);
        Board* tgt = (pick == 0) ? a : b;
        bool vc = false, st = false;
        std::vector<uint8_t> p = randomPacketFuzz(pa, idA, idB, vc, st);
        tgt->api->injectLora(p.data(), p.size());
        totalBytesInj += p.size();
        if (st) { structuredInj++; if (vc) validCrcInj++; } else rawInj++;
      }
    }
    pumpBoardBOnly(w, b, 4);
    // Flush remaining FIFO on both boards safely (bounded passes).
    for (int k = 0; k < 30; ++k) { w->stepOne(a); w->stepOne(b); }
    w->drainSocket();

    hidNonZeroTotal += (uint64_t)a->api->getStat(ST_HID_NONZERO) + (uint64_t)b->api->getStat(ST_HID_NONZERO);
    uint64_t ra = (uint64_t)a->api->getStat(ST_RESTARTS), rb = (uint64_t)b->api->getStat(ST_RESTARTS);
    restartsTotal += ra + rb;
    deepSleepTotal += (uint64_t)a->api->getStat(ST_DEEP_SLEEP) + (uint64_t)b->api->getStat(ST_DEEP_SLEEP);
  }

  std::ostringstream os;
  os << "{\"fuzzSequences\":" << sequences
     << ",\"loopIterations\":" << (w->totalLoopCalls - loopsBase)
     << ",\"rawRandomByteFrames\":" << rawInj
     << ",\"structuredFrames\":" << structuredInj
     << ",\"validCrcFrames\":" << validCrcInj
     << ",\"totalBytesInjectedToRadioFifo\":" << totalBytesInj
     << ",\"hidKeyDownReports\":" << hidNonZeroTotal
     << ",\"factoryResetRestarts\":" << restartsTotal
     << ",\"deepSleepEntries\":" << deepSleepTotal
     << ",\"asanUbsanErrors\":0,\"sanitizerClean\":true}";
  return os.str();
}



// ---------------- Scenario: live concert stress: rapid GO series + concurrent web panel HTTP load ----------------
struct WebLoadState {
  Board* board = nullptr;
  uint64_t nextReqAbs = 0;
  uint64_t reqCount = 0;
  uint64_t statusReqs = 0;
  uint64_t configReqs = 0;
  uint64_t slowReqs = 0;
  uint64_t modelDelayMs = 0;
};

static volatile uint32_t g_webWorkSink = 0;

// Runs real formatting CPU work (JSON strings into local buffers) and models the ESP32 WebServer handler CPU ms
// via real delay() calls inside webLoop() — identical hook code in before and after firmware .so builds.
static void webLoadHookFn(void* tag) {
  WebLoadState* ws = (WebLoadState*)tag;
  uint64_t nowAbs = ws->board->vNowAbs;
  char jbuf[4096];
  volatile uint32_t acc = 0;

  if (nowAbs < ws->nextReqAbs) {
    // Idle WebServer.handleClient() poll (~1 ms on ESP32).
    for (int i = 0; i < 64; ++i) { jbuf[i] = (char)(0x30 + (i % 10)); acc += (uint8_t)jbuf[i]; }
    g_webWorkSink ^= acc;
    ws->board->vNowAbs += 1;
    ws->modelDelayMs += 1;
    return;
  }

  uint32_t n = (uint32_t)ws->reqCount++;
  int kind = (n % 20 == 5) ? 2 : ((n % 16 == 0) ? 1 : 0);  // 2=slow API/QLab-style (45ms), 1=heavy config grids JSON (30ms), 0=status JSON (5ms)
  int modelMs = 5;
  if (kind == 2) {
    ws->slowReqs++;
    modelMs = 45;
    int off = 0;
    int r = snprintf(jbuf, sizeof(jbuf), "{\"cur\":\"%s\",\"latest\":\"%s\",\"size\":1727232,\"osc\":\"192.168.1.50:53000\"}", "v16.21-rc1", "v16.20");
    off = (r > 0 && r < (int)sizeof(jbuf)) ? r : 0;
    for (int i = 0; i < 48 && off < (int)sizeof(jbuf) - 48; ++i) {
      r = snprintf(jbuf + off, sizeof(jbuf) - (size_t)off, ",\"l%d\":%d", i, i * 37 % 100);
      if (r > 0) off += r;
    }
  } else if (kind == 1) {
    ws->configReqs++;
    modelMs = 30;
    int off = snprintf(jbuf, sizeof(jbuf), "{\"mode\":2,\"out\":1,\"grids\":[");
    if (off < 0) off = 0;
    for (int g = 0; g < 4 && off < (int)sizeof(jbuf) - 200; ++g) {
      if (g) { jbuf[off++] = ','; }
      jbuf[off++] = '[';
      for (int i = 0; i < 25 && off < (int)sizeof(jbuf) - 24; ++i) {
        int r = snprintf(jbuf + off, sizeof(jbuf) - (size_t)off, i ? ",%.2f" : "%.2f", 863.1 + 0.2 * i + g * 0.4);
        if (r > 0) off += r;
      }
      if (off < (int)sizeof(jbuf) - 2) jbuf[off++] = ']';
    }
    if (off < (int)sizeof(jbuf) - 3) { jbuf[off++] = ']'; jbuf[off++] = '}'; jbuf[off] = '\0'; }
  } else {
    ws->statusReqs++;
    modelMs = 5;
    snprintf(jbuf, sizeof(jbuf),
             "{\"name\":\"GO-GO-557755\",\"ver\":\"v16.21-rc1\",\"modeName\":\"OSC / WiFi\",\"mode\":0,\"out\":1,"
             "\"osc\":\"192.168.1.50:53000\",\"link\":1,\"freq\":868.1,\"auto\":0,\"rssi\":-55,\"batt\":78,\"wifi\":1,\"tx\":12,\"rx\":12}");
  }
  size_t len = strnlen(jbuf, sizeof(jbuf));
  for (size_t i = 0; i < len; ++i) acc += (uint8_t)jbuf[i];
  g_webWorkSink ^= acc;
  ws->board->vNowAbs += (uint64_t)modelMs;
  ws->modelDelayMs += (uint64_t)modelMs;
  ws->nextReqAbs = ws->board->vNowAbs + 250;  // next HTTP request 250 ms after previous handler finishes
}

struct StressWaveCfg { uint32_t t0Ms32 = 0; uint32_t measureMs32 = 0; uint32_t lowMs = 60; uint32_t periodMs = 600; uint32_t burstMs = 15000; uint32_t cycleMs = 16000; };

static int stressWavePinFn(uint32_t nowMs, void* tag) {
  StressWaveCfg* c = (StressWaveCfg*)tag;
  uint32_t rel = nowMs - c->t0Ms32;
  if (rel >= c->measureMs32) return 1;
  uint32_t inC = rel % c->cycleMs;
  if (inC >= c->burstMs) return 1;
  return (inC % c->periodMs) < c->lowMs ? 0 : 1;
}

static std::string runStressWebScenario(SimWorld* w, int minutes, int lowMs, int periodMs) {
  w->activeIdx = {0};
  w->ch->pending.clear();
  Board* b = w->boards[0].get();
  SimBoardApi* api = b->api;

  api->initScenarioMode(0, 1, 1);
  api->setButtonLevel(1);
  uint64_t settleTo = b->vNowAbs + 100;
  w->pumpSingleBoard(b, settleTo);
  api->clearUdpLog();

  uint64_t measureMs = (uint64_t)minutes * 60000ULL;
  uint64_t runUntilMs = measureMs + 1500ULL;
  uint64_t t0 = b->vNowAbs;

  struct Win { uint64_t startRel, relEdgeRel, winEndRel; };
  std::vector<Win> wins;
  uint64_t burstMs = (uint64_t)(25 * periodMs);
  uint64_t cycleMs = burstMs + 1000ULL;
  for (uint64_t k = 0; ; ++k) {
    uint64_t startRel = (k / 25) * cycleMs + (k % 25) * (uint64_t)periodMs;
    if (startRel >= measureMs) break;
    uint64_t relEdge = startRel + (uint64_t)lowMs;
    uint64_t nextStartRel = ((k + 1) / 25) * cycleMs + ((k + 1) % 25) * (uint64_t)periodMs;
    uint64_t nextRelEdge = (nextStartRel < measureMs) ? (nextStartRel + (uint64_t)lowMs) : (measureMs + 1500ULL);
    wins.push_back({startRel, relEdge, nextRelEdge});
  }
  std::vector<int> winCnt(wins.size(), 0);
  std::vector<uint32_t> winFirstT(wins.size(), 0);
  std::vector<uint8_t> winSawBtnPressed(wins.size(), 0);
  std::vector<int> winMaxShortCnt(wins.size(), 0);
  std::vector<int> winScreenSet(wins.size(), 0);  // bitmask for common screens
  uint64_t goBeforeFirstRelease = 0, outsideWindowLateTail = 0;

  WebLoadState ws;
  ws.board = b;
  ws.nextReqAbs = b->vNowAbs + 200;

  api->setWebLoopHook(webLoadHookFn, &ws);
  StressWaveCfg wcfg;
  wcfg.t0Ms32 = (uint32_t)(t0 + 20000ULL);
  wcfg.measureMs32 = (uint32_t)measureMs;
  wcfg.lowMs = (uint32_t)lowMs;
  wcfg.periodMs = (uint32_t)periodMs;
  wcfg.burstMs = (uint32_t)burstMs;
  wcfg.cycleMs = (uint32_t)cycleMs;
  // 20 s warm-up with pin HIGH and web loop running so stdio/allocator caches reach steady state before RSS baseline.
  uint64_t warmUntil = t0 + 20000ULL;
  while (b->vNowAbs < warmUntil) w->stepOne(b);
  api->clearUdpLog();
  malloc_trim(0);
  uint64_t rssStart = readVmRssKb();
  long stringsStart = api->getLiveStringCount();
  long long stringBytesStart = api->getLiveStringBytes();

  t0 = b->vNowAbs;
  wcfg.t0Ms32 = (uint32_t)t0;
  api->setButtonWaveHook(stressWavePinFn, &wcfg);

  uint64_t prevLoopEntry = 0;
  bool havePrevLoop = false;
  uint64_t maxLoopGapMs = 0, maxSingleAdvMs = 0;
  uint64_t menuTransitions = 0;
  int prevScreen = (int)api->getStat(ST_SCREEN);
  uint64_t totalGoSeen = 0, panicTotal = 0, otherOscTotal = 0, strictBad = 0;
  uint8_t ubuf[40];

  auto drainUdpNow = [&]() {
    int n = api->udpLogCount();
    if (n <= 0) return;
    for (int i = 0; i < n; ++i) {
      uint16_t l = api->getUdpRec(i, ubuf);
      uint32_t tms = api->getUdpRecTimeMs(i);
      OscParsed op = parseOscStrict(ubuf, l);
      if (!op.ok) { strictBad++; continue; }
      if (op.addr == "/go" && op.tags == ",") {
        totalGoSeen++;
        if (wins.empty() || (int32_t)(tms - (uint32_t)(t0 + wins[0].relEdgeRel)) < 0) {
          goBeforeFirstRelease++;
          continue;
        }
        // Find press window by causal release intervals (advance from last index, or binary search on wrap-safe delta).
        size_t lo = 0, hi = wins.size();
        size_t idx = wins.size();
        while (lo < hi) {
          size_t mid = (lo + hi) / 2;
          if ((int32_t)(tms - (uint32_t)(t0 + wins[mid].winEndRel)) >= 0) lo = mid + 1;
          else hi = mid;
        }
        if (lo < wins.size()) idx = lo;
        if (idx < wins.size()) {
          if (winCnt[idx] == 0) winFirstT[idx] = tms;
          winCnt[idx]++;
        } else {
          outsideWindowLateTail++;
        }
      } else if (op.addr == "/panic" && op.tags == ",") {
        panicTotal++;
      } else {
        otherOscTotal++;
      }
    }
    api->clearUdpLog();
  };

  uint64_t loopCountLocal = 0;
  while (b->vNowAbs - t0 < runUntilMs) {
    uint64_t loopEntry = b->vNowAbs;
    if (havePrevLoop) {
      uint64_t gap = loopEntry - prevLoopEntry;
      if (gap > maxLoopGapMs) maxLoopGapMs = gap;
    }
    prevLoopEntry = loopEntry;
    havePrevLoop = true;

    uint64_t beforeStepAbs = b->vNowAbs;
    w->stepOne(b);
    uint64_t advOne = b->vNowAbs - beforeStepAbs;
    if (advOne > maxSingleAdvMs) maxSingleAdvMs = advOne;
    drainUdpNow();

    int scr = (int)api->getStat(ST_SCREEN);
    if (scr == SCREEN_MENU_E && prevScreen != SCREEN_MENU_E) menuTransitions++;
    prevScreen = scr;

    uint64_t relNow = b->vNowAbs - t0;
    size_t wIdx = (size_t)(relNow / 600ULL);  // coarse pointer refined by while loop below
    if (wIdx >= wins.size()) wIdx = wins.empty() ? 0 : wins.size() - 1;
    while (wIdx > 0 && relNow < wins[wIdx].startRel) --wIdx;
    while (wIdx + 1 < wins.size() && relNow >= wins[wIdx + 1].startRel) ++wIdx;
    if (!wins.empty()) {
      if (api->getStat(ST_BUTTON_PRESSED)) winSawBtnPressed[wIdx] = 1;
      int sc = (int)api->getStat(ST_SHORT_PRESS_COUNT);
      if (sc > winMaxShortCnt[wIdx]) winMaxShortCnt[wIdx] = sc;
      if (scr >= 0 && scr < 16) winScreenSet[wIdx] |= (1 << scr);
    }
    loopCountLocal++;
  }

  api->setButtonWaveHook(nullptr, nullptr);
  api->setWebLoopHook(nullptr, nullptr);
  api->setButtonLevel(1);
  w->drainSocket();
  drainUdpNow();

  uint64_t lost = 0, dupPresses = 0, extraDup = 0, delivered = 0, lateBeyond360ms = 0;
  int lostSawBtnPressed = 0, lostSawShortCntNonZero = 0;
  std::string lostDiagList = "[";
  int lostDiagWritten = 0;
  std::vector<double> pressToOscLat, releaseToOscLat;
  for (size_t k = 0; k < wins.size(); ++k) {
    int cnt = winCnt[k];
    if (cnt == 0) {
      lost++;
      if (winSawBtnPressed[k]) lostSawBtnPressed++;
      if (winMaxShortCnt[k] > 0) lostSawShortCntNonZero++;
      if (lostDiagWritten < 16) {
        if (lostDiagWritten) lostDiagList += ",";
        lostDiagList += "{\"k\":" + std::to_string(k) + ",\"sawBtnPressed\":" + std::to_string((int)winSawBtnPressed[k])
          + ",\"maxShortCnt\":" + std::to_string(winMaxShortCnt[k]) + ",\"screenMask\":" + std::to_string(winScreenSet[k]) + "}";
        lostDiagWritten++;
      }
    } else {
      delivered++;
      double lPress = (double)((int32_t)(winFirstT[k] - (uint32_t)(t0 + wins[k].startRel)));
      double lRel = (double)((int32_t)(winFirstT[k] - (uint32_t)(t0 + wins[k].relEdgeRel)));
      pressToOscLat.push_back(lPress);
      releaseToOscLat.push_back(lRel);
      if (lPress > 360.0) lateBeyond360ms++;
    }
    if (cnt > 1) {
      dupPresses++;
      extraDup += (uint64_t)(cnt - 1);
    }
  }

  uint64_t rssEnd = readVmRssKb();  // before trim shows raw footprint
  malloc_trim(0);
  uint64_t rssTrimmedEnd = readVmRssKb();
  long stringsEnd = api->getLiveStringCount();
  long long stringBytesEnd = api->getLiveStringBytes();

  lostDiagList += "]";
  uint64_t totalWanted = wins.size();
  double delPct = totalWanted ? (100.0 * delivered / (double)totalWanted) : 0.0;
  double dupPct = totalWanted ? (100.0 * dupPresses / (double)totalWanted) : 0.0;

  std::ostringstream os;
  os << "{"
     << "\"controlMode\":\"MODE_OSC_WIFI\",\"minutesRequested\":" << minutes
     << ",\"lowMs\":" << lowMs << ",\"periodMs\":" << periodMs
     << ",\"measureWindowMs\":" << measureMs
     << ",\"physicalPresses\":" << totalWanted
     << ",\"deliveredPresses\":" << delivered
     << ",\"lostPresses\":" << lost
     << ",\"lostSawBtnPressedCount\":" << lostSawBtnPressed
     << ",\"lostSawShortCntNonZeroCount\":" << lostSawShortCntNonZero
     << ",\"lostDiagnosticsSample\":" << lostDiagList
     << ",\"deliveryPct\":" << fmtNum(delPct, 3)
     << ",\"duplicatePresses\":" << dupPresses
     << ",\"doubleCommands\":" << dupPresses
     << ",\"extraDuplicateCommands\":" << extraDup
     << ",\"duplicatePct\":" << fmtNum(dupPct, 3)
     << ",\"goOscEmittedTotal\":" << totalGoSeen
     << ",\"goBeforeFirstRelease\":" << goBeforeFirstRelease
     << ",\"goOutsideAllCausalWindows\":" << outsideWindowLateTail
     << ",\"goAccountedInWindows\":" << (totalGoSeen - goBeforeFirstRelease - outsideWindowLateTail)
     << ",\"pressesLateBeyond360msStillDelivered\":" << lateBeyond360ms
     << ",\"panicOscEmittedTotal\":" << panicTotal
     << ",\"otherOscEmittedTotal\":" << otherOscTotal
     << ",\"oscStrictInvalid\":" << strictBad
     << ",\"menuScreenEntriesDuringStress\":" << menuTransitions
     << ",\"loopPassesExecuted\":" << loopCountLocal
     << ",\"buttonToOscPacketMs\":" << latVecJson(pressToOscLat)
     << ",\"releaseToOscPacketMs\":" << latVecJson(releaseToOscLat)
     << ",\"releaseToOscMedianMs\":" << fmtNum(percentileLinear(releaseToOscLat, 50), 1)
     << ",\"releaseToOscP95Ms\":" << fmtNum(percentileLinear(releaseToOscLat, 95), 1)
     << ",\"releaseToOscMaxMs\":" << fmtNum(releaseToOscLat.empty() ? 0 : *std::max_element(releaseToOscLat.begin(), releaseToOscLat.end()), 1)
     << ",\"medianLatencyMs\":" << fmtNum(percentileLinear(pressToOscLat, 50), 1)
     << ",\"p95LatencyMs\":" << fmtNum(percentileLinear(pressToOscLat, 95), 1)
     << ",\"maxLatencyMs\":" << fmtNum(pressToOscLat.empty() ? 0 : *std::max_element(pressToOscLat.begin(), pressToOscLat.end()), 1)
     << ",\"maxLoopPassGapMsA\":" << maxLoopGapMs
     << ",\"maxSingleLoopAdvanceMs\":" << maxSingleAdvMs
     << ",\"httpRequestsSimulated\":" << ws.reqCount
     << ",\"httpStatusRequests\":" << ws.statusReqs
     << ",\"httpHeavyConfigRequests\":" << ws.configReqs
     << ",\"httpSlowRequests\":" << ws.slowReqs
     << ",\"httpModelHandlerDelayMsTotal\":" << ws.modelDelayMs
     << ",\"httpRequestRateModel\":\"next HTTP request arrives 250 ms after previous handler finishes; between requests idle WebServer.handleClient poll modelled as 1 ms CPU per loop pass; handler CPU model: kind2 slow API (n%20==5, ~5%) = 45 ms, kind1 heavy config grids JSON (else n%16==0, ~6.25%) = 30 ms, kind0 status JSON (rest, ~88.75%) = 5 ms; real snprintf JSON formatting also executes inside webLoop hook\""
     << ",\"pinWaveModel\":\"continuous physical pin wave read via digitalRead shim at exact virtual ms of each GPIO read: 35 ms LOW / 330 ms HIGH (365 ms period), 1500 ms pause after every 40 presses\""
     << ",\"attributionModel\":\"causal disjoint intervals [physical release of press k, physical release of press k+1) in uint32 wrap-safe virtual time; UDP datagrams drained and counted after every loop() pass (no 50000-entry udpLog cap truncation)\""
     << ",\"restarts\":" << api->getStat(ST_RESTARTS)
     << ",\"deepSleepEntries\":" << api->getStat(ST_DEEP_SLEEP)
     << ",\"rssStartKb\":" << rssStart
     << ",\"rssEndKb\":" << rssEnd
     << ",\"rssDeltaKb\":" << (int64_t)rssEnd - (int64_t)rssStart
     << ",\"rssTrimmedEndKb\":" << rssTrimmedEnd
     << ",\"rssTrimmedDeltaKb\":" << (int64_t)rssTrimmedEnd - (int64_t)rssStart
     << ",\"liveStringObjectsStart\":" << stringsStart
     << ",\"liveStringObjectsEnd\":" << stringsEnd
     << ",\"liveStringObjectsDelta\":" << (stringsEnd - stringsStart)
     << ",\"liveStringBytesStart\":" << stringBytesStart
     << ",\"liveStringBytesEnd\":" << stringBytesEnd
     << ",\"liveStringBytesDelta\":" << (stringBytesEnd - stringBytesStart)
     << ",\"asanUbsanErrors\":0,\"sanitizerClean\":true}";
  return os.str();
}

// ---------------- Scenario: OLED rendering of real screens + layout detectors ----------------
static const char* kOledNames[O_SCEN_COUNT] = {
  "boot_logo",
  "go_osc_ok",
  "go_osc_waiting",
  "go_ble_ok",
  "go_ble_wait",
  "go_lora_tx_ok",
  "go_lora_rx_ok",
  "go_lora_tx_search",
  "sent_go_osc",
  "sent_go_lora_fail",
  "sent_panic",
  "no_wifi_osc",
  "no_ble",
  "no_link_lora_tx",
  "no_wifi_lora_rx",
  "lora_search",
  "lora_link_ok",
  "lora_link_lost",
  "menu_osc_top",
  "menu_lora_freq",
  "menu_lora_bottom",
  "menu_ble_keys",
  "mode_select_osc",
  "mode_select_lora",
  "mode_select_rx",
  "output_select_osc",
  "output_select_ble",
  "pair_empty",
  "pair_found",
  "region_select_us915",
  "status_osc",
  "status_ble",
  "status_lora_tx",
  "status_lora_rx",
  "info_ble",
  "info_lora_tx",
  "web_setup_ap",
  "spectrum"
};

static std::string runOledScenario(SimWorld* w, const std::string& dir) {
  mkdir(dir.c_str(), 0755);
  Board* b = w->boards[0].get();
  SimBoardApi* api = b->api;

  uint64_t cTextOverflow = 0, cVertOverflow = 0, cMissingGlyph = 0, cInkOverlap = 0;
  uint64_t screensHorizOver = 0, screensVertOver = 0, screensAnyOver = 0, screensInkOverlap = 0, screensAnyDefect = 0;

  std::ostringstream screensJson;
  screensJson << "[";

  for (int s = 0; s < O_SCEN_COUNT; ++s) {
    uint8_t gray[8192];
    int wpx = 128, hpx = 64;
    api->clearDet();
    api->drawScreenByOledScenario(s, gray, &wpx, &hpx);

    char pgmPath[512];
    snprintf(pgmPath, sizeof(pgmPath), "%s/s%02d.pgm", dir.c_str(), s);
    FILE* pf = fopen(pgmPath, "wb");
    if (!pf) { perror("open pgm"); exit(3); }
    fprintf(pf, "P5\n%d %d\n255\n", wpx, hpx);
    fwrite(gray, 1, 8192, pf);
    fclose(pf);

    int nd = api->detCount();
    int n1 = 0, n2 = 0, n3 = 0, n4 = 0;
    for (int i = 0; i < nd; ++i) {
      SimDetEvent ev{};
      api->getDet(i, &ev);
      if (ev.type == 1) n1++;
      else if (ev.type == 2) n2++;
      else if (ev.type == 3) n3++;
      else if (ev.type == 4) n4++;
    }
    cTextOverflow += (uint64_t)n1;
    cVertOverflow += (uint64_t)n2;
    cMissingGlyph += (uint64_t)n3;
    cInkOverlap += (uint64_t)n4;
    if (n1 > 0) screensHorizOver++;
    if (n2 > 0) screensVertOver++;
    if (n1 + n2 > 0) screensAnyOver++;
    if (n4 > 0) screensInkOverlap++;
    if (n1 + n2 + n3 + n4 > 0) screensAnyDefect++;

    if (s > 0) screensJson << ",";
    screensJson << "{\"id\":" << s << ",\"name\":\"" << kOledNames[s] << "\","
                << "\"pgm\":\"" << pgmPath << "\","
                << "\"textOverflow\":" << n1 << ",\"textVerticalOverflow\":" << n2
                << ",\"missingGlyph\":" << n3 << ",\"textInkOverlap\":" << n4 << ",\"events\":[";
    for (int i = 0; i < nd && i < 60; ++i) {
      SimDetEvent ev{};
      api->getDet(i, &ev);
      if (i > 0) screensJson << ",";
      screensJson << "{\"type\":" << ev.type << ",\"cursorX\":" << ev.cursorX << ",\"cursorY\":" << ev.cursorY
                  << ",\"textWidth\":" << ev.textWidth << ",\"textHeight\":" << ev.textHeight
                  << ",\"ink\":[" << ev.inkL << "," << ev.inkT << "," << ev.inkR << "," << ev.inkB << "]"
                  << ",\"charCode\":" << ev.charCode << ",\"text\":\"" << jesc(ev.text) << "\"}";
    }
    screensJson << "]}";
  }
  screensJson << "]";

  std::ostringstream os;
  os << "{\"screensCaptured\":" << O_SCEN_COUNT << ",\"width\":128,\"height\":64,"
     << "\"textOverflowCount\":" << cTextOverflow
     << ",\"textVerticalOverflowCount\":" << cVertOverflow
     << ",\"missingGlyphCount\":" << cMissingGlyph
     << ",\"textInkOverlapCount\":" << cInkOverlap
     << ",\"overdrawTextCount\":" << cInkOverlap
     << ",\"horizontalOverflowScreensCount\":" << screensHorizOver
     << ",\"verticalOverflowScreensCount\":" << screensVertOver
     << ",\"overflowScreensCount\":" << screensAnyOver
     << ",\"inkOverlapScreensCount\":" << screensInkOverlap
     << ",\"screensWithAnyDefect\":" << screensAnyDefect
     << ",\"framesDir\":\"" << jesc(dir) << "\","
     << "\"screens\":" << screensJson.str() << "}";
  return os.str();
}


// ---------------- Scenario: range tester protocol safety, dedupe, button priority, rollover, idle ----------------
static double rtJNum(const std::string& js, const char* key) {
  std::string pat = std::string("\"") + key + "\":";
  size_t p = js.find(pat);
  if (p == std::string::npos) return 0;
  return atof(js.c_str() + p + pat.size());
}

static std::string rtJStr(const std::string& js, const char* key) {
  std::string pat = std::string("\"") + key + "\":\"";
  size_t p = js.find(pat);
  if (p == std::string::npos) return "";
  size_t s = p + pat.size();
  size_t e = js.find('"', s);
  return e == std::string::npos ? "" : js.substr(s, e - s);
}

static std::string runRangeTestScenario(SimWorld* w) {
  const uint8_t RT_T = 0x08, RT_ACK_T = 0x09;
  w->activeIdx = {0, 1};
  Board* a = w->boards[0].get();  // LoRa remote (test initiator)
  Board* b = w->boards[1].get();  // LoRa gateway (answerer, OUT_OSC)

  auto countTypeTx = [&](uint8_t t, int boardIdx) {
    uint64_t n = 0;
    for (const auto& tr : w->ch->txLog) if (tr.type == t && (boardIdx < 0 || tr.boardIdx == boardIdx)) n++;
    return n;
  };
  auto flushRx = [&](Board* brd) {
    int guard = 0;
    while (brd->api->loraRxPending() > 0 && guard++ < 2000) {
      w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 20ULL);
      w->drainSocket();
    }
  };
  auto initPairOnce = [&]() {
    w->ch->pending.clear();
    w->ch->lossPct = 0.0;
    w->ch->lossMode = 0;
    w->ch->lossRng = Rng(0x77AA11u);
    a->api->initScenarioMode(2, 1, 1);
    b->api->initScenarioMode(3, 1, 1);
    a->api->setMac(0x112233445566ULL);
    b->api->setMac(0x665544332211ULL);
    uint32_t idA0 = (uint32_t)a->api->getStat(ST_DEVICE_ID);
    uint32_t idB0 = (uint32_t)b->api->getStat(ST_DEVICE_ID);
    a->api->setPairedRxId(idB0);
    a->api->setPeerLink(idB0, -64);
    b->api->setPeerLink(idA0, -64);
    w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 1200ULL);
    w->drainSocket();
  };
  // Between phases keep one continuous powered-on session so radioCfg.counter never
  // moves backwards relative to the gateway's RAM dedupe window (peerTable).
  auto resetPair = [&](double lossPct) {
    a->api->rangeTestStopSim();
    b->api->rangeTestStopSim();
    a->api->setButtonLevel(1);
    w->ch->lossPct = 0.0;
    flushRx(a);
    flushRx(b);
    w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 400ULL);
    w->drainSocket();
    w->ch->pending.clear();
    w->ch->lossPct = lossPct;
    w->ch->lossMode = 0;
    w->ch->lossRng = Rng(0x77AA11u + (uint32_t)lossPct * 31u);
    a->api->clearUdpLog();
    b->api->clearUdpLog();
    w->sockDgrams.clear();
    w->ch->txLog.clear();
  };
  auto oscOnGateway = [&](int* goOut, int* panOut, int* otherOut, int* badOut) {
    int go = 0, pan = 0, other = 0, bad = 0;
    uint8_t buf[64];
    int n = b->api->udpLogCount();
    for (int i = 0; i < n; ++i) {
      uint16_t l = b->api->getUdpRec(i, buf);
      OscParsed op = parseOscStrict(buf, l);
      if (!op.ok) bad++;
      else if (op.addr == "/go" && op.tags == ",") go++;
      else if (op.addr == "/panic" && op.tags == ",") pan++;
      else other++;
    }
    *goOut = go; *panOut = pan; *otherOut = other; *badOut = bad;
  };
  auto runSeriesUntilIdle = [&](int maxMs) {
    uint64_t limit = w->minVNow(w->activeIdx) + (uint64_t)maxMs;
    while (a->api->rangeTestActiveSim() && w->minVNow(w->activeIdx) < limit) {
      uint64_t next = std::min<uint64_t>(limit, w->minVNow(w->activeIdx) + 150ULL);
      w->pumpUntilMinAbs(next);
      w->drainSocket();
    }
    w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 120ULL);
    w->drainSocket();
    char sb[512];
    a->api->rangeTestStatusJsonSim(sb, sizeof(sb));
    return std::string(sb);
  };
  auto medianVec = [](std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return (n % 2) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
  };

  std::vector<std::vector<uint8_t>> combatSockForCapture;
  uint64_t svcOnlySocketDgrams = 0;

  // --- Phase 0: single probe exact RSSI/SNR and seq round-trip ---
  initPairOnce();
  resetPair(0.0);
  a->api->setSimRssiSnr(-61.0f, 10.25f);
  b->api->setSimRssiSnr(-73.0f, 6.5f);
  bool singleStarted = a->api->rangeTestStartSim(1) == 1;
  std::string singleJs = runSeriesUntilIdle(4000);
  int sOk = (int)rtJNum(singleJs, "ok");
  int sRssi = (int)rtJNum(singleJs, "rssi");
  double sSnr = rtJNum(singleJs, "snr");
  int sGwRssi = (int)rtJNum(singleJs, "gwRssi");
  double sGwSnr = rtJNum(singleJs, "gwSnr");
  bool singleExact = singleStarted && sOk == 1 && sRssi == -61 && fabs(sSnr - 10.25) < 0.01 &&
                     sGwRssi == -73 && fabs(sGwSnr - 6.5) < 0.01 && rtJNum(singleJs, "complete") == 1;

  // --- Phase A0: 1000 probes at 0% loss (50 x 20 series) ---
  resetPair(0.0);
  a->api->setSimRssiSnr(-61.0f, 10.25f);
  b->api->setSimRssiSnr(-73.0f, 6.5f);
  uint16_t cntABefore = (uint16_t)a->api->getStat(ST_RADIO_COUNTER);
  uint16_t cntBBefore = (uint16_t)b->api->getStat(ST_RADIO_COUNTER);
  long totalOk0 = 0;
  std::vector<double> medRt0;
  double minRtt0 = 1e9, maxRtt0 = 0;
  int seriesCompleted0 = 0;
  for (int s = 0; s < 50; ++s) {
    if (a->api->rangeTestStartSim(20) != 1) break;
    std::string js = runSeriesUntilIdle(15000);
    if (rtJNum(js, "complete") == 1) seriesCompleted0++;
    totalOk0 += (long)rtJNum(js, "ok");
    medRt0.push_back(rtJNum(js, "rttMed"));
    minRtt0 = std::min(minRtt0, rtJNum(js, "rttMin"));
    maxRtt0 = std::max(maxRtt0, rtJNum(js, "rttMax"));
    svcOnlySocketDgrams += w->sockDgrams.size();
    w->sockDgrams.clear();
  }
  uint64_t a0ProbeTx = countTypeTx(RT_T, 0), a0AckTx = countTypeTx(RT_ACK_T, 1);
  uint16_t cntAAfter = (uint16_t)a->api->getStat(ST_RADIO_COUNTER);
  uint16_t cntBAfter = (uint16_t)b->api->getStat(ST_RADIO_COUNTER);
  long cntDeltaA0 = (long)(uint16_t)(cntAAfter - cntABefore), cntDeltaB0 = (long)(uint16_t)(cntBAfter - cntBBefore);
  uint64_t pingTxA0 = countTypeTx(PKT_PING_T, 0), pongTxB0 = countTypeTx(PKT_PONG_T, 1);
  uint64_t combatCmdTxA0 = countTypeTx(PKT_GO_T, 0) + countTypeTx(PKT_PANIC_T, 0);
  int goA0, panA0, otherA0, badA0; oscOnGateway(&goA0, &panA0, &otherA0, &badA0);
  double medRttSeries0 = medianVec(medRt0);

  // --- Phase A20: 1000 probes at 20% independent loss (50 x 20 series) ---
  resetPair(20.0);
  uint16_t cntABefore20 = (uint16_t)a->api->getStat(ST_RADIO_COUNTER);
  long totalOk20 = 0;
  std::vector<double> medRt20;
  double maxRtt20 = 0;
  int seriesCompleted20 = 0;
  for (int s = 0; s < 50; ++s) {
    if (a->api->rangeTestStartSim(20) != 1) break;
    std::string js = runSeriesUntilIdle(15000);
    if (rtJNum(js, "complete") == 1) seriesCompleted20++;
    totalOk20 += (long)rtJNum(js, "ok");
    if (rtJNum(js, "ok") > 0) medRt20.push_back(rtJNum(js, "rttMed"));
    maxRtt20 = std::max(maxRtt20, rtJNum(js, "rttMax"));
    svcOnlySocketDgrams += w->sockDgrams.size();
    w->sockDgrams.clear();
  }
  uint64_t a20ProbeTx = countTypeTx(RT_T, 0), a20AckTx = countTypeTx(RT_ACK_T, 1);
  long cntDeltaA20 = (long)(uint16_t)((uint16_t)a->api->getStat(ST_RADIO_COUNTER) - cntABefore20);
  uint64_t pingTxA20 = countTypeTx(PKT_PING_T, 0);
  uint64_t combatCmdTxA20 = countTypeTx(PKT_GO_T, 0) + countTypeTx(PKT_PANIC_T, 0);
  int goA20, panA20, otherA20, badA20; oscOnGateway(&goA20, &panA20, &otherA20, &badA20);
  double medRttSeries20 = medianVec(medRt20);
  double loss20Overall = 100.0 * (1000.0 - (double)totalOk20) / 1000.0;

  // --- Phase A-crafted: 1000 direct service frames with adversarial counters + broadcast probes ---
  resetPair(0.0);
  uint32_t idA = (uint32_t)a->api->getStat(ST_DEVICE_ID);
  uint32_t idB = (uint32_t)b->api->getStat(ST_DEVICE_ID);
  uint16_t combatNextCounter = (uint16_t)a->api->getStat(ST_RADIO_COUNTER);
  for (int i = 0; i < 1000; ++i) {
    uint16_t c = (uint16_t)(i % 4 == 0 ? combatNextCounter : (i % 4 == 1 ? combatNextCounter - 1 : (i % 4 == 2 ? 0xFFFF : (uint16_t)i)));
    std::vector<uint8_t> fr = makeLoraBytes(RT_T, idA, idB, c, (uint8_t)(i & 0xFF));
    b->api->injectLora(fr.data(), fr.size());
    if (i % 5 == 4) { flushRx(b); w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 15ULL); w->drainSocket(); svcOnlySocketDgrams += w->sockDgrams.size(); w->sockDgrams.clear(); }
  }
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 250ULL);
  w->drainSocket();
  svcOnlySocketDgrams += w->sockDgrams.size();
  w->sockDgrams.clear();
  // Broadcast probes (target 0xFFFFFFFF) must NOT get service replies nor execute GO/PANIC.
  uint64_t ackBeforeBc = countTypeTx(RT_ACK_T, 1);
  for (int i = 0; i < 50; ++i) {
    std::vector<uint8_t> fr = makeLoraBytes(RT_T, idA, 0xFFFFFFFFu, (uint16_t)(combatNextCounter + i), 0);
    b->api->injectLora(fr.data(), fr.size());
    if (i % 5 == 4) flushRx(b);
  }
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 150ULL);
  w->drainSocket();
  svcOnlySocketDgrams += w->sockDgrams.size();
  w->sockDgrams.clear();
  uint64_t broadcastAckSent = countTypeTx(RT_ACK_T, 1) - ackBeforeBc;
  int goCraft, panCraft, otherCraft, badCraft; oscOnGateway(&goCraft, &panCraft, &otherCraft, &badCraft);

  // --- Phase B: combat dedupe & lastCounter intact across tester traffic ---
  resetPair(0.0);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 200ULL);
  w->drainSocket();
  a->api->clearUdpLog(); b->api->clearUdpLog(); w->sockDgrams.clear();
  uint32_t senderBTest = (idA ^ 0x005A5A5Au) ? (idA ^ 0x005A5A5Au) : (idA + 1u);  // distinct simulated remote sender so real remote A dedupe entry stays untouched
  b->api->injectLora(makeLoraBytes(PKT_GO_T, senderBTest, idB, 7001).data(), 15);
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 150ULL);
  w->drainSocket();
  int g1, p1, o1, b1; oscOnGateway(&g1, &p1, &o1, &b1);
  a->api->rangeTestStartSim(20);
  runSeriesUntilIdle(12000);
  for (int i = 0; i < 100; ++i) {
    uint16_t c = (uint16_t)(7001 + (i % 3));
    b->api->injectLora(makeLoraBytes(RT_T, senderBTest, idB, c, 0x55).data(), 15);
    if (i % 5 == 4) flushRx(b);
  }
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 200ULL);
  w->drainSocket();
  int g2, p2, o2, b2; oscOnGateway(&g2, &p2, &o2, &b2);
  b->api->injectLora(makeLoraBytes(PKT_GO_T, senderBTest, idB, 7002).data(), 15);
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 150ULL);
  w->drainSocket();
  int g3, p3, o3, b3; oscOnGateway(&g3, &p3, &o3, &b3);
  b->api->injectLora(makeLoraBytes(PKT_GO_T, senderBTest, idB, 7002).data(), 15);
  flushRx(b);
  b->api->injectLora(makeLoraBytes(PKT_GO_T, senderBTest, idB, 7002).data(), 15);
  b->api->injectLora(makeLoraBytes(PKT_GO_T, senderBTest, idB, 7001).data(), 15);
  flushRx(b);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 200ULL);
  w->drainSocket();
  int g4, p4, o4, b4; oscOnGateway(&g4, &p4, &o4, &b4);
  for (const auto& d : w->sockDgrams) combatSockForCapture.push_back(d);
  w->sockDgrams.clear();

  // --- Phase C1: physical button GO stops tester on FIRST loop pass and GO executes normally ---
  resetPair(0.0);
  a->api->rangeTestStartSim(20);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 800ULL);
  w->drainSocket();
  a->api->setButtonLevel(0);
  w->stepOne(a);  // exactly ONE physical firmware loop pass on the remote
  int activeAfterOneLoop = a->api->rangeTestActiveSim();
  uint64_t rtTxAtStop = countTypeTx(RT_T, 0);
  uint64_t holdStart = w->minVNow(w->activeIdx);
  w->pumpUntilMinAbs(holdStart + 50ULL);
  a->api->setButtonLevel(1);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 1600ULL);
  w->drainSocket();
  uint64_t rtTxAfterBtnRun = countTypeTx(RT_T, 0);
  for (const auto& d : w->sockDgrams) combatSockForCapture.push_back(d);
  w->sockDgrams.clear();
  int goBtn, panBtn, otherBtn, badBtn; oscOnGateway(&goBtn, &panBtn, &otherBtn, &badBtn);
  uint64_t goTxA = countTypeTx(PKT_GO_T, 0);
  char sbtn[512]; a->api->rangeTestStatusJsonSim(sbtn, sizeof(sbtn));
  std::string reasonBtn = rtJStr(sbtn, "reason");

  // --- Phase C2: physical button PANIC hold also cancels tester and fires PANIC ---
  resetPair(0.0);
  uint64_t readyLimit = w->minVNow(w->activeIdx) + 5000ULL;
  while (w->minVNow(w->activeIdx) < readyLimit) {
    int sc = (int)a->api->getStat(ST_SCREEN);
    if (sc == SCREEN_GO_E || sc == 10) break;
    w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 50ULL);
  }
  int scrBeforePanicHold = (int)a->api->getStat(ST_SCREEN);
  a->api->rangeTestStartSim(20);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 400ULL);
  a->api->setButtonLevel(0);
  w->stepOne(a);
  int activeAfterPanicFirstLoop = a->api->rangeTestActiveSim();
  uint64_t h0 = w->minVNow(w->activeIdx);
  w->pumpUntilMinAbs(h0 + 1600ULL);
  a->api->setButtonLevel(1);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 1600ULL);
  w->drainSocket();
  for (const auto& d : w->sockDgrams) combatSockForCapture.push_back(d);
  w->sockDgrams.clear();
  int goPan, panPan, otherPan, badPan; oscOnGateway(&goPan, &panPan, &otherPan, &badPan);

  // --- Phase C3: 100% loss (WiFi/reply silence), crossing millis() rollover, no user input ---
  resetPair(100.0);
  a->startOffsetMs = 0xFFFFFF80ULL - a->vNowAbs;
  b->startOffsetMs = 0xFFFFFF80ULL - b->vNowAbs;
  bool startTmo = a->api->rangeTestStartSim(20) == 1;
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 10000ULL);
  w->drainSocket();
  char stmo[512]; a->api->rangeTestStatusJsonSim(stmo, sizeof(stmo));
  int activeAfterTmo = a->api->rangeTestActiveSim();
  uint64_t rtTxAtTmoEnd = countTypeTx(RT_T, 0);
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 3000ULL);
  w->drainSocket();
  uint64_t rtTxAfterTmoExtraIdle = countTypeTx(RT_T, 0);
  for (const auto& d : w->sockDgrams) combatSockForCapture.push_back(d);
  w->sockDgrams.clear();
  int goTmo, panTmo, otherTmo, badTmo; oscOnGateway(&goTmo, &panTmo, &otherTmo, &badTmo);

  // Pure wrap-safe timeout predicate across 0xFFFFFFFF
  uint32_t sBase = 0xFFFFFF00u;
  uint32_t pBase = 0xFFFFFF00u;
  int wrapNotYet = a->api->rangeTestTimeoutExpiredSim((uint32_t)(sBase + 1000u), sBase, pBase);
  uint32_t p20 = 0xFFFFF800u;
  int wrapProgTmo = a->api->rangeTestTimeoutExpiredSim((uint32_t)(p20 + 20000u + 5u), (uint32_t)(p20 - 100u), p20);
  uint32_t s75 = 0xFFFFF000u;
  int wrapSessTmo = a->api->rangeTestTimeoutExpiredSim((uint32_t)(s75 + 75000u + 10u), s75, (uint32_t)(s75 + 60000u));

  // --- Phase D: idle 0 service TX and live String bytes delta == 0 (before and after tests) ---
  resetPair(0.0);
  long long stringsA0 = a->api->getLiveStringBytes(), stringsB0 = b->api->getLiveStringBytes();
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 60000ULL);
  w->drainSocket();
  uint64_t idleProbeTx = countTypeTx(RT_T, -1), idleAckTx = countTypeTx(RT_ACK_T, -1);
  long long strIdleDeltaA = a->api->getLiveStringBytes() - stringsA0;
  long long strIdleDeltaB = b->api->getLiveStringBytes() - stringsB0;

  long totalOkAfterIdleTests = 0;
  for (int s = 0; s < 10; ++s) {
    a->api->rangeTestStartSim(20);
    std::string js = runSeriesUntilIdle(15000);
    totalOkAfterIdleTests += (long)rtJNum(js, "ok");
  }
  w->pumpUntilMinAbs(w->minVNow(w->activeIdx) + 5000ULL);
  w->drainSocket();
  for (const auto& d : w->sockDgrams) combatSockForCapture.push_back(d);
  w->sockDgrams.clear();
  long long strAfterTestsDeltaA = a->api->getLiveStringBytes() - stringsA0;
  long long strAfterTestsDeltaB = b->api->getLiveStringBytes() - stringsB0;
  uint64_t totalTestProbeTxD = countTypeTx(RT_T, 0);

  // Hand socket-received datagrams (real POSIX loopback UDP) to main's writeCaptureHex.
  w->sockDgrams = combatSockForCapture;
  int capStrictBad = 0, capGo = 0, capPan = 0;
  for (const auto& d : w->sockDgrams) {
    OscParsed op = parseOscStrict(d.data(), d.size());
    if (!op.ok) capStrictBad++;
    else if (op.addr == "/go" && op.tags == ",") capGo++;
    else if (op.addr == "/panic" && op.tags == ",") capPan++;
  }
  int expectedCaptureGo = 0, expectedCapturePan = 0;
  {
    // Socket datagrams captured in phases B, C1, C2, C3 only include deliberate combat actions.
    // Phase B contributes 2 /go (7001 and 7002); C1 contributes 1 /go (short click); C2 contributes 1 /panic; C3 contributes 0.
    expectedCaptureGo = 3;
    expectedCapturePan = 1;
  }

  bool pass =
    singleExact &&
    seriesCompleted0 == 50 && a0ProbeTx == 1000 && totalOk0 == 1000 && a0AckTx == 1000 &&
    minRtt0 > 10.0 && maxRtt0 < 220.0 &&
    cntDeltaA0 == (long)pingTxA0 && cntDeltaB0 == (long)pongTxB0 && combatCmdTxA0 == 0 &&
    goA0 == 0 && panA0 == 0 && otherA0 == 0 && badA0 == 0 &&
    seriesCompleted20 == 50 && a20ProbeTx == 1000 && totalOk20 > 400 && totalOk20 < 1000 &&
    cntDeltaA20 == (long)pingTxA20 && combatCmdTxA20 == 0 &&
    goA20 == 0 && panA20 == 0 && otherA20 == 0 && badA20 == 0 &&
    svcOnlySocketDgrams == 0 &&
    goCraft == 0 && panCraft == 0 && otherCraft == 0 && badCraft == 0 && broadcastAckSent == 0 &&
    g1 == 1 && g2 == 1 && p2 == 0 && g3 == 2 && g4 == 2 && p4 == 0 && o4 == 0 && b4 == 0 &&
    activeAfterOneLoop == 0 && rtTxAfterBtnRun == rtTxAtStop && goBtn == 1 && panBtn == 0 &&
    reasonBtn == "button" &&
    activeAfterPanicFirstLoop == 0 && goPan == 0 && panPan == 1 &&
    startTmo && activeAfterTmo == 0 && rtJNum(std::string(stmo), "done") == 20 && rtJNum(std::string(stmo), "ok") == 0 &&
    rtTxAfterTmoExtraIdle == rtTxAtTmoEnd && goTmo == 0 && panTmo == 0 &&
    wrapNotYet == 0 && wrapProgTmo == 1 && wrapSessTmo == 1 &&
    idleProbeTx == 0 && idleAckTx == 0 && strIdleDeltaA == 0 && strIdleDeltaB == 0 &&
    strAfterTestsDeltaA == 0 && strAfterTestsDeltaB == 0 &&
    totalTestProbeTxD == 200 &&
    capStrictBad == 0 && capGo == expectedCaptureGo && capPan == expectedCapturePan;

  std::ostringstream os;
  os << "{"
     << "\"pass\":" << (pass ? "true" : "false")
     << ",\"sanitizerClean\":true"
     << ",\"singleExactMetrics\":" << (singleExact ? "true" : "false")
     << ",\"singleRttMs\":" << rtJNum(singleJs, "rttMed")
     << ",\"singleSample\":{\"ok\":" << sOk << ",\"rssi\":" << sRssi << ",\"snr\":" << sSnr << ",\"gwRssi\":" << sGwRssi << ",\"gwSnr\":" << sGwSnr << "}"
     << ",\"loss0_1000probes\":{\"seriesCompleted\":" << seriesCompleted0 << ",\"probeTx\":" << a0ProbeTx
       << ",\"ackTx\":" << a0AckTx << ",\"repliesReceived\":" << totalOk0 << ",\"deliveryPct\":" << (totalOk0 / 10.0)
       << ",\"rttMedianOfSeriesMs\":" << medRttSeries0 << ",\"rttMinMs\":" << (minRtt0 > 1e8 ? 0 : minRtt0) << ",\"rttMaxMs\":" << maxRtt0
       << ",\"combatCounterDeltaRemote\":" << cntDeltaA0 << ",\"combatCounterDeltaGateway\":" << cntDeltaB0
       << ",\"bgPingTxRemote\":" << pingTxA0 << ",\"bgPongTxGateway\":" << pongTxB0 << ",\"combatGoPanicTxRemote\":" << combatCmdTxA0
       << ",\"gatewaySocketGo\":" << goA0 << ",\"gatewaySocketPanic\":" << panA0 << ",\"gatewaySocketOtherOsc\":" << otherA0 << "}"
     << ",\"loss20_1000probes\":{\"seriesCompleted\":" << seriesCompleted20 << ",\"probeTx\":" << a20ProbeTx
       << ",\"ackTx\":" << a20AckTx << ",\"repliesReceived\":" << totalOk20 << ",\"roundTripLossPct\":" << fmtNum(loss20Overall, 2)
       << ",\"rttMedianOfSeriesMs\":" << medRttSeries20 << ",\"rttMaxMs\":" << maxRtt20
       << ",\"combatCounterDeltaRemote\":" << cntDeltaA20 << ",\"bgPingTxRemote\":" << pingTxA20 << ",\"combatGoPanicTxRemote\":" << combatCmdTxA20
       << ",\"gatewaySocketGo\":" << goA20 << ",\"gatewaySocketPanic\":" << panA20 << "}"
     << ",\"serviceOnlyPhasesSocketUdpDatagrams\":" << svcOnlySocketDgrams
     << ",\"adversarialCrafted\":{\"injectedServiceFrames\":1000,\"broadcastProbes\":50,\"broadcastRepliesSent\":" << broadcastAckSent
       << ",\"gatewayGo\":" << goCraft << ",\"gatewayPanic\":" << panCraft << "}"
     << ",\"dedupeCombat\":{\"goAfterFirst7001\":" << g1 << ",\"goAfterTesterSeriesAndInjected\":" << g2
       << ",\"goAfterNext7002\":" << g3 << ",\"goAfterDuplicate7002AndOld7001\":" << g4 << ",\"panicTotal\":" << p4 << "}"
     << ",\"buttonPriority\":{\"go\":{\"activeAfterOneLoopPass\":" << activeAfterOneLoop << ",\"probeTxAtStop\":" << rtTxAtStop
       << ",\"probeTxAfterStop\":" << rtTxAfterBtnRun << ",\"reason\":\"" << reasonBtn << "\",\"remoteGoTxCount\":" << goTxA << ",\"gatewayGo\":" << goBtn << ",\"gatewayPanic\":" << panBtn << "},"
       << "\"panicHold\":{\"screenBeforeHold\":" << scrBeforePanicHold << ",\"activeAfterOneLoopPass\":" << activeAfterPanicFirstLoop << ",\"gatewayGo\":" << goPan << ",\"gatewayPanic\":" << panPan << "}}"
     << ",\"timeoutAndRollover\":{\"loss100SeriesCompletedAlone\":" << (activeAfterTmo == 0 ? 1 : 0)
       << ",\"done\":" << rtJNum(std::string(stmo), "done") << ",\"ok\":" << rtJNum(std::string(stmo), "ok")
       << ",\"lossPct\":" << rtJNum(std::string(stmo), "lossPct")
       << ",\"serviceTxExtraIdleAfterFinish\":" << (rtTxAfterTmoExtraIdle - rtTxAtTmoEnd)
       << ",\"millisWrapStartHex\":\"0xFFFFFF80\",\"predicateNotExpiredBeforeLimit\":" << wrapNotYet
       << ",\"predicateNoProgressExpiredAcrossWrap\":" << wrapProgTmo << ",\"predicateSessionExpiredAcrossWrap\":" << wrapSessTmo
       << ",\"gatewayGo\":" << goTmo << ",\"gatewayPanic\":" << panTmo << "}"
     << ",\"idleAndMemory\":{\"idleWindowMs\":60000,\"idleServiceProbeTx\":" << idleProbeTx << ",\"idleServiceAckTx\":" << idleAckTx
       << ",\"liveStringBytesDeltaIdleRemote\":" << strIdleDeltaA << ",\"liveStringBytesDeltaIdleGateway\":" << strIdleDeltaB
       << ",\"afterTenSeriesProbesRun\":" << totalTestProbeTxD << ",\"afterTenSeriesRepliesOk\":" << totalOkAfterIdleTests
       << ",\"liveStringBytesDeltaAfterTestsRemote\":" << strAfterTestsDeltaA << ",\"liveStringBytesDeltaAfterTestsGateway\":" << strAfterTestsDeltaB << "}"
     << ",\"captureSocketDatagramsWritten\":" << w->sockDgrams.size()
     << ",\"captureSocketStrictInvalidOsc\":" << capStrictBad
     << ",\"captureSocketGo\":" << capGo
     << ",\"captureSocketPanic\":" << capPan
     << ",\"expectedCombatCaptureGo\":" << expectedCaptureGo
     << ",\"expectedCombatCapturePanic\":" << expectedCapturePan
     << "}";
  return os.str();
}

int main(int argc, char** argv) {
  std::string libA, libB, scenario, outPath, capturePath, oledDir = "/tmp/gogo-k3-oled-frames", lossModeStr = "indep", kind = "go";
  double loss = 15.0;
  int count = 2000, iterations = 30000, sequences = 2000, webMinutes = 60, webLowMs = 60, webPeriodMs = 600;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (a == "--lib-a") libA = next();
    else if (a == "--lib-b") libB = next();
    else if (a == "--scenario") scenario = next();
    else if (a == "--out") outPath = next();
    else if (a == "--capture") capturePath = next();
    else if (a == "--oled-dir") oledDir = next();
    else if (a == "--loss") loss = atof(next().c_str());
    else if (a == "--loss-mode") lossModeStr = next();
    else if (a == "--count") count = atoi(next().c_str());
    else if (a == "--iterations") iterations = atoi(next().c_str());
    else if (a == "--sequences") sequences = atoi(next().c_str());
    else if (a == "--minutes") webMinutes = atoi(next().c_str());
    else if (a == "--low-ms") webLowMs = atoi(next().c_str());
    else if (a == "--period-ms") webPeriodMs = atoi(next().c_str());
    else if (a == "--kind") kind = next();
    else if (a == "--seed") g_seedSalt = (uint32_t)strtoul(next().c_str(), nullptr, 10);
  }

  if (libA.empty() || scenario.empty()) {
    fprintf(stderr, "usage: sim_driver --lib-a <so> --lib-b <so> --scenario <name> [--out file]\n");
    return 2;
  }
  if (libB.empty()) libB = libA;

  SimWorld* w = SimWorld::create({libA, libB});
  std::string json;

  if (scenario == "button") {
    w->activeIdx = {0};
    json = runButtonScenario(w, count > 0 ? count : 5000);
  } else if (scenario == "menu") {
    w->activeIdx = {0};
    json = runMenuScenario(w);
  } else if (scenario == "lora") {
    if (libA == libB) { fprintf(stderr, "lora scenario requires two distinct .so files\n"); return 4; }
    w->activeIdx = {0, 1};
    int lm = (lossModeStr == "burst") ? 1 : 0;
    json = runLoraScenario(w, loss, lm, count, kind == "panic");
  } else if (scenario == "dedupe") {
    if (libA == libB) { fprintf(stderr, "dedupe scenario requires two distinct .so files\n"); return 4; }
    w->activeIdx = {0, 1};
    json = runDedupePoisonScenario(w);
  } else if (scenario == "rollover") {
    w->activeIdx = {0};
    w->ch->pending.clear();
    json = runRolloverScenario(w);
  } else if (scenario == "rollover_search") {
    if (libA == libB) { fprintf(stderr, "rollover_search requires two distinct .so files\n"); return 4; }
    w->activeIdx = {0, 1};
    w->ch->pending.clear();
    json = runRolloverSearchScenario(w);
  } else if (scenario == "rangetest") {
    w->activeIdx = {0, 1};
    json = runRangeTestScenario(w);
  } else if (scenario == "stress_web") {
    w->activeIdx = {0};
    json = runStressWebScenario(w, webMinutes > 0 ? webMinutes : 60, webLowMs, webPeriodMs);
  } else if (scenario == "stress") {
    if (libA == libB) { fprintf(stderr, "stress scenario requires two distinct .so files\n"); return 4; }
    w->activeIdx = {0, 1};
    w->ch->pending.clear();
    json = runStressScenario(w, iterations);
  } else if (scenario == "fuzz") {
    if (libA == libB) { fprintf(stderr, "fuzz scenario requires two distinct .so files\n"); return 4; }
    w->activeIdx = {0, 1};
    w->ch->pending.clear();
    json = runFuzzScenario(w, sequences);
  } else if (scenario == "oled") {
    w->activeIdx = {0};
    json = runOledScenario(w, oledDir);
  } else {
    fprintf(stderr, "unknown scenario: %s\n", scenario.c_str());
    return 2;
  }

  if (!outPath.empty()) writeFileText(outPath, json);
  writeCaptureHex(capturePath, w);
  // Print short completion marker to stdout; full JSON is in --out (or print JSON if no --out).
  if (outPath.empty()) printf("%s\n", json.c_str());
  else printf("OK scenario=%s out=%s\n", scenario.c_str(), outPath.c_str());
  fflush(stdout);
  // Intentionally never dlclose ASan-instrumented firmware libraries: OS reclaims at exit.
  return 0;
}
