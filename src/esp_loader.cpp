#include "esp_loader.h"

#include <LittleFS.h>

#include "config.h"

using namespace espproto;

namespace {
constexpr uint32_t ROM_BLOCK = 0x400;      // write block size the ROM loader accepts
constexpr uint32_t FAST_BAUD = 460800;
constexpr uint32_t BOOT_BAUD = 115200;

void put32(uint8_t* p, uint32_t v) {
  p[0] = v;
  p[1] = v >> 8;
  p[2] = v >> 16;
  p[3] = v >> 24;
}

uint32_t eraseTimeoutMs(uint32_t bytes) {
  return max<uint32_t>(3000, static_cast<uint32_t>(30000ULL * bytes / (1024 * 1024)) + 1000);
}

uint8_t pkt[8 + 16 + ROM_BLOCK];
uint8_t blk[ROM_BLOCK];
}  // namespace

void EspLoader::sendSlip(const uint8_t* p, size_t n) {
  static uint8_t out[2 * sizeof(pkt) + 2];
  size_t k = 0;
  out[k++] = 0xC0;
  for (size_t i = 0; i < n; i++) {
    if (p[i] == 0xC0) {
      out[k++] = 0xDB;
      out[k++] = 0xDC;
    } else if (p[i] == 0xDB) {
      out[k++] = 0xDB;
      out[k++] = 0xDD;
    } else {
      out[k++] = p[i];
    }
  }
  out[k++] = 0xC0;
  Serial1.write(out, k);
}

bool EspLoader::command(uint8_t cmd, const uint8_t* data, size_t len, uint32_t checksum,
                        uint32_t timeoutMs, Resp& r) {
  pkt[0] = 0x00;
  pkt[1] = cmd;
  pkt[2] = len & 0xFF;
  pkt[3] = len >> 8;
  put32(pkt + 4, checksum);
  if (len) memcpy(pkt + 8, data, len);
  sendSlip(pkt, 8 + len);

  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    while (Serial1.available()) {
      if (!slip_.feed(Serial1.read())) continue;
      const uint8_t* f = slip_.frame();
      size_t n = slip_.length();
      if (n < 8 || f[0] != 0x01 || f[1] != cmd) continue;
      size_t dlen = min<size_t>(f[2] | (f[3] << 8), n - 8);
      r.value = u32(f + 4);
      r.len = min(dlen, sizeof(r.data));
      memcpy(r.data, f + 8, r.len);
      // ROM loaders end the payload with 4 status bytes (stub: 2); first one is 0 on success.
      size_t statusAt = dlen >= 4 ? dlen - 4 : (dlen >= 2 ? dlen - 2 : 0);
      r.ok = dlen >= 2 && f[8 + statusAt] == 0;
      return true;
    }
    delay(1);
  }
  return false;
}

void EspLoader::enterBootloader() {
  // Same sequence esptool uses on the classic DTR/RTS auto-reset circuit.
  digitalWrite(pins::TGT_BOOT, HIGH);
  digitalWrite(pins::TGT_RST, LOW);
  delay(100);
  digitalWrite(pins::TGT_BOOT, LOW);
  digitalWrite(pins::TGT_RST, HIGH);
  delay(50);
  digitalWrite(pins::TGT_BOOT, HIGH);
}

bool EspLoader::sync() {
  uint8_t data[36] = {0x07, 0x07, 0x12, 0x20};
  memset(data + 4, 0x55, 32);
  for (int attempt = 0; attempt < 8; attempt++) {
    Resp r;
    if (command(SYNC, data, sizeof(data), 0, 120, r)) {
      // The ROM answers a SYNC several times; drain the extra replies.
      uint32_t t0 = millis();
      while (millis() - t0 < 120) {
        while (Serial1.available()) Serial1.read();
        delay(5);
      }
      slip_.reset();
      return true;
    }
  }
  return false;
}

String EspLoader::flashMd5(uint32_t addr, uint32_t len, String& err) {
  uint8_t p[16];
  put32(p, addr);
  put32(p + 4, len);
  put32(p + 8, 0);
  put32(p + 12, 0);
  Resp r;
  uint32_t timeout = max<uint32_t>(3000, static_cast<uint32_t>(8000ULL * len / (1024 * 1024)) + 2000);
  if (!command(SPI_FLASH_MD5, p, sizeof(p), 0, timeout, r) || !r.ok) {
    err = "target did not return an MD5";
    return String();
  }
  String md5;
  if (r.len >= 32 + 2 && isxdigit(r.data[0])) {
    for (int i = 0; i < 32; i++) md5 += static_cast<char>(tolower(r.data[i]));
  } else if (r.len >= 16) {
    static const char* hex = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
      md5 += hex[r.data[i] >> 4];
      md5 += hex[r.data[i] & 15];
    }
  }
  return md5;
}

bool EspLoader::writeSegment(const String& path, const EspSegment& s, uint32_t& done, uint32_t total,
                             Progress& progress, String& err) {
  File f = LittleFS.open(path, "r");
  if (!f) {
    err = "segment file missing";
    return false;
  }
  uint32_t blocks = (s.stored + ROM_BLOCK - 1) / ROM_BLOCK;
  uint32_t eraseSize = ((s.size + ROM_BLOCK - 1) / ROM_BLOCK) * ROM_BLOCK;

  uint8_t p[20];
  put32(p, s.compressed ? eraseSize : s.size);
  put32(p + 4, blocks);
  put32(p + 8, ROM_BLOCK);
  put32(p + 12, s.offset);
  put32(p + 16, 0);  // not encrypted
  size_t plen = encryptedParam_ ? 20 : 16;

  progress(done, total, "Erasing 0x" + String(s.offset, HEX) + "...");
  Resp r;
  if (!command(s.compressed ? FLASH_DEFL_BEGIN : FLASH_BEGIN, p, plen, 0, eraseTimeoutMs(eraseSize), r) ||
      !r.ok) {
    err = "target rejected flash begin at 0x" + String(s.offset, HEX);
    return false;
  }

  for (uint32_t seq = 0; seq < blocks; seq++) {
    size_t n = f.read(blk, ROM_BLOCK);
    if (n == 0) {
      err = "segment file truncated";
      return false;
    }
    size_t len = n;
    if (!s.compressed && n < ROM_BLOCK) {
      memset(blk + n, 0xFF, ROM_BLOCK - n);  // raw writes are whole blocks
      len = ROM_BLOCK;
    }
    uint8_t hdr[16];
    put32(hdr, len);
    put32(hdr + 4, seq);
    put32(hdr + 8, 0);
    put32(hdr + 12, 0);
    static uint8_t data[16 + ROM_BLOCK];
    memcpy(data, hdr, 16);
    memcpy(data + 16, blk, len);
    uint32_t chk = 0xEF;
    for (size_t i = 0; i < len; i++) chk ^= blk[i];

    bool ok = false;
    for (int attempt = 0; attempt < 3 && !ok; attempt++) {
      ok = command(s.compressed ? FLASH_DEFL_DATA : FLASH_DATA, data, 16 + len, chk, 10000, r) && r.ok;
    }
    if (!ok) {
      err = "write failed at 0x" + String(s.offset, HEX) + " block " + String(seq);
      return false;
    }
    done += n;
    if ((seq & 7) == 7 || seq + 1 == blocks) {
      progress(done, total, "Writing 0x" + String(s.offset, HEX) + " (" + String(seq + 1) + "/" +
                                String(blocks) + ")");
    }
  }
  f.close();

  if (s.md5.length()) {
    progress(done, total, "Verifying 0x" + String(s.offset, HEX) + "...");
    String got = flashMd5(s.offset, s.md5Len ? s.md5Len : s.size, err);
    if (got.isEmpty()) return false;
    if (got != s.md5) {
      err = "verify FAILED at 0x" + String(s.offset, HEX) + " (MD5 " + got + ", expected " + s.md5 + ")";
      return false;
    }
  }
  return true;
}

bool EspLoader::program(const ImageMeta& m, Progress progress, String& err) {
  uint32_t total = 0;
  for (auto& s : m.segs) total += s.stored;

  Serial1.updateBaudRate(BOOT_BAUD);
  slip_.reset();
  bool synced = false;
  for (int attempt = 0; attempt < 3 && !synced; attempt++) {
    progress(0, total, "Resetting target into bootloader...");
    enterBootloader();
    delay(50);
    while (Serial1.available()) Serial1.read();
    synced = sync();
  }
  if (!synced) {
    err = "no answer from the target's ROM bootloader (check wiring, EN/IO0 and power)";
    return false;
  }

  // Identify the chip.
  Resp r;
  int32_t chipId = -1;
  uint32_t magic = 0;
  encryptedParam_ = false;
  if (command(GET_SECURITY_INFO, nullptr, 0, 0, 500, r) && r.ok) {
    encryptedParam_ = true;  // only post-ESP32 ROMs support this command
    if (r.len >= 20 + 4) chipId = static_cast<int32_t>(u32(r.data + 12));
  }
  uint8_t reg[4];
  put32(reg, CHIP_DETECT_MAGIC_REG);
  if (command(READ_REG, reg, 4, 0, 500, r) && r.ok) magic = r.value;
  String found = chipName(chipId, magic);
  if (found.isEmpty()) found = "unknown chip";
  progress(0, total, "Found " + found);

  if (m.chipId >= 0 && chipId >= 0 && m.chipId != chipId) {
    err = "wrong chip: image is for " + m.chip + ", target is " + found;
    return false;
  }
  if (m.chipId < 0 && m.magic && magic && m.magic != magic) {
    err = "wrong chip: image is for " + m.chip + ", target is " + found;
    return false;
  }
  if (found == "ESP8266") {
    err = "ESP8266 replay is not supported";
    return false;
  }

  // Faster baud for the transfer.
  uint8_t baud[8];
  put32(baud, FAST_BAUD);
  put32(baud + 4, 0);
  if (command(CHANGE_BAUDRATE, baud, 8, 0, 1000, r) && r.ok) {
    Serial1.flush();
    delay(50);
    Serial1.updateBaudRate(FAST_BAUD);
    delay(50);
    while (Serial1.available()) Serial1.read();
    slip_.reset();
  }

  uint8_t attach[8] = {0};
  if (!command(SPI_ATTACH, attach, sizeof(attach), 0, 3000, r) || !r.ok) {
    err = "target could not attach its SPI flash";
    return false;
  }
  uint8_t params[24];
  put32(params, 0);
  put32(params + 4, 16 * 1024 * 1024);  // allow any address up to 16 MB
  put32(params + 8, 64 * 1024);
  put32(params + 12, 4 * 1024);
  put32(params + 16, 256);
  put32(params + 20, 0xFFFF);
  command(SPI_SET_PARAMS, params, sizeof(params), 0, 3000, r);

  uint32_t done = 0;
  String d = store::dir(m.id);
  for (size_t i = 0; i < m.segs.size(); i++) {
    if (!writeSegment(store::segPath(d, i), m.segs[i], done, total, progress, err)) return false;
  }

  progress(total, total, "Done, restarting target");
  digitalWrite(pins::TGT_BOOT, HIGH);
  digitalWrite(pins::TGT_RST, LOW);
  delay(100);
  digitalWrite(pins::TGT_RST, HIGH);
  return true;
}
