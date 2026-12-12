// Wi-Fi state machine. No reboots: connect, forget and the setup portal all happen live.
//
//   no saved network        -> setup portal (stays up until configured)
//   saved network           -> connect; after 20 s without success, open the portal for 3 min,
//                              then try the saved network again (router reboots, power cuts)
//   connected, link lost    -> auto-reconnect; same fallback as above
#include "net.h"

#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>

#include "config.h"
#include "console.h"

namespace {
constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;
constexpr uint16_t PORTAL_RETRY_S = 180;  // portal lifetime when a saved network exists

enum class State { Connecting, Connected, Portal };
enum class Req : uint8_t { None, Connect, Forget };

WiFiManager wm;
State state = State::Connecting;
uint32_t stateSince = 0;

portMUX_TYPE reqLock = portMUX_INITIALIZER_UNLOCKED;
Req req = Req::None;
char reqSsid[33];
char reqPass[65];

void enter(State s) {
  state = s;
  stateSince = millis();
}

void startPortal() {
  bool saved = netHasSavedNetwork();
  wm.setConfigPortalTimeout(saved ? PORTAL_RETRY_S : 0);
  wm.startConfigPortal(SETUP_AP_NAME);  // non-blocking: returns at once, runs via wm.process()
  enter(State::Portal);
  if (saved) {
    consoleNotify("Wi-Fi: can't reach \"%s\". Setup portal \"%s\" open for %u s, then retrying.",
                  netSavedSsid().c_str(), SETUP_AP_NAME, PORTAL_RETRY_S);
  } else {
    consoleNotify("Wi-Fi: no network saved. Use the menu, or join \"%s\" (192.168.4.1).", SETUP_AP_NAME);
  }
}

void stopPortal() {
  if (wm.getConfigPortalActive()) wm.stopConfigPortal();
  WiFi.mode(WIFI_STA);
}

void connectSaved() {
  WiFi.mode(WIFI_STA);
  WiFi.begin();  // uses the credentials stored in flash
  enter(State::Connecting);
}

void handleRequest() {
  Req r;
  char ssid[33], pass[65];
  portENTER_CRITICAL(&reqLock);
  r = req;
  req = Req::None;
  memcpy(ssid, reqSsid, sizeof(ssid));
  memcpy(pass, reqPass, sizeof(pass));
  portEXIT_CRITICAL(&reqLock);

  if (r == Req::Connect) {
    stopPortal();
    WiFi.disconnect();
    WiFi.persistent(true);
    WiFi.begin(ssid, pass[0] ? pass : nullptr);  // saves to flash
    memset(pass, 0, sizeof(pass));
    enter(State::Connecting);
    consoleNotify("Wi-Fi: connecting to \"%s\"...", ssid);
  } else if (r == Req::Forget) {
    stopPortal();
    WiFi.disconnect(false, true);  // drop the link and erase the stored network
    wifi_config_t empty = {};
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    esp_wifi_set_config(WIFI_IF_STA, &empty);
    consoleNotify("Wi-Fi: saved network erased.");
    startPortal();
  }
}
}  // namespace

void netBegin() {
  WiFi.persistent(true);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  wm.setDebugOutput(false);
  wm.setConfigPortalBlocking(false);
  wm.setBreakAfterConfig(true);
  if (netHasSavedNetwork()) {
    connectSaved();
  } else {
    startPortal();
  }
}

void netLoop() {
  if (req != Req::None) handleRequest();

  bool up = WiFi.isConnected();
  switch (state) {
    case State::Connecting:
      if (up) {
        enter(State::Connected);
        WiFi.setSleep(false);  // lower latency for the bridges
        consoleNotify("Wi-Fi: connected to \"%s\", IP %s (http://%s.local/)", WiFi.SSID().c_str(),
                      WiFi.localIP().toString().c_str(), HOSTNAME);
      } else if (millis() - stateSince > CONNECT_TIMEOUT_MS) {
        consoleNotify("Wi-Fi: could not connect to \"%s\" (wrong password or out of range?)",
                      netSavedSsid().c_str());
        startPortal();
      }
      break;

    case State::Connected:
      if (!up) {
        consoleNotify("Wi-Fi: link lost, reconnecting...");
        enter(State::Connecting);  // auto-reconnect is running
      }
      break;

    case State::Portal:
      wm.process();
      if (WiFi.isConnected() && (WiFi.getMode() & WIFI_STA)) {
        // Credentials entered in the web portal worked.
        stopPortal();
        enter(State::Connecting);  // reports "connected" on the next pass
      } else if (!wm.getConfigPortalActive()) {
        // Portal timed out: try the saved network again (or reopen if there is none).
        if (netHasSavedNetwork()) connectSaved();
        else startPortal();
      }
      break;
  }
}

void netRequestConnect(const String& ssid, const String& pass) {
  portENTER_CRITICAL(&reqLock);
  strlcpy(reqSsid, ssid.c_str(), sizeof(reqSsid));
  strlcpy(reqPass, pass.c_str(), sizeof(reqPass));
  req = Req::Connect;
  portEXIT_CRITICAL(&reqLock);
}

void netRequestForget() {
  portENTER_CRITICAL(&reqLock);
  req = Req::Forget;
  portEXIT_CRITICAL(&reqLock);
}

bool netPortalActive() { return state == State::Portal; }

bool netHasSavedNetwork() { return netSavedSsid().length() > 0; }

String netSavedSsid() {
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return String();
  char ssid[33] = {};
  memcpy(ssid, conf.sta.ssid, 32);
  return String(ssid);
}
