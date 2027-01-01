#pragma once
#include <Arduino.h>

// Wi-Fi management without reboots. All Wi-Fi work happens in netLoop() (Arduino loop task);
// the request functions are safe to call from other tasks (e.g. the serial console).
void netBegin();
void netLoop();

void netRequestConnect(const String& ssid, const String& pass);  // save + connect now
void netRequestForget();                                          // erase + start setup portal
void netRequestFallbackAp();  // switch to our own AP now (as if the saved network were unreachable)

bool netPortalActive();
bool netFallbackApActive();  // our own network FALLBACK_AP_SSID is up (saved network unreachable)
IPAddress netApIp();
bool netHasSavedNetwork();
String netSavedSsid();
