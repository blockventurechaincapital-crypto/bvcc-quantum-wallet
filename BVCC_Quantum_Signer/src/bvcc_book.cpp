#include "bvcc_book.h"
#include <psa/crypto.h>
#include <nvs.h>
#include <string.h>
extern "C" int bvcc_seed_random(uint8_t seed[32]);
namespace bvcc_book {
namespace {
constexpr char NAMESPACE[] = "bvcc_book";
constexpr char KEY[] = "book_v1";
constexpr uint8_t LABEL[] = "BVCC-BOOK-v1";
constexpr uint8_t KDF_LABEL[] = "BVCC-QW-CONTACTS-v1";
constexpr size_t LABEL_N = sizeof(LABEL) - 1, NONCE = LABEL_N, CT = NONCE + 12, TAG = 16;
constexpr size_t RECORD_MAX = CT + BVCC_CONTACTS_BLOB_MAX + TAG;
void wipe(void *ptr, size_t n) { volatile uint8_t *p = (volatile uint8_t *)ptr; while (n--) *p++ = 0; }

// AES-256-GCM with the key derived from the private key; PSA transient key, destroyed after use.
psa_status_t crypt(bool encrypt, const uint8_t *sk, size_t skLen, const uint8_t nonce[12], const uint8_t *in, size_t inLen,
                   uint8_t *out, size_t outCap, size_t &written) {
  uint8_t key[32] = {0};
  size_t keyLen = 0;
  written = 0;
  psa_hash_operation_t h = PSA_HASH_OPERATION_INIT;
  psa_status_t rc = psa_hash_setup(&h, PSA_ALG_SHA_256);
  if (rc == PSA_SUCCESS) rc = psa_hash_update(&h, KDF_LABEL, sizeof(KDF_LABEL) - 1);
  if (rc == PSA_SUCCESS) rc = psa_hash_update(&h, sk, skLen);
  if (rc == PSA_SUCCESS) rc = psa_hash_finish(&h, key, sizeof(key), &keyLen);
  psa_status_t cleanup = psa_hash_abort(&h);
  if (rc == PSA_SUCCESS && cleanup != PSA_SUCCESS) rc = cleanup;
  if (rc == PSA_SUCCESS && keyLen != sizeof(key)) rc = PSA_ERROR_GENERIC_ERROR;
  psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
  psa_key_id_t id = 0;
  if (rc == PSA_SUCCESS) {
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES); psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);
    rc = psa_import_key(&attr, key, sizeof(key), &id);
  }
  wipe(key, sizeof(key)); psa_reset_key_attributes(&attr);
  if (rc == PSA_SUCCESS) {
    if (encrypt) rc = psa_aead_encrypt(id, PSA_ALG_GCM, nonce, 12, LABEL, LABEL_N, in, inLen, out, outCap, &written);
    else rc = psa_aead_decrypt(id, PSA_ALG_GCM, nonce, 12, LABEL, LABEL_N, in, inLen, out, outCap, &written);
  }
  if (id) { cleanup = psa_destroy_key(id); if (cleanup != PSA_SUCCESS) rc = cleanup; }
  if (rc != PSA_SUCCESS) { wipe(out, outCap); written = 0; }
  return rc;
}

// Reads the record. EMPTY when there is none.
Result read(uint8_t *record, size_t &n) {
  nvs_handle_t h;
  esp_err_t e = nvs_open(NAMESPACE, NVS_READONLY, &h);
  if (e == ESP_ERR_NVS_NOT_FOUND) return EMPTY;
  if (e != ESP_OK) return ERROR_STATE;
  n = RECORD_MAX;
  e = nvs_get_blob(h, KEY, record, &n);
  nvs_close(h);
  if (e == ESP_ERR_NVS_NOT_FOUND) return EMPTY;
  if (e != ESP_OK) return ERROR_STATE;
  return OK;
}
}  // namespace

Result load(const uint8_t *secretKey, size_t secretKeyLen, bvcc_contact list[BVCC_CONTACTS_MAX], unsigned &count) {
  static uint8_t record[RECORD_MAX], plain[BVCC_CONTACTS_BLOB_MAX];
  count = 0;
  memset(list, 0, BVCC_CONTACTS_MAX * sizeof(bvcc_contact));
  size_t n = 0, written = 0;
  Result r = read(record, n);
  if (r == OK) {
    if (n < CT + TAG + 2 || n > RECORD_MAX || memcmp(record, LABEL, LABEL_N) != 0 ||
        crypt(false, secretKey, secretKeyLen, record + NONCE, record + CT, n - CT, plain, sizeof(plain), written) != PSA_SUCCESS ||
        !bvcc_contacts_decode(plain, written, list, &count)) {
      r = INVALID;
      count = 0;
    }
  }
  wipe(record, sizeof(record)); wipe(plain, sizeof(plain));
  return r;
}

bool save(const uint8_t *secretKey, size_t secretKeyLen, const bvcc_contact *list, unsigned count) {
  static uint8_t record[RECORD_MAX], plain[BVCC_CONTACTS_BLOB_MAX], check[RECORD_MAX];
  nvs_handle_t h;
  if (nvs_open(NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  bool ok = false;
  if (count == 0) {
    esp_err_t e = nvs_erase_key(h, KEY);
    if (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) e = nvs_commit(h);
    nvs_close(h);
    size_t n = 0;
    return e == ESP_OK && read(check, n) == EMPTY;
  }
  uint8_t random[32];
  size_t written = 0, n = 0;
  const size_t len = bvcc_contacts_encode(list, count, plain, sizeof(plain));
  if (len && bvcc_seed_random(random) == 0) {
    memcpy(record, LABEL, LABEL_N);
    memcpy(record + NONCE, random, 12);
    ok = crypt(true, secretKey, secretKeyLen, record + NONCE, plain, len, record + CT, RECORD_MAX - CT, written) == PSA_SUCCESS &&
         written == len + TAG;
  }
  if (ok) {
    esp_err_t e = nvs_set_blob(h, KEY, record, CT + written);
    if (e == ESP_OK) e = nvs_commit(h);
    ok = e == ESP_OK;
  }
  nvs_close(h);
  ok = ok && read(check, n) == OK && n == CT + written && memcmp(check, record, n) == 0;
  wipe(random, sizeof(random)); wipe(record, sizeof(record)); wipe(plain, sizeof(plain)); wipe(check, sizeof(check));
  return ok;
}
}  // namespace bvcc_book
