#include "bvcc_ota.h"

#include <string.h>

#include "sdkconfig.h"

// The ESP-IDF build: signatures checked on update (no secure boot yet), and the trial boot.
#if (defined(CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT) || defined(CONFIG_SECURE_BOOT)) && \
    defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) && defined(CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME)
#define BVCC_SIGNED_UPDATES 1
#else
#define BVCC_SIGNED_UPDATES 0
#endif

#if BVCC_SIGNED_UPDATES
#include <esp_app_desc.h>
#include <esp_efuse.h>
#include <esp_efuse_table.h>
#include <esp_flash_encrypt.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_secure_boot.h>
#include <esp_system.h>
#include <nvs.h>
#include <psa/crypto.h>

// The Arduino core confirms a new version at start-up unless this says the sketch will: the firmware
// confirms it only after the vault opens with the PIN (bvcc_ota::confirm).
extern "C" bool verifyRollbackLater() { return true; }

namespace bvcc_ota {
namespace {
constexpr uint32_t SECTOR = BVCC_UPDATE_SECTOR;
constexpr uint32_t MIN_SIZE = 64u * 1024u;
constexpr size_t SIG_BLOCK = 1216;
constexpr char NVS_NAMESPACE[] = "bvcc_cfg";
constexpr char ROLLBACK_KEY[] = "ota_rb";  // the ELF SHA-256 (first 8 bytes) of the last undone update

const esp_partition_t *target = nullptr;
esp_ota_handle_t handle = 0;
psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
uint32_t want = 0, got = 0;
bool open = false, checked = false;
uint8_t block[SIG_BLOCK];

void sha256(const uint8_t *p, size_t n, uint8_t out[32]) {
  size_t len = 0;
  if (psa_hash_compute(PSA_ALG_SHA_256, p, n, out, 32, &len) != PSA_SUCCESS || len != 32) memset(out, 0, 32);
}

bool runningSigned(esp_image_sig_public_key_digests_t &trusted) {
  memset(&trusted, 0, sizeof(trusted));
  return esp_secure_boot_get_signature_blocks_for_running_app(true, &trusted) == ESP_OK && trusted.num_digests > 0;
}

// The keys an update may be signed with, as ESP-IDF checks it: with secure boot, the digests burned in the
// eFuses and not revoked; without, the keys that signed the running firmware.
bool trustedKeys(esp_image_sig_public_key_digests_t &trusted) {
#ifdef CONFIG_SECURE_BOOT
  memset(&trusted, 0, sizeof(trusted));
  esp_secure_boot_key_digests_t burned;
  memset(&burned, 0, sizeof(burned));
  if (esp_secure_boot_read_key_digests(&burned) != ESP_OK) return false;
  for (unsigned i = 0; i < SOC_EFUSE_SECURE_BOOT_KEY_DIGESTS; i++) {
    if (burned.key_digests[i]) memcpy(trusted.key_digests[trusted.num_digests++], burned.key_digests[i], 32);
  }
  return trusted.num_digests > 0;
#else
  return runningSigned(trusted);
#endif
}

bool parseVersion(const char *text, unsigned v[3]) {
  char copy[sizeof(esp_app_desc_t::version) + 1] = {0};
  memcpy(copy, text, sizeof(esp_app_desc_t::version));
  return bvcc_version_parse(copy, v);
}

void closeTransfer() {
  if (open) {
    esp_ota_abort(handle);
    psa_hash_abort(&hash);
  }
  open = false;
  handle = 0;
  want = got = 0;
}
}  // namespace

bool supported() {
  esp_image_sig_public_key_digests_t trusted, own;
  return trustedKeys(trusted) && runningSigned(own);
}

const char *security() {
#ifdef CONFIG_EFUSE_VIRTUAL
  return "REHEARSAL";
#else
  if (!esp_secure_boot_enabled() || !esp_flash_encryption_enabled()) return "NONE";
  return esp_get_flash_encryption_mode() == ESP_FLASH_ENC_MODE_RELEASE ? "RELEASE" : "DEVELOPMENT";
#endif
}

bool onTrial() {
  esp_ota_img_states_t state;
  const esp_partition_t *running = esp_ota_get_running_partition();
  return running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

void confirm() { esp_ota_mark_app_valid_cancel_rollback(); }

void rollback() {
  esp_ota_mark_app_invalid_rollback_and_reboot();
  esp_restart();  // no previous version to go back to: restart this one
}

bool takeRollbackNotice(char version[32]) {
  const esp_partition_t *undone = esp_ota_get_last_invalid_partition();
  esp_app_desc_t desc;
  if (!undone || esp_ota_get_partition_description(undone, &desc) != ESP_OK) return false;
  uint64_t id = 0, seen = 0;
  memcpy(&id, desc.app_elf_sha256, sizeof(id));
  nvs_handle_t h;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  const bool fresh = nvs_get_u64(h, ROLLBACK_KEY, &seen) != ESP_OK || seen != id;
  if (fresh && nvs_set_u64(h, ROLLBACK_KEY, id) == ESP_OK) nvs_commit(h);
  nvs_close(h);
  if (!fresh) return false;
  memset(version, 0, 32);
  memcpy(version, desc.version, 31);
  return true;
}

Result begin(uint32_t size) {
  abort();
  esp_image_sig_public_key_digests_t trusted;
  if (!trustedKeys(trusted) || !runningSigned(trusted)) return UNSUPPORTED;
  target = esp_ota_get_next_update_partition(nullptr);
  if (!target) return INTERNAL;
  if (size % SECTOR || size < MIN_SIZE || size > target->size) return BAD_SIZE;
  if (psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS) return INTERNAL;
  if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
    psa_hash_abort(&hash);
    return WRITE;
  }
  open = true;
  want = size;
  got = 0;
  return OK;
}

Result write(uint32_t offset, const uint8_t *data, size_t len, uint32_t &next) {
  if (!open) return NO_TRANSFER;
  if (offset != got || len == 0 || len > BVCC_UPDATE_CHUNK || len > want - got) return BAD_SIZE;
  if (esp_ota_write(handle, data, len) != ESP_OK) { closeTransfer(); return WRITE; }
  if (psa_hash_update(&hash, data, len) != PSA_SUCCESS) { closeTransfer(); return INTERNAL; }
  got += (uint32_t)len;
  next = got;
  return OK;
}

Result finish(const uint8_t expected[32], bvcc_update_review &review) {
  if (!open) return NO_TRANSFER;
  if (got != want) { closeTransfer(); return BAD_SIZE; }
  uint8_t digest[32];
  size_t len = 0;
  const bool hashed = psa_hash_finish(&hash, digest, sizeof(digest), &len) == PSA_SUCCESS && len == 32;
  if (!hashed || memcmp(digest, expected, 32) != 0) {
    esp_ota_abort(handle);
    open = false;
    return hashed ? HASH : INTERNAL;
  }
  // ESP-IDF checks the image (headers, checksum, chip) and its signature against the running image's keys.
  const esp_err_t end = esp_ota_end(handle);
  open = false;
  if (end == ESP_ERR_OTA_VALIDATE_FAILED || end == ESP_ERR_IMAGE_INVALID) return SIGNATURE;
  if (end != ESP_OK) return INTERNAL;

  esp_app_desc_t desc;
  const esp_app_desc_t *running = esp_app_get_description();
  if (esp_ota_get_partition_description(target, &desc) != ESP_OK) return SIGNATURE;
  if (strncmp(desc.project_name, running->project_name, sizeof(desc.project_name)) != 0) return PROJECT;
  if (!parseVersion(desc.version, review.version) || !parseVersion(running->version, review.running)) return PROJECT;
  if (bvcc_version_compare(review.version, review.running) <= 0) return OLDER;

  // The signature sector follows the image: nothing else may come after it in what was sent.
  const esp_partition_pos_t pos = {target->address, target->size};
  esp_image_metadata_t meta;
  if (esp_image_get_metadata(&pos, &meta) != ESP_OK) return SIGNATURE;
  const uint32_t sigOffset = ((meta.image_len + SECTOR - 1) / SECTOR) * SECTOR;
  if (sigOffset + SECTOR != want) return BAD_SIZE;

  // The key that signed it: the first signature block whose key the board trusts.
  esp_image_sig_public_key_digests_t trusted;
  if (!trustedKeys(trusted)) return UNSUPPORTED;
  bool found = false;
  for (unsigned i = 0; i < SOC_EFUSE_SECURE_BOOT_KEY_DIGESTS && !found; i++) {
    if (esp_partition_read(target, sigOffset + i * SIG_BLOCK, block, sizeof(block)) != ESP_OK) break;
    uint8_t key[32];
    if (!bvcc_update_key_digest(block, sha256, key)) break;
    for (unsigned k = 0; k < trusted.num_digests && !found; k++) {
      if (memcmp(key, trusted.key_digests[k], 32) == 0) {
        memcpy(review.key_digest, key, 32);
        found = true;
      }
    }
  }
  memset(block, 0, sizeof(block));
  if (!found) return SIGNATURE;
  review.size = want;
  memcpy(review.sha256, digest, 32);
  checked = true;
  return OK;
}

void abort() {
  closeTransfer();
  checked = false;
}

bool active() { return open; }
uint32_t received() { return got; }
uint32_t total() { return want; }

bool install() {
  if (!checked || !target) return false;
  checked = false;
  return esp_ota_set_boot_partition(target) == ESP_OK;
}

namespace {
// The other app partition, if goBack() may boot it.
const esp_partition_t *previousApp(esp_app_desc_t &desc) {
  if (open || onTrial()) return nullptr;
  const esp_partition_t *other = esp_ota_get_next_update_partition(nullptr);
  if (!other || other == esp_ota_get_running_partition()) return nullptr;
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(other, &state) == ESP_OK &&
      (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED)) return nullptr;
  const esp_app_desc_t *running = esp_app_get_description();
  unsigned theirs[3], ours[3];
  if (esp_ota_get_partition_description(other, &desc) != ESP_OK ||
      strncmp(desc.project_name, running->project_name, sizeof(desc.project_name)) != 0 ||
      !parseVersion(desc.version, theirs) || !parseVersion(running->version, ours) ||
      bvcc_version_compare(theirs, ours) >= 0) return nullptr;
  // The whole image and its signature, as before an update boots: half an update is no version to go back to.
  const esp_partition_pos_t pos = {other->address, other->size};
  esp_image_metadata_t meta;
  if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) != ESP_OK) return nullptr;
  // esp_image_verify() may count the signature sector in image_len: take the length of the image alone.
  if (esp_image_get_metadata(&pos, &meta) != ESP_OK) return nullptr;
  const uint32_t length = ((meta.image_len + SECTOR - 1) / SECTOR) * SECTOR;
  if (length + SECTOR > other->size || esp_secure_boot_verify_signature(other->address, length) != ESP_OK) return nullptr;
  return other;
}
}  // namespace

bool previous(char version[32]) {
  esp_app_desc_t desc;
  if (!supported() || !previousApp(desc)) return false;
  memset(version, 0, 32);
  memcpy(version, desc.version, 31);
  return true;
}

bool goBack() {
  esp_app_desc_t desc;
  const esp_partition_t *other = supported() ? previousApp(desc) : nullptr;
  return other && esp_ota_set_boot_partition(other) == ESP_OK;
}

namespace {
#if CONFIG_IDF_TARGET_ESP32
const esp_efuse_desc_t **const DOWNLOAD_OFF = ESP_EFUSE_UART_DOWNLOAD_DIS;
#else
const esp_efuse_desc_t **const DOWNLOAD_OFF = ESP_EFUSE_DIS_DOWNLOAD_MODE;
#endif
}  // namespace

bool sealed() { return !strcmp(security(), "RELEASE") && esp_efuse_read_field_bit(DOWNLOAD_OFF); }

bool sealable() {
  const char *now = security();
  return supported() && !onTrial() && !sealed() && (!strcmp(now, "DEVELOPMENT") || !strcmp(now, "RELEASE"));
}

bool seal() {
  if (!sealable()) return false;
  // The download mode first: if the power fails between the two, the board still says DEVELOPMENT and can be
  // sealed again (and on the ESP32 release mode write-protects this eFuse).
  if (esp_efuse_disable_rom_download_mode() != ESP_OK || !esp_efuse_read_field_bit(DOWNLOAD_OFF)) return false;
  esp_flash_encryption_set_release_mode();
  return sealed();
}
}  // namespace bvcc_ota

#else  // the Arduino IDE build: no signature checks, so no updates

namespace bvcc_ota {
bool supported() { return false; }
const char *security() { return "NONE"; }
bool onTrial() { return false; }
void confirm() {}
void rollback() {
  for (;;) {}
}
bool takeRollbackNotice(char version[32]) {
  (void)version;
  return false;
}
Result begin(uint32_t size) {
  (void)size;
  return UNSUPPORTED;
}
Result write(uint32_t offset, const uint8_t *data, size_t len, uint32_t &next) {
  (void)offset; (void)data; (void)len; (void)next;
  return UNSUPPORTED;
}
Result finish(const uint8_t sha256[32], bvcc_update_review &review) {
  (void)sha256; (void)review;
  return UNSUPPORTED;
}
void abort() {}
bool active() { return false; }
uint32_t received() { return 0; }
uint32_t total() { return 0; }
bool install() { return false; }
bool previous(char version[32]) {
  (void)version;
  return false;
}
bool goBack() { return false; }
bool sealable() { return false; }
bool sealed() { return false; }
bool seal() { return false; }
}  // namespace bvcc_ota

#endif
