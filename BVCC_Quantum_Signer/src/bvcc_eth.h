#pragma once
// BVCC Quantum Wallet: Ethereum encodings the device checks before it signs.
// Plain C99 without Arduino dependencies, so BVCC_Quantum_Signer_HostTests can run
// the same code on a PC against vectors from the reference encoder
// (BVCC_Quantum_Wallet_Web/public/eth.js), which `forge test` checks against the
// contracts and EntryPoint v0.9. It covers wallet bindings, UserOperations (batches of up
// to four calls: native sends, ERC-20 transfer/approve, Uniswap exactInputSingle, Permit2 approve and
// Universal Router swaps (bvcc_router.h), and blind
// calls when the user enables them; callData up to 8 KB) with the protocol fee of the pinned
// account logic, the device's own wallet address, ERC-1271 / ERC-7739 personal_sign messages
// and permits for dApps, network and token logos beside the rows that name them (from a table
// keyed by chain and address, like the token names), and the five mainnets of the dashboard
// (Ethereum, Arbitrum One, Base, BNB Chain, Polygon).
#include <stddef.h>
#include <stdint.h>

#include "bvcc_aave.h"
#include "bvcc_contacts.h"
#include "bvcc_positions.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BVCC_ETH_MAX_CALL_DATA 8192u
#define BVCC_UOP_HEADER_BYTES 204u
#define BVCC_UOP_MAX_BYTES (BVCC_UOP_HEADER_BYTES + BVCC_ETH_MAX_CALL_DATA)
#define BVCC_QW_CONTEXT_BYTES 10u
#define BVCC_MAX_CALLS 4u
#define BVCC_ROW_CHARS 46u /* characters per screen row (size-1 font) */

/* FIPS 204 context of every on-chain signature: ASCII "BVCC-QW-v1". */
extern const uint8_t BVCC_QW_CONTEXT[BVCC_QW_CONTEXT_BYTES];
/* EntryPoint v0.9, the only EntryPoint the device signs for. */
extern const uint8_t BVCC_ENTRY_POINT_V09[20];

typedef struct {
    uint64_t state[25];
    size_t pos;
} bvcc_keccak_ctx;

void bvcc_keccak256_init(bvcc_keccak_ctx *ctx);
void bvcc_keccak256_update(bvcc_keccak_ctx *ctx, const uint8_t *data, size_t len);
void bvcc_keccak256_final(bvcc_keccak_ctx *ctx, uint8_t out[32]);
void bvcc_keccak256(const uint8_t *data, size_t len, uint8_t out[32]);

/* Known-answer tests run at boot. Returns 1 when every check passes. */
int bvcc_eth_selftest(void);

/* EIP-55 mixed-case address: "0x" + 40 characters + NUL. */
void bvcc_eth_checksum(const uint8_t address[20], char out[43]);

/* OpenZeppelin Clones.predictDeterministicAddress (ERC-1167, CREATE2). */
void bvcc_eth_clone_address(const uint8_t factory[20], const uint8_t implementation[20], const uint8_t salt[32],
                            uint8_t out[20]);

/* The device's wallet: the clone of the pinned 1.0 logic by the 1.0 factory (the project's
 * deployer as admin), salted with keccak256 of the public key. The same address on every
 * chain where that factory exists. */
void bvcc_eth_wallet_address(const uint8_t public_key_hash[32], uint8_t out[20]);

/* keccak256(abi.encode(BINDING_TYPEHASH, wallet, publicKeyHash)) */
void bvcc_eth_binding_digest(const uint8_t wallet[20], const uint8_t public_key_hash[32], uint8_t out[32]);

/* Account logic the device signs for, with the one factory that deploys its wallets: returns
 * 1 and the version (7, 8 or 10) and fee (parts per million) when the pair is pinned. Pass
 * chain_id 0 for a binding (no chain). Test pairs are accepted on chain 31337 only, never in
 * a binding. */
int bvcc_eth_account_logic(const uint8_t implementation[20], const uint8_t factory[20], uint64_t chain_id,
                           uint8_t *version, uint32_t *fee_ppm);

typedef enum {
    BVCC_UOP_OK = 0,
    BVCC_UOP_FORMAT = 1,        /* wrong length or layout */
    BVCC_UOP_CHAIN = 2,         /* chain other than 31337 or 421614 */
    BVCC_UOP_ENTRY_POINT = 3,   /* EntryPoint other than v0.9 */
    BVCC_UOP_CALL = 4,          /* a call the device cannot display (see bvcc_call_kind) */
    BVCC_UOP_GAS = 5,           /* a gas limit or preVerificationGas of 2^64 or more */
    BVCC_UOP_NONCE = 6,         /* nonce key other than 0 */
    BVCC_UOP_EXPIRY = 7,        /* validUntil of 0 */
    BVCC_UOP_IMPLEMENTATION = 8, /* account logic and factory not a pinned pair */
    BVCC_UOP_TYPED = 9,          /* typed data other than Permit2 PermitSingle and EIP-2612 Permit */
    BVCC_UOP_BLIND_TYPED = 10    /* typed data the device does not decode, while BLIND TYPED DATA is off */
} bvcc_uop_status;

typedef enum {
    BVCC_CALL_NATIVE = 1,   /* ETH to an address, no data */
    BVCC_CALL_TRANSFER = 2, /* ERC-20 transfer(to, amount) */
    BVCC_CALL_APPROVE = 3,  /* ERC-20 approve(spender, amount) */
    BVCC_CALL_SWAP = 4,     /* Uniswap SwapRouter02 exactInputSingle between two known tokens */
    BVCC_CALL_BLIND = 5,    /* any other call, shown undecoded, only with blind signing on */
    BVCC_CALL_PERMIT2 = 6,  /* Permit2 approve(token, spender, amount, expiration) */
    BVCC_CALL_ROUTER = 7,   /* Uniswap Universal Router swap, bounded by bvcc_router.c */
    BVCC_CALL_POSITION = 8, /* Uniswap v4/v3 position manager call, bounded by bvcc_positions.c */
    BVCC_CALL_AAVE = 9      /* Aave V3 Pool, gateway or debt token call, bounded by bvcc_aave.c */
} bvcc_call_kind;

typedef struct {
    uint8_t kind;               /* bvcc_call_kind */
    int16_t token;              /* known-token index of the token (SWAP: tokenIn), -1 if unknown */
    int16_t token_out;          /* SWAP: known-token index of tokenOut */
    uint8_t native_in;          /* SWAP paid with ETH (value equals the WETH input) */
    uint8_t target[20];         /* contract or recipient called */
    uint8_t party[20];          /* NATIVE/TRANSFER: recipient; APPROVE: spender; SWAP: recipient */
    uint8_t amount[32];         /* NATIVE: value; TRANSFER/APPROVE: amount; SWAP: amountIn */
    uint8_t amount_out_min[32]; /* SWAP: amountOutMinimum */
    uint8_t fee[32];            /* protocol fee: NATIVE/TRANSFER exact, SWAP on the minimum output */
    uint8_t net[32];            /* NATIVE: amount - fee (recipient gets); TRANSFER: amount + fee (debited) */
    uint32_t pool_fee;          /* SWAP: pool fee tier, parts per million */
    uint8_t has_selector;       /* BLIND: data of 4 bytes or more */
    uint8_t selector[4];        /* BLIND: first 4 bytes of the data */
    uint16_t data_len;          /* BLIND: data length (amount holds the ETH value) */
    uint8_t data_hash[32];      /* BLIND: keccak256 of the data */
    /* PERMIT2 and ROUTER: the tokens' contracts, also when they have no name. Zero: native coin. */
    uint8_t token_address[20], token_out_address[20];
    uint64_t expiration;        /* PERMIT2: of the allowance */
    uint32_t app_fee_ppm;       /* ROUTER: what the app keeps of the output */
    uint8_t exact_out;          /* ROUTER: `amount` is a limit, not the amount */
    uint8_t with_permit;        /* ROUTER: carries a Permit2 permit of this wallet */
    uint8_t fee_applies;        /* ROUTER: the account charges its fee on the token bought */
    bvcc_position pos;          /* POSITION: what the call does (amount holds the ETH value) */
    uint8_t fee_tokens;         /* POSITION: bit i, the account charges its fee on currency i received;
                                   AAVE: bit 0, on the asset received */
    bvcc_aave aave;             /* AAVE: what the call does */
} bvcc_call;

/* What the device displays and signs for one BVCC-UOP-v1 request. */
typedef struct {
    uint64_t chain_id;
    uint8_t factory[20];
    uint8_t implementation[20];
    uint8_t sender[20];       /* derived from the device key, never taken from the host */
    uint8_t account_version;  /* major x 10 + minor: 10 is v1.0 */
    uint32_t fee_ppm;         /* protocol fee of the account logic */
    uint64_t nonce;           /* sequence of nonce key 0 */
    uint8_t max_gas_cost[32]; /* (verification + call + preVerification gas) x maxFeePerGas, wei */
    uint64_t valid_until;
    uint8_t user_op_hash[32]; /* EntryPoint v0.9 getUserOpHash */
    uint8_t digest[32];       /* the 32 bytes the device signs */
    uint8_t call_count;
    bvcc_call calls[BVCC_MAX_CALLS];
} bvcc_uop_review;

/*
 * Request layout BVCC-UOP-v1 (big-endian integers):
 *   chainId u64 | entryPoint 20 | factory 20 | implementation 20 | nonce 32 |
 *   accountGasLimits 32 | preVerificationGas 32 | gasFees 32 | validUntil u48 |
 *   callDataLength u16 | callData
 * initCode and paymasterAndData are always empty.
 */
/* `blind`: the user's blind-signing setting; when 1, calls the device cannot decode are
 * accepted as BVCC_CALL_BLIND instead of rejected (an empty call never is). */
bvcc_uop_status bvcc_eth_review_uop(const uint8_t *request, size_t len, const uint8_t public_key_hash[32],
                                    int blind, bvcc_uop_review *out);

/* The chains the device signs for: "Ethereum", "Arbitrum One", "Base", "BNB Chain", "Polygon",
 * "Arbitrum Sepolia", "Anvil local"; NULL for any other. */
const char *bvcc_eth_chain_name(uint64_t chain_id);
/* The chain's native coin ("ETH", "BNB", "POL"), or NULL if the chain is not supported. */
const char *bvcc_eth_native_symbol(uint64_t chain_id);

/* Logos (eth.js ICONS, same order; src/bvcc_logos.h holds their pixels). */
enum {
    BVCC_ICON_NONE = 0,
    BVCC_ICON_ETH,
    BVCC_ICON_ARBITRUM,
    BVCC_ICON_BASE,
    BVCC_ICON_BNB,
    BVCC_ICON_POL,
    BVCC_ICON_USDC,
    BVCC_ICON_USDT,
    BVCC_ICON_DAI,
    BVCC_ICON_WBTC,
    BVCC_ICON_ARB,
    BVCC_ICON_LINK,
    BVCC_ICON_UNI,
    BVCC_ICON_AAVE,
    BVCC_ICON_PEPE,
    BVCC_ICON_WSTETH,
    BVCC_ICON_WEETH,
    BVCC_ICON_CBBTC,
    BVCC_ICON_USDE,
    BVCC_ICON_ENA,
    BVCC_ICON_LDO,
    BVCC_ICON_CRV,
    BVCC_ICON_GMX,
    BVCC_ICON_PENDLE,
    BVCC_ICON_CAKE,
    BVCC_ICON_MORPHO,
    BVCC_ICON_EURC,
    BVCC_ICON_BTCB,
    BVCC_ICON_CBETH,
    BVCC_ICON_RETH,
    BVCC_ICON_TBTC,
    BVCC_ICON_USDS,
    BVCC_ICON_XAUT,
    BVCC_ICON_RLUSD,
    BVCC_ICON_USDG,
    BVCC_ICON_PYUSD,
    BVCC_ICON_TON,
    BVCC_ICON_USD1,
    BVCC_ICON_SHIB,
    BVCC_ICON_CRO,
    BVCC_ICON_QNT,
    BVCC_ICON_OKB,
    BVCC_ICON_LEO,
    BVCC_ICON_PAXG,
    BVCC_ICON_USDD,
    BVCC_ICON_ONDO,
    BVCC_ICON_SKY,
    BVCC_ICON_WLD,
    BVCC_ICON_MNT,
    BVCC_ICON_ICP,
    BVCC_ICON_GHO,
    BVCC_ICON_RENDER,
    BVCC_ICON_USD0,
    BVCC_ICON_ATOM,
    BVCC_ICON_TUSD,
    BVCC_ICON_NEXO,
    BVCC_ICON_INJ,
    BVCC_ICON_ZRO,
    BVCC_ICON_ETHFI,
    BVCC_ICON_STRK,
    BVCC_ICON_FDUSD,
    BVCC_ICON_AERO,
    BVCC_ICON_AERODROME,
    BVCC_ICON_OHM,
    BVCC_ICON_SPX,
    BVCC_ICON_FET,
    BVCC_ICON_PENGU,
    BVCC_ICON_GNO,
    BVCC_ICON_WLFI,
    BVCC_ICON_VIRTUAL,
    BVCC_ICON_BONK,
    BVCC_ICON_GRT,
    BVCC_ICON_FLOKI,
    BVCC_ICON_CRVUSD,
    BVCC_ICON_JASMY,
    BVCC_ICON_ENS,
    BVCC_ICON_COMP,
    BVCC_ICON_TWT,
    BVCC_ICON_MANA,
    BVCC_ICON_AXS,
    BVCC_ICON_FRXUSD,
    BVCC_ICON_BAT,
    BVCC_ICON_SAND,
    BVCC_ICON_CVX,
    BVCC_ICON_FLUID,
    BVCC_ICON_SYRUP,
    BVCC_ICON_GLM,
    BVCC_ICON_CHZ,
    BVCC_ICON_EIGEN,
    BVCC_ICON_1INCH,
    BVCC_ICON_ZK,
    BVCC_ICON_SNX,
    BVCC_ICON_IMX,
    BVCC_ICON_RSR,
    BVCC_ICON_DOLA,
    BVCC_ICON_ZRX,
    BVCC_ICON_ATH,
    BVCC_ICON_GALA,
    BVCC_ICON_AUSD,
    BVCC_ICON_UFI,
    BVCC_ICON_COUNT
};
#define BVCC_ICON_PIXELS 22u     /* logos are 22 x 22, over their row and the next */
#define BVCC_ICON_ROW_CHARS_1 43u /* longest rows beside one logo */
#define BVCC_ICON_ROW_CHARS_2 39u /* and beside two */

/* "eth", "usdc"... (eth.js ICONS), or NULL for BVCC_ICON_NONE and unknown values. */
const char *bvcc_eth_icon_name(unsigned icon);
/* The logo of a network's "Network:" row and of its native coin (BVCC_ICON_NONE if none). */
unsigned bvcc_eth_network_icon(uint64_t chain_id);
unsigned bvcc_eth_native_icon(uint64_t chain_id);
/* A token the device names (eth.js KNOWN_TOKENS): 1 and its symbol, decimals, logo and
 * whether a swap may fund it with the chain's ETH; 0 if `address` is not listed on `chain_id`. */
int bvcc_eth_token(uint64_t chain_id, const uint8_t address[20], const char **symbol, uint8_t *decimals,
                   unsigned *icon, int *wraps_native);
/* Number of (chain, address) pairs in the token table. */
unsigned bvcc_eth_token_entries(void);

/* One screen row. `warn` rows are drawn in the warning colour; `icons` are up to two logos
 * (BVCC_ICON_*, 0 for none) drawn at the right of the row, over it and the next. `tone` says how the
 * rest is drawn, and only the code that builds a row sets it, never text from a request:
 *   BVCC_TONE_PLAIN    "Label: value": the label (up to the first ": ") muted, the value white;
 *                      a row ending in ':' is a label and all muted
 *   BVCC_TONE_CONTACT  the same, the value in the contact colour ("Contact: <name>")
 *   BVCC_TONE_SELF     the same, the value in the colour of what reaches this wallet
 *                      ("Recipient: this wallet")
 *   BVCC_TONE_TEXT     text written by the dApp (a message): all white, never split */
#define BVCC_TONE_PLAIN 0u
#define BVCC_TONE_CONTACT 1u
#define BVCC_TONE_SELF 2u
#define BVCC_TONE_TEXT 3u
typedef struct {
    char text[BVCC_ROW_CHARS + 1];
    uint8_t warn;
    uint8_t icons[2];
    uint8_t tone;
} bvcc_row;

/* Title and rows of call `index`, exactly as eth.js callRows() gives them.
 * Returns the number of rows, or 0 if `max_rows` is too small. */
unsigned bvcc_eth_call_rows(const bvcc_uop_review *review, unsigned index, char title[24], bvcc_row *rows,
                            unsigned max_rows);

/* The last page (eth.js summaryRows()). Returns the number of rows or 0. */
unsigned bvcc_eth_summary_rows(const bvcc_uop_review *review, bvcc_row *rows, unsigned max_rows);

#define BVCC_SCREEN_ROWS 11u /* rows in the review card */

/* The device's contacts (bvcc_contacts.h): every address row of every review is followed by
 * "Contact: <name>" when the address is one of them (eth.js setContacts / addressRows). The list
 * is not copied: it must stay valid while reviews are drawn. NULL or 0 for none. */
void bvcc_eth_set_contacts(const bvcc_contact *list, unsigned count);

/* The SAVE CONTACT screen (eth.js contactRows): the name, the full address, a reminder to check
 * it and, when the address is already saved under another name, that name (`replaces`, or NULL).
 * Returns the number of rows, or 0 if the name is invalid or the rows do not fit. */
unsigned bvcc_eth_contact_rows(const uint8_t address[20], const char *name, const char *replaces, bvcc_row *rows,
                               unsigned max_rows);

/* Contacts saved together (USB CONTACTS_ADD), and for each the name its address had ("" if none or the same). */
typedef struct {
    const bvcc_contact *list;
    const char (*replaces)[BVCC_CONTACT_NAME_MAX + 1];
    unsigned count; /* 1 to BVCC_CONTACTS_MAX */
} bvcc_contact_batch;

/* Screen `index` of SAVE CONTACTS (eth.js contactsScreens), as bvcc_eth_screen: three contacts a screen
 * (name, full address, the name it replaces), then the reminder. Returns the number of screens, or 0. */
unsigned bvcc_eth_contacts_screen(const bvcc_contact_batch *batch, unsigned index, char title[24],
                                  bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count);
#define BVCC_PART_ROWS 32u   /* rows a call or the summary may take before wrapping into screens */

/* Screen `index` of a review (eth.js reviewScreens()): every call, then the summary,
 * each split into screens of BVCC_SCREEN_ROWS rows, titled "<n>/<total> <NAME>".
 * Returns the number of screens (0 if a part does not fit) and fills `title`, `rows`
 * and `count` when `index` is below it. */
unsigned bvcc_eth_screen(const bvcc_uop_review *review, unsigned index, char title[24], bvcc_row rows[BVCC_SCREEN_ROWS],
                         unsigned *count);

/* The binding screen (eth.js bindingRows()). Returns 0 for unpinned logic or too few rows. */
unsigned bvcc_eth_binding_rows(const uint8_t wallet[20], const uint8_t factory[20], const uint8_t implementation[20],
                               const uint8_t fingerprint[32], bvcc_row *rows, unsigned max_rows);

/* Decimal of a 256-bit big-endian value with `decimals` fraction digits, trailing
 * zeros trimmed ("0.01"). Returns the string length, or -1 if `cap` is too small. */
int bvcc_eth_format_units(const uint8_t value[32], unsigned decimals, char *out, size_t cap);

/* "YYYY-MM-DD HH:MM:SS UTC" for a Unix time below 2^48. Returns the length or -1. */
int bvcc_eth_format_utc(uint64_t timestamp, char *out, size_t cap);

/* ------------------------------------------------------------------------------------
 * Messages and typed data for dApps (ERC-1271 / ERC-7739). The
 * device derives its wallet from its own key and rebuilds the digest it signs.
 * ------------------------------------------------------------------------------------ */

#define BVCC_MSG_MAX_BYTES 1024u
#define BVCC_MSG_HEADER_BYTES 50u /* chainId 8 | factory 20 | implementation 20 | length 2 */
#define BVCC_MAX_TEXT_ROWS 64u    /* longer text is shown in hex */
#define BVCC_TYPED_MAX_BYTES 1152u /* the longest blind typed-data request (kind 4) */

typedef enum { BVCC_MSG_TEXT = 0, BVCC_MSG_SIWE = 1, BVCC_MSG_HEX = 2, BVCC_MSG_LONG = 3 } bvcc_msg_mode;

/* What the device displays and signs for one BVCC-MSG-v1 request (personal_sign). */
typedef struct {
    uint64_t chain_id;
    uint8_t factory[20];
    uint8_t implementation[20];
    uint8_t wallet[20]; /* derived from the device key */
    uint8_t account_version;
    uint32_t fee_ppm;
    const uint8_t *message; /* inside the caller's request buffer, which must outlive the review */
    size_t message_len;
    uint8_t mode;       /* bvcc_msg_mode */
    uint8_t eip191[32]; /* the hash a dApp passes to isValidSignature */
    uint8_t digest[32]; /* the 32 bytes the device signs */
} bvcc_msg_review;

/*
 * Request layout BVCC-MSG-v1: chainId u64 | factory 20 | implementation 20 |
 * messageLength u16 | message (1 to 1,024 bytes).
 */
bvcc_uop_status bvcc_eth_review_msg(const uint8_t *request, size_t len, const uint8_t public_key_hash[32],
                                    bvcc_msg_review *out);

/* Screen `index` of a message review (eth.js messageScreens()), as bvcc_eth_screen. */
unsigned bvcc_eth_msg_screen(const bvcc_msg_review *review, unsigned index, char title[24],
                             bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count);

typedef enum {
    BVCC_TYPED_PERMIT2_SINGLE = 1,
    BVCC_TYPED_PERMIT_2612 = 2,
    BVCC_TYPED_PERMIT2_BATCH = 3,
    BVCC_TYPED_BLIND = 4 /* any other EIP-712 data, signed blind with BLIND TYPED DATA on */
} bvcc_typed_kind;
/* Kind 4: the domain fields present (eth.js DOMAIN_FIELD) and the longest type string taken. */
#define BVCC_DOMAIN_NAME 1u
#define BVCC_DOMAIN_VERSION 2u
#define BVCC_DOMAIN_CHAIN_ID 4u
#define BVCC_DOMAIN_VERIFYING_CONTRACT 8u
#define BVCC_DOMAIN_SALT 16u
#define BVCC_BLIND_TYPE_MAX_BYTES 900u
#define BVCC_MAX_PERMIT_BATCH 2u /* tokens of a PermitBatch: app.uniswap.org asks for one or two */

/* What the device displays and signs for one BVCC-TYPED-v1 request (a permit). */
typedef struct {
    uint8_t kind; /* bvcc_typed_kind */
    uint64_t chain_id;
    uint8_t factory[20];
    uint8_t implementation[20];
    uint8_t wallet[20]; /* derived from the device key; the EIP-2612 owner */
    uint8_t account_version;
    uint32_t fee_ppm;
    uint8_t token[20];
    uint8_t spender[20];
    uint8_t amount[32];     /* PERMIT2: amount (uint160); 2612: value */
    uint8_t nonce[32];
    uint8_t expiration[32]; /* PERMIT2 only */
    uint8_t deadline[32];   /* PERMIT2: sigDeadline; 2612: deadline */
    uint8_t domain_fields;  /* BLIND: BVCC_DOMAIN_* bits; name and version below when present */
    uint8_t domain_chain[32];
    uint8_t verifying[20];
    uint8_t salt[32];
    char contents_name[41]; /* BLIND: the struct name ERC-7739 reads from the type string */
    char name[41];          /* 2612: the token's EIP-712 domain name */
    char version[41];       /* 2612: the token's EIP-712 domain version */
    uint8_t batch_count;    /* PERMIT2_BATCH: its tokens (token/amount/expiration/nonce above unused) */
    uint8_t batch_token[BVCC_MAX_PERMIT_BATCH][20];
    uint8_t batch_amount[BVCC_MAX_PERMIT_BATCH][32];
    uint8_t batch_expiration[BVCC_MAX_PERMIT_BATCH][32];
    uint8_t batch_nonce[BVCC_MAX_PERMIT_BATCH][32];
    uint8_t app_separator[32];
    uint8_t contents_hash[32];
    uint8_t app_hash[32]; /* the hash a dApp passes to isValidSignature */
    uint8_t digest[32];   /* the 32 bytes the device signs */
} bvcc_typed_review;

/*
 * Request layout BVCC-TYPED-v1: kind u8 | chainId u64 | factory 20 | implementation 20 | body
 *   kind 1, Permit2 PermitSingle: token 20 | amount u160 | expiration u48 | nonce u48 |
 *     spender 20 | sigDeadline u256
 *   kind 2, EIP-2612 Permit: token 20 | nameLength u8 | name | versionLength u8 | version |
 *     spender 20 | value u256 | nonce u256 | deadline u256 (the owner is the device's wallet)
 *   kind 3, Permit2 PermitBatch: count u8 (1 to BVCC_MAX_PERMIT_BATCH) | count x (token 20 |
 *     amount u160 | expiration u48 | nonce u48) | spender 20 | sigDeadline u256
 *   kind 4, blind typed data (refused with BVCC_UOP_BLIND_TYPED unless `blind_typed`): fields u8 |
 *     [nameLength u8 | name] | [versionLength u8 | version] | [chainId u256] | [verifyingContract 20] |
 *     [salt 32] | typeLength u16 | contentsType | contentsHash 32. The device computes the domain
 *     separator from the fields it shows; the message is only its struct hash.
 */
bvcc_uop_status bvcc_eth_review_typed(const uint8_t *request, size_t len, const uint8_t public_key_hash[32],
                                      int blind_typed, bvcc_typed_review *out);

/* Screen `index` of a permit review (eth.js typedScreens()), as bvcc_eth_screen. */
unsigned bvcc_eth_typed_screen(const bvcc_typed_review *review, unsigned index, char title[24],
                               bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count);

#ifdef __cplusplus
}
#endif
