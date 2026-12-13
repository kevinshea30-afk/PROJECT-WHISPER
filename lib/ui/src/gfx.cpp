#include "gfx.h"

#include <string.h>

#include "fonts_data.h"

namespace ui {

const Font& F_SMALL = FONT_5X8;
const Font& F_MED = FONT_6X10;
const Font& F_BODY = FONT_6X13;
const Font& F_BOLD = FONT_6X13B;
const Font& F_BIG = FONT_10X20;

Palette paletteFor(uint8_t theme) {
  switch (theme) {
    case 1:  // amber P3
      return Palette{rgb(10, 5, 0), rgb(120, 66, 0), rgb(200, 120, 0), rgb(255, 176, 0), rgb(255, 228, 160)};
    case 2:  // white P4
      return Palette{rgb(4, 5, 8), rgb(80, 84, 96), rgb(150, 154, 166), rgb(222, 226, 235), rgb(255, 255, 255)};
    default:  // green P1
      return Palette{rgb(0, 9, 3), rgb(0, 96, 32), rgb(24, 176, 64), rgb(64, 255, 110), rgb(196, 255, 206)};
  }
}

uint16_t scale565(uint16_t c, int f) {
  int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  r = r * f >> 8;
  g = g * f >> 8;
  b = b * f >> 8;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

void Canvas::clear(uint16_t c) {
  for (int i = 0; i < W * H; i++) px[i] = c;
}

void Canvas::hline(int x, int y, int w, uint16_t c) {
  if (y < 0 || y >= H) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > W) w = W - x;
  for (int i = 0; i < w; i++) px[y * W + x + i] = c;
}

void Canvas::vline(int x, int y, int h, uint16_t c) {
  if (x < 0 || x >= W) return;
  if (y < 0) { h += y; y = 0; }
  if (y + h > H) h = H - y;
  for (int i = 0; i < h; i++) px[(y + i) * W + x] = c;
}

void Canvas::fill(int x, int y, int w, int h, uint16_t c) {
  for (int j = 0; j < h; j++) hline(x, y + j, w, c);
}

void Canvas::rect(int x, int y, int w, int h, uint16_t c) {
  hline(x, y, w, c);
  hline(x, y + h - 1, w, c);
  vline(x, y, h, c);
  vline(x + w - 1, y, h, c);
}

void Canvas::dottedH(int x, int y, int w, uint16_t c, int step) {
  for (int i = 0; i < w; i += step) pixel(x + i, y, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint16_t c) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    pixel(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void Canvas::circle(int cx, int cy, int r, uint16_t c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    pixel(cx + x, cy + y, c); pixel(cx + y, cy + x, c); pixel(cx - y, cy + x, c); pixel(cx - x, cy + y, c);
    pixel(cx - x, cy - y, c); pixel(cx - y, cy - x, c); pixel(cx + y, cy - x, c); pixel(cx + x, cy - y, c);
    y++;
    if (err < 0) err += 2 * y + 1;
    else { x--; err += 2 * (y - x) + 1; }
  }
}

void Canvas::fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
  // sort by y
  if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
  if (y1 > y2) { int t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
  if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
  if (y2 == y0) return;
  for (int y = y0; y <= y2; y++) {
    int xa = x0 + (x2 - x0) * (y - y0) / (y2 - y0);
    int xb;
    if (y < y1) xb = (y1 == y0) ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0);
    else xb = (y2 == y1) ? x1 : x1 + (x2 - x1) * (y - y1) / (y2 - y1);
    if (xa > xb) { int t = xa; xa = xb; xb = t; }
    hline(xa, y, xb - xa + 1, c);
  }
}

void Canvas::invert(int x, int y, int w, int h, const Palette& p) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) {
      if ((unsigned)i >= (unsigned)W || (unsigned)j >= (unsigned)H) continue;
      uint16_t& v = px[j * W + i];
      v = (v == p.bg) ? p.fg : p.bg;
    }
}

// --- custom glyphs: 8 symbols as 8x8 masks, scaled/centred into any font cell ---
static const uint8_t CUSTOM8[8][8] = {
    {0x00, 0x01, 0x03, 0x06, 0x8C, 0xD8, 0x70, 0x20},  // check
    {0x00, 0xC6, 0x6C, 0x38, 0x38, 0x6C, 0xC6, 0x00},  // cross
    {0x00, 0x10, 0x38, 0x7C, 0xFE, 0x00, 0x00, 0x00},  // up
    {0x00, 0x00, 0x00, 0xFE, 0x7C, 0x38, 0x10, 0x00},  // down
    {0x00, 0x20, 0x30, 0x38, 0x3C, 0x38, 0x30, 0x20},  // right
    {0x00, 0x04, 0x0C, 0x1C, 0x3C, 0x1C, 0x0C, 0x04},  // left
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},  // block
    {0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55},  // shade
};

void Canvas::glyph(const Font& f, int x, int y, uint8_t code, uint16_t fg, int32_t bg) {
  if (bg >= 0) fill(x, y, f.w, f.h, (uint16_t)bg);
  if (code >= 1 && code <= 8) {
    const uint8_t* m = CUSTOM8[code - 1];
    if (code == 7) { fill(x, y, f.w, f.h, fg); return; }
    if (code == 8) {
      for (int j = 0; j < f.h; j++)
        for (int i = 0; i < f.w; i++)
          if (((i + j) & 1) == 0) pixel(x + i, y + j, fg);
      return;
    }
    // map the 8x8 mask into the cell, vertically centred around the x-height
    int gw = f.w, gh = f.h < 10 ? 8 : (f.h < 16 ? 9 : 14);
    int oy = (f.h - gh) / 2;
    for (int j = 0; j < gh; j++) {
      int sy = j * 8 / gh;
      for (int i = 0; i < gw; i++) {
        int sx = i * 8 / gw;
        if (m[sy] & (0x80 >> sx)) pixel(x + i, y + oy + j, fg);
      }
    }
    return;
  }
  if (code < f.first || code > f.last) code = '?';
  const uint8_t* g = f.data + (size_t)(code - f.first) * f.h * f.bpr;
  for (int j = 0; j < f.h; j++) {
    uint32_t row = 0;
    for (int b = 0; b < f.bpr; b++) row = (row << 8) | g[j * f.bpr + b];
    int bits = f.bpr * 8;
    for (int i = 0; i < f.w; i++)
      if (row & (1u << (bits - 1 - i))) pixel(x + i, y + j, fg);
  }
}

int Canvas::textN(const Font& f, int x, int y, const char* s, size_t n, uint16_t fg, int32_t bg) {
  int x0 = x;
  for (size_t i = 0; i < n && s[i]; i++) {
    glyph(f, x, y, (uint8_t)s[i], fg, bg);
    x += f.w;
  }
  return x - x0;
}

int Canvas::text(const Font& f, int x, int y, const char* s, uint16_t fg, int32_t bg) {
  return textN(f, x, y, s, (size_t)-1, fg, bg);
}

int Canvas::textWidth(const Font& f, const char* s) { return (int)strlen(s) * f.w; }

int Canvas::textRight(const Font& f, int xr, int y, const char* s, uint16_t fg, int32_t bg) {
  int w = textWidth(f, s);
  return text(f, xr - w, y, s, fg, bg);
}

int Canvas::textCenter(const Font& f, int cx, int y, const char* s, uint16_t fg, int32_t bg) {
  int w = textWidth(f, s);
  return text(f, cx - w / 2, y, s, fg, bg);
}

void Canvas::frame(int x, int y, int w, int h, uint16_t c) { rect(x, y, w, h, c); }

void Canvas::frameDouble(int x, int y, int w, int h, uint16_t c) {
  rect(x, y, w, h, c);
  rect(x + 2, y + 2, w - 4, h - 4, c);
}

void Canvas::titledFrame(int x, int y, int w, int h, const char* title, const Palette& p, bool dbl) {
  if (dbl) frameDouble(x, y, w, h, p.dim);
  else frame(x, y, w, h, p.dim);
  if (!title || !*title) return;
  const Font& f = F_SMALL;
  int tw = textWidth(f, title);
  int tx = x + 7;
  fill(tx - 3, y - 4, tw + 6, 9, p.bg);
  vline(tx - 3, y - 3, 7, p.dim);           // like box-drawing  -| TITLE |-
  vline(tx + tw + 2, y - 3, 7, p.dim);
  text(f, tx, y - 3, title, p.fg);
}

void Canvas::meter(int x, int y, int w, int h, float frac, uint16_t on, uint16_t off) {
  if (frac < 0) frac = 0;
  if (frac > 1) frac = 1;
  int segs = (w + 1) / 3;
  int lit = (int)(frac * segs + 0.5f);
  for (int i = 0; i < segs; i++) fill(x + i * 3, y, 2, h, i < lit ? on : off);
}

void postProcessRows(const Canvas& c, int y0, int rows, bool scanlines, uint16_t* out) {
  for (int r = 0; r < rows; r++) {
    int y = y0 + r;
    const uint16_t* src = c.px + y * W;
    uint16_t* dst = out + r * W;
    if (scanlines && (y & 1)) {
      for (int x = 0; x < W; x++) dst[x] = scale565(src[x], 150);
    } else {
      memcpy(dst, src, W * sizeof(uint16_t));
    }
  }
}

}  // namespace ui
