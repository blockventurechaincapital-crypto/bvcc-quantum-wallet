// BVCC S3 Entropy: MEASUREMENT ONLY, never a wallet. ESP32-S3 3.5in board.
//
// Publishes diagnostic data for the two entropy inputs that change on this board, for the
// host recorder medir-entropia-s3.ps1:
//
//  1. Hardware RNG. The entropy source is enabled at startup and stays on, as in the wallet
//     (src/bvcc_crypto.c, RNG_MODE=ALWAYS). "RNG <k>" sends block k: 1024 lines
//     "R <k> <i> <64 hex>" of esp_fill_random output (32 KiB), then "RNG_BLOCK_END <k> lines=1024".
//     These bytes are published, so they must never be used as a seed.
//  2. Touch. "TOUCH <n>" shows the wallet's capture box and streams every sample the wallet's
//     touch step would accept on this board (src/bvcc_entropy.cpp and readTouch in the .ino,
//     firmware 1.2.0): same box, raw values, 20 ms minimum gap, active time credited only for
//     gaps up to 50 ms, 25 ms main loop. One line "S <session> <x> <y> <z> <t_us>" per sample,
//     "SESSION <n> END samples=<k> active_ms=<ms>" after 15 s of movement and 600 samples (the
//     wallet's completion rule), and "TOUCH_DONE" after n sessions. Same format as
//     BVCC_Touch_Sampler, so analyze-touch.py reads it.
//
// No key, no vault, no NVS access, no Wi-Fi or Bluetooth. Flashing it leaves the wallet's
// encrypted vault in flash; flashing the wallet firmware back brings the wallet back.
#include <Arduino.h>
#include "bootloader_random.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "src/bvcc_s3_display.h"

#if !BVCC_BOARD_S3_35
#error "BVCC S3 Entropy is for the ESP32-S3 3.5in board only."
#endif

static BvccS3Display tft;
constexpr uint16_t BG = 0x0000, GOLD = 0xD5A5, MUTED = 0xB596, HEADER = 0x1082, WHITE = 0xFFFF;

// The wallet's values (src/bvcc_entropy.h and .cpp, firmware 1.2.0).
constexpr uint64_t MIN_GAP = 20000, MAX_GAP = 50000, TARGET_US = 15000000ULL;
constexpr uint32_t MIN_SAMPLES = 600, RNG_LINES = 1024, MAX_SESSIONS = 50;

enum Mode { WAITING, TOUCHING, DONE };
static Mode mode = WAITING;
static uint32_t wanted = 0, session = 1, samples = 0, total = 0, drawnAt = 0;
static uint64_t origin = 0, active = 0, previous = 0, lastSample = 0;
static bool previousValid = false, haveSample = false;
static char cmd[40];
static size_t cmdLen = 0;

static void centerText(const char *s, int y, int size, uint16_t color) {
  tft.setTextSize(size); tft.setTextColor(color);
  tft.setCursor((320 - (int)strlen(s) * 6 * size) / 2, y); tft.print(s);
}

static void header() {
  tft.fillScreen(BG); tft.fillRect(0, 0, 320, 38, HEADER);
  centerText("BVCC ENTROPY TEST", 11, 2, GOLD);
  tft.drawFastHLine(0, 38, 320, GOLD);
  centerText("MEASUREMENT ONLY - NO WALLET, NO KEY", 46, 1, WHITE);
}

static void waitingScreen(const char *line) {
  header();
  centerText(line, 100, 2, WHITE);
  centerText("Leave the board connected to the PC.", 140, 1, MUTED);
}

static void touchScreen() {
  header();
  tft.drawRoundRect(8, 76, 304, 104, 6, GOLD);
  centerText("MOVE FINGER HERE", 109, 2, WHITE);
  centerText("Lift to pause. Move as you would in the wallet.", 139, 1, MUTED);
  drawnAt = millis() - 250;
}

// Redrawn every 250 ms, as the wallet's progress bar, so the loop timing matches.
static void progress() {
  const uint32_t ms = millis();
  if (ms - drawnAt < 250) return;
  drawnAt = ms;
  char text[64];
  snprintf(text, sizeof(text), "Session %lu/%lu  %lu/15 s  %lu samples", (unsigned long)session,
           (unsigned long)wanted, (unsigned long)(active / 1000000ULL), (unsigned long)samples);
  tft.fillRect(8, 58, 304, 14, BG); centerText(text, 60, 1, GOLD);
  snprintf(text, sizeof(text), "Total %lu samples", (unsigned long)total);
  tft.fillRect(8, 190, 304, 14, BG); centerText(text, 192, 1, MUTED);
}

static void sendRngBlock(uint32_t k) {
  static const char hex[] = "0123456789abcdef";
  uint8_t b[32];
  char line[96];
  for (uint32_t i = 0; i < RNG_LINES; ++i) {
    esp_fill_random(b, sizeof(b));
    int n = snprintf(line, sizeof(line), "R %lu %lu ", (unsigned long)k, (unsigned long)i);
    for (size_t j = 0; j < sizeof(b); ++j) { line[n++] = hex[b[j] >> 4]; line[n++] = hex[b[j] & 15]; }
    line[n++] = '\n';
    Serial.write(reinterpret_cast<const uint8_t *>(line), (size_t)n);
  }
  Serial.printf("RNG_BLOCK_END %lu lines=%lu\n", (unsigned long)k, (unsigned long)RNG_LINES);
}

static void startTouch(uint32_t n) {
  wanted = n; session = 1; samples = 0; total = 0; active = 0;
  previousValid = false; haveSample = false;
  origin = esp_timer_get_time();
  mode = TOUCHING; touchScreen();
  Serial.println("BVCC_TOUCH_SAMPLER v1 BOARD=S3_35 MIN_GAP_US=20000 MAX_GAP_US=50000 SESSION_S=15 MIN_SAMPLES=600 LOOP_MS=25");
}

static void command(const char *c) {
  unsigned long v = 0;
  if (!strcmp(c, "PING")) Serial.println("PONG BVCC_S3_ENTROPY v1 RNG=ALWAYS");
  else if (sscanf(c, "RNG %lu", &v) == 1 && v < 4096) {
    if (mode == WAITING) waitingScreen("RNG TEST...");
    sendRngBlock((uint32_t)v);
  } else if (sscanf(c, "TOUCH %lu", &v) == 1 && v >= 1 && v <= MAX_SESSIONS) startTouch((uint32_t)v);
  else Serial.println("ERROR COMMAND");
}

static void serialPoll() {
  while (Serial.available()) {
    const int ch = Serial.read();
    if (ch < 0) return;
    if (ch == '\n' || ch == '\r') {
      if (cmdLen) { cmd[cmdLen] = 0; command(cmd); cmdLen = 0; }
    } else if (cmdLen < sizeof(cmd) - 1) cmd[cmdLen++] = (char)ch;
    else cmdLen = 0;  // overlong line: drop it
  }
}

static void touchStep() {
  int x = -1, y = -1, rx = 0, ry = 0;
  const bool contact = bvcc_s3_touch::read(x, y, rx, ry);
  const int rz = contact ? 1 : 0;  // capacitive: no pressure reading, as in the wallet
  if (!contact) { x = -1; y = -1; rx = 0; ry = 0; }
  const bool valid = contact && x >= 8 && x < 312 && y >= 76 && y < 180;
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
      if (session >= wanted) {
        Serial.printf("TOUCH_DONE sessions=%lu samples=%lu\n", (unsigned long)session, (unsigned long)total);
        mode = DONE; waitingScreen("DONE");
        centerText("You can close the PC window.", 160, 1, GOLD);
        return;
      }
      ++session; samples = 0; active = 0; origin = now; previousValid = false; haveSample = false;
    }
  }
  progress();
}

void setup() {
  bootloader_random_enable();  // as bvcc_rng_init(): the source stays on from startup
  Serial.setRxBufferSize(1024);
  Serial.setTxBufferSize(16384);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(500);
  if (!tft.begin()) Serial.println("DISPLAY_ERROR");
  tft.setTextWrap(false);
  if (!bvcc_s3_touch::begin()) Serial.println("TOUCH_ERROR");
  waitingScreen("WAITING FOR THE PC");
  Serial.println("BVCC_S3_ENTROPY v1 RNG=ALWAYS");
}

void loop() {
  serialPoll();
  if (mode == TOUCHING) touchStep();
  delay(25);
}
