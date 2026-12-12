#include "leds.h"

#include <WiFi.h>

#include "config.h"
#include "net.h"

namespace {
volatile bool actOn = false;
volatile uint32_t actLastMs = 0;    // last activity edge; short bursts are stretched so they show
volatile uint32_t pulseUntil = 0;   // ledFlash / ledResult(true)
volatile uint32_t errorUntil = 0;   // ledResult(false)

constexpr uint32_t ACT_STRETCH_MS = 60;

// Active low: the PWM output is inverted, so duty 255 = off and 255 - level = on at `level`.
void setLed(int pin, uint8_t level, bool on) { analogWrite(pin, on ? 255 - level : 255); }
void setBlue(bool on) { setLed(pins::LED_BLUE, LED_BLUE_LEVEL, on); }
void setGreen(bool on) { setLed(pins::LED_GREEN, LED_GREEN_LEVEL, on); }

bool before(uint32_t until, uint32_t now) { return static_cast<int32_t>(until - now) > 0; }

bool blueState(uint32_t now) {
  if (WiFi.isConnected()) return now % 2000 < 1000;  // slow blink, 0.5 Hz
  if (netPortalActive()) {                            // double blink every 1.5 s
    uint32_t t = now % 1500;
    return t < 120 || (t >= 250 && t < 370);
  }
  return now % 250 < 125;  // connecting: fast blink, 4 Hz
}

bool greenState(uint32_t now) {
  if (before(errorUntil, now)) return now % 160 < 80;  // failed: fast blink
  if (before(pulseUntil, now)) return true;
  return actOn || now - actLastMs < ACT_STRETCH_MS;
}
}  // namespace

void ledsBegin() {
  // analogWrite's default 1 kHz PWM is far above visible flicker.
  setBlue(true);
  setGreen(false);
  delay(500);
  setBlue(false);
  setGreen(true);
  delay(500);
  setGreen(false);
}

void ledsLoop() {
  uint32_t now = millis();
  // analogWrite only when the state changes: it reconfigures the PWM channel each call.
  static int8_t blue = -1, green = -1;
  bool b = blueState(now), g = greenState(now);
  if (b != blue) setBlue(blue = b);
  if (g != green) setGreen(green = g);
}

void activityLed(bool on) {
  actOn = on;
  actLastMs = millis();
}

void ledFlash(uint32_t ms) { pulseUntil = millis() + ms; }

void ledResult(bool ok) {
  uint32_t now = millis();
  if (ok) {
    errorUntil = now;
    pulseUntil = now + 2000;
  } else {
    pulseUntil = now;
    errorUntil = now + 3000;
  }
}
