// Display and touch of the ESP32-S3 3.5" board (Guition JC3248W535): AXS15231B, 320x480
// panel over QSPI, capacitive touch in the same chip over I2C. Only built for the ESP32-S3.
//
// The firmware lays out its screens for 320x240, as on the ESP32-2432S028. BvccS3Display keeps
// those coordinates and draws every call natively on a 480x320 frame in PSRAM: a logical
// coordinate maps to x*3/2 and y*4/3, rectangles keep sharp edges, rounded rectangles get
// anti-aliased corners, text uses a 480x320 font that fills the same character cells
// (src/bvcc_s3_fonts.h), and bitmaps (logos) are resampled with a box filter.
// present() copies the finished frame aside and wakes a task on the other core, which sends it
// whole (this panel over QSPI only takes full frames), so a screen redrawn from scratch or a
// moving sprite never shows half drawn. Touch points come back in 320x240 coordinates.
#pragma once
#include "bvcc_board.h"
#if BVCC_BOARD_S3_35
#include <Adafruit_GFX.h>

class BvccS3Display : public Adafruit_GFX {
 public:
  BvccS3Display() : Adafruit_GFX(320, 240) {}
  // Starts the panel (QSPI, init sequence, backlight), the frame and the flush task.
  bool begin();
  // Adafruit_ST7789 calls kept by the shared setup code; the S3 needs none of them.
  void init(uint16_t, uint16_t, uint8_t = 0) {}
  void setSPISpeed(uint32_t) {}
  void invertDisplay(bool) override {}
  void setRotation(uint8_t) override {}

  // Drawing calls, in the firmware's 320x240 coordinates.
  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override;
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override;
  void fillScreen(uint16_t color) override;
  size_t write(uint8_t c) override;  // text in the classic 6x8 cells, native font
  void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
  void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color);
  // 1-bit bitmap, set bits in `color`, the rest left as is (Adafruit layout, MSB first).
  void drawBitmap(int16_t x, int16_t y, const uint8_t bitmap[], int16_t w, int16_t h, uint16_t color);
  // RGB565 bitmap, opaque.
  void drawRGBBitmap(int16_t x, int16_t y, const uint16_t bitmap[], int16_t w, int16_t h);
  // A 4-bit alpha mask (bvcc_brand.h: rows of (w + 1) / 2 bytes, high nibble first) in `color`, blended
  // over the frame at the panel's own resolution: w x h are the mask's physical pixels. drawAlpha puts its
  // corner at (x, y) of the 320 x 240 layout, drawAlphaPhys at the panel's own pixel (X, Y).
  void drawAlpha(int16_t x, int16_t y, const uint8_t *alpha, int w, int h, uint16_t color);
  void drawAlphaPhys(int X, int Y, const uint8_t *alpha, int w, int h, uint16_t color);

  // Marks the frame as finished: the main loop calls it once per pass, after all drawing.
  // When the frame changed and the panel is free, the changed rows are copied and the frame is
  // sent. A frame that stays unchanged without a present() (the loop busy in a long step, such
  // as unlocking) is sent by the flush task on its own.
  void present();

 private:
  void fillPhys(int x0, int y0, int x1, int y1, uint16_t color);
  void blendPhys(int x, int y, uint16_t color, uint32_t alpha);  // alpha 0..15
  void roundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color, bool ring);
  void markDirty(int y0, int y1);
  uint16_t *frame_ = nullptr;
  int dirtyY0_ = 0, dirtyY1_ = 0;  // rows changed since the last present()
};

namespace bvcc_s3_touch {
// Starts the touch controller (I2C). False when it does not answer.
bool begin();
// One reading: contact, the point in 320x240 screen coordinates and the raw panel coordinates
// (x 0..319, y 0..479, portrait) that feed touch entropy.
bool read(int &x, int &y, int &rawX, int &rawY);
}  // namespace bvcc_s3_touch

#endif
