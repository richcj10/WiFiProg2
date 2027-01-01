// STK500v1 AVR ISP over TCP. Protocol handling follows the ArduinoISP sketch,
// with buffered replies for network use, auto SCK speed and a sync check.
#include "avr_isp.h"

#include <LittleFS.h>
#include <SPI.h>

#include "config.h"
#include "console.h"

namespace {
constexpr uint8_t STK_OK = 0x10;
constexpr uint8_t STK_FAILED = 0x11;
constexpr uint8_t STK_UNKNOWN = 0x12;
constexpr uint8_t STK_INSYNC = 0x14;
constexpr uint8_t STK_NOSYNC = 0x15;
constexpr uint8_t CRC_EOP = 0x20;

constexpr uint32_t PAGE_WRITE_MS = 10;    // t_WD_FLASH is 4.5 ms on current AVRs
constexpr uint32_t EEPROM_WRITE_MS = 10;  // t_WD_EEPROM is 3.6 ms
constexpr uint32_t READ_TIMEOUT_MS = 3000;

// Auto SCK ladder: each step is at most F_CPU/8 for 8 MHz, 1 MHz and 128 kHz clocked parts.
constexpr uint32_t SCK_LADDER[] = {1000000, 125000, 16000};

SPIClass ispSpi(HSPI);
}  // namespace

void AvrIsp::begin() {
  pinMode(pins::ISP_SCK, INPUT);
  pinMode(pins::ISP_MOSI, INPUT);
  pinMode(pins::ISP_MISO, INPUT);
  releaseReset();
}

void AvrIsp::releaseReset() {
  if (ISP_RESET_VIA_FET) {
    digitalWrite(pins::ISP_RESET, LOW);  // FET off; the gate must not float
    pinMode(pins::ISP_RESET, OUTPUT);
  } else {
    pinMode(pins::ISP_RESET, INPUT);  // the target's own pull-up brings RESET back high
  }
}

void AvrIsp::resetTarget() {
  ledFlash(300);
  digitalWrite(pins::ISP_RESET, ISP_RESET_VIA_FET ? HIGH : LOW);
  pinMode(pins::ISP_RESET, OUTPUT);
  delay(100);
  releaseReset();
}

void AvrIsp::serve(WiFiClient& client) {
  c_ = &client;
  failed_ = false;
  pmode_ = false;
  userSckHz_ = 0;
  client.setNoDelay(true);
  recBegin();
  while (client.connected() && !failed_) {
    if (!client.available()) {
      delay(1);
      continue;
    }
    command(static_cast<uint8_t>(client.read()));
    flushOut();
  }
  if (pmode_) endPmode();
  recEnd();
  c_ = nullptr;
}

int AvrIsp::getch() {
  uint32_t t0 = millis();
  while (!c_->available()) {
    if (failed_ || !c_->connected() || millis() - t0 > READ_TIMEOUT_MS) {
      failed_ = true;
      return -1;
    }
    delay(1);
  }
  return c_->read();
}

void AvrIsp::fill(uint16_t n) {
  for (uint16_t i = 0; i < n; i++) {
    int b = getch();
    if (i < sizeof(buff_)) buff_[i] = static_cast<uint8_t>(b);
  }
}

void AvrIsp::flushOut() {
  if (outLen_ && c_) c_->write(out_, outLen_);
  outLen_ = 0;
}

void AvrIsp::emptyReply() {
  if (getch() == CRC_EOP) {
    put(STK_INSYNC);
    put(STK_OK);
  } else {
    put(STK_NOSYNC);
  }
}

void AvrIsp::byteReply(uint8_t b) {
  if (getch() == CRC_EOP) {
    put(STK_INSYNC);
    put(b);
    put(STK_OK);
  } else {
    put(STK_NOSYNC);
  }
}

void AvrIsp::command(uint8_t ch) {
  switch (ch) {
    case '0':  // get sync
      emptyReply();
      break;
    case '1':  // sign on
      if (getch() == CRC_EOP) {
        put(STK_INSYNC);
        for (const char* s = "AVR ISP"; *s; s++) put(*s);
        put(STK_OK);
      } else {
        put(STK_NOSYNC);
      }
      break;
    case 'A':  // get parameter
      getVersion(getch());
      break;
    case '@': {  // set parameter (avrdude -B sends SCK duration, 0x89)
      uint8_t p = getch();
      uint8_t v = getch();
      if (p == 0x89) {
        // STK500 unit: v * 8 / 7.3728 MHz per SCK period.
        float periodUs = v * 8.0f / 7.3728f;
        userSckHz_ = v == 0 ? 2000000 : static_cast<uint32_t>(1e6f / periodUs);
        Serial.printf("[isp] SCK set by host: %lu Hz\n", (unsigned long)userSckHz_);
      }
      emptyReply();
      break;
    }
    case 'B':  // set device parameters
      fill(20);
      setParameters();
      emptyReply();
      break;
    case 'E':  // extended parameters, ignored
      fill(5);
      emptyReply();
      break;
    case 'P': {  // enter programming mode
      bool ok = pmode_ || startPmode();
      if (getch() == CRC_EOP) {
        put(STK_INSYNC);
        put(ok ? STK_OK : STK_FAILED);
      } else {
        put(STK_NOSYNC);
      }
      break;
    }
    case 'U':  // load address (word)
      here_ = getch();
      here_ |= static_cast<uint32_t>(getch()) << 8;
      emptyReply();
      break;
    case 0x60:  // program flash memory (single), unused
      getch();
      getch();
      emptyReply();
      break;
    case 0x61:  // program data memory (single), unused
      getch();
      emptyReply();
      break;
    case 0x64:
      programPage();
      break;
    case 0x74:
      readPage();
      break;
    case 'V':
      universal();
      break;
    case 'Q':  // leave programming mode
      endPmode();
      emptyReply();
      break;
    case 0x75:
      readSignature();
      break;
    case CRC_EOP:  // stray end-of-packet: we are out of sync
      put(STK_NOSYNC);
      break;
    default:
      put(getch() == CRC_EOP ? STK_UNKNOWN : STK_NOSYNC);
      break;
  }
}

void AvrIsp::setParameters() {
  param_.devicecode = buff_[0];
  param_.pagesize = (buff_[12] << 8) | buff_[13];
  param_.eepromsize = (buff_[14] << 8) | buff_[15];
  param_.flashsize = (static_cast<uint32_t>(buff_[16]) << 24) | (static_cast<uint32_t>(buff_[17]) << 16) |
                     (buff_[18] << 8) | buff_[19];
  // AT89S devices use an active-high reset.
  param_.rstActiveHigh = param_.devicecode >= 0xE0;  // AT89S parts only (ArduinoISP rule); m2560 is 0xB2, m328p 0x86
  recMeta_.pagesize = param_.pagesize;
}

void AvrIsp::getVersion(uint8_t c) {
  switch (c) {
    case 0x80: byteReply(2); break;     // hardware version
    case 0x81: byteReply(1); break;     // software major
    case 0x82: byteReply(18); break;    // software minor
    case 0x93: byteReply('S'); break;   // serial programmer
    default: byteReply(0); break;
  }
}

uint32_t AvrIsp::currentPage() const {
  uint32_t words = param_.pagesize / 2;
  if (words < 2) return here_;
  return here_ & ~(words - 1);
}

void AvrIsp::programPage() {
  uint16_t length = static_cast<uint16_t>(getch()) << 8;
  length |= static_cast<uint8_t>(getch());
  int memtype = getch();
  if (length > sizeof(buff_)) {
    fill(length);
    getch();
    put(STK_FAILED);
    return;
  }
  if (memtype == 'F') {
    fill(length);
    if (getch() == CRC_EOP) {
      put(STK_INSYNC);
      put(writeFlashPages(length));
    } else {
      put(STK_NOSYNC);
    }
  } else if (memtype == 'E') {
    uint8_t result = writeEeprom(length);
    if (getch() == CRC_EOP) {
      put(STK_INSYNC);
      put(result);
    } else {
      put(STK_NOSYNC);
    }
  } else {
    put(STK_FAILED);
  }
}

uint8_t AvrIsp::writeFlashPages(uint16_t length) {
  recChunk(here_ * 2, buff_, length);
  activityLed(true);
  programmingLed(true);
  uint16_t x = 0;
  uint32_t page = currentPage();
  while (x < length) {
    if (page != currentPage()) {
      spi(0x4C, (page >> 8) & 0xFF, page & 0xFF, 0);
      delay(PAGE_WRITE_MS);
      page = currentPage();
    }
    spi(0x40, (here_ >> 8) & 0xFF, here_ & 0xFF, buff_[x++]);
    spi(0x48, (here_ >> 8) & 0xFF, here_ & 0xFF, x < length ? buff_[x++] : 0xFF);
    here_++;
  }
  spi(0x4C, (page >> 8) & 0xFF, page & 0xFF, 0);
  delay(PAGE_WRITE_MS);
  activityLed(false);
  programmingLed(false);
  return STK_OK;
}

uint8_t AvrIsp::writeEeprom(uint16_t length) {
  fill(length);
  if (length > param_.eepromsize) return STK_FAILED;
  activityLed(true);
  programmingLed(true);
  uint32_t start = here_ * 2;  // EEPROM addresses are bytes
  for (uint16_t x = 0; x < length; x++) {
    uint32_t addr = start + x;
    spi(0xC0, (addr >> 8) & 0xFF, addr & 0xFF, buff_[x]);
    delay(EEPROM_WRITE_MS);
  }
  activityLed(false);
  programmingLed(false);
  return STK_OK;
}

void AvrIsp::readPage() {
  uint16_t length = static_cast<uint16_t>(getch()) << 8;
  length |= static_cast<uint8_t>(getch());
  int memtype = getch();
  if (getch() != CRC_EOP) {
    put(STK_NOSYNC);
    return;
  }
  put(STK_INSYNC);
  activityLed(true);
  programmingLed(true);
  if (memtype == 'F') {
    for (uint16_t x = 0; x < length; x += 2) {
      put(spi(0x20, (here_ >> 8) & 0xFF, here_ & 0xFF, 0));
      if (x + 1 < length) put(spi(0x28, (here_ >> 8) & 0xFF, here_ & 0xFF, 0));
      here_++;
    }
  } else if (memtype == 'E') {
    uint32_t start = here_ * 2;
    for (uint16_t x = 0; x < length; x++) {
      uint32_t addr = start + x;
      put(spi(0xA0, (addr >> 8) & 0xFF, addr & 0xFF, 0xFF));
    }
  }
  activityLed(false);
  programmingLed(false);
  put(STK_OK);
}

void AvrIsp::readSignature() {
  if (getch() != CRC_EOP) {
    put(STK_NOSYNC);
    return;
  }
  put(STK_INSYNC);
  for (uint8_t i = 0; i < 3; i++) {
    sig_[i] = spi(0x30, 0x00, i, 0x00);
    put(sig_[i]);
  }
  sigSeen_ = true;
  put(STK_OK);
}

void AvrIsp::universal() {
  fill(4);
  uint8_t result = spi(buff_[0], buff_[1], buff_[2], buff_[3]);
  // Note what the session does, for replay.
  if (buff_[0] == 0xAC) {
    switch (buff_[1]) {
      case 0x80: recMeta_.erase = true; break;
      case 0xA0: recMeta_.lfuse = buff_[3]; break;
      case 0xA8: recMeta_.hfuse = buff_[3]; break;
      case 0xA4: recMeta_.efuse = buff_[3]; break;
      case 0xE0: recMeta_.lock = buff_[3]; break;
      default: break;
    }
  } else if (buff_[0] == 0x30 && buff_[2] < 3) {
    sig_[buff_[2]] = result;
    if (buff_[2] == 2) sigSeen_ = true;
  }
  byteReply(result);
}

uint8_t AvrIsp::spi(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  ispSpi.transfer(a);
  ispSpi.transfer(b);
  ispSpi.transfer(c);
  return ispSpi.transfer(d);
}

void AvrIsp::setReset(bool active) {
  // Level at the target's RESET pin: low for an active AVR reset (high for active-high parts).
  bool targetLow = active ^ param_.rstActiveHigh;
  // The FET inverts: TMS high pulls the target's RESET low.
  digitalWrite(pins::ISP_RESET, (targetLow ^ ISP_RESET_VIA_FET) ? LOW : HIGH);
}

bool AvrIsp::tryPmode(uint32_t hz) {
  ispSpi.begin(pins::ISP_SCK, pins::ISP_MISO, pins::ISP_MOSI, -1);
  ispSpi.beginTransaction(SPISettings(hz, MSBFIRST, SPI_MODE0));
  // SCK idles low in mode 0. Per the AVR datasheets: hold RESET active,
  // give it a positive pulse, wait 20+ ms, then send Programming Enable.
  setReset(true);
  pinMode(pins::ISP_RESET, OUTPUT);
  delay(20);
  for (int attempt = 0; attempt < 4; attempt++) {
    setReset(false);
    delayMicroseconds(100);
    setReset(true);
    delay(50);
    uint8_t r0 = ispSpi.transfer(0xAC);
    uint8_t r1 = ispSpi.transfer(0x53);
    uint8_t echo = ispSpi.transfer(0x00);
    uint8_t r3 = ispSpi.transfer(0x00);
    if (echo == 0x53) {
      sckHz_ = hz;
      return true;
    }
    // MISO bytes of the failed Programming Enable. A working target answers xx AC 53 xx;
    // all FF = MISO floating/high, all 00 = MISO stuck low or target not in reset.
    Serial.printf("[isp] %lu Hz try %d: MISO %02x %02x %02x %02x\n", (unsigned long)hz, attempt + 1, r0, r1, echo, r3);
  }
  ispSpi.endTransaction();
  ispSpi.end();
  return false;
}

bool AvrIsp::startPmode() {
  activityLed(true);
  programmingLed(true);
  bool ok = false;
  if (userSckHz_) {
    ok = tryPmode(userSckHz_);
  } else {
    for (uint32_t hz : SCK_LADDER) {
      if ((ok = tryPmode(hz))) break;
    }
  }
  activityLed(false);
  programmingLed(false);
  if (ok) {
    pmode_ = true;
    Serial.printf("[isp] programming mode at SCK %lu Hz\n", (unsigned long)sckHz_);
  } else {
    Serial.println("[isp] target did not answer Programming Enable");
    begin();
  }
  return ok;
}

void AvrIsp::endPmode() {
  if (pmode_) {
    ispSpi.endTransaction();
    ispSpi.end();
  }
  begin();  // release every line so the target runs normally
  pmode_ = false;
}

// ---------------------------------------------------------------------------
// Known parts (signature -> name, flash page size in bytes)
namespace {
struct Part {
  const char* sig;
  const char* name;
  uint16_t pagesize;
};
constexpr Part PARTS[] = {
    {"1e950f", "ATmega328P", 128}, {"1e9516", "ATmega328PB", 128}, {"1e9514", "ATmega328", 128},
    {"1e940b", "ATmega168P", 128}, {"1e9406", "ATmega168", 128},   {"1e930f", "ATmega88P", 64},
    {"1e930a", "ATmega88", 64},    {"1e9205", "ATmega48", 64},     {"1e9307", "ATmega8", 64},
    {"1e9502", "ATmega32", 128},   {"1e9587", "ATmega32U4", 128},  {"1e960a", "ATmega644P", 256},
    {"1e9705", "ATmega1284P", 256}, {"1e9801", "ATmega2560", 256}, {"1e9703", "ATmega1280", 256},
    {"1e930b", "ATtiny85", 64},    {"1e9206", "ATtiny45", 64},     {"1e9108", "ATtiny25", 32},
    {"1e930c", "ATtiny84", 64},    {"1e9207", "ATtiny44", 64},     {"1e910b", "ATtiny24", 32},
    {"1e9007", "ATtiny13", 32},    {"1e910a", "ATtiny2313", 32},   {"1e920d", "ATtiny4313", 64},
};

const Part* findPart(const String& sig) {
  for (auto& p : PARTS) {
    if (sig == p.sig) return &p;
  }
  return nullptr;
}

String hex3(const uint8_t* s) {
  char b[7];
  snprintf(b, sizeof(b), "%02x%02x%02x", s[0], s[1], s[2]);
  return b;
}
}  // namespace

uint16_t AvrIsp::pageSizeFor(const String& signature) {
  const Part* p = findPart(signature);
  return p ? p->pagesize : 0;
}

String AvrIsp::readSignatureHex() {
  for (uint8_t i = 0; i < 3; i++) sig_[i] = spi(0x30, 0x00, i, 0x00);
  return hex3(sig_);
}

// ---------------------------------------------------------------------------
// Recording of avrdude sessions

void AvrIsp::recBegin() {
  store::clearTmp("avr");
  LittleFS.mkdir(store::tmpDir("avr"));
  recMeta_ = ImageMeta();
  recMeta_.type = "avr";
  recMeta_.source = "recorded";
  recMeta_.erase = false;
  sigSeen_ = false;
  recFile_ = LittleFS.open(store::tmpDir("avr") + "/flash.rec", "w");
  recActive_ = static_cast<bool>(recFile_);
}

void AvrIsp::recAbort(const char* why) {
  if (!recActive_) return;
  recActive_ = false;
  recFile_.close();
  store::clearTmp("avr");
  consoleNotify("Recorder: not saving this avrdude session (%s).", why);
}

void AvrIsp::recChunk(uint32_t byteAddr, const uint8_t* data, uint16_t len) {
  if (!recActive_ || !len) return;
  if (!store::ensureSpace(len + 6)) {
    recAbort("image store is full of pinned images");
    return;
  }
  uint8_t hdr[6] = {uint8_t(byteAddr), uint8_t(byteAddr >> 8), uint8_t(byteAddr >> 16),
                    uint8_t(byteAddr >> 24), uint8_t(len), uint8_t(len >> 8)};
  if (recFile_.write(hdr, 6) != 6 || recFile_.write(data, len) != len) {
    recAbort("write failed");
    return;
  }
  recMeta_.flashBytes += len;
}

void AvrIsp::recEnd() {
  if (!recActive_) return;
  recActive_ = false;
  recFile_.close();
  if (recMeta_.flashBytes == 0) {  // read-only session (verify, dump, fuses only)
    store::clearTmp("avr");
    return;
  }
  if (sigSeen_) recMeta_.signature = hex3(sig_);
  const Part* p = findPart(recMeta_.signature);
  String part = p ? String(p->name) : (recMeta_.signature.length() ? "AVR " + recMeta_.signature : "AVR");
  recMeta_.name = part + " (" + String(recMeta_.flashBytes / 1024.0f, 1) + " KB)";
  uint32_t id = store::commitTmp("avr", recMeta_);
  if (id) {
    consoleNotify("Recorder: saved avrdude session as image #%lu (%s).", (unsigned long)id,
                  recMeta_.name.c_str());
  }
}

// ---------------------------------------------------------------------------
// Replay

bool AvrIsp::replay(const ImageMeta& m, Progress progress, String& err) {
  uint32_t total = m.flashBytes * 2;  // write + verify
  param_ = Param();
  userSckHz_ = 0;

  progress(0, total, "Entering programming mode...");
  if (!startPmode()) {
    err = "target did not enter programming mode (check wiring, power and voltage levels)";
    return false;
  }
  struct Exit {
    AvrIsp* isp;
    ~Exit() { isp->endPmode(); }
  } exitGuard{this};

  String sig = readSignatureHex();
  if (sig == "000000" || sig == "ffffff") {
    err = "no valid signature (" + sig + "): is the target connected and powered?";
    return false;
  }
  if (m.signature.length() && sig != m.signature) {
    err = "wrong chip: image is for " + m.signature + ", target is " + sig;
    return false;
  }
  uint16_t pagesize = m.pagesize ? m.pagesize : pageSizeFor(sig);
  if (!pagesize) {
    err = "unknown chip " + sig + ": record one avrdude session first so the page size is known";
    return false;
  }
  param_.pagesize = pagesize;
  const Part* part = findPart(sig);
  progress(0, total, String("Found ") + (part ? part->name : sig.c_str()));

  if (m.erase) {
    progress(0, total, "Erasing chip...");
    spi(0xAC, 0x80, 0x00, 0x00);
    delay(30);
  }

  String path = store::dir(m.id) + "/flash.rec";
  const uint32_t pageWords = pagesize / 2;
  uint32_t done = 0;

  // Pass 1: write. Pass 2: read back and compare.
  for (int pass = 0; pass < 2; pass++) {
    File f = LittleFS.open(path, "r");
    if (!f) {
      err = "image data missing";
      return false;
    }
    int32_t ext = -1;
    int64_t page = -1;
    uint8_t hdr[6];
    while (f.read(hdr, 6) == 6) {
      uint32_t addr = hdr[0] | (hdr[1] << 8) | (hdr[2] << 16) | (uint32_t(hdr[3]) << 24);
      uint16_t len = hdr[4] | (hdr[5] << 8);
      if (len > sizeof(buff_) || f.read(buff_, len) != len) {
        err = "image data corrupt";
        return false;
      }
      for (uint16_t i = 0; i < len; i++) {
        uint32_t a = addr + i;
        uint32_t word = a >> 1;
        uint8_t hi = (a & 1) << 3;
        if (pass == 0) {
          uint32_t pg = word & ~(pageWords - 1);
          if (page >= 0 && pg != page) {
            spi(0x4C, (page >> 8) & 0xFF, page & 0xFF, 0);
            delay(PAGE_WRITE_MS);
          }
          page = pg;
        }
        if (int32_t(word >> 16) != ext) {
          ext = word >> 16;
          spi(0x4D, 0x00, ext, 0x00);  // extended address (parts over 128 KB)
        }
        if (pass == 0) {
          spi(0x40 | hi, (word >> 8) & 0xFF, word & 0xFF, buff_[i]);
        } else {
          uint8_t got = spi(0x20 | hi, (word >> 8) & 0xFF, word & 0xFF, 0);
          if (got != buff_[i]) {
            char b[96];
            snprintf(b, sizeof(b), "verify FAILED at 0x%05lx: read 0x%02x, expected 0x%02x",
                     (unsigned long)a, got, buff_[i]);
            err = b;
            return false;
          }
        }
      }
      done += len;
      progress(done, total, pass == 0 ? "Writing flash..." : "Verifying flash...");
    }
    if (pass == 0 && page >= 0) {
      if (int32_t(page >> 16) != ext) spi(0x4D, 0x00, page >> 16, 0x00);
      spi(0x4C, (page >> 8) & 0xFF, page & 0xFF, 0);
      delay(PAGE_WRITE_MS);
    }
    f.close();
  }

  auto fuse = [&](int16_t v, uint8_t cmd, const char* name) {
    if (v < 0) return;
    progress(total, total, String("Writing ") + name + "...");
    spi(0xAC, cmd, 0x00, static_cast<uint8_t>(v));
    delay(10);
  };
  fuse(m.lfuse, 0xA0, "low fuse");
  fuse(m.hfuse, 0xA8, "high fuse");
  fuse(m.efuse, 0xA4, "extended fuse");
  fuse(m.lock, 0xE0, "lock bits");  // last, so it can't block the steps above

  progress(total, total, "Done");
  return true;
}
