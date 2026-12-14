#pragma once
#include <Arduino.h>
#include <FS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/ringbuf.h>

#include "esp_proto.h"
#include "store.h"

// Watches an esptool session through the RFC2217 bridge and saves what was flashed.
//  - FLASH_DEFL_DATA / FLASH_DATA payloads are stored exactly as sent (already compressed)
//  - the MD5 the target reports for each region becomes the replay check
//  - chip type comes from esptool's own detection (GET_SECURITY_INFO / magic register)
// Recording never interferes with the bridge: on any storage problem it just stops recording.
// host()/target() only copy the bytes into a RAM ring buffer; a background task parses them
// and writes the files. Flash erases for the store then no longer hold up the target's
// replies to esptool (they used to cost ~300 ms per 16 KB block).
class EspRecorder {
 public:
  // Live esptool write progress, tracked even when recording has stopped.
  struct Progress {
    bool writing = false;    // between FLASH_BEGIN and FLASH_END
    uint32_t offset = 0;     // flash address of the region being written
    uint32_t blocks = 0;     // blocks in this region
    uint32_t done = 0;       // blocks sent so far
    uint8_t regions = 0;     // regions started this session
    uint32_t endedAtMs = 0;  // millis() when a session that wrote something ended
    uint32_t savedId = 0;    // image id it was stored as, 0 if not stored
    uint8_t pct() const { return blocks ? static_cast<uint8_t>(min<uint32_t>(100, 100 * done / blocks)) : 0; }
  };
  Progress progress() const { return prog_; }

  void begin();
  void host(const uint8_t* d, size_t n);    // bytes going to the target
  void target(const uint8_t* d, size_t n);  // bytes coming from the target
  uint32_t end();                           // commit; returns the new image id or 0

 private:
  static void taskMain(void* self);
  void push(uint8_t dir, const uint8_t* d, size_t n);
  void drain();  // wait until the task has processed everything pushed
  void hostNow(const uint8_t* d, size_t n);
  void targetNow(const uint8_t* d, size_t n);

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
  Progress prog_;

  RingbufHandle_t rb_ = nullptr;
  volatile uint32_t pushed_ = 0, processed_ = 0;
  volatile bool overflow_ = false;  // the task fell too far behind: stop recording
};
