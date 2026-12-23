#include "bvcc_entropy.h"
#include <psa/crypto.h>
#include <string.h>
extern "C" int bvcc_seed_random(uint8_t seed[32]);
namespace bvcc_entropy {
static_assert(DICE_ROLLS == 10 || DICE_ROLLS == 100, "Unsupported dice count");
namespace {
State state = IDLE;
uint8_t hw[32], dice[DICE_ROLLS], touchDigest[32], committed[32];
size_t count = 0;
uint64_t active = 0, origin = 0, previous = 0, lastSample = 0, lastPoll = 0;
uint32_t nSamples = 0;
bool previousValid = false, haveSample = false;
psa_hash_operation_t op = PSA_HASH_OPERATION_INIT;
constexpr uint64_t MIN_GAP = 20000, MAX_GAP = 50000, TOUCH_TIMEOUT = 300000000ULL;
constexpr char TOUCH_TAG[] = "BVCC-TOUCH-v1", MIX_TAG[] = "BVCC-ENTROPY-v1", COMMIT_TAG[] = "BVCC-COMMIT-v1";
void wipe(void *ptr, size_t n) { volatile uint8_t *p = static_cast<volatile uint8_t*>(ptr); while(n--) *p++=0; }
void be16(uint8_t *p, uint16_t n) { p[0]=uint8_t(n>>8); p[1]=uint8_t(n); }
void be64(uint8_t *p, uint64_t n) { for(int i=7;i>=0;--i) { p[i]=uint8_t(n); n>>=8; } }
bool fail() { clear(); state=ERROR_STATE; return false; }
}
State status() { return state; }
bool clear() {
    const bool ok=psa_hash_abort(&op)==PSA_SUCCESS;
    wipe(hw,sizeof(hw)); wipe(dice,sizeof(dice)); wipe(touchDigest,sizeof(touchDigest)); wipe(committed,sizeof(committed));
    count=0; active=origin=previous=lastSample=lastPoll=0; nSamples=0; previousValid=haveSample=false;
    state=ok?IDLE:ERROR_STATE; return ok;
}
bool begin() {
    if(!clear()) return false;
    if(bvcc_seed_random(hw)!=0) return fail();
    uint8_t input[sizeof(COMMIT_TAG)-1+32];
    memcpy(input,COMMIT_TAG,sizeof(COMMIT_TAG)-1);
    memcpy(input+sizeof(COMMIT_TAG)-1,hw,32);
    size_t written=0;
    bool ok=psa_hash_compute(PSA_ALG_SHA_256,input,sizeof(input),committed,32,&written)==PSA_SUCCESS && written==32;
    wipe(input,sizeof(input)); if(!ok) return fail();
    state=DICE; return true;
}
bool commitment(uint8_t out[32]) {
    if(!out) return false;
    if(state!=DICE || count!=0) { wipe(out,32); return false; }
    memcpy(out,committed,32); return true;
}
size_t rolls() { return count; }
uint8_t lastRoll() { return count?dice[count-1]:0; }
bool addRoll(uint8_t n) {
    if(state!=DICE || count>=sizeof(dice) || n<1 || n>6) return false;
    dice[count++]=n; return true;
}
bool undoRoll() { if(state!=DICE || !count) return false; dice[--count]=0; return true; }
bool startTouch(uint64_t now) {
    if(state!=DICE || count!=sizeof(dice)) return false;
    if(psa_hash_setup(&op,PSA_ALG_SHA_256)!=PSA_SUCCESS ||
       psa_hash_update(&op,reinterpret_cast<const uint8_t*>(TOUCH_TAG),sizeof(TOUCH_TAG)-1)!=PSA_SUCCESS) return fail();
    origin=lastPoll=now; state=TOUCH; return true;
}
bool sample(bool valid, int x, int y, int z, uint64_t now) {
    if(state==COMPLETE) return true;
    if(state!=TOUCH) return false;
    if(now<lastPoll || now-origin>TOUCH_TIMEOUT) return fail();
    lastPoll=now;
    if(!valid || x<0 || x>4095 || y<0 || y>4095 || z<=0 || z>65535) { previousValid=false; return true; }
    if(haveSample && now-lastSample<MIN_GAP) return true;
    uint8_t record[14];
    be16(record,uint16_t(x)); be16(record+2,uint16_t(y)); be16(record+4,uint16_t(z)); be64(record+6,now-origin);
    const bool ok=psa_hash_update(&op,record,sizeof(record))==PSA_SUCCESS;
    wipe(record,sizeof(record)); if(!ok) return fail();
    ++nSamples; haveSample=true; lastSample=now;
    // Credit only short gaps between consecutive accepted contacts. No credit for stalls.
    if(previousValid && now-previous<=MAX_GAP) active+=now-previous;
    previous=now; previousValid=true;
    if(active>=TARGET_US && nSamples>=MIN_SAMPLES) {
        size_t written=0;
        if(psa_hash_finish(&op,touchDigest,sizeof(touchDigest),&written)!=PSA_SUCCESS || written!=sizeof(touchDigest)) return fail();
        state=COMPLETE;
    }
    return true;
}
uint64_t activeUs() { return active; }
uint32_t samples() { return nSamples; }
bool finish(uint8_t out[32]) {
    if(!out) return false;
    if(state!=COMPLETE) { wipe(out,32); return false; }
    uint8_t input[(sizeof(MIX_TAG)-1)+32+sizeof(dice)+32];
    size_t off=0;
    memcpy(input+off,MIX_TAG,sizeof(MIX_TAG)-1); off+=sizeof(MIX_TAG)-1;
    memcpy(input+off,hw,sizeof(hw)); off+=sizeof(hw);
    memcpy(input+off,dice,sizeof(dice)); off+=sizeof(dice);
    memcpy(input+off,touchDigest,sizeof(touchDigest)); off+=sizeof(touchDigest);
    size_t written=0;
    const bool ok=psa_hash_compute(PSA_ALG_SHA_256,input,off,out,32,&written)==PSA_SUCCESS && written==32;
    wipe(input,sizeof(input));
    if(!ok) { wipe(out,32); return fail(); }
    state=REVIEW; return true;
}
bool accept() {
    if(state!=REVIEW) return false;
    return clear();
}
bool discard(Reveal &out) {
    wipe(&out,sizeof(out));
    if(state!=REVIEW) return false;
    memcpy(out.hw,hw,32); memcpy(out.dice,dice,sizeof(dice)); memcpy(out.touch,touchDigest,32);
    if(!clear()) { wipe(&out,sizeof(out)); return false; }
    return true;
}
}
