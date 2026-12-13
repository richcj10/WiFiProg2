#pragma once
#include <Arduino.h>

// Target power sense on pins::VTARGET (GPIO10, ADC1_CH9) through a resistor divider:
//   target VCC -- VTARGET_R_TOP -- GPIO10 -- VTARGET_R_BOTTOM -- GND
// Sampled continuously in the background and smoothed.
void vtargetBegin();
void vtargetLoop();            // call often from loop(); samples every 50 ms
uint32_t vtargetMillivolts();  // smoothed target voltage, mV
const char* vtargetLabel();    // "off", "1.8 V", "3.3 V", "5 V" or "?" (in between)
bool vtargetPowered();         // above VTARGET_ON_MV
bool vtargetIs5V();            // GPIO12 state: above VTARGET_5V_ON_MV (with hysteresis)
// Outputs: pins::VTARGET_OK_OUT (GPIO11) = powered, pins::VTARGET_5V_OUT (GPIO12) = 5 V target.
