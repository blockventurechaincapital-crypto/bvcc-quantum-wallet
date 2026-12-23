#pragma once
// Firmware updates over USB (firmware 1.4.0): the parts that run on a PC too (host tests).
// The images themselves are checked by ESP-IDF (src/bvcc_ota.cpp): signed with RSA-3072 in the
// Secure Boot V2 format, by a key of the running firmware.
#include <stddef.h>
#include <stdint.h>

#include "bvcc_eth.h"  /* bvcc_row, BVCC_SCREEN_ROWS */

#ifdef __cplusplus
extern "C" {
#endif

#define BVCC_UPDATE_SECTOR 4096u  /* a signed image is whole sectors; the last one holds the signature */
#define BVCC_UPDATE_CHUNK 4096u   /* at most this many bytes in one UPDATE_DATA line */

/* Standard base64 (A-Z a-z 0-9 + /, '=' padding, no spaces). Returns the number of bytes written, or -1
 * if the text is empty, is not canonical base64 or decodes to more than `cap` bytes. */
long bvcc_base64_decode(const char *in, size_t len, uint8_t *out, size_t cap);

/* "MAJOR.MINOR.PATCH", each 0 to 65535 without leading zeros or signs. Returns 1 and fills v, or 0. */
int bvcc_version_parse(const char *s, unsigned v[3]);

/* Negative, 0 or positive as `a` is older than, the same as or newer than `b`. */
int bvcc_version_compare(const unsigned a[3], const unsigned b[3]);

/* The SHA-256 of the public key in a Secure Boot V2 RSA signature block (its bytes 36 to 812), the
 * digest espsecure and the eFuses use for the key. `block` is the start of the image's last sector.
 * Returns 1, or 0 when the block is not a version 2 RSA signature block. `sha256` is the caller's. */
int bvcc_update_key_digest(const uint8_t block[1216], void (*sha256)(const uint8_t *, size_t, uint8_t[32]),
                           uint8_t digest[32]);

/* What the UPDATE FIRMWARE screen shows, all of it checked on the device first. */
typedef struct {
    unsigned version[3];         /* the new image's version (its app description) */
    unsigned running[3];         /* the version running now */
    uint32_t size;               /* bytes received: the image and its signature sector */
    uint8_t sha256[32];          /* SHA-256 of those bytes, as the dashboard and the release list it */
    uint8_t key_digest[32];      /* the signing key (bvcc_update_key_digest) */
} bvcc_update_review;

/* The name of a signing key BVCC publishes, or NULL. `test` is set for the test key. */
const char *bvcc_update_key_name(const uint8_t digest[32], int *test);

/* The rows of the UPDATE FIRMWARE screen, exactly as update.js updateRows() gives them.
 * Returns the number of rows (at most BVCC_SCREEN_ROWS). */
unsigned bvcc_update_rows(const bvcc_update_review *review, bvcc_row rows[BVCC_SCREEN_ROWS]);

#ifdef __cplusplus
}
#endif
