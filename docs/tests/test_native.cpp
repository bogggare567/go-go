// Native host tests for firmware logic that ships on the device.
// Compiles the production header validation.h directly with g++ - no Arduino mocks.
#include "../../validation.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;
static int totalChecks = 0;

static void check(const char* name, bool cond) {
  ++totalChecks;
  std::printf("  %s  %s\n", cond ? "ok  " : "FAIL", name);
  if (!cond) ++failures;
}

static std::string readFile(const std::string& path) {
  std::ifstream in(path.c_str(), std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

int main(int argc, char** argv) {
  std::string root = ".";
  if (argc > 1) root = argv[1];

  std::printf("IPv4 validation (strict)\n");
  check("accepts 192.168.1.100", gogo::isValidIPv4("192.168.1.100"));
  check("accepts 0.0.0.0 and 255.255.255.255",
        gogo::isValidIPv4("0.0.0.0") && gogo::isValidIPv4("255.255.255.255"));
  check("rejects >255 octet (256.1.1.1)", !gogo::isValidIPv4("256.1.1.1") && !gogo::isValidIPv4("192.168.1.256"));
  check("rejects trailing garbage (1.2.3.4abc)", !gogo::isValidIPv4("1.2.3.4abc") && !gogo::isValidIPv4("192.168.1.1abc"));
  check("rejects 5th octet (1.2.3.4.5)", !gogo::isValidIPv4("1.2.3.4.5"));
  check("rejects trailing space", !gogo::isValidIPv4("192.168.1.1 "));
  check("rejects leading space ( 1.2.3.4)", !gogo::isValidIPv4(" 1.2.3.4") && !gogo::isValidIPv4(" 192.168.1.1"));
  check("rejects leading plus sign (+1.2.3.4)", !gogo::isValidIPv4("+1.2.3.4"));
  check("rejects negative octet", !gogo::isValidIPv4("192.168.-1.1"));
  check("rejects leading-zero octet 01", !gogo::isValidIPv4("01.2.3.4") && !gogo::isValidIPv4("192.168.001.1"));
  check("rejects missing octet (1.2.3)", !gogo::isValidIPv4("1.2.3"));
  check("rejects trailing dot", !gogo::isValidIPv4("192.168.1."));
  check("rejects double dot (1..3.4)", !gogo::isValidIPv4("1..3.4"));
  check("rejects empty / null", !gogo::isValidIPv4("") && !gogo::isValidIPv4(nullptr));

  std::printf("Port & integer text validation\n");
  check("accepts 53000 and bounds 1..65535",
        gogo::isValidPortText("53000") && gogo::isValidPortText("1") && gogo::isValidPortText("65535"));
  check("rejects port 0 and 65536", !gogo::isValidPortText("0") && !gogo::isValidPortText("65536"));
  check("rejects '12abc' and '53000abc'", !gogo::isValidPortText("12abc") && !gogo::isValidPortText("53000abc"));
  check("rejects empty, negative and signed ports",
        !gogo::isValidPortText("") && !gogo::isValidPortText("-1") && !gogo::isValidPortText("+53000") &&
        !gogo::isValidPortText(" 53000") && !gogo::isValidPortText(nullptr));
  long lv = 0;
  check("parseLongStrict rejects overflow, signs and tails",
        !gogo::parseLongStrict("999999999999999999999", 0, 999999999L, &lv) &&
        !gogo::parseLongStrict("-1", -5, 5, &lv) &&
        !gogo::parseLongStrict("12abc", 0, 20, &lv) &&
        !gogo::parseLongStrict("", 0, 20, &lv));
  check("parseLongStrict enforces range bounds", !gogo::parseLongStrict("99", 0, 3, &lv) &&
        gogo::parseLongStrict("3", 0, 3, &lv) && lv == 3);

  std::printf("OSC address validation\n");
  check("accepts /go and /panic and /cue/1/go",
        gogo::isValidOscAddress("/go") && gogo::isValidOscAddress("/panic") && gogo::isValidOscAddress("/cue/1/go"));
  check("rejects missing leading slash ('go')", !gogo::isValidOscAddress("go"));
  check("rejects bare slash, empty and spaces",
        !gogo::isValidOscAddress("/") && !gogo::isValidOscAddress("") && !gogo::isValidOscAddress("/go now") &&
        !gogo::isValidOscAddress("/go\n"));
  check("rejects OSC wildcard chars", !gogo::isValidOscAddress("/cue/*") && !gogo::isValidOscAddress("/go?x"));
  check("rejects >31 char address (32 chars)", !gogo::isValidOscAddress("/1234567890123456789012345678901") &&
        gogo::isValidOscAddress("/123456789012345678901234567890") &&  // 31 chars fits with NUL
        !gogo::isValidOscAddress("/123456789012345678901234567890123"));
  check("exact 31-char boundary fits 32-byte config buffer",
        std::strlen("/123456789012345678901234567890") == 31 &&
        gogo::isValidOscAddress("/123456789012345678901234567890", 32) &&
        !gogo::isValidOscAddress("/1234567890123456789012345678901", 32));

  std::printf("Mode / output / keycode bounds\n");
  check("mode bounds 0..3 (mode=99 rejected)",
        gogo::isValidMode(0) && gogo::isValidMode(3) &&
        !gogo::isValidMode(-1) && !gogo::isValidMode(4) && !gogo::isValidMode(99) && !gogo::isValidMode(255));
  check("output bounds 0..1", gogo::isValidOutput(0) && gogo::isValidOutput(1) && !gogo::isValidOutput(2) && !gogo::isValidOutput(-1));
  check("keycode rejects 0, accepts Space 0x2C, rejects >0xE7",
        !gogo::isValidKeyCode(0) && gogo::isValidKeyCode(0x2C) && gogo::isValidKeyCode(0xE7) && !gogo::isValidKeyCode(0xE8));

  std::printf("Region grid counts & new-region channel bounds\n");
  struct Span { float from; float to; uint8_t want; } spans[] = {
    {863.0f, 870.0f, 35}, {864.0f, 870.0f, 30}, {902.0f, 928.0f, 130}, {915.0f, 928.0f, 65},
    {920.0f, 925.0f, 25}, {865.0f, 867.0f, 10}, {920.9f, 923.3f, 11}, {470.0f, 490.0f, 99},
  };
  bool spansOk = true;
  for (const auto& s : spans) {
    if (gogo::gridCountForSpan(s.from, s.to) != s.want) spansOk = false;
  }
  check("gridCountForSpan matches firmware grids for all 8 regions", spansOk);
  check("IN865 grid (10 ch) rejects chan=10 while EU868 grid (35 ch) allows it",
        10 < gogo::gridCountForSpan(863.0f, 870.0f) && !(10 < gogo::gridCountForSpan(865.0f, 867.0f)));
  check("max grid count never exceeds 255", gogo::gridCountForSpan(100.0f, 2000.0f) == 255);

  std::printf("OTA manifest URL allowlist (exact host)\n");
  check("allows soundkorb.ru and www.soundkorb.ru https URLs",
        gogo::isAllowedOtaUrl("https://soundkorb.ru/firmware/go-go/go-go.bin") &&
        gogo::isAllowedOtaUrl("https://www.soundkorb.ru/firmware/go-go/go-go.bin"));
  check("allows project GitHub raw / release URL",
        gogo::isAllowedOtaUrl("https://raw.githubusercontent.com/bogggare567/go-go/main/firmware/go-go.bin") &&
        gogo::isAllowedOtaUrl("https://github.com/bogggare567/go-go/releases/download/v16.20/go-go.bin"));
  check("rejects plain http", !gogo::isAllowedOtaUrl("http://soundkorb.ru/firmware/go-go.bin"));
  check("rejects arbitrary https host (SSRF)", !gogo::isAllowedOtaUrl("https://evil.example/fw.bin"));
  check("rejects lookalike host suffix soundkorb.ru.evil.com",
        !gogo::isAllowedOtaUrl("https://soundkorb.ru.evil.com/firmware/go-go.bin") &&
        !gogo::isAllowedOtaUrl("https://soundkorb.ru.evil.example/firmware/go-go.bin"));
  check("rejects userinfo @ spoof and non-default ports",
        !gogo::isAllowedOtaUrl("https://soundkorb.ru@evil.com/fw.bin") &&
        !gogo::isAllowedOtaUrl("https://evil.com@soundkorb.ru.evil.com/fw.bin") &&
        !gogo::isAllowedOtaUrl("https://soundkorb.ru:8443/firmware/go-go.bin"));
  check("rejects foreign GitHub repo path and empty/null url",
        !gogo::isAllowedOtaUrl("https://raw.githubusercontent.com/other/repo/main/x.bin") &&
        !gogo::isAllowedOtaUrl("https://raw.githubusercontent.com/bogggare567/go-go.evil/x.bin") &&
        !gogo::isAllowedOtaUrl("") && !gogo::isAllowedOtaUrl(nullptr));
  check("rejects URLs with spaces or control characters",
        !gogo::isAllowedOtaUrl("https://soundkorb.ru/firmware/go go.bin") &&
        !gogo::isAllowedOtaUrl("https://soundkorb.ru/firmware/go-go.bin\n"));

  std::printf("JSON manifest parser (whitespace, escapes, exact key tokens)\n");
  const char* pretty = "{\n  \"version\": \"v16.20\",\n  \"url\" : \"https://soundkorb.ru/firmware/go-go/go-go.bin\",\n  \"size\": 1700000,\n  \"sha256\": \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n}\n";
  char buf[256];
  check("parses pretty-printed version with spaces",
        gogo::jsonGetString(pretty, "version", buf, sizeof(buf)) && std::strcmp(buf, "v16.20") == 0);
  check("parses url with space before colon",
        gogo::jsonGetString(pretty, "url", buf, sizeof(buf)) && std::strcmp(buf, "https://soundkorb.ru/firmware/go-go/go-go.bin") == 0);
  check("parses sha256", gogo::jsonGetString(pretty, "sha256", buf, sizeof(buf)) && gogo::isSha256Hex(buf));
  unsigned long sz = 0;
  check("parses numeric size", gogo::jsonGetUint(pretty, "size", &sz) && sz == 1700000);
  check("tabs/CR/newlines around ':' and value all work",
        gogo::jsonGetString("{\r\n\t\"version\"\t:\r\n\"v2\"\t}", "version", buf, sizeof(buf)) && std::strcmp(buf, "v2") == 0);
  check("compact JSON also parses", gogo::jsonGetString("{\"version\":\"v1\"}", "version", buf, sizeof(buf)) && std::strcmp(buf, "v1") == 0);
  check("does not match substring/prefix keys (versionName, app_version)",
        !gogo::jsonGetString("{\"versionName\":\"x\",\"app_version\":\"y\"}", "version", buf, sizeof(buf)) && buf[0] == '\0');
  check("does not match value text {\"note\":\"version\":\"oops\"}",
        !gogo::jsonGetString("{\"note\":\"version\":\"oops\"}", "version", buf, sizeof(buf)));
  check("ignores escaped \\\"version\\\":\\\"v2\\\" inside neighbor value",
        gogo::jsonGetString("{\"notes\":\"say \\\"version\\\":\\\"v2\\\" now\",\"version\":\"v1\"}", "version", buf, sizeof(buf)) &&
        std::strcmp(buf, "v1") == 0);
  check("neighbor string with \\u escape before version key never desyncs parser",
        gogo::jsonGetString("{\"note\":\"caf\\u00e9 \\\"x\\\"\",\"version\":\"v3\"}", "version", buf, sizeof(buf)) &&
        std::strcmp(buf, "v3") == 0);
  check("ignores nested object version before top-level version",
        gogo::jsonGetString("{\"meta\":{\"version\":\"bad\"},\"version\":\"good\"}", "version", buf, sizeof(buf)) &&
        std::strcmp(buf, "good") == 0);
  check("decodes escaped quotes and backslashes in value",
        gogo::jsonGetString("{\"notes\":\"say \\\"go\\\" C:\\\\tmp\"}", "notes", buf, sizeof(buf)) &&
        std::strcmp(buf, "say \"go\" C:\\tmp") == 0);
  check("missing key returns false and clears out",
        (std::strcpy(buf, "stale"), !gogo::jsonGetString(pretty, "missing", buf, sizeof(buf)) && buf[0] == '\0'));
  check("non-string value returns false and clears out",
        (std::strcpy(buf, "stale"), !gogo::jsonGetString("{\"version\":123}", "version", buf, sizeof(buf)) && buf[0] == '\0'));
  check("unterminated string returns false without OOB",
        !gogo::jsonGetString("{\"version\":\"v1", "version", buf, sizeof(buf)) && buf[0] == '\0');
  check("truncated JSON missing closing brace rejected",
        !gogo::jsonGetString("{\"version\":\"v1\"", "version", buf, sizeof(buf)) && buf[0] == '\0');
  check("bad escape \\q returns false and clears out",
        !gogo::jsonGetString("{\"version\":\"v\\q\"}", "version", buf, sizeof(buf)) && buf[0] == '\0');
  check("trailing backslash before NUL returns false without OOB",
        !gogo::jsonGetString("{\"version\":\"v\\", "version", buf, sizeof(buf)) && buf[0] == '\0');
  check("null arguments and zero buffer size are safe",
        !gogo::jsonGetString(nullptr, "version", buf, sizeof(buf)) &&
        !gogo::jsonGetString(pretty, nullptr, buf, sizeof(buf)) &&
        !gogo::jsonGetString(pretty, "version", buf, 0) && !gogo::jsonGetString(pretty, "version", nullptr, 16));
  char tiny[4] = {0};
  check("refuses silent truncation into tiny buffer and clears it",
        (std::memset(tiny, 'x', sizeof(tiny)), !gogo::jsonGetString(pretty, "version", tiny, sizeof(tiny)) && tiny[0] == '\0'));
  char exact[7];
  check("exact-fit buffer (6 chars + NUL) succeeds",
        gogo::jsonGetString(pretty, "version", exact, sizeof(exact)) && std::strcmp(exact, "v16.20") == 0);
  check("jsonGetUint overflow rejected", !(sz = 123, gogo::jsonGetUint("{\"size\":99999999999999999999999}", "size", &sz)));

  std::printf("Firmware OTA semver comparison (strict newer-only rule)\n");
  check("latest v16.20 is NOT newer than cur v16.21-rc2 (downgrade blocked)",
        gogo::compareFwVersion("v16.20", "v16.21-rc2") < 0 &&
        !gogo::isRemoteFwNewer("v16.20", "v16.21-rc2"));
  check("latest v16.22 IS newer than cur v16.20 (stable upgrade allowed)",
        gogo::compareFwVersion("v16.22", "v16.20") > 0 &&
        gogo::isRemoteFwNewer("v16.22", "v16.20"));
  check("latest v16.20 equals cur v16.20 (not newer -> no OTA install)",
        gogo::compareFwVersion("v16.20", "v16.20") == 0 &&
        !gogo::isRemoteFwNewer("v16.20", "v16.20"));
  check("latest v16.21-rc2 IS newer than cur v16.21-rc1 (rc bump allowed)",
        gogo::compareFwVersion("v16.21-rc2", "v16.21-rc1") > 0 &&
        gogo::isRemoteFwNewer("v16.21-rc2", "v16.21-rc1"));
  check("release v16.21 IS newer than prerelease v16.21-rc2 (semver release > rc)",
        gogo::compareFwVersion("v16.21", "v16.21-rc2") > 0 &&
        gogo::isRemoteFwNewer("v16.21", "v16.21-rc2"));
  check("v16.21.0 release equals patch default and beats v16.21.0-rc2",
        gogo::compareFwVersion("v16.21", "v16.21.0") == 0 &&
        gogo::compareFwVersion("v16.21.0", "v16.21.0-rc2") > 0);
  check("prerelease v16.21-rc2 is NOT newer than release v16.21",
        gogo::compareFwVersion("v16.21-rc2", "v16.21") < 0 &&
        !gogo::isRemoteFwNewer("v16.21-rc2", "v16.21"));
  check("numeric compare not lexicographic (v16.10 > v16.9)",
        gogo::compareFwVersion("v16.10", "v16.9") > 0 &&
        gogo::isRemoteFwNewer("v16.10", "v16.9"));
  check("bare version without v prefix parses numerically",
        gogo::isRemoteFwNewer("16.20.1", "16.20"));
  const char* badLatest[] = {"", "v16.20beta", "v16.21-rc", "v16.20.1.2", "01.20", "v16.20 ", "9999999.1.0"};
  bool allBadBlocked = true;
  for (const char* bl : badLatest) {
    if (gogo::isRemoteFwNewer(bl, "v16.20")) allBadBlocked = false;
  }
  check("malformed/empty/null remote versions NEVER count as newer (fail closed)",
        allBadBlocked && !gogo::isRemoteFwNewer(nullptr, "v16.20") && !gogo::isRemoteFwNewer("v16.22", nullptr));

  std::printf("Real shipped files consistency\n");
  const std::string cfg = readFile(root + "/config.h");
  const std::string verJsonRaw = readFile(root + "/firmware/version.json");
  check("config.h exists and defines GOGO_VERSION", cfg.find("#define GOGO_VERSION \"") != std::string::npos);
  size_t vp = cfg.find("#define GOGO_VERSION \"");
  std::string codeVer = vp == std::string::npos ? "" : cfg.substr(vp + 22, cfg.find('"', vp + 22) - (vp + 22));
  check("config.h GOGO_VERSION is v16.21-rc2 and DEBUG_SERIAL is 0",
        codeVer == "v16.21-rc2" && cfg.find("#define DEBUG_SERIAL 0") != std::string::npos);
  char manifestVer[64] = {0};
  check("firmware/version.json is non-empty and version parses",
        !verJsonRaw.empty() && gogo::jsonGetString(verJsonRaw.c_str(), "version", manifestVer, sizeof(manifestVer)));
  std::printf("       code GOGO_VERSION = '%s', manifest version = '%s'\n", codeVer.c_str(), manifestVer);
  check("version.json keeps stable v16.20 and differs from candidate GOGO_VERSION", manifestVer == std::string("v16.20") && !codeVer.empty() && codeVer != manifestVer);
  char notesBuf[1024];
  check("version.json notes is non-empty honest string",
        gogo::jsonGetString(verJsonRaw.c_str(), "notes", notesBuf, sizeof(notesBuf)) && std::strlen(notesBuf) > 20 &&
        std::strstr(notesBuf, "Cyrillic-capable") == nullptr);
  char manifestUrl[256];
  check("version.json url is https://soundkorb.ru/firmware/go-go/go-go.bin and allowlisted",
        gogo::jsonGetString(verJsonRaw.c_str(), "url", manifestUrl, sizeof(manifestUrl)) &&
        std::strcmp(manifestUrl, "https://soundkorb.ru/firmware/go-go/go-go.bin") == 0 &&
        gogo::isAllowedOtaUrl(manifestUrl));
  check("version.json contains valid sha256",
        gogo::jsonGetString(verJsonRaw.c_str(), "sha256", buf, sizeof(buf)) && gogo::isSha256Hex(buf));

  // Also parse a compact (no whitespace) copy of the real version.json.
  std::string compact;
  bool inStr = false;
  bool esc = false;
  for (char ch : verJsonRaw) {
    if (inStr) {
      compact += ch;
      if (esc) esc = false;
      else if (ch == '\\') esc = true;
      else if (ch == '"') inStr = false;
    } else {
      if (ch == '"') { inStr = true; compact += ch; }
      else if (ch != ' ' && ch != '\n' && ch != '\r' && ch != '\t') compact += ch;
    }
  }
  char compactVer[64] = {0};
  check("real version.json re-serialized compact (no spaces) also parses",
        gogo::jsonGetString(compact.c_str(), "version", compactVer, sizeof(compactVer)) &&
        std::strcmp(compactVer, manifestVer) == 0);

  const std::string bin = readFile(root + "/firmware/go-go.bin");
  unsigned long manifestSize = 0;
  check("version.json size matches firmware/go-go.bin byte count",
        !bin.empty() && gogo::jsonGetUint(verJsonRaw.c_str(), "size", &manifestSize) && manifestSize == bin.size());

  std::printf("\n%s - %d of %d check(s) passed (%d failed)\n",
              failures ? "FAIL" : "OK", totalChecks - failures, totalChecks, failures);
  return failures ? 1 : 0;
}
