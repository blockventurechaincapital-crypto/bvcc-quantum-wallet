#pragma once
#include "src/bvcc_vault.h"
static char pinEntry[bvcc_vault::PIN_DIGITS], pinFirst[bvcc_vault::PIN_DIGITS];
static size_t pinLen=0;
static bool enrollRestored=false;
static uint8_t attemptsLeft=0;
static void clearPin() {
  wipe(pinEntry,sizeof(pinEntry)); wipe(pinFirst,sizeof(pinFirst)); pinLen=0; enrollRestored=false;
}
static bool pinMode() { return screen==PIN_NEW || screen==PIN_CONFIRM || screen==PIN_UNLOCK || screen==PIN_CHECK; }
// Shared geometry for drawing, hit testing and full-fill touch feedback.
static bool pinGeometry(int a,int &x,int &y,int &w,int &h,const char *&label,char digit[2]) {
  w=94; h=25;
  if(a>=201 && a<=209) { int i=a-201; x=12+(i%3)*101; y=83+(i/3)*28; digit[0]=char('1'+i); digit[1]=0; label=digit; }
  else if(a==200 || a==210 || a==211) { x=a==210?12:a==200?113:214; y=167; label=a==210?"DEL":a==200?"0":"HOLD OK"; }
  else if(a==212) { x=75; y=196; w=170; h=25; label="CANCEL"; }
  else return false;
  return true;
}
static void pinScreen(const char *note=nullptr,uint16_t noteColor=ST77XX_RED) {
  header();
  centerText(screen==PIN_NEW?"SET 8-DIGIT PIN":screen==PIN_CONFIRM?"REPEAT PIN":screen==PIN_CHECK?pinCheckTitle():"UNLOCK WALLET",43,2,GOLD);
  char mask[bvcc_vault::PIN_DIGITS+1]; memset(mask,'_',bvcc_vault::PIN_DIGITS); mask[bvcc_vault::PIN_DIGITS]=0;
  for(size_t i=0;i<pinLen;i++) mask[i]='*';
  centerText(mask,63,2,ST77XX_WHITE);
  wipe(mask,sizeof(mask));
  for(int a=200;a<=212;a++) {
    int x,y,w,h; const char *label; char digit[2]={};
    if(pinGeometry(a,x,y,w,h,label,digit)) uiButton(x,y,w,h,label,a==211&&pinLen==bvcc_vault::PIN_DIGITS?GREEN:HEADER);
  }
  if(note) { tft.fillRect(0,224,320,16,BG); centerText(note,226,1,noteColor); }
  resetTouch();
}
static int pinButton(int px,int py) {
  for(int a=200;a<=212;a++) {
    int x,y,w,h; const char *label; char digit[2]={};
    if(pinGeometry(a,x,y,w,h,label,digit)&&px>=x&&px<x+w&&py>=y&&py<y+h) return a;
  } return 0;
}
static void beginPinEnrollment(bool restored) {
  clearPin(); enrollRestored=restored;
  wipe(words,sizeof(words)); wipe(prefix,sizeof(prefix));
  screen=PIN_NEW; pinScreen(); Serial.println("PIN_SETUP_REQUIRED");
}
// ---------------------------------------------------------------- lock screen
// A locked device shows the BVCC logo bouncing off the screen edges (BRAND_SAVER, bvcc_brand.h); a
// touch brings up the PIN pad, and an untouched PIN pad returns here after PIN_IDLE_MS.
#if BVCC_BOARD_CYD
// 2.8-inch board: the same rain as the S3, on 16-pixel cells, drawn by parts because the board has no
// memory for a whole frame: when a column moves, only the cells whose shade changes are redrawn (the new
// head, the two behind it, the end of the trail and the cell it leaves). The logo is a sprite composed each
// frame from the rain under it and the gold logo, with a border as wide as one step, so one window write
// also repaints where it was. Sprite and cells (about 22 KB) exist only while this screen is up; without
// the memory the logo bounces on black, as before.
constexpr int RAIN_CELL=16, RAIN_COLS=320/RAIN_CELL, RAIN_ROWS=240/RAIN_CELL, RAIN_INSET=(RAIN_CELL-BRAND_RAIN_W)/2;
constexpr int RAIN_SHADES=5;
constexpr uint8_t RAIN_GREY[RAIN_SHADES]={92,70,50,36,24};  // head, behind it, body, near the end, end
constexpr int SAVER_PAD=2, SAVER_W=BRAND_SAVER_W+2*SAVER_PAD, SAVER_H=BRAND_SAVER_H+2*SAVER_PAD;
struct RainColumn { int16_t head; uint8_t length, period, tick; };
static RainColumn rain[RAIN_COLS];
static uint32_t rainState=1;
static uint16_t *saverSprite=nullptr;  // SAVER_W x SAVER_H, then RAIN_SHADES cells of RAIN_CELL x RAIN_CELL
static int saverX=0, saverY=0, saverDx=2, saverDy=1;
static uint32_t saverAt=0;
static uint32_t rainNext() { rainState^=rainState<<13; rainState^=rainState>>17; rainState^=rainState<<5; return rainState; }
static void rainStart(RainColumn &c, bool anywhere) {
  c.length=(uint8_t)(5+rainNext()%9); c.period=(uint8_t)(2+rainNext()%4); c.tick=0;
  c.head=anywhere ? (int16_t)(rainNext()%(RAIN_ROWS+c.length)) : (int16_t)(-(int)(rainNext()%14));
}
static uint16_t grey565(unsigned v) { return (uint16_t)(((v>>3)<<11)|((v>>2)<<5)|(v>>3)); }
static uint16_t *rainCell(int shade) { return saverSprite+SAVER_W*SAVER_H+shade*RAIN_CELL*RAIN_CELL; }
// The shade of a cell (0 = the head .. 4 = the end of the trail), or -1 where the column is not.
static int rainShade(int col,int row) {
  if(col<0 || col>=RAIN_COLS || row<0 || row>=RAIN_ROWS) return -1;
  const RainColumn &c=rain[col];
  const int t=c.head-row;
  if(t<0 || t>=c.length) return -1;
  return t==0 ? 0 : t==1 ? 1 : t==c.length-1 ? 4 : t==c.length-2 ? 3 : 2;
}
static void rainDrawCell(int col,int row) {
  if(row<0 || row>=RAIN_ROWS) return;
  const int x=col*RAIN_CELL, y=row*RAIN_CELL;
  // A cell the sprite covers entirely is drawn by the sprite.
  if(x>=saverX && y>=saverY && x+RAIN_CELL<=saverX+SAVER_W && y+RAIN_CELL<=saverY+SAVER_H) return;
  const int shade=rainShade(col,row);
  if(shade<0) tft.fillRect(x,y,RAIN_CELL,RAIN_CELL,BG); else tft.drawRGBBitmap(x,y,rainCell(shade),RAIN_CELL,RAIN_CELL);
}
// The sprite: the rain under the logo's box, the gold logo blended over it.
static void saverCompose() {
  const int stride=(BRAND_SAVER.w+1)/2;
  for(int py=0;py<SAVER_H;py++) for(int px=0;px<SAVER_W;px++) {
    const int X=saverX+px, Y=saverY+py, shade=rainShade(X/RAIN_CELL,Y/RAIN_CELL);
    uint16_t under=shade<0 ? BG : rainCell(shade)[(Y%RAIN_CELL)*RAIN_CELL+X%RAIN_CELL];
    const int i=px-SAVER_PAD, j=py-SAVER_PAD;
    if(i>=0 && j>=0 && i<BRAND_SAVER.w && j<BRAND_SAVER.h) {
      const uint8_t b=pgm_read_byte(&BRAND_SAVER.alpha[j*stride+i/2]);
      under=mix565(GOLD,under,(i&1)?(b&15):(b>>4));
    }
    saverSprite[py*SAVER_W+px]=under;
  }
}
static void screensaverFree() { if(saverSprite) { heap_caps_free(saverSprite); saverSprite=nullptr; } }
static void screensaverStart() {
  clearPin(); screen=SCREENSAVER; tft.fillScreen(BG);
  saverX=(320-SAVER_W)/2; saverY=(240-SAVER_H)/2; saverAt=0;
  if(!saverSprite) saverSprite=(uint16_t*)heap_caps_malloc((SAVER_W*SAVER_H+RAIN_SHADES*RAIN_CELL*RAIN_CELL)*sizeof(uint16_t),MALLOC_CAP_8BIT);
  if(saverSprite) {
    const int stride=(BRAND_RAIN.w+1)/2;
    for(int s=0;s<RAIN_SHADES;s++) for(int y=0;y<RAIN_CELL;y++) for(int x=0;x<RAIN_CELL;x++) {
      const int i=x-RAIN_INSET, j=y-RAIN_INSET;
      unsigned a=0;
      if(i>=0 && j>=0 && i<BRAND_RAIN.w && j<BRAND_RAIN.h) {
        const uint8_t b=pgm_read_byte(&BRAND_RAIN.alpha[j*stride+i/2]);
        a=(i&1)?(b&15):(b>>4);
      }
      rainCell(s)[y*RAIN_CELL+x]=mix565(grey565(RAIN_GREY[s]),BG,a);
    }
    rainState=(uint32_t)esp_timer_get_time()|1u;  // only the look of the rain: not a secret
    for(RainColumn &c : rain) rainStart(c,true);
    for(int col=0;col<RAIN_COLS;col++) for(int row=0;row<RAIN_ROWS;row++) if(rainShade(col,row)>=0) rainDrawCell(col,row);
  }
  lastActivity=millis(); resetTouch();
}
static void screensaverStep() {
  if(millis()-saverAt<60) return;
  saverAt=millis();
  saverX+=saverDx; saverY+=saverDy;
  if(saverX<=0 || saverX>=320-SAVER_W) { saverDx=-saverDx; saverX=constrain(saverX,0,320-SAVER_W); }
  if(saverY<=0 || saverY>=240-SAVER_H) { saverDy=-saverDy; saverY=constrain(saverY,0,240-SAVER_H); }
  if(!saverSprite) {  // no memory for the rain: the logo alone, on black
    tft.fillRect(saverX-2,saverY-1,SAVER_W+4,SAVER_H+2,BG);
    drawBrand(saverX+SAVER_PAD,saverY+SAVER_PAD,BRAND_SAVER.w,BRAND_SAVER.h,BRAND_SAVER,GOLD,BG);
    return;
  }
  for(int col=0;col<RAIN_COLS;col++) {
    RainColumn &c=rain[col];
    if(++c.tick<c.period) continue;
    c.tick=0;
    c.head++;
    const int h=c.head, L=c.length;
    for(const int row : {h, h-1, h-2, h-L+2, h-L+1, h-L}) rainDrawCell(col,row);
    if(h-L>=RAIN_ROWS) rainStart(c,false);
  }
  saverCompose();
  tft.drawRGBBitmap(saverX,saverY,saverSprite,SAVER_W,SAVER_H);
}
#else
// ESP32-S3: columns of the BVCC wallet (BRAND_RAIN) falling in dark grey on a grid of the panel's own
// pixels, a brighter head and a fading trail, and the logo bouncing over them in gold, with the rain
// dimmer behind it. Every frame is drawn whole and the main loop sends it.
constexpr int RAIN_CELL=24, RAIN_COLS=480/RAIN_CELL, RAIN_ROWS=(320+RAIN_CELL-1)/RAIN_CELL, RAIN_INSET=(RAIN_CELL-BRAND_RAIN_W)/2;
struct RainColumn { int16_t head; uint8_t length, period, tick; };
static RainColumn rain[RAIN_COLS];
static uint32_t rainState=1;
static int saverX=0, saverY=0, saverDx=2, saverDy=1;  // the panel's own pixels per frame (50 ms)
static uint32_t saverAt=0;
static uint32_t rainNext() { rainState^=rainState<<13; rainState^=rainState>>17; rainState^=rainState<<5; return rainState; }
static void rainStart(RainColumn &c, bool anywhere) {
  // A column moves one cell every 2 to 5 frames: 100 to 250 ms.
  c.length=(uint8_t)(5+rainNext()%9); c.period=(uint8_t)(2+rainNext()%4); c.tick=0;
  c.head=anywhere ? (int16_t)(rainNext()%(RAIN_ROWS+c.length)) : (int16_t)(-(int)(rainNext()%14));
}
static uint16_t grey565(unsigned v) { return (uint16_t)(((v>>3)<<11)|((v>>2)<<5)|(v>>3)); }
static void screensaverFree() {}
static void screensaverStart() {
  clearPin(); screen=SCREENSAVER; tft.fillScreen(BG);
  rainState=(uint32_t)esp_timer_get_time()|1u;  // only the look of the rain: not a secret
  for(RainColumn &c : rain) rainStart(c,true);
  saverX=(480-BRAND_SAVER.w)/2; saverY=(320-BRAND_SAVER.h)/2; saverAt=0;
  lastActivity=millis(); resetTouch();
}
static void screensaverStep() {
  if(millis()-saverAt<50) return;
  saverAt=millis();
  saverX+=saverDx; saverY+=saverDy;
  if(saverX<=0 || saverX>=480-BRAND_SAVER.w) { saverDx=-saverDx; saverX=constrain(saverX,0,480-BRAND_SAVER.w); }
  if(saverY<=0 || saverY>=320-BRAND_SAVER.h) { saverDy=-saverDy; saverY=constrain(saverY,0,320-BRAND_SAVER.h); }
  tft.fillScreen(BG);
  const int lx0=saverX-6, ly0=saverY-6, lx1=saverX+BRAND_SAVER.w+6, ly1=saverY+BRAND_SAVER.h+6;
  for(int k=0;k<RAIN_COLS;k++) {
    RainColumn &c=rain[k];
    for(int t=0;t<c.length;t++) {
      const int row=c.head-t;
      if(row<0 || row>=RAIN_ROWS) continue;
      unsigned level=92-(92-22)*t/(c.length-1);  // the head lightest, the trail fading
      const int X=k*RAIN_CELL+RAIN_INSET, Y=row*RAIN_CELL+RAIN_INSET;
      if(X+BRAND_RAIN_W>lx0 && X<lx1 && Y+BRAND_RAIN_H>ly0 && Y<ly1) level=level*2/5;
      tft.drawAlphaPhys(X,Y,BRAND_RAIN.alpha,BRAND_RAIN.w,BRAND_RAIN.h,grey565(level));
    }
    if(++c.tick>=c.period) { c.tick=0; if(++c.head-c.length>=RAIN_ROWS) rainStart(c,false); }
  }
  tft.drawAlphaPhys(saverX,saverY,BRAND_SAVER.alpha,BRAND_SAVER.w,BRAND_SAVER.h,GOLD);
}
#endif
static void showPinUnlock() {
  screen=PIN_UNLOCK;
  // A new version on trial, or one the bootloader undid, says so instead of the attempts left.
  if(updateTrial) { pinScreen("New v" BVCC_FIRMWARE_VERSION " on trial: your PIN keeps it",GOLD); return; }
  if(rollbackNote[0]) { pinScreen(rollbackNote,ST77XX_ORANGE); return; }
  char msg[40];
  snprintf(msg,sizeof(msg),"PIN required - %u attempts left",(unsigned)attemptsLeft);
  pinScreen(msg);
}
static void screensaverWake() { screensaverFree(); lastActivity=millis(); showPinUnlock(); }

static void enterVault() {
  clearPin(); bvcc_vault::Result r=bvcc_vault::status(attemptsLeft);
  if(r==bvcc_vault::EMPTY || r==bvcc_vault::ERASED) confirmUpdate();  // no vault to open: keep the new version
  if(r==bvcc_vault::EMPTY) welcome();
  else if(r==bvcc_vault::OK) { Serial.printf("PIN_REQUIRED ATTEMPTS_LEFT=%u\n",(unsigned)attemptsLeft); screensaverStart(); }
  else if(r==bvcc_vault::ERASED) vaultErased(false);
  else bootFailed("VAULT_STATE_ERROR");  // a version on trial that cannot read the vault goes back
}
static bool prepareIdentity(double &ms,uint8_t fp[32]) {
  int64_t start=esp_timer_get_time();
  int rc=bvcc_keygen_seed(publicKey,privateKey,seed);
  ms=(esp_timer_get_time()-start)/1000.0;
  return rc==0 && sha256(publicKey,sizeof(publicKey),fp);
}
static void identityReady(const char *event,double ms,const uint8_t fp[32]) {
  clearRecovery(); clearPin(); keyReady=true;
  confirmUpdate(); rollbackNote[0]=0;  // the vault opened: a new version on trial is kept
  Serial.println(event); Serial.printf("KEYGEN_MS=%.2f\n",ms);
  loadContacts();
  printHex("PUBKEY_SHA256=",fp,32); readyScreen();
}
static void pinAction(int a) {
  if(!pinMode()) return;
  if(a>=200 && a<=209) {
    if(pinLen<bvcc_vault::PIN_DIGITS) { pinEntry[pinLen++]=char('0'+a-200); pinScreen(); } return;
  }
  if(a==210) { if(pinLen) { pinEntry[--pinLen]=0; pinScreen(); } return; }
  if(a==212) {
    if(screen==PIN_CHECK) cancelPinCheck();
    else if(screen==PIN_UNLOCK) screensaverStart();
    else lockDevice(false);
    return;
  }
  if(a!=211 || pinLen!=bvcc_vault::PIN_DIGITS) return;
  if(screen==PIN_NEW) {
    memcpy(pinFirst,pinEntry,sizeof(pinFirst)); wipe(pinEntry,sizeof(pinEntry)); pinLen=0;
    screen=PIN_CONFIRM; pinScreen(); return;
  }
  if(screen==PIN_CONFIRM) {
    if(memcmp(pinFirst,pinEntry,sizeof(pinFirst))!=0) {
      wipe(pinFirst,sizeof(pinFirst)); wipe(pinEntry,sizeof(pinEntry)); pinLen=0;
      screen=PIN_NEW; pinScreen("PIN mismatch - try again"); return;
    }
    bool restored=enrollRestored; screen=STARTING; header(); centerText("ENCRYPTING VAULT...",95,2,GOLD);
    uint8_t fp[32]={}; double ms=0;
    bool ok=prepareIdentity(ms,fp) && bvcc_vault::create(seed,pinEntry)==bvcc_vault::OK;
    if(ok) { Serial.println("VAULT_SAVED"); identityReady(restored?"IDENTITY_RESTORED":"IDENTITY_CREATED",ms,fp); }
    else lockDevice(true);
    wipe(fp,sizeof(fp)); return;
  }
  if(screen==PIN_CHECK) { menuPinSubmitted(); return; }
  screen=STARTING; header(); centerText("UNLOCKING VAULT...",95,2,GOLD);
  const int64_t unlockStart=esp_timer_get_time();
  bvcc_vault::Result r=bvcc_vault::unlock(pinEntry,seed,attemptsLeft); clearPin();
  Serial.printf("UNLOCK_MS=%.0f\n",(esp_timer_get_time()-unlockStart)/1000.0);
  if(r==bvcc_vault::OK) {
    uint8_t fp[32]={}; double ms=0;
    if(prepareIdentity(ms,fp)) identityReady("IDENTITY_UNLOCKED",ms,fp); else lockDevice(true);
    wipe(fp,sizeof(fp));
  } else if(r==bvcc_vault::INVALID_PIN) {
    screen=PIN_UNLOCK; char msg[40]; snprintf(msg,sizeof(msg),"Incorrect PIN - %u left",(unsigned)attemptsLeft);
    pinScreen(msg); Serial.printf("PIN_FAILED ATTEMPTS_LEFT=%u\n",(unsigned)attemptsLeft);
  } else if(r==bvcc_vault::ERASED) vaultErased(true); else lockDevice(true);
}
