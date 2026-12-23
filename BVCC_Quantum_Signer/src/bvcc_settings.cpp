#include "bvcc_settings.h"
#include <nvs.h>
namespace bvcc_settings {
namespace {
constexpr char NAMESPACE[] = "bvcc_cfg";
constexpr char BLIND_KEY[] = "blind";
constexpr char BLIND_TYPED_KEY[] = "blind712";
bool readFlag(const char *key) {
  nvs_handle_t h;
  if (nvs_open(NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;
  uint8_t v = 0;
  const esp_err_t e = nvs_get_u8(h, key, &v);
  nvs_close(h);
  return e == ESP_OK && v == 1;
}
bool writeFlag(const char *key, bool enabled) {
  nvs_handle_t h;
  if (nvs_open(NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return false;
  esp_err_t e = nvs_set_u8(h, key, enabled ? 1 : 0);
  if (e == ESP_OK) e = nvs_commit(h);
  nvs_close(h);
  return e == ESP_OK && readFlag(key) == enabled;
}
}
bool blindSigning() { return readFlag(BLIND_KEY); }
bool setBlindSigning(bool enabled) { return writeFlag(BLIND_KEY, enabled); }
bool blindTypedData() { return readFlag(BLIND_TYPED_KEY); }
bool setBlindTypedData(bool enabled) { return writeFlag(BLIND_TYPED_KEY, enabled); }
}
