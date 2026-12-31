// Host stub for the HTTP web server module (web_ui.cpp).
// The firmware logic loop only calls webLoop() (non-blocking HTTP poll) and the AP helpers.
// The real embedded HTML/JS panel and REST contract are tested separately in Chrome
// against a local HTTP mock built from the exact web_html.h bytes and web_ui.cpp JSON shapes.
#include "gogo.h"
#include "sim_runtime.h"

static bool s_webApActive = false;

void webLoop() { if (simRt().webLoopHook) simRt().webLoopHook(simRt().webLoopHookTag); }
void startWebSetup() { s_webApActive = true; }
void stopWebSetup() { s_webApActive = false; }
bool webApActive() { return s_webApActive; }
String webUrl() {
  if (webApActive()) return String("http://192.168.4.1");
  if (WiFi.status() == WL_CONNECTED) return String("http://") + WiFi.localIP().toString();
  return String("http://192.168.4.1");
}
String webApPass() { return String("password123"); }

void simSetWebApForTest(int active) {
  s_webApActive = active != 0;
  simRt().wifiStatus = s_webApActive ? WL_CONNECTED : simRt().wifiStatus;
  if (s_webApActive) simRt().wifiIp = "192.168.4.1";
}
