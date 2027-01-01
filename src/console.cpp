// USB serial menu + commands (115200, any line ending). Press Enter for the menu.
//
// Menu:
//   1  Status
//   2  Scan and join a Wi-Fi network
//   3  Enter Wi-Fi SSID / password manually
//   4  Forget Wi-Fi
//   5  Reset target (EN pulse)
//   6  Reset target into bootloader (IO0 low)
//   7  Reboot ESP-Prog-2
//
// Commands also work directly:
//   wifi <ssid> [password]   (quote values with spaces)   status   forget   reboot   help
#include "console.h"

#include <WiFi.h>
#include <stdarg.h>

#include "config.h"
#include "net.h"
#include "display.h"
#include "isp_debug.h"
#include "vtarget.h"

namespace {
// Output to the USB serial port:
//  - every bare '\n' becomes "\r\n", so lines start at column 0 in any terminal
//  - Arduino-ESP32 2.0.x HWCDC drops whole USB packets when given a burst, so output goes
//    out in 64-byte packets and each one drains before the next (flush() has a timeout)
class ConsoleOut : public Print {
 public:
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    uint8_t pkt[64];
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
      uint8_t c = data[i];
      if (c == '\n' && last_ != '\r') {
        pkt[n++] = '\r';
        if (n == sizeof(pkt)) n = send(pkt, n);
      }
      pkt[n++] = c;
      last_ = c;
      if (n == sizeof(pkt)) n = send(pkt, n);
    }
    if (n) send(pkt, n);
    return len;
  }
  void flush() override { Serial.flush(); }

 private:
  size_t send(const uint8_t* p, size_t n) {
    Serial.write(p, n);
    Serial.flush();
    return 0;
  }
  uint8_t last_ = 0;
};
ConsoleOut con;

enum class Mode { Command, MenuChoice, AskSsid, AskPass, PickScan };

constexpr int MAX_LIST = 20;

Mode mode = Mode::Command;
String line;
String pendingSsid;
String currentPrompt;
bool maskInput = false;
int listCount = 0;
int listIndex[MAX_LIST];  // menu entry -> scan result index
SemaphoreHandle_t outLock;

// ---------- helpers ----------
int splitArgs(const String& s, String* out, int max) {
  int n = 0;
  size_t i = 0;
  while (i < s.length() && n < max) {
    while (i < s.length() && s[i] == ' ') i++;
    if (i >= s.length()) break;
    String w;
    bool quoted = s[i] == '"';
    if (quoted) i++;
    while (i < s.length()) {
      char c = s[i];
      if (quoted && c == '\\' && i + 1 < s.length()) {
        w += s[++i];
      } else if (quoted ? c == '"' : c == ' ') {
        i++;
        break;
      } else {
        w += c;
      }
      i++;
    }
    out[n++] = w;
  }
  return n;
}

void prompt(const char* p, Mode m, bool mask = false) {
  mode = m;
  maskInput = mask;
  currentPrompt = p;
  con.print(p);
}

String wifiSummary() {
  if (WiFi.isConnected()) return WiFi.SSID() + "  " + WiFi.localIP().toString();
  if (netPortalActive()) return String("not connected (setup portal \"") + SETUP_AP_NAME + "\" open)";
  if (netFallbackApActive())
    return String("own network \"") + FALLBACK_AP_SSID + "\" " + netApIp().toString() + " (saved network unreachable)";
  if (netHasSavedNetwork()) return "connecting to \"" + netSavedSsid() + "\"...";
  return "not connected";
}

void showMenu() {
  con.println();
  con.println("=========== ESP-Prog-2 Wi-Fi programmer ===========");
  con.printf(" Wi-Fi: %s\n", wifiSummary().c_str());
  con.println("---------------------------------------------------");
  con.println("  1  Status");
  con.println("  2  Scan and join a Wi-Fi network");
  con.println("  3  Enter Wi-Fi SSID / password manually");
  con.println("  4  Forget Wi-Fi");
  con.println("  5  Reset target");
  con.println("  6  Reset target into bootloader");
  con.println("  7  Reboot ESP-Prog-2");
  con.println("  q  Leave menu (command mode, type help)");
  prompt("Select: ", Mode::MenuChoice);
}

void printStatus() {
  String saved = netSavedSsid();
  con.printf("Saved SSID : %s\n", saved.length() ? saved.c_str() : "(none)");
  con.printf("Wi-Fi      : %s\n", wifiSummary().c_str());
  if (WiFi.isConnected()) {
    con.printf("Signal     : %d dBm\n", WiFi.RSSI());
    con.printf("Web page   : http://%s.local/  or  http://%s/\n", HOSTNAME, WiFi.localIP().toString().c_str());
    con.printf("ESP32 UART : rfc2217://%s.local:%u\n", HOSTNAME, PORT_RFC2217);
    con.printf("AVR ISP    : net:%s.local:%u\n", HOSTNAME, PORT_ISP);
  } else if (netFallbackApActive()) {
    String ip = netApIp().toString();
    con.printf("Own AP     : join \"%s\" (password \"%s\"), %d joined\n", FALLBACK_AP_SSID, FALLBACK_AP_PASS,
               WiFi.softAPgetStationNum());
    con.printf("Web page   : http://%s/\n", ip.c_str());
    con.printf("ESP32 UART : rfc2217://%s:%u\n", ip.c_str(), PORT_RFC2217);
    con.printf("AVR ISP    : net:%s:%u\n", ip.c_str(), PORT_ISP);
  } else if (netPortalActive()) {
    con.printf("Portal     : join \"%s\", then open http://192.168.4.1/\n", SETUP_AP_NAME);
  }
  if (VTARGET_ENABLED) con.printf("Target VCC : %.2f V (%s)\n", vtargetMillivolts() / 1000.0f, vtargetLabel());
  con.printf("Uptime     : %lu s, free heap %u bytes\n", millis() / 1000, ESP.getFreeHeap());
}

bool validCredentials(const String& ssid, const String& pass) {
  if (ssid.isEmpty() || ssid.length() > 32) {
    con.println("ERR: SSID must be 1-32 characters");
    return false;
  }
  if (!pass.isEmpty() && (pass.length() < 8 || pass.length() > 63)) {
    con.println("ERR: WPA password must be 8-63 characters");
    return false;
  }
  return true;
}

void connectTo(const String& ssid, const String& pass) {
  if (!validCredentials(ssid, pass)) return;
  netRequestConnect(ssid, pass);  // result arrives as a "Wi-Fi: ..." message
}

void reboot() {
  con.println("Rebooting...");
  con.println("Note: if your terminal holds DTR high, the S3 starts in its ROM bootloader");
  con.println("instead. Close the terminal first, or unplug/replug the Prog-2 if it goes quiet.");
  con.flush();
  delay(300);
  ESP.restart();
}

void pulseTarget(bool bootloader) {
  pulseEspTarget(bootloader);
  con.println(bootloader ? "Target reset into bootloader." : "Target reset.");
}

const char* bars(int rssi) {
  if (rssi >= -55) return "[####]";
  if (rssi >= -67) return "[### ]";
  if (rssi >= -78) return "[##  ]";
  return "[#   ]";
}

void scan() {
  con.println("Scanning...");
  int found = WiFi.scanNetworks();
  if (found <= 0) {
    con.println("No networks found.");
    WiFi.scanDelete();
    showMenu();
    return;
  }

  // Results are sorted by signal. Keep the strongest entry per SSID, skip hidden networks.
  listCount = 0;
  for (int i = 0; i < found && listCount < MAX_LIST; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    bool dup = false;
    for (int k = 0; k < listCount && !dup; k++) dup = WiFi.SSID(listIndex[k]) == ssid;
    if (!dup) listIndex[listCount++] = i;
  }

  con.println();
  con.println("  #   Network                           Signal   Security");
  con.println("  --  --------------------------------  -------  --------");
  for (int k = 0; k < listCount; k++) {
    int i = listIndex[k];
    con.printf("  %2d  %-32s  %s   %s\n", k + 1, WiFi.SSID(i).c_str(), bars(WiFi.RSSI(i)),
               WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "open" : "secured");
  }
  con.println();
  prompt("Network number (Enter = cancel): ", Mode::PickScan);
}

uint8_t ispLineMask(String w) {
  w.toLowerCase();
  if (w == "reset" || w == "rst" || w == "tms") return ispdebug::LINE_RESET;
  if (w == "sck" || w == "tck") return ispdebug::LINE_SCK;
  if (w == "mosi" || w == "tdi") return ispdebug::LINE_MOSI;
  if (w == "all") return ispdebug::LINE_RESET | ispdebug::LINE_SCK | ispdebug::LINE_MOSI;
  return 0;
}

void ispCommand(String* a, int n) {
  String w = a[1];
  w.toLowerCase();
  const char* usage = "ERR: isp pulse <reset|sck|mosi|all> [hz] | isp high|low <line> | isp reset | isp miso | isp stop";
  if (w == "pulse" && n >= 3) {
    uint8_t m = ispLineMask(a[2]);
    if (!m) { con.println(usage); return; }
    float hz = n >= 4 ? a[3].toFloat() : 1.0f;
    if (hz <= 0) hz = 1.0f;
    ispdebug::pulse(m, hz);
    con.printf("Pulsing %s at %.2f Hz%s (RESET=GPIO%d/TMS, SCK=GPIO%d/TCK, MOSI=GPIO%d/TDI). \"isp stop\" to end.\n",
               a[2].c_str(), hz, m == 7 ? " (SCK 2x, MOSI 4x)" : "", pins::ISP_RESET, pins::ISP_SCK, pins::ISP_MOSI);
  } else if ((w == "high" || w == "low") && n >= 3) {
    uint8_t m = ispLineMask(a[2]);
    if (!m) { con.println(usage); return; }
    ispdebug::hold(m, w == "high");
    con.printf("Holding %s %s. \"isp stop\" to release.\n", a[2].c_str(), w == "high" ? "HIGH" : "LOW");
  } else if (w == "reset") {
    ispdebug::hold(ispdebug::LINE_RESET, ISP_RESET_VIA_FET);  // the FET inverts
    con.printf("Target held in reset (TMS/GPIO%d %s): the AVR should stop. \"isp stop\" to let go.\n", pins::ISP_RESET,
               ISP_RESET_VIA_FET ? "HIGH, via FET" : "LOW");
  } else if (w == "stop" || w == "release") {
    ispdebug::stop();
    con.println("ICSP lines back to idle: the AVR runs normally.");
  } else if (w == "miso") {
    con.printf("MISO (GPIO%d / TDO) = %d\n", pins::ISP_MISO, ispdebug::misoLevel());
  } else {
    con.println(usage);
  }
}

void help() {
  con.println("Commands:");
  con.println("  menu                     show the menu (or just press Enter)");
  con.println("  wifi <ssid> [password]   connect and save (\"quote\" values with spaces)");
  con.println("  status                   show Wi-Fi state and service addresses");
  con.println("  forget                   erase the saved network and open the setup portal");
  con.println("  screen off | screen on   start the screen saver now / wake the display");
  con.println("  ap                       switch to our own network now (back to the saved one when it's free)");
  con.println("  reboot                   restart the ESP-Prog-2");
  con.println("  led blue|green|12|all|off  force LEDs on (several names ok) to test them");
  con.println("  led auto                 return the LEDs to normal status display");
  con.println("  isp pulse <line> [hz]    square wave on an ICSP line: reset|sck|mosi|all (default 1 Hz;");
  con.println("                           all = RESET at hz, SCK 2x, MOSI 4x)");
  con.println("  isp high|low <line>      hold a TMS/TCK/TDI pin steady at that level");
  con.println("  isp reset                hold the target in reset (handles the RESET FET)");
  con.println("  isp miso                 read the MISO input level");
  con.println("  isp stop                 ICSP lines back to idle, target runs (isp release too)");
}

void runCommand(const String& cmdLine) {
  String a[4];
  int n = splitArgs(cmdLine, a, 4);
  if (n == 0) {
    showMenu();
    return;
  }
  String cmd = a[0];
  cmd.toLowerCase();
  if (cmd == "wifi" && n >= 2) connectTo(a[1], n >= 3 ? a[2] : String());
  else if (cmd == "wifi" || cmd == "status") printStatus();
  else if (cmd == "forget") netRequestForget();
  else if (cmd == "ap") netRequestFallbackAp();
  else if (cmd == "screen" && n >= 2 && a[1].equalsIgnoreCase("off")) {
    displaySleep();
    con.println("Display: screen saver on (activity, BOOT button or \"screen on\" wakes it)");
  } else if (cmd == "screen" && n >= 2 && a[1].equalsIgnoreCase("on")) {
    displayWake();
    con.println("Display: on");
  }
  else if (cmd == "reboot") reboot();
  else if (cmd == "led" && n >= 2) {
    // led <names...> : blue(=11) green 12 both(blue+green) all off auto
    int m = 0;
    bool bad = false;
    for (int i = 1; i < n; i++) {
      String w = a[i];
      w.toLowerCase();
      if (w == "blue" || w == "11") m |= LED_BIT_BLUE;
      else if (w == "green") m |= LED_BIT_GREEN;
      else if (w == "12") m |= LED_BIT_12;
      else if (w == "both") m |= LED_BIT_BLUE | LED_BIT_GREEN;
      else if (w == "all") m |= LED_BIT_BLUE | LED_BIT_GREEN | LED_BIT_12;
      else if (w == "auto") m = -1;
      else if (w != "off") bad = true;
      if (m < 0) break;
    }
    if (bad) con.println("ERR: led blue|green|11|12|both|all|off|auto (several names allowed)");
    else {
      ledOverride(m);
      if (m < 0) con.println("LEDs: auto (normal status display)");
      else
        con.printf("LEDs on: blue(GPIO%d)=%d green(GPIO%d)=%d GPIO%d=%d\n", pins::LED_BLUE, !!(m & LED_BIT_BLUE),
                   pins::LED_GREEN, !!(m & LED_BIT_GREEN), pins::VTARGET_LED, !!(m & LED_BIT_12));
    }
  }
  else if (cmd == "isp" && n >= 2) ispCommand(a, n);
  else if (cmd == "menu" || cmd == "m") { showMenu(); return; }
  else if (cmd == "help" || cmd == "?") help();
  else con.printf("ERR: unknown command \"%s\" (type help, or Enter for the menu)\n", a[0].c_str());
  prompt("> ", Mode::Command);
}

// ---------- line dispatcher ----------
void onLine(String l) {
  switch (mode) {
    case Mode::Command:
      runCommand(l);
      break;

    case Mode::MenuChoice:
      l.trim();
      if (l == "1") { printStatus(); showMenu(); }
      else if (l == "2") scan();
      else if (l == "3") prompt("SSID: ", Mode::AskSsid);
      else if (l == "4") { netRequestForget(); showMenu(); }
      else if (l == "5") { pulseTarget(false); showMenu(); }
      else if (l == "6") { pulseTarget(true); showMenu(); }
      else if (l == "7") reboot();
      else if (l == "q" || l == "Q") {
        con.println("Command mode. Type help, or press Enter for the menu.");
        prompt("> ", Mode::Command);
      }
      else showMenu();
      break;

    case Mode::PickScan: {
      l.trim();
      int k = l.toInt();
      if (l.isEmpty() || k < 1 || k > listCount) { WiFi.scanDelete(); showMenu(); break; }
      int i = listIndex[k - 1];
      pendingSsid = WiFi.SSID(i);
      bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
      WiFi.scanDelete();
      if (open) {
        connectTo(pendingSsid, "");
        showMenu();
      } else {
        con.printf("Network: %s\n", pendingSsid.c_str());
        prompt("Password: ", Mode::AskPass, true);
      }
      break;
    }

    case Mode::AskSsid:
      if (l.isEmpty()) { showMenu(); break; }
      pendingSsid = l;
      prompt("Password (Enter for open network): ", Mode::AskPass, true);
      break;

    case Mode::AskPass:
      connectTo(pendingSsid, l);
      l = "";
      showMenu();
      break;
  }
}

void consoleTask(void*) {
  bool lastWasCr = false;
  for (;;) {
    while (Serial.available()) {
      char c = Serial.read();
      bool skip = c == '\n' && lastWasCr;  // treat CRLF as one Enter
      lastWasCr = c == '\r';
      if (skip) continue;
      xSemaphoreTake(outLock, portMAX_DELAY);
      if (c == '\r' || c == '\n') {
        con.println();
        String l = line;
        line = "";
        onLine(l);
      } else if (c == 0x08 || c == 0x7F) {
        if (line.length()) {
          line.remove(line.length() - 1);
          con.print("\b \b");
        }
      } else if (c >= 0x20 && line.length() < 200) {
        line += c;
        con.print(maskInput ? '*' : c);
      }
      xSemaphoreGive(outLock);
    }
    delay(10);
  }
}
}  // namespace

void consoleBegin() {
  outLock = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(consoleTask, "console", 6144, nullptr, 1, nullptr, 0);
}

void consoleNotify(const char* fmt, ...) {
  char msg[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  if (!outLock) return;
  xSemaphoreTake(outLock, portMAX_DELAY);
  // Start a fresh line, print the message, then redraw the prompt and any partial input.
  con.printf("\n%s\n", msg);
  if (currentPrompt.length()) {
    con.print(currentPrompt);
    if (maskInput) {
      for (size_t i = 0; i < line.length(); i++) con.print('*');
    } else {
      con.print(line);
    }
  }
  xSemaphoreGive(outLock);
}
