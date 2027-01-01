#include "display.h"

#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>

#include "app.h"
#include "config.h"
#include "net.h"
#include "replay.h"
#include "term.h"
#include "screensaver.h"
#include "vtarget.h"

namespace {
// No pins here: displayBegin() starts Wire itself, so U8g2 must not call Wire.begin() again.
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(OLED_FLIP ? U8G2_R2 : U8G2_R0, U8X8_PIN_NONE);
bool present = false;
uint32_t lastMs = 0;
volatile uint32_t activeMs = 0;  // last activity, for the screen saver
volatile bool forceSleep = false;  // displaySleep(): sleep now, until the next activity
bool asleep = false;

constexpr int W = 128;
constexpr int ROW[] = {12, 28};  // baselines of the two 16 px rows
constexpr uint32_t RESULT_SHOW_MS = 15000;
const uint8_t* const FONT = u8g2_font_6x13B_tr;      // everything else: bold 6x13
const uint8_t* const FONT_VOLT = u8g2_font_helvB12_tr;  // target voltage

// Clip text to `maxPx`, ending in "." when cut.
String fit(String s, int maxPx) {
  if (oled.getStrWidth(s.c_str()) <= maxPx) return s;
  while (s.length() > 1 && oled.getStrWidth((s + ".").c_str()) > maxPx) s.remove(s.length() - 1);
  return s + ".";
}

// Draw text on a row; returns the x just past it.
int text(int row, const String& s, int x = 0, int maxPx = W) {
  String f = fit(s, maxPx - x);
  oled.drawStr(x, ROW[row], f.c_str());
  return x + oled.getStrWidth(f.c_str());
}

// Text followed by a progress bar filling the rest of the row.
void progress(int row, const String& label, uint8_t pct) {
  int x = text(row, label + " " + String(pct) + "%") + 4;
  int barW = W - x;
  if (barW < 10) return;
  int y = ROW[row] - 8;
  oled.drawFrame(x, y, barW, 8);
  oled.drawBox(x + 1, y + 1, (barW - 2) * pct / 100, 6);
}

// Top row: target voltage right-aligned ("OFF" when unpowered); returns the space left of it.
int drawVtarget() {
  if (!VTARGET_ENABLED) return W;
  String v = vtargetPowered() ? String(vtargetMillivolts() / 1000.0f, 2) + "V" : String("OFF");
  oled.setFont(FONT_VOLT);
  int w = oled.getStrWidth(v.c_str());
  oled.drawStr(W - w, ROW[0], v.c_str());
  oled.setFont(FONT);
  return W - w - 4;
}

// Top row, left: IP address, or what Wi-Fi is doing. On our own AP it alternates the network
// name and the address every 3 s.
void drawWifi(int maxPx) {
  if (WiFi.isConnected()) text(0, WiFi.localIP().toString(), 0, maxPx);
  else if (netFallbackApActive())
    text(0, (millis() / 3000) % 2 ? String(FALLBACK_AP_SSID) : netApIp().toString(), 0, maxPx);
  else if (netPortalActive()) text(0, "Wi-Fi setup", 0, maxPx);
  else text(0, "Connecting", 0, maxPx);
}

// What the screen saver watches: Wi-Fi state and address, and the kind of target power.
String stateKey() {
  String k = WiFi.isConnected() ? WiFi.localIP().toString() : netFallbackApActive() ? String("ap") : String(netPortalActive());
  if (VTARGET_ENABLED) k += vtargetLabel();
  return k;
}

// Bottom row: one line for whatever is happening. Returns false when idle ("Ready").
bool drawActivity() {
  replay::JobInfo j = replay::jobInfo();
  if (j.state == "running") {
    progress(1, "Prog", j.pct);
    return true;
  }
  if ((j.state == "ok" || j.state == "error") && millis() - j.endedAtMs < RESULT_SHOW_MS) {
    if (j.state == "ok") text(1, "OK " + String(j.elapsedMs / 1000.0f, 1) + "s #" + String(j.id));
    else text(1, "FAIL " + j.msg);
    return true;
  }
  EspRecorder::Progress fp = bridge.flashProgress();
  if (uartStats.busy) {
    if (fp.writing) progress(1, "ESP", fp.pct());
    else text(1, fp.regions ? "ESP verifying" : "ESP " + String(bridge.baud()));
    return true;
  }
  if (fp.endedAtMs && millis() - fp.endedAtMs < RESULT_SHOW_MS) {
    text(1, fp.savedId ? "ESP done #" + String(fp.savedId) : String("ESP done"));
    return true;
  }
  if (ispStats.busy) {
    text(1, isp.lastSckHz() ? "AVR " + String(isp.lastSckHz() / 1000) + "kHz" : String("AVR connect"));
    return true;
  }
  TermStatus t = termStatus();
  if (t.connected) {
    text(1, t.owns ? "Term " + String(t.baud) : String("Term waiting"));
    return true;
  }
  text(1, "Ready");
  return false;
}
}  // namespace

void displayBegin() {
  // An I2C bus with SDA or SCL held low hangs the first transaction (and so the boot).
  // Check the idle levels first; both must be pulled high by the module.
  pinMode(pins::OLED_SDA, INPUT);
  pinMode(pins::OLED_SCL, INPUT);
  delay(2);
  if (!digitalRead(pins::OLED_SDA) || !digitalRead(pins::OLED_SCL)) {
    Serial.println("OLED: I2C bus held low, check wiring, power and pull-ups. Display disabled.");
    return;
  }
  Wire.begin(pins::OLED_SDA, pins::OLED_SCL, OLED_I2C_HZ);
  Wire.setTimeOut(50);
  Wire.beginTransmission(OLED_ADDR);
  present = Wire.endTransmission() == 0;
  if (!present) return;
  oled.setI2CAddress(OLED_ADDR << 1);
  oled.setBusClock(OLED_I2C_HZ);
  oled.begin();
  oled.setFont(FONT);
  oled.clearBuffer();
  text(0, "ESP-Prog-2");
  text(1, "Starting");
  oled.sendBuffer();
}

constexpr uint32_t SAVER_FRAME_MS = 40;  // ~25 fps while the chips fall

void displayLoop() {
  uint32_t now = millis();
  if (!present || now - lastMs < (asleep ? SAVER_FRAME_MS : 250)) return;
  lastMs = now;
  oled.clearBuffer();
  drawWifi(drawVtarget());
  bool busy = drawActivity();

  // Screen saver: anything happening, or a change in Wi-Fi / target power, keeps it on.
  static String lastKey;
  String key = stateKey();
  if (busy || key != lastKey) {
    activeMs = now;
    forceSleep = false;
  }
  lastKey = key;
  static uint32_t seenActive = 0;
  if (activeMs != seenActive) {  // displayWake() or new activity ends a forced sleep
    if (seenActive) forceSleep = false;
    seenActive = activeMs;
  }
  bool sleep = forceSleep || (DISPLAY_SLEEP_MS && now - activeMs > DISPLAY_SLEEP_MS);
  static uint32_t sleptAt = 0;
  static bool panelOff = false;
  if (sleep && !asleep) {
    saver::reset();
    sleptAt = now;
  }
  asleep = sleep;
  // After DISPLAY_OFF_MS of screen saver, switch the panel off altogether.
  bool off = asleep && DISPLAY_OFF_MS && now - sleptAt > DISPLAY_OFF_MS;
  if (off != panelOff) oled.setPowerSave(panelOff = off);
  if (off) return;
  if (asleep) {
    oled.clearBuffer();  // the status screen drawn above is replaced by the animation
    saver::frame(oled, W, 32);
  }
  oled.sendBuffer();
}

void displayWake() { activeMs = millis(); }

void displaySleep() { forceSleep = true; }
