# WiFiProg2

Wi-Fi programmer firmware for the Espressif **ESP-Prog-2** (its bridge ESP32-S3), built with PlatformIO / Arduino.

- **ESP32 over Wi-Fi**: RFC2217 serial bridge on port 4000, with auto-reset into the bootloader.
  `esptool --port rfc2217://espprog2.local:4000?ign_set_control write_flash ...`
- **AVR over Wi-Fi**: STK500v1 (ArduinoISP) server on port 328, using the JTAG header as ICSP (3.3 V).
  `avrdude -c arduino -P net:espprog2.local:328 -p m328p ...`
- **Image store**: everything flashed through the board is saved to LittleFS and can be flashed again from the web page.
- **Web page** at `http://espprog2.local/`: status, stored images, uploads, ESP/AVR target reset, and a **Terminal** tab
  (target UART in the browser over a WebSocket on port 81). An ESP upload always takes the UART over from the terminal;
  the terminal resumes when it's done.
- **LEDs**: blue = Wi-Fi (fast blink connecting, slow blink connected, double blink setup portal);
  green = target activity, resets, and replay result.

## Setup

1. Build and flash over USB: `pio run -t upload`. There is no OTA; the space went to the image store.
2. Join the `ESP-Prog-2-Setup` Wi-Fi network and pick your network, or use the USB serial menu (115200, press Enter).
3. Hold the BOOT button for 5 s to forget the saved network.

Pin map, ports and LED brightness are in `src/config.h`.
