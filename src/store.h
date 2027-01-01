#pragma once
#include <Arduino.h>
#include <vector>

// Firmware image store on LittleFS.
//   /img/<id>/meta.json   metadata
//   /img/<id>/s<n>.bin    ESP32 segments (deflate stream as sent by esptool, or raw)
//   /img/<id>/flash.rec   AVR / PIC HEX data: [u32 byte addr][u16 len][data] ... (addresses as in the HEX file)
// Oldest unpinned images are evicted automatically when space runs out.

struct EspSegment {
  uint32_t offset = 0;     // flash address on the target
  uint32_t size = 0;       // uncompressed bytes the target writes (erase size)
  uint32_t stored = 0;     // bytes in s<n>.bin
  bool compressed = false; // s<n>.bin is a zlib stream (FLASH_DEFL_*) rather than raw data
  String md5;              // lowercase hex of the written data as reported by the target
  uint32_t md5Len = 0;     // length the md5 covers
};

struct ImageMeta {
  uint32_t id = 0;
  String name;
  String type;    // "esp", "avr" or "pic"
  String source;  // "recorded" or "uploaded"
  uint32_t created = 0;  // unix time, 0 if the clock was not set
  bool pinned = false;
  uint32_t bytes = 0;    // storage used

  // ESP32
  String chip;
  int32_t chipId = -1;
  uint32_t magic = 0;
  std::vector<EspSegment> segs;

  // AVR
  String signature;  // e.g. "1e950f", empty if unknown
  uint16_t pagesize = 0;
  uint32_t flashBytes = 0;
  bool erase = true;
  int16_t lfuse = -1, hfuse = -1, efuse = -1, lock = -1;
};

namespace store {
bool begin();
std::vector<ImageMeta> list();  // newest first
bool load(uint32_t id, ImageMeta& m);
bool saveMeta(const ImageMeta& m);
bool remove(uint32_t id);
String dir(uint32_t id);
String segPath(const String& dir, size_t n);

// Temporary directories for recordings/uploads in progress ("esp", "avr", "upload").
String tmpDir(const char* name);
void clearTmp(const char* name);
// Moves a temp directory to a new image id and writes its metadata. Returns the id or 0.
uint32_t commitTmp(const char* name, ImageMeta& m);

// Frees space for `bytes` more data by deleting the oldest unpinned images.
bool ensureSpace(size_t bytes);
size_t freeBytes();
size_t totalBytes();
uint32_t now();  // unix time if NTP has set the clock, else 0

String toJson(const ImageMeta& m);
}  // namespace store
