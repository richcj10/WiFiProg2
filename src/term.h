#pragma once
#include <Arduino.h>

// Web terminal: a WebSocket on PORT_TERM bridging one browser tab to the target UART.
//   browser -> board  binary frame: bytes for the target    text frame: "baud 115200"
//   board -> browser  binary frame: bytes from the target   text frame: status JSON
//                     {"state":"open|paused|waiting","baud":115200,"msg":"..."}
// The terminal yields the UART to any ESP upload (esptool or a replay) and takes it back
// when the upload is done. A newer browser tab replaces an older one.
void termBegin();  // starts the server task

struct TermStatus {
  bool connected;  // a browser tab is attached
  bool owns;       // and it holds the UART
  String peer;
  uint32_t baud;
};
TermStatus termStatus();
