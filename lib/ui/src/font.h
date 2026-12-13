#pragma once
#include <stdint.h>

// Fixed-cell 1-bit bitmap font. Each glyph is h rows of bpr bytes, MSB = leftmost pixel.
struct Font {
  uint8_t w;       // cell width (px)
  uint8_t h;       // cell height (px)
  uint8_t ascent;  // baseline offset from top (px)
  uint8_t bpr;     // bytes per glyph row
  uint8_t first;   // first encoded code point
  uint8_t last;    // last encoded code point
  const uint8_t* data;
};
