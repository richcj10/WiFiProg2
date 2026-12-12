#pragma once
#include <Arduino.h>

#include <functional>

#include "esp_proto.h"
#include "store.h"

// Programs a stored image into an ESP target through its ROM serial bootloader (no stub):
// reset into bootloader, sync, identify chip, raise baud, write each region, verify MD5, reset.
class EspLoader {
 public:
  using Progress = std::function<void(uint32_t done, uint32_t total, const String& msg)>;
  bool program(const ImageMeta& m, Progress progress, String& err);

 private:
  struct Resp {
    uint32_t value = 0;
    uint8_t data[64];
    size_t len = 0;
    bool ok = false;
  };

  void enterBootloader();
  bool sync();
  bool command(uint8_t cmd, const uint8_t* data, size_t len, uint32_t checksum, uint32_t timeoutMs,
               Resp& r);
  void sendSlip(const uint8_t* p, size_t n);
  bool writeSegment(const String& path, const EspSegment& s, uint32_t& done, uint32_t total,
                    Progress& progress, String& err);
  String flashMd5(uint32_t addr, uint32_t len, String& err);

  espproto::SlipDecoder<128> slip_;
  bool encryptedParam_ = false;  // ROMs newer than the ESP32 take a 5th FLASH_BEGIN word
};
