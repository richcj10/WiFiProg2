#pragma once

// SSD1306 128x32 I2C OLED on the header's I2C pins (pins::OLED_SCL / pins::OLED_SDA).
//   top row:    IP address (own AP: network name / address alternating), target voltage on the right
//   bottom row: what's using the targets: replay / esptool progress and result, avrdude, terminal
// Screen saver: off after DISPLAY_SLEEP_MS with nothing happening; back on with any activity,
// a Wi-Fi or target-power change, or displayWake() (BOOT button).
// If no display answers at boot, everything here is a no-op.
void displayBegin();
void displayLoop();  // call often from loop(); redraws every 250 ms
void displayWake();   // restart the screen-saver timer (turns the display back on)
void displaySleep();  // start the screen saver now (any activity still wakes it)
