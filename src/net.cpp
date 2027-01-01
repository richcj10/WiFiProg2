// Wi-Fi state machine. No reboots: connect, forget and the setup portal all happen live.
//
//   no saved network        -> setup portal (stays up until configured)
//   saved network           -> connect; after 20 s without success:
//                                FALLBACK_AP_ENABLED: run our own AP with all services, retry the
//                                saved network every minute while no one is joined to the AP
//                                otherwise: open the portal for 3 min, then try again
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

enum class State { Connecting, Connected, Portal, FallbackAp };
enum class Req : uint8_t { None, Connect, Forget, Ap };

WiFiManager wm;
State state = State::Connecting;
uint32_t stateSince = 0;
uint32_t lastRetry = 0;  // fallback AP: last attempt at the saved network
bool retrying = false;   // fallback AP: a retry is under way (only then does "connected" count)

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

void startFallbackAp() {
  WiFi.setAutoReconnect(false);  // reconnect attempts hop channels and would drop AP clients
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(FALLBACK_AP_SSID, FALLBACK_AP_PASS[0] ? FALLBACK_AP_PASS : nullptr);
  lastRetry = millis();
  retrying = false;
  enter(State::FallbackAp);
  consoleNotify("Wi-Fi: can't reach \"%s\". Own network \"%s\" is up: programmer at %s "
                "(rfc2217://%s:%u, net:%s:%u). Retrying the saved network every %lu s while no one is joined.",
                netSavedSsid().c_str(), FALLBACK_AP_SSID, WiFi.softAPIP().toString().c_str(),
                WiFi.softAPIP().toString().c_str(), PORT_RFC2217, WiFi.softAPIP().toString().c_str(), PORT_ISP,
                (unsigned long)(FALLBACK_RETRY_MS / 1000));
}

// Close the setup portal and/or the fallback AP and go back to plain station mode.
void stopPortal() {
  if (wm.getConfigPortalActive()) wm.stopConfigPortal();
  if (state == State::FallbackAp) WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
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
  } else if (r == Req::Ap) {
    stopPortal();
    startFallbackAp();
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
        if (FALLBACK_AP_ENABLED) startFallbackAp();
        else startPortal();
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

    case State::FallbackAp:
      if (up && retrying) {
        // Saved network is back. Keep the AP while someone is still using it.
        if (WiFi.softAPgetStationNum() == 0) {
          stopPortal();
          enter(State::Connecting);  // reports "connected" on the next pass
        }
      } else if (millis() - lastRetry > FALLBACK_RETRY_MS && WiFi.softAPgetStationNum() == 0) {
        lastRetry = millis();
        retrying = true;
        WiFi.begin();  // one attempt with the stored credentials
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

void netRequestFallbackAp() {
  portENTER_CRITICAL(&reqLock);
  req = Req::Ap;
  portEXIT_CRITICAL(&reqLock);
}

void netRequestForget() {
  portENTER_CRITICAL(&reqLock);
  req = Req::Forget;
  portEXIT_CRITICAL(&reqLock);
}

bool netPortalActive() { return state == State::Portal; }

bool netFallbackApActive() { return state == State::FallbackAp; }

IPAddress netApIp() { return WiFi.softAPIP(); }

bool netHasSavedNetwork() { return netSavedSsid().length() > 0; }

String netSavedSsid() {
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return String();
  char ssid[33] = {};
  memcpy(ssid, conf.sta.ssid, 32);
  return String(ssid);
}
