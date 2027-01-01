#pragma once
#include <Arduino.h>

// Blue LED (GPIO11): Wi-Fi + programming. solid = connected, 10 Hz blink = programming a target
//                   (esptool flash write, avrdude ISP, replay), 1 Hz blink = connecting,
//                   double blink = setup portal, on with a short gap each second = own AP
// Green LED: target. on/flicker = programming or serial traffic, 0.3 s flash = target reset,
//                    2 s solid = replay OK, 3 s fast blink = replay failed
// Pins and polarity are in config.h (pins::LED_BLUE / pins::LED_GREEN, LED_*_ACTIVE_HIGH).
void ledsBegin();  // sets up the pins and runs the boot self-test: blue 0.5 s, then green 0.5 s
void ledsLoop();   // call often from loop(); renders both LEDs

void activityLed(bool on);     // green: live activity (safe from any task)
void programmingLed(bool on);  // blue: a target is being programmed (safe from any task)
void ledFlash(uint32_t ms);  // green: solid for ms (e.g. a target reset)
void ledResult(bool ok);     // green: replay result

// Test override from the console, at full brightness: bit0 = blue, bit1 = green,
// bit2 = GPIO12 (target-power LED). Pass -1 to return all three to normal.
constexpr int LED_BIT_BLUE = 1, LED_BIT_GREEN = 2, LED_BIT_12 = 4;
void ledOverride(int mask);
bool ledOverrideActive();  // vtarget leaves GPIO12 alone while this is true
