#pragma once
// Firmware updates over USB (1.4.0), on src/bvcc_ota (ESP-IDF build only).
//
//   BVCC/1 <id> UPDATE_BEGIN <size>              UPDATE_READY 0, and the device shows RECEIVING FIRMWARE
//   BVCC/1 <id> UPDATE_DATA <offset> <base64>    UPDATE_OK <next offset>  (1 to 4096 bytes a line, in order)
//   BVCC/1 <id> UPDATE_END <SHA-256: 64 hex>     PENDING and the UPDATE FIRMWARE review; then REJECTED,
//                                                TIMEOUT, or HOLD INSTALL + PIN: UPDATE_INSTALLED <version>
//   BVCC/1 <id> UPDATE_ABORT                     UPDATE_ABORTED
// The board must be unlocked (READY). Nothing changes until the user approves: the image goes to the
// other half of the flash, and the firmware running now stays as it is. The new version then boots on
// trial and is kept once the vault opens with the PIN (UPDATE_CONFIRMED); if it stops before that, the
// bootloader starts the previous version again.

static bvcc_update_review updateReview;
static uint8_t updateChunk[BVCC_UPDATE_CHUNK];
static uint32_t updateAt = 0;         // the last UPDATE_BEGIN or UPDATE_DATA
static int updateShown = -1;          // the percentage on screen
static bool updateCancelled = false;  // CANCEL on the device: the next UPDATE_DATA is told so
static constexpr uint32_t UPDATE_IDLE_MS = 30000;

// The S3 shows finished frames only: show this one before blocking or restarting.
static void showNow() {
#if BVCC_BOARD_S3_35
  tft.present();
#endif
}

static const char *otaError(bvcc_ota::Result r) {
  switch (r) {
    case bvcc_ota::UNSUPPORTED: return "ERROR UPDATE_UNSUPPORTED";
    case bvcc_ota::BAD_SIZE: return "ERROR UPDATE_SIZE";
    case bvcc_ota::WRITE: return "ERROR UPDATE_WRITE";
    case bvcc_ota::HASH: return "ERROR UPDATE_HASH";
    case bvcc_ota::SIGNATURE: return "ERROR UPDATE_SIGNATURE";
    case bvcc_ota::PROJECT: return "ERROR UPDATE_PROGRAM";
    case bvcc_ota::OLDER: return "ERROR UPDATE_NOT_NEWER";
    case bvcc_ota::NO_TRANSFER: return "ERROR UPDATE_NOT_STARTED";
    default: return "ERROR UPDATE_INTERNAL";
  }
}

static const char *otaReason(bvcc_ota::Result r) {
  switch (r) {
    case bvcc_ota::SIGNATURE: return "Not a signed firmware this board trusts";
    case bvcc_ota::HASH: return "The file arrived damaged";
    case bvcc_ota::PROJECT: return "The file is another program";
    case bvcc_ota::OLDER: return "Not newer than the version installed";
    case bvcc_ota::BAD_SIZE: return "The file does not have the expected size";
    case bvcc_ota::WRITE: return "The flash could not be written";
    default: return "The update could not be checked";
  }
}

static void updateProgress() {
  const uint32_t total = bvcc_ota::total();
  const int pct = total ? (int)((uint64_t)bvcc_ota::received() * 100u / total) : 0;
  if (pct == updateShown) return;
  updateShown = pct;
  const int w = 256 * pct / 100;
  tft.drawRect(30, 96, 260, 22, GOLD);
  tft.fillRect(32, 98, w, 18, GOLD);
  tft.fillRect(32 + w, 98, 256 - w, 18, BG);
  char text[8];
  snprintf(text, sizeof(text), "%d%%", pct);
  tft.fillRect(110, 128, 100, 16, BG);
  centerText(text, 128, 2, ST77XX_WHITE);
}

static void updateReceivingScreen() {
  screen = UPDATE_RECEIVING; header();
  centerText("RECEIVING FIRMWARE", 54, 2, GOLD);
  updateShown = -1; updateProgress();
  centerText("Keep the cable connected. Nothing is", 154, 1, MUTED);
  centerText("installed until you approve it here.", 166, 1, MUTED);
  drawMenuButton(90);
  resetTouch();
}

// The transfer failed: drop it and go back to the menu.
static void failUpdate(const char *id, const char *error) {
  bvcc_ota::abort();
  replyLine(id, error);
  if (keyReady) readyScreen();
}

static bool updateDecimal(const char *s, size_t len, uint32_t &out) {
  if (len == 0 || len > 7 || (len > 1 && s[0] == '0')) return false;
  uint32_t v = 0;
  for (size_t i = 0; i < len; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10u + (uint32_t)(s[i] - '0');
  }
  out = v;
  return true;
}

static void handleUpdateBegin(const char *id, const char *args) {
  if (!updatesSupported) { replyLine(id, "ERROR UPDATE_UNSUPPORTED"); return; }
  if (!readyForRequest(id)) return;
  uint32_t size = 0;
  if (!updateDecimal(args, strlen(args), size)) { replyLine(id, "ERROR REQUEST_FORMAT"); return; }
  const bvcc_ota::Result r = bvcc_ota::begin(size);
  if (r != bvcc_ota::OK) { replyLine(id, otaError(r)); return; }
  updateCancelled = false;
  updateAt = lastActivity = millis();
  updateReceivingScreen();
  replyLine(id, "UPDATE_READY 0");
}

static void handleUpdateData(const char *id, const char *args) {
  if (screen != UPDATE_RECEIVING || !bvcc_ota::active()) {
    replyLine(id, updateCancelled ? "ERROR UPDATE_CANCELLED" : "ERROR UPDATE_NOT_STARTED");
    updateCancelled = false;
    return;
  }
  const char *space = strchr(args, ' ');
  uint32_t offset = 0;
  if (!space || !updateDecimal(args, (size_t)(space - args), offset)) { failUpdate(id, "ERROR REQUEST_FORMAT"); return; }
  const long len = bvcc_base64_decode(space + 1, strlen(space + 1), updateChunk, sizeof(updateChunk));
  if (len <= 0) { failUpdate(id, "ERROR REQUEST_FORMAT"); return; }
  uint32_t next = 0;
  const bvcc_ota::Result r = bvcc_ota::write(offset, updateChunk, (size_t)len, next);
  wipe(updateChunk, sizeof(updateChunk));
  if (r != bvcc_ota::OK) { failUpdate(id, otaError(r)); return; }
  updateAt = lastActivity = millis();
  updateProgress();
  beginTaggedReply(id, "UPDATE_OK ");
  Serial.println((unsigned long)next);
}

static void handleUpdateEnd(const char *id, const char *args) {
  if (screen != UPDATE_RECEIVING || !bvcc_ota::active()) { replyLine(id, "ERROR UPDATE_NOT_STARTED"); return; }
  uint8_t sha[32];
  if (strlen(args) != 64 || !decodeLowerHex(args, 64, sha)) { failUpdate(id, "ERROR REQUEST_FORMAT"); return; }
  screen = STARTING; header(); centerText("CHECKING SIGNATURE...", 95, 2, GOLD); showNow();
  const bvcc_ota::Result r = bvcc_ota::finish(sha, updateReview);
  if (r != bvcc_ota::OK) {
    bvcc_ota::abort();
    replyLine(id, otaError(r));
    Serial.printf("UPDATE_REFUSED %s\n", otaError(r) + 6);
    resultScreen("NOT INSTALLED", otaReason(r), ST77XX_RED);
    return;
  }
  pendingKind = REQ_UPDATE; reviewPages = 1;
  memcpy(pendingId, id, REQUEST_ID_HEX + 1);
  requestScreen();
}

static void handleUpdateAbort(const char *id) {
  if (screen == PENDING && pendingKind == REQ_UPDATE) {
    replyLine(pendingId, "REJECTED");
    resultScreen("CANCELLED", "The firmware was not installed", ST77XX_RED);
  } else if (screen == UPDATE_RECEIVING) {
    bvcc_ota::abort();
    readyScreen();
  } else {
    bvcc_ota::abort();
  }
  replyLine(id, "UPDATE_ABORTED");
}

// CANCEL on the device while the file arrives.
static void cancelUpdateTransfer() {
  bvcc_ota::abort();
  updateCancelled = true;
  Serial.println("UPDATE_CANCELLED");
  readyScreen();
}

// UPDATE FIRMWARE: what is installed, checked on the device, then HOLD INSTALL and the PIN.
static void drawUpdateReview() {
  bvcc_row rows[BVCC_SCREEN_ROWS];
  const unsigned count = bvcc_update_rows(&updateReview, rows);
  centerText("UPDATE FIRMWARE", 42, 2, GOLD);
  tft.fillRoundRect(12, 60, 296, 118, 6, CARD);
  drawRows(rows, count);
}

static void approveUpdate() { startPinCheck(PURPOSE_UPDATE); }

// The PIN was right: boot the new version next, on trial, and restart now.
static void installUpdate() {
  if (!bvcc_ota::install()) {
    replyLine(pendingId, "ERROR UPDATE_INSTALL");
    resultScreen("NOT INSTALLED", "The new version could not be selected", ST77XX_RED);
    return;
  }
  char version[24];
  snprintf(version, sizeof(version), "%u.%u.%u", updateReview.version[0], updateReview.version[1], updateReview.version[2]);
  beginTaggedReply(pendingId, "UPDATE_INSTALLED ");
  Serial.println(version);
  wipe(pendingId, sizeof(pendingId));
  char line[48];
  screen = STARTING; header();
  centerText("INSTALLED", 70, 3, GOLD);
  snprintf(line, sizeof(line), "Restarting with v%s", version);
  centerText(line, 120, 1, ST77XX_WHITE);
  centerText("Unlock it with your PIN to keep it.", 140, 1, MUTED);
  showNow();
  Serial.flush();
  wipeSession(false);
  delay(1500);
  esp_restart();
}

static void cancelUpdateInstall() {
  replyLine(pendingId, "REJECTED");
  resultScreen("CANCELLED", "The firmware was not installed", ST77XX_RED);
}

// On trial, the version is kept once the vault opens (or when there is no vault to open).
static void confirmUpdate() {
  if (!updateTrial) return;
  bvcc_ota::confirm();
  updateTrial = false;
  Serial.println("UPDATE_CONFIRMED " BVCC_FIRMWARE_VERSION);
}

// A start-up check failed on a version on trial: go back to the previous one.
static void bootFailed(const char *error) {
  if (error) Serial.println(error);
  if (bvcc_ota::onTrial()) {
    Serial.println("UPDATE_ROLLBACK");
    Serial.flush();
    bvcc_ota::rollback();
  }
  lockDevice(true);
}

static void updatePoll() {
  if (screen == UPDATE_RECEIVING && millis() - updateAt >= UPDATE_IDLE_MS) {
    bvcc_ota::abort();
    Serial.println("UPDATE_ABORTED TIMEOUT");
    readyScreen();
  }
}
