#include "leds.h"

#include <WiFi.h>

#include "config.h"
#include "net.h"

namespace {
volatile bool actOn = false;
volatile uint32_t actLastMs = 0;    // last activity edge; short bursts are stretched so they show
volatile bool progOn = false;
volatile uint32_t progLastMs = 0;   // last programming edge; gaps between pages are bridged
volatile uint32_t pulseUntil = 0;   // ledFlash / ledResult(true)
volatile uint32_t errorUntil = 0;   // ledResult(false)
volatile int overrideMask = -1;     // ledOverride; -1 = normal status display

constexpr uint32_t ACT_STRETCH_MS = 60;
constexpr uint32_t PROG_STRETCH_MS = 500;

// PWM duty for `level` brightness, honouring each LED's polarity.
void setLed(int pin, uint8_t level, bool activeHigh, bool on) {
  uint8_t duty = on ? level : 0;
  analogWrite(pin, activeHigh ? duty : 255 - duty);
}
void setBlue(bool on, uint8_t level = LED_BLUE_LEVEL) { setLed(pins::LED_BLUE, level, LED_BLUE_ACTIVE_HIGH, on); }
void setGreen(bool on, uint8_t level = LED_GREEN_LEVEL) {
  setLed(pins::LED_GREEN, level, LED_GREEN_ACTIVE_HIGH, on);
}

bool before(uint32_t until, uint32_t now) { return static_cast<int32_t>(until - now) > 0; }

bool blueState(uint32_t now) {
  if (WiFi.isConnected()) {
    if (progOn || now - progLastMs < PROG_STRETCH_MS) return now % 100 < 50;  // programming: 10 Hz
    return true;                                                               // connected: solid
  }
  if (netFallbackApActive()) {  // own AP: on, with a short gap every second
    if (progOn || now - progLastMs < PROG_STRETCH_MS) return now % 100 < 50;
    return now % 1000 < 850;
  }
  if (netPortalActive()) {  // double blink every 1.5 s
    uint32_t t = now % 1500;
    return t < 120 || (t >= 250 && t < 370);
  }
  return now % 1000 < 500;  // connecting: 1 Hz blink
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
  if (overrideMask >= 0) {
    blue = green = -1;  // re-render once the override ends
    return;
  }
  bool b = blueState(now), g = greenState(now);
  if (b != blue) setBlue(blue = b);
  if (g != green) setGreen(green = g);
}

void activityLed(bool on) {
  actOn = on;
  actLastMs = millis();
}

void programmingLed(bool on) {
  progOn = on;
  progLastMs = millis();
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

void ledOverride(int mask) {
  overrideMask = mask;
  if (mask < 0) {
    // Hand GPIO12 back: vtarget drives it when enabled, otherwise leave it floating.
    if (!VTARGET_ENABLED) pinMode(pins::VTARGET_LED, INPUT);
    return;
  }
  setBlue(mask & LED_BIT_BLUE, 255);
  setGreen(mask & LED_BIT_GREEN, 255);
  digitalWrite(pins::VTARGET_LED, (mask & LED_BIT_12) == 0 ? !VTARGET_OUT_ACTIVE_HIGH : VTARGET_OUT_ACTIVE_HIGH);
  pinMode(pins::VTARGET_LED, OUTPUT);
}

bool ledOverrideActive() { return overrideMask >= 0; }
