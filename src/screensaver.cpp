#include "screensaver.h"

#include <Arduino.h>

namespace saver {
namespace {
enum Type : uint8_t { DIP8, DIP16, QFP, TO220, TYPES };
constexpr uint8_t TW[TYPES] = {7, 7, 10, 6};   // sprite width incl. legs
constexpr uint8_t TH[TYPES] = {8, 16, 10, 9};  // sprite height incl. legs

struct Chip {
  int16_t x;
  int16_t y16;    // top, in 1/16 px
  uint8_t v16;    // fall speed, 1/16 px per frame
  uint8_t type;
};

constexpr int N_FALLING = 6;
constexpr int MAX_LANDED = 80;
constexpr int MAX_W = 128;

Chip falling[N_FALLING];
Chip landed[MAX_LANDED];
int nLanded = 0;
int8_t top[MAX_W];    // per column: highest landed pixel row (screen height = empty)
int clearDrop = -1;   // >= 0 while the full pile falls away: pixels dropped so far
int screenW = 128, screenH = 32;

void draw(U8G2& g, const Chip& c, int yOff = 0) {
  int x = c.x, y = c.y16 / 16 + yOff;
  g.setDrawColor(1);
  switch (c.type) {
    case DIP8:
    case DIP16: {
      int bh = TH[c.type];
      g.drawBox(x + 1, y, 5, bh);                 // body
      for (int r = 1; r < bh; r += 2) {           // legs every other row
        g.drawPixel(x, y + r);
        g.drawPixel(x + 6, y + r);
      }
      g.setDrawColor(0);
      g.drawPixel(x + 3, y);                      // pin-1 notch
      g.setDrawColor(1);
      break;
    }
    case QFP:
      g.drawBox(x + 2, y + 2, 6, 6);              // body
      for (int i = 3; i < 8; i += 2) {            // pins on all four sides
        g.drawPixel(x + i, y);
        g.drawPixel(x + i, y + 9);
        g.drawPixel(x, y + i);
        g.drawPixel(x + 9, y + i);
      }
      g.setDrawColor(0);
      g.drawPixel(x + 3, y + 3);                  // pin-1 dot
      g.setDrawColor(1);
      break;
    case TO220:
      g.drawFrame(x, y, 6, 3);                    // metal tab
      g.drawBox(x, y + 3, 6, 3);                  // body
      g.drawVLine(x + 1, y + 6, 3);               // three legs
      g.drawVLine(x + 3, y + 6, 3);
      g.drawVLine(x + 5, y + 6, 3);
      break;
  }
}

void spawn(Chip& c) {
  c.type = random(TYPES);
  c.x = random(0, screenW - TW[c.type] + 1);
  c.y16 = -16 * (TH[c.type] + random(0, 24));    // start above the screen, staggered
  c.v16 = random(6, 30);                         // 0.4 .. 1.9 px per frame
}

// Lowest free row under the chip's columns, i.e. where its bottom would rest.
int floorUnder(const Chip& c) {
  int f = screenH;
  for (int i = 0; i < TW[c.type]; i++) f = min<int>(f, top[c.x + i]);
  return f;
}
}  // namespace

void reset() {
  nLanded = 0;
  clearDrop = -1;
  for (int i = 0; i < MAX_W; i++) top[i] = screenH;
  for (Chip& c : falling) spawn(c);
}

void frame(U8G2& g, int w, int h) {
  if (w != screenW || h != screenH) {
    screenW = min(w, MAX_W);
    screenH = h;
    reset();
  }

  // Pile full: let everything fall off the bottom, then start again.
  if (clearDrop >= 0) {
    clearDrop += 1 + clearDrop / 4;  // accelerate
    for (int i = 0; i < nLanded; i++) draw(g, landed[i], clearDrop);
    if (clearDrop > screenH) reset();
    return;
  }

  for (int i = 0; i < nLanded; i++) draw(g, landed[i]);

  for (Chip& c : falling) {
    c.y16 += c.v16;
    int bottom = c.y16 / 16 + TH[c.type];
    int f = floorUnder(c);
    if (bottom >= f) {
      c.y16 = (f - TH[c.type]) * 16;  // rest exactly on the pile
      if (c.y16 / 16 < 4 || nLanded >= MAX_LANDED) {
        clearDrop = 0;                // reached the top: clear the screen
      } else {
        landed[nLanded++] = c;
        for (int i = 0; i < TW[c.type]; i++) top[c.x + i] = c.y16 / 16;
      }
      draw(g, c);
      spawn(c);
    } else {
      draw(g, c);
    }
  }
}
}  // namespace saver
