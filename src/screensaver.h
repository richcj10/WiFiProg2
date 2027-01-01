#pragma once
#include <U8g2lib.h>

// "Falling chips" screen saver: DIP-8, DIP-16, QFP and TO-220 packages drop down the screen at
// different speeds and pile up; when the pile reaches the top it all falls away and starts over.
// Everything keeps moving, so no pixel stays lit long enough to burn in.
namespace saver {
void reset();                  // start with an empty screen
void frame(U8G2& g, int w, int h);  // advance one step and draw it into g's buffer (caller sends it)
}  // namespace saver
