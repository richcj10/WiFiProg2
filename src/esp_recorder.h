#pragma once
#include <Arduino.h>
#include <FS.h>

#include "esp_proto.h"
#include "store.h"

// Watches an esptool session through the RFC2217 bridge and saves what was flashed.
//  - FLASH_DEFL_DATA / FLASH_DATA payloads are stored exactly as sent (already compressed)
//  - the MD5 the target reports for each region becomes the replay check
//  - chip type comes from esptool's own detection (GET_SECURITY_INFO / magic register)
// Recording never interferes with the bridge: on any storage problem it just stops recording.
class EspRecorder {
 public:
  void begin();
  void host(const uint8_t* d, size_t n);    // bytes going to the target
  void target(const uint8_t* d, size_t n);  // bytes coming from the target
  uint32_t end();                           // commit; returns the new image id or 0

 private:
  void onHostFrame(const uint8_t* f, size_t n);
  void onTargetFrame(const uint8_t* f, size_t n);
  void startSegment(bool compressed, uint32_t size, uint32_t blocks, uint32_t offset);
  void closeSegment();
  void abort(const char* why);

  espproto::SlipDecoder<0x4000 + 64> hostSlip_;
  espproto::SlipDecoder<512> targetSlip_;

  bool active_ = false;
  bool failed_ = false;
  ImageMeta meta_;
  File file_;
  bool segOpen_ = false;
  EspSegment seg_;
  uint32_t segBlocks_ = 0, nextSeq_ = 0;
  uint32_t lastReadReg_ = 0;
  uint32_t md5Addr_ = 0, md5Len_ = 0;
};
