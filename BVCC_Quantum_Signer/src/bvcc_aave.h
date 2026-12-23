#pragma once
// What a call to Aave V3 (Pool, WrappedTokenGateway, the wrapped native coin's variable debt
// token) does to the wallet that makes it. Mirrors BVCC_Quantum_Wallet_Web/public/aave.js, which
// explains the rules; the host tests compare the two on the same inputs. Plain C99 without
// Arduino dependencies.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { BVCC_AAVE_POOL = 1, BVCC_AAVE_GATEWAY = 2, BVCC_AAVE_DEBT = 3 } bvcc_aave_contract;

typedef enum {
    BVCC_AAVE_SUPPLY = 1,     /* tokens (or the native coin) into the Pool, for this wallet */
    BVCC_AAVE_WITHDRAW = 2,   /* supplied tokens back to this wallet */
    BVCC_AAVE_BORROW = 3,     /* a variable-rate loan to this wallet */
    BVCC_AAVE_REPAY = 4,      /* this wallet's variable-rate debt repaid */
    BVCC_AAVE_COLLATERAL = 5, /* a supplied token used as collateral, or no longer */
    BVCC_AAVE_EMODE = 6,      /* the wallet's E-Mode category */
    BVCC_AAVE_DELEGATE = 7    /* an allowance to borrow the native coin in this wallet's name */
} bvcc_aave_action;

typedef struct {
    uint8_t action;       /* bvcc_aave_action */
    uint8_t native;       /* the asset is the native coin (gateway calls) */
    uint8_t has_asset;    /* a token: SUPPLY to COLLATERAL through the Pool */
    uint8_t asset[20];
    uint8_t amount[32];   /* SUPPLY..REPAY (all ones with `all`); DELEGATE: the allowance */
    uint8_t all;          /* WITHDRAW/REPAY: everything supplied, or the whole debt */
    uint8_t sent[32];     /* the native coin sent (gateway SUPPLY and REPAY) */
    uint8_t permit;       /* carries this wallet's EIP-2612 permit */
    uint8_t with_atokens; /* REPAY: paid with the wallet's aTokens of the asset */
    uint8_t enable;       /* COLLATERAL: on */
    uint8_t compact;      /* the L2Pool form (Arbitrum One), the reserve named by its id */
    uint8_t category;     /* EMODE */
    uint8_t delegatee[20];
} bvcc_aave;

/* The bvcc_aave_contract an address is on the chain, else 0. */
int bvcc_aave_role(uint64_t chain_id, const uint8_t address[20]);

/* `data`: the call's data, selector included; `value`: the native coin sent with it; `role`: what
 * its target is (bvcc_aave_role); `self`: the calling wallet. Returns 1 and fills `out`, or 0 to refuse. */
int bvcc_aave_decode(const uint8_t *data, size_t len, const uint8_t value[32], uint64_t chain_id, uint8_t role,
                     const uint8_t self[20], bvcc_aave *out);

/* The chain's wrapped native coin variable debt token symbol ("variableDebtArbWETH"), or NULL. */
const char *bvcc_aave_debt_symbol(uint64_t chain_id);

#ifdef __cplusplus
}
#endif
