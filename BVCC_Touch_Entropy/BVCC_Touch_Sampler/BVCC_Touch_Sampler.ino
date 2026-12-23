// BVCC Touch Sampler: MEASUREMENT ONLY, never a wallet.
//
// Streams every touch sample that the touch step of BVCC Quantum Wallet firmware 0.9.0
// (src/bvcc_entropy.cpp, hybridTouchPoll in recovery_ui.h) would accept, so the step's
// min-entropy can be estimated with NIST SP 800-90B (ea_non_iid). It uses the same pins,
// the same coordinate mapping, the same acceptance rules (contact inside the capture box,
// raw ranges, at least 20 ms between accepted samples, active time credited only for
// gaps up to 50 ms) and the same 25 ms main loop.
//
// It has no key, no vault and no NVS access. Flashing it replaces the wallet firmware but
// leaves the wallet's encrypted vault in flash (keep "Erase All Flash Before Sketch Upload"
// disabled); flashing the wallet firmware back brings the wallet back.
//
// Output at 115200 baud:
//   BVCC_TOUCH_SAMPLER v1 ...                    once at start
//   S <session> <x> <y> <z> <t_us>                one per accepted sample: raw XPT2046
//                                                 readings, microseconds since the session began
//   SESSION <n> END samples=<k> active_ms=<ms>   after 15 s of active movement and 600 samples,
//                                                 the wallet's completion rule
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <XPT2046_Touchscreen.h>
#include "esp_timer.h"

SPIClass displaySPI(HSPI), touchSPI(VSPI);
Adafruit_ST7789 tft(&displaySPI, 15, 2, -1);
XPT2046_Touchscreen touch(33);
constexpr uint16_t BG = 0x0000, GOLD = 0xD5A5, MUTED = 0xB596, HEADER = 0x1082;

// The wallet's values (src/bvcc_entropy.h and .cpp, firmware 0.9.0).
constexpr uint64_t MIN_GAP = 20000, MAX_GAP = 50000, TARGET_US = 15000000ULL;
constexpr uint32_t MIN_SAMPLES = 600;

static uint32_t session = 1, samples = 0, total = 0, drawnAt = 0;
static uint64_t origin = 0, active = 0, previous = 0, lastSample = 0;
static bool previousValid = false, haveSample = false;

static void centerText(const char *s, int y, int size, uint16_t color) {
  tft.setTextSize(size); tft.setTextColor(color);
  tft.setCursor((320 - (int)strlen(s) * 6 * size) / 2, y); tft.print(s);
}

static void frame() {
  tft.fillScreen(BG); tft.fillRect(0, 0, 320, 38, HEADER);
  centerText("TOUCH SAMPLER", 11, 2, GOLD);
  centerText("MEASUREMENT ONLY - NO WALLET, NO KEY", 46, 1, ST77XX_WHITE);
  tft.drawRoundRect(8, 76, 304, 104, 6, GOLD);
  centerText("MOVE FINGER HERE", 109, 2, ST77XX_WHITE);
  centerText("Lift to pause. Move as you would in the wallet.", 139, 1, MUTED);
}

// Redrawn every 250 ms, as the wallet's progress bar, so the loop timing matches.
static void progress() {
  const uint32_t ms = millis();
  if (ms - drawnAt < 250) return;
  drawnAt = ms;
  char text[64];
  snprintf(text, sizeof(text), "Session %lu  %lu/15 s  %lu samples", (unsigned long)session,
           (unsigned long)(active / 1000000ULL), (unsigned long)samples);
  tft.fillRect(8, 58, 304, 14, BG); centerText(text, 60, 1, GOLD);
  snprintf(text, sizeof(text), "Total %lu samples", (unsigned long)total);
  tft.fillRect(8, 190, 304, 14, BG); centerText(text, 192, 1, MUTED);
}

void setup() {
  Serial.begin(115200); delay(1000);
  pinMode(21, OUTPUT); digitalWrite(21, HIGH);
  pinMode(15, OUTPUT); digitalWrite(15, HIGH);
  pinMode(33, OUTPUT); digitalWrite(33, HIGH);
  displaySPI.begin(14, 12, 13, 15); tft.init(240, 320, SPI_MODE3);
  tft.setSPISpeed(10000000); tft.setRotation(1); tft.invertDisplay(false); tft.setTextWrap(false);
  touchSPI.begin(25, 39, 32, 33); touch.begin(touchSPI); touch.setRotation(1);
  frame();
  Serial.println("BVCC_TOUCH_SAMPLER v1 MIN_GAP_US=20000 MAX_GAP_US=50000 SESSION_S=15 MIN_SAMPLES=600 LOOP_MS=25");
  origin = esp_timer_get_time();
}

void loop() {
  const bool contact = touch.touched();
  TS_Point p;
  if (contact) p = touch.getPoint();
  const int x = contact ? map(p.x, 3612, 329, 0, 319) : -1, y = contact ? map(p.y, 3671, 453, 0, 239) : -1;
  const bool valid = contact && x >= 8 && x < 312 && y >= 76 && y < 180;
  const int rx = contact ? p.x : 0, ry = contact ? p.y : 0, rz = contact ? p.z : 0;
  const uint64_t now = esp_timer_get_time();
  if (!valid || rx < 0 || rx > 4095 || ry < 0 || ry > 4095 || rz <= 0 || rz > 65535) {
    previousValid = false;
  } else if (!(haveSample && now - lastSample < MIN_GAP)) {
    Serial.printf("S %lu %d %d %d %llu\n", (unsigned long)session, rx, ry, rz, (unsigned long long)(now - origin));
    ++samples; ++total; haveSample = true; lastSample = now;
    if (previousValid && now - previous <= MAX_GAP) active += now - previous;
    previous = now; previousValid = true;
    if (active >= TARGET_US && samples >= MIN_SAMPLES) {
      Serial.printf("SESSION %lu END samples=%lu active_ms=%llu\n", (unsigned long)session, (unsigned long)samples,
                    (unsigned long long)(active / 1000ULL));
      ++session; samples = 0; active = 0; origin = now; previousValid = false; haveSample = false;
    }
  }
  progress();
  delay(25);
}
