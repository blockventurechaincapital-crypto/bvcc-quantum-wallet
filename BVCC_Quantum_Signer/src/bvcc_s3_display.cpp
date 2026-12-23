// Display and touch of the ESP32-S3 3.5" board. See bvcc_s3_display.h.
// The QSPI command format (opcode 0x02 for parameters, 0x32 for pixels, command in bits 8-15)
// and the touch read command follow Espressif's esp_lcd AXS15231B drivers (Apache-2.0). The
// vendor init sequence is the one this board's factory firmware sends (table A of the two it
// carries), checked on the device with BVCC_S3_PanelTest.
#include "bvcc_s3_display.h"
#if BVCC_BOARD_S3_35
#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include <string.h>
#include "bvcc_s3_fonts.h"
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

constexpr int SRC_W = 320, SRC_H = 240;     // the firmware's coordinates (landscape)
constexpr int OUT_W = 480, OUT_H = 320;     // the frame and the panel, landscape
constexpr int PANEL_W = 320, PANEL_H = 480; // the panel, native portrait
constexpr int CHUNK_ROWS = 24;              // native rows per DMA transfer
constexpr size_t CHUNK_PIXELS = size_t(PANEL_W) * CHUNK_ROWS;
constexpr size_t ROW_BYTES = size_t(OUT_W) * sizeof(uint16_t);
constexpr size_t FRAME_BYTES = ROW_BYTES * OUT_H;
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


// Logical to physical: x * 3/2 and y * 4/3, rounded down (also below zero), so the edges of
// adjacent rectangles meet exactly.
inline int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
inline int PX(int x) { return floorDiv(x * 3, 2); }
inline int PY(int y) { return floorDiv(y * 4, 3); }

esp_lcd_panel_io_handle_t io = nullptr;
SemaphoreHandle_t chunkDone = nullptr;
TaskHandle_t flushHandle = nullptr;
uint16_t *dmaBuf[2] = {nullptr, nullptr};
const uint16_t *frame = nullptr;     // the frame the firmware draws on (480x320, row-major)
uint16_t *shown = nullptr;           // the finished copy the flush task sends
volatile uint32_t frameVersion = 0;  // raised by every drawing call
volatile uint32_t shownVersion = UINT32_MAX;
bool busy = false;                   // a copy is being made or sent; guarded by busyLock
portMUX_TYPE busyLock = portMUX_INITIALIZER_UNLOCKED;

bool claim() {
  taskENTER_CRITICAL(&busyLock);
  const bool ok = !busy;
  if (ok) busy = true;
  taskEXIT_CRITICAL(&busyLock);
  return ok;
}
void release() {
  taskENTER_CRITICAL(&busyLock);
  busy = false;
  taskEXIT_CRITICAL(&busyLock);
}

bool IRAM_ATTR onChunkDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(chunkDone, &woken);
  return woken == pdTRUE;
}

void sendCmd(uint8_t cmd, const uint8_t *data, size_t len) {
  esp_lcd_panel_io_tx_param(io, (0x02u << 24) | (uint32_t(cmd) << 8), data, len);
}

// Native panel row r is landscape column X = r; native column c is landscape row Y = 319 - c.
void fillChunk(uint16_t *dst, int firstRow) {
  for (int c = 0; c < PANEL_W; c++) {
    const uint16_t *src = shown + size_t(OUT_H - 1 - c) * OUT_W + firstRow;
    uint16_t *out = dst + c;
    for (int r = 0; r < CHUNK_ROWS; r++) out[size_t(r) * PANEL_W] = __builtin_bswap16(src[r]);  // high byte first
  }
}

// One frame: column window, then RAMWR for the first chunk and RAMWRC for the rest. Two DMA
// buffers: the next chunk is prepared while the previous one is on the bus.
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

// Sends each finished frame present() hands over. When none comes for 40 ms, the main loop is
// busy in a long step (unlocking, signing): a frame that has stopped changing is sent anyway,
// so the screen drawn before that step shows up.
void flushTask(void *) {
  uint32_t seen = frameVersion;
  for (;;) {
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(40))) {
      pushFrame();
      release();
      continue;
    }
    const uint32_t v = frameVersion;
    if (v != shownVersion && v == seen && claim()) {
      memcpy(shown, frame, FRAME_BYTES);
      shownVersion = v;
      pushFrame();
      release();
    }
    seen = v;
  }
}

inline uint16_t mix(uint16_t fg, uint16_t bg, uint32_t a) {  // a 0..15
  const uint32_t b = 15 - a;
  const uint32_t r = ((fg >> 11) * a + (bg >> 11) * b + 7) / 15;
  const uint32_t g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * b + 7) / 15;
  const uint32_t bl = ((fg & 31) * a + (bg & 31) * b + 7) / 15;
  return uint16_t((r << 11) | (g << 5) | bl);
}

// Overlap of physical pixel P with logical pixel L, in the units where both are whole numbers:
// horizontally thirds of a logical pixel (a physical pixel is 2, a logical one 3), vertically
// quarters (a physical pixel is 3, a logical one 4). A physical pixel overlaps at most two
// logical pixels in each direction.
inline int overlap(int p0, int p1, int l0, int l1) {
  const int lo = p0 > l0 ? p0 : l0, hi = p1 < l1 ? p1 : l1;
  return hi > lo ? hi - lo : 0;
}

// Coverage (0..1) of the pixel centred at (px, py) by a rectangle with rounded corners of
// radius rad: centre (cx, cy), half sizes (hx, hy). Signed distance, one-pixel ramp.
inline float rrectCover(float px, float py, float cx, float cy, float hx, float hy, float rad) {
  const float qx = fabsf(px - cx) - (hx - rad), qy = fabsf(py - cy) - (hy - rad);
  const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  const float inside = (qx > qy ? qx : qy) < 0 ? (qx > qy ? qx : qy) : 0;
  const float d = sqrtf(ox * ox + oy * oy) + inside - rad;
  const float c = 0.5f - d;
  return c <= 0 ? 0 : c >= 1 ? 1 : c;
}
}  // namespace

bool BvccS3Display::begin() {
  if (frame_) return true;
  frame_ = (uint16_t *)heap_caps_calloc(size_t(OUT_W) * OUT_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  shown = (uint16_t *)heap_caps_calloc(size_t(OUT_W) * OUT_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  dmaBuf[0] = (uint16_t *)heap_caps_malloc(CHUNK_PIXELS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  dmaBuf[1] = (uint16_t *)heap_caps_malloc(CHUNK_PIXELS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  chunkDone = xSemaphoreCreateBinary();
  if (!frame_ || !shown || !dmaBuf[0] || !dmaBuf[1] || !chunkDone) return false;
  frame = frame_;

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
  shownVersion = frameVersion;
  pushFrame();                // black, then the backlight
  digitalWrite(pin::BACKLIGHT, HIGH);
  return xTaskCreatePinnedToCore(flushTask, "bvcc_flush", 4096, nullptr, 2, &flushHandle, 0) == pdPASS;
}

void BvccS3Display::present() {
  if (!flushHandle || dirtyY1_ <= dirtyY0_ || !claim()) return;  // nothing new, or the panel is busy
  const uint32_t v = frameVersion;
  memcpy(shown + size_t(dirtyY0_) * OUT_W, frame_ + size_t(dirtyY0_) * OUT_W, ROW_BYTES * (dirtyY1_ - dirtyY0_));
  dirtyY0_ = dirtyY1_ = 0;
  shownVersion = v;
  xTaskNotifyGive(flushHandle);
}

void BvccS3Display::markDirty(int y0, int y1) {
  if (y0 < 0) y0 = 0;
  if (y1 > OUT_H) y1 = OUT_H;
  if (y0 >= y1) return;
  if (dirtyY1_ <= dirtyY0_) { dirtyY0_ = y0; dirtyY1_ = y1; }
  else {
    if (y0 < dirtyY0_) dirtyY0_ = y0;
    if (y1 > dirtyY1_) dirtyY1_ = y1;
  }
  frameVersion = frameVersion + 1;
}

void BvccS3Display::fillPhys(int x0, int y0, int x1, int y1, uint16_t color) {
  if (!frame_) return;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > OUT_W) x1 = OUT_W;
  if (y1 > OUT_H) y1 = OUT_H;
  if (x0 >= x1 || y0 >= y1) return;
  for (int yy = y0; yy < y1; yy++) {
    uint16_t *p = frame_ + size_t(yy) * OUT_W + x0;
    for (int xx = x0; xx < x1; xx++) *p++ = color;
  }
  markDirty(y0, y1);
}

// Caller marks the rows dirty.
void BvccS3Display::blendPhys(int x, int y, uint16_t color, uint32_t alpha) {
  if (!frame_ || alpha == 0 || x < 0 || y < 0 || x >= OUT_W || y >= OUT_H) return;
  uint16_t &p = frame_[size_t(y) * OUT_W + x];
  p = alpha >= 15 ? color : mix(color, p, alpha);
}

void BvccS3Display::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (x < 0 || y < 0 || x >= SRC_W || y >= SRC_H) return;
  fillPhys(PX(x), PY(y), PX(x + 1), PY(y + 1), color);
}

void BvccS3Display::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  fillPhys(PX(x), PY(y), PX(x + w), PY(y + h), color);
}

void BvccS3Display::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) { fillRect(x, y, w, 1, color); }
void BvccS3Display::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) { fillRect(x, y, 1, h, color); }
void BvccS3Display::fillScreen(uint16_t color) { fillPhys(0, 0, OUT_W, OUT_H, color); }

// The classic font's layout: a 6x8 cell per character at size 1, 6s x 8s at size s, with a
// background fill when the background color differs from the text color. The glyph is the
// 480x320 font of the same cell (sizes 1 to 3; larger sizes use size 3).
size_t BvccS3Display::write(uint8_t c) {
  if (c == '\n') {
    cursor_x = 0;
    cursor_y += textsize_y * 8;
    return 1;
  }
  if (c == '\r') return 1;
  if (wrap && cursor_x + textsize_x * 6 > _width) {
    cursor_x = 0;
    cursor_y += textsize_y * 8;
  }
  const int x0 = PX(cursor_x), x1 = PX(cursor_x + textsize_x * 6);
  const int y0 = PY(cursor_y), y1 = PY(cursor_y + textsize_y * 8);
  if (textbgcolor != textcolor) fillPhys(x0, y0, x1, y1, textbgcolor);
  const uint8_t size = textsize_y < 1 ? 1 : textsize_y;
  const BvccS3Font &font = size == 1 ? BVCC_S3_FONT1 : size == 2 ? BVCC_S3_FONT2 : BVCC_S3_FONT3;
  const uint8_t code = (c >= 32 && c <= 126) ? c : '?';
  const uint8_t *g = font.data + size_t(code - 32) * font.glyphBytes;
  const int gx = x0 + ((x1 - x0) - font.w) / 2;
  for (int j = 0; j < font.h; j++) {
    for (int i = 0; i < font.w; i++) {
      const int k = j * font.w + i;
      const uint8_t a = (k & 1) ? (g[k >> 1] & 0x0F) : (g[k >> 1] >> 4);
      if (a) blendPhys(gx + i, y0 + j, textcolor, a);
    }
  }
  markDirty(y0, y0 + font.h);
  cursor_x += textsize_x * 6;
  return 1;
}

// Rounded rectangle, filled or as a border about one logical pixel wide, with anti-aliased
// corners. Only the pixels near the outline are computed; the inside of a fill is a plain fill.
void BvccS3Display::roundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color, bool ring) {
  if (w <= 0 || h <= 0) return;
  const int X0 = PX(x), X1 = PX(x + w), Y0 = PY(y), Y1 = PY(y + h);
  const float cx = (X0 + X1) * 0.5f, cy = (Y0 + Y1) * 0.5f, hx = (X1 - X0) * 0.5f, hy = (Y1 - Y0) * 0.5f;
  float rad = r * 1.4f;
  if (rad > hx) rad = hx;
  if (rad > hy) rad = hy;
  const float t = 1.4f;  // border width: one logical pixel is 1.5 wide and 1.33 tall here
  float inRad = rad - t;
  if (inRad < 0) inRad = 0;
  const int band = int(ceilf(rad)) + 2;
  for (int Y = Y0; Y < Y1; Y++) {
    const bool edgeRow = Y < Y0 + band || Y >= Y1 - band;
    if (!edgeRow && !ring) fillPhys(X0 + band, Y, X1 - band, Y + 1, color);
    for (int X = X0; X < X1; X++) {
      if (!edgeRow && X >= X0 + band && X < X1 - band) {
        X = X1 - band - 1;
        continue;
      }
      float a = rrectCover(X + 0.5f, Y + 0.5f, cx, cy, hx, hy, rad);
      if (ring && a > 0) a -= rrectCover(X + 0.5f, Y + 0.5f, cx, cy, hx - t, hy - t, inRad);
      if (a > 0) blendPhys(X, Y, color, uint32_t(a * 15.0f + 0.5f));
    }
  }
  markDirty(Y0, Y1);
}

void BvccS3Display::fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color) {
  roundRect(x, y, w, h, r, color, false);
}
void BvccS3Display::drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color) {
  roundRect(x, y, w, h, r, color, true);
}

// Bitmaps: each physical pixel takes the area-weighted share of the (at most 2x2) bitmap pixels
// it covers. Thirds horizontally, quarters vertically (see overlap()).
void BvccS3Display::drawBitmap(int16_t x, int16_t y, const uint8_t bitmap[], int16_t w, int16_t h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  const int byteWidth = (w + 7) / 8;
  const int X0 = PX(x), X1 = PX(x + w), Y0 = PY(y), Y1 = PY(y + h);
  for (int Y = Y0; Y < Y1; Y++) {
    const int v0 = 3 * Y, v1 = v0 + 3, j0 = floorDiv(v0, 4) - y;
    for (int X = X0; X < X1; X++) {
      const int u0 = 2 * X, u1 = u0 + 2, i0 = floorDiv(u0, 3) - x;
      int sum = 0;
      for (int j = j0; j <= j0 + 1; j++) {
        if (j < 0 || j >= h) continue;
        const int oy = overlap(v0, v1, 4 * (y + j), 4 * (y + j) + 4);
        if (!oy) continue;
        for (int i = i0; i <= i0 + 1; i++) {
          if (i < 0 || i >= w) continue;
          const int ox = overlap(u0, u1, 3 * (x + i), 3 * (x + i) + 3);
          if (ox && (pgm_read_byte(&bitmap[j * byteWidth + i / 8]) & (0x80 >> (i & 7)))) sum += ox * oy;
        }
      }
      if (sum) blendPhys(X, Y, color, uint32_t((sum * 15 + 3) / 6));  // a physical pixel is 2 x 3 units
    }
  }
  markDirty(Y0, Y1);
}

void BvccS3Display::drawRGBBitmap(int16_t x, int16_t y, const uint16_t bitmap[], int16_t w, int16_t h) {
  if (w <= 0 || h <= 0 || !frame_) return;
  const int X0 = PX(x), X1 = PX(x + w), Y0 = PY(y), Y1 = PY(y + h);
  for (int Y = Y0 < 0 ? 0 : Y0; Y < Y1 && Y < OUT_H; Y++) {
    const int v0 = 3 * Y, v1 = v0 + 3, j0 = floorDiv(v0, 4) - y;
    for (int X = X0 < 0 ? 0 : X0; X < X1 && X < OUT_W; X++) {
      const int u0 = 2 * X, u1 = u0 + 2, i0 = floorDiv(u0, 3) - x;
      uint32_t r = 0, g = 0, b = 0, total = 0;
      for (int j = j0; j <= j0 + 1; j++) {
        if (j < 0 || j >= h) continue;
        const int oy = overlap(v0, v1, 4 * (y + j), 4 * (y + j) + 4);
        if (!oy) continue;
        for (int i = i0; i <= i0 + 1; i++) {
          if (i < 0 || i >= w) continue;
          const int ox = overlap(u0, u1, 3 * (x + i), 3 * (x + i) + 3);
          if (!ox) continue;
          const uint16_t p = pgm_read_word(&bitmap[j * w + i]);
          const uint32_t wgt = uint32_t(ox * oy);
          r += (p >> 11) * wgt;
          g += ((p >> 5) & 63) * wgt;
          b += (p & 31) * wgt;
          total += wgt;
        }
      }
      if (total)
        frame_[size_t(Y) * OUT_W + X] =
            uint16_t((((r + total / 2) / total) << 11) | (((g + total / 2) / total) << 5) | ((b + total / 2) / total));
    }
  }
  markDirty(Y0, Y1);
}

void BvccS3Display::drawAlphaPhys(int X0, int Y0, const uint8_t *alpha, int w, int h, uint16_t color) {
  if (!frame_ || !alpha || w <= 0 || h <= 0) return;
  const int stride = (w + 1) / 2;
  for (int j = 0; j < h; j++) {
    const int Y = Y0 + j;
    if (Y < 0 || Y >= OUT_H) continue;
    for (int i = 0; i < w; i++) {
      const uint8_t b = pgm_read_byte(&alpha[j * stride + i / 2]);
      const uint32_t a = (i & 1) ? (b & 15u) : uint32_t(b >> 4);
      if (a) blendPhys(X0 + i, Y, color, a);
    }
  }
  markDirty(Y0, Y0 + h);
}

void BvccS3Display::drawAlpha(int16_t x, int16_t y, const uint8_t *alpha, int w, int h, uint16_t color) {
  drawAlphaPhys(PX(x), PY(y), alpha, w, h, color);
}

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
