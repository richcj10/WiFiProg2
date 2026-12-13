#pragma once

// SSD1306 128x32 I2C OLED on the header's I2C pins (pins::OLED_SCL / pins::OLED_SDA).
//   rows 1-2: Wi-Fi (SSID + signal, IP) or setup-portal / connecting state
//   rows 3-4: what's using the targets: replay progress bar and result, esptool, avrdude, terminal
// If no display answers at boot, everything here is a no-op.
void displayBegin();
void displayLoop();  // call often from loop(); redraws every 250 ms
