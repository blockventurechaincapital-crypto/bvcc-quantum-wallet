#include "bvcc_vault.h"
#include <psa/crypto.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <string.h>
extern "C" int bvcc_seed_random(uint8_t seed[32]);
extern "C" int bvcc_rng_status(void);
namespace bvcc_vault {
namespace {
constexpr uint8_t LABEL[]="BVCC-VAULT-v1";
constexpr size_t LABEL_N=sizeof(LABEL)-1, COST=LABEL_N, SALT=COST+4, NONCE=SALT+32,
 AAD=NONCE+12, CT=AAD, ATTEMPTS=CT+48, SIZE=ATTEMPTS+1;
using Record=uint8_t[SIZE];
void wipe(void *ptr,size_t n) { volatile uint8_t *p=(volatile uint8_t*)ptr; while(n--) *p++=0; }
void header(Record &r,uint32_t rounds) {
 memcpy(r,LABEL,LABEL_N);
 for(size_t i=0;i<4;i++) r[COST+i]=(uint8_t)(rounds>>(24-8*i));
}
uint32_t rounds(const Record &r) { uint32_t v=0; for(size_t i=0;i<4;i++) v=(v<<8)|r[COST+i]; return v; }
bool validPin(const char *p) { for(size_t i=0;i<PIN_DIGITS;i++) if(p[i]<'0'||p[i]>'9') return false; return true; }
// PSA transient key; always abort operation and destroy key after use.
psa_status_t crypt(bool encrypt, Record &r,const char *pin,uint8_t seed[32]) {
 uint8_t key[32]={0}, out[48]={0}; size_t written=0;
 psa_key_derivation_operation_t op=PSA_KEY_DERIVATION_OPERATION_INIT;
 psa_key_attributes_t attr=PSA_KEY_ATTRIBUTES_INIT; psa_key_id_t id=0;
 psa_status_t rc=psa_key_derivation_setup(&op,PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256));
 if(rc==PSA_SUCCESS) rc=psa_key_derivation_input_integer(&op,PSA_KEY_DERIVATION_INPUT_COST,rounds(r));
 if(rc==PSA_SUCCESS) rc=psa_key_derivation_input_bytes(&op,PSA_KEY_DERIVATION_INPUT_SALT,r+SALT,32);
 if(rc==PSA_SUCCESS) rc=psa_key_derivation_input_bytes(&op,PSA_KEY_DERIVATION_INPUT_PASSWORD,(const uint8_t*)pin,PIN_DIGITS);
 if(rc==PSA_SUCCESS) rc=psa_key_derivation_output_bytes(&op,key,sizeof(key));
 psa_status_t cleanup=psa_key_derivation_abort(&op); if(cleanup!=PSA_SUCCESS) rc=cleanup;
 if(rc==PSA_SUCCESS) {
  psa_set_key_type(&attr,PSA_KEY_TYPE_AES); psa_set_key_bits(&attr,256);
  psa_set_key_usage_flags(&attr,encrypt?PSA_KEY_USAGE_ENCRYPT:PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attr,PSA_ALG_GCM); rc=psa_import_key(&attr,key,sizeof(key),&id);
 }
 wipe(key,sizeof(key)); psa_reset_key_attributes(&attr);
 if(rc==PSA_SUCCESS) {
  if(encrypt) rc=psa_aead_encrypt(id,PSA_ALG_GCM,r+NONCE,12,r,AAD,seed,32,out,sizeof(out),&written);
  else rc=psa_aead_decrypt(id,PSA_ALG_GCM,r+NONCE,12,r,AAD,r+CT,48,out,sizeof(out),&written);
 }
 if(id) { cleanup=psa_destroy_key(id); if(cleanup!=PSA_SUCCESS) rc=cleanup; }
 if(rc==PSA_SUCCESS && written!=(encrypt?48:32)) rc=PSA_ERROR_GENERIC_ERROR;
 if(rc==PSA_SUCCESS) { if(encrypt) memcpy(r+CT,out,48); else memcpy(seed,out,32); }
 else if(!encrypt) wipe(seed,32);
 wipe(out,sizeof(out)); return rc;
}
Result read(Record &r) {
 nvs_handle_t h; esp_err_t e=nvs_open("bvcc_vault",NVS_READONLY,&h);
 if(e==ESP_ERR_NVS_NOT_FOUND) return EMPTY;
 if(e!=ESP_OK) return ERROR_STATE;
 size_t n=sizeof(r); e=nvs_get_blob(h,"seed_v1",r,&n); nvs_close(h);
 if(e==ESP_ERR_NVS_NOT_FOUND) return EMPTY;
 if(e!=ESP_OK || n!=sizeof(r) || memcmp(r,LABEL,LABEL_N)!=0 || rounds(r)!=KDF_ROUNDS || r[ATTEMPTS]>MAX_ATTEMPTS) return ERROR_STATE;
 return OK;
}
bool write(const Record &r) {
 nvs_handle_t h; if(nvs_open("bvcc_vault",NVS_READWRITE,&h)!=ESP_OK) return false;
 esp_err_t e=nvs_set_blob(h,"seed_v1",r,sizeof(r)); if(e==ESP_OK) e=nvs_commit(h); nvs_close(h);
 Record check={}; bool ok=e==ESP_OK && read(check)==OK && memcmp(r,check,sizeof(r))==0;
 wipe(check,sizeof(check)); return ok;
}
}
bool selftest() {
 Record r={}; uint8_t seed[32], restored[32]={0}; header(r,2);
 for(size_t i=0;i<32;i++) { r[SALT+i]=(uint8_t)i; seed[i]=(uint8_t)(64+i); }
 for(size_t i=0;i<12;i++) r[NONCE+i]=(uint8_t)(32+i);
 static const uint8_t expected[48]={0x5f,0x69,0x1c,0x5d,0xaf,0x69,0x94,0x61,0x28,0xc5,0x37,0xc4,0x70,0x18,0x42,0x4c,0x46,0x3e,0xb3,0x9b,0xc0,0x6e,0x3e,0xf6,0x57,0xd4,0xcb,0xe4,0xf4,0xca,0x57,0x8b,0xa9,0x83,0xf8,0xaa,0xb2,0xf2,0x8d,0x70,0x6e,0xa2,0xb3,0x9a,0xba,0x7a,0x9c,0xe1};
 bool ok=crypt(true,r,"12345678",seed)==PSA_SUCCESS && memcmp(r+CT,expected,48)==0;
 ok=ok && crypt(false,r,"12345678",restored)==PSA_SUCCESS && memcmp(seed,restored,32)==0;
 r[CT]^=1; ok=ok && crypt(false,r,"12345678",restored)==PSA_ERROR_INVALID_SIGNATURE;
 wipe(seed,sizeof(seed)); wipe(restored,sizeof(restored)); wipe(r,sizeof(r)); return ok;
}
bool erase() {
 esp_err_t e=nvs_flash_erase();
 if(e==ESP_OK) e=nvs_flash_init();
 Record r={}; Result rc=e==ESP_OK?read(r):ERROR_STATE; wipe(r,sizeof(r));
 return rc==EMPTY;
}
Result status(uint8_t &remaining) {
 remaining=0; Record r={}; Result rc=read(r);
 if(rc==OK) { remaining=r[ATTEMPTS]; if(!remaining) rc=erase()?ERASED:ERROR_STATE; }
 wipe(r,sizeof(r)); return rc;
}
Result create(const uint8_t seed[32],const char *pin) {
 if(!validPin(pin) || bvcc_rng_status()!=2) return ERROR_STATE;
 Record r={}; if(read(r)!=EMPTY) { wipe(r,sizeof(r)); return ERROR_STATE; }
 uint8_t tmp[32]={0}, plain[32]={0}; header(r,KDF_ROUNDS); r[ATTEMPTS]=MAX_ATTEMPTS;
 bool ok=bvcc_seed_random(r+SALT)==0 && bvcc_seed_random(tmp)==0;
 if(ok) { memcpy(r+NONCE,tmp,12); memcpy(plain,seed,32); ok=crypt(true,r,pin,plain)==PSA_SUCCESS && write(r); }
 wipe(tmp,sizeof(tmp)); wipe(plain,sizeof(plain)); wipe(r,sizeof(r)); return ok?OK:ERROR_STATE;
}
Result unlock(const char *pin,uint8_t seed[32],uint8_t &remaining) {
 wipe(seed,32); remaining=0; if(!validPin(pin)||bvcc_rng_status()!=2) return ERROR_STATE;
 Record r={}; Result rc=read(r);
 if(rc!=OK) { wipe(r,sizeof(r)); return ERROR_STATE; }
 if(!r[ATTEMPTS]) { wipe(r,sizeof(r)); return erase()?ERASED:ERROR_STATE; }
 --r[ATTEMPTS]; remaining=r[ATTEMPTS];
 // Commit before testing PIN, so ordinary power cycling cannot refund an attempt.
 if(!write(r)) { wipe(r,sizeof(r)); return ERROR_STATE; }
 psa_status_t p=crypt(false,r,pin,seed);
 if(p==PSA_SUCCESS) {
  r[ATTEMPTS]=MAX_ATTEMPTS;
  if(write(r)) { remaining=MAX_ATTEMPTS; rc=OK; } else rc=ERROR_STATE;
 } else if(p==PSA_ERROR_INVALID_SIGNATURE) rc=remaining?INVALID_PIN:(erase()?ERASED:ERROR_STATE);
 else rc=ERROR_STATE;
 if(rc!=OK) wipe(seed,32);
 wipe(r,sizeof(r)); return rc;
}
}
