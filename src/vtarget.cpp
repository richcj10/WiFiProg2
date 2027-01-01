#include "vtarget.h"

#include "config.h"

namespace {
volatile uint32_t mv = 0;
float avg = -1;
uint32_t lastMs = 0;
volatile bool okOut = false;  // target powered: GPIO12 LED
volatile bool hiOut = false;  // 5 V target (no output pin)

void writeOut(int pin, bool on) { digitalWrite(pin, on == VTARGET_OUT_ACTIVE_HIGH ? HIGH : LOW); }

void updateOutputs() {
  uint32_t v = mv;
  if (!okOut && v >= VTARGET_ON_MV) okOut = true;
  else if (okOut && v < VTARGET_OFF_MV) okOut = false;
  if (!hiOut && v >= VTARGET_5V_ON_MV) hiOut = true;
  else if (hiOut && v < VTARGET_5V_OFF_MV) hiOut = false;
  if (ledOverrideActive()) return;  // console LED test owns GPIO12
  // GPIO12 LED: off = unpowered, 1 Hz blink = 3.3 V target, 4 Hz blink = 5 V target,
  // solid = powered at some other level (e.g. 1.8 V). Called every 50 ms, fine for 4 Hz.
  uint32_t now = millis();
  bool led = false;
  if (hiOut) led = now % 250 < 125;
  else if (okOut && v >= 2900 && v <= 3600) led = now % 1000 < 500;
  else led = okOut;
  writeOut(pins::VTARGET_LED, led);
}

uint32_t readOnce() {
  // analogReadMilliVolts applies the chip's eFuse calibration.
  uint32_t pin = analogReadMilliVolts(pins::VTARGET);
  return static_cast<uint32_t>(static_cast<uint64_t>(pin) * (VTARGET_R_TOP + VTARGET_R_BOTTOM) / VTARGET_R_BOTTOM);
}
}  // namespace

void vtargetBegin() {
  if (!VTARGET_ENABLED) return;  // hardware not fitted: leave GPIO10/12 alone
  pinMode(pins::VTARGET, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(pins::VTARGET, ADC_11db);  // 0 to ~3.1 V at the pin
  avg = readOnce();
  mv = avg;
  writeOut(pins::VTARGET_LED, false);
  pinMode(pins::VTARGET_LED, OUTPUT);
  updateOutputs();
}

void vtargetLoop() {
  if (!VTARGET_ENABLED) return;
  if (millis() - lastMs < 50) return;
  lastMs = millis();
  uint32_t v = readOnce();
  // Follow big steps (power on/off) at once, smooth small noise.
  if (fabsf(v - avg) > 300) avg = v;
  else avg += (v - avg) * 0.2f;
  mv = static_cast<uint32_t>(avg + 0.5f);
  updateOutputs();
}

uint32_t vtargetMillivolts() { return mv; }

bool vtargetPowered() { return okOut; }

bool vtargetIs5V() { return hiOut; }

const char* vtargetLabel() {
  uint32_t v = mv;
  if (v < VTARGET_ON_MV) return "off";
  if (v >= 1650 && v <= 1950) return "1.8 V";
  if (v >= 2900 && v <= 3600) return "3.3 V";
  if (v >= 4500 && v <= 5500) return "5 V";
  return "?";
}
