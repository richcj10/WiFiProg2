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

// SSD1306 128x32 OLED on the header's I2C pins.
constexpr int OLED_SCL = 1;
constexpr int OLED_SDA = 2;

// Target power sense (ADC1_CH9; ADC1 keeps working while Wi-Fi is on).
// Divider: target VCC -- R_TOP -- GPIO10 -- R_BOTTOM -- GND. Keep GPIO10 below ~3.1 V.
constexpr int VTARGET = 10;
// Outputs driven from the VTARGET reading (see VTARGET_* thresholds below).
constexpr int VTARGET_OK_OUT = 11;  // target power detected
constexpr int VTARGET_5V_OUT = 12;  // target above 3.3 V (5 V target)

// LEDs, active low. Colour per pin is not confirmed: at boot the blue LED lights first, then
// the green one. If the order is wrong, swap these two numbers.
constexpr int LED_BLUE = 34;   // Wi-Fi status
constexpr int LED_GREEN = 48;  // target activity / programming result
}  // namespace pins

// Target power divider, ohms. 10k/10k halves the voltage: reads up to ~6 V.
// Set true once the VTARGET divider (GPIO10) and the GPIO11/12 outputs are fitted.
// While false the three pins are left untouched and nothing reports target power.
constexpr bool VTARGET_ENABLED = false;
constexpr uint32_t VTARGET_R_TOP = 10000;
constexpr uint32_t VTARGET_R_BOTTOM = 10000;
constexpr uint32_t VTARGET_ON_MV = 1500;  // below this the target counts as unpowered
constexpr uint32_t VTARGET_OFF_MV = 1300;  // GPIO11 drops below this (hysteresis)
constexpr uint32_t VTARGET_5V_ON_MV = 4000;   // GPIO12 rises above this
constexpr uint32_t VTARGET_5V_OFF_MV = 3800;  // and drops below this
constexpr bool VTARGET_OUT_ACTIVE_HIGH = true;  // level of GPIO11/12 when true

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
constexpr uint16_t PORT_TERM = 81;

constexpr uint8_t OLED_ADDR = 0x3C;  // 7-bit; some modules use 0x3D
constexpr bool OLED_FLIP = false;    // true = rotate 180 degrees  // web terminal (WebSocket)

#include "leds.h"

// Pulse the ESP target's EN (optionally holding IO0 low, for its ROM bootloader).
// The caller decides whether the UART may be touched; this only drives the two lines.
void pulseEspTarget(bool bootloader);
