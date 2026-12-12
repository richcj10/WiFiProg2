#pragma once

// Starts the USB serial menu / command console.
void consoleBegin();

// Prints an asynchronous status line (e.g. Wi-Fi events) and redraws the current prompt.
void consoleNotify(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
