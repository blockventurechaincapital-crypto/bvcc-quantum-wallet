// Display and touch of the ESP32-S3 3.5" board (Guition JC3248W535): AXS15231B, 320x480
// panel over QSPI, capacitive touch in the same chip over I2C. Only built for the ESP32-S3.
//
// The firmware draws for a 320x240 screen, as on the ESP32-2432S028. BvccS3Display keeps that
// 320x240 frame in PSRAM and a task on the other core scales every changed frame to the panel's
// 480x320 landscape (box filter, x 1.5 and y 4/3) and sends it whole: this panel over QSPI only
// takes full frames. Touch points come back in the same 320x240 coordinates.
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

  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override;
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override;
  void fillScreen(uint16_t color) override;

 private:
  uint16_t *frame_ = nullptr;
};

namespace bvcc_s3_touch {
// Starts the touch controller (I2C). False when it does not answer.
bool begin();
// One reading: contact, the point in 320x240 screen coordinates and the raw panel coordinates
// (x 0..319, y 0..479, portrait) that feed touch entropy.
bool read(int &x, int &y, int &rawX, int &rawY);
}  // namespace bvcc_s3_touch

#endif
