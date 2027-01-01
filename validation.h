// GO-GO — pure C++ validation and manifest helpers (namespace gogo).
// Deliberately free of Arduino/ESP headers: firmware uses it via gogo.h and host
// tests (docs/tests/test_native.cpp) compile the exact same code with plain g++.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>

namespace gogo {

inline bool isDigits(const char* s) {
  if (!s || !*s) return false;
  for (const char* p = s; *p; ++p) {
    if (*p < '0' || *p > '9') return false;
  }
  return true;
}

// Strict IPv4: exactly 4 dot-separated octets of 1-3 ASCII digits, 0..255.
// Multi-digit leading zeros ("01") are rejected to avoid octal ambiguity.
inline bool isValidIPv4(const char* s) {
  if (!s || !*s) return false;
  if (strlen(s) > 15) return false;  // "255.255.255.255" is 15 chars
  const char* p = s;
  int octets = 0;
  while (*p) {
    const char* start = p;
    int val = 0;
    int len = 0;
    while (*p && *p != '.') {
      if (*p < '0' || *p > '9') return false;
      val = val * 10 + (*p - '0');
      if (++len > 3) return false;
      ++p;
    }
    if (len == 0 || val > 255) return false;
    if (len > 1 && start[0] == '0') return false;
    ++octets;
    if (!*p) break;
    ++p;  // skip '.'
    if (!*p) return false;  // trailing dot
  }
  return octets == 4;
}

inline bool isValidPortText(const char* s) {
  if (!isDigits(s) || strlen(s) > 5) return false;
  int v = 0;
  for (const char* p = s; *p; ++p) v = v * 10 + (*p - '0');
  return v >= 1 && v <= 65535;
}

// Unsigned decimal integer text (no sign/space/trailing junk), bounded range.
// At most 9 digits so the accumulator fits a 32-bit signed long on ESP32 too.
inline bool parseLongStrict(const char* s, long minVal, long maxVal, long* out) {
  if (!isDigits(s) || strlen(s) > 9 || !out) return false;
  long v = 0;
  for (const char* p = s; *p; ++p) v = v * 10 + (*p - '0');
  if (v < minVal || v > maxVal) return false;
  *out = v;
  return true;
}

// OSC address pattern (OSC 1.0): starts with '/', printable ASCII without
// spaces or OSC wildcard/meta characters, fits into maxSize bytes with NUL.
inline bool isValidOscAddress(const char* s, size_t maxSize = 32) {
  if (!s || s[0] != '/' || maxSize < 3) return false;
  size_t n = strlen(s);
  if (n < 2 || n >= maxSize) return false;
  for (size_t i = 0; i < n; ++i) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x21 || c > 0x7E) return false;
    switch (c) {
      case '#': case '*': case ',': case '?':
      case '[': case ']': case '{': case '}':
        return false;
      default:
        break;
    }
  }
  return true;
}

inline bool isValidKeyCode(int code) {
  return code >= 1 && code <= 0xE7;
}

inline bool isValidMode(int m) {
  return m >= 0 && m <= 3;  // MODE_OSC_WIFI .. MODE_LORA_GATEWAY
}

inline bool isValidOutput(int o) {
  return o == 0 || o == 1;  // OUT_BLE, OUT_OSC
}

inline bool isHexChar(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

inline bool isHexString(const char* s, size_t expectedLen) {
  if (!s || strlen(s) != expectedLen) return false;
  for (size_t i = 0; i < expectedLen; ++i) {
    if (!isHexChar(s[i])) return false;
  }
  return true;
}

inline bool isSha256Hex(const char* s) {
  return isHexString(s, 64);
}

// Online-update URLs must be https on an exact allowlisted host (never lookalike
// suffixes, userinfo '@' tricks or custom ports). GitHub URLs restricted to this repo.
inline bool isAllowedOtaUrl(const char* url) {
  if (!url) return false;
  size_t len = strlen(url);
  if (len < 10 || len >= 256) return false;
  for (size_t i = 0; i < len; ++i) {
    unsigned char c = (unsigned char)url[i];
    if (c < 0x21 || c > 0x7E) return false;
  }
  if (strncmp(url, "https://", 8) != 0) return false;
  const char* host = url + 8;
  const char* slash = strchr(host, '/');
  if (!slash || strstr(slash, "..") != nullptr) return false;
  size_t hostLen = (size_t)(slash - host);
  for (size_t i = 0; i < hostLen; ++i) {
    if (host[i] == '@' || host[i] == ':' || host[i] == '?' || host[i] == '#') return false;
  }
  auto hostIs = [&](const char* h) {
    size_t hl = strlen(h);
    return hostLen == hl && strncmp(host, h, hl) == 0;
  };
  if (hostIs("soundkorb.ru") || hostIs("www.soundkorb.ru")) return true;
  if (hostIs("raw.githubusercontent.com")) {
    static const char kRawRepo[] = "/bogggare567/go-go/";
    return strncmp(slash, kRawRepo, sizeof(kRawRepo) - 1) == 0;
  }
  if (hostIs("github.com")) {
    static const char kRelRepo[] = "/bogggare567/go-go/releases/";
    return strncmp(slash, kRelRepo, sizeof(kRelRepo) - 1) == 0;
  }
  return false;
}

// Must match radio.cpp grid rule (radio.cpp delegates to this for any region).
inline uint8_t gridCountForSpan(float scanFrom, float scanTo) {
  int n = (int)((scanTo - scanFrom - 0.2f) / 0.2f) + 1;
  if (n < 1) n = 1;
  if (n > 255) n = 255;
  return (uint8_t)n;
}

inline const char* skipJsonWs(const char* p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
  return p;
}

// Pointer at closing '"' for a string starting at openQuote; skips any \x pair so
// unknown escapes in unrelated values never desync the key scanner. nullptr on
// unescaped control characters or unterminated string.
inline const char* findJsonStringEnd(const char* openQuote) {
  if (!openQuote || *openQuote != '"') return nullptr;
  const char* p = openQuote + 1;
  while (*p) {
    unsigned char c = (unsigned char)*p;
    if (c == '"') return p;
    if (c < 0x20) return nullptr;
    if (c == '\\') {
      ++p;
      if (!*p) return nullptr;
    }
    ++p;
  }
  return nullptr;
}

// Skips one JSON value (string, object, array, number or literal) and returns a
// pointer at the next non-value char (delimiter/ws), or nullptr on malformed input.
inline const char* skipJsonValue(const char* p) {
  if (!p) return nullptr;
  p = skipJsonWs(p);
  if (!*p) return nullptr;
  if (*p == '"') {
    const char* end = findJsonStringEnd(p);
    return end ? end + 1 : nullptr;
  }
  if (*p == '{' || *p == '[') {
    int depth = 0;
    while (*p) {
      if (*p == '"') {
        const char* end = findJsonStringEnd(p);
        if (!end) return nullptr;
        p = end + 1;
        continue;
      }
      if (*p == '{' || *p == '[') ++depth;
      else if (*p == '}' || *p == ']') {
        --depth;
        if (depth < 0) return nullptr;
        if (depth == 0) return p + 1;
      }
      ++p;
    }
    return nullptr;  // unclosed object/array
  }
  // Primitive token (number / true / false / null): runs to delimiter or whitespace.
  const char* start = p;
  while (*p && *p != ',' && *p != '}' && *p != ']' &&
         *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
    if (*p == '{' || *p == '[' || *p == '"') return nullptr;
    ++p;
  }
  return p == start ? nullptr : p;
}

// Parses top-level object members `"key" : value` in order and returns the value
// start for exact key `key`. Never confuses values with keys (even malformed
// `"note":"version":"x"`), never matches substrings or nested-object keys.
// Returns nullptr when key is absent or the surrounding member syntax is broken.
inline const char* findJsonMemberValue(const char* json, const char* key) {
  if (!json || !key || !*key) return nullptr;
  const size_t keyLen = strlen(key);
  const char* p = skipJsonWs(json);
  if (*p != '{') return nullptr;
  ++p;
  while (true) {
    p = skipJsonWs(p);
    if (*p == '}') return nullptr;  // end of object, key not found
    if (*p != '"') return nullptr;
    const char* end = findJsonStringEnd(p);
    if (!end) return nullptr;
    const char* afterKey = skipJsonWs(end + 1);
    if (*afterKey != ':') return nullptr;
    const char* valStart = skipJsonWs(afterKey + 1);
    if (!*valStart) return nullptr;

    size_t tokLen = (size_t)(end - (p + 1));
    if (tokLen == keyLen && memcmp(p + 1, key, keyLen) == 0) {
      return valStart;
    }

    const char* afterSkip = skipJsonValue(valStart);
    if (!afterSkip) return nullptr;
    const char* afterVal = skipJsonWs(afterSkip);
    if (*afterVal == ',') { p = afterVal + 1; continue; }
    if (*afterVal == '}') return nullptr;  // last member, key not found
    return nullptr;  // broken separator (e.g. missing comma)
  }
}

// After a complete top-level value token, valid JSON allows only ws then ',' or '}'.
inline bool jsonValueTerminatorOk(const char* p) {
  p = skipJsonWs(p);
  return *p == ',' || *p == '}';
}

// Reads top-level string member `key` into out. Tolerates whitespace around ':',
// decodes standard JSON escapes (\" \\ \/ \b \f \n \r \t), and on ANY error
// (missing key, non-string value, bad escape, truncation, overflow) sets out[0]=0
// and returns false. Never truncates silently or reads past NUL.
inline bool jsonGetString(const char* json, const char* key, char* out, size_t outSize) {
  if (!out || outSize == 0) return false;
  out[0] = '\0';
  const char* q = findJsonMemberValue(json, key);
  if (!q || *q != '"') return false;
  const char* p = q + 1;
  size_t n = 0;
  while (*p && *p != '"') {
    unsigned char c = (unsigned char)*p++;
    if (c < 0x20) { out[0] = '\0'; return false; }
    if (c == '\\') {
      char esc = *p++;
      switch (esc) {
        case '"':  c = '"';  break;
        case '\\': c = '\\'; break;
        case '/':  c = '/';  break;
        case 'b':  c = '\b'; break;
        case 'f':  c = '\f'; break;
        case 'n':  c = '\n'; break;
        case 'r':  c = '\r'; break;
        case 't':  c = '\t'; break;
        default:   out[0] = '\0'; return false;  // unknown/truncated escape (incl. \)
      }
    }
    if (n + 1 >= outSize) { out[0] = '\0'; return false; }
    out[n++] = (char)c;
  }
  if (*p != '"') { out[0] = '\0'; return false; }
  if (!jsonValueTerminatorOk(p + 1)) { out[0] = '\0'; return false; }
  out[n] = '\0';
  return true;
}

inline bool jsonGetUint(const char* json, const char* key, unsigned long* out) {
  if (!out) return false;
  const char* p = findJsonMemberValue(json, key);
  if (!p || *p < '0' || *p > '9') return false;
  unsigned long v = 0;
  while (*p >= '0' && *p <= '9') {
    unsigned int d = (unsigned int)(*p - '0');
    if (v > (ULONG_MAX - d) / 10UL) return false;
    v = v * 10UL + d;
    ++p;
  }
  if (!jsonValueTerminatorOk(p)) return false;
  *out = v;
  return true;
}

// Firmware version comparison for vMAJOR.MINOR[.PATCH][-rcN] (semver-style for our tags).
// Pure C strings, zero heap allocations. Malformed strings never compare as "newer".
struct FwVersionParts {
  unsigned long maj;
  unsigned long min;
  unsigned long patch;
  unsigned long rc;
  bool hasRc;
};

inline bool parseFwVersionNum(const char*& p, unsigned long& out) {
  if (!p || *p < '0' || *p > '9') return false;
  const char* start = p;
  unsigned long v = 0;
  while (*p >= '0' && *p <= '9') {
    if (p - start >= 6) return false;
    v = v * 10UL + (unsigned long)(*p - '0');
    ++p;
  }
  if (p - start > 1 && *start == '0') return false;
  out = v;
  return true;
}

inline bool parseFwVersion(const char* s, FwVersionParts& out) {
  if (!s) return false;
  const char* p = s;
  if (*p == 'v') ++p;
  out = FwVersionParts{0, 0, 0, 0, false};
  if (!parseFwVersionNum(p, out.maj) || *p != '.') return false;
  ++p;
  if (!parseFwVersionNum(p, out.min)) return false;
  if (*p == '.') {
    ++p;
    if (!parseFwVersionNum(p, out.patch)) return false;
  }
  if (*p == '-') {
    if (p[1] != 'r' || p[2] != 'c') return false;
    p += 3;
    if (!parseFwVersionNum(p, out.rc)) return false;
    out.hasRc = true;
  }
  return *p == '\0';
}

// Returns <0 if a older than b, >0 if a newer than b, 0 if equal or either side malformed.
// Numeric components compare numerically (v16.10 > v16.9); release > prerelease (v16.21 > v16.21-rc2);
// two prereleases compare by rc number (v16.21-rc2 > v16.21-rc1). PATCH defaults to 0 (v16.21 == v16.21.0).
inline int compareFwVersion(const char* a, const char* b) {
  FwVersionParts x{0, 0, 0, 0, false}, y{0, 0, 0, 0, false};
  if (!parseFwVersion(a, x) || !parseFwVersion(b, y)) return 0;
  if (x.maj != y.maj) return x.maj < y.maj ? -1 : 1;
  if (x.min != y.min) return x.min < y.min ? -1 : 1;
  if (x.patch != y.patch) return x.patch < y.patch ? -1 : 1;
  if (x.hasRc != y.hasRc) return x.hasRc ? -1 : 1;
  if (x.hasRc && x.rc != y.rc) return x.rc < y.rc ? -1 : 1;
  return 0;
}

// Online OTA may install ONLY what is strictly newer than the running version.
inline bool isRemoteFwNewer(const char* latest, const char* cur) {
  return compareFwVersion(latest, cur) > 0;
}

}  // namespace gogo
