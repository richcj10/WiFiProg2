#include "pic_icsp.h"

#include "config.h"

namespace picicsp {
namespace {
uint32_t halfUs = 1;
bool pgdDriven = false;

inline void half() { delayMicroseconds(halfUs); }
}  // namespace

void begin(uint32_t halfPeriodUs) {
  halfUs = halfPeriodUs ? halfPeriodUs : 1;
  digitalWrite(pins::ISP_SCK, LOW);
  pinMode(pins::ISP_SCK, OUTPUT);
  pgdOutput();
  mclr(false);
}

void end() {
  pinMode(pins::ISP_SCK, INPUT);
  pinMode(pins::ISP_MOSI, INPUT);
  pgdDriven = false;
  mclr(false);
}

void mclr(bool low) {
  if (ISP_RESET_VIA_FET) {
    digitalWrite(pins::ISP_RESET, low ? HIGH : LOW);  // FET on pulls MCLR low
    pinMode(pins::ISP_RESET, OUTPUT);
  } else if (low) {
    digitalWrite(pins::ISP_RESET, LOW);
    pinMode(pins::ISP_RESET, OUTPUT);
  } else {
    pinMode(pins::ISP_RESET, INPUT);  // target pull-up takes MCLR high
  }
}

void pgdOutput() {
  digitalWrite(pins::ISP_MOSI, LOW);
  pinMode(pins::ISP_MOSI, OUTPUT);
  pgdDriven = true;
}

void pgdInput() {
  pinMode(pins::ISP_MOSI, INPUT);
  pgdDriven = false;
}

void out(uint32_t bits, uint8_t n, bool lsbFirst) {
  if (!pgdDriven) pgdOutput();
  for (uint8_t i = 0; i < n; i++) {
    bool b = lsbFirst ? (bits >> i) & 1 : (bits >> (n - 1 - i)) & 1;
    digitalWrite(pins::ISP_SCK, HIGH);
    digitalWrite(pins::ISP_MOSI, b);
    half();
    digitalWrite(pins::ISP_SCK, LOW);  // target latches here
    half();
  }
}

uint32_t in(uint8_t n, bool lsbFirst) {
  if (pgdDriven) pgdInput();
  uint32_t v = 0;
  for (uint8_t i = 0; i < n; i++) {
    digitalWrite(pins::ISP_SCK, HIGH);  // target drives PGD on the rising edge
    half();
    digitalWrite(pins::ISP_SCK, LOW);
    bool b = digitalRead(pins::ISP_MOSI);
    half();
    if (b) v |= lsbFirst ? (1UL << i) : (1UL << (n - 1 - i));
  }
  return v;
}

void clocks(uint8_t n) {
  for (uint8_t i = 0; i < n; i++) {
    digitalWrite(pins::ISP_SCK, HIGH);
    half();
    digitalWrite(pins::ISP_SCK, LOW);
    half();
  }
}
}  // namespace picicsp
