#pragma once
#include <Arduino.h>
#include <IPAddress.h>

#include "avr_isp.h"
#include "rfc2217.h"

// Objects and live session state shared between main.cpp and the web UI.
struct SessionStats {
  volatile bool busy = false;
  IPAddress peer;
  uint32_t sessions = 0;
};

extern AvrIsp isp;
extern Rfc2217Server bridge;
extern SessionStats uartStats;
extern SessionStats ispStats;
