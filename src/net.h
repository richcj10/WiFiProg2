#pragma once
#include <Arduino.h>

// Wi-Fi management without reboots. All Wi-Fi work happens in netLoop() (Arduino loop task);
// the request functions are safe to call from other tasks (e.g. the serial console).
void netBegin();
void netLoop();

void netRequestConnect(const String& ssid, const String& pass);  // save + connect now
void netRequestForget();                                          // erase + start setup portal

bool netPortalActive();
bool netHasSavedNetwork();
String netSavedSsid();
