#pragma once
// What a call to one of Uniswap's position managers (v4 PositionManager, v3
// NonfungiblePositionManager) does to the wallet that makes it, and the prices of a range.
// Mirrors BVCC_Quantum_Wallet_Web/public/positions.js, which explains the rules; the host tests
// compare the two on the same inputs. Plain C99 without Arduino dependencies.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BVCC_POS_MINT = 1,     /* a new position */
    BVCC_POS_INCREASE = 2, /* more liquidity in a position */
    BVCC_POS_DECREASE = 3, /* liquidity out of a position */
    BVCC_POS_COLLECT = 4,  /* the fees of a position */
    BVCC_POS_BURN = 5      /* a position closed (its NFT burned) */
} bvcc_position_action;

#define BVCC_POS_DYNAMIC_FEE 0x800000u

typedef struct {
    uint8_t version;          /* 4 or 3 */
    uint8_t action;           /* bvcc_position_action */
    uint8_t has_token_id;
    uint8_t token_id[32];
    uint8_t has_currencies;   /* currencies known, in pool order (zero: the native coin) */
    uint8_t currencies[2][20];
    uint32_t fee;             /* MINT: pool fee, ppm (v4: BVCC_POS_DYNAMIC_FEE for dynamic) */
    int32_t tick_spacing;     /* MINT, v4 */
    uint8_t hooks[20];        /* MINT, v4 */
    int32_t tick_lower, tick_upper; /* MINT */
    uint8_t has_init;         /* v4 multicall creates the pool at this square root price */
    uint8_t init_sqrt_price[32];
    uint8_t has_liquidity;
    uint8_t liquidity[32];
    uint8_t has_pay;          /* MINT/INCREASE: the most each currency costs */
    uint8_t pay[2][32];
    uint8_t has_receive;      /* DECREASE/BURN (and v4 COLLECT): the least each currency pays */
    uint8_t receive[2][32];
    uint8_t has_sweep_mins;   /* v3 collected into the manager: the minimums unwrapped and swept */
    uint8_t sweep_mins[2][32];
    uint8_t refund;           /* the unused ETH comes back (SWEEP / refundETH) */
    uint8_t permit;           /* carries this wallet's Permit2 permit for the manager */
    uint8_t burns;            /* the position NFT is burned */
    uint8_t collects;         /* v3: the owed tokens and fees are collected */
    uint8_t unwraps;          /* v3: collected WETH is paid as the native coin */
    uint8_t raw;              /* v3: the call names no currency of the position */
    uint16_t hook_data_bytes;
} bvcc_position;

/* `data`: the call's data, selector included; `value`: the native coin sent with it;
 * `version`: 4 or 3, from its target; `self`: the calling wallet; `manager`: the target;
 * `weth`: the chain's wrapped native coin. Returns 1 and fills `out`, or 0 to refuse. */
int bvcc_positions_decode(const uint8_t *data, size_t len, const uint8_t value[32], uint8_t version,
                          const uint8_t self[20], const uint8_t manager[20], const uint8_t weth[20],
                          bvcc_position *out);

/* TickMath.getSqrtPriceAtTick: the Q64.96 square root price, big-endian. 0 if out of range. */
int bvcc_positions_sqrt_at_tick(int32_t tick, uint8_t out[32]);

/* The price of currency0 in currency1 at a square root price, 6 significant digits (positions.js
 * formatSqrtPrice). Returns the length written, or -1. */
int bvcc_positions_format_price(const uint8_t sqrt_price[32], unsigned decimals0, unsigned decimals1,
                                char *out, size_t cap);

/* The ticks nearest the ends of the price scale that `tick_spacing` allows. */
void bvcc_positions_usable_ticks(int32_t tick_spacing, int32_t *min_tick, int32_t *max_tick);

#ifdef __cplusplus
}
#endif
