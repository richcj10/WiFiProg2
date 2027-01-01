#pragma once
#include <Arduino.h>

// Physical layer for Microchip ICSP (PIC and dsPIC) on the JTAG header, shared with the AVR ISP:
//   PGC  = TCK (pins::ISP_SCK, GPIO5)    clock, driven by us
//   PGD  = TDI (pins::ISP_MOSI, GPIO7)   data, bidirectional (the TXB0104 follows the direction)
//   MCLR = TMS (pins::ISP_RESET, GPIO4)  through the reset FET when ISP_RESET_VIA_FET
// Only bit timing and line control live here. The family protocols (PIC16F1 6-bit commands,
// PIC18-Q / PIC16F18 8-bit commands, dsPIC33 SIX/REGOUT) are built on top of it from
// Microchip's programming specifications. Callers must hold replay::lockIsp() while using it.
namespace picicsp {
void begin(uint32_t halfPeriodUs = 1);  // take PGC/PGD (both low), MCLR released
void end();                             // release every line; target runs

void mclr(bool low);  // true = hold the target's MCLR low (reset / LVP entry)

// Shift n bits out on PGD, data set up while PGC is high and latched on its falling edge.
void out(uint32_t bits, uint8_t n, bool lsbFirst);
// Shift n bits in (PGD becomes an input), sampling after each falling edge of PGC.
uint32_t in(uint8_t n, bool lsbFirst);
void clocks(uint8_t n);  // n clock pulses with PGD as it is
void pgdInput();         // stop driving PGD
void pgdOutput();        // drive PGD again (low)
}  // namespace picicsp
