#pragma once
// What a call to Uniswap's Universal Router 2.1.2 can do to the wallet that makes it.
// Mirrors BVCC_Quantum_Wallet_Web/public/router.js, which explains the rules; the host tests
// compare the two on the same inputs. Plain C99 without Arduino dependencies.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t token_in[20];       /* zero: the chain's native coin */
    uint8_t token_out[20];
    uint8_t amount_in[32];      /* at most this leaves the wallet */
    uint8_t amount_out_min[32]; /* at least this reaches it, or the call reverts */
    uint32_t app_fee_ppm;       /* what the app keeps of the output, parts per million */
    uint8_t exact_out;          /* amount_in is a limit, not the amount */
    uint8_t permit;             /* carries a Permit2 permit of this wallet for this router */
} bvcc_router_swap;

/* `data`: the call's data, selector included; `value`: the native coin sent with it; `self`: the
 * calling wallet; `weth`: the chain's wrapped coin; `router`: the contract called. Returns 1 and
 * fills `out`, or 0 for anything it cannot bound. */
int bvcc_router_decode(const uint8_t *data, size_t len, const uint8_t value[32], const uint8_t self[20],
                       const uint8_t weth[20], const uint8_t router[20], bvcc_router_swap *out);

#ifdef __cplusplus
}
#endif
