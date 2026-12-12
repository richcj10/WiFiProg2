#pragma once
#include <Arduino.h>

// ESP-Prog-2 bridge ESP32-S3 pin map (from esp-usb-bridge sdkconfig.defaults.esp_prog2).
namespace pins {
// PROG header (target UART + auto-reset). RST/BOOT are open-drain, active low.
constexpr int UART_TX = 17;   // -> target RXD
constexpr int UART_RX = 18;   // <- target TXD
constexpr int TGT_RST = 21;   // -> target EN
constexpr int TGT_BOOT = 33;  // -> target IO0

// JTAG header, reused as AVR ISP (ICSP). Signal levels are 3.3 V.
constexpr int ISP_SCK = 5;    // JTAG TCK  -> AVR SCK
constexpr int ISP_RESET = 4;  // JTAG TMS  -> AVR RESET
constexpr int ISP_MOSI = 7;   // JTAG TDI  -> AVR MOSI
constexpr int ISP_MISO = 6;   // JTAG TDO  <- AVR MISO

// LEDs, active low. Colour per pin is not confirmed: at boot the blue LED lights first, then
// the green one. If the order is wrong, swap these two numbers.
constexpr int LED_BLUE = 34;   // Wi-Fi status
constexpr int LED_GREEN = 48;  // target activity / programming result
}  // namespace pins

// LED brightness when on, 1-255 (PWM duty).
constexpr uint8_t LED_BLUE_LEVEL = 20;
constexpr uint8_t LED_GREEN_LEVEL = 255;

namespace pins {

// Bridge S3 BOOT button. Hold 5 s at runtime to wipe Wi-Fi settings.
constexpr int BTN_BOOT = 0;
}  // namespace pins

constexpr const char* HOSTNAME = "espprog2";
constexpr const char* SETUP_AP_NAME = "ESP-Prog-2-Setup";
constexpr uint16_t PORT_RFC2217 = 4000;
constexpr uint16_t PORT_ISP = 328;
constexpr uint16_t PORT_TERM = 81;  // web terminal (WebSocket)

#include "leds.h"

// Pulse the ESP target's EN (optionally holding IO0 low, for its ROM bootloader).
// The caller decides whether the UART may be touched; this only drives the two lines.
void pulseEspTarget(bool bootloader);
