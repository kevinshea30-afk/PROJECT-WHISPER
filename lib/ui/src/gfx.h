#pragma once
// Tiny RGB565 framebuffer renderer for the retro terminal UI. Identical on device and on the PC renderer.
#include <stddef.h>
#include <stdint.h>

#include "font.h"

namespace ui {

constexpr int W = 240;
constexpr int H = 135;

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

struct Palette {
  uint16_t bg;   // screen background (not pure black: slight phosphor tint)
  uint16_t dim;  // frames, labels, hints
  uint16_t mid;  // secondary text
  uint16_t fg;   // primary text
  uint16_t hi;   // highlights / hot phosphor
};
Palette paletteFor(uint8_t theme);  // wh::Theme value

extern const Font& F_SMALL;  // 5x8
extern const Font& F_MED;    // 6x10
extern const Font& F_BODY;   // 6x13
extern const Font& F_BOLD;   // 6x13 bold
extern const Font& F_BIG;    // 10x20

// Custom glyph codes (rendered from a built-in table for every font size).
enum : char {
  G_CHECK = '\x01', G_CROSS = '\x02', G_UP = '\x03', G_DOWN = '\x04', G_RIGHT = '\x05', G_LEFT = '\x06',
  G_BLOCK = '\x07', G_SHADE = '\x08'
};

class Canvas {
 public:
  uint16_t px[W * H];

  void clear(uint16_t c);
  inline void pixel(int x, int y, uint16_t c) {
    if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) px[y * W + x] = c;
  }
  void hline(int x, int y, int w, uint16_t c);
  void vline(int x, int y, int h, uint16_t c);
  void fill(int x, int y, int w, int h, uint16_t c);
  void rect(int x, int y, int w, int h, uint16_t c);
  void dottedH(int x, int y, int w, uint16_t c, int step = 2);
  void line(int x0, int y0, int x1, int y1, uint16_t c);
  void circle(int cx, int cy, int r, uint16_t c);
  void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c);
  void invert(int x, int y, int w, int h, const Palette& p);  // swap bg<->fg style colours

  // Text. bg < 0 = transparent. Returns advance width in px.
  int text(const Font& f, int x, int y, const char* s, uint16_t fg, int32_t bg = -1);
  int textN(const Font& f, int x, int y, const char* s, size_t n, uint16_t fg, int32_t bg = -1);
  int textRight(const Font& f, int xRight, int y, const char* s, uint16_t fg, int32_t bg = -1);
  int textCenter(const Font& f, int cx, int y, const char* s, uint16_t fg, int32_t bg = -1);
  static int textWidth(const Font& f, const char* s);
  void glyph(const Font& f, int x, int y, uint8_t code, uint16_t fg, int32_t bg);

  // Retro frames: single and double rule boxes like DOS box-drawing characters.
  void frame(int x, int y, int w, int h, uint16_t c);
  void frameDouble(int x, int y, int w, int h, uint16_t c);
  // Frame with an inset title:  +-[ TITLE ]------+
  void titledFrame(int x, int y, int w, int h, const char* title, const Palette& p, bool dbl = false);
  // Segmented block meter: [#######.....]
  void meter(int x, int y, int w, int h, float frac, uint16_t on, uint16_t off);
};

// CRT post-processing applied when pushing to the panel: dims every other row (scanlines).
void postProcessRows(const Canvas& c, int y0, int rows, bool scanlines, uint16_t* out);
// Dim a colour to a fraction (0..256).
uint16_t scale565(uint16_t c, int f256);

}  // namespace ui
