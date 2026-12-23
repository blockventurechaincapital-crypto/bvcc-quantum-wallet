// Display and touch of the ESP32-S3 3.5" board. See bvcc_s3_display.h.
// The QSPI command format (opcode 0x02 for parameters, 0x32 for pixels, command in bits 8-15)
// and the touch read command follow Espressif's esp_lcd AXS15231B drivers (Apache-2.0). The
// vendor init sequence is the one this board's factory firmware sends (table A of the two it
// carries), checked on the device with BVCC_S3_PanelTest.
#include "bvcc_s3_display.h"
#if BVCC_BOARD_S3_35
#include <Arduino.h>
#include <Wire.h>
#include <string.h>
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {
namespace pin {
constexpr int CS = 45, SCK = 47, D0 = 21, D1 = 48, D2 = 40, D3 = 39, BACKLIGHT = 1;
constexpr int TOUCH_SDA = 4, TOUCH_SCL = 8;
}  // namespace pin

constexpr int SRC_W = 320, SRC_H = 240;     // the frame the firmware draws (landscape)
constexpr int OUT_W = 480, OUT_H = 320;     // the panel, landscape
constexpr int PANEL_W = 320, PANEL_H = 480; // the panel, native portrait
constexpr int CHUNK_ROWS = 24;              // native rows per DMA transfer
constexpr size_t CHUNK_PIXELS = size_t(PANEL_W) * CHUNK_ROWS;
constexpr uint8_t TOUCH_ADDR = 0x3B;

struct InitCmd { uint8_t cmd; uint8_t len; uint8_t data[31]; };
const InitCmd INIT[] = {
    {0xBB, 8, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5A, 0xA5}},
    {0xA0, 17, {0xC0, 0x10, 0x00, 0x02, 0x00, 0x00, 0x04, 0x3F, 0x20, 0x05, 0x3F, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {0xA2, 31, {0x30, 0x3C, 0x24, 0x14, 0xD0, 0x20, 0xFF, 0xE0, 0x40, 0x19, 0x80, 0x80, 0x80, 0x20, 0xF9, 0x10,
                0x02, 0xFF, 0xFF, 0xF0, 0x90, 0x01, 0x32, 0xA0, 0x91, 0xE0, 0x20, 0x7F, 0xFF, 0x00, 0x5A}},
    {0xD0, 30, {0xE0, 0x40, 0x51, 0x24, 0x08, 0x05, 0x10, 0x01, 0x20, 0x15, 0x42, 0xC2, 0x22, 0x22, 0xAA, 0x03,
                0x10, 0x12, 0x60, 0x14, 0x1E, 0x51, 0x15, 0x00, 0x8A, 0x20, 0x00, 0x03, 0x3A, 0x12}},
    {0xA3, 22, {0xA0, 0x06, 0xAA, 0x00, 0x08, 0x02, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
                0x04, 0x04, 0x04, 0x00, 0x55, 0x55}},
    {0xC1, 30, {0x31, 0x04, 0x02, 0x02, 0x71, 0x05, 0x24, 0x55, 0x02, 0x00, 0x41, 0x00, 0x53, 0xFF, 0xFF, 0xFF,
                0x4F, 0x52, 0x00, 0x4F, 0x52, 0x00, 0x45, 0x3B, 0x0B, 0x02, 0x0D, 0x00, 0xFF, 0x40}},
    {0xC3, 11, {0x00, 0x00, 0x00, 0x50, 0x03, 0x00, 0x00, 0x00, 0x01, 0x80, 0x01}},
    {0xC4, 29, {0x00, 0x24, 0x33, 0x80, 0x00, 0xEA, 0x64, 0x32, 0xC8, 0x64, 0xC8, 0x32, 0x90, 0x90, 0x11, 0x06,
                0xDC, 0xFA, 0x00, 0x00, 0x80, 0xFE, 0x10, 0x10, 0x00, 0x0A, 0x0A, 0x44, 0x50}},
    {0xC5, 23, {0x18, 0x00, 0x00, 0x03, 0xFE, 0x3A, 0x4A, 0x20, 0x30, 0x10, 0x88, 0xDE, 0x0D, 0x08, 0x0F, 0x0F,
                0x01, 0x3A, 0x4A, 0x20, 0x10, 0x10, 0x00}},
    {0xC6, 20, {0x05, 0x0A, 0x05, 0x0A, 0x00, 0xE0, 0x2E, 0x0B, 0x12, 0x22, 0x12, 0x22, 0x01, 0x03, 0x00, 0x3F,
                0x6A, 0x18, 0xC8, 0x22}},
    {0xC7, 20, {0x50, 0x32, 0x28, 0x00, 0xA2, 0x80, 0x8F, 0x00, 0x80, 0xFF, 0x07, 0x11, 0x9C, 0x67, 0xFF, 0x24,
                0x0C, 0x0D, 0x0E, 0x0F}},
    {0xC9, 4, {0x33, 0x44, 0x44, 0x01}},
    {0xCF, 27, {0x2C, 0x1E, 0x88, 0x58, 0x13, 0x18, 0x56, 0x18, 0x1E, 0x68, 0x88, 0x00, 0x65, 0x09, 0x22, 0xC4,
                0x0C, 0x77, 0x22, 0x44, 0xAA, 0x55, 0x08, 0x08, 0x12, 0xA0, 0x08}},
    {0xD5, 30, {0x40, 0x8E, 0x8D, 0x01, 0x35, 0x04, 0x92, 0x74, 0x04, 0x92, 0x74, 0x04, 0x08, 0x6A, 0x04, 0x46,
                0x03, 0x03, 0x03, 0x03, 0x82, 0x01, 0x03, 0x00, 0xE0, 0x51, 0xA1, 0x00, 0x00, 0x00}},
    {0xD6, 30, {0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0x93, 0x00, 0x01, 0x83, 0x07, 0x07, 0x00, 0x07,
                0x07, 0x00, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x00, 0x84, 0x00, 0x20, 0x01, 0x00}},
    {0xD7, 19, {0x03, 0x01, 0x0B, 0x09, 0x0F, 0x0D, 0x1E, 0x1F, 0x18, 0x1D, 0x1F, 0x19, 0x40, 0x8E, 0x04, 0x00,
                0x20, 0xA0, 0x1F}},
    {0xD8, 12, {0x02, 0x00, 0x0A, 0x08, 0x0E, 0x0C, 0x1E, 0x1F, 0x18, 0x1D, 0x1F, 0x19}},
    {0xD9, 12, {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}},
    {0xDD, 12, {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F}},
    {0xDF, 8, {0x44, 0x73, 0x4B, 0x69, 0x00, 0x0A, 0x02, 0x90}},
    {0xE0, 17, {0x3B, 0x28, 0x10, 0x16, 0x0C, 0x06, 0x11, 0x28, 0x5C, 0x21, 0x0D, 0x35, 0x13, 0x2C, 0x33, 0x28, 0x0D}},
    {0xE1, 17, {0x37, 0x28, 0x10, 0x16, 0x0B, 0x06, 0x11, 0x28, 0x5C, 0x21, 0x0D, 0x35, 0x14, 0x2C, 0x33, 0x28, 0x0F}},
    {0xE2, 17, {0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}},
    {0xE3, 17, {0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x35, 0x44, 0x32, 0x0C, 0x14, 0x14, 0x36, 0x32, 0x2F, 0x0F}},
    {0xE4, 17, {0x3B, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0D}},
    {0xE5, 17, {0x37, 0x07, 0x12, 0x18, 0x0E, 0x0D, 0x17, 0x39, 0x44, 0x2E, 0x0C, 0x14, 0x14, 0x36, 0x3A, 0x2F, 0x0F}},
    {0xA4, 16, {0x85, 0x85, 0x95, 0x82, 0xAF, 0xAA, 0xAA, 0x80, 0x10, 0x30, 0x40, 0x40, 0x20, 0xFF, 0x60, 0x30}},
    {0xA4, 4, {0x85, 0x85, 0x95, 0x85}},
};

// Box-filter upscale: output pixel k covers source [k*src/out, (k+1)*src/out]; it blends
// source pixels a and a+1 with weights w and src-w (out of src).
struct Tap { uint16_t a; uint16_t w; };
Tap xTaps[OUT_W], yTaps[OUT_H];

void makeTaps(Tap *taps, int src, int out) {
  for (int k = 0; k < out; k++) {
    const int lo = k * src, hi = (k + 1) * src, a = lo / out, boundary = (a + 1) * out;
    taps[k].a = uint16_t(a);
    taps[k].w = uint16_t(hi <= boundary ? src : boundary - lo);
  }
}

esp_lcd_panel_io_handle_t io = nullptr;
SemaphoreHandle_t chunkDone = nullptr;
uint16_t *dmaBuf[2] = {nullptr, nullptr};
const uint16_t *frame = nullptr;
volatile uint32_t frameVersion = 0;  // raised by every drawing call; the flush task follows it

bool IRAM_ATTR onChunkDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(chunkDone, &woken);
  return woken == pdTRUE;
}

void sendCmd(uint8_t cmd, const uint8_t *data, size_t len) {
  esp_lcd_panel_io_tx_param(io, (0x02u << 24) | (uint32_t(cmd) << 8), data, len);
}

inline uint16_t blend(uint16_t p00, uint16_t p10, uint16_t p01, uint16_t p11, uint32_t wx0, uint32_t wx1,
                      uint32_t wy0, uint32_t wy1) {
  const uint32_t w00 = wx0 * wy0, w10 = wx1 * wy0, w01 = wx0 * wy1, w11 = wx1 * wy1;
  const uint32_t total = w00 + w10 + w01 + w11;
  const uint32_t r = ((p00 >> 11) * w00 + (p10 >> 11) * w10 + (p01 >> 11) * w01 + (p11 >> 11) * w11 + total / 2) / total;
  const uint32_t g = (((p00 >> 5) & 63) * w00 + ((p10 >> 5) & 63) * w10 + ((p01 >> 5) & 63) * w01 +
                      ((p11 >> 5) & 63) * w11 + total / 2) / total;
  const uint32_t b = ((p00 & 31) * w00 + (p10 & 31) * w10 + (p01 & 31) * w01 + (p11 & 31) * w11 + total / 2) / total;
  return uint16_t((r << 11) | (g << 5) | b);
}

// Native panel row r is landscape column X = r; native column c is landscape row Y = 319 - c.
void fillChunk(uint16_t *dst, int firstRow) {
  for (int r = 0; r < CHUNK_ROWS; r++) {
    const Tap tx = xTaps[firstRow + r];
    const uint32_t wx0 = tx.w, wx1 = SRC_W - tx.w;
    const int x0 = tx.a, x1 = wx1 ? tx.a + 1 : tx.a;
    uint16_t *out = dst + size_t(r) * PANEL_W;
    for (int c = 0; c < PANEL_W; c++) {
      const Tap ty = yTaps[OUT_H - 1 - c];
      const uint32_t wy0 = ty.w, wy1 = SRC_H - ty.w;
      const uint16_t *row0 = frame + size_t(ty.a) * SRC_W;
      const uint16_t *row1 = wy1 ? row0 + SRC_W : row0;
      const uint16_t p00 = row0[x0], p10 = row0[x1], p01 = row1[x0], p11 = row1[x1];
      const uint16_t px = (p00 == p10 && p00 == p01 && p00 == p11) ? p00 : blend(p00, p10, p01, p11, wx0, wx1, wy0, wy1);
      out[c] = __builtin_bswap16(px);  // the panel takes RGB565 high byte first
    }
  }
}

// One frame: column window, then RAMWR for the first chunk and RAMWRC for the rest. Two DMA
// buffers: the next chunk is computed while the previous one is on the bus.
void pushFrame() {
  const uint8_t caset[4] = {0, 0, (PANEL_W - 1) >> 8, (PANEL_W - 1) & 0xFF};
  sendCmd(0x2A, caset, 4);
  int buf = 0;
  fillChunk(dmaBuf[buf], 0);
  for (int row = 0; row < PANEL_H; row += CHUNK_ROWS) {
    if (row) xSemaphoreTake(chunkDone, portMAX_DELAY);  // the transfer before this one is done
    esp_lcd_panel_io_tx_color(io, (0x32u << 24) | (uint32_t(row ? 0x3C : 0x2C) << 8), dmaBuf[buf],
                              CHUNK_PIXELS * 2);
    buf ^= 1;
    if (row + CHUNK_ROWS < PANEL_H) fillChunk(dmaBuf[buf], row + CHUNK_ROWS);
  }
  xSemaphoreTake(chunkDone, portMAX_DELAY);
}

void flushTask(void *) {
  uint32_t shown = frameVersion - 1;
  for (;;) {
    const uint32_t v = frameVersion;
    if (v != shown) { shown = v; pushFrame(); }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
}  // namespace

bool BvccS3Display::begin() {
  if (frame_) return true;
  frame_ = (uint16_t *)heap_caps_calloc(size_t(SRC_W) * SRC_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  dmaBuf[0] = (uint16_t *)heap_caps_malloc(CHUNK_PIXELS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  dmaBuf[1] = (uint16_t *)heap_caps_malloc(CHUNK_PIXELS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  chunkDone = xSemaphoreCreateBinary();
  if (!frame_ || !dmaBuf[0] || !dmaBuf[1] || !chunkDone) return false;
  frame = frame_;
  makeTaps(xTaps, SRC_W, OUT_W);
  makeTaps(yTaps, SRC_H, OUT_H);

  pinMode(pin::BACKLIGHT, OUTPUT);
  digitalWrite(pin::BACKLIGHT, LOW);

  spi_bus_config_t bus = {};
  bus.sclk_io_num = pin::SCK;
  bus.data0_io_num = pin::D0;
  bus.data1_io_num = pin::D1;
  bus.data2_io_num = pin::D2;
  bus.data3_io_num = pin::D3;
  bus.data4_io_num = -1;
  bus.data5_io_num = -1;
  bus.data6_io_num = -1;
  bus.data7_io_num = -1;
  bus.max_transfer_sz = CHUNK_PIXELS * 2 + 16;
  bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  esp_lcd_panel_io_spi_config_t cfg = {};
  cfg.cs_gpio_num = (gpio_num_t)pin::CS;
  cfg.dc_gpio_num = GPIO_NUM_NC;
  cfg.spi_mode = 3;
  cfg.pclk_hz = 40 * 1000 * 1000;
  cfg.trans_queue_depth = 4;
  cfg.on_color_trans_done = onChunkDone;
  cfg.lcd_cmd_bits = 32;
  cfg.lcd_param_bits = 8;
  cfg.flags.quad_mode = 1;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &cfg, &io) != ESP_OK) return false;

  sendCmd(0x11, nullptr, 0);  // sleep out
  delay(120);
  const uint8_t madctl = 0x00, colmod = 0x55;  // RGB565
  sendCmd(0x36, &madctl, 1);
  sendCmd(0x3A, &colmod, 1);
  for (const InitCmd &c : INIT) sendCmd(c.cmd, c.data, c.len);
  sendCmd(0x29, nullptr, 0);  // display on
  delay(20);
  pushFrame();                // black, then the backlight
  digitalWrite(pin::BACKLIGHT, HIGH);
  return xTaskCreatePinnedToCore(flushTask, "bvcc_flush", 4096, nullptr, 2, nullptr, 0) == pdPASS;
}

void BvccS3Display::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (!frame_ || x < 0 || y < 0 || x >= SRC_W || y >= SRC_H) return;
  frame_[size_t(y) * SRC_W + x] = color;
  frameVersion = frameVersion + 1;
}

void BvccS3Display::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (!frame_ || w <= 0 || h <= 0) return;
  int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > SRC_W) x1 = SRC_W;
  if (y1 > SRC_H) y1 = SRC_H;
  if (x0 >= x1 || y0 >= y1) return;
  for (int yy = y0; yy < y1; yy++) {
    uint16_t *p = frame_ + size_t(yy) * SRC_W + x0;
    for (int xx = x0; xx < x1; xx++) *p++ = color;
  }
  frameVersion = frameVersion + 1;
}

void BvccS3Display::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) { fillRect(x, y, w, 1, color); }
void BvccS3Display::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) { fillRect(x, y, 1, h, color); }
void BvccS3Display::fillScreen(uint16_t color) { fillRect(0, 0, SRC_W, SRC_H, color); }

namespace bvcc_s3_touch {
bool begin() {
  Wire.begin(pin::TOUCH_SDA, pin::TOUCH_SCL, 400000);
  Wire.beginTransmission(TOUCH_ADDR);
  return Wire.endTransmission() == 0;
}

bool read(int &x, int &y, int &rawX, int &rawY) {
  static const uint8_t cmd[11] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00};
  Wire.beginTransmission(TOUCH_ADDR);
  Wire.write(cmd, sizeof(cmd));
  if (Wire.endTransmission() != 0) return false;
  uint8_t d[8] = {0};
  if (Wire.requestFrom(TOUCH_ADDR, (uint8_t)8) != 8) return false;
  for (int i = 0; i < 8; i++) d[i] = Wire.read();
  if (d[1] != 1) return false;  // one point
  const int px = ((d[2] & 0x0F) << 8) | d[3], py = ((d[4] & 0x0F) << 8) | d[5];
  if (px >= PANEL_W || py >= PANEL_H) return false;
  rawX = px;
  rawY = py;
  // Landscape on the panel: X = py (0..479), Y = 319 - px; then to the 320x240 frame.
  x = py * SRC_W / OUT_W;
  y = (PANEL_W - 1 - px) * SRC_H / OUT_H;
  return true;
}
}  // namespace bvcc_s3_touch
#endif
