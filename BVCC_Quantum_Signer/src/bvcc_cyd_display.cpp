#include "bvcc_cyd_display.h"
#if BVCC_BOARD_CYD
#include "bvcc_cyd_fonts.h"

namespace {
// `fg` over `bg` at alpha a (0..15), per RGB565 channel.
uint16_t mix(uint16_t fg, uint16_t bg, unsigned a) {
  const unsigned r = ((fg >> 11) * a + (bg >> 11) * (15 - a) + 7) / 15;
  const unsigned g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (15 - a) + 7) / 15;
  const unsigned b = ((fg & 31) * a + (bg & 31) * (15 - a) + 7) / 15;
  return uint16_t((r << 11) | (g << 5) | b);
}
}  // namespace

void BvccCydDisplay::remember(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (clearing_ || w <= 0 || h <= 0) return;
  for (int i = 0; i < areaCount_; i++) {
    if (areas_[i].x == x && areas_[i].y == y && areas_[i].w == w && areas_[i].h == h) {
      for (int k = i; k + 1 < areaCount_; k++) areas_[k] = areas_[k + 1];  // the same button again: to the top
      areas_[areaCount_ - 1] = {x, y, w, h, color};
      return;
    }
  }
  if (areaCount_ == AREAS) {
    for (int k = 0; k + 1 < AREAS; k++) areas_[k] = areas_[k + 1];
    areaCount_--;
  }
  areas_[areaCount_++] = {x, y, w, h, color};
}

uint16_t BvccCydDisplay::colorAt(int x, int y) const {
  for (int i = areaCount_ - 1; i >= 0; i--) {
    const Area &a = areas_[i];
    if (x >= a.x && x < a.x + a.w && y >= a.y && y < a.y + a.h) return a.color;
  }
  return base_;
}

void BvccCydDisplay::fillScreen(uint16_t color) {
  areaCount_ = 0;
  base_ = color;
  clearing_ = true;
  Adafruit_ST7789::fillScreen(color);
  clearing_ = false;
}

void BvccCydDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  remember(x, y, w, h, color);
  Adafruit_ST7789::fillRect(x, y, w, h, color);
}

void BvccCydDisplay::fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color) {
  remember(x, y, w, h, color);
  Adafruit_ST7789::fillRoundRect(x, y, w, h, r, color);
}

size_t BvccCydDisplay::write(uint8_t c) {
  if (c == '\n') {
    cursor_x = 0;
    cursor_y += textsize_y * 8;
    return 1;
  }
  if (c == '\r') return 1;
  if (textsize_x < 1 || textsize_x > 3 || textsize_x != textsize_y) return Adafruit_ST7789::write(c);
  if (wrap && cursor_x + textsize_x * 6 > _width) {
    cursor_x = 0;
    cursor_y += textsize_y * 8;
  }
  const BvccCydFont &font = textsize_x == 1 ? BVCC_CYD_FONT1 : textsize_x == 2 ? BVCC_CYD_FONT2 : BVCC_CYD_FONT3;
  const uint8_t code = (c >= 32 && c <= 126) ? c : '?';
  const uint8_t *g = font.data + size_t(code - 32) * font.glyphBytes;
  const uint16_t bg = textbgcolor != textcolor ? textbgcolor : colorAt(cursor_x + font.w / 2, cursor_y + font.h / 2);
  uint16_t palette[16];
  for (unsigned a = 0; a < 16; a++) palette[a] = mix(textcolor, bg, a);
  static uint16_t cell[18 * 24];
  for (int k = 0; k < font.w * font.h; k++) cell[k] = palette[(k & 1) ? (g[k >> 1] & 0x0F) : (g[k >> 1] >> 4)];
  drawRGBBitmap(cursor_x, cursor_y, cell, font.w, font.h);
  cursor_x += textsize_x * 6;
  return 1;
}
#endif
