#pragma once
#include <Arduino.h>

class AvrIsp;

// Background "program a stored image" jobs, plus the locks that keep a replay and a live
// esptool/avrdude session from driving the same target pins at once.
namespace replay {
void begin(AvrIsp* isp);
bool start(uint32_t imageId, String& err);
bool busy();
String statusJson();  // {"state":"idle|running|ok|error", ...}

struct JobInfo {
  String state;  // idle, running, ok, error
  uint32_t id;
  String name;
  String msg;
  uint8_t pct;
  uint32_t elapsedMs;
  uint32_t endedAtMs;  // millis() when it finished, 0 while running/idle
};
JobInfo jobInfo();

bool lockUart();
void unlockUart();
// ESP uploads always win the UART: if the web terminal holds it, ask it to let go and
// wait (up to 1.5 s) for the lock. Used by the RFC2217 bridge and ESP replays.
bool lockUartTakeover();
// The web terminal's lock: it gives the UART up whenever termShouldYield() turns true.
bool lockUartTerm();
bool termOwnsUart();
bool termShouldYield();
bool lockIsp();
void unlockIsp();
}  // namespace replay
