#pragma once
#include <Arduino.h>

// Blue LED: Wi-Fi.   fast blink = connecting, slow blink = connected, double blink = setup portal
// Green LED: target. on/flicker = programming or serial traffic, 0.3 s flash = target reset,
//                    2 s solid = replay OK, 3 s fast blink = replay failed
// Both are active low. Pins are in config.h (pins::LED_BLUE / pins::LED_GREEN).
void ledsBegin();  // sets up the pins and runs the boot self-test: blue 0.5 s, then green 0.5 s
void ledsLoop();   // call often from loop(); renders both LEDs

void activityLed(bool on);  // green: live activity (safe from any task)
void ledFlash(uint32_t ms);  // green: solid for ms (e.g. a target reset)
void ledResult(bool ok);     // green: replay result
