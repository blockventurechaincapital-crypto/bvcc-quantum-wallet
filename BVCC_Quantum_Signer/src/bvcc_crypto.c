#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <psa/crypto.h>
#include "esp_random.h"
#include "bootloader_random.h"
#include "mldsa/mldsa_native.h"

/* Single application-task owner, as in v0.4a. Not a general thread-safe API.
 * State is software bookkeeping, not a physical sensor of the entropy source.
 * These are output sanity checks, not SP 800-90B source health tests. */
enum { RNG_FAULT = -1, RNG_UNINITIALIZED = 0, RNG_ENABLED = 1, RNG_READY = 2 };
static int rng_state = RNG_UNINITIALIZED;
static uint8_t previous_digest[32];
static int have_previous;

static void secure_wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

static void latch_fault(void)
{
    rng_state = RNG_FAULT;
    secure_wipe(previous_digest, sizeof(previous_digest));
    have_previous = 0;
}

void bvcc_rng_init(void)
{
    if (rng_state != RNG_UNINITIALIZED) return;
    bootloader_random_enable();
    rng_state = RNG_ENABLED;
}

int bvcc_rng_status(void) { return rng_state; }

/* Generate full 32-byte blocks even for a shorter request. Retain only the
 * SHA-256 digest of the last accepted block, never its raw secret bytes. */
static int fill_checked(uint8_t *out, size_t n)
{
    uint8_t block[32] = {0}, digest[32] = {0};
    size_t off = 0;
    while (off < n) {
        uint8_t diff = 0;
        size_t written = 0;
        esp_fill_random(block, sizeof(block));
        for (size_t i = 1; i < sizeof(block); ++i) diff |= block[i] ^ block[0];
        if (!diff ||
            psa_hash_compute(PSA_ALG_SHA_256, block, sizeof(block), digest,
                             sizeof(digest), &written) != PSA_SUCCESS ||
            written != sizeof(digest) ||
            (have_previous && memcmp(previous_digest, digest, sizeof(digest)) == 0)) {
            latch_fault();
            secure_wipe(out, n);
            secure_wipe(block, sizeof(block));
            secure_wipe(digest, sizeof(digest));
            return -1;
        }
        memcpy(previous_digest, digest, sizeof(digest));
        have_previous = 1;
        size_t take = n - off < sizeof(block) ? n - off : sizeof(block);
        memcpy(out + off, block, take);
        off += take;
        secure_wipe(block, sizeof(block));
        secure_wipe(digest, sizeof(digest));
    }
    return 0;
}

/* Must follow psa_crypto_init(). Consume and discard two checked blocks. */
int bvcc_rng_selftest(void)
{
    if (rng_state == RNG_READY) return 0;
    if (rng_state != RNG_ENABLED) return -1;
    uint8_t test[64] = {0};
    int rc = fill_checked(test, sizeof(test));
    secure_wipe(test, sizeof(test));
    if (rc != 0) return -1;
    rng_state = RNG_READY;
    return 0;
}

int randombytes(uint8_t *out, size_t outlen)
{
    if (outlen && !out) return -1;
    if (rng_state != RNG_READY) {
        if (outlen) secure_wipe(out, outlen);
        return -1;
    }
    return fill_checked(out, outlen);
}

int bvcc_keygen(uint8_t *pk, uint8_t *sk)
{
    if (rng_state != RNG_READY) return -1;
    return mldsa_keypair(pk, sk);
}

int bvcc_sign(
    uint8_t *sig,
    const uint8_t *msg,
    size_t len,
    const uint8_t *context,
    size_t context_len,
    const uint8_t *sk)
{
    if (rng_state != RNG_READY) return -1;
    return mldsa_signature(sig, msg, len, context, context_len, sk);
}

int bvcc_verify(
    const uint8_t *sig,
    const uint8_t *msg,
    size_t len,
    const uint8_t *context,
    size_t context_len,
    const uint8_t *pk)
{
    return mldsa_verify(sig, msg, len, context, context_len, pk);
}
