#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>  // also the ST77XX_* colours on the S3
#include "src/bvcc_board.h"
#if BVCC_BOARD_S3_35 && ARDUINO_USB_MODE != 0
// The S3's hardware USB serial (USB Serial/JTAG) resets the chip on the DTR/RTS changes a
// browser makes when it opens the port, which would lock the wallet on every connection.
#error "Build the ESP32-S3 with Tools > USB Mode: USB-OTG (TinyUSB) and USB CDC On Boot: Enabled."
#endif
#if BVCC_BOARD_CYD
#include <XPT2046_Touchscreen.h>
#include "src/bvcc_cyd_display.h"
#else
#include "src/bvcc_s3_display.h"
#endif
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "src/bvcc_brand.h"
#include "src/bvcc_entropy.h"
#include "src/bvcc_touch_buttons.h"
#include "src/bvcc_eth.h"
#include "src/qrcodegen/qrcodegen.h"
#include "src/bvcc_settings.h"
#include "src/bvcc_update.h"
#include "src/bvcc_ota.h"

#define BVCC_FIRMWARE_VERSION "1.4.8"  // 1.4.8: same code as 1.4.7; 1.4.7: go back a version, seal a secured board, secure build for the 2.8in board; 1.4.6: the first update of a secured board (same code as 1.4.5); 1.4.5: names the three release signing keys; 1.4.4: the secure build (secure boot, flash and NVS encryption) and its protection state in INFO; 1.4.1-1.4.3 were unpublished test builds; 1.4.0: signed firmware updates over USB, kept only once the PIN opens the vault; 1.3.6: the S3 lettering and the rain on the 2.8in board; 1.3.5: smooth logos, S3 lock screen rain; 1.3.4: coloured review rows, lookalike warning, several contacts at once, BLIND tag; 1.3.3: contacts, blind settings turn themselves off; 1.3.2: BLIND TYPED DATA; 1.3.1: reads Aave V3; 1.3: reads Uniswap v4/v3 positions and Permit2 PermitBatch; 1.2: ESP32-S3 3.5in board; same 1.0 accounts
// Audit mode: after showing the recovery words, the user may discard the new identity and
// have the device reveal its entropy inputs over USB, to check the commitment and the mix.
// Off in release builds (build with -DBVCC_AUDIT_MODE=1 to audit).
#ifndef BVCC_AUDIT_MODE
#define BVCC_AUDIT_MODE 0
#endif
SET_LOOP_TASK_STACK_SIZE(48 * 1024);
extern "C" {
  void bvcc_rng_init(void);
  int bvcc_rng_selftest(void);
  int bvcc_rng_status(void);
  int bvcc_seed_random(uint8_t seed[32]);
  int bvcc_keygen_seed(uint8_t *pk, uint8_t *sk, const uint8_t seed[32]);
  int bvcc_sign(uint8_t *sig, const uint8_t *msg, size_t len,
                const uint8_t *context, size_t contextLen, const uint8_t *sk);
  int bvcc_verify(const uint8_t *sig, const uint8_t *msg, size_t len,
                  const uint8_t *context, size_t contextLen, const uint8_t *pk);
}

#if BVCC_BOARD_CYD
SPIClass displaySPI(HSPI), touchSPI(VSPI);
BvccCydDisplay tft(&displaySPI, 15, 2, -1);  // Adafruit_ST7789 with the S3's lettering
XPT2046_Touchscreen touch(33);
#else
BvccS3Display tft;  // 320x240 frame, scaled to the 480x320 panel
#endif
constexpr uint16_t BG=0x0000, HEADER=0x1082, CARD=0x18C3;
constexpr uint16_t GOLD=0xD5A5, MUTED=0xB596, GREEN=0x1369, RED=0x7946;
// Review rows: labels grey, a contact's name light blue, what reaches this wallet green.
constexpr uint16_t LABEL=0x94B2, CONTACT_BLUE=0x6E1F, SELF_GREEN=0x5EEF;
constexpr size_t MAX_PLAIN_LINE=64;           // untagged diagnostics: INFO, PUBKEY, LOCK
constexpr uint32_t ONCHAIN_REQUEST_MS=120000; // BIND / UOP / MSG / TYPED: up to sixteen screens to review
constexpr uint32_t AUTO_LOCK_MS=5UL*60UL*1000UL; // no touch and no signing request for 5 min
constexpr uint32_t PIN_IDLE_MS=60000UL;          // an untouched PIN pad returns to the lock screen
constexpr char USB_PREFIX[] = "BVCC/1 ";
constexpr size_t USB_PREFIX_LEN = sizeof(USB_PREFIX) - 1;
constexpr size_t REQUEST_ID_HEX = 32;
static uint8_t publicKey[1952], privateKey[4032], signature[3309];
static char pendingId[REQUEST_ID_HEX + 1];
// Longest line: "BVCC/1 <id> UOP <hex of a BVCC-UOP-v1 request>" (8 KB of callData).
static char input[USB_PREFIX_LEN + REQUEST_ID_HEX + 1 + 6 + 2 * BVCC_UOP_MAX_BYTES + 1];
// Messages for dApps are MSG requests (there is no plain USB text signature).
enum RequestKind : uint8_t { REQ_NONE, REQ_BIND, REQ_UOP, REQ_MSG, REQ_TYPED, REQ_CONTACT, REQ_CONTACTS, REQ_UPDATE };
static RequestKind pendingKind=REQ_NONE;
static uint8_t reviewPage=0, reviewPages=1;
static uint8_t pendingDigest[32];  // the 32 bytes to sign, rebuilt on the device
static size_t inputLen=0;
static bool badLine=false, sawCR=false, keyReady=false;
// The legacy INFO line reports this enum's index: append new screens only at the end.
enum Screen { STARTING, READY, PENDING, RESULT, LOCKED, FAILED, WELCOME, BACKUP, RESTORE, BAD_CHECKSUM, DICE_ENTROPY, TOUCH_ENTROPY, COMMITMENT, ENTROPY_REVIEW, PIN_NEW, PIN_CONFIRM, PIN_UNLOCK,
              ADDRESS_VIEW, WORDS_VIEW, ERASE_CONFIRM, PIN_CHECK, ERASED,
              SETTINGS_VIEW, SECURITY_VIEW, INFO_VIEW, SCREENSAVER, BLIND_CONFIRM, BLIND_TYPED_CONFIRM,
              CONTACTS_VIEW, CONTACT_VIEW, UPDATE_RECEIVING, FIRMWARE_VIEW, GO_BACK_CONFIRM, SEAL_CONFIRM };
static Screen screen=STARTING;
static uint32_t requestedAt=0;
static uint32_t resultAt=0;       // when the result screen (SIGNED, REJECTED...) appeared
static constexpr uint32_t RESULT_SCREEN_MS=5000;  // then it goes back to the menu by itself
static uint32_t lastActivity=0;   // last touch or signing request (auto-lock)
static bvcc_touch::PressState press;
// Firmware updates (update_ui.h): this build installs signed ones; a new version runs on trial until
// the PIN opens the vault; an update undone by the bootloader is reported once, on the PIN screen.
static bool updatesSupported=false, updateTrial=false;
static char rollbackNote[54]={0};

void wipe(void *ptr, size_t len) {
  volatile uint8_t *p=(volatile uint8_t*)ptr;
  while(len--) *p++=0;
}
void beginTaggedReply(const char *id, const char *event) {
  Serial.print(USB_PREFIX);
  Serial.print(id);
  Serial.print(' ');
  Serial.print(event);
}
void replyLine(const char *id, const char *event) {
  if (*id) {
    beginTaggedReply(id, event);
    Serial.println();
  } else {
    Serial.println(event);
  }
}
void resetTouch() {
  press.reset(millis());
}
void centerText(const char *s, int y, int size, uint16_t color) {
  tft.setTextSize(size); tft.setTextColor(color);
  tft.setCursor((320-(int)strlen(s)*6*size)/2,y); tft.print(s);
}
// `fg` over `bg` at alpha a (0..15), per RGB565 channel.
static uint16_t mix565(uint16_t fg, uint16_t bg, unsigned a) {
  const unsigned r=((fg>>11)*a+(bg>>11)*(15-a)+7)/15, g=(((fg>>5)&63)*a+((bg>>5)&63)*(15-a)+7)/15,
                 b=((fg&31)*a+(bg&31)*(15-a)+7)/15;
  return (uint16_t)((r<<11)|(g<<5)|b);
}
// A logo of bvcc_brand.h in `color`, in the box (x, y, w, h) of the 320 x 240 layout. The 2.8-inch board
// paints it over `bg`, a row at a time; the S3 blends it, at its own resolution and centred in the box,
// over what is on screen.
static void drawBrand(int x, int y, int w, int h, const bvcc_alpha_image &img, uint16_t color, uint16_t bg) {
#if BVCC_BOARD_CYD
  (void)w; (void)h;
  uint16_t palette[16];
  for(unsigned a=0;a<16;a++) palette[a]=mix565(color,bg,a);
  static uint16_t line[320];
  const int stride=(img.w+1)/2;
  for(int j=0;j<img.h;j++) {
    for(int i=0;i<img.w;i++) {
      const uint8_t b=pgm_read_byte(&img.alpha[j*stride+i/2]);
      line[i]=palette[(i&1)?(b&15):(b>>4)];
    }
    tft.drawRGBBitmap(x,y+j,line,img.w,1);
  }
#else
  (void)bg;
  const int boxW=(x+w)*3/2-x*3/2, boxH=(y+h)*4/3-y*4/3;
  tft.drawAlphaPhys(x*3/2+(boxW-img.w)/2,y*4/3+(boxH-img.h)/2,img.alpha,img.w,img.h,color);
#endif
}
static bool blindActive();  // eth_ui.h
void header() {
  tft.fillScreen(BG); tft.fillRect(0,0,320,38,HEADER);
  drawBrand(10,(38-29)/2,30,29,BRAND_ICON,GOLD,HEADER);
  tft.setTextColor(GOLD); tft.setTextSize(2); tft.setCursor(49,11); tft.print("BVCC Quantum Wallet");
  if(blindActive()) {  // BLIND SIGNING or BLIND TYPED DATA is on: on every screen until it turns itself off
    tft.fillRoundRect(281,11,36,16,3,ST77XX_ORANGE);
    tft.setTextSize(1); tft.setTextColor(BG); tft.setCursor(284,15); tft.print("BLIND");
  }
  tft.drawFastHLine(0,38,320,GOLD);
  tft.setTextSize(1); tft.setTextColor(MUTED); tft.setCursor(12,229); tft.print("Firmware v" BVCC_FIRMWARE_VERSION);
}
void splash() {
  tft.fillScreen(BG);
  drawBrand(40,22,240,149,BRAND_LOGO,GOLD,BG);
  centerText("BVCC Quantum Wallet",184,2,ST77XX_WHITE);
  centerText("ML-DSA-65 | Post-quantum",211,1,MUTED); delay(2200);
}
void readyScreen();  // menu_ui.h
static void drawBindReview();
static void drawPagedReview();
static void drawContactReview();
static void drawUpdateReview();
static void clearOnchain();
static void loadContacts();
static uint32_t requestTimeout() { return ONCHAIN_REQUEST_MS; }
static bool finalReviewPage() { return reviewPage+1>=reviewPages; }
// The approve button of the pending request: SAVE CONTACT stores, everything else signs.
static const char *approveLabel() { return pendingKind==REQ_CONTACT || pendingKind==REQ_CONTACTS ? "HOLD SAVE" : pendingKind==REQ_UPDATE ? "HOLD INSTALL" : "HOLD APPROVE"; }
static void drawApproveText() {
  const char *label=approveLabel();
  tft.setTextSize(1); tft.setCursor(166+(142-6*(int)strlen(label))/2,190); tft.print(label);
  tft.setCursor(204,204); tft.print("0.3 seconds");
}
// Draws the current page of the pending request. Approval appears on the last page only.
void drawRequest() {
  header();
  if(pendingKind==REQ_BIND) drawBindReview();
  else if(pendingKind==REQ_CONTACT) drawContactReview();
  else if(pendingKind==REQ_UPDATE) drawUpdateReview();
  else drawPagedReview();
  tft.fillRoundRect(12,182,142,38,6,RED);
  tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(47,193); tft.print("REJECT");
  if(finalReviewPage()) {
    tft.fillRoundRect(166,182,142,38,6,GREEN);
    tft.setTextColor(ST77XX_WHITE); drawApproveText();
  } else {
    tft.fillRoundRect(166,182,142,38,6,HEADER); tft.drawRoundRect(166,182,142,38,6,GOLD);
    tft.setTextSize(2); tft.setCursor(213,193); tft.print("NEXT");
  }
  resetTouch();
}
void requestScreen() {
  screen=PENDING; reviewPage=0; drawRequest();
  requestedAt=lastActivity=millis(); resetTouch(); replyLine(pendingId, "PENDING");
}
void resultScreen(const char *title,const char *detail,uint16_t color) {
  wipe(signature,sizeof(signature));
  if(pendingKind==REQ_UPDATE) bvcc_ota::abort();
  wipe(pendingId, sizeof(pendingId)); clearOnchain();
  screen=RESULT; resultAt=millis(); header(); centerText(title,85,3,color); centerText(detail,145,1,MUTED);
  tft.fillRoundRect(75,186,170,34,6,HEADER); tft.drawRoundRect(75,186,170,34,6,GOLD);
  centerText("DONE",195,2,ST77XX_WHITE); resetTouch();
}
void lockDevice(bool failed);
void relock(const char *event);
void printHex(const char *label,const uint8_t *p,size_t n);
void writeHex(const uint8_t *bytes, size_t len);
static void beginPinEnrollment(bool restored);
static bool wipeSession(bool failed);
static void vaultErased(bool afterPin);
static void menuPinSubmitted();
static const char *pinCheckTitle();
static void showNow();
static void clearMenu();
static void cancelPinCheck();
static void installUpdate();
static void cancelUpdateInstall();
static void confirmUpdate();
static void cancelUpdateTransfer();
static void bootFailed(const char *error);
#include "recovery_ui.h"
#include "vault_ui.h"
#include "eth_ui.h"
#include "menu_ui.h"
#include "update_ui.h"
// Clears every secret and session buffer. Returns `failed`, raised if a clear failed.
static bool wipeSession(bool failed) {
  if(!bvcc_entropy::clear()) failed=true;
  clearRecovery(); clearPin(); clearMenu();
  blindOff(true,true);  // both blind settings end with the session
  clearContacts();
  bvcc_ota::abort();  // an update in progress or awaiting approval is dropped
  keyReady=false; wipe(privateKey,sizeof(privateKey)); wipe(publicKey,sizeof(publicKey));
  wipe(signature,sizeof(signature));
  clearOnchain(); wipe(keyHash,sizeof(keyHash)); wipe(keyFingerprint,sizeof(keyFingerprint));
  if (pendingId[0]) replyLine(pendingId, failed ? "ERROR CRYPTO" : "ERROR LOCKED");
  wipe(pendingId, sizeof(pendingId));
  return failed;
}
// Locks and returns to the PIN screen (HOLD LOCK, serial LOCK, auto-lock): no reset needed.
void relock(const char *event) {
  if(wipeSession(false)) { lockDevice(true); return; }
  Serial.println(event);
  enterVault();
}
// Hard stop: a crypto fault, a cancelled unlock or an audit discard. Reset to restart.
void lockDevice(bool failed) {
  failed=wipeSession(failed);
  screen=failed?FAILED:LOCKED; header();
  centerText(failed?"CRYPTO ERROR":"DEVICE LOCKED",90,2,ST77XX_RED);
  centerText("Key buffer cleared. Reset to restart.",142,1,MUTED); resetTouch();
  Serial.println(failed?"ERROR CRYPTO":"LOCKED");
}
void writeHex(const uint8_t *bytes, size_t len) {
  constexpr char digits[] = "0123456789abcdef";
  uint8_t encoded[128];
  while (len) {
    const size_t count = len < sizeof(encoded) / 2 ? len : sizeof(encoded) / 2;
    for (size_t i = 0; i < count; ++i) {
      encoded[2 * i] = digits[bytes[i] >> 4];
      encoded[2 * i + 1] = digits[bytes[i] & 15];
    }
    Serial.write(encoded, 2 * count);
    bytes += count;
    len -= count;
  }
}
void printHex(const char *label, const uint8_t *bytes, size_t len) {
  Serial.print(label);
  writeHex(bytes, len);
  Serial.println();
}
void approve() {
  if(screen!=PENDING || !keyReady || millis()-requestedAt>=requestTimeout() || !finalReviewPage()) return;
  if(pendingKind==REQ_CONTACT) approveContact();
  else if(pendingKind==REQ_CONTACTS) approveContacts();
  else if(pendingKind==REQ_UPDATE) approveUpdate();
  else approveOnchain();
}
const char *serialState() {
  switch (screen) {
    case STARTING: return "STARTING";
    case READY: return "READY";
    case PENDING: return "PENDING";
    case RESULT: return "RESULT";
    case LOCKED: return "LOCKED";
    case FAILED: return "FAILED";
    case PIN_UNLOCK: return "PIN_REQUIRED";
    case PIN_NEW:
    case PIN_CONFIRM: return "PIN_SETUP";
    case ADDRESS_VIEW:
    case WORDS_VIEW:
    case ERASE_CONFIRM:
    case PIN_CHECK:
    case SETTINGS_VIEW:
    case SECURITY_VIEW:
    case INFO_VIEW:
    case BLIND_CONFIRM:
    case BLIND_TYPED_CONFIRM:
    case CONTACTS_VIEW:
    case CONTACT_VIEW:
    case FIRMWARE_VIEW:
    case GO_BACK_CONFIRM:
    case SEAL_CONFIRM: return "MENU";
    case UPDATE_RECEIVING: return "UPDATING";
    case SCREENSAVER: return "PIN_REQUIRED";
    default: return "SETUP";
  }
}
void handleTaggedLine() {
  char *id = input + USB_PREFIX_LEN;
  if (inputLen <= USB_PREFIX_LEN + REQUEST_ID_HEX || id[REQUEST_ID_HEX] != ' ') return;
  for (size_t i = 0; i < REQUEST_ID_HEX; ++i) {
    const char c = id[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return;
  }
  id[REQUEST_ID_HEX] = '\0';
  const char *command = id + REQUEST_ID_HEX + 1;
  if (!strcmp(command, "INFO")) {
    beginTaggedReply(id, "INFO ");
    Serial.printf(BVCC_FIRMWARE_VERSION " ML-DSA-65 %s DICE=%u BLIND=%u BLIND_TYPED=%u UPDATE=%s SECURITY=%s\r\n",
                  serialState(), (unsigned)bvcc_entropy::DICE_ROLLS, blindSigning ? 1u : 0u, blindTypedData ? 1u : 0u,
                  !updatesSupported ? "0" : updateTrial ? "TRIAL" : "1", bvcc_ota::security());
  } else if (!strcmp(command, "PUBKEY")) {
    if (keyReady) {
      beginTaggedReply(id, "PUBKEY ");
      writeHex(publicKey, sizeof(publicKey));
      Serial.println();
    } else {
      replyLine(id, screen == FAILED ? "ERROR CRYPTO" : "ERROR NO_KEY");
    }
  } else if (!strncmp(command, "BIND ", 5)) {
    handleBind(id, command + 5);
  } else if (!strncmp(command, "UOP ", 4)) {
    handleUop(id, command + 4);
  } else if (!strncmp(command, "MSG ", 4)) {
    handleMsg(id, command + 4);
  } else if (!strncmp(command, "TYPED ", 6)) {
    handleTyped(id, command + 6);
  } else if (!strcmp(command, "CONTACTS")) {
    handleContacts(id);
  } else if (!strncmp(command, "CONTACT_ADD ", 12)) {
    handleContactAdd(id, command + 12);
  } else if (!strncmp(command, "CONTACTS_ADD ", 13)) {
    handleContactsAdd(id, command + 13);
  } else if (!strncmp(command, "UPDATE_BEGIN ", 13)) {
    handleUpdateBegin(id, command + 13);
  } else if (!strncmp(command, "UPDATE_DATA ", 12)) {
    handleUpdateData(id, command + 12);
  } else if (!strncmp(command, "UPDATE_END ", 11)) {
    handleUpdateEnd(id, command + 11);
  } else if (!strcmp(command, "UPDATE_ABORT")) {
    handleUpdateAbort(id);
  } else {
    replyLine(id, "ERROR COMMAND");
  }
}
void handleLine() {
  if (!strncmp(input, USB_PREFIX, USB_PREFIX_LEN)) { handleTaggedLine(); return; }
  if (inputLen > MAX_PLAIN_LINE) { Serial.println("ERROR INVALID_LINE"); return; }
  if(!strcmp(input,"LOCK")) { if(screen==FAILED) Serial.println("ERROR CRYPTO"); else relock("LOCKED"); return; }
  if(!strcmp(input,"INFO")) {
    Serial.printf("INFO BVCC v" BVCC_FIRMWARE_VERSION " ML-DSA-65 STATE=%d HEAP=%u STACK_FREE=%u RNG_MODE=ALWAYS RNG_STATUS=%d HYBRID_TEST=1 DICE_REQUIRED=%u VAULT_TEST=1\n",(int)screen,(unsigned)ESP.getFreeHeap(),(unsigned)uxTaskGetStackHighWaterMark(NULL),bvcc_rng_status(),(unsigned)bvcc_entropy::DICE_ROLLS);
    return;
  }
  if(!strcmp(input,"PUBKEY")) {
    if(keyReady) printHex("PUBLIC_KEY_HEX=",publicKey,sizeof(publicKey)); else Serial.println("ERROR NO_KEY");
    return;
  }
  Serial.println("ERROR COMMAND");
}
void serialPoll() {
  // Bounded work per loop; reject malformed/overlong lines in full. 1 KB per 25 ms pass
  // outpaces 115200 baud (~11.5 KB/s), so an 8.7 KB UOP line never overruns the 8 KB RX buffer.
  // The S3's native USB is faster than that; its 20 KB RX buffer holds a whole line instead.
  // While a firmware file arrives, up to two of its 5.5 KB lines a pass.
  const int budget=screen==UPDATE_RECEIVING?12288:1024;
  for(int i=0;i<budget && Serial.available();i++) {
    int c=Serial.read();
    if(c=='\n') {
      if(badLine) Serial.println("ERROR INVALID_LINE");
      else if(inputLen) { input[inputLen]=0; handleLine(); }
      wipe(input,sizeof(input)); inputLen=0; badLine=false; sawCR=false; continue;
    }
    if(badLine) continue;
    if(sawCR) { badLine=true; continue; }
    if(c=='\r') { sawCR=true; continue; }
    if(c<32 || c>126 || inputLen>=sizeof(input)-1) { badLine=true; continue; }
    input[inputLen++]=(char)c;
  }
}
int buttonAt(int x,int y) {
  const int m=menuButton(x,y); if(m) return m;
  if(screen==PENDING && y>=182 && y<220) {
    if(x>=12 && x<154) return 1;
    if(x>=166 && x<308) return finalReviewPage() ? 2 : 5;
  }
  if(screen==RESULT && x>=75 && x<245 && y>=186 && y<220) return 3;
  if(pinMode()) return pinButton(x,y);
  return recoveryButton(x,y);
}
// Critical operations require a fresh 300 ms press, followed by release.
static bool importantButton(int a) {
  return (screen==READY && a==4) || (screen==ERASE_CONFIRM && a==59) || (screen==BLIND_CONFIRM && a==69) || (screen==BLIND_TYPED_CONFIRM && a==74) || (screen==CONTACT_VIEW && a==86) || ((screen==GO_BACK_CONFIRM || screen==SEAL_CONFIRM) && a==96) || (pinMode() && a==211) || (screen==PENDING && a==2) || (screen==ENTROPY_REVIEW && (a==42 || a==43)) ||
         (screen==RESTORE && a==19 && wordPos==23 && matchWord>=0);
}
// Draw only inside the button: no full-screen refresh or delay while held.
static void drawTouchFeedback(int a,bool active,bool qualified) {
  if(screen==ADDRESS_VIEW) return;  // the whole screen is the close button: keep the QR visible
  int x=0,y=0,w=0,h=0; uint16_t bg=HEADER; const char *label=""; char digit[2]={0};
  if(pinMode()) { if(!pinGeometry(a,x,y,w,h,label,digit)) return; if(a==211 && pinLen==bvcc_vault::PIN_DIGITS) bg=GREEN; }
  else if(screen==PENDING && (a==1 || a==2)) { x=a==1?12:166; y=182; w=142; h=38; bg=a==1?RED:GREEN; label=a==1?"REJECT":approveLabel(); }
  else if(screen==PENDING && a==5) { x=166; y=182; w=142; h=38; label="NEXT"; }
  else if(menuGeometry(a,x,y,w,h,label,bg)) {}
  else if(screen==RESULT && a==3) { x=75; y=186; w=170; h=34; label="DONE"; }
  else if(screen==WELCOME && (a==10 || a==11)) { x=25; y=a==10?112:169; w=270; h=43; bg=a==10?GREEN:HEADER; label=a==10?"CREATE WALLET":"RESTORE WALLET"; }
  else if(screen==BACKUP && (a==12 || a==13)) { x=a==12?12:118; y=187; w=a==12?94:190; h=33; bg=a==13?GREEN:HEADER; label=a==12?(page==0?"CANCEL":"BACK"):(page==3?"REVIEW":"NEXT"); }
  else if(screen==BAD_CHECKSUM && (a==14 || a==15)) { x=a==14?12:166; y=182; w=142; h=38; bg=a==15?GREEN:HEADER; label=a==14?"CANCEL":"RETRY"; }
  else if(screen==DICE_ENTROPY && a>=30 && a<=35) { int i=a-30; x=12+(i%3)*100; y=83+(i/3)*40; w=96; h=36; digit[0]=char('1'+i); label=digit; }
  else if(screen==DICE_ENTROPY && a>=36 && a<=38) { x=12+(a-36)*100; y=186; w=96; h=34; label=a==36?"CANCEL":a==37?"UNDO":"NEXT"; if(a==38 && bvcc_entropy::rolls()==bvcc_entropy::DICE_ROLLS) bg=GREEN; }
  else if(screen==TOUCH_ENTROPY && a==39) { x=75; y=186; w=170; h=34; label="CANCEL"; }
  else if(screen==COMMITMENT && (a==40 || a==41)) { x=a==40?12:166; y=186; w=142; h=34; bg=a==41?GREEN:HEADER; label=a==40?"CANCEL":"DICE"; }
  else if(screen==ENTROPY_REVIEW && (a==42 || a==43)) { x=12; y=a==42?96:162; w=296; h=38; bg=a==42?GREEN:RED; label=a==42?"HOLD USE":"HOLD DISCARD"; }
  else if(screen==ENTROPY_REVIEW && a==44) { tft.fillRect(12,205,296,20,active?GOLD:BG); centerText("BACK / WORDS",213,1,active?BG:GOLD); return; }
  else if(screen==RESTORE) {
    if(a>=100 && a<126) { for(int r=0;r<3;r++) for(int c=0;c<(int)strlen(rows[r]);c++) if(rows[r][c]=='a'+a-100) { x=5+c*31; y=101+r*29; w=28; h=26; digit[0]=rows[r][c]; label=digit; } }
    else if(a==16) { x=225; y=159; w=90; h=26; label="DEL"; }
    else if(a>=17 && a<=19) { x=a==17?5:(a==18?105:210); y=190; w=a==17?95:(a==18?100:105); h=30; label=a==17?(wordPos?"PREV":"CANCEL"):(a==18?"CLEAR":(wordPos==23?"HOLD OK":"OK")); if(a==19 && matchWord>=0) bg=GREEN; }
  }
  if(!w) return;
  uint16_t fill=active?(qualified?ST77XX_WHITE:GOLD):bg;
  uint16_t fg=active?BG:ST77XX_WHITE;
  if(screen==PENDING && a==2) {
    tft.fillRoundRect(x,y,w,h,6,fill); tft.setTextColor(fg); drawApproveText();
  } else if(screen==PENDING && a==1) {
    tft.fillRoundRect(x,y,w,h,6,fill); tft.setTextColor(fg); tft.setTextSize(2); tft.setCursor(47,193); tft.print("REJECT");
  } else uiButton(x,y,w,h,label,fill,fg);
}
// One touch reading in 320x240 screen coordinates, plus the raw values for touch entropy.
static bool readTouch(int &x,int &y,int &rx,int &ry,int &rz) {
#if BVCC_BOARD_CYD
  if(!touch.touched()) return false;
  TS_Point p=touch.getPoint();
  x=map(p.x,3612,329,0,319); y=map(p.y,3671,453,0,239); rx=p.x; ry=p.y; rz=p.z;
  return true;
#else
  if(!bvcc_s3_touch::read(x,y,rx,ry)) return false;
  rz=1;  // capacitive: no pressure reading
  return true;
#endif
}
void touchPoll() {
  int x=-1,y=-1,rx=0,ry=0,rz=0;
  bool contact=readTouch(x,y,rx,ry,rz);
  if(contact) lastActivity=millis(); else { x=-1; y=-1; rx=ry=rz=0; }
  if(screen==SCREENSAVER) { if(contact) screensaverWake(); return; }
  if(screen==TOUCH_ENTROPY) {
    if(!hybridTouchPoll(contact,rx,ry,rz,x,y)) return;
  }
  int b=contact?buttonAt(x,y):0;
  if(x<0 || x>=320 || y<0 || y>=240) b=0;
  int previous=press.active(); bool wasQualified=press.qualified();
  bvcc_touch::Event event=press.poll(millis(),contact,b,importantButton(b));
  int current=press.active(); bool qualified=press.qualified();
  if(previous && previous!=current) drawTouchFeedback(previous,false,false);
  if(current && (current!=previous || qualified!=wasQualified)) drawTouchFeedback(current,true,qualified);
  if(!event.action) return;
  if(!event.accepted) { replyLine(pendingId, "HOLD_REQUIRED"); return; }
  int action=event.action;
  if(action==1 && screen==PENDING) { replyLine(pendingId, "REJECTED"); resultScreen("REJECTED","No signature generated",ST77XX_RED); }
  else if(action==5 && screen==PENDING && !finalReviewPage()) { reviewPage++; drawRequest(); }
  else if(action==2 && screen==PENDING) approve();
  else if(action==3 && screen==RESULT && keyReady) readyScreen();
  else if(action==4 && screen==READY) relock("LOCKED");
  else if(action>=50 && action<=99) menuAction(action);  // menu actions 50..86
  else if(pinMode()) pinAction(action);
  else if(action>=10) recoveryAction(action);
}
void setup() {
  bvcc_rng_init(); // Enable physical source once, before application peripherals.
#if BVCC_BOARD_CYD
  Serial.setRxBufferSize(8192); // must precede begin()
  Serial.begin(115200); delay(1000);
  pinMode(21,OUTPUT); digitalWrite(21,HIGH);
  pinMode(15,OUTPUT); digitalWrite(15,HIGH);
  pinMode(33,OUTPUT); digitalWrite(33,HIGH);
  displaySPI.begin(14,12,13,15); tft.init(240,320,SPI_MODE3);
  tft.setSPISpeed(10000000); tft.setRotation(1); tft.invertDisplay(false); tft.setTextWrap(false);
  touchSPI.begin(25,39,32,33); touch.begin(touchSPI); touch.setRotation(1);
#else
  // Native USB (TinyUSB CDC): a request arrives at USB speed, not 115200 baud, and the driver
  // drops what does not fit in its queue. 20 KB holds the longest line (8.7 KB) with room to spare.
  Serial.setRxBufferSize(20480); // must precede begin()
  Serial.begin(115200);
  // Ignore the DTR/RTS sequence and the 1200-baud "touch" that reboot the board into its
  // download mode: the computer cannot reboot or reflash the wallet; flashing takes BOOT + RESET.
  Serial.enableReboot(false);
  delay(1000);
  if(!tft.begin()) { Serial.println("DISPLAY_ERROR"); if(bvcc_ota::onTrial()) bvcc_ota::rollback(); for(;;) delay(1000); }
  tft.setTextWrap(false);
  if(!bvcc_s3_touch::begin()) Serial.println("TOUCH_ERROR");
#endif
  splash();
  if(psa_crypto_init()!=PSA_SUCCESS) { bootFailed("CRYPTO_INIT_ERROR"); return; }
  if(bvcc_rng_selftest()!=0) { bootFailed("RNG_HEALTH_ERROR"); return; }
  Serial.println("RNG_MODE=ALWAYS RNG_STARTUP_OK");
  if(!mnemonicSelfTest()) { bootFailed("BIP39_SELFTEST_ERROR"); return; }
  Serial.println("BIP39_SELFTEST_OK");
  Serial.printf("ENTROPY DICE_REQUIRED=%u TOUCH_SECONDS=%u MIN_SAMPLES=%u AUDIT_MODE=%d\n",(unsigned)bvcc_entropy::DICE_ROLLS,
                (unsigned)(bvcc_entropy::TARGET_US/1000000ULL),(unsigned)bvcc_entropy::MIN_SAMPLES,BVCC_AUDIT_MODE);
  if(!bvcc_vault::selftest()) { bootFailed("VAULT_SELFTEST_ERROR"); return; }
  Serial.println("VAULT_SELFTEST_OK");
  if(!bvcc_eth_selftest()) { bootFailed("ETH_SELFTEST_ERROR"); return; }
  Serial.println("ETH_SELFTEST_OK");
  // Both blind settings start off: one left on by an older firmware is turned off here.
  if(bvcc_settings::blindSigning()) bvcc_settings::setBlindSigning(false);
  if(bvcc_settings::blindTypedData()) bvcc_settings::setBlindTypedData(false);
  blindSigning=false; blindTypedData=false;
  Serial.println("BLIND_SIGNING=0");
  Serial.println("BLIND_TYPED_DATA=0");
  updatesSupported=bvcc_ota::supported();
  updateTrial=bvcc_ota::onTrial();
  Serial.printf("UPDATES=%d SECURITY=%s\n",updatesSupported?1:0,bvcc_ota::security());
  if(updateTrial) Serial.println("UPDATE_TRIAL " BVCC_FIRMWARE_VERSION);
  char undone[32];
  if(bvcc_ota::takeRollbackNotice(undone)) {
    Serial.printf("UPDATE_ROLLED_BACK %s\n",undone);
    snprintf(rollbackNote,sizeof(rollbackNote),"v%.17s did not start: v" BVCC_FIRMWARE_VERSION " is back",undone);
  }
  enterVault();
}
void loop() {
  serialPoll();
  if(screen==PENDING && millis()-requestedAt>=requestTimeout()) {
    replyLine(pendingId, "TIMEOUT"); resultScreen("EXPIRED","No signature generated",ST77XX_RED);
  }
  if(screen==RESULT && keyReady && millis()-resultAt>=RESULT_SCREEN_MS) readyScreen();
  if(autoLockActive() && millis()-lastActivity>=AUTO_LOCK_MS) relock("AUTO_LOCKED");
  if(screen==PIN_UNLOCK && millis()-lastActivity>=PIN_IDLE_MS) screensaverStart();
  updatePoll();
  if(screen==SCREENSAVER) screensaverStep();
  touchPoll();
#if BVCC_BOARD_S3_35
  tft.present();  // the S3 panel shows finished frames only
#endif
  delay(25);
}
