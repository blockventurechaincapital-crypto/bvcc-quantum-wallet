#pragma once
#include <stdint.h>
#include <stddef.h>
namespace bvcc_vault {
constexpr size_t PIN_DIGITS=8;
constexpr uint8_t MAX_ATTEMPTS=5;
// PBKDF2-HMAC-SHA256 rounds. An unlock takes about 14 s on the ESP32, so the firmware keeps
// 100,000 (more rounds would make every unlock slower still).
constexpr uint32_t KDF_ROUNDS=100000;
// Only the application loop may call these functions.
// ERASED: the last attempt failed (or none was left), so the vault was erased: the
// device holds no key and only the 24 recovery words can restore it.
enum Result { OK, EMPTY, INVALID_PIN, ERASED, ERROR_STATE };
bool selftest();
Result status(uint8_t &remaining);
Result create(const uint8_t seed[32], const char pin[PIN_DIGITS]);
Result unlock(const char pin[PIN_DIGITS], uint8_t seed[32], uint8_t &remaining);
// Erases the whole default NVS partition (every stored copy of the vault record, since
// NVS keeps old entries until it recycles a page) and reinitializes it. True when the
// vault reads as EMPTY afterwards.
bool erase();
}
