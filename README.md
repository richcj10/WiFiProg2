# WiFiProg2

Wi-Fi programmer firmware for the Espressif **ESP-Prog-2** (its bridge ESP32-S3), built with PlatformIO / Arduino.

- **ESP32 over Wi-Fi**: RFC2217 serial bridge on port 4000, with auto-reset into the bootloader.
  `esptool --port rfc2217://espprog2.local:4000?ign_set_control write_flash ...`
- **AVR over Wi-Fi**: STK500v1 (ArduinoISP) server on port 328, using the JTAG header as ICSP (3.3 V).
  `avrdude -c arduino -P net:espprog2.local:328 -p m328p ...`
  Pins: TMS -> RESET, TCK -> SCK, TDI -> MOSI, TDO <- MISO. For 5 V targets put a level shifter on SCK/MOSI/MISO
  (powered from VTarg on the 3.3 V side). `ISP_RESET_VIA_FET` in `src/config.h` selects RESET driven through an
  N-FET (TMS high = target in reset, the default) or wired straight through. Tested on an ATmega2560 (Mega),
  including burning its bootloader. To check wiring, the USB console has `isp pulse|high|low|reset|miso|stop`
  (type `help`).
- **PlatformIO uploads over Wi-Fi**: `tools/espprog2_upload.py` makes `pio run -t upload` go through the
  programmer, about 8x faster than plain esptool over RFC2217. See [Uploading from a PlatformIO project](#uploading-from-a-platformio-project).
- **Image store**: everything flashed through the board is saved to LittleFS and can be flashed again from the web page.
- **Web page** at `http://espprog2.local/`: status, stored images, uploads, ESP/AVR target reset, and a **Terminal** tab
  (target UART in the browser over a WebSocket on port 81). An ESP upload always takes the UART over from the terminal;
  the terminal resumes when it's done.
- **LEDs**: blue (GPIO11) = Wi-Fi + programming (solid connected, 10 Hz blink while programming a target, 1 Hz blink connecting, double blink setup portal);
  green = target activity, resets, and replay result;
  target power (GPIO12) = off unpowered, 1 Hz blink 3.3 V, 4 Hz blink 5 V, solid other voltage.

## Setup

1. Build and flash over USB: `pio run -t upload`. There is no OTA; the space went to the image store.
2. Join the `ESP-Prog-2-Setup` Wi-Fi network and pick your network, or use the USB serial menu (115200, press Enter).
3. Hold the BOOT button for 5 s to forget the saved network.

Pin map, ports and LED brightness are in `src/config.h`.

## Uploading from a PlatformIO project

`tools/espprog2_upload.py` is a PlatformIO extra script for ESP32 projects. It makes `pio run -t upload`
(and `-t uploadfs`) flash the target through the programmer over Wi-Fi.

### Set it up

1. Copy `tools/espprog2_upload.py` into your project, next to its `platformio.ini`.
2. Add these lines to the project's env in `platformio.ini`:

   ```ini
   upload_port = rfc2217://espprog2.local:4000?ign_set_control
   upload_speed = 2000000    ; UART between programmer and target; use 921600 on long or noisy wires
   board_upload.before_reset = no-reset
   extra_scripts = espprog2_upload.py
   ; optional, if espprog2.local does not resolve on your network:
   ; custom_espprog2_host = 192.168.5.106
   ```

   If the env already has `extra_scripts`, add `espprog2_upload.py` to that list.
3. Wire the programmer's UART header to the target (TX, RX, GND, EN to RST, IO0 to BOOT).
4. Upload as usual: the PlatformIO Upload button, or `pio run -t upload`.

### What it does

1. **Checks the programmer is free.** It reads `/api/status` and stops with "ESP-Prog-2 is busy" if an esptool,
   avrdude or replay session is running.
2. **Resets the target into its bootloader** through the web API (`POST /api/reset?boot=1`), then tells esptool not
   to reset it again (`before_reset = no-reset`). esptool's own reset over Wi-Fi also works with the current
   firmware, but this way is independent of network timing.
3. **Runs esptool through a speed wrapper.** pyserial's `rfc2217://` client re-sends every port setting whenever
   esptool changes the read timeout, which esptool does twice per command, and checks for the replies only every
   50 ms. That costs about 300 ms per command, about 15 s on "Configuring flash size" alone. The wrapper only
   re-sends settings that changed and checks every 5 ms. esptool and pyserial on disk are not modified; the
   wrapper is written to the build folder (`.pio/build/<env>/espprog2_esptool.py`) on each run.

Measured on an ESP32 (1.3 MB app, 850 KB compressed) over home Wi-Fi:

| | connect to "Configuring flash size" | writing the app |
|---|---|---|
| plain esptool, 921600 | ~25 s | 25.8 s |
| this script, 921600 | ~3 s | 19.2 s |
| this script, 2000000 | ~3 s | 15.0 s |

The write speedup at the same baud comes from the programmer firmware: it saves each upload to its image store
in a background task, so flash erases on the programmer no longer delay the target's replies to esptool.

It works with the stock `espressif32` platform (esptool 4) and with pioarduino (esptool 5). Don't run pioarduino
builds from Git Bash/MSYS: its tool installer refuses to run there. Use PowerShell, cmd or the VS Code buttons.

### Plain esptool

Without PlatformIO, point esptool at the bridge. It auto-resets the target into the bootloader:

```
esptool --chip esp32 --port "rfc2217://espprog2.local:4000?ign_set_control" -b 921600 write_flash 0x10000 firmware.bin
```

That works, but every command pays the 300 ms pyserial delay described above.
