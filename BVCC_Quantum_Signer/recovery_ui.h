#pragma once
#include "bip39_english.h"
#include <psa/crypto.h>

// BVCC recovery format v1: BIP39 English entropy (NOT PBKDF2 seed) -> FIPS204 xi.
static uint8_t seed[32];
static uint16_t words[24];
static char prefix[5];
static int page=0, wordPos=0, matchWord=-1;
static bool checksumError=false;
static const char *rows[]={"qwertyuiop","asdfghjkl","zxcvbnm"};

static bool sha256(const uint8_t *p,size_t n,uint8_t out[32]) {
  size_t written=0;
  return psa_hash_compute(PSA_ALG_SHA_256,p,n,out,32,&written)==PSA_SUCCESS && written==32;
}
static void clearRecovery() {
  wipe(seed,sizeof(seed)); wipe(words,sizeof(words)); wipe(prefix,sizeof(prefix));
  page=0; wordPos=0; matchWord=-1; checksumError=false;
}
static bool encodeWords(const uint8_t *s,uint16_t *w) {
  uint8_t h[32]={0};
  if(!sha256(s,32,h)) { wipe(h,sizeof(h)); return false; }
  for(int i=0;i<24;i++) {
    uint16_t v=0;
    for(int j=0;j<11;j++) {
      int bit=i*11+j;
      uint8_t b=bit<256?s[bit/8]:h[0];
      v=(v<<1)|((b>>(7-(bit%8)))&1);
    }
    w[i]=v;
  }
  wipe(h,sizeof(h)); return true;
}
// Returns 1=valid, 0=invalid checksum, -1=hash failure.
static int decodeWords(const uint16_t *w,uint8_t *s) {
  uint8_t data[33]={0}, h[32]={0}; int rc=-1;
  for(int i=0;i<24;i++) {
    if(w[i]>=2048) { wipe(data,sizeof(data)); wipe(s,32); return 0; }
    for(int j=0;j<11;j++) {
      int bit=i*11+j;
      data[bit/8]|=((w[i]>>(10-j))&1)<<(7-bit%8);
    }
  }
  if(sha256(data,32,h)) {
    rc=(h[0]==data[32]); if(rc) memcpy(s,data,32);
  }
  if(rc!=1) wipe(s,32);
  wipe(data,sizeof(data)); wipe(h,sizeof(h)); return rc;
}
static bool mnemonicSelfTest() {
  // Public BIP39 test vector: zero entropy -> 23 x abandon + art (index 102).
  uint8_t a[32]={0}, b[32]={0}; uint16_t w[24]={0};
  bool ok=encodeWords(a,w);
  for(int i=0;i<23;i++) ok=ok && w[i]==0;
  ok=ok && w[23]==102 && !strcmp(BIP39_WORDS[0],"abandon") && !strcmp(BIP39_WORDS[102],"art");
  ok=ok && decodeWords(w,b)==1 && memcmp(a,b,32)==0;
  w[23]^=1; ok=ok && decodeWords(w,b)==0;
  wipe(a,sizeof(a)); wipe(b,sizeof(b)); wipe(w,sizeof(w)); return ok;
}
static void uiButton(int x,int y,int w,int h,const char *label,uint16_t color=HEADER,uint16_t fg=ST77XX_WHITE) {
  tft.fillRoundRect(x,y,w,h,4,color); tft.drawRoundRect(x,y,w,h,4,GOLD);
  tft.setTextSize(2); tft.setTextColor(fg);
  tft.setCursor(x+(w-(int)strlen(label)*12)/2,y+(h-16)/2); tft.print(label);
}
static void welcome() {
  if(!bvcc_entropy::clear()) { lockDevice(true); return; }
  clearRecovery(); screen=WELCOME; header();
  centerText("POST-QUANTUM IDENTITY",52,2,GOLD);
  centerText("ML-DSA-65 | 24-word backup",82,1,MUTED);
  uiButton(25,112,270,43,"CREATE WALLET",GREEN);
  uiButton(25,169,270,43,"RESTORE WALLET"); resetTouch();
  Serial.println("SETUP_REQUIRED");
}
static void showWords() {
  screen=BACKUP; header(); char title[32];
  snprintf(title,sizeof(title),"RECOVERY WORDS %d/4",page+1);
  centerText(title,46,2,GOLD);
  tft.setTextSize(1); tft.setTextColor(MUTED); tft.setCursor(12,66); tft.print("Write them in order. Never share them.");
  tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2);
  for(int j=0;j<6;j++) {
    int i=page*6+j; tft.setCursor(20,80+j*17);
    tft.printf("%02d. %s",i+1,BIP39_WORDS[words[i]]);
  }
  uiButton(12,187,94,33,page==0?"CANCEL":"BACK");
  uiButton(118,187,190,33,page==3?"REVIEW":"NEXT",GREEN);
  resetTouch();
}
static void commitmentScreen() {
  uint8_t c[32];
  if(!bvcc_entropy::commitment(c)) { lockDevice(true); return; }
  screen=COMMITMENT; header(); centerText("RECORD COMMITMENT",48,2,GOLD);
  centerText("Save before rolling any dice",70,1,MUTED);
  char line[17];
  for(int r=0;r<4;r++) {
    for(int i=0;i<8;i++) snprintf(line+i*2,3,"%02x",(unsigned)c[r*8+i]);
    centerText(line,87+r*20,2,ST77XX_WHITE);
  }
  printHex("HYBRID_COMMITMENT=",c,32); wipe(c,sizeof(c)); wipe(line,sizeof(line));
  uiButton(12,186,142,34,"CANCEL"); uiButton(166,186,142,34,"DICE",GREEN); resetTouch();
}
static void reviewScreen() {
  screen=ENTROPY_REVIEW; header(); centerText(BVCC_AUDIT_MODE?"USE OR AUDIT":"USE THESE WORDS",50,2,GOLD);
  centerText("USE: create the wallet, entropy stays secret",81,1,MUTED);
  uiButton(12,96,296,38,"HOLD USE",GREEN);
#if BVCC_AUDIT_MODE
  centerText("AUDIT: discard it, reveal its inputs via USB",147,1,MUTED);
  uiButton(12,162,296,38,"HOLD DISCARD",RED);
#endif
  centerText("BACK / WORDS",213,1,GOLD); resetTouch();
}
static void discardEntropy() {
  // No usable identity may survive an export, even if an export fails.
  bvcc_entropy::Reveal reveal={};
  if(!bvcc_entropy::discard(reveal)) { wipe(&reveal,sizeof(reveal)); lockDevice(true); return; }
  lockDevice(false); // clears words, seed, private key, signature and enters LOCKED
  if(screen!=LOCKED) { wipe(&reveal,sizeof(reveal)); return; }
  header(); centerText("AUDIT: DISCARDED",74,2,GOLD);
  centerText("PUBLIC DATA - NEVER RESTORE",115,1,ST77XX_WHITE);
  centerText("Reset device for a new session",150,1,MUTED);
  Serial.println("--- BVCC DISCARDED AUDIT v1 ---");
  Serial.println("WARNING=PUBLIC_TEST_DATA_DO_NOT_USE");
  printHex("HW_HEX=",reveal.hw,sizeof(reveal.hw));
  printHex("DICE_HEX=",reveal.dice,sizeof(reveal.dice));
  printHex("TOUCH_DIGEST_HEX=",reveal.touch,sizeof(reveal.touch));
  wipe(&reveal,sizeof(reveal));
  Serial.println("NO_IDENTITY_CREATED"); Serial.println("--- END BVCC DISCARDED AUDIT ---");
}
static void diceScreen() {
  screen=DICE_ENTROPY; header(); char text[48];
  snprintf(text,sizeof(text),"DICE %u / %u",(unsigned)bvcc_entropy::rolls(),(unsigned)bvcc_entropy::DICE_ROLLS);
  centerText(text,46,2,GOLD);
  centerText("Roll a real die. Tap its result once.",68,1,MUTED);
  for(int i=0;i<6;i++) {
    char digit[2]={char('1'+i),0};
    uiButton(12+(i%3)*100,83+(i/3)*40,96,36,digit);
  }
  if(bvcc_entropy::lastRoll()) {
    snprintf(text,sizeof(text),"Last: %u",(unsigned)bvcc_entropy::lastRoll()); centerText(text,166,1,MUTED);
  }
  uiButton(12,186,96,34,"CANCEL"); uiButton(112,186,96,34,"UNDO");
  uiButton(212,186,96,34,"NEXT",bvcc_entropy::rolls()==bvcc_entropy::DICE_ROLLS?GREEN:HEADER);
  resetTouch();
}
static uint32_t hybridProgressAt=0;
static void hybridProgress() {
  uint32_t ms=millis(); if(ms-hybridProgressAt<250) return; hybridProgressAt=ms;
  uint64_t us=bvcc_entropy::activeUs(); uint32_t n=bvcc_entropy::samples();
  unsigned t=(unsigned)(us*100/bvcc_entropy::TARGET_US), k=(unsigned)(n*100ULL/bvcc_entropy::MIN_SAMPLES);
  unsigned percent=t<k?t:k; if(percent>100) percent=100;
  const unsigned target=(unsigned)(bvcc_entropy::TARGET_US/1000000ULL);
  unsigned seconds=(unsigned)(us/1000000ULL); if(seconds>target) seconds=target;
  char text[48]; snprintf(text,sizeof(text),"%u/%u s  |  %lu samples",seconds,target,(unsigned long)n);
  tft.fillRect(8,46,304,16,BG); centerText(text,48,1,GOLD);
  tft.fillRect(12,64,296,7,CARD); if(percent) tft.fillRect(12,64,296*percent/100,7,GOLD);
}
static void touchEntropyScreen() {
  screen=TOUCH_ENTROPY; header();
  tft.drawRoundRect(8,76,304,104,6,GOLD);
  centerText("MOVE FINGER HERE",109,2,ST77XX_WHITE);
  centerText("Lift to pause. Move unpredictably.",139,1,MUTED);
  uiButton(75,186,170,34,"CANCEL"); resetTouch();
  hybridProgressAt=millis()-250; hybridProgress();
  if(!bvcc_entropy::startTouch((uint64_t)esp_timer_get_time())) { lockDevice(true); return; }
}
// Returns false on transition or fault, so normal touch processing cannot reuse the contact.
static bool hybridTouchPoll(bool contact,int rx,int ry,int rz,int x,int y) {
  bool valid=contact && x>=8 && x<312 && y>=76 && y<180;
  if(!bvcc_entropy::sample(valid,rx,ry,rz,(uint64_t)esp_timer_get_time())) { lockDevice(true); return false; }
  if(bvcc_entropy::status()==bvcc_entropy::COMPLETE) {
    unsigned n=(unsigned)bvcc_entropy::samples();
    if(!bvcc_entropy::finish(seed) || !encodeWords(seed,words)) { lockDevice(true); return false; }
    wipe(seed,sizeof(seed));
    Serial.printf("ENTROPY_COMPLETE DICE=%u TOUCH_SAMPLES=%u\n",(unsigned)bvcc_entropy::DICE_ROLLS,n);
    showWords(); return false;
  }
  hybridProgress(); return true;
}
static void startCreate() {
  clearRecovery();
  if(!bvcc_entropy::begin()) { lockDevice(true); return; }
  commitmentScreen();
}
static int findWord() {
  size_t n=strlen(prefix); if(n<3) return -1;
  for(int i=0;i<2048;i++) {
    if((n==4 && !strncmp(BIP39_WORDS[i],prefix,4)) || !strcmp(BIP39_WORDS[i],prefix)) return i;
  } return -1;
}
static void keyboard() {
  screen=RESTORE; header(); char title[40];
  snprintf(title,sizeof(title),"RESTORE WORD %02d / 24",wordPos+1); centerText(title,45,2,GOLD);
  matchWord=findWord();
  tft.setTextSize(1); tft.setTextColor(MUTED); tft.setCursor(10,65); tft.print("Type first 4 letters (3 if short). Confirm.");
  tft.setTextColor(ST77XX_WHITE); tft.setTextSize(2); tft.setCursor(10,79); tft.printf("%s_",prefix);
  if(matchWord>=0) { tft.setCursor(100,79); tft.print(BIP39_WORDS[matchWord]); }
  for(int r=0;r<3;r++) for(int c=0;c<(int)strlen(rows[r]);c++) {
    char key[2]={rows[r][c],0}; uiButton(5+c*31,101+r*29,28,26,key);
  }
  uiButton(225,159,90,26,"DEL");
  uiButton(5,190,95,30,wordPos?"PREV":"CANCEL");
  uiButton(105,190,100,30,"CLEAR");
  uiButton(210,190,105,30,wordPos==23?"HOLD OK":"OK",matchWord>=0?GREEN:HEADER);
  resetTouch();
}
static void finishRecovery(bool restored) {
  if(!restored && !bvcc_entropy::accept()) { lockDevice(true); return; }
  header(); centerText("CHECKING BACKUP...",99,2,GOLD);
  int valid=decodeWords(words,seed);
  if(valid<0) { lockDevice(true); return; }
  if(!valid) {
    clearRecovery(); screen=BAD_CHECKSUM; header(); centerText("INVALID CHECKSUM",85,2,ST77XX_RED);
    centerText("Check all 24 words and their order",125,1,MUTED);
    uiButton(12,182,142,38,"CANCEL"); uiButton(166,182,142,38,"RETRY",GREEN); resetTouch();
    Serial.println("ERROR CHECKSUM"); return;
  }
  beginPinEnrollment(restored);
}
static int recoveryButton(int x,int y) {
  if(x<0 || x>=320 || y<0 || y>=240) return 0;
  if(screen==COMMITMENT && y>=186 && y<220) {
    if(x>=12 && x<154) return 40;
    if(x>=166 && x<308) return 41;
  }
  if(screen==ENTROPY_REVIEW && x>=12 && x<308) {
    if(y>=96 && y<134) return 42;
    if(BVCC_AUDIT_MODE && y>=162 && y<200) return 43;
    if(y>=205 && y<225) return 44;
  }
  if(screen==DICE_ENTROPY) {
    for(int i=0;i<6;i++) if(x>=12+(i%3)*100 && x<108+(i%3)*100 && y>=83+(i/3)*40 && y<119+(i/3)*40) return 30+i;
    if(y>=186 && y<220) { if(x>=12 && x<108) return 36; if(x>=112 && x<208) return 37; if(x>=212 && x<308) return 38; }
    return 0;
  }
  if(screen==TOUCH_ENTROPY) return (x>=75 && x<245 && y>=186 && y<220)?39:0;
  if(screen==WELCOME && x>=25 && x<295) {
    if(y>=112 && y<155) return 10;
    if(y>=169 && y<212) return 11;
  }
  if(screen==BACKUP && y>=187 && y<220) {
    if(x>=12 && x<106) return 12;
    if(x>=118 && x<308) return 13;
  }
  if(screen==BAD_CHECKSUM && y>=182 && y<220) {
    if(x>=12 && x<154) return 14;
    if(x>=166 && x<308) return 15;
  }
  if(screen==RESTORE) {
    for(int r=0;r<3;r++) for(int c=0;c<(int)strlen(rows[r]);c++)
      if(x>=5+c*31 && x<33+c*31 && y>=101+r*29 && y<127+r*29) return 100+rows[r][c]-'a';
    if(x>=225 && x<315 && y>=159 && y<185) return 16;
    if(y>=190 && y<220) {
      if(x>=5 && x<100) return 17;
      if(x>=105 && x<205) return 18;
      if(x>=210 && x<315) return 19;
    }
  } return 0;
}
static void recoveryAction(int a) {
  if(screen==COMMITMENT) { if(a==40) welcome(); else if(a==41) diceScreen(); }
  else if(screen==ENTROPY_REVIEW) {
    if(a==42) finishRecovery(false);
    else if(a==43 && BVCC_AUDIT_MODE) discardEntropy();
    else if(a==44) { page=3; showWords(); }
  } else if(screen==DICE_ENTROPY) {
    if(a>=30 && a<=35) { if(bvcc_entropy::addRoll((uint8_t)(a-29))) diceScreen(); }
    else if(a==36) welcome();
    else if(a==37) { if(bvcc_entropy::undoRoll()) diceScreen(); }
    else if(a==38 && bvcc_entropy::rolls()==bvcc_entropy::DICE_ROLLS) touchEntropyScreen();
  } else if(screen==TOUCH_ENTROPY) { if(a==39) welcome(); }
  else if(screen==WELCOME) {
    if(a==10) startCreate(); else if(a==11) { clearRecovery(); keyboard(); }
  } else if(screen==BACKUP) {
    if(a==12) { if(page==0) welcome(); else { page--; showWords(); } }
    else if(a==13) { if(page==3) reviewScreen(); else { page++; showWords(); } }
  } else if(screen==BAD_CHECKSUM) {
    if(a==14) welcome(); else if(a==15) { clearRecovery(); keyboard(); }
  } else if(screen==RESTORE) {
    size_t n=strlen(prefix);
    if(a>=100 && a<126 && n<4) { prefix[n]=(char)('a'+a-100); prefix[n+1]=0; keyboard(); }
    else if(a==16 && n) { prefix[n-1]=0; keyboard(); }
    else if(a==17) {
      if(!wordPos) welcome(); else { wordPos--; wipe(prefix,sizeof(prefix)); words[wordPos]=0; keyboard(); }
    } else if(a==18) { wipe(prefix,sizeof(prefix)); keyboard(); }
    else if(a==19 && matchWord>=0) {
      words[wordPos++]=(uint16_t)matchWord; wipe(prefix,sizeof(prefix));
      if(wordPos==24) finishRecovery(true); else keyboard();
    }
  }
}
