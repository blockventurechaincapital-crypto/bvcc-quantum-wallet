#include <stdint.h>
#include <stddef.h>
#include "mldsa/mldsa_native.h"
int randombytes(uint8_t *out, size_t outlen);
int bvcc_rng_status(void);
int bvcc_seed_random(uint8_t seed[32]) { return randombytes(seed, 32); }
int bvcc_keygen_seed(uint8_t *pk, uint8_t *sk, const uint8_t seed[32]) {
    if (bvcc_rng_status() != 2) return -1;
    return mldsa_keypair_internal(pk, sk, seed);
}
