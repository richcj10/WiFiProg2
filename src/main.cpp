// ESP-Prog-2 Wi-Fi programmer
//   tcp/4000  RFC2217 serial bridge  -> esptool --port rfc2217://espprog2.local:4000
//   tcp/328   STK500v1 AVR ISP       -> avrdude -c arduino -P net:espprog2.local:328
//   tcp/80    web page: status, stored images, replay programming, uploads
//   tcp/81    web terminal (WebSocket) for the target UART, used by the page's Terminal tab
//
// Everything flashed through the bridge or the ISP is recorded to the on-board image
// store (LittleFS) and can be programmed again from the web page without a PC toolchain.
//
// First boot: open the USB serial port (115200) and press Enter for the setup menu,
// or join the "ESP-Prog-2-Setup" Wi-Fi network and pick your network.
// Hold the BOOT button for 5 s to forget the saved network (opens the setup portal).
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

#include "app.h"
#include "config.h"
#include "console.h"
#include "net.h"
#include "replay.h"
#include "store.h"
#include "term.h"
#include "vtarget.h"
#include "display.h"
#include "isp_debug.h"
#include "web.h"

AvrIsp isp;
Rfc2217Server bridge;
SessionStats uartStats;
SessionStats ispStats;

namespace {
WebServer web(80);

// Accepts one client at a time on `port` and hands it to `serve`. While a replay owns the
// target (lock taken), new clients are turned away.
template <typename Serve>
void sessionLoop(uint16_t port, SessionStats& stats, bool (*lock)(), void (*unlock)(), const char* tag,
                 Serve serve) {
  WiFiServer server(port);
  server.begin();
  server.setNoDelay(true);
  for (;;) {
    WiFiClient client = server.available();
    if (!client) {
      delay(10);
      continue;
    }
    if (!lock()) {
      consoleNotify("[%s] refused %s: a replay is programming the target", tag,
                    client.remoteIP().toString().c_str());
      client.stop();
      continue;
    }
    stats.peer = client.remoteIP();
    stats.busy = true;
    stats.sessions++;
    serve(client);
    client.stop();
    stats.busy = false;
    unlock();
  }
}

void uartTask(void*) {
  sessionLoop(PORT_RFC2217, uartStats, replay::lockUartTakeover, replay::unlockUart, "uart",
              [](WiFiClient& c) { bridge.serve(c); });
}

void ispTask(void*) {
  sessionLoop(PORT_ISP, ispStats, replay::lockIsp, replay::unlockIsp, "isp",
              [](WiFiClient& c) {
                if (ispdebug::active()) ispdebug::stop();  // avrdude takes the pins back from a wiring test
                isp.serve(c);
              });
}

void checkWipeButton() {
  static uint32_t pressedAt = 0;
  static bool fired = false;
  if (digitalRead(pins::BTN_BOOT) == LOW) {
    if (!pressedAt) {
      pressedAt = millis();
      displayWake();  // a short press wakes the screen
    }
    if (!fired && millis() - pressedAt > 5000) {
      fired = true;
      netRequestForget();
    }
  } else {
    pressedAt = 0;
    fired = false;
  }
}

// Services that need the home network. The web page shares port 80 with the setup
// portal, so it only runs while connected and the portal is closed.
void updateServices() {
  static bool webUp = false;
  static bool mdnsUp = false;
  bool online = (WiFi.isConnected() || netFallbackApActive()) && !netPortalActive();
  if (online && !mdnsUp) {
    MDNS.begin(HOSTNAME);
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("rfc2217", "tcp", PORT_RFC2217);
    MDNS.addService("avrisp", "tcp", PORT_ISP);
    configTime(0, 0, "pool.ntp.org", "time.google.com");  // UTC timestamps for stored images
    mdnsUp = true;
  }
  if (online && !webUp) {
    web.begin();
    webUp = true;
  } else if (!online && webUp) {
    web.stop();
    webUp = false;
  }
  if (webUp) web.handleClient();
}
}  // namespace

void pulseEspTarget(bool bootloader) {
  ledFlash(300);
  digitalWrite(pins::TGT_BOOT, bootloader ? LOW : HIGH);
  digitalWrite(pins::TGT_RST, LOW);
  delay(100);
  digitalWrite(pins::TGT_RST, HIGH);
  delay(50);
  digitalWrite(pins::TGT_BOOT, HIGH);
}

void setup() {
  Serial.setTxBufferSize(4096);  // whole menu fits; must be set before begin()
  Serial.begin(115200);
  Serial.setTxTimeoutMs(50);  // brief wait when the buffer is full, never hang without a host

  ledsBegin();
  vtargetBegin();
  displayBegin();
  pinMode(pins::BTN_BOOT, INPUT_PULLUP);

  bridge.begin();
  isp.begin();
  consoleBegin();  // USB serial menu, available at all times
  if (!store::begin()) consoleNotify("Image store: LittleFS mount failed, recording disabled.");
  replay::begin(&isp);
  netBegin();  // connects to the saved network or opens the setup portal; never blocks

  webInit(web);
  xTaskCreatePinnedToCore(uartTask, "uart", 8192, nullptr, 3, nullptr, 1);
  xTaskCreatePinnedToCore(ispTask, "isp", 8192, nullptr, 2, nullptr, 1);
  termBegin();
}

void loop() {
  netLoop();
  updateServices();
  checkWipeButton();
  ledsLoop();
  vtargetLoop();
  displayLoop();
  delay(2);
}
