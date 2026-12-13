#pragma once
#include <Arduino.h>
#include <WiFiClient.h>

#include "esp_recorder.h"

// RFC2217 (telnet COM-PORT-OPTION) server bridging one TCP client to the target UART.
// DTR/RTS drive target BOOT/EN with the usual ESP auto-reset logic, so
//   esptool --port rfc2217://espprog2.local:4000 ...
// resets the target into its ROM bootloader by itself.
class Rfc2217Server {
 public:
  void begin();
  void serve(WiFiClient& client);  // blocks until the client disconnects
  uint32_t baud() const { return baud_; }
  EspRecorder::Progress flashProgress() const { return recorder_.progress(); }

 private:
  void onNetByte(uint8_t b);
  void onOption(uint8_t cmd, uint8_t opt);
  void onSubnegotiation();
  void reply(uint8_t cmd, const uint8_t* data, size_t len);
  void sendRaw(const uint8_t* data, size_t len);
  void applyControlLines();
  void serviceControlLines();
  void setEnLow(bool low);
  void setIo0Low(bool low);
  void releaseTarget();

  enum class St { Data, Iac, Opt, Sb, SbIac };
  WiFiClient* c_ = nullptr;
  St st_ = St::Data;
  uint8_t optCmd_ = 0;
  uint8_t sb_[32];
  size_t sbLen_ = 0;
  bool weDo_[256];
  bool theyDo_[256];
  bool dtr_ = false;
  bool rts_ = false;
  bool paused_ = false;
  // Actual pin state and the timed releases that stand in for the EN capacitor.
  bool enLow_ = false;
  bool io0Low_ = false;
  bool enReleasePending_ = false;
  uint32_t enReleaseAt_ = 0;
  bool io0Hold_ = false;
  uint32_t io0HoldUntil_ = 0;
  uint32_t baud_ = 115200;
  EspRecorder recorder_;  // saves what esptool flashes through the bridge
};
