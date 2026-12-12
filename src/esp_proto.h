#pragma once
#include <Arduino.h>

// Espressif serial bootloader protocol helpers (SLIP-framed commands, as used by esptool).
namespace espproto {

enum Cmd : uint8_t {
  FLASH_BEGIN = 0x02,
  FLASH_DATA = 0x03,
  FLASH_END = 0x04,
  SYNC = 0x08,
  READ_REG = 0x0A,
  SPI_SET_PARAMS = 0x0B,
  SPI_ATTACH = 0x0D,
  CHANGE_BAUDRATE = 0x0F,
  FLASH_DEFL_BEGIN = 0x10,
  FLASH_DEFL_DATA = 0x11,
  FLASH_DEFL_END = 0x12,
  SPI_FLASH_MD5 = 0x13,
  GET_SECURITY_INFO = 0x14,
};

constexpr uint32_t CHIP_DETECT_MAGIC_REG = 0x40001000;

inline uint32_t u32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Incremental SLIP decoder. feed() returns true when a complete frame is in frame()/length().
// Frames longer than the buffer are dropped.
template <size_t N>
class SlipDecoder {
 public:
  bool feed(uint8_t b) {
    if (b == 0xC0) {
      bool done = inFrame_ && len_ > 0 && !overflow_;
      ready_ = done ? len_ : 0;
      inFrame_ = true;
      len_ = 0;
      esc_ = false;
      overflow_ = false;
      return done;
    }
    if (!inFrame_) return false;
    if (esc_) {
      b = b == 0xDC ? 0xC0 : b == 0xDD ? 0xDB : b;
      esc_ = false;
    } else if (b == 0xDB) {
      esc_ = true;
      return false;
    }
    if (len_ < N) buf_[len_++] = b;
    else overflow_ = true;
    return false;
  }
  const uint8_t* frame() const { return buf_; }
  size_t length() const { return ready_; }
  void reset() { inFrame_ = esc_ = overflow_ = false; len_ = ready_ = 0; }

 private:
  uint8_t buf_[N];
  size_t len_ = 0, ready_ = 0;
  bool inFrame_ = false, esc_ = false, overflow_ = false;
};

// Chip name from GET_SECURITY_INFO chip id (newer ROMs) or the magic register value.
inline const char* chipName(int32_t chipId, uint32_t magic) {
  switch (chipId) {
    case 0: return "ESP32";
    case 2: return "ESP32-S2";
    case 5: return "ESP32-C3";
    case 9: return "ESP32-S3";
    case 12: return "ESP32-C2";
    case 13: return "ESP32-C6";
    case 16: return "ESP32-H2";
    case 18: return "ESP32-P4";
    case 20: return "ESP32-C61";
    case 23: return "ESP32-C5";
    default: break;
  }
  switch (magic) {
    case 0x00f01d83: return "ESP32";
    case 0x000007c6: return "ESP32-S2";
    case 0x00000009: return "ESP32-S3";
    case 0x6921506f: case 0x1b31506f: case 0x4881606f: case 0x4361606f: return "ESP32-C3";
    case 0x6f51306f: case 0x7c41a06f: return "ESP32-C2";
    case 0x2ce0806f: return "ESP32-C6";
    case 0xd7b73e80: return "ESP32-H2";
    case 0xfff0c101: return "ESP8266";
    default: return "";
  }
}

}  // namespace espproto
