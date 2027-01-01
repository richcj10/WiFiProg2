#pragma once
#include <Arduino.h>

// ICSP wiring check, driven from the console ("isp ..."). Toggles the AVR ISP output lines
// (RESET = JTAG TMS, SCK = TCK, MOSI = TDI) in a background task so each can be followed
// with a meter, LED or scope through the level shifter to the target's ICSP header.
// An avrdude session stops any of this first and takes the pins back.
namespace ispdebug {
constexpr uint8_t LINE_RESET = 1, LINE_SCK = 2, LINE_MOSI = 4;

// Square wave on the lines in `mask` at `hz` (0.1-500). With several lines, RESET runs at hz,
// SCK at 2x and MOSI at 4x, so each one is recognisable.
void pulse(uint8_t mask, float hz);
void hold(uint8_t mask, bool high);  // drive the lines in `mask` steady high or low
void stop();                         // put all ISP lines back to idle (target running)
bool active();
int misoLevel();  // current level at GPIO6 (JTAG TDO), 0 or 1
}  // namespace ispdebug
