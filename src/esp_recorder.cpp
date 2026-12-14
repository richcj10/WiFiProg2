#include "esp_recorder.h"

#include <LittleFS.h>

#include "console.h"

using namespace espproto;

namespace {
String toHex(const uint8_t* p, size_t n) {
  static const char* hex = "0123456789abcdef";
  String s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; i++) {
    s += hex[p[i] >> 4];
    s += hex[p[i] & 15];
  }
  return s;
}

bool isHexText(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (!isxdigit(p[i])) return false;
  }
  return true;
}
}  // namespace

namespace {
constexpr size_t RING_BYTES = 48 * 1024;            // ~3 esptool blocks
constexpr TickType_t PUSH_WAIT = pdMS_TO_TICKS(2000);  // then give up recording, never the upload
}  // namespace

void EspRecorder::taskMain(void* arg) {
  auto* self = static_cast<EspRecorder*>(arg);
  for (;;) {
    size_t len = 0;
    auto* item = static_cast<uint8_t*>(xRingbufferReceive(self->rb_, &len, portMAX_DELAY));
    if (!item) continue;
    if (len > 1) {
      if (item[0] == 'h') self->hostNow(item + 1, len - 1);
      else self->targetNow(item + 1, len - 1);
    }
    vRingbufferReturnItem(self->rb_, item);
    self->processed_ = self->processed_ + 1;
  }
}

void EspRecorder::push(uint8_t dir, const uint8_t* d, size_t n) {
  if (!rb_ || overflow_ || !n) return;
  void* p = nullptr;
  if (xRingbufferSendAcquire(rb_, &p, n + 1, PUSH_WAIT) != pdTRUE || !p) {
    overflow_ = true;  // the task reports it (and stops recording) when it catches up
    return;
  }
  static_cast<uint8_t*>(p)[0] = dir;
  memcpy(static_cast<uint8_t*>(p) + 1, d, n);
  xRingbufferSendComplete(rb_, p);
  pushed_ = pushed_ + 1;
}

void EspRecorder::drain() {
  uint32_t start = millis();
  while (processed_ != pushed_ && millis() - start < 15000) delay(2);
}

void EspRecorder::begin() {
  if (!rb_) {
    rb_ = xRingbufferCreate(RING_BYTES, RINGBUF_TYPE_NOSPLIT);
    if (rb_) xTaskCreatePinnedToCore(taskMain, "recorder", 6144, this, 2, nullptr, 0);
  }
  drain();
  pushed_ = processed_ = 0;
  overflow_ = false;
  store::clearTmp("esp");
  LittleFS.mkdir(store::tmpDir("esp"));
  hostSlip_.reset();
  targetSlip_.reset();
  meta_ = ImageMeta();
  meta_.type = "esp";
  meta_.source = "recorded";
  segOpen_ = false;
  failed_ = false;
  active_ = true;
  lastReadReg_ = md5Addr_ = md5Len_ = 0;
  prog_ = Progress();
}

void EspRecorder::abort(const char* why) {
  if (failed_) return;
  failed_ = true;
  if (file_) file_.close();
  segOpen_ = false;
  store::clearTmp("esp");
  consoleNotify("Recorder: not saving this esptool session (%s).", why);
}

void EspRecorder::host(const uint8_t* d, size_t n) {
  if (!active_) return;
  if (rb_) push('h', d, n);
  else hostNow(d, n);  // no RAM for the buffer: record inline (slower)
}

void EspRecorder::target(const uint8_t* d, size_t n) {
  if (!active_ || failed_) return;
  if (rb_) push('t', d, n);
  else targetNow(d, n);
}

void EspRecorder::hostNow(const uint8_t* d, size_t n) {
  if (!active_) return;  // keep parsing after a recording failure: progress still matters
  if (overflow_) abort("store too slow, buffer full");
  for (size_t i = 0; i < n; i++) {
    if (hostSlip_.feed(d[i])) onHostFrame(hostSlip_.frame(), hostSlip_.length());
  }
}

void EspRecorder::targetNow(const uint8_t* d, size_t n) {
  if (!active_ || failed_) return;
  for (size_t i = 0; i < n; i++) {
    if (targetSlip_.feed(d[i])) onTargetFrame(targetSlip_.frame(), targetSlip_.length());
  }
}

void EspRecorder::startSegment(bool compressed, uint32_t size, uint32_t blocks, uint32_t offset) {
  closeSegment();
  seg_ = EspSegment();
  seg_.offset = offset;
  seg_.size = size;
  seg_.compressed = compressed;
  segBlocks_ = blocks;
  nextSeq_ = 0;
  file_ = LittleFS.open(store::segPath(store::tmpDir("esp"), meta_.segs.size()), "w");
  if (!file_) {
    abort("cannot create file");
    return;
  }
  segOpen_ = true;
}

void EspRecorder::closeSegment() {
  if (!segOpen_) return;
  segOpen_ = false;
  file_.close();
  String path = store::segPath(store::tmpDir("esp"), meta_.segs.size());
  if (segBlocks_ && nextSeq_ == segBlocks_) {
    meta_.segs.push_back(seg_);
  } else {
    LittleFS.remove(path);  // incomplete write (esptool aborted): don't keep it
  }
}

void EspRecorder::onHostFrame(const uint8_t* f, size_t n) {
  if (n < 8 || f[0] != 0x00) return;
  uint8_t cmd = f[1];
  size_t size = f[2] | (f[3] << 8);
  if (size + 8 > n) return;
  const uint8_t* d = f + 8;

  switch (cmd) {
    case FLASH_DEFL_BEGIN:
    case FLASH_BEGIN:
      if (size >= 16) {
        prog_.writing = true;
        prog_.offset = u32(d + 12);
        prog_.blocks = u32(d + 4);
        prog_.done = 0;
        prog_.regions++;
        if (!failed_) startSegment(cmd == FLASH_DEFL_BEGIN, u32(d), u32(d + 4), u32(d + 12));
      }
      break;

    case FLASH_DEFL_DATA:
    case FLASH_DATA: {
      if (size >= 16 && prog_.writing && u32(d + 4) + 1 > prog_.done) prog_.done = u32(d + 4) + 1;
      if (!segOpen_ || size < 16) break;
      uint32_t len = u32(d);
      uint32_t seq = u32(d + 4);
      if (len + 16 > size) break;
      if (seq + 1 == nextSeq_) break;  // esptool retransmitted the previous block
      if (seq != nextSeq_) {
        abort("blocks out of order");
        break;
      }
      if (!store::ensureSpace(len)) {
        abort("image store is full of pinned images");
        break;
      }
      if (file_.write(d + 16, len) != len) {
        abort("write failed");
        break;
      }
      seg_.stored += len;
      nextSeq_++;
      break;
    }

    case FLASH_DEFL_END:
    case FLASH_END:
      prog_.writing = false;
      closeSegment();
      break;

    case SPI_FLASH_MD5:
      if (size >= 8) {
        md5Addr_ = u32(d);
        md5Len_ = u32(d + 4);
      }
      break;

    case READ_REG:
      if (size >= 4) lastReadReg_ = u32(d);
      break;

    default:
      break;
  }
}

void EspRecorder::onTargetFrame(const uint8_t* f, size_t n) {
  if (n < 8 || f[0] != 0x01) return;
  uint8_t cmd = f[1];
  size_t size = f[2] | (f[3] << 8);
  if (size + 8 > n) return;
  uint32_t value = u32(f + 4);
  const uint8_t* d = f + 8;

  switch (cmd) {
    case READ_REG:
      if (lastReadReg_ == CHIP_DETECT_MAGIC_REG) meta_.magic = value;
      break;

    case GET_SECURITY_INFO:
      // flags(4) crypt_cnt(1) key_purposes(7) chip_id(4) eco(4) + status
      if (size >= 20 + 2 && d[20] == 0) meta_.chipId = static_cast<int32_t>(u32(d + 12));
      break;

    case SPI_FLASH_MD5: {
      String md5;
      if (size >= 32 + 2 && isHexText(d, 32) && d[32] == 0) {
        char text[33];  // ROM: ASCII hex (not NUL-terminated)
        memcpy(text, d, 32);
        text[32] = 0;
        md5 = text;
        md5.toLowerCase();
      } else if (size >= 16 + 2 && d[16] == 0) {
        md5 = toHex(d, 16);  // stub: raw bytes
      }
      if (md5.isEmpty()) break;
      if (segOpen_ && seg_.offset == md5Addr_) {
        seg_.md5 = md5;
        seg_.md5Len = md5Len_;
        closeSegment();  // verified: this region is complete
      } else {
        for (auto& s : meta_.segs) {
          if (s.offset == md5Addr_) {
            s.md5 = md5;
            s.md5Len = md5Len_;
          }
        }
      }
      break;
    }

    default:
      break;
  }
}

uint32_t EspRecorder::end() {
  if (!active_) return 0;
  drain();  // let the task finish what is buffered before committing
  if (overflow_) abort("store too slow, buffer full");
  active_ = false;
  prog_.writing = false;
  if (prog_.regions) prog_.endedAtMs = millis() | 1;  // never 0: 0 means "no result"
  if (failed_) return 0;
  closeSegment();
  if (meta_.segs.empty()) {
    store::clearTmp("esp");
    return 0;
  }
  meta_.chip = chipName(meta_.chipId, meta_.magic);
  String where;
  for (auto& s : meta_.segs) {
    if (where.length()) where += ",";
    where += "0x" + String(s.offset, HEX);
  }
  meta_.name = (meta_.chip.length() ? meta_.chip : String("ESP")) + " @ " + where;
  uint32_t id = store::commitTmp("esp", meta_);
  prog_.savedId = id;
  if (id) {
    consoleNotify("Recorder: saved esptool session as image #%lu (%s).", (unsigned long)id, meta_.name.c_str());
  }
  return id;
}
