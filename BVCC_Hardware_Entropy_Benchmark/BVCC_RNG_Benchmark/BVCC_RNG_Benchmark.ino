// PUBLIC DIAGNOSTIC ONLY. No wallet or keys. ESP32 classic.
#include <Arduino.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_random.h"
#include "bootloader_random.h"
#include "esp_timer.h"
#include "esp_system.h"
static constexpr unsigned BAUD=460800, MAX_BLOCKS=32;
static uint8_t data[MAX_BLOCKS*32], previous[32];
static bool source=false, selected=false, havePrevious=false;
static const char *mode="ALWAYS";
static unsigned expected=0, pending=0, countPending=0;
static enum {IDLE, WAIT_GO, WAIT_ACK} phase=IDLE;
static char line[96]; static size_t used=0; static bool overflow=false;
static void setSource(bool on) {
    if (source==on) return;
    if (on) bootloader_random_enable(); else bootloader_random_disable();
    source=on;
}
static void wipe(void *ptr,size_t n) { volatile uint8_t *p=(volatile uint8_t*)ptr; while(n--) *p++=0; }
static uint32_t crc32(const uint8_t *p,size_t n) {
    uint32_t c=0xffffffffu;
    while(n--) { c^=*p++; for(int j=0;j<8;++j) c=(c>>1)^((0u-(c&1u))&0xedb88320u); }
    return ~c;
}
static void ready() { Serial.println("BVCC_RNG_BENCH_V2 READY"); }
static void info() {
    Serial.printf("INFO mode=%s source=%u uptime_us=%llu reset_reason=%d\n", mode,(unsigned)source,
        (unsigned long long)esp_timer_get_time(),(int)esp_reset_reason());
}
static void command(const char *s) {
    if(!strcmp(s,"PING")) { ready(); return; }
    if(!strcmp(s,"INFO")) { info(); return; }
    if(!strcmp(s,"RESET")) { Serial.println("RESETTING"); Serial.flush(); delay(50); esp_restart(); return; }
    char m[8]={}, extra=0; unsigned seq=0,count=0;
    if(sscanf(s,"MODE %7s %c",m,&extra)==1) {
        if(selected || phase!=IDLE || (strcmp(m,"ON")&&strcmp(m,"OFF")&&strcmp(m,"ALWAYS"))) { Serial.println("ERROR MODE"); return; }
        mode=!strcmp(m,"ON")?"ON":!strcmp(m,"OFF")?"OFF":"ALWAYS";
        setSource(!strcmp(mode,"ALWAYS")); selected=true;
        Serial.printf("MODE_OK %s\n",mode); return;
    }
    if(sscanf(s,"GO %u %c",&seq,&extra)==1) {
        if(phase!=WAIT_GO || seq!=pending) { Serial.println("ERROR GO"); return; }
        phase=WAIT_ACK; Serial.write(data,countPending*32); Serial.flush(); return;
    }
    if(sscanf(s,"ACK %u %c",&seq,&extra)==1) {
        if(phase!=WAIT_ACK || seq!=pending) { Serial.println("ERROR ACK"); return; }
        wipe(data,sizeof(data)); phase=IDLE; ++expected;
        Serial.printf("ACK_OK %u\n",seq); return;
    }
    if(sscanf(s,"GET %u %u %c",&seq,&count,&extra)!=2 || !selected || phase!=IDLE || seq!=expected || count==0 || count>MAX_BLOCKS) { Serial.println("ERROR GET"); return; }
    uint64_t gen=0; unsigned constant=0,repeated=0;
    for(unsigned i=0;i<count;++i) {
        uint8_t *p=data+i*32;
        int64_t start=esp_timer_get_time();
        if(!strcmp(mode,"ON")) setSource(true);
        esp_fill_random(p,32);
        if(!strcmp(mode,"ON")) setSource(false);
        gen+=(uint64_t)(esp_timer_get_time()-start);
        uint8_t diff=0; for(unsigned j=1;j<32;++j) diff|=p[j]^p[0];
        if(!diff) ++constant;
        if(havePrevious && !memcmp(previous,p,32)) ++repeated;
        memcpy(previous,p,32); havePrevious=true;
    }
    pending=seq; countPending=count; phase=WAIT_GO;
    Serial.printf("DATA %s %u %u %08lx %llu %u %u\n",mode,seq,count*32,(unsigned long)crc32(data,count*32),(unsigned long long)gen,constant,repeated);
    Serial.flush();
}
void setup() {
    // Always ON by default, before initializing application peripherals.
    bootloader_random_enable(); source=true;
    Serial.begin(BAUD); ready();
}
void loop() {
    while(Serial.available()) {
        int c=Serial.read(); if(c=='\r') continue;
        if(c=='\n') { if(overflow) Serial.println("ERROR LINE_TOO_LONG"); else if(used) { line[used]=0; command(line); } used=0; overflow=false; }
        else if(used<sizeof(line)-1&&!overflow) line[used++]=(char)c; else overflow=true;
    }
    delay(1);
}
