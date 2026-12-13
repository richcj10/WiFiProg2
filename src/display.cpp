#include "display.h"

#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>

#include "app.h"
#include "config.h"
#include "net.h"
#include "replay.h"
#include "term.h"

namespace {
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(OLED_FLIP ? U8G2_R2 : U8G2_R0, U8X8_PIN_NONE, pins::OLED_SCL,
                                            pins::OLED_SDA);
bool present = false;
uint32_t lastMs = 0;

constexpr int W = 128;
constexpr int ROW[] = {7, 15, 23, 31};  // baselines for the 5x8 font
constexpr uint32_t RESULT_SHOW_MS = 15000;

// Clip text to `maxPx`, ending in "." when cut.
String fit(String s, int maxPx) {
  if (oled.getStrWidth(s.c_str()) <= maxPx) return s;
  while (s.length() > 1 && oled.getStrWidth((s + ".").c_str()) > maxPx) s.remove(s.length() - 1);
  return s + ".";
}

void text(int row, const String& s, int x = 0, int maxPx = W) { oled.drawStr(x, ROW[row], fit(s, maxPx - x).c_str()); }

void signalBars(int rssi) {
  int n = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0;
  for (int i = 0; i < 4; i++) {
    int h = 2 + i * 2, x = W - 15 + i * 4;
    if (i < n) oled.drawBox(x, 8 - h, 3, h);
    else oled.drawPixel(x + 1, 7);
  }
}

void drawWifi() {
  if (WiFi.isConnected()) {
    text(0, WiFi.SSID(), 0, W - 18);
    signalBars(WiFi.RSSI());
    text(1, WiFi.localIP().toString());
  } else if (netPortalActive()) {
    text(0, "Wi-Fi setup: join");
    text(1, SETUP_AP_NAME);
  } else {
    text(0, "Wi-Fi connecting...");
    text(1, netHasSavedNetwork() ? netSavedSsid() : String("(no network saved)"));
  }
}

void progressBar(int row, uint8_t pct) {
  const int barW = 100, y = ROW[row] - 6;
  oled.drawFrame(0, y, barW, 6);
  oled.drawBox(1, y + 1, (barW - 2) * pct / 100, 4);
  text(row, String(pct) + "%", barW + 4);
}

void drawActivity() {
  replay::JobInfo j = replay::jobInfo();
  if (j.state == "running") {
    text(2, "Prog #" + String(j.id) + " " + j.name);
    progressBar(3, j.pct);
    return;
  }
  if ((j.state == "ok" || j.state == "error") && millis() - j.endedAtMs < RESULT_SHOW_MS) {
    bool ok = j.state == "ok";
    text(2, String(ok ? "OK" : "FAIL") + " #" + String(j.id) + " " + j.name);
    text(3, ok ? "verified in " + String(j.elapsedMs / 1000.0f, 1) + " s" : j.msg);
    return;
  }
  EspRecorder::Progress fp = bridge.flashProgress();
  if (uartStats.busy) {
    if (fp.writing) {
      text(2, "esptool write 0x" + String(fp.offset, HEX) + (fp.regions > 1 ? " (" + String(fp.regions) + ")" : ""));
      progressBar(3, fp.pct());
    } else {
      text(2, "esptool " + uartStats.peer.toString());
      text(3, fp.regions ? "wrote " + String(fp.regions) + " region" + (fp.regions > 1 ? "s" : "") + ", verifying"
                         : "UART " + String(bridge.baud()) + " baud");
    }
    return;
  }
  if (fp.endedAtMs && millis() - fp.endedAtMs < RESULT_SHOW_MS) {
    text(2, "esptool done: " + String(fp.regions) + " region" + (fp.regions > 1 ? "s" : ""));
    text(3, fp.savedId ? "saved as image #" + String(fp.savedId) : String("not saved to the store"));
    return;
  }
  if (ispStats.busy) {
    text(2, "avrdude " + ispStats.peer.toString());
    text(3, isp.lastSckHz() ? "SCK " + String(isp.lastSckHz() / 1000) + " kHz" : String("connecting..."));
    return;
  }
  TermStatus t = termStatus();
  if (t.connected) {
    text(2, "Terminal " + t.peer);
    text(3, t.owns ? String(t.baud) + " baud" : String("waiting for UART"));
    return;
  }
  text(2, "Ready");
}
}  // namespace

void displayBegin() {
  Wire.begin(pins::OLED_SDA, pins::OLED_SCL, 400000);
  Wire.beginTransmission(OLED_ADDR);
  present = Wire.endTransmission() == 0;
  if (!present) return;
  oled.setI2CAddress(OLED_ADDR << 1);
  oled.setBusClock(400000);
  oled.begin();
  oled.setFont(u8g2_font_5x8_tr);
  oled.clearBuffer();
  text(0, "ESP-Prog-2");
  text(1, "Wi-Fi programmer");
  oled.sendBuffer();
}

void displayLoop() {
  if (!present || millis() - lastMs < 250) return;
  lastMs = millis();
  oled.clearBuffer();
  drawWifi();
  drawActivity();
  oled.sendBuffer();
}
