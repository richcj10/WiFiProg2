#include "term.h"

#include <WebSocketsServer.h>

#include "app.h"
#include "config.h"
#include "replay.h"

namespace {
WebSocketsServer ws(PORT_TERM);

volatile int8_t client = -1;   // WebSocket client number of the attached tab
volatile bool owns = false;    // terminal holds the UART lock
volatile uint32_t baud = 115200;
IPAddress peer;
String lastState;              // last state sent, so status is only sent on change
uint32_t lastTryMs = 0;

constexpr uint32_t BAUDS[] = {9600, 19200, 38400, 57600, 74880, 115200, 230400, 460800, 921600};

void sendStatus(const char* state, const String& msg, bool force = false) {
  if (client < 0) return;
  if (!force && lastState == state) return;
  lastState = state;
  String j = String("{\"state\":\"") + state + "\",\"baud\":" + baud + ",\"msg\":\"" + msg + "\"}";
  ws.sendTXT(client, j);
}

void release() {
  if (owns) {
    owns = false;
    replay::unlockUart();
  }
}

// Take the UART if it's free. Quiet when nothing changes.
void tryAcquire() {
  lastTryMs = millis();
  if (!replay::lockUartTerm()) {
    if (replay::busy()) sendStatus("waiting", "a replay is programming the target");
    else if (uartStats.busy) sendStatus("waiting", "esptool session from " + uartStats.peer.toString());
    else sendStatus("waiting", "the UART is busy");
    return;
  }
  owns = true;
  Serial1.updateBaudRate(baud);  // esptool / a replay may have changed it
  while (Serial1.available()) Serial1.read();
  sendStatus("open", "connected to the target UART");
}

void onEvent(uint8_t num, WStype_t type, uint8_t* data, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      if (client >= 0 && client != num) {
        ws.sendTXT(client, "{\"state\":\"closed\",\"baud\":0,\"msg\":\"opened in another tab\"}");
        ws.disconnect(client);
      }
      client = num;
      peer = ws.remoteIP(num);
      lastState = "";
      if (!owns) tryAcquire();
      else sendStatus("open", "connected to the target UART", true);
      break;
    case WStype_DISCONNECTED:
      if (num == client) {
        client = -1;
        release();
      }
      break;
    case WStype_BIN:
      if (num == client && owns && len) {
        Serial1.write(data, len);
        activityLed(true);
        activityLed(false);
      }
      break;
    case WStype_TEXT: {
      if (num != client) break;
      String cmd(reinterpret_cast<const char*>(data), len);
      if (cmd.startsWith("baud ")) {
        uint32_t b = cmd.substring(5).toInt();
        bool known = false;
        for (uint32_t k : BAUDS) known |= k == b;
        if (!known) break;
        baud = b;
        if (owns) Serial1.updateBaudRate(baud);
        String st = lastState;  // copy: sendStatus assigns lastState
        sendStatus(st.c_str(), owns ? "baud " + String(b) : "waiting for the UART", true);
      }
      break;
    }
    default:
      break;
  }
}

void termTask(void*) {
  ws.begin();
  ws.onEvent(onEvent);
  ws.enableHeartbeat(15000, 3000, 2);  // drop tabs that vanished without closing
  static uint8_t buf[1024];
  for (;;) {
    ws.loop();
    bool idle = true;
    if (client >= 0) {
      if (owns && replay::termShouldYield()) {
        release();
        sendStatus("paused", "ESP upload in progress; the terminal resumes when it's done");
        lastTryMs = millis();
      } else if (!owns && millis() - lastTryMs > 300) {
        tryAcquire();
      }
      if (owns) {
        int n = Serial1.available();
        if (n > 0) {
          idle = false;
          activityLed(true);
          n = Serial1.read(buf, min<int>(n, sizeof(buf)));
          ws.sendBIN(client, buf, n);
          activityLed(false);
        }
      }
    }
    delay(idle ? 5 : 1);
  }
}
}  // namespace

void termBegin() { xTaskCreatePinnedToCore(termTask, "term", 8192, nullptr, 2, nullptr, 1); }

TermStatus termStatus() {
  return {client >= 0, owns, client >= 0 ? peer.toString() : String(), baud};
}
