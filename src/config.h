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
constexpr int ISP_RESET = 4;  // JTAG TMS  -> AVR RESET (through a FET, see ISP_RESET_VIA_FET)
constexpr int ISP_MOSI = 7;   // JTAG TDI  -> AVR MOSI
constexpr int ISP_MISO = 6;   // JTAG TDO  <- AVR MISO

// SSD1306 128x32 OLED on the header's I2C pins.
constexpr int OLED_SCL = 1;
constexpr int OLED_SDA = 2;

// Target power sense (ADC1_CH9; ADC1 keeps working while Wi-Fi is on).
// Divider: target VCC -- R_TOP -- GPIO10 -- R_BOTTOM -- GND. Keep GPIO10 below ~3.1 V.
constexpr int VTARGET = 10;
// Target-power LED, driven from the VTARGET reading: off = unpowered, 1 Hz blink = 3.3 V,
// 4 Hz blink = 5 V, solid = powered at another level (e.g. 1.8 V).
constexpr int VTARGET_LED = 12;

// LEDs. At boot the blue LED lights first, then the green one.
constexpr int LED_BLUE = 11;   // Wi-Fi status + programming (blue, confirmed; GPIO34 no longer used)
constexpr int LED_GREEN = 48;  // target activity / programming result (colour not confirmed)
}  // namespace pins

// AVR RESET wiring. true: TMS drives an N-FET gate that pulls the AVR's RESET low, so TMS HIGH
// holds the target in reset and TMS is driven LOW (not floated) when idle. false: TMS goes
// straight to RESET (through a buffer): LOW = reset, released to high-Z when idle.
constexpr bool ISP_RESET_VIA_FET = true;

// Target power divider, ohms. 10k/10k halves the voltage: reads up to ~6 V.
// Set true once the VTARGET divider (GPIO10) and the GPIO12 output are fitted.
// While false GPIO10 and GPIO12 are left untouched and nothing reports target power.
constexpr bool VTARGET_ENABLED = true;
constexpr uint32_t VTARGET_R_TOP = 10000;
constexpr uint32_t VTARGET_R_BOTTOM = 10000;
constexpr uint32_t VTARGET_ON_MV = 1500;  // below this the target counts as unpowered
constexpr uint32_t VTARGET_OFF_MV = 1300;  // counts as unpowered again below this (hysteresis)
constexpr uint32_t VTARGET_5V_ON_MV = 4000;   // counts as a 5 V target above this
constexpr uint32_t VTARGET_5V_OFF_MV = 3800;  // and drops below this
constexpr bool VTARGET_OUT_ACTIVE_HIGH = true;  // level that lights the GPIO12 LED

// LED brightness when on, 1-255 (PWM duty), and the pin level that lights each LED.
constexpr uint8_t LED_BLUE_LEVEL = 255;
constexpr uint8_t LED_GREEN_LEVEL = 255;
constexpr bool LED_BLUE_ACTIVE_HIGH = true;    // GPIO11 LED goes to GND
constexpr bool LED_GREEN_ACTIVE_HIGH = false;

namespace pins {

// Bridge S3 BOOT button. Hold 5 s at runtime to wipe Wi-Fi settings.
constexpr int BTN_BOOT = 0;
}  // namespace pins

constexpr const char* HOSTNAME = "espprog2";
constexpr const char* SETUP_AP_NAME = "ESP-Prog-2-Setup";

// Fallback access point: when the saved network can't be reached, run our own Wi-Fi network with
// every service (web page, RFC2217, AVR ISP) at 192.168.4.1. While no one is joined to it, the
// saved network is retried every FALLBACK_RETRY_MS and the AP closes once that connects.
// false = the old behaviour (setup portal for 3 min, then retry).
constexpr bool FALLBACK_AP_ENABLED = true;
constexpr const char* FALLBACK_AP_SSID = "ESP-Prog-2";
constexpr const char* FALLBACK_AP_PASS = "espprog2";  // WPA2, 8-63 chars; "" = open network
constexpr uint32_t FALLBACK_RETRY_MS = 60000;

// OLED screen saver: after DISPLAY_SLEEP_MS with nothing happening, chips fall down the screen
// and pile up (0 = never). After DISPLAY_OFF_MS more of that the panel switches off (0 = never).
constexpr uint32_t DISPLAY_SLEEP_MS = 5UL * 60 * 1000;
constexpr uint32_t DISPLAY_OFF_MS = 60UL * 60 * 1000;
constexpr uint16_t PORT_RFC2217 = 4000;
constexpr uint16_t PORT_ISP = 328;
constexpr uint16_t PORT_TERM = 81;

constexpr uint8_t OLED_ADDR = 0x3C;  // 7-bit; some modules use 0x3D
constexpr uint32_t OLED_I2C_HZ = 400000;  // drop to 100000 for long wires / weak pull-ups
constexpr bool OLED_FLIP = false;    // true = rotate 180 degrees  // web terminal (WebSocket)

#include "leds.h"

// Pulse the ESP target's EN (optionally holding IO0 low, for its ROM bootloader).
// The caller decides whether the UART may be touched; this only drives the two lines.
void pulseEspTarget(bool bootloader);
