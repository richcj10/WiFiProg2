#pragma once
#include <Arduino.h>
#include <FS.h>
#include <WiFiClient.h>

#include <functional>

#include "store.h"

// STK500v1 (ArduinoISP-compatible) AVR ISP programmer served over TCP.
// avrdude -c arduino -p m328p -P net:espprog2.local:328 ...
//
// Sessions that write flash are recorded to the image store (flash chunks, chip erase,
// fuses, lock bits, signature) and can be replayed with replay().
class AvrIsp {
 public:
  using Progress = std::function<void(uint32_t done, uint32_t total, const String& msg)>;

  void begin();
  void serve(WiFiClient& client);  // blocks until the client disconnects
  uint32_t lastSckHz() const { return sckHz_; }

  // Pulse the target's RESET low (AVR, active low), then release it to high-Z.
  // Caller must hold the ISP lock.
  void resetTarget();

  // Program a stored AVR image: signature check, erase, write, read-back verify, fuses.
  bool replay(const ImageMeta& m, Progress progress, String& err);

  // Page size in bytes for a known signature ("1e950f"), 0 if unknown.
  static uint16_t pageSizeFor(const String& signature);

 private:
  struct Param {
    uint8_t devicecode = 0;
    uint16_t pagesize = 128;
    uint16_t eepromsize = 1024;
    uint32_t flashsize = 0;
    bool rstActiveHigh = false;
  };

  int getch();
  void fill(uint16_t n);
  void put(uint8_t b) { if (outLen_ < sizeof(out_)) out_[outLen_++] = b; }
  void flushOut();
  void emptyReply();
  void byteReply(uint8_t b);

  void command(uint8_t ch);
  void setParameters();
  void getVersion(uint8_t c);
  void programPage();
  uint8_t writeFlashPages(uint16_t length);
  uint8_t writeEeprom(uint16_t length);
  void readPage();
  void readSignature();
  void universal();

  bool startPmode();
  bool tryPmode(uint32_t hz);
  void endPmode();
  void setReset(bool active);
  void releaseReset();  // idle level for the RESET line (target running)
  uint8_t spi(uint8_t a, uint8_t b, uint8_t c, uint8_t d);
  uint32_t currentPage() const;
  String readSignatureHex();

  // recording
  void recBegin();
  void recChunk(uint32_t byteAddr, const uint8_t* data, uint16_t len);
  void recAbort(const char* why);
  void recEnd();

  WiFiClient* c_ = nullptr;
  bool failed_ = false;
  bool pmode_ = false;
  uint32_t here_ = 0;        // word address
  uint32_t sckHz_ = 0;       // SCK used by the current/last session
  uint32_t userSckHz_ = 0;   // set by avrdude -B, 0 = auto
  Param param_;
  uint8_t buff_[512];
  uint8_t out_[600];
  size_t outLen_ = 0;

  bool recActive_ = false;
  File recFile_;
  ImageMeta recMeta_;
  uint8_t sig_[3] = {0, 0, 0};
  bool sigSeen_ = false;
};
