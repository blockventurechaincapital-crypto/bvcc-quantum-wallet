#pragma once
// On-chain requests: wallet binding (BIND), ERC-4337 UserOperations (UOP) and ERC-1271
// signatures for dApps: personal_sign messages (MSG) and permits (TYPED).
// The device rebuilds every signed digest from the fields it shows, derives the wallet
// address from its own key and signs with the FIPS 204 context "BVCC-QW-v1".
// UOP: batches of up to four calls (ETH sends, ERC-20 transfer/approve, Uniswap
// exactInputSingle) plus, with blind signing on, undecoded calls; callData up to 8 KB.
// The account logic and factory must be the pinned 1.0 pair. Unknown logic or calls are refused.
// Contacts (CONTACTS, CONTACT_ADD): the address book, read from and written to NVS through
// bvcc_book (encrypted under a key derived from the unlocked private key). The vault and its
// attempt counter are never touched here.
// BLIND SIGNING and BLIND TYPED DATA turn themselves off after one signature that needed them,
// when the device locks and at boot.
#include "src/bvcc_eth.h"
#include "src/bvcc_logos.h"
#include "src/bvcc_book.h"
static_assert(BVCC_LOGO_COUNT == BVCC_ICON_COUNT - 1, "one logo per BVCC_ICON_* value");

static uint8_t keyHash[32];         // keccak256(public key): CREATE2 salt of the wallet
static uint8_t keyFingerprint[32];  // SHA-256(public key): fingerprint shown at unlock
static uint8_t bindWallet[20], bindFactory[20], bindImplementation[20];
// The request being reviewed (UOP, MSG or TYPED). A message review points into it, so it
// is kept until the request ends and wiped by clearOnchain().
static uint8_t requestBytes[BVCC_UOP_MAX_BYTES];
static bvcc_uop_review uop;
static bvcc_msg_review msgReview;
static bvcc_typed_review typedReview;
static bool blindSigning = false;   // off at boot; Settings > Security turns it on
static bool blindTypedData = false; // off at boot; Settings > Security turns it on
// The address book: loaded at unlock, wiped at lock. Reviews show "Contact: <name>" under a
// saved address (bvcc_eth_set_contacts). The computer may read it and propose a contact; only
// HOLD SAVE on the device stores one, and only the device deletes one.
static bvcc_contact contacts[BVCC_CONTACTS_MAX];
static unsigned contactCount = 0;
static bvcc_contact contactDraft;                        // the CONTACT_ADD under review
static char contactReplaces[BVCC_CONTACT_NAME_MAX + 1];  // its address's current name, or ""
static bvcc_contact contactBatch[BVCC_CONTACTS_MAX];     // the CONTACTS_ADD under review
static char batchReplaces[BVCC_CONTACTS_MAX][BVCC_CONTACT_NAME_MAX + 1];
static unsigned batchCount = 0;

static void clearOnchain() {
  wipe(&contactDraft, sizeof(contactDraft)); wipe(contactReplaces, sizeof(contactReplaces));
  wipe(contactBatch, sizeof(contactBatch)); wipe(batchReplaces, sizeof(batchReplaces)); batchCount = 0;
  wipe(pendingDigest, sizeof(pendingDigest)); wipe(&uop, sizeof(uop)); wipe(requestBytes, sizeof(requestBytes));
  wipe(&msgReview, sizeof(msgReview)); wipe(&typedReview, sizeof(typedReview));
  wipe(bindWallet, sizeof(bindWallet)); wipe(bindFactory, sizeof(bindFactory));
  wipe(bindImplementation, sizeof(bindImplementation));
  pendingKind = REQ_NONE; reviewPage = 0; reviewPages = 1;
}

static void clearContacts() {
  bvcc_eth_set_contacts(NULL, 0);
  wipe(contacts, sizeof(contacts)); contactCount = 0;
}

// At unlock: the list stays empty if none is saved or if the record does not decrypt (a later save
// replaces it).
static void loadContacts() {
  const bvcc_book::Result r = bvcc_book::load(privateKey, sizeof(privateKey), contacts, contactCount);
  bvcc_eth_set_contacts(contacts, contactCount);
  if (r == bvcc_book::INVALID) Serial.println("CONTACTS_INVALID");
  else if (r == bvcc_book::ERROR_STATE) Serial.println("CONTACTS_ERROR");
  else Serial.printf("CONTACTS=%u\n", contactCount);
}

// Writes the list; on failure the previous one comes back from NVS. Returns whether it was written.
static bool storeContacts() {
  const bool ok = bvcc_book::save(privateKey, sizeof(privateKey), contacts, contactCount);
  if (!ok) loadContacts();
  bvcc_eth_set_contacts(contacts, contactCount);
  return ok;
}

static bool blindActive() { return blindSigning || blindTypedData; }

// Turns BLIND SIGNING (`calls`) and BLIND TYPED DATA (`typed`) off. The RAM flag goes off even if
// NVS cannot be written: the device reads both as off at boot anyway.
static void blindOff(bool calls, bool typed) {
  if (calls && blindSigning) {
    blindSigning = false;
    Serial.println(bvcc_settings::setBlindSigning(false) ? "BLIND_SIGNING=0" : "BLIND_SIGNING=0 SETTINGS_ERROR");
  }
  if (typed && blindTypedData) {
    blindTypedData = false;
    Serial.println(bvcc_settings::setBlindTypedData(false) ? "BLIND_TYPED_DATA=0" : "BLIND_TYPED_DATA=0 SETTINGS_ERROR");
  }
}

static bool computeKeyHashes() {
  bvcc_keccak256(publicKey, sizeof(publicKey), keyHash);
  return sha256(publicKey, sizeof(publicKey), keyFingerprint);
}

static bool decodeLowerHex(const char *hex, size_t hexLen, uint8_t *out) {
  if (hexLen % 2) return false;
  for (size_t i = 0; i < hexLen; i++) {
    const char c = hex[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  for (size_t i = 0; i < hexLen / 2; i++) {
    const char hi = hex[2 * i], lo = hex[2 * i + 1];
    out[i] = (uint8_t)(((hi <= '9' ? hi - '0' : hi - 'a' + 10) << 4) | (lo <= '9' ? lo - '0' : lo - 'a' + 10));
  }
  return true;
}

static bool readyForRequest(const char *id) {
  if (keyReady && screen == READY) return true;
  if (screen == FAILED) replyLine(id, "ERROR CRYPTO");
  else replyLine(id, keyReady ? "ERROR BUSY" : "ERROR LOCKED");
  return false;
}

// ---------------------------------------------------------------- drawing
// Every row comes from src/bvcc_eth.c, which the host tests check character for
// character against eth.js, so the console and the dashboard preview exactly what the
// device shows.

static void reviewText(int x, int y, const char *text, uint16_t color) {
  tft.setTextSize(1); tft.setTextColor(color); tft.setCursor(x, y); tft.print(text);
}

// One row (bvcc_row.tone): warnings all orange; the dApp's own text all white; a label row (ending
// in ':') grey; otherwise the label, up to the first ": ", grey and the value white, or light blue for
// a contact, or green for what reaches this wallet. The tone comes from bvcc_eth.c, never from the text.
static void drawRow(int y, const bvcc_row &r) {
  const size_t len = strlen(r.text);
  if (r.warn) { reviewText(20, y, r.text, ST77XX_ORANGE); return; }
  if (r.tone == BVCC_TONE_TEXT) { reviewText(20, y, r.text, ST77XX_WHITE); return; }
  if (len && r.text[len - 1] == ':') { reviewText(20, y, r.text, LABEL); return; }
  const uint16_t value = r.tone == BVCC_TONE_CONTACT ? CONTACT_BLUE : r.tone == BVCC_TONE_SELF ? SELF_GREEN : ST77XX_WHITE;
  const char *sep = strstr(r.text, ": ");
  if (!sep) { reviewText(20, y, r.text, value); return; }
  char label[BVCC_ROW_CHARS + 1];
  const size_t n = (size_t)(sep - r.text) + 1;  // with the ':'
  memcpy(label, r.text, n); label[n] = '\0';
  reviewText(20, y, label, LABEL);
  reviewText(20 + 6 * (int)(n + 1), y, sep + 2, value);
}

// Logos (22 x 22) sit at the right of the card over their row and the next; bvcc_eth.c keeps them
// only where they cover no text (fit_icons), and only rows of the card's first ten slots carry them.
static void drawRows(const bvcc_row *rows, unsigned count) {
  for (unsigned i = 0; i < count; i++) drawRow(64 + (int)i * 10, rows[i]);
  for (unsigned i = 0; i < count && i + 2 <= BVCC_SCREEN_ROWS; i++) {
    const unsigned n = rows[i].icons[1] ? 2 : rows[i].icons[0] ? 1 : 0;
    for (unsigned k = 0; k < n; k++) {
      const unsigned icon = rows[i].icons[k];
      if (icon == BVCC_ICON_NONE || icon >= BVCC_ICON_COUNT) continue;
      const int x = 284 - (int)(n - 1 - k) * (BVCC_ICON_PIXELS + 2);
      tft.drawRGBBitmap(x, 62 + (int)i * 10, BVCC_LOGOS[icon - 1], BVCC_ICON_PIXELS, BVCC_ICON_PIXELS);
    }
  }
}

static void drawBindReview() {
  bvcc_row rows[BVCC_SCREEN_ROWS];
  const unsigned count = bvcc_eth_binding_rows(bindWallet, bindFactory, bindImplementation, keyFingerprint, rows,
                                               BVCC_SCREEN_ROWS);
  centerText("CREATE WALLET", 42, 2, GOLD);
  tft.fillRoundRect(12, 60, 296, 118, 6, CARD);
  drawRows(rows, count);
}

// CONTACT_ADD: the name and the full address the user checks before HOLD SAVE.
static void drawContactReview() {
  bvcc_row rows[BVCC_SCREEN_ROWS];
  const unsigned count = bvcc_eth_contact_rows(contactDraft.address, contactDraft.name,
                                               contactReplaces[0] ? contactReplaces : NULL, rows, BVCC_SCREEN_ROWS);
  centerText(count ? "SAVE CONTACT" : "DISPLAY ERROR", 42, 2, count ? GOLD : ST77XX_RED);
  tft.fillRoundRect(12, 60, 296, 118, 6, CARD);
  drawRows(rows, count);
}

// The current page of a UOP, MSG or TYPED review.
static void drawPagedReview() {
  char title[24];
  bvcc_row rows[BVCC_SCREEN_ROWS];
  unsigned count = 0, screens = 0;
  if (pendingKind == REQ_UOP) screens = bvcc_eth_screen(&uop, reviewPage, title, rows, &count);
  else if (pendingKind == REQ_MSG) screens = bvcc_eth_msg_screen(&msgReview, reviewPage, title, rows, &count);
  else if (pendingKind == REQ_TYPED) screens = bvcc_eth_typed_screen(&typedReview, reviewPage, title, rows, &count);
  else if (pendingKind == REQ_CONTACTS) {
    const bvcc_contact_batch batch = {contactBatch, batchReplaces, batchCount};
    screens = bvcc_eth_contacts_screen(&batch, reviewPage, title, rows, &count);
  }
  centerText(screens && count ? title : "DISPLAY ERROR", 42, 2, screens && count ? GOLD : ST77XX_RED);
  tft.fillRoundRect(12, 60, 296, 118, 6, CARD);
  drawRows(rows, count);
}

// ---------------------------------------------------------------- requests

static const char *uopError(bvcc_uop_status status) {
  switch (status) {
    case BVCC_UOP_CHAIN: return "ERROR UNSUPPORTED_CHAIN";
    case BVCC_UOP_ENTRY_POINT: return "ERROR UNSUPPORTED_ENTRY_POINT";
    case BVCC_UOP_CALL: return "ERROR UNSUPPORTED_CALL";
    case BVCC_UOP_GAS: return "ERROR UNSUPPORTED_GAS";
    case BVCC_UOP_NONCE: return "ERROR UNSUPPORTED_NONCE";
    case BVCC_UOP_EXPIRY: return "ERROR INVALID_EXPIRY";
    case BVCC_UOP_IMPLEMENTATION: return "ERROR UNSUPPORTED_ACCOUNT";
    case BVCC_UOP_TYPED: return "ERROR UNSUPPORTED_TYPED_DATA";
    case BVCC_UOP_BLIND_TYPED: return "ERROR BLIND_TYPED_DATA_OFF";
    default: return "ERROR REQUEST_FORMAT";
  }
}

// BVCC/1 <id> BIND <factory: 40 hex> <implementation: 40 hex>
static void handleBind(const char *id, const char *args) {
  if (!readyForRequest(id)) return;
  if (strlen(args) != 81 || args[40] != ' ' || !decodeLowerHex(args, 40, bindFactory) ||
      !decodeLowerHex(args + 41, 40, bindImplementation)) {
    clearOnchain(); replyLine(id, "ERROR REQUEST_FORMAT"); return;
  }
  if (!computeKeyHashes()) { lockDevice(true); return; }
  bvcc_eth_clone_address(bindFactory, bindImplementation, keyHash, bindWallet);
  bvcc_row rows[BVCC_SCREEN_ROWS];
  if (!bvcc_eth_binding_rows(bindWallet, bindFactory, bindImplementation, keyFingerprint, rows, BVCC_SCREEN_ROWS)) {
    clearOnchain(); replyLine(id, "ERROR UNSUPPORTED_ACCOUNT"); return;  // account logic not pinned
  }
  bvcc_eth_binding_digest(bindWallet, keyHash, pendingDigest);
  pendingKind = REQ_BIND; reviewPages = 1;
  memcpy(pendingId, id, REQUEST_ID_HEX + 1);
  requestScreen();
}

// Decodes the hex of a UOP, MSG or TYPED request into requestBytes. Returns its length or 0.
static size_t decodeRequest(const char *id, const char *hex, size_t minBytes, size_t maxBytes) {
  const size_t hexLen = strlen(hex);
  if (hexLen < 2 * minBytes || hexLen > 2 * maxBytes || !decodeLowerHex(hex, hexLen, requestBytes)) {
    clearOnchain(); replyLine(id, "ERROR REQUEST_FORMAT"); return 0;
  }
  return hexLen / 2;
}

// Shows a reviewed UOP, MSG or TYPED request: 2 to 16 screens, the last one signs.
static void startPagedRequest(const char *id, RequestKind kind, const uint8_t digest[32]) {
  char title[24];
  bvcc_row rows[BVCC_SCREEN_ROWS];
  unsigned count = 0, screens = 0;
  if (kind == REQ_UOP) screens = bvcc_eth_screen(&uop, 0xffffffffu, title, rows, &count);
  else if (kind == REQ_MSG) screens = bvcc_eth_msg_screen(&msgReview, 0xffffffffu, title, rows, &count);
  else screens = bvcc_eth_typed_screen(&typedReview, 0xffffffffu, title, rows, &count);
  if (screens < 2 || screens > 16) {
    clearOnchain(); replyLine(id, kind == REQ_UOP ? "ERROR UNSUPPORTED_CALL" : "ERROR REQUEST_FORMAT"); return;
  }
  memcpy(pendingDigest, digest, sizeof(pendingDigest));
  pendingKind = kind; reviewPages = (uint8_t)screens;
  memcpy(pendingId, id, REQUEST_ID_HEX + 1);
  requestScreen();
}

// BVCC/1 <id> UOP <BVCC-UOP-v1 request as lowercase hex>
static void handleUop(const char *id, const char *hex) {
  if (!readyForRequest(id)) return;
  const size_t n = decodeRequest(id, hex, BVCC_UOP_HEADER_BYTES, BVCC_UOP_MAX_BYTES);
  if (!n) return;
  if (!computeKeyHashes()) { lockDevice(true); return; }
  const bvcc_uop_status status = bvcc_eth_review_uop(requestBytes, n, keyHash, blindSigning ? 1 : 0, &uop);
  wipe(requestBytes, sizeof(requestBytes));
  if (status != BVCC_UOP_OK) { clearOnchain(); replyLine(id, uopError(status)); return; }
  startPagedRequest(id, REQ_UOP, uop.digest);
}

// BVCC/1 <id> MSG <BVCC-MSG-v1 request as lowercase hex>   (personal_sign, ERC-7739)
static void handleMsg(const char *id, const char *hex) {
  if (!readyForRequest(id)) return;
  const size_t n = decodeRequest(id, hex, BVCC_MSG_HEADER_BYTES + 1, BVCC_MSG_HEADER_BYTES + BVCC_MSG_MAX_BYTES);
  if (!n) return;
  if (!computeKeyHashes()) { lockDevice(true); return; }
  const bvcc_uop_status status = bvcc_eth_review_msg(requestBytes, n, keyHash, &msgReview);
  if (status != BVCC_UOP_OK) { clearOnchain(); replyLine(id, uopError(status)); return; }
  startPagedRequest(id, REQ_MSG, msgReview.digest);  // the review points into requestBytes
}

// BVCC/1 <id> TYPED <BVCC-TYPED-v1 request as lowercase hex>   (permits, ERC-7739)
static void handleTyped(const char *id, const char *hex) {
  if (!readyForRequest(id)) return;
  const size_t n = decodeRequest(id, hex, 49, BVCC_TYPED_MAX_BYTES);
  if (!n) return;
  if (!computeKeyHashes()) { lockDevice(true); return; }
  const bvcc_uop_status status = bvcc_eth_review_typed(requestBytes, n, keyHash, blindTypedData, &typedReview);
  wipe(requestBytes, sizeof(requestBytes));
  if (status != BVCC_UOP_OK) { clearOnchain(); replyLine(id, uopError(status)); return; }
  startPagedRequest(id, REQ_TYPED, typedReview.digest);
}

// BVCC/1 <id> CONTACTS  ->  CONTACTS <count>[ <address: 40 hex><name: hex of its ASCII>]...
// Needs an unlocked device (the list is encrypted under its key).
static void handleContacts(const char *id) {
  if (!keyReady) { replyLine(id, screen == FAILED ? "ERROR CRYPTO" : "ERROR LOCKED"); return; }
  beginTaggedReply(id, "CONTACTS ");
  Serial.print(contactCount);
  for (unsigned i = 0; i < contactCount; i++) {
    Serial.print(' ');
    writeHex(contacts[i].address, 20);
    writeHex((const uint8_t *)contacts[i].name, strlen(contacts[i].name));
  }
  Serial.println();
}

// BVCC/1 <id> CONTACT_ADD <address: 40 hex> <name: hex of 1 to 20 ASCII characters>
// Shows SAVE CONTACT; HOLD SAVE stores it: CONTACT_SAVED <address: 40 hex>. A saved address keeps
// its place and gets the new name. Refused: the device's own wallet (CONTACT_SELF), a name another
// address has (CONTACT_NAME_TAKEN), an invalid name (CONTACT_NAME), a 33rd contact (CONTACTS_FULL).
static void handleContactAdd(const char *id, const char *args) {
  if (!readyForRequest(id)) return;
  const char *space = strchr(args, ' ');
  const size_t nameHex = space ? strlen(space + 1) : 0;
  char name[BVCC_CONTACT_NAME_MAX + 1] = {0};
  if (!space || space - args != 40 || nameHex == 0 || nameHex > 2 * BVCC_CONTACT_NAME_MAX ||
      !decodeLowerHex(args, 40, contactDraft.address) || !decodeLowerHex(space + 1, nameHex, (uint8_t *)name) ||
      strlen(name) != nameHex / 2) {
    clearOnchain(); replyLine(id, "ERROR REQUEST_FORMAT"); return;
  }
  if (!computeKeyHashes()) { lockDevice(true); return; }
  uint8_t wallet[20];
  bvcc_eth_wallet_address(keyHash, wallet);
  if (memcmp(wallet, contactDraft.address, 20) == 0) { clearOnchain(); replyLine(id, "ERROR CONTACT_SELF"); return; }
  const bvcc_contact_result r = bvcc_contacts_check(contacts, contactCount, contactDraft.address, name);
  if (r < 0) {
    clearOnchain();
    replyLine(id, r == BVCC_CONTACT_FULL ? "ERROR CONTACTS_FULL" : r == BVCC_CONTACT_NAME_TAKEN ? "ERROR CONTACT_NAME_TAKEN"
                  : r == BVCC_CONTACT_BAD_NAME ? "ERROR CONTACT_NAME" : "ERROR REQUEST_FORMAT");
    return;
  }
  memcpy(contactDraft.name, name, sizeof(contactDraft.name));
  const bvcc_contact *old = bvcc_contacts_find(contacts, contactCount, contactDraft.address);
  if (old && strcmp(old->name, name) != 0) memcpy(contactReplaces, old->name, sizeof(contactReplaces));
  pendingKind = REQ_CONTACT; reviewPages = 1;
  memcpy(pendingId, id, REQUEST_ID_HEX + 1);
  requestScreen();
}

static bool hexByte(const char *p, uint8_t &out) { return decodeLowerHex(p, 2, &out); }

// BVCC/1 <id> CONTACTS_ADD <count 1-32>[ <address: 40 hex><name: hex of 1 to 20 ASCII characters>]...
// Several contacts in one review (SAVE CONTACTS, three a screen) and one HOLD SAVE: CONTACTS_SAVED <count>.
// The same rules as CONTACT_ADD for each, and no address or name twice in one request.
static void handleContactsAdd(const char *id, const char *args) {
  if (!readyForRequest(id)) return;
  clearOnchain();
  char *end = nullptr;
  const unsigned long n = strtoul(args, &end, 10);
  if (end == args || n < 1 || n > BVCC_CONTACTS_MAX) { replyLine(id, "ERROR REQUEST_FORMAT"); return; }
  if (!computeKeyHashes()) { lockDevice(true); return; }
  uint8_t wallet[20];
  bvcc_eth_wallet_address(keyHash, wallet);
  static bvcc_contact trial[BVCC_CONTACTS_MAX];  // the list as it would be after the save
  unsigned trialCount = contactCount;
  memcpy(trial, contacts, sizeof(trial));
  const char *p = end;
  const char *error = nullptr;
  for (unsigned i = 0; i < n && !error; i++) {
    if (*p != ' ') { error = "ERROR REQUEST_FORMAT"; break; }
    p++;
    size_t len = 0;
    while (p[len] && p[len] != ' ') len++;
    bvcc_contact &k = contactBatch[i];
    const size_t nameHex = len - 40;
    if (len < 42 || len > 80 || len % 2 || !decodeLowerHex(p, 40, k.address)) { error = "ERROR REQUEST_FORMAT"; break; }
    for (size_t j = 0; j < nameHex / 2 && !error; j++) {
      uint8_t c;
      if (!hexByte(p + 40 + 2 * j, c) || c == 0) error = "ERROR REQUEST_FORMAT"; else k.name[j] = (char)c;
    }
    if (error) break;
    p += len;
    if (memcmp(k.address, wallet, 20) == 0) { error = "ERROR CONTACT_SELF"; break; }
    if (bvcc_contacts_find(contactBatch, i, k.address) || bvcc_contacts_find_name(contactBatch, i, k.name) >= 0) {
      error = "ERROR REQUEST_FORMAT"; break;  // twice in one request
    }
    const bvcc_contact *old = bvcc_contacts_find(contacts, contactCount, k.address);
    if (old && strcmp(old->name, k.name) != 0) memcpy(batchReplaces[i], old->name, sizeof(batchReplaces[i]));
    const bvcc_contact_result r = bvcc_contacts_put(trial, &trialCount, k.address, k.name);
    if (r < 0) error = r == BVCC_CONTACT_FULL ? "ERROR CONTACTS_FULL" : r == BVCC_CONTACT_NAME_TAKEN ? "ERROR CONTACT_NAME_TAKEN"
                     : r == BVCC_CONTACT_BAD_NAME ? "ERROR CONTACT_NAME" : "ERROR REQUEST_FORMAT";
  }
  wipe(trial, sizeof(trial));
  if (!error && *p != '\0') error = "ERROR REQUEST_FORMAT";
  batchCount = (unsigned)n;
  char title[24];
  bvcc_row rows[BVCC_SCREEN_ROWS];
  unsigned count = 0;
  const bvcc_contact_batch batch = {contactBatch, batchReplaces, batchCount};
  const unsigned screens = error ? 0 : bvcc_eth_contacts_screen(&batch, 0xffffffffu, title, rows, &count);
  if (error || screens < 2 || screens > 16) { clearOnchain(); replyLine(id, error ? error : "ERROR REQUEST_FORMAT"); return; }
  pendingKind = REQ_CONTACTS; reviewPages = (uint8_t)screens;
  memcpy(pendingId, id, REQUEST_ID_HEX + 1);
  requestScreen();
}

// HOLD SAVE on the last SAVE CONTACTS screen.
static void approveContacts() {
  static bvcc_contact previous[BVCC_CONTACTS_MAX];
  const unsigned previousCount = contactCount, saved = batchCount;
  memcpy(previous, contacts, sizeof(previous));
  bool ok = true;
  for (unsigned i = 0; i < batchCount && ok; i++) ok = bvcc_contacts_put(contacts, &contactCount, contactBatch[i].address, contactBatch[i].name) >= 0;
  if (!ok) { memcpy(contacts, previous, sizeof(contacts)); contactCount = previousCount; bvcc_eth_set_contacts(contacts, contactCount); }
  wipe(previous, sizeof(previous));
  if (!ok || !storeContacts()) {
    replyLine(pendingId, "ERROR CONTACTS_STORAGE");
    resultScreen("NOT SAVED", "The contact list could not be written", ST77XX_RED);
    return;
  }
  beginTaggedReply(pendingId, "CONTACTS_SAVED ");
  Serial.println(saved);
  resultScreen("SAVED", saved == 1 ? "1 contact stored on this device" : "Contacts stored on this device", GOLD);
}

// HOLD SAVE on SAVE CONTACT.
static void approveContact() {
  if (bvcc_contacts_put(contacts, &contactCount, contactDraft.address, contactDraft.name) < 0 || !storeContacts()) {
    replyLine(pendingId, "ERROR CONTACTS_STORAGE");
    resultScreen("NOT SAVED", "The contact list could not be written", ST77XX_RED);
    return;
  }
  beginTaggedReply(pendingId, "CONTACT_SAVED ");
  writeHex(contactDraft.address, 20);
  Serial.println();
  resultScreen("SAVED", "Contact stored on this device", GOLD);
}

// Signs the reviewed digest. Replies:
//   BOUND <wallet: 40 hex> <publicKeyHash: 64 hex> <signature: 6618 hex>
//   SIGNED_UOP <sender: 40 hex> <userOpHash: 64 hex> <signature: 6618 hex>
//   SIGNED_MSG <wallet: 40 hex> <digest: 64 hex> <signature: 6618 hex>
//   SIGNED_TYPED <wallet: 40 hex> <digest: 64 hex> <signature: 6618 hex>
static void approveOnchain() {
  screen = STARTING; header(); centerText("SIGNING...", 100, 2, GOLD);
  const int status = bvcc_sign(signature, pendingDigest, sizeof(pendingDigest), BVCC_QW_CONTEXT,
                               BVCC_QW_CONTEXT_BYTES, privateKey);
  if (status != 0 || bvcc_verify(signature, pendingDigest, sizeof(pendingDigest), BVCC_QW_CONTEXT,
                                 BVCC_QW_CONTEXT_BYTES, publicKey) != 0) {
    lockDevice(true);
    return;
  }
  // A signature that needed BLIND SIGNING or BLIND TYPED DATA turns it off again.
  bool blindCall = false;
  if (pendingKind == REQ_UOP) for (unsigned i = 0; i < uop.call_count; i++) blindCall = blindCall || uop.calls[i].kind == BVCC_CALL_BLIND;
  const bool blindTyped = pendingKind == REQ_TYPED && typedReview.kind == BVCC_TYPED_BLIND;
  const char *event = "BOUND ";
  const uint8_t *who = bindWallet, *what = keyHash;
  if (pendingKind == REQ_UOP) { event = "SIGNED_UOP "; who = uop.sender; what = uop.user_op_hash; }
  else if (pendingKind == REQ_MSG) { event = "SIGNED_MSG "; who = msgReview.wallet; what = msgReview.digest; }
  else if (pendingKind == REQ_TYPED) { event = "SIGNED_TYPED "; who = typedReview.wallet; what = typedReview.digest; }
  beginTaggedReply(pendingId, event);
  writeHex(who, 20);
  Serial.print(' ');
  writeHex(what, 32);
  Serial.print(' ');
  writeHex(signature, sizeof(signature));
  Serial.println();
  const bool bound = pendingKind == REQ_BIND;
  blindOff(blindCall, blindTyped);
  resultScreen(bound ? "BOUND" : "SIGNED", blindCall ? "Sent via USB. BLIND SIGNING is off again."
                                           : blindTyped ? "Sent via USB. BLIND TYPED DATA is off again."
                                                        : "Signature sent via USB", GOLD);
}
