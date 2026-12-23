#pragma once
// The menus of an unlocked device.
//   READY      ADDRESS | SETTINGS | HOLD LOCK
//   ADDRESS    the device's own BVCC Quantum Wallet (1.0 factory): QR code with the EIP-55
//              address below it on one line; a touch anywhere closes it
//   SETTINGS   INFO | FIRMWARE | SECURITY | CONTACTS | BACK
//   INFO       firmware, key fingerprint, wallet, networks, entropy, PIN and lock policy
//   SECURITY   WORDS | ERASE | BLIND SIGNING | BLIND TYPED DATA | BACK
//              WORDS: the 24 recovery words after the PIN again (the seed is decrypted from
//              the vault for this: the ML-DSA private key in RAM does not contain it)
//              ERASE: HOLD ERASE, then the PIN, then the whole NVS partition is erased
//              BLIND SIGNING: off by default; turning it on needs HOLD ENABLE
//              BLIND TYPED DATA: the same for EIP-712 data the device cannot decode
//              Both turn themselves off after one signature that needed them, when the
//              device locks and at boot.
//   FIRMWARE   (1.4.7) the running version, the previous one and whether the board is sealed.
//              GO BACK: HOLD, then the PIN; the previous version boots, on trial like an update.
//              SEAL BOARD: only on a secured board that has a previous version, so one that has
//              updated itself at least once: HOLD SEAL, then the PIN, and its eFuses are burned
//              for ever (release mode, USB download mode off).
//   CONTACTS   the saved contacts, five per page (PREV | BACK | NEXT); a touch opens one:
//              its name and full address, BACK | HOLD DELETE. Contacts are added from the
//              computer (USB CONTACT_ADD) and stored only after HOLD SAVE on the device.
// Actions 4 and 50..96. A view that shows key material clears it when it closes, and the
// auto-lock (AUTO_LOCK_MS without a touch or a signing request) applies to every view.

enum MenuPurpose : uint8_t { PURPOSE_NONE, PURPOSE_WORDS, PURPOSE_ERASE, PURPOSE_UPDATE, PURPOSE_GO_BACK, PURPOSE_SEAL };
static MenuPurpose menuPurpose = PURPOSE_NONE;
static constexpr unsigned CONTACTS_PER_PAGE = 5;
static unsigned contactsPage = 0, contactShown = 0;  // CONTACTS_VIEW page, CONTACT_VIEW index

static char previousVersion[32] = {0};  // FIRMWARE_VIEW: the version GO BACK would boot, or empty
static bool boardSealable = false;       // FIRMWARE_VIEW: read once when it opens

static void clearMenu() { menuPurpose = PURPOSE_NONE; contactsPage = 0; contactShown = 0; }  // words and page: clearRecovery()

static bool menuScreen() {
  switch (screen) {
    case ADDRESS_VIEW: case WORDS_VIEW: case ERASE_CONFIRM: case PIN_CHECK:
    case SETTINGS_VIEW: case SECURITY_VIEW: case INFO_VIEW: case BLIND_CONFIRM: case BLIND_TYPED_CONFIRM:
    case CONTACTS_VIEW: case CONTACT_VIEW:
    case FIRMWARE_VIEW: case GO_BACK_CONFIRM: case SEAL_CONFIRM: return true;
    default: return false;
  }
}

static bool autoLockActive() { return keyReady && (screen == READY || screen == RESULT || menuScreen()); }

// One geometry for drawing, touch feedback and hit testing.
static bool menuGeometry(int a, int &x, int &y, int &w, int &h, const char *&label, uint16_t &bg) {
  bg = HEADER;
  switch (screen) {
    case UPDATE_RECEIVING:
      if (a == 90) { x = 75; y = 186; w = 170; h = 34; label = "CANCEL"; return true; }
      return false;
    case READY:
      if (a == 50) { x = 12; y = 118; w = 142; h = 40; label = "ADDRESS"; return true; }
      if (a == 61) { x = 166; y = 118; w = 142; h = 40; label = "SETTINGS"; return true; }
      if (a == 4) { x = 75; y = 168; w = 170; h = 40; label = "HOLD LOCK"; return true; }
      return false;
    case SETTINGS_VIEW:
      if (a == 62) { x = 12; y = 68; w = 142; h = 36; label = "INFO"; return true; }
      if (a == 91) { x = 166; y = 68; w = 142; h = 36; label = "FIRMWARE"; return true; }
      if (a == 63) { x = 12; y = 110; w = 296; h = 36; label = "SECURITY"; return true; }
      if (a == 75) { x = 12; y = 152; w = 296; h = 32; label = "CONTACTS"; return true; }
      if (a == 64) { x = 75; y = 190; w = 170; h = 30; label = "BACK"; return true; }
      return false;
    case FIRMWARE_VIEW:
      if (a == 92 && previousVersion[0]) { x = boardSealable ? 12 : 89; y = 138; w = 142; h = 38; label = "GO BACK"; return true; }
      if (a == 93 && previousVersion[0] && boardSealable) { x = 166; y = 138; w = 142; h = 38; label = "SEAL BOARD"; bg = RED; return true; }
      if (a == 94) { x = 75; y = 190; w = 170; h = 30; label = "BACK"; return true; }
      return false;
    case GO_BACK_CONFIRM:
    case SEAL_CONFIRM:
      if (a == 95 || a == 96) {
        x = a == 95 ? 12 : 166; y = 182; w = 142; h = 38;
        label = a == 95 ? "CANCEL" : screen == SEAL_CONFIRM ? "HOLD SEAL" : "HOLD BACK";
        if (a == 96 && screen == SEAL_CONFIRM) bg = RED;
        return true;
      }
      return false;
    case CONTACTS_VIEW:
      if (a >= 80 && a < 80 + (int)CONTACTS_PER_PAGE) {
        const unsigned i = contactsPage * CONTACTS_PER_PAGE + (unsigned)(a - 80);
        if (i >= contactCount) return false;
        x = 12; y = 64 + (a - 80) * 24; w = 296; h = 21; label = contacts[i].name;
        return true;
      }
      if (a == 76) { x = 115; y = 190; w = 90; h = 30; label = "BACK"; return true; }
      if (a == 77 && contactsPage > 0) { x = 12; y = 190; w = 90; h = 30; label = "PREV"; return true; }
      if (a == 78 && (contactsPage + 1) * CONTACTS_PER_PAGE < contactCount) { x = 218; y = 190; w = 90; h = 30; label = "NEXT"; return true; }
      return false;
    case CONTACT_VIEW:
      if (a == 85 || a == 86) {
        x = a == 85 ? 12 : 166; y = 182; w = 142; h = 38; label = a == 85 ? "BACK" : "HOLD DELETE";
        if (a == 86) bg = RED;
        return true;
      }
      return false;
    case SECURITY_VIEW:
      if (a == 51) { x = 12; y = 62; w = 142; h = 34; label = "WORDS"; return true; }
      if (a == 52) { x = 166; y = 62; w = 142; h = 34; label = "ERASE"; bg = RED; return true; }
      if (a == 67) {
        x = 12; y = 102; w = 296; h = 32; label = blindSigning ? "BLIND SIGNING: ON" : "BLIND SIGNING: OFF";
        if (blindSigning) bg = RED;
        return true;
      }
      if (a == 72) {
        x = 12; y = 140; w = 296; h = 32; label = blindTypedData ? "BLIND TYPED DATA: ON" : "BLIND TYPED DATA: OFF";
        if (blindTypedData) bg = RED;
        return true;
      }
      if (a == 65) { x = 75; y = 194; w = 170; h = 30; label = "BACK"; return true; }
      return false;
    case BLIND_CONFIRM:
    case BLIND_TYPED_CONFIRM: {
      const int cancel = screen == BLIND_CONFIRM ? 68 : 73, enable = screen == BLIND_CONFIRM ? 69 : 74;
      if (a == cancel || a == enable) {
        x = a == cancel ? 12 : 166; y = 182; w = 142; h = 38; label = a == cancel ? "CANCEL" : "HOLD ENABLE";
        if (a == enable) bg = RED;
        return true;
      }
      return false;
    }
    case INFO_VIEW:
      if (a == 66) { x = 75; y = 190; w = 170; h = 30; label = "BACK"; return true; }
      return false;
    case ADDRESS_VIEW:  // the whole screen closes it
      if (a == 55) { x = 0; y = 39; w = 320; h = 189; label = ""; return true; }
      return false;
    case WORDS_VIEW:
      if (a == 56 || a == 57) {
        x = a == 56 ? 12 : 118; y = 187; w = a == 56 ? 94 : 190; h = 33;
        label = a == 56 ? (page == 0 ? "CLOSE" : "BACK") : (page == 3 ? "DONE" : "NEXT");
        if (a == 57) bg = GREEN;
        return true;
      }
      return false;
    case ERASE_CONFIRM:
      if (a == 58 || a == 59) {
        x = a == 58 ? 12 : 166; y = 182; w = 142; h = 38; label = a == 58 ? "CANCEL" : "HOLD ERASE";
        if (a == 59) bg = RED;
        return true;
      }
      return false;
    case ERASED:
      if (a == 60) { x = 75; y = 186; w = 170; h = 34; label = "DONE"; return true; }
      return false;
    default:
      return false;
  }
}

static int menuButton(int px, int py) {
  static const int ids[] = {4, 50, 51, 52, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 72, 73, 74,
                            75, 76, 77, 78, 80, 81, 82, 83, 84, 85, 86, 90, 91, 92, 93, 94, 95, 96};
  for (int a : ids) {
    int x, y, w, h; const char *label; uint16_t bg;
    if (menuGeometry(a, x, y, w, h, label, bg) && px >= x && px < x + w && py >= y && py < y + h) return a;
  }
  return 0;
}

static void drawMenuButton(int a) {
  int x, y, w, h; const char *label; uint16_t bg;
  if (menuGeometry(a, x, y, w, h, label, bg) && *label) uiButton(x, y, w, h, label, bg);
}

static void fingerprintShort(char *out, size_t cap) {
  snprintf(out, cap, "Key %02x%02x%02x%02x...%02x%02x%02x", keyFingerprint[0], keyFingerprint[1], keyFingerprint[2],
           keyFingerprint[3], keyFingerprint[29], keyFingerprint[30], keyFingerprint[31]);
}

void readyScreen() {
  screen = READY; header(); lastActivity = millis();
  centerText("DEVICE READY", 48, 2, GOLD);
  centerText("ML-DSA-65 | Post-quantum", 72, 1, ST77XX_WHITE);
  centerText("Waiting for USB request", 86, 1, MUTED);
  if (computeKeyHashes()) {
    char fp[40];
    fingerprintShort(fp, sizeof(fp));
    centerText(fp, 100, 1, MUTED);
  }
  drawMenuButton(50); drawMenuButton(61); drawMenuButton(4);
  resetTouch(); Serial.println("READY");
}

// ---------------------------------------------------------------- address

static void addressScreen() {
  uint8_t wallet[20];
  char text[43];
  if (!computeKeyHashes()) { lockDevice(true); return; }
  bvcc_eth_wallet_address(keyHash, wallet);
  bvcc_eth_checksum(wallet, text);
  screen = ADDRESS_VIEW; header();
  centerText("WALLET ADDRESS - SAME ON EVERY NETWORK", 43, 1, GOLD);
  // The EIP-55 address, nothing else, so any wallet app can scan it.
  static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(5)], scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(5)];
  if (qrcodegen_encodeText(text, scratch, qr, qrcodegen_Ecc_MEDIUM, 1, 5, qrcodegen_Mask_AUTO, true)) {
    const int n = qrcodegen_getSize(qr), quiet = 2, scale = 132 / (n + 2 * quiet);
    const int side = (n + 2 * quiet) * scale, x0 = (320 - side) / 2, y0 = 54;
    tft.fillRect(x0, y0, side, side, ST77XX_WHITE);
    for (int r = 0; r < n; r++)
      for (int c = 0; c < n; c++)
        if (qrcodegen_getModule(qr, c, r)) tft.fillRect(x0 + (quiet + c) * scale, y0 + (quiet + r) * scale, scale, scale, BG);
  } else {
    centerText("QR ERROR", 110, 2, ST77XX_RED);
  }
  centerText(text, 194, 1, ST77XX_WHITE);  // 42 characters, one line
  centerText("Touch to close", 212, 1, MUTED);
  Serial.print("WALLET_ADDRESS="); Serial.println(text);
  wipe(qr, sizeof(qr)); wipe(scratch, sizeof(scratch));
  resetTouch();
}

// ---------------------------------------------------------------- settings and info

static void settingsScreen() {
  clearMenu(); screen = SETTINGS_VIEW; header();
  centerText("SETTINGS", 46, 2, GOLD);
  drawMenuButton(62); drawMenuButton(91); drawMenuButton(63); drawMenuButton(75); drawMenuButton(64);
  resetTouch();
}

static void securityScreen() {
  clearMenu(); screen = SECURITY_VIEW; header();
  centerText("SECURITY", 44, 2, GOLD);
  drawMenuButton(51); drawMenuButton(52); drawMenuButton(67); drawMenuButton(72); drawMenuButton(65);
  centerText("WORDS and ERASE ask for your PIN again.", 180, 1, MUTED);
  resetTouch();
}

// Blind signing: dApp calls the device cannot decode. Turning it on needs a HOLD on a
// screen that says what it means; turning it off is one tap.
static void blindConfirmScreen() {
  screen = BLIND_CONFIRM; header();
  centerText("ENABLE BLIND SIGNING", 44, 2, ST77XX_ORANGE);
  centerText("dApps may then ask for calls this device", 72, 1, ST77XX_WHITE);
  centerText("cannot decode. You will see only the", 86, 1, ST77XX_WHITE);
  centerText("contract, function, ETH and data hash.", 100, 1, ST77XX_WHITE);
  centerText("Check every call on the computer first.", 120, 1, MUTED);
  centerText("It turns off by itself after one blind", 138, 1, GOLD);
  centerText("signature, when the device locks or restarts.", 152, 1, GOLD);
  drawMenuButton(68); drawMenuButton(69);
  resetTouch();
}

static void setBlindSigning(bool enabled) {
  if (!bvcc_settings::setBlindSigning(enabled)) { lockDevice(true); return; }
  blindSigning = enabled;
  Serial.printf("BLIND_SIGNING=%u\n", enabled ? 1u : 0u);
  securityScreen();
}

// Blind typed data: EIP-712 data the device cannot decode (orders, listings, permissions).
// One such signature can hand over tokens without a transaction, so the same HOLD applies.
static void blindTypedConfirmScreen() {
  screen = BLIND_TYPED_CONFIRM; header();
  centerText("ENABLE BLIND TYPED DATA", 44, 2, ST77XX_ORANGE);
  centerText("dApps may then ask you to sign typed data", 70, 1, ST77XX_WHITE);
  centerText("this device cannot decode. You will see", 84, 1, ST77XX_WHITE);
  centerText("only the app, contract, network, type", 98, 1, ST77XX_WHITE);
  centerText("and data hash.", 112, 1, ST77XX_WHITE);
  centerText("One signature can give away your tokens.", 130, 1, ST77XX_ORANGE);
  centerText("It turns off by itself after one blind", 148, 1, GOLD);
  centerText("signature, when the device locks or restarts.", 162, 1, GOLD);
  drawMenuButton(73); drawMenuButton(74);
  resetTouch();
}

static void setBlindTypedData(bool enabled) {
  if (!bvcc_settings::setBlindTypedData(enabled)) { lockDevice(true); return; }
  blindTypedData = enabled;
  Serial.printf("BLIND_TYPED_DATA=%u\n", enabled ? 1u : 0u);
  securityScreen();
}

static void infoRow(int row, const char *label, const char *value, uint16_t color = ST77XX_WHITE) {
  tft.setTextSize(1);
  tft.setTextColor(MUTED); tft.setCursor(12, 62 + row * 12); tft.print(label);
  tft.setTextColor(color); tft.setCursor(96, 62 + row * 12); tft.print(value);
}

static void infoScreen() {
  if (!computeKeyHashes()) { lockDevice(true); return; }
  uint8_t wallet[20];
  char address[43], value[48], fp[65];
  bvcc_eth_wallet_address(keyHash, wallet);
  bvcc_eth_checksum(wallet, address);
  for (int i = 0; i < 32; i++) snprintf(fp + 2 * i, 3, "%02x", keyFingerprint[i]);
  screen = INFO_VIEW; header();
  centerText("DEVICE INFO", 44, 2, GOLD);
  infoRow(0, "Firmware", "v" BVCC_FIRMWARE_VERSION ", " BVCC_BOARD_NAME);
  infoRow(1, "Signature", "ML-DSA-65 (FIPS 204)");
  snprintf(value, sizeof(value), "%.32s", fp);
  infoRow(2, "Key SHA-256", value);
  infoRow(3, "", fp + 32);
  snprintf(value, sizeof(value), "%.10s...%.8s (v1.0)", address, address + 34);
  infoRow(4, "Wallet", value);
  infoRow(5, "Networks", "ETH, Arbitrum, Base, BNB, Polygon");  // + Arbitrum Sepolia, Anvil
  snprintf(value, sizeof(value), "%u dice + %u s touch + RNG", (unsigned)bvcc_entropy::DICE_ROLLS,
           (unsigned)(bvcc_entropy::TARGET_US / 1000000ULL));
  infoRow(6, "Entropy", value);
  snprintf(value, sizeof(value), "%u digits, %u tries, then erased", (unsigned)bvcc_vault::PIN_DIGITS,
           (unsigned)bvcc_vault::MAX_ATTEMPTS);
  infoRow(7, "PIN", value);
  snprintf(value, sizeof(value), "%lu min", (unsigned long)(AUTO_LOCK_MS / 60000UL));
  infoRow(8, "Auto-lock", value);
  snprintf(value, sizeof(value), "calls %s, typed data %s", blindSigning ? "ON" : "off", blindTypedData ? "ON" : "off");
  infoRow(9, "Blind sign", value);
  // The chip's protection (firmware 1.4): secure boot and flash encryption, burned in its eFuses.
  const char *security = bvcc_ota::security();
  if (bvcc_ota::sealed()) infoRow(10, "Protection", "secure boot, encrypted, sealed", SELF_GREEN);
  else if (!strcmp(security, "RELEASE")) infoRow(10, "Protection", "secure boot, encrypted", SELF_GREEN);
  else if (!strcmp(security, "DEVELOPMENT")) infoRow(10, "Protection", "secure boot, encrypted (dev)", SELF_GREEN);
  else if (!strcmp(security, "REHEARSAL")) infoRow(10, "Protection", "REHEARSAL: virtual eFuses", ST77XX_ORANGE);
  else infoRow(10, "Protection", "none: no eFuses burned", ST77XX_ORANGE);
  drawMenuButton(66);
  wipe(fp, sizeof(fp));
  resetTouch();
}

// ---------------------------------------------------------------- firmware

static void firmwareScreen() {
  clearMenu();
  if (!bvcc_ota::previous(previousVersion)) previousVersion[0] = 0;
  boardSealable = bvcc_ota::sealable();
  char line[54];
  screen = FIRMWARE_VIEW; header();
  centerText("FIRMWARE", 46, 2, GOLD);
  centerText("Running now: v" BVCC_FIRMWARE_VERSION, 72, 1, ST77XX_WHITE);
  if (previousVersion[0]) snprintf(line, sizeof(line), "Previous version: v%.17s", previousVersion);
  else snprintf(line, sizeof(line), "Previous version: none to go back to");
  centerText(line, 86, 1, MUTED);
  if (bvcc_ota::sealed()) {
    centerText("Board sealed: it only takes signed updates.", 106, 1, SELF_GREEN);
  } else if (boardSealable) {
    centerText("Board not sealed: its USB repair mode is on.", 106, 1, ST77XX_ORANGE);
    if (!previousVersion[0]) centerText("Install an update first to be able to seal it.", 120, 1, MUTED);
  } else if (!updatesSupported) {
    centerText("This build cannot install updates.", 106, 1, MUTED);
  }
  drawMenuButton(92); drawMenuButton(93); drawMenuButton(94);
  resetTouch();
}

static void goBackConfirmScreen() {
  char line[54];
  screen = GO_BACK_CONFIRM; header();
  centerText("GO BACK A VERSION", 46, 2, GOLD);
  snprintf(line, sizeof(line), "v" BVCC_FIRMWARE_VERSION "  ->  v%.17s", previousVersion);
  centerText(line, 76, 1, ST77XX_WHITE);
  centerText("Your wallet, PIN and contacts stay.", 98, 1, ST77XX_WHITE);
  centerText("If the old version does not start, this", 116, 1, MUTED);
  centerText("one comes back by itself.", 130, 1, MUTED);
  centerText("Hold BACK, then enter your PIN.", 154, 1, GOLD);
  drawMenuButton(95); drawMenuButton(96);
  resetTouch();
}

static void sealConfirmScreen() {
  screen = SEAL_CONFIRM; header();
  centerText("SEAL BOARD FOR EVER", 44, 2, ST77XX_RED);
  centerText("Turns off the USB repair mode in the chip.", 70, 1, ST77XX_WHITE);
  centerText("Nobody can load a program over USB again,", 84, 1, ST77XX_WHITE);
  centerText("not even you: only signed updates remain.", 98, 1, ST77XX_WHITE);
  centerText("THIS CANNOT BE UNDONE.", 118, 1, ST77XX_ORANGE);
  centerText("Keep your 24 words: they restore the", 136, 1, MUTED);
  centerText("wallet on any other board.", 150, 1, MUTED);
  centerText("Hold SEAL, then enter your PIN.", 166, 1, GOLD);
  drawMenuButton(95); drawMenuButton(96);
  resetTouch();
}

// The PIN was right: the previous version boots next, on trial.
static void goBackNow() {
  if (!bvcc_ota::goBack()) { resultScreen("NOT CHANGED", "The previous version cannot be used", ST77XX_RED); return; }
  char line[48];
  screen = STARTING; header();
  centerText("GOING BACK", 70, 3, GOLD);
  snprintf(line, sizeof(line), "Restarting with v%.17s", previousVersion);
  centerText(line, 120, 1, ST77XX_WHITE);
  centerText("Unlock it with your PIN to keep it.", 140, 1, MUTED);
  showNow();
  Serial.println("GO_BACK"); Serial.flush();
  wipeSession(false);
  delay(1500);
  esp_restart();
}

// The PIN was right: burn the eFuses. The board needs power for a moment only.
static void sealNow() {
  screen = STARTING; header();
  centerText("SEALING...", 80, 3, GOLD);
  centerText("Do not unplug the board.", 125, 1, ST77XX_ORANGE);
  showNow();
  Serial.println("SEALING"); Serial.flush();
  const bool ok = bvcc_ota::seal();
  Serial.printf("SEALED=%d SECURITY=%s\n", ok ? 1 : 0, bvcc_ota::security());
  if (ok) resultScreen("SEALED", "This board now takes only signed updates", GOLD);
  else resultScreen("NOT SEALED", "The chip did not accept it: try again", ST77XX_RED);
}

// ---------------------------------------------------------------- contacts

static void contactsScreen() {
  if (contactCount == 0) contactsPage = 0;
  else if (contactsPage * CONTACTS_PER_PAGE >= contactCount) contactsPage = (contactCount - 1) / CONTACTS_PER_PAGE;
  screen = CONTACTS_VIEW; header();
  char title[24];
  snprintf(title, sizeof(title), "CONTACTS %u/%u", contactCount, (unsigned)BVCC_CONTACTS_MAX);
  centerText(title, 44, 2, GOLD);
  if (contactCount == 0) {
    centerText("No contacts yet.", 80, 2, ST77XX_WHITE);
    centerText("Save them from the BVCC panel:", 112, 1, MUTED);
    centerText("Address book > Save on device.", 126, 1, MUTED);
    centerText("Each one is stored only after you check", 148, 1, MUTED);
    centerText("it here and hold SAVE.", 162, 1, MUTED);
  }
  for (int a = 80; a < 80 + (int)CONTACTS_PER_PAGE; a++) drawMenuButton(a);
  drawMenuButton(77); drawMenuButton(76); drawMenuButton(78);
  resetTouch();
}

static void contactScreen(unsigned index) {
  if (index >= contactCount) { contactsScreen(); return; }
  contactShown = index;
  char address[43];
  bvcc_eth_checksum(contacts[index].address, address);
  screen = CONTACT_VIEW; header();
  centerText("CONTACT", 44, 2, GOLD);
  centerText(contacts[index].name, 70, 2, ST77XX_WHITE);
  centerText("Address:", 98, 1, MUTED);
  centerText(address, 112, 1, ST77XX_WHITE);  // 42 characters, one line
  centerText("Reviews show this name under the address.", 136, 1, MUTED);
  centerText("Hold DELETE to remove it from this device.", 150, 1, MUTED);
  drawMenuButton(85); drawMenuButton(86);
  resetTouch();
}

static void deleteContact() {
  if (!bvcc_contacts_remove(contacts, &contactCount, contactShown)) { contactsScreen(); return; }
  if (!storeContacts()) { lockDevice(true); return; }
  Serial.println("CONTACT_DELETED");
  contactsScreen();
}

// ---------------------------------------------------------------- words

static void ownWordsScreen() {
  screen = WORDS_VIEW; header();
  char title[32];
  snprintf(title, sizeof(title), "RECOVERY WORDS %d/4", page + 1);
  centerText(title, 46, 2, GOLD);
  tft.setTextSize(1); tft.setTextColor(MUTED); tft.setCursor(12, 66); tft.print("Check your backup. Never share these words.");
  tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2);
  for (int j = 0; j < 6; j++) {
    const int i = page * 6 + j;
    tft.setCursor(20, 80 + j * 17);
    tft.printf("%02d. %s", i + 1, BIP39_WORDS[words[i]]);
  }
  drawMenuButton(56); drawMenuButton(57);
  resetTouch();
}

static void closeWords() {
  clearRecovery();  // wipes the words and the seed
  securityScreen();
}

// ---------------------------------------------------------------- erase

static void erasedScreen(const char *title, const char *detail, const char *event) {
  blindSigning = false;  // the NVS erase took the settings with it: nothing to write back
  blindTypedData = false;
  if (wipeSession(false)) { lockDevice(true); return; }
  screen = ERASED; header();
  centerText(title, 70, 2, ST77XX_RED);
  centerText(detail, 110, 1, ST77XX_WHITE);
  centerText("Restore it with your 24 recovery words.", 130, 1, MUTED);
  drawMenuButton(60);
  resetTouch(); Serial.println(event);
}

static void vaultErased(bool afterPin) {
  erasedScreen("VAULT ERASED", afterPin ? "5 wrong PINs: the key was deleted." : "No PIN attempts left: key deleted.",
               "VAULT_ERASED");
}

static void eraseAccount() {
  screen = STARTING; header(); centerText("ERASING...", 95, 2, ST77XX_RED);
  if (!bvcc_vault::erase()) { lockDevice(true); return; }
  erasedScreen("ACCOUNT ERASED", "The key and the PIN were deleted.", "ACCOUNT_ERASED");
}

static void eraseConfirmScreen() {
  screen = ERASE_CONFIRM; header();
  centerText("ERASE ACCOUNT", 46, 2, ST77XX_RED);
  centerText("Deletes the key and the PIN from this device.", 78, 1, ST77XX_WHITE);
  centerText("Funds stay on-chain. Only your 24 recovery", 98, 1, MUTED);
  centerText("words can restore this wallet afterwards.", 112, 1, MUTED);
  centerText("Hold ERASE, then enter your PIN.", 140, 1, GOLD);
  drawMenuButton(58); drawMenuButton(59);
  resetTouch();
}

// ---------------------------------------------------------------- PIN check

static const char *pinCheckTitle() {
  switch (menuPurpose) {
    case PURPOSE_ERASE: return "PIN TO ERASE";
    case PURPOSE_UPDATE: return "PIN TO INSTALL";
    case PURPOSE_GO_BACK: return "PIN TO GO BACK";
    case PURPOSE_SEAL: return "PIN TO SEAL";
    default: return "PIN FOR WORDS";
  }
}

static void startPinCheck(MenuPurpose purpose) {
  clearPin(); menuPurpose = purpose; screen = PIN_CHECK; pinScreen();
  Serial.println("PIN_CHECK");
}

static void cancelPinCheck() {
  clearPin();
  if (menuPurpose == PURPOSE_UPDATE) { menuPurpose = PURPOSE_NONE; cancelUpdateInstall(); return; }
  if (menuPurpose == PURPOSE_GO_BACK || menuPurpose == PURPOSE_SEAL) { firmwareScreen(); return; }
  securityScreen();
}

// The vault decrypts the seed again: a wrong PIN counts as a failed attempt, and the
// fifth one erases the vault, as at unlock.
static void menuPinSubmitted() {
  const MenuPurpose purpose = menuPurpose;
  screen = STARTING; header(); centerText("CHECKING PIN...", 95, 2, GOLD);
  const int64_t start = esp_timer_get_time();
  const bvcc_vault::Result r = bvcc_vault::unlock(pinEntry, seed, attemptsLeft);
  clearPin();
  Serial.printf("UNLOCK_MS=%.0f\n", (esp_timer_get_time() - start) / 1000.0);
  if (r == bvcc_vault::OK) {
    if (purpose == PURPOSE_WORDS) {
      const bool ok = encodeWords(seed, words);
      wipe(seed, sizeof(seed));
      if (!ok) { lockDevice(true); return; }
      clearMenu(); page = 0; ownWordsScreen(); Serial.println("WORDS_SHOWN");
    } else if (purpose == PURPOSE_UPDATE) {
      wipe(seed, sizeof(seed));
      menuPurpose = PURPOSE_NONE;
      installUpdate();
    } else if (purpose == PURPOSE_GO_BACK || purpose == PURPOSE_SEAL) {
      wipe(seed, sizeof(seed));
      menuPurpose = PURPOSE_NONE;
      if (purpose == PURPOSE_SEAL) sealNow(); else goBackNow();
    } else if (purpose == PURPOSE_ERASE) {
      wipe(seed, sizeof(seed));
      eraseAccount();
    } else {
      wipe(seed, sizeof(seed));
      lockDevice(true);
    }
  } else if (r == bvcc_vault::INVALID_PIN) {
    menuPurpose = purpose; screen = PIN_CHECK;
    char msg[40];
    snprintf(msg, sizeof(msg), "Incorrect PIN - %u left", (unsigned)attemptsLeft);
    pinScreen(msg); Serial.printf("PIN_FAILED ATTEMPTS_LEFT=%u\n", (unsigned)attemptsLeft);
  } else if (r == bvcc_vault::ERASED) {
    vaultErased(true);
  } else {
    lockDevice(true);
  }
}

static void menuAction(int a) {
  switch (screen) {
    case UPDATE_RECEIVING:
      if (a == 90) cancelUpdateTransfer();
      break;
    case READY:
      if (a == 50) addressScreen();
      else if (a == 61) settingsScreen();
      break;
    case ADDRESS_VIEW:
      if (a == 55) readyScreen();
      break;
    case SETTINGS_VIEW:
      if (a == 62) infoScreen();
      else if (a == 91) firmwareScreen();
      else if (a == 63) securityScreen();
      else if (a == 75) { contactsPage = 0; contactsScreen(); }
      else if (a == 64) readyScreen();
      break;
    case CONTACTS_VIEW:
      if (a >= 80 && a < 80 + (int)CONTACTS_PER_PAGE) contactScreen(contactsPage * CONTACTS_PER_PAGE + (unsigned)(a - 80));
      else if (a == 77 && contactsPage > 0) { contactsPage--; contactsScreen(); }
      else if (a == 78 && (contactsPage + 1) * CONTACTS_PER_PAGE < contactCount) { contactsPage++; contactsScreen(); }
      else if (a == 76) settingsScreen();
      break;
    case CONTACT_VIEW:
      if (a == 85) contactsScreen();
      else if (a == 86) deleteContact();
      break;
    case INFO_VIEW:
      if (a == 66) settingsScreen();
      break;
    case FIRMWARE_VIEW:
      if (a == 92 && previousVersion[0]) goBackConfirmScreen();
      else if (a == 93 && previousVersion[0] && boardSealable) sealConfirmScreen();
      else if (a == 94) settingsScreen();
      break;
    case GO_BACK_CONFIRM:
      if (a == 95) firmwareScreen();
      else if (a == 96) startPinCheck(PURPOSE_GO_BACK);
      break;
    case SEAL_CONFIRM:
      if (a == 95) firmwareScreen();
      else if (a == 96) startPinCheck(PURPOSE_SEAL);
      break;
    case SECURITY_VIEW:
      if (a == 51) startPinCheck(PURPOSE_WORDS);
      else if (a == 52) eraseConfirmScreen();
      else if (a == 67) { if (blindSigning) setBlindSigning(false); else blindConfirmScreen(); }
      else if (a == 72) { if (blindTypedData) setBlindTypedData(false); else blindTypedConfirmScreen(); }
      else if (a == 65) settingsScreen();
      break;
    case BLIND_CONFIRM:
      if (a == 68) securityScreen();
      else if (a == 69) setBlindSigning(true);
      break;
    case BLIND_TYPED_CONFIRM:
      if (a == 73) securityScreen();
      else if (a == 74) setBlindTypedData(true);
      break;
    case WORDS_VIEW:
      if (a == 56) { if (page == 0) closeWords(); else { page--; ownWordsScreen(); } }
      else if (a == 57) { if (page == 3) closeWords(); else { page++; ownWordsScreen(); } }
      break;
    case ERASE_CONFIRM:
      if (a == 58) securityScreen();
      else if (a == 59) startPinCheck(PURPOSE_ERASE);
      break;
    case ERASED:
      if (a == 60) welcome();
      break;
    default:
      break;
  }
}
