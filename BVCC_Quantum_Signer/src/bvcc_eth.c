#include "bvcc_eth.h"
#include "bvcc_positions.h"
#include "bvcc_router.h"
#include "bvcc_tokens.h"

#include <stdio.h>
#include <string.h>

const uint8_t BVCC_QW_CONTEXT[BVCC_QW_CONTEXT_BYTES] = {'B', 'V', 'C', 'C', '-', 'Q', 'W', '-', 'v', '1'};
const uint8_t BVCC_ENTRY_POINT_V09[20] = {0x43, 0x37, 0x09, 0x00, 0x9b, 0x83, 0x30, 0xfd, 0xa3, 0x23,
                                         0x11, 0xdf, 0x1c, 0x2a, 0xfa, 0x40, 0x2e, 0xd8, 0xd0, 0x09};

// ---------------------------------------------------------------------------
// Keccak-256 (Ethereum padding 0x01), byte-oriented sponge over Keccak-f[1600]
// ---------------------------------------------------------------------------

#define KECCAK_RATE 136u
#define ROTL64(x, n) (((x) << (n)) | ((x) >> (64u - (n))))

static const uint64_t KECCAK_RC[24] = {
    0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL, 0x8000000080008000ULL,
    0x000000000000808bULL, 0x0000000080000001ULL, 0x8000000080008081ULL, 0x8000000000008009ULL,
    0x000000000000008aULL, 0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
    0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL, 0x8000000000008003ULL,
    0x8000000000008002ULL, 0x8000000000000080ULL, 0x000000000000800aULL, 0x800000008000000aULL,
    0x8000000080008081ULL, 0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL};
static const unsigned KECCAK_ROTC[24] = {1,  3,  6,  10, 15, 21, 28, 36, 45, 55, 2,  14,
                                         27, 41, 56, 8,  25, 43, 62, 18, 39, 61, 20, 44};
static const unsigned KECCAK_PILN[24] = {10, 7,  11, 17, 18, 3, 5,  16, 8,  21, 24, 4,
                                         15, 23, 19, 13, 12, 2, 20, 14, 22, 9,  6,  1};

static void keccakf(uint64_t st[25]) {
    uint64_t bc[5], t;
    for (unsigned round = 0; round < 24; round++) {
        for (unsigned i = 0; i < 5; i++) bc[i] = st[i] ^ st[i + 5] ^ st[i + 10] ^ st[i + 15] ^ st[i + 20];
        for (unsigned i = 0; i < 5; i++) {
            t = bc[(i + 4) % 5] ^ ROTL64(bc[(i + 1) % 5], 1u);
            for (unsigned j = 0; j < 25; j += 5) st[j + i] ^= t;
        }
        t = st[1];
        for (unsigned i = 0; i < 24; i++) {
            unsigned j = KECCAK_PILN[i];
            bc[0] = st[j];
            st[j] = ROTL64(t, KECCAK_ROTC[i]);
            t = bc[0];
        }
        for (unsigned j = 0; j < 25; j += 5) {
            for (unsigned i = 0; i < 5; i++) bc[i] = st[j + i];
            for (unsigned i = 0; i < 5; i++) st[j + i] ^= (~bc[(i + 1) % 5]) & bc[(i + 2) % 5];
        }
        st[0] ^= KECCAK_RC[round];
    }
}

void bvcc_keccak256_init(bvcc_keccak_ctx *ctx) { memset(ctx, 0, sizeof(*ctx)); }

void bvcc_keccak256_update(bvcc_keccak_ctx *ctx, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->state[ctx->pos >> 3] ^= (uint64_t)data[i] << (8u * (ctx->pos & 7u));
        if (++ctx->pos == KECCAK_RATE) {
            keccakf(ctx->state);
            ctx->pos = 0;
        }
    }
}

void bvcc_keccak256_final(bvcc_keccak_ctx *ctx, uint8_t out[32]) {
    ctx->state[ctx->pos >> 3] ^= (uint64_t)0x01u << (8u * (ctx->pos & 7u));
    ctx->state[(KECCAK_RATE - 1) >> 3] ^= (uint64_t)0x80u << (8u * ((KECCAK_RATE - 1) & 7u));
    keccakf(ctx->state);
    for (unsigned i = 0; i < 32; i++) out[i] = (uint8_t)(ctx->state[i >> 3] >> (8u * (i & 7u)));
    memset(ctx, 0, sizeof(*ctx));
}

void bvcc_keccak256(const uint8_t *data, size_t len, uint8_t out[32]) {
    bvcc_keccak_ctx ctx;
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, data, len);
    bvcc_keccak256_final(&ctx, out);
}

static void keccak_text(const char *text, uint8_t out[32]) {
    bvcc_keccak256((const uint8_t *)text, strlen(text), out);
}

// ---------------------------------------------------------------------------
// ABI words and 256-bit arithmetic
// ---------------------------------------------------------------------------

static int all_zero(const uint8_t *p, size_t n) {
    uint8_t acc = 0;
    for (size_t i = 0; i < n; i++) acc |= p[i];
    return acc == 0;
}

static uint64_t be_read(const uint8_t *p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

static void word_address(uint8_t w[32], const uint8_t address[20]) {
    memset(w, 0, 12);
    memcpy(w + 12, address, 20);
}

static void word_u64(uint8_t w[32], uint64_t v) {
    memset(w, 0, 24);
    for (unsigned i = 0; i < 8; i++) w[31 - i] = (uint8_t)(v >> (8u * i));
}

/* A word whose top 24 bytes are zero, read into *v. */
static int word_small(const uint8_t w[32], uint64_t *v) {
    if (!all_zero(w, 24)) return 0;
    *v = be_read(w + 24, 8);
    return 1;
}

static int word_is(const uint8_t w[32], uint64_t expected) {
    uint64_t v;
    return word_small(w, &v) && v == expected;
}

typedef struct {
    uint32_t limb[8]; /* little-endian 32-bit limbs */
} u256;

static void u256_from_be(u256 *a, const uint8_t *be, size_t n) {
    memset(a, 0, sizeof(*a));
    for (size_t i = 0; i < n; i++) {
        size_t bit = 8 * (n - 1 - i);
        a->limb[bit / 32] |= (uint32_t)be[i] << (bit % 32);
    }
}

static void u256_to_be(const u256 *a, uint8_t out[32]) {
    for (unsigned i = 0; i < 32; i++) out[31 - i] = (uint8_t)(a->limb[i / 4] >> (8 * (i % 4)));
}

static void u256_add(u256 *a, const u256 *b) {
    uint64_t carry = 0;
    for (unsigned i = 0; i < 8; i++) {
        uint64_t t = (uint64_t)a->limb[i] + b->limb[i] + carry;
        a->limb[i] = (uint32_t)t;
        carry = t >> 32;
    }
}

/* out = a * b mod 2^256 */
static void u256_mul(const u256 *a, const u256 *b, u256 *out) {
    memset(out, 0, sizeof(*out));
    for (unsigned i = 0; i < 8; i++) {
        uint64_t carry = 0;
        for (unsigned j = 0; i + j < 8; j++) {
            uint64_t t = (uint64_t)a->limb[i] * b->limb[j] + out->limb[i + j] + carry;
            out->limb[i + j] = (uint32_t)t;
            carry = t >> 32;
        }
    }
}

// ---------------------------------------------------------------------------
// Addresses and digests
// ---------------------------------------------------------------------------

void bvcc_eth_checksum(const uint8_t address[20], char out[43]) {
    static const char HEX[] = "0123456789abcdef";
    char lower[40];
    uint8_t hash[32];
    for (unsigned i = 0; i < 20; i++) {
        lower[2 * i] = HEX[address[i] >> 4];
        lower[2 * i + 1] = HEX[address[i] & 15u];
    }
    bvcc_keccak256((const uint8_t *)lower, sizeof(lower), hash);
    out[0] = '0';
    out[1] = 'x';
    for (unsigned i = 0; i < 40; i++) {
        unsigned nibble = (i & 1u) ? (hash[i >> 1] & 15u) : (hash[i >> 1] >> 4);
        char c = lower[i];
        out[2 + i] = (c >= 'a' && nibble >= 8) ? (char)(c - 'a' + 'A') : c;
    }
    out[42] = '\0';
}

static const uint8_t CLONE_PREFIX[20] = {0x3d, 0x60, 0x2d, 0x80, 0x60, 0x0a, 0x3d, 0x39, 0x81, 0xf3,
                                         0x36, 0x3d, 0x3d, 0x37, 0x3d, 0x3d, 0x3d, 0x36, 0x3d, 0x73};
static const uint8_t CLONE_SUFFIX[15] = {0x5a, 0xf4, 0x3d, 0x82, 0x80, 0x3e, 0x90, 0x3d,
                                         0x91, 0x60, 0x2b, 0x57, 0xfd, 0x5b, 0xf3};

void bvcc_eth_clone_address(const uint8_t factory[20], const uint8_t implementation[20], const uint8_t salt[32],
                            uint8_t out[20]) {
    uint8_t code_hash[32], hash[32];
    const uint8_t ff = 0xff;
    bvcc_keccak_ctx ctx;
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, CLONE_PREFIX, sizeof(CLONE_PREFIX));
    bvcc_keccak256_update(&ctx, implementation, 20);
    bvcc_keccak256_update(&ctx, CLONE_SUFFIX, sizeof(CLONE_SUFFIX));
    bvcc_keccak256_final(&ctx, code_hash);
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, &ff, 1);
    bvcc_keccak256_update(&ctx, factory, 20);
    bvcc_keccak256_update(&ctx, salt, 32);
    bvcc_keccak256_update(&ctx, code_hash, 32);
    bvcc_keccak256_final(&ctx, hash);
    memcpy(out, hash + 12, 20);
}

void bvcc_eth_binding_digest(const uint8_t wallet[20], const uint8_t public_key_hash[32], uint8_t out[32]) {
    uint8_t typehash[32], w[32];
    keccak_text("BVCCQuantumWalletBinding(address wallet,bytes32 publicKeyHash)", typehash);
    bvcc_keccak_ctx ctx;
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, typehash, 32);
    word_address(w, wallet);
    bvcc_keccak256_update(&ctx, w, 32);
    bvcc_keccak256_update(&ctx, public_key_hash, 32);
    bvcc_keccak256_final(&ctx, out);
}

static void entry_point_domain(uint64_t chain_id, uint8_t out[32]) {
    uint8_t h[32], w[32];
    bvcc_keccak_ctx ctx;
    bvcc_keccak256_init(&ctx);
    keccak_text("EIP712Domain(string name,string version,uint256 chainId,address verifyingContract)", h);
    bvcc_keccak256_update(&ctx, h, 32);
    keccak_text("ERC4337", h);
    bvcc_keccak256_update(&ctx, h, 32);
    keccak_text("1", h);
    bvcc_keccak256_update(&ctx, h, 32);
    word_u64(w, chain_id);
    bvcc_keccak256_update(&ctx, w, 32);
    word_address(w, BVCC_ENTRY_POINT_V09);
    bvcc_keccak256_update(&ctx, w, 32);
    bvcc_keccak256_final(&ctx, out);
}

/* EntryPoint v0.9 getUserOpHash with empty initCode and paymasterAndData. */
static void user_op_hash(uint64_t chain_id, const uint8_t sender[20], const uint8_t nonce[32],
                         const uint8_t *call_data, size_t call_data_len, const uint8_t account_gas_limits[32],
                         const uint8_t pre_verification_gas[32], const uint8_t gas_fees[32], uint8_t out[32]) {
    uint8_t h[32], w[32], empty[32], domain[32], struct_hash[32];
    bvcc_keccak_ctx ctx;
    bvcc_keccak256(NULL, 0, empty);
    bvcc_keccak256_init(&ctx);
    keccak_text("PackedUserOperation(address sender,uint256 nonce,bytes initCode,bytes callData,"
                "bytes32 accountGasLimits,uint256 preVerificationGas,bytes32 gasFees,bytes paymasterAndData)",
                h);
    bvcc_keccak256_update(&ctx, h, 32);
    word_address(w, sender);
    bvcc_keccak256_update(&ctx, w, 32);
    bvcc_keccak256_update(&ctx, nonce, 32);
    bvcc_keccak256_update(&ctx, empty, 32);
    bvcc_keccak256(call_data, call_data_len, h);
    bvcc_keccak256_update(&ctx, h, 32);
    bvcc_keccak256_update(&ctx, account_gas_limits, 32);
    bvcc_keccak256_update(&ctx, pre_verification_gas, 32);
    bvcc_keccak256_update(&ctx, gas_fees, 32);
    bvcc_keccak256_update(&ctx, empty, 32);
    bvcc_keccak256_final(&ctx, struct_hash);

    entry_point_domain(chain_id, domain);
    const uint8_t prefix[2] = {0x19, 0x01};
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, prefix, 2);
    bvcc_keccak256_update(&ctx, domain, 32);
    bvcc_keccak256_update(&ctx, struct_hash, 32);
    bvcc_keccak256_final(&ctx, out);
}

static void user_operation_digest(const uint8_t op_hash[32], uint64_t valid_until, uint8_t out[32]) {
    uint8_t typehash[32], w[32];
    keccak_text("BVCCQuantumUserOperation(bytes32 userOpHash,uint48 validUntil)", typehash);
    bvcc_keccak_ctx ctx;
    bvcc_keccak256_init(&ctx);
    bvcc_keccak256_update(&ctx, typehash, 32);
    bvcc_keccak256_update(&ctx, op_hash, 32);
    word_u64(w, valid_until);
    bvcc_keccak256_update(&ctx, w, 32);
    bvcc_keccak256_final(&ctx, out);
}

// ---------------------------------------------------------------------------
// Pinned account logic, tokens and router (mirrors eth.js ACCOUNT_LOGIC,
// KNOWN_TOKENS and KNOWN_ROUTERS)
// ---------------------------------------------------------------------------

typedef struct {
    uint8_t address[20];
    uint8_t factory[20]; /* the one factory that deploys its wallets */
    uint8_t version;   /* major x 10 + minor: 10 is v1.0 */
    uint32_t fee_ppm;
    uint8_t test_only; /* chain 31337 only, never in a binding */
} account_logic;

/* eth.js ACCOUNT_LOGIC: each account logic with its factory (security review 2026-12-09,
 * finding 3: with the logic alone, a host could pick a factory that cannot deploy the wallet
 * the device derives). Generated from eth.js; the host tests check every pair. */
static const account_logic ACCOUNT_LOGIC[] = {
    /* BVCC Quantum Wallet 1.0 (CREATE2: the same addresses on every chain). */
    {{0x8f, 0x33, 0x38, 0x86, 0x73, 0xac, 0x70, 0x56, 0x1f, 0x22, 0x98, 0x1e, 0x9b, 0x98, 0x1c, 0xf8, 0x90, 0xbe, 0x6c, 0xeb},
     {0x6c, 0x8d, 0xc0, 0x3e, 0x11, 0x04, 0x23, 0xa7, 0xf9, 0xe3, 0x37, 0x9c, 0x69, 0x3e, 0x81, 0x84, 0xa0, 0x76, 0x49, 0x3f}, 10, 1500, 0},
    /* Fixed addresses of the Foundry tests: no contract can be deployed there on a real chain. */
    {{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xb0, 0xcc, 0x00, 0x03},
     {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xb0, 0xcc, 0x00, 0x04}, 10, 1500, 1},
};
#define ACCOUNT_V1 (&ACCOUNT_LOGIC[0]) /* the device's own wallet: 1.0 */
#define FACTORY_V1 (ACCOUNT_V1->factory)
#define LOGIC_V1 (ACCOUNT_V1->address)

void bvcc_eth_wallet_address(const uint8_t public_key_hash[32], uint8_t out[20]) {
    bvcc_eth_clone_address(FACTORY_V1, LOGIC_V1, public_key_hash, out);
}

typedef struct {
    uint32_t chains[2]; /* 0: unused */
    uint8_t address[20];
    const char *symbol;
    uint8_t decimals;
    uint8_t icon;
    uint8_t wraps_native; /* a swap may fund it with the chain's ETH */
} token_info;

/* eth.js PINNED_TOKENS: the tokens with a logo. The other names come from bvcc_tokens.h.
 * Both are checked entry by entry against eth.js KNOWN_TOKENS by the host tests.
 * Chain 31337 is Anvil forked from Arbitrum Sepolia. */
static const token_info PINNED[] = {
    {{421614u, 31337u}, {0x75, 0xfa, 0xf1, 0x14, 0xea, 0xfb, 0x1b, 0xdb, 0xe2, 0xf0, 0x31, 0x6d, 0xf8, 0x93, 0xfd, 0x58, 0xce, 0x46, 0xaa, 0x4d}, "USDC", 6, BVCC_ICON_USDC, 0},
    {{421614u, 31337u}, {0x98, 0x0b, 0x62, 0xda, 0x83, 0xef, 0xf3, 0xd4, 0x57, 0x6c, 0x64, 0x79, 0x93, 0xb0, 0xc1, 0xd7, 0xfa, 0xf1, 0x7c, 0x73}, "WETH", 18, BVCC_ICON_ETH, 1},
    {{1u, 0u}, {0xa0, 0xb8, 0x69, 0x91, 0xc6, 0x21, 0x8b, 0x36, 0xc1, 0xd1, 0x9d, 0x4a, 0x2e, 0x9e, 0xb0, 0xce, 0x36, 0x06, 0xeb, 0x48}, "USDC", 6, BVCC_ICON_USDC, 0},
    {{1u, 0u}, {0xda, 0xc1, 0x7f, 0x95, 0x8d, 0x2e, 0xe5, 0x23, 0xa2, 0x20, 0x62, 0x06, 0x99, 0x45, 0x97, 0xc1, 0x3d, 0x83, 0x1e, 0xc7}, "USDT", 6, BVCC_ICON_USDT, 0},
    {{1u, 0u}, {0x6b, 0x17, 0x54, 0x74, 0xe8, 0x90, 0x94, 0xc4, 0x4d, 0xa9, 0x8b, 0x95, 0x4e, 0xed, 0xea, 0xc4, 0x95, 0x27, 0x1d, 0x0f}, "DAI", 18, BVCC_ICON_DAI, 0},
    {{1u, 0u}, {0xc0, 0x2a, 0xaa, 0x39, 0xb2, 0x23, 0xfe, 0x8d, 0x0a, 0x0e, 0x5c, 0x4f, 0x27, 0xea, 0xd9, 0x08, 0x3c, 0x75, 0x6c, 0xc2}, "WETH", 18, BVCC_ICON_ETH, 1},
    {{1u, 0u}, {0x22, 0x60, 0xfa, 0xc5, 0xe5, 0x54, 0x2a, 0x77, 0x3a, 0xa4, 0x4f, 0xbc, 0xfe, 0xdf, 0x7c, 0x19, 0x3b, 0xc2, 0xc5, 0x99}, "WBTC", 8, BVCC_ICON_WBTC, 0},
    {{42161u, 0u}, {0xaf, 0x88, 0xd0, 0x65, 0xe7, 0x7c, 0x8c, 0xc2, 0x23, 0x93, 0x27, 0xc5, 0xed, 0xb3, 0xa4, 0x32, 0x26, 0x8e, 0x58, 0x31}, "USDC", 6, BVCC_ICON_USDC, 0},
    {{42161u, 0u}, {0xfd, 0x08, 0x6b, 0xc7, 0xcd, 0x5c, 0x48, 0x1d, 0xcc, 0x9c, 0x85, 0xeb, 0xe4, 0x78, 0xa1, 0xc0, 0xb6, 0x9f, 0xcb, 0xb9}, "USDT0", 6, BVCC_ICON_USDT, 0},
    {{42161u, 0u}, {0xda, 0x10, 0x00, 0x9c, 0xbd, 0x5d, 0x07, 0xdd, 0x0c, 0xec, 0xc6, 0x61, 0x61, 0xfc, 0x93, 0xd7, 0xc9, 0x00, 0x0d, 0xa1}, "DAI", 18, BVCC_ICON_DAI, 0},
    {{42161u, 0u}, {0x82, 0xaf, 0x49, 0x44, 0x7d, 0x8a, 0x07, 0xe3, 0xbd, 0x95, 0xbd, 0x0d, 0x56, 0xf3, 0x52, 0x41, 0x52, 0x3f, 0xba, 0xb1}, "WETH", 18, BVCC_ICON_ETH, 1},
    {{42161u, 0u}, {0x2f, 0x2a, 0x25, 0x43, 0xb7, 0x6a, 0x41, 0x66, 0x54, 0x9f, 0x7a, 0xab, 0x2e, 0x75, 0xbe, 0xf0, 0xae, 0xfc, 0x5b, 0x0f}, "WBTC", 8, BVCC_ICON_WBTC, 0},
    {{42161u, 0u}, {0x91, 0x2c, 0xe5, 0x91, 0x44, 0x19, 0x1c, 0x12, 0x04, 0xe6, 0x45, 0x59, 0xfe, 0x82, 0x53, 0xa0, 0xe4, 0x9e, 0x65, 0x48}, "ARB", 18, BVCC_ICON_ARB, 0},
    {{8453u, 0u}, {0x83, 0x35, 0x89, 0xfc, 0xd6, 0xed, 0xb6, 0xe0, 0x8f, 0x4c, 0x7c, 0x32, 0xd4, 0xf7, 0x1b, 0x54, 0xbd, 0xa0, 0x29, 0x13}, "USDC", 6, BVCC_ICON_USDC, 0},
    {{8453u, 0u}, {0xfd, 0xe4, 0xc9, 0x6c, 0x85, 0x93, 0x53, 0x6e, 0x31, 0xf2, 0x29, 0xea, 0x8f, 0x37, 0xb2, 0xad, 0xa2, 0x69, 0x9b, 0xb2}, "USDT", 6, BVCC_ICON_USDT, 0},
    {{8453u, 0u}, {0x50, 0xc5, 0x72, 0x59, 0x49, 0xa6, 0xf0, 0xc7, 0x2e, 0x6c, 0x4a, 0x64, 0x1f, 0x24, 0x04, 0x9a, 0x91, 0x7d, 0xb0, 0xcb}, "DAI", 18, BVCC_ICON_DAI, 0},
    {{8453u, 0u}, {0x42, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06}, "WETH", 18, BVCC_ICON_ETH, 1},
    {{56u, 0u}, {0x8a, 0xc7, 0x6a, 0x51, 0xcc, 0x95, 0x0d, 0x98, 0x22, 0xd6, 0x8b, 0x83, 0xfe, 0x1a, 0xd9, 0x7b, 0x32, 0xcd, 0x58, 0x0d}, "USDC", 18, BVCC_ICON_USDC, 0},
    {{56u, 0u}, {0x55, 0xd3, 0x98, 0x32, 0x6f, 0x99, 0x05, 0x9f, 0xf7, 0x75, 0x48, 0x52, 0x46, 0x99, 0x90, 0x27, 0xb3, 0x19, 0x79, 0x55}, "USDT", 18, BVCC_ICON_USDT, 0},
    {{56u, 0u}, {0x1a, 0xf3, 0xf3, 0x29, 0xe8, 0xbe, 0x15, 0x40, 0x74, 0xd8, 0x76, 0x9d, 0x1f, 0xfa, 0x4e, 0xe0, 0x58, 0xb1, 0xdb, 0xc3}, "DAI", 18, BVCC_ICON_DAI, 0},
    {{56u, 0u}, {0xbb, 0x4c, 0xdb, 0x9c, 0xbd, 0x36, 0xb0, 0x1b, 0xd1, 0xcb, 0xae, 0xbf, 0x2d, 0xe0, 0x8d, 0x91, 0x73, 0xbc, 0x09, 0x5c}, "WBNB", 18, BVCC_ICON_BNB, 1},
    {{137u, 0u}, {0x3c, 0x49, 0x9c, 0x54, 0x2c, 0xef, 0x5e, 0x38, 0x11, 0xe1, 0x19, 0x2c, 0xe7, 0x0d, 0x8c, 0xc0, 0x3d, 0x5c, 0x33, 0x59}, "USDC", 6, BVCC_ICON_USDC, 0},
    {{137u, 0u}, {0xc2, 0x13, 0x2d, 0x05, 0xd3, 0x1c, 0x91, 0x4a, 0x87, 0xc6, 0x61, 0x1c, 0x10, 0x74, 0x8a, 0xeb, 0x04, 0xb5, 0x8e, 0x8f}, "USDT0", 6, BVCC_ICON_USDT, 0},
    {{137u, 0u}, {0x8f, 0x3c, 0xf7, 0xad, 0x23, 0xcd, 0x3c, 0xad, 0xbd, 0x97, 0x35, 0xaf, 0xf9, 0x58, 0x02, 0x32, 0x39, 0xc6, 0xa0, 0x63}, "DAI", 18, BVCC_ICON_DAI, 0},
    {{137u, 0u}, {0x7c, 0xeb, 0x23, 0xfd, 0x6b, 0xc0, 0xad, 0xd5, 0x9e, 0x62, 0xac, 0x25, 0x57, 0x82, 0x70, 0xcf, 0xf1, 0xb9, 0xf6, 0x19}, "WETH", 18, BVCC_ICON_ETH, 0},
    {{137u, 0u}, {0x1b, 0xfd, 0x67, 0x03, 0x7b, 0x42, 0xcf, 0x73, 0xac, 0xf2, 0x04, 0x70, 0x67, 0xbd, 0x4f, 0x2c, 0x47, 0xd9, 0xbf, 0xd6}, "WBTC", 8, BVCC_ICON_WBTC, 0},
    {{137u, 0u}, {0x0d, 0x50, 0x0b, 0x1d, 0x8e, 0x8e, 0xf3, 0x1e, 0x21, 0xc9, 0x9d, 0x1d, 0xb9, 0xa6, 0x44, 0x4d, 0x3a, 0xdf, 0x12, 0x70}, "WPOL", 18, BVCC_ICON_POL, 1},
    /* aave.js: Aave's aToken of each chain's wrapped native coin (eth.js AAVE_TOKENS), no logo. */
    {{1u, 0u}, {0x4d, 0x5f, 0x47, 0xfa, 0x6a, 0x74, 0x75, 0x7f, 0x35, 0xc1, 0x4f, 0xd3, 0xa6, 0xef, 0x8e, 0x3c, 0x9b, 0xc5, 0x14, 0xe8}, "aEthWETH", 18, BVCC_ICON_NONE, 0},
    {{42161u, 0u}, {0xe5, 0x0f, 0xa9, 0xb3, 0xc5, 0x6f, 0xfb, 0x15, 0x9c, 0xb0, 0xfc, 0xa6, 0x1f, 0x5c, 0x9d, 0x75, 0x0e, 0x81, 0x28, 0xc8}, "aArbWETH", 18, BVCC_ICON_NONE, 0},
    {{8453u, 0u}, {0xd4, 0xa0, 0xe0, 0xb9, 0x14, 0x9b, 0xce, 0xe3, 0xc9, 0x20, 0xd2, 0xe0, 0x0b, 0x5d, 0xe0, 0x91, 0x38, 0xfd, 0x8b, 0xb7}, "aBasWETH", 18, BVCC_ICON_NONE, 0},
    {{56u, 0u}, {0x9b, 0x00, 0xa0, 0x94, 0x92, 0xa6, 0x26, 0x67, 0x8e, 0x5a, 0x30, 0x09, 0x98, 0x21, 0x91, 0x58, 0x6c, 0x44, 0x4d, 0xf9}, "aBnbWBNB", 18, BVCC_ICON_NONE, 0},
    {{137u, 0u}, {0x6d, 0x80, 0x11, 0x3e, 0x53, 0x3a, 0x2c, 0x0f, 0xe8, 0x2e, 0xab, 0xd3, 0x5f, 0x18, 0x75, 0xdc, 0xea, 0x89, 0xea, 0x97}, "aPolWMATIC", 18, BVCC_ICON_NONE, 0},
    {{421614u, 0u}, {0xf5, 0xf1, 0x7e, 0xbe, 0x81, 0xe5, 0x16, 0xdc, 0x7c, 0xb3, 0x8d, 0x61, 0x90, 0x8e, 0xc2, 0x52, 0xf1, 0x50, 0xce, 0x60}, "aArbSepWETH", 18, BVCC_ICON_NONE, 0},
};
/* eth.js KNOWN_ROUTERS: Uniswap SwapRouter02 of each chain (0: unused chain slot). */
typedef struct {
    uint32_t chains[3];
    uint8_t address[20];
} router_info;

static const router_info ROUTERS[] = {
    {{421614u, 31337u, 0u}, {0x10, 0x1f, 0x44, 0x3b, 0x4d, 0x1b, 0x05, 0x95, 0x69, 0xd6, 0x43, 0x91, 0x75, 0x53, 0xc7, 0x71, 0xe1, 0xb9, 0x66, 0x3e}},
    {{1u, 42161u, 137u}, {0x68, 0xb3, 0x46, 0x58, 0x33, 0xfb, 0x72, 0xa7, 0x0e, 0xcd, 0xf4, 0x85, 0xe0, 0xe4, 0xc7, 0xbd, 0x86, 0x65, 0xfc, 0x45}},
    {{8453u, 0u, 0u}, {0x26, 0x26, 0x66, 0x4c, 0x26, 0x03, 0x33, 0x6e, 0x57, 0xb2, 0x71, 0xc5, 0xc0, 0xb2, 0x6f, 0x42, 0x17, 0x41, 0xe4, 0x81}},
    {{56u, 0u, 0u}, {0xb9, 0x71, 0xef, 0x87, 0xed, 0xe5, 0x63, 0x55, 0x6b, 0x2e, 0xd4, 0xb1, 0xc0, 0xb0, 0x01, 0x91, 0x11, 0xdd, 0x85, 0xd2}},
};
static const char ROUTER_NAME[] = "Uniswap SwapRouter02";

/* eth.js UNIVERSAL_ROUTERS: Uniswap Universal Router 2.1.2 of each chain. */
typedef struct {
    uint32_t chain;
    uint8_t address[20];
} universal_router_info;

static const universal_router_info UNIVERSAL_ROUTERS[] = {
    {1u, {0x23, 0x61, 0x7e, 0x59, 0xa5, 0x92, 0x5b, 0x2a, 0x4b, 0xf7, 0x5d, 0x73, 0xff, 0x67, 0x11, 0xcd, 0x0b, 0x29, 0xde, 0x85}},
    {42161u, {0x2d, 0x01, 0x41, 0x17, 0x73, 0xc8, 0xc2, 0x48, 0x05, 0x30, 0x6e, 0x89, 0xa4, 0x1f, 0x78, 0x55, 0xc3, 0xc4, 0xfe, 0x65}},
    {8453u, {0xd6, 0x14, 0x5b, 0x2d, 0x3f, 0x37, 0x99, 0x19, 0xe8, 0xcd, 0xed, 0xa7, 0xb9, 0x7e, 0x37, 0xc4, 0xb2, 0xca, 0x9c, 0x40}},
    {56u, {0xdc, 0x26, 0x47, 0x14, 0xf6, 0x8d, 0x84, 0xcf, 0x29, 0xbc, 0x60, 0x55, 0x89, 0x40, 0x5e, 0x78, 0xbd, 0xbe, 0x7c, 0x9f}},
    {137u, {0xdc, 0x26, 0x47, 0x14, 0xf6, 0x8d, 0x84, 0xcf, 0x29, 0xbc, 0x60, 0x55, 0x89, 0x40, 0x5e, 0x78, 0xbd, 0xbe, 0x7c, 0x9f}},
};
static const char UNIVERSAL_ROUTER_NAME[] = "Uniswap Universal Router";
static const uint8_t PERMIT2_ADDRESS[20] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x22, 0xd4, 0x73, 0x03, 0x0f,
                                            0x11, 0x6d, 0xde, 0xe9, 0xf6, 0xb4, 0x3a, 0xc7, 0x8b, 0xa3};

int bvcc_eth_account_logic(const uint8_t implementation[20], const uint8_t factory[20], uint64_t chain_id,
                           uint8_t *version, uint32_t *fee_ppm) {
    for (size_t i = 0; i < sizeof(ACCOUNT_LOGIC) / sizeof(ACCOUNT_LOGIC[0]); i++) {
        const account_logic *l = &ACCOUNT_LOGIC[i];
        if (memcmp(l->address, implementation, 20) != 0 || memcmp(l->factory, factory, 20) != 0) continue;
        if (l->test_only && chain_id != 31337u) return 0;
        if (version) *version = l->version;
        if (fee_ppm) *fee_ppm = l->fee_ppm;
        return 1;
    }
    return 0;
}

#define PINNED_COUNT ((int)(sizeof(PINNED) / sizeof(PINNED[0])))
#define LISTED_COUNT ((int)(sizeof(LISTED_TOKENS) / sizeof(LISTED_TOKENS[0])))

/* Index of a token the device names, or -1: below PINNED_COUNT in PINNED, above it in
 * LISTED_TOKENS. bvcc_call holds it in an int16_t. */
static int known_token(uint64_t chain_id, const uint8_t address[20]) {
    if (chain_id == 0) return -1;
    for (int i = 0; i < PINNED_COUNT; i++) {
        const token_info *t = &PINNED[i];
        if ((t->chains[0] == chain_id || t->chains[1] == chain_id) && memcmp(t->address, address, 20) == 0) return i;
    }
    int low = 0, high = LISTED_COUNT - 1;
    while (low <= high) {
        const int mid = low + (high - low) / 2;
        const listed_token *t = &LISTED_TOKENS[mid];
        const int order = t->chain != chain_id ? (t->chain < chain_id ? -1 : 1) : memcmp(t->address, address, 20);
        if (order == 0) return PINNED_COUNT + mid;
        if (order < 0) low = mid + 1;
        else high = mid - 1;
    }
    return -1;
}

/* What the screens need of the token at an index known_token returned (not -1). */
static const char *token_symbol(int i) {
    return i < PINNED_COUNT ? PINNED[i].symbol : LISTED_TOKENS[i - PINNED_COUNT].symbol;
}
static uint8_t token_decimals(int i) {
    return i < PINNED_COUNT ? PINNED[i].decimals : LISTED_TOKENS[i - PINNED_COUNT].decimals;
}
static unsigned token_icon(int i) { return i < PINNED_COUNT ? PINNED[i].icon : LISTED_TOKENS[i - PINNED_COUNT].icon; }
static int token_wraps_native(int i) { return i < PINNED_COUNT && PINNED[i].wraps_native; }

int bvcc_eth_token(uint64_t chain_id, const uint8_t address[20], const char **symbol, uint8_t *decimals,
                   unsigned *icon, int *wraps_native) {
    const int i = known_token(chain_id, address);
    if (i < 0) return 0;
    if (symbol) *symbol = token_symbol(i);
    if (decimals) *decimals = token_decimals(i);
    if (icon) *icon = token_icon(i);
    if (wraps_native) *wraps_native = token_wraps_native(i);
    return 1;
}

unsigned bvcc_eth_token_entries(void) {
    unsigned n = (unsigned)LISTED_COUNT;
    for (int i = 0; i < PINNED_COUNT; i++) n += PINNED[i].chains[1] ? 2u : 1u;
    return n;
}

/* eth.js ICONS, NETWORK_ICONS and NATIVE_ICONS. */
static const char *const ICON_NAMES[BVCC_ICON_COUNT] = {NULL,  "eth",  "arbitrum", "base", "bnb", "pol",
                                                        "usdc", "usdt", "dai",      "wbtc", "arb",
"link", "uni", "aave", "pepe", "wsteth", "weeth", "cbbtc", "usde", "ena", "ldo", "crv", "gmx", "pendle", "cake", "morpho", "eurc", "btcb", "cbeth", "reth", "tbtc",
    "usds", "xaut", "rlusd", "usdg", "pyusd", "ton", "usd1", "shib", "cro", "qnt",
    "okb", "leo", "paxg", "usdd", "ondo", "sky", "wld", "mnt", "icp", "gho",
    "render", "usd0", "atom", "tusd", "nexo", "inj", "zro", "ethfi", "strk", "fdusd",
    "aero", "aerodrome", "ohm", "spx", "fet", "pengu", "gno", "wlfi", "virtual", "bonk",
    "grt", "floki", "crvusd", "jasmy", "ens", "comp", "twt", "mana", "axs", "frxusd",
    "bat", "sand", "cvx", "fluid", "syrup", "glm", "chz", "eigen", "1inch", "zk",
    "snx", "imx", "rsr", "dola", "zrx", "ath", "gala", "ausd", "ufi",
};

const char *bvcc_eth_icon_name(unsigned icon) { return icon < BVCC_ICON_COUNT ? ICON_NAMES[icon] : NULL; }

unsigned bvcc_eth_network_icon(uint64_t chain_id) {
    switch (chain_id) {
        case 1u: return BVCC_ICON_ETH;
        case 42161u: return BVCC_ICON_ARBITRUM;
        case 8453u: return BVCC_ICON_BASE;
        case 56u: return BVCC_ICON_BNB;
        case 137u: return BVCC_ICON_POL;
        case 421614u: return BVCC_ICON_ARBITRUM;
        default: return BVCC_ICON_NONE; /* Anvil (31337) included: it is not Arbitrum */
    }
}

unsigned bvcc_eth_native_icon(uint64_t chain_id) {
    switch (chain_id) {
        case 1u: case 42161u: case 8453u: case 421614u: case 31337u: return BVCC_ICON_ETH;
        case 56u: return BVCC_ICON_BNB;
        case 137u: return BVCC_ICON_POL;
        default: return BVCC_ICON_NONE;
    }
}

static int known_router(uint64_t chain_id, const uint8_t address[20]) {
    if (chain_id == 0) return 0;
    for (size_t i = 0; i < sizeof(ROUTERS) / sizeof(ROUTERS[0]); i++) {
        const router_info *r = &ROUTERS[i];
        if ((r->chains[0] == chain_id || r->chains[1] == chain_id || r->chains[2] == chain_id) &&
            memcmp(r->address, address, 20) == 0) {
            return 1;
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Fee arithmetic: amount x ppm / 1,000,000, rounded down (as the contract does)
// ---------------------------------------------------------------------------

static void fee_of(const uint8_t amount[32], uint32_t ppm, uint8_t out[32]) {
    u256 a, q;
    uint32_t limbs[9];
    uint64_t carry = 0, rem = 0;
    u256_from_be(&a, amount, 32);
    for (unsigned i = 0; i < 8; i++) {
        uint64_t t = (uint64_t)a.limb[i] * ppm + carry;
        limbs[i] = (uint32_t)t;
        carry = t >> 32;
    }
    limbs[8] = (uint32_t)carry;
    for (int i = 8; i >= 0; i--) {
        uint64_t cur = (rem << 32) | limbs[i];
        limbs[i] = (uint32_t)(cur / 1000000u);
        rem = cur % 1000000u;
    }
    memcpy(q.limb, limbs, sizeof(q.limb)); /* ppm <= 10^6, so limbs[8] is 0 */
    u256_to_be(&q, out);
}

/* out = a - b (b <= a) */
static void sub_be(const uint8_t a[32], const uint8_t b[32], uint8_t out[32]) {
    int borrow = 0;
    for (int i = 31; i >= 0; i--) {
        int d = (int)a[i] - (int)b[i] - borrow;
        borrow = d < 0;
        out[i] = (uint8_t)(d + (borrow ? 256 : 0));
    }
}

/* out = a + b; returns 1 on overflow */
static int add_be(const uint8_t a[32], const uint8_t b[32], uint8_t out[32]) {
    unsigned carry = 0;
    for (int i = 31; i >= 0; i--) {
        unsigned s = (unsigned)a[i] + b[i] + carry;
        out[i] = (uint8_t)s;
        carry = s >> 8;
    }
    return carry != 0;
}

// ---------------------------------------------------------------------------
// UserOperation review
// ---------------------------------------------------------------------------

static const uint8_t EXECUTE_SELECTOR[4] = {0xe9, 0xae, 0x5c, 0x53};
static const uint8_t SELECTOR_TRANSFER[4] = {0xa9, 0x05, 0x9c, 0xbb};
static const uint8_t SELECTOR_APPROVE[4] = {0x09, 0x5e, 0xa7, 0xb3};
static const uint8_t SELECTOR_PERMIT2_APPROVE[4] = {0x87, 0x51, 0x7c, 0x45};
static const uint8_t SELECTOR_ROUTER_EXECUTE[4] = {0x35, 0x93, 0x56, 0x4c};
static const uint8_t SELECTOR_EXACT_INPUT_SINGLE[4] = {0x04, 0xe4, 0x5a, 0xaf};

static int decode_address(const uint8_t w[32], uint8_t out[20]) {
    if (!all_zero(w, 12)) return 0;
    memcpy(out, w + 12, 20);
    return 1;
}

/* One decoded call before classification. */
typedef struct {
    const uint8_t *target_word;
    const uint8_t *value;
    const uint8_t *data;
    size_t data_len;
} raw_call;

/* execute(bytes32 0x01 00…00, abi.encode(Execution[1..4])) in canonical ABI encoding only. */
static int decode_execute_batch(const uint8_t *cd, size_t n, raw_call calls[BVCC_MAX_CALLS], unsigned *count) {
    uint64_t exec_len, call_count;
    if (n < 4 + 32 * 10 || memcmp(cd, EXECUTE_SELECTOR, 4) != 0) return 0;
    const uint8_t *body = cd + 4;
    if (body[0] != 0x01 || !all_zero(body + 1, 31)) return 0;
    if (!word_is(body + 32, 0x40) || !word_small(body + 64, &exec_len)) return 0;
    const uint8_t *exec = body + 96;
    size_t en = n - 4 - 96;
    if (exec_len != en || en % 32 != 0) return 0;
    if (!word_is(exec, 0x20) || !word_small(exec + 32, &call_count)) return 0;
    if (call_count < 1 || call_count > BVCC_MAX_CALLS) return 0;
    size_t expected = 32 * (size_t)call_count;
    for (unsigned i = 0; i < call_count; i++) {
        uint64_t data_len;
        if (64 + 32 * (size_t)i + 32 > en || !word_is(exec + 64 + 32 * i, expected)) return 0;
        size_t at = 64 + expected;
        if (at + 128 > en) return 0;
        if (!all_zero(exec + at, 12)) return 0; /* target is an address */
        if (!word_is(exec + at + 64, 0x60) || !word_small(exec + at + 96, &data_len)) return 0;
        if (data_len > en) return 0;
        size_t padded = (size_t)((data_len + 31) / 32 * 32);
        if (at + 128 + padded > en) return 0;
        if (!all_zero(exec + at + 128 + data_len, padded - (size_t)data_len)) return 0;
        calls[i].target_word = exec + at;
        calls[i].value = exec + at + 32;
        calls[i].data = exec + at + 128;
        calls[i].data_len = (size_t)data_len;
        expected += 128 + padded;
    }
    if (64 + expected != en) return 0;
    *count = (unsigned)call_count;
    return 1;
}

static int is_universal_router(uint64_t chain_id, const uint8_t address[20]) {
    for (size_t i = 0; i < sizeof(UNIVERSAL_ROUTERS) / sizeof(UNIVERSAL_ROUTERS[0]); i++) {
        if (UNIVERSAL_ROUTERS[i].chain == chain_id && memcmp(UNIVERSAL_ROUTERS[i].address, address, 20) == 0) return 1;
    }
    return 0;
}

/* eth.js knownSpender: who a Uniswap contract is, or NULL. */
static uint8_t position_manager(uint64_t chain_id, const uint8_t address[20]);

static const char *known_spender(uint64_t chain_id, const uint8_t address[20]) {
    if (memcmp(address, PERMIT2_ADDRESS, 20) == 0) return "Uniswap Permit2";
    if (is_universal_router(chain_id, address)) return UNIVERSAL_ROUTER_NAME;
    const uint8_t manager = position_manager(chain_id, address);
    if (manager) return manager == 4 ? "Uniswap v4 positions" : "Uniswap v3 positions";
    const int aave = bvcc_aave_role(chain_id, address);
    if (aave == BVCC_AAVE_POOL) return "Aave V3 Pool";
    if (aave == BVCC_AAVE_GATEWAY) return chain_id == 56u ? "Aave BNB gateway" : chain_id == 137u ? "Aave POL gateway" : "Aave ETH gateway";
    return known_router(chain_id, address) ? ROUTER_NAME : NULL;
}

/* The chain's wrapped coin: the pinned token a swap may pay with the native one. */
static const uint8_t *wrapped_native(uint64_t chain_id) {
    for (int i = 0; i < PINNED_COUNT; i++) {
        if (PINNED[i].wraps_native && (PINNED[i].chains[0] == chain_id || PINNED[i].chains[1] == chain_id)) return PINNED[i].address;
    }
    return NULL;
}

/* Uniswap's position managers: v4 PositionManager and v3 NonfungiblePositionManager (eth.js
 * POSITION_MANAGERS; name, PoolManager, Permit2, WETH9 and factory checked on chain on 2026-12-17). */
typedef struct { uint8_t version; uint64_t chains[3]; uint8_t address[20]; } position_manager_entry;
static const position_manager_entry POSITION_MANAGERS[] = {
    {4, {1u, 0u, 0u}, {0xbd, 0x21, 0x65, 0x13, 0xd7, 0x4c, 0x8c, 0xf1, 0x4c, 0xf4, 0x74, 0x7e, 0x6a, 0xaa, 0x64, 0x20, 0xff, 0x64, 0xee, 0x9e}},
    {4, {42161u, 0u, 0u}, {0xd8, 0x8f, 0x38, 0xf9, 0x30, 0xb7, 0x95, 0x2f, 0x2d, 0xb2, 0x43, 0x2c, 0xb0, 0x02, 0xe7, 0xab, 0xbf, 0x3d, 0xd8, 0x69}},
    {4, {8453u, 0u, 0u}, {0x7c, 0x5f, 0x5a, 0x4b, 0xbd, 0x8f, 0xd6, 0x31, 0x84, 0x57, 0x75, 0x25, 0x32, 0x61, 0x23, 0xb5, 0x19, 0x42, 0x9b, 0xdc}},
    {4, {56u, 0u, 0u}, {0x7a, 0x4a, 0x5c, 0x91, 0x9a, 0xe2, 0x54, 0x1a, 0xed, 0x11, 0x04, 0x1a, 0x1a, 0xee, 0xe6, 0x8f, 0x12, 0x87, 0xf9, 0x5b}},
    {4, {137u, 0u, 0u}, {0x1e, 0xc2, 0xeb, 0xf4, 0xf3, 0x7e, 0x73, 0x63, 0xfd, 0xfe, 0x35, 0x51, 0x60, 0x24, 0x25, 0xaf, 0x0b, 0x3c, 0xee, 0xf9}},
    {4, {421614u, 0u, 0u}, {0xac, 0x63, 0x15, 0x56, 0xd3, 0xd4, 0x01, 0x9c, 0x95, 0x76, 0x90, 0x33, 0xb5, 0xe7, 0x19, 0xdd, 0x77, 0x12, 0x4b, 0xac}},
    {3, {1u, 42161u, 137u}, {0xc3, 0x64, 0x42, 0xb4, 0xa4, 0x52, 0x2e, 0x87, 0x13, 0x99, 0xcd, 0x71, 0x7a, 0xbd, 0xd8, 0x47, 0xab, 0x11, 0xfe, 0x88}},
    {3, {8453u, 0u, 0u}, {0x03, 0xa5, 0x20, 0xb3, 0x2c, 0x04, 0xbf, 0x3b, 0xee, 0xf7, 0xbe, 0xb7, 0x2e, 0x91, 0x9c, 0xf8, 0x22, 0xed, 0x34, 0xf1}},
    {3, {56u, 0u, 0u}, {0x7b, 0x8a, 0x01, 0xb3, 0x9d, 0x58, 0x27, 0x8b, 0x5d, 0xe7, 0xe4, 0x8c, 0x84, 0x49, 0xc9, 0xf4, 0xf5, 0x17, 0x06, 0x13}},
    {3, {421614u, 0u, 0u}, {0x6b, 0x29, 0x37, 0xbd, 0xe1, 0x78, 0x89, 0xed, 0xcf, 0x8f, 0xbd, 0x8d, 0xe3, 0x1c, 0x3c, 0x2a, 0x70, 0xbc, 0x4d, 0x65}},
};

/* 4 or 3 for a position manager of the chain, else 0. */
static uint8_t position_manager(uint64_t chain_id, const uint8_t address[20]) {
    for (size_t i = 0; i < sizeof(POSITION_MANAGERS) / sizeof(POSITION_MANAGERS[0]); i++) {
        const position_manager_entry *m = &POSITION_MANAGERS[i];
        if ((m->chains[0] == chain_id || m->chains[1] == chain_id || m->chains[2] == chain_id) &&
            memcmp(m->address, address, 20) == 0) return m->version;
    }
    return 0;
}

/* Mirrors eth.js classifyKnown: returns 0 for a call the device cannot decode. `self` is the
 * device's wallet, the one that makes the call. */
static int classify_known(const raw_call *rc, uint64_t chain_id, uint32_t fee_ppm, const uint8_t self[20], bvcc_call *c) {
    memset(c, 0, sizeof(*c));
    c->token = -1;
    c->token_out = -1;
    memcpy(c->target, rc->target_word + 12, 20);
    const int has_value = !all_zero(rc->value, 32);
    if (rc->data_len == 0) {
        if (!has_value) return 0;
        c->kind = BVCC_CALL_NATIVE;
        memcpy(c->party, c->target, 20);
        memcpy(c->amount, rc->value, 32);
        fee_of(c->amount, fee_ppm, c->fee);
        sub_be(c->amount, c->fee, c->net);
        return 1;
    }
    if (rc->data_len < 4) return 0;
    const uint8_t *d = rc->data;
    /* A position manager is an ERC-721: its approve/transfer move a position, not a token amount.
     * Every call to one is read as a position call, and those it does not know are refused. */
    const uint8_t manager_version = position_manager(chain_id, c->target);
    if (manager_version) {
        const uint8_t *weth = wrapped_native(chain_id);
        if (!weth || !bvcc_positions_decode(d, rc->data_len, rc->value, manager_version, self, c->target, weth, &c->pos)) return 0;
        const bvcc_position *p = &c->pos;
        c->kind = BVCC_CALL_POSITION;
        memcpy(c->amount, rc->value, 32);
        /* The account charges its fee on the tokens it finds as words of the calldata and that grow. */
        if (p->action != BVCC_POS_MINT && !p->raw && p->has_currencies) {
            for (unsigned i = 0; i < 2; i++) {
                if (all_zero(p->currencies[i], 20) || (p->unwraps && memcmp(p->currencies[i], weth, 20) == 0)) continue;
                for (size_t at = 4; at + 32 <= rc->data_len; at += 32) {
                    if (all_zero(d + at, 12) && memcmp(d + at + 12, p->currencies[i], 20) == 0) {
                        c->fee_tokens |= (uint8_t)(1u << i);
                        break;
                    }
                }
            }
        }
        return 1;
    }
    /* Every call to Aave's Pool, gateway or wrapped-coin debt token is read as an Aave call, and
     * those it does not know are refused. */
    const int aave_role = bvcc_aave_role(chain_id, c->target);
    if (aave_role) {
        if (!bvcc_aave_decode(d, rc->data_len, rc->value, chain_id, (uint8_t)aave_role, self, &c->aave)) return 0;
        c->kind = BVCC_CALL_AAVE;
        /* The account charges its fee on the tokens it finds as words of the calldata and that grow.
         * Here, the token a withdrawal or a loan pays out. */
        const bvcc_aave *a = &c->aave;
        if ((a->action == BVCC_AAVE_WITHDRAW || a->action == BVCC_AAVE_BORROW) && a->has_asset) {
            for (size_t at = 4; at + 32 <= rc->data_len; at += 32) {
                if (all_zero(d + at, 12) && memcmp(d + at + 12, a->asset, 20) == 0) {
                    c->fee_tokens = 1;
                    break;
                }
            }
        }
        return 1;
    }
    if (memcmp(d, SELECTOR_TRANSFER, 4) == 0 || memcmp(d, SELECTOR_APPROVE, 4) == 0) {
        if (rc->data_len != 68 || has_value) return 0;
        if (!decode_address(d + 4, c->party)) return 0;
        memcpy(c->amount, d + 36, 32);
        c->token = (int16_t)known_token(chain_id, c->target);
        if (memcmp(d, SELECTOR_APPROVE, 4) == 0) {
            c->kind = BVCC_CALL_APPROVE;
            return 1;
        }
        c->kind = BVCC_CALL_TRANSFER;
        fee_of(c->amount, fee_ppm, c->fee);
        return !add_be(c->amount, c->fee, c->net);
    }
    if (memcmp(d, SELECTOR_PERMIT2_APPROVE, 4) == 0 && memcmp(c->target, PERMIT2_ADDRESS, 20) == 0) {
        if (rc->data_len != 4 + 4 * 32 || has_value) return 0;
        if (!decode_address(d + 4, c->token_address) || !decode_address(d + 36, c->party)) return 0;
        if (!all_zero(d + 68, 12) || !all_zero(d + 100, 26)) return 0; /* uint160, uint48 */
        c->kind = BVCC_CALL_PERMIT2;
        c->token = (int16_t)known_token(chain_id, c->token_address);
        memcpy(c->amount, d + 68, 32);
        c->expiration = be_read(d + 126, 6);
        return 1;
    }
    if (memcmp(d, SELECTOR_ROUTER_EXECUTE, 4) == 0 && is_universal_router(chain_id, c->target)) {
        bvcc_router_swap s;
        const uint8_t *weth = wrapped_native(chain_id);
        if (!weth || !bvcc_router_decode(d, rc->data_len, rc->value, self, weth, c->target, &s)) return 0;
        c->kind = BVCC_CALL_ROUTER;
        c->native_in = (uint8_t)all_zero(s.token_in, 20);
        memcpy(c->token_address, s.token_in, 20);
        memcpy(c->token_out_address, s.token_out, 20);
        c->token = (int16_t)known_token(chain_id, s.token_in);
        c->token_out = (int16_t)known_token(chain_id, s.token_out);
        memcpy(c->amount, s.amount_in, 32);
        memcpy(c->amount_out_min, s.amount_out_min, 32);
        c->app_fee_ppm = s.app_fee_ppm;
        c->exact_out = s.exact_out;
        c->with_permit = s.permit;
        /* The account takes its fee on the tokens it finds as whole words of the calldata. */
        for (size_t at = 4; at + 32 <= rc->data_len && !c->fee_applies && !all_zero(s.token_out, 20); at += 32) {
            c->fee_applies = (uint8_t)(all_zero(d + at, 12) && memcmp(d + at + 12, s.token_out, 20) == 0);
        }
        if (c->fee_applies) fee_of(c->amount_out_min, fee_ppm, c->fee);
        return 1;
    }
    if (memcmp(d, SELECTOR_EXACT_INPUT_SINGLE, 4) == 0) {
        uint8_t token_in[20], token_out[20];
        uint64_t pool_fee;
        if (!known_router(chain_id, c->target) || rc->data_len != 4 + 7 * 32) return 0;
        if (!decode_address(d + 4, token_in) || !decode_address(d + 36, token_out)) return 0;
        c->token = (int16_t)known_token(chain_id, token_in);
        c->token_out = (int16_t)known_token(chain_id, token_out);
        if (c->token < 0 || c->token_out < 0 || c->token == c->token_out) return 0;
        if (!word_small(d + 68, &pool_fee) || pool_fee >= (1u << 24)) return 0;
        if (!decode_address(d + 100, c->party)) return 0;
        memcpy(c->amount, d + 132, 32);
        memcpy(c->amount_out_min, d + 164, 32);
        if (!all_zero(d + 196, 32)) return 0; /* sqrtPriceLimitX96 */
        if (has_value) {
            if (memcmp(rc->value, c->amount, 32) != 0 || !token_wraps_native(c->token)) return 0;
            c->native_in = 1;
        }
        c->kind = BVCC_CALL_SWAP;
        c->pool_fee = (uint32_t)pool_fee;
        fee_of(c->amount_out_min, fee_ppm, c->fee);
        return 1;
    }
    return 0;
}

/* Mirrors eth.js classifyCall: a decoded call, or with `blind` an undecoded BLIND call.
 * An empty call (no data, no value) is always refused. */
static int classify_call(const raw_call *rc, uint64_t chain_id, uint32_t fee_ppm, const uint8_t self[20], int blind, bvcc_call *c) {
    if (rc->data_len == 0 && all_zero(rc->value, 32)) return 0;
    if (classify_known(rc, chain_id, fee_ppm, self, c)) return 1;
    if (!blind) return 0;
    memset(c, 0, sizeof(*c));
    c->token = -1;
    c->token_out = -1;
    c->kind = BVCC_CALL_BLIND;
    memcpy(c->target, rc->target_word + 12, 20);
    memcpy(c->amount, rc->value, 32);
    c->data_len = (uint16_t)rc->data_len;
    if (rc->data_len >= 4) {
        c->has_selector = 1;
        memcpy(c->selector, rc->data, 4);
    }
    bvcc_keccak256(rc->data, rc->data_len, c->data_hash);
    return 1;
}

/* eth.js SUPPORTED_CHAINS and NATIVE_SYMBOLS. */
const char *bvcc_eth_chain_name(uint64_t chain_id) {
    switch (chain_id) {
        case 31337u: return "Anvil local";
        case 421614u: return "Arbitrum Sepolia";
        case 1u: return "Ethereum";
        case 42161u: return "Arbitrum One";
        case 8453u: return "Base";
        case 56u: return "BNB Chain";
        case 137u: return "Polygon";
        default: return NULL;
    }
}

const char *bvcc_eth_native_symbol(uint64_t chain_id) {
    if (chain_id == 56u) return "BNB";
    if (chain_id == 137u) return "POL";
    return bvcc_eth_chain_name(chain_id) ? "ETH" : NULL;
}

bvcc_uop_status bvcc_eth_review_uop(const uint8_t *r, size_t len, const uint8_t public_key_hash[32], int blind,
                                    bvcc_uop_review *out) {
    memset(out, 0, sizeof(*out));
    if (r == NULL || len < BVCC_UOP_HEADER_BYTES) return BVCC_UOP_FORMAT;
    size_t call_data_len = (size_t)be_read(r + 202, 2);
    if (call_data_len > BVCC_ETH_MAX_CALL_DATA || len != BVCC_UOP_HEADER_BYTES + call_data_len) {
        return BVCC_UOP_FORMAT;
    }
    const uint64_t chain_id = be_read(r, 8);
    const uint8_t *entry_point = r + 8, *factory = r + 28, *implementation = r + 48, *nonce = r + 68;
    const uint8_t *gas_limits = r + 100, *pre_verification_gas = r + 132, *gas_fees = r + 164;
    const uint64_t valid_until = be_read(r + 196, 6);
    const uint8_t *call_data = r + BVCC_UOP_HEADER_BYTES;
    raw_call raw[BVCC_MAX_CALLS];
    unsigned count = 0;

    if (bvcc_eth_chain_name(chain_id) == NULL) return BVCC_UOP_CHAIN;
    if (memcmp(entry_point, BVCC_ENTRY_POINT_V09, 20) != 0) return BVCC_UOP_ENTRY_POINT;
    if (!bvcc_eth_account_logic(implementation, factory, chain_id, &out->account_version, &out->fee_ppm)) {
        out->account_version = 0;
        out->fee_ppm = 0;
        return BVCC_UOP_IMPLEMENTATION;
    }
    if (valid_until == 0) return BVCC_UOP_EXPIRY;
    if (!all_zero(nonce, 24)) return BVCC_UOP_NONCE;
    /* verificationGasLimit, callGasLimit and preVerificationGas each below 2^64 */
    if (!all_zero(gas_limits, 8) || !all_zero(gas_limits + 16, 8) || !all_zero(pre_verification_gas, 24)) {
        return BVCC_UOP_GAS;
    }
    if (!decode_execute_batch(call_data, call_data_len, raw, &count)) {
        memset(out, 0, sizeof(*out));
        return BVCC_UOP_CALL;
    }
    bvcc_eth_clone_address(factory, implementation, public_key_hash, out->sender);
    for (unsigned i = 0; i < count; i++) {
        if (!classify_call(&raw[i], chain_id, out->fee_ppm, out->sender, blind, &out->calls[i])) {
            memset(out, 0, sizeof(*out));
            return BVCC_UOP_CALL;
        }
    }
    out->call_count = (uint8_t)count;
    out->chain_id = chain_id;
    memcpy(out->factory, factory, 20);
    memcpy(out->implementation, implementation, 20);
    /* The fee shown is the one the account charges for this recipient. */
    for (unsigned i = 0; i < count; i++) {
        if (out->calls[i].kind == BVCC_CALL_SWAP && memcmp(out->calls[i].party, out->sender, 20) != 0) {
            memset(out->calls[i].fee, 0, 32);
        }
    }
    out->nonce = be_read(nonce + 24, 8);
    out->valid_until = valid_until;

    u256 total, part, fee, cost;
    u256_from_be(&total, gas_limits + 8, 8);
    u256_from_be(&part, gas_limits + 24, 8);
    u256_add(&total, &part);
    u256_from_be(&part, pre_verification_gas + 24, 8);
    u256_add(&total, &part);
    u256_from_be(&fee, gas_fees + 16, 16); /* maxFeePerGas: low 128 bits */
    u256_mul(&total, &fee, &cost);         /* < 2^66 x 2^128: no overflow */
    u256_to_be(&cost, out->max_gas_cost);

    user_op_hash(chain_id, out->sender, nonce, call_data, call_data_len, gas_limits, pre_verification_gas,
                 gas_fees, out->user_op_hash);
    user_operation_digest(out->user_op_hash, valid_until, out->digest);
    return BVCC_UOP_OK;
}

// ---------------------------------------------------------------------------
// Formatting
// ---------------------------------------------------------------------------

int bvcc_eth_format_units(const uint8_t value[32], unsigned decimals, char *out, size_t cap) {
    uint8_t v[32];
    char digits[80]; /* least significant first; 2^256 has 78 digits */
    size_t n = 0;
    memcpy(v, value, 32);
    for (;;) {
        unsigned rem = 0;
        int nonzero = 0;
        for (unsigned i = 0; i < 32; i++) {
            unsigned cur = (rem << 8) | v[i];
            v[i] = (uint8_t)(cur / 10);
            rem = cur % 10;
            nonzero |= v[i] != 0;
        }
        digits[n++] = (char)('0' + rem);
        if (!nonzero) break;
    }
    size_t lowest = 0; /* lowest non-zero fraction digit */
    while (lowest < decimals && (lowest >= n || digits[lowest] == '0')) lowest++;
    size_t len = 0;
    if (n <= decimals) {
        if (len + 1 >= cap) return -1;
        out[len++] = '0';
    } else {
        for (size_t k = n; k > decimals; k--) {
            if (len + 1 >= cap) return -1;
            out[len++] = digits[k - 1];
        }
    }
    if (lowest < decimals) {
        if (len + 1 >= cap) return -1;
        out[len++] = '.';
        for (size_t k = decimals; k > lowest; k--) {
            if (len + 1 >= cap) return -1;
            out[len++] = k - 1 < n ? digits[k - 1] : '0';
        }
    }
    out[len] = '\0';
    return (int)len;
}

int bvcc_eth_format_utc(uint64_t timestamp, char *out, size_t cap) {
    if (timestamp >= (1ULL << 48)) return -1;
    const uint64_t days = timestamp / 86400u, secs = timestamp % 86400u;
    /* Civil date from days since 1970-01-01 (H. Hinnant, days_from_civil inverse). */
    const uint64_t z = days + 719468u;
    const uint64_t era = z / 146097u;
    const uint64_t doe = z - era * 146097u;
    const uint64_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const uint64_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const uint64_t mp = (5u * doy + 2u) / 153u;
    const unsigned day = (unsigned)(doy - (153u * mp + 2u) / 5u + 1u);
    const unsigned month = (unsigned)(mp < 10u ? mp + 3u : mp - 9u);
    const unsigned long year = (unsigned long)(yoe + era * 400u + (month <= 2u ? 1u : 0u));
    int written = snprintf(out, cap, "%04lu-%02u-%02u %02u:%02u:%02u UTC", year, month, day,
                           (unsigned)(secs / 3600u), (unsigned)(secs / 60u % 60u), (unsigned)(secs % 60u));
    return (written < 0 || (size_t)written >= cap) ? -1 : written;
}

// ---------------------------------------------------------------------------
// Screen rows (mirror eth.js callRows, summaryRows and bindingRows exactly)
// ---------------------------------------------------------------------------

typedef struct {
    bvcc_row *rows;
    unsigned max;
    unsigned n;
    int overflow;
} row_buffer;

/* Appends `text`, wrapped every BVCC_ROW_CHARS characters (an empty text is one row), in `tone`. */
static void add_row_tone(row_buffer *b, const char *text, int warn, uint8_t tone) {
    size_t len = strlen(text), off = 0;
    do {
        if (b->n >= b->max) {
            b->overflow = 1;
            return;
        }
        size_t take = len - off > BVCC_ROW_CHARS ? BVCC_ROW_CHARS : len - off;
        memcpy(b->rows[b->n].text, text + off, take);
        b->rows[b->n].text[take] = '\0';
        b->rows[b->n].warn = (uint8_t)(warn != 0);
        b->rows[b->n].icons[0] = b->rows[b->n].icons[1] = BVCC_ICON_NONE;
        b->rows[b->n].tone = tone;
        b->n++;
        off += take;
    } while (off < len);
}

static void add_row(row_buffer *b, const char *text, int warn) { add_row_tone(b, text, warn, BVCC_TONE_PLAIN); }

/* A row saying that something reaches this wallet ("Recipient: this wallet"). */
static void add_self_row(row_buffer *b, const char *text) { add_row_tone(b, text, 0, BVCC_TONE_SELF); }

/* add_row with up to two logos on its first row (eth.js wrapIcons); missing ones skipped. */
static void add_icon_row(row_buffer *b, const char *text, unsigned first, unsigned second) {
    const unsigned at = b->n;
    add_row(b, text, 0);
    if (b->overflow || at >= b->n) return;
    unsigned k = 0;
    if (first) b->rows[at].icons[k++] = (uint8_t)first;
    if (second) b->rows[at].icons[k++] = (uint8_t)second;
}

/* eth.js fitIcons: a row keeps its logos only where they cover no text. */
static void fit_icons(bvcc_row *rows, unsigned n) {
    uint8_t keep[BVCC_SCREEN_ROWS] = {0};
    for (unsigned i = 0; i < n && i < BVCC_SCREEN_ROWS; i++) {
        const unsigned count = (rows[i].icons[0] ? 1u : 0u) + (rows[i].icons[1] ? 1u : 0u);
        if (count == 0) continue;
        const size_t limit = count == 1 ? BVCC_ICON_ROW_CHARS_1 : BVCC_ICON_ROW_CHARS_2;
        int fits = i + 2u <= BVCC_SCREEN_ROWS && strlen(rows[i].text) <= limit;
        if (i > 0 && rows[i - 1].icons[0]) fits = 0;
        if (i + 1 < n && (strlen(rows[i + 1].text) > limit || rows[i + 1].icons[0])) fits = 0;
        keep[i] = (uint8_t)fits;
    }
    for (unsigned i = 0; i < n && i < BVCC_SCREEN_ROWS; i++) {
        if (!keep[i]) rows[i].icons[0] = rows[i].icons[1] = BVCC_ICON_NONE;
    }
}

static const bvcc_contact *contact_list = NULL;
static unsigned contact_count = 0;

void bvcc_eth_set_contacts(const bvcc_contact *list, unsigned count) {
    contact_list = list;
    contact_count = list ? count : 0;
}

/* A contact whose address starts and ends like `address` (first and last two bytes, the four hex
 * digits a wallet shows on each side) without being it: an address made to pass for that contact. */
static const bvcc_contact *lookalike(const uint8_t address[20]) {
    for (unsigned i = 0; i < contact_count; i++) {
        const uint8_t *c = contact_list[i].address;
        if (memcmp(c, address, 2) == 0 && memcmp(c + 18, address + 18, 2) == 0 && memcmp(c, address, 20) != 0) {
            return &contact_list[i];
        }
    }
    return NULL;
}

/* An address on one row, then "Contact: <name>" if the user saved it, or a warning if it only looks
 * like a saved one (eth.js addressRows). */
static void add_address(row_buffer *b, const uint8_t address[20], int warn) {
    char a[43], t[BVCC_ROW_CHARS + 1];
    bvcc_eth_checksum(address, a);
    add_row(b, a, warn);
    const bvcc_contact *k = bvcc_contacts_find(contact_list, contact_count, address);
    if (k) {
        snprintf(t, sizeof(t), "Contact: %s", k->name);
        add_row_tone(b, t, 0, BVCC_TONE_CONTACT);
    } else if ((k = lookalike(address)) != NULL) {
        snprintf(t, sizeof(t), "NOT %s: only looks like it", k->name);
        add_row(b, t, 1);
    }
}

static void fmt_amount(const uint8_t v[32], unsigned decimals, char *out, size_t cap) {
    if (bvcc_eth_format_units(v, decimals, out, cap) < 0) snprintf(out, cap, "?");
}

/* Parts per million as a percentage: 1500 -> "0.15%", 3000 -> "0.3%". */
static void fmt_ppm(uint32_t ppm, char *out, size_t cap) {
    uint8_t v[32] = {0};
    char num[16];
    for (unsigned i = 0; i < 4; i++) v[31 - i] = (uint8_t)(ppm >> (8 * i));
    fmt_amount(v, 4, num, sizeof(num));
    snprintf(out, cap, "%s%%", num);
}

static void token_amount(int token, const uint8_t amount[32], char *out, size_t cap) {
    char num[96];
    if (token >= 0) {
        fmt_amount(amount, token_decimals(token), num, sizeof(num));
        snprintf(out, cap, "%s %s", num, token_symbol(token));
    } else {
        fmt_amount(amount, 0, num, sizeof(num));
        snprintf(out, cap, "%s units", num);
    }
}

static int is_max_uint160(const uint8_t v[32]);
static void utc_or_never(const uint8_t v[32], char *out, size_t cap);

/* One side of a Universal Router swap; `coin` for the native coin, NULL for a token. */
static void router_side(row_buffer *b, const char *label, const char *coin, int token, const uint8_t address[20],
                        const uint8_t amount[32], unsigned icon, unsigned icon2) {
    char t[256], amt[128];
    if (coin) {
        fmt_amount(amount, 18, amt, sizeof(amt));
        snprintf(t, sizeof(t), "%s%s %s", label, amt, coin);
    } else {
        token_amount(token, amount, amt, sizeof(amt));
        snprintf(t, sizeof(t), "%s%s%s", label, amt, token >= 0 ? "" : " of unknown token");
    }
    if (coin || token >= 0) {
        add_icon_row(b, t, icon, icon2);
    } else {
        add_row(b, t, 1);
        add_address(b, address, 1);
    }
}

static void fee_rows(row_buffer *b, uint32_t fee_ppm, const char *first, const char *second) {
    if (fee_ppm == 0) {
        add_row(b, "Protocol fee: none", 0);
        return;
    }
    add_row(b, first, 0);
    add_row(b, second, 0);
}

static void account_row(row_buffer *b, uint8_t version, uint32_t fee_ppm) {
    char t[64], pct[24];
    if (fee_ppm == 0) {
        snprintf(t, sizeof(t), "Account: v%u.%u, no protocol fee", (unsigned)(version / 10u), (unsigned)(version % 10u));
    } else {
        fmt_ppm(fee_ppm, pct, sizeof(pct));
        snprintf(t, sizeof(t), "Account: v%u.%u, protocol fee %s", (unsigned)(version / 10u), (unsigned)(version % 10u), pct);
    }
    add_row(b, t, 0);
}

static void add_hex_halves(row_buffer *b, const uint8_t bytes[32]) {
    static const char HEX[] = "0123456789abcdef";
    char line[33];
    for (unsigned half = 0; half < 2; half++) {
        for (unsigned i = 0; i < 16; i++) {
            line[2 * i] = HEX[bytes[16 * half + i] >> 4];
            line[2 * i + 1] = HEX[bytes[16 * half + i] & 15u];
        }
        line[32] = '\0';
        add_row(b, line, 0);
    }
}

static int all_ff(const uint8_t v[32]) {
    for (unsigned i = 0; i < 32; i++) {
        if (v[i] != 0xff) return 0;
    }
    return 1;
}

/* eth.js aaveRows: an Aave call. What leaves the wallet (supply, repay), what reaches it (withdraw,
 * borrow), a collateral or E-Mode switch, or an allowance to borrow in its name. */
static void aave_line(row_buffer *b, const bvcc_aave *a, int token, const char *coin, const char *name, unsigned icon,
                      const char *label, const char *suffix) {
    char t[256], amt[128];
    const int unknown = !a->native && token < 0;
    if (a->all) {
        if (unknown) snprintf(t, sizeof(t), "%sall of unknown token%s", label, suffix);
        else snprintf(t, sizeof(t), "%sall your %s%s", label, name, suffix);
    } else if (unknown) {
        token_amount(-1, a->amount, amt, sizeof(amt));
        snprintf(t, sizeof(t), "%s%s of unknown token", label, amt);
    } else if (a->native) {
        fmt_amount(a->amount, 18, amt, sizeof(amt));
        snprintf(t, sizeof(t), "%s%s %s", label, amt, coin);
    } else {
        token_amount(token, a->amount, amt, sizeof(amt));
        snprintf(t, sizeof(t), "%s%s", label, amt);
    }
    if (unknown) {
        add_row(b, t, 1);
        add_address(b, a->asset, 1);
    } else {
        add_icon_row(b, t, icon, 0);
    }
}

static void aave_rows(const bvcc_uop_review *r, const bvcc_call *c, const char *coin, const char *pct, char title[24],
                      row_buffer *b) {
    const bvcc_aave *a = &c->aave;
    char t[256], amt[128];
    if (a->action == BVCC_AAVE_DELEGATE) {
        const char *who = known_spender(r->chain_id, a->delegatee);
        const char *debt = bvcc_aave_debt_symbol(r->chain_id);
        const int revoke = all_zero(a->amount, 32);
        snprintf(t, sizeof(t), "Aave debt token: %s", debt ? debt : "?");
        add_row(b, t, 0);
        add_address(b, c->target, 0);
        snprintf(t, sizeof(t), "May borrow in your name:%s%s", who ? " " : "", who ? who : "");
        add_row(b, t, 0);
        add_address(b, a->delegatee, !who);
        if (revoke) {
            add_row(b, "Allowance: 0 (revoke)", 0);
        } else if (all_ff(a->amount)) {
            add_row(b, "Allowance: UNLIMITED", 1);
        } else {
            fmt_amount(a->amount, 18, amt, sizeof(amt));
            snprintf(t, sizeof(t), "Allowance: %s W%s", amt, coin);
            add_row(b, t, 0);
        }
        if (!revoke) add_row(b, "The debt would be this wallet's", !who);
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "%s", revoke ? "REVOKE BORROWING" : "ALLOW BORROWING");
        return;
    }
    const int token = a->has_asset ? known_token(r->chain_id, a->asset) : -1;
    const int unknown = a->has_asset && token < 0;
    const char *name = a->native ? coin : token >= 0 ? token_symbol(token) : "unknown token";
    const unsigned icon = a->native ? bvcc_eth_native_icon(r->chain_id) : token >= 0 ? token_icon(token) : 0;
    if (a->native) {
        snprintf(t, sizeof(t), "Aave %s gateway", coin);
        add_row(b, t, 0);
    } else {
        add_row(b, "Aave V3 Pool", 0);
    }
    add_address(b, c->target, 0);
    switch (a->action) {
    case BVCC_AAVE_SUPPLY:
        aave_line(b, a, token, coin, name, icon, "Supply: ", "");
        if (a->native) {
            snprintf(t, sizeof(t), "Supplied as W%s", coin);
            add_row(b, t, 0);
        }
        add_self_row(b, "For: this wallet");
        if (a->permit) add_row(b, "With the permit you signed", 0);
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "AAVE SUPPLY");
        return;
    case BVCC_AAVE_WITHDRAW:
    case BVCC_AAVE_BORROW: {
        const int borrow = a->action == BVCC_AAVE_BORROW;
        aave_line(b, a, token, coin, name, icon, borrow ? "Borrow: " : "Withdraw: ", "");
        if (a->native) {
            snprintf(t, sizeof(t), "Paid as %s", coin);
            add_row(b, t, 0);
        }
        if (borrow) {
            add_row(b, "Variable rate", 0);
            add_row(b, "Owed by: this wallet", 0);
        }
        add_self_row(b, "Recipient: this wallet");
        if (!c->fee_tokens || r->fee_ppm == 0) {
            add_row(b, "Protocol fee: none", 0);
        } else {
            snprintf(t, sizeof(t), "Protocol fee: %s of %s received", pct, name);
            add_row(b, t, 0);
        }
        snprintf(title, 24, "%s", borrow ? "AAVE BORROW" : "AAVE WITHDRAW");
        return;
    }
    case BVCC_AAVE_REPAY:
        aave_line(b, a, token, coin, name, icon, "Repay: ", a->all ? " debt" : "");
        if (a->native) {
            fmt_amount(a->sent, 18, amt, sizeof(amt));
            snprintf(t, sizeof(t), "%s sent: %s", coin, amt);
            add_row(b, t, 0);
            snprintf(t, sizeof(t), "Unused %s returned", coin);
            add_row(b, t, 0);
        }
        if (a->with_atokens) {
            snprintf(t, sizeof(t), "Paid with your supplied %s", name);
            add_row(b, t, 0);
        }
        add_row(b, "Variable-rate debt of: this wallet", 0);
        if (a->permit) add_row(b, "With the permit you signed", 0);
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "AAVE REPAY");
        return;
    case BVCC_AAVE_COLLATERAL:
        snprintf(t, sizeof(t), "%s%s as collateral", a->enable ? "Use " : "Stop using ", name);
        if (unknown) {
            add_row(b, t, 1);
            add_address(b, a->asset, 1);
        } else {
            add_icon_row(b, t, icon, 0);
        }
        add_self_row(b, "For: this wallet");
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "AAVE COLLATERAL");
        return;
    default:
        if (a->category == 0) snprintf(t, sizeof(t), "E-Mode: off");
        else snprintf(t, sizeof(t), "E-Mode category: %u", (unsigned)a->category);
        add_row(b, t, 0);
        add_self_row(b, "For: this wallet");
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "AAVE E-MODE");
        return;
    }
}

/* eth.js positionRows: a Uniswap position call. Deposits show the most each currency can cost,
 * withdrawals the least each pays; a v3 call on an existing position names no currency, so its
 * amounts are raw units. */
typedef struct {
    const bvcc_uop_review *r;
    const bvcc_call *c;
    const char *coin;
    int token[2], native[2];
} position_view;

static const char *pos_symbol(const position_view *v, unsigned i) {
    return v->native[i] ? v->coin : v->token[i] >= 0 ? token_symbol(v->token[i]) : "unknown token";
}
static unsigned pos_icon(const position_view *v, unsigned i) {
    return v->native[i] ? bvcc_eth_native_icon(v->r->chain_id) : v->token[i] >= 0 ? token_icon(v->token[i]) : 0;
}
static int pos_decimals(const position_view *v, unsigned i) {
    return v->native[i] ? 18 : v->token[i] >= 0 ? (int)token_decimals(v->token[i]) : -1;
}
static void pos_amounts(row_buffer *b, const position_view *v, const uint8_t list[2][32]) {
    char t[256], amt[128];
    for (unsigned i = 0; i < 2; i++) {
        if (!v->c->pos.has_currencies) {
            token_amount(-1, list[i], amt, sizeof(amt));
            snprintf(t, sizeof(t), "%s of token%u", amt, i);
            add_row(b, t, 1);
        } else if (v->native[i]) {
            fmt_amount(list[i], 18, amt, sizeof(amt));
            snprintf(t, sizeof(t), "%s %s", amt, v->coin);
            add_row(b, t, 0);
        } else {
            token_amount(v->token[i], list[i], amt, sizeof(amt));
            snprintf(t, sizeof(t), "%s%s", amt, v->token[i] >= 0 ? "" : " of unknown token");
            add_row(b, t, v->token[i] < 0);
        }
    }
}
static void pos_pool(row_buffer *b, const position_view *v) {
    char t[256];
    if (!v->c->pos.has_currencies) return;
    snprintf(t, sizeof(t), "Pool: %s / %s", pos_symbol(v, 0), pos_symbol(v, 1));
    add_icon_row(b, t, pos_icon(v, 0), pos_icon(v, 1));
    for (unsigned i = 0; i < 2; i++) if (!v->native[i] && v->token[i] < 0) add_address(b, v->c->pos.currencies[i], 1);
}
static void pos_sent(row_buffer *b, const position_view *v) {
    char t[256], amt[128];
    if (all_zero(v->c->amount, 32)) return;
    fmt_amount(v->c->amount, 18, amt, sizeof(amt));
    const int v3 = v->c->pos.version == 3;
    snprintf(t, sizeof(t), "%s sent%s%s: %s", v->coin, v3 ? " as W" : "", v3 ? v->coin : "", amt);
    add_row(b, t, 0);
    snprintf(t, sizeof(t), "Unused %s returned", v->coin);
    add_row(b, t, 0);
}
static void pos_fees(row_buffer *b, const position_view *v, const char *pct) {
    char t[256], names[96] = "";
    if (!v->c->fee_tokens || v->r->fee_ppm == 0) {
        add_row(b, "Protocol fee: none", 0);
        return;
    }
    for (unsigned i = 0; i < 2; i++) {
        if (!(v->c->fee_tokens & (1u << i))) continue;
        if (names[0]) strncat(names, " and ", sizeof(names) - strlen(names) - 1);
        strncat(names, pos_symbol(v, i), sizeof(names) - strlen(names) - 1);
    }
    snprintf(t, sizeof(t), "Protocol fee: %s of %s received", pct, names);
    add_row(b, t, 0);
}
static void pos_price(const position_view *v, const uint8_t sqrt_price[32], char *out, size_t cap) {
    if (bvcc_positions_format_price(sqrt_price, (unsigned)pos_decimals(v, 0), (unsigned)pos_decimals(v, 1), out, cap) < 0)
        snprintf(out, cap, "?");
}

static void position_rows(const bvcc_uop_review *r, const bvcc_call *c, const char *coin, const char *pct,
                          char title[24], row_buffer *b) {
    const bvcc_position *p = &c->pos;
    position_view v = {r, c, coin, {-1, -1}, {0, 0}};
    char t[256], amt[128];
    if (p->has_currencies) {
        for (unsigned i = 0; i < 2; i++) {
            v.native[i] = all_zero(p->currencies[i], 20);
            v.token[i] = v.native[i] ? -1 : known_token(r->chain_id, p->currencies[i]);
        }
    }
    add_row(b, p->version == 4 ? "Uniswap v4 positions" : "Uniswap v3 positions", 0);
    add_address(b, c->target, 0);
    if (p->has_token_id) {
        fmt_amount(p->token_id, 0, amt, sizeof(amt));
        snprintf(t, sizeof(t), "Position: #%s", amt);
        add_row(b, t, 0);
    }
    if (p->action == BVCC_POS_MINT) {
        char fee[24], spacing_text[32] = "";
        pos_pool(b, &v);
        if (p->version == 4) snprintf(spacing_text, sizeof(spacing_text), ", tick spacing %ld", (long)p->tick_spacing);
        if (p->fee == BVCC_POS_DYNAMIC_FEE) {
            snprintf(t, sizeof(t), "Fee: dynamic, set by the hook%s", spacing_text);
        } else {
            fmt_ppm(p->fee, fee, sizeof(fee));
            snprintf(t, sizeof(t), "Fee: %s%s", fee, spacing_text);
        }
        add_row(b, t, 0);
        if (p->version == 4) {
            if (all_zero(p->hooks, 20)) {
                add_row(b, "Hooks: none", 0);
            } else {
                add_row(b, "Hooks: UNREVIEWED CONTRACT", 1);
                add_address(b, p->hooks, 1);
            }
        }
        const int known = pos_decimals(&v, 0) >= 0 && pos_decimals(&v, 1) >= 0;
        char price[64], low[64], high[64];
        if (p->has_init) {
            add_row(b, "New pool, starting price:", 1);
            if (known) {
                pos_price(&v, p->init_sqrt_price, price, sizeof(price));
                snprintf(t, sizeof(t), "%s %s per %s", price, pos_symbol(&v, 1), pos_symbol(&v, 0));
            } else {
                fmt_amount(p->init_sqrt_price, 0, amt, sizeof(amt));
                snprintf(t, sizeof(t), "sqrtPriceX96 %s", amt);
            }
            add_row(b, t, 1);
        }
        int32_t spacing = 1, min_tick, max_tick;
        if (p->version == 4) spacing = p->tick_spacing;
        else if (p->fee == 100) spacing = 1;
        else if (p->fee == 500) spacing = 10;
        else if (p->fee == 3000) spacing = 60;
        else if (p->fee == 10000) spacing = 200;
        bvcc_positions_usable_ticks(spacing, &min_tick, &max_tick);
        if (p->tick_lower <= min_tick && p->tick_upper >= max_tick) {
            add_row(b, "Price range: full range", 0);
        } else if (!known) {
            add_row(b, "Price range, ticks:", 0);
            snprintf(t, sizeof(t), "%ld to %ld", (long)p->tick_lower, (long)p->tick_upper);
            add_row(b, t, 0);
        } else {
            uint8_t sqrt_price[32];
            if (p->tick_lower <= min_tick) snprintf(low, sizeof(low), "0");
            else if (bvcc_positions_sqrt_at_tick(p->tick_lower, sqrt_price)) pos_price(&v, sqrt_price, low, sizeof(low));
            else snprintf(low, sizeof(low), "?");
            if (p->tick_upper >= max_tick) snprintf(high, sizeof(high), "infinity");
            else if (bvcc_positions_sqrt_at_tick(p->tick_upper, sqrt_price)) pos_price(&v, sqrt_price, high, sizeof(high));
            else snprintf(high, sizeof(high), "?");
            snprintf(t, sizeof(t), "Price range, %s per %s:", pos_symbol(&v, 1), pos_symbol(&v, 0));
            add_row(b, t, 0);
            snprintf(t, sizeof(t), "%s to %s", low, high);
            add_row(b, t, 0);
        }
        add_row(b, "Deposit at most:", 0);
        pos_amounts(b, &v, p->pay);
        pos_sent(b, &v);
        if (p->permit) add_row(b, "With the Permit2 permit you signed", 0);
        if (p->hook_data_bytes) {
            snprintf(t, sizeof(t), "Hook data: %u bytes", (unsigned)p->hook_data_bytes);
            add_row(b, t, 0);
        }
        add_self_row(b, "Position NFT to: this wallet");
        add_row(b, "Protocol fee: none", 0);
        snprintf(title, 24, "NEW POSITION");
        return;
    }
    if (p->action == BVCC_POS_INCREASE) {
        pos_pool(b, &v);
        if (!p->has_currencies) add_row(b, "Tokens not named by the call", 1);
        add_row(b, "Deposit at most:", 0);
        pos_amounts(b, &v, p->pay);
        pos_sent(b, &v);
        if (p->permit) add_row(b, "With the Permit2 permit you signed", 0);
        if (p->hook_data_bytes) {
            snprintf(t, sizeof(t), "Hook data: %u bytes", (unsigned)p->hook_data_bytes);
            add_row(b, t, 0);
        }
        pos_fees(b, &v, pct);
        snprintf(title, 24, "ADD LIQUIDITY");
        return;
    }
    /* decrease, collect, burn: what reaches this wallet */
    pos_pool(b, &v);
    if (!p->has_currencies && (p->has_receive || p->collects)) add_row(b, "Tokens not named by the call", 1);
    if (p->has_liquidity && !all_zero(p->liquidity, 32)) {
        fmt_amount(p->liquidity, 0, amt, sizeof(amt));
        snprintf(t, sizeof(t), "Liquidity removed: %s", amt);
        add_row(b, t, 0);
    }
    const uint8_t (*mins)[32] = p->unwraps && !p->has_receive ? p->sweep_mins : p->has_receive ? p->receive : NULL;
    /* Collecting fees sets no minimum worth showing: only an amount above zero. */
    if (mins && (p->action != BVCC_POS_COLLECT || !all_zero(mins[0], 32) || !all_zero(mins[1], 32))) {
        add_row(b, "Receive at least:", 0);
        pos_amounts(b, &v, mins);
    }
    if (p->unwraps) {
        snprintf(t, sizeof(t), "W%s paid as %s", coin, coin);
        add_row(b, t, 0);
    }
    if (p->version == 4 || p->collects) {
        add_row(b, p->action == BVCC_POS_COLLECT ? "Collects the position's fees" : "Plus the position's uncollected fees", 0);
    } else if (p->action == BVCC_POS_DECREASE) {
        add_row(b, "Kept in the position until collected", 0);
    }
    if (p->burns) add_row(b, "Then burns the position NFT", 0);
    if (p->hook_data_bytes) {
        snprintf(t, sizeof(t), "Hook data: %u bytes", (unsigned)p->hook_data_bytes);
        add_row(b, t, 0);
    }
    if (p->version == 4 || p->collects) add_self_row(b, "Recipient: this wallet");
    pos_fees(b, &v, pct);
    snprintf(title, 24, "%s", p->action == BVCC_POS_COLLECT ? "COLLECT FEES" : p->action == BVCC_POS_BURN ? "CLOSE POSITION" : "REMOVE LIQUIDITY");
}

unsigned bvcc_eth_call_rows(const bvcc_uop_review *r, unsigned index, char title[24], bvcc_row *rows,
                            unsigned max_rows) {
    row_buffer b = {rows, max_rows, 0, 0};
    char t1[256], t2[256], pct[24], amt[128];
    if (index >= r->call_count) return 0;
    const bvcc_call *c = &r->calls[index];
    const char *coin = bvcc_eth_native_symbol(r->chain_id);
    if (!coin) return 0;
    fmt_ppm(r->fee_ppm, pct, sizeof(pct));
    if (c->kind == BVCC_CALL_BLIND) {
        snprintf(title, 24, "BLIND CALL");
        add_row(&b, "NOT DECODED: blind signing is on", 1);
        add_row(&b, "Contract:", 0);
        add_address(&b, c->target, 0);
        if (c->has_selector) {
            snprintf(t1, sizeof(t1), "Function: 0x%02x%02x%02x%02x", c->selector[0], c->selector[1], c->selector[2],
                     c->selector[3]);
        } else {
            snprintf(t1, sizeof(t1), "Function: none");
        }
        add_row(&b, t1, 0);
        fmt_amount(c->amount, 18, amt, sizeof(amt));
        snprintf(t1, sizeof(t1), "%s sent: %s %s", coin, amt, coin);
        add_row(&b, t1, 0);
        snprintf(t1, sizeof(t1), "Data: %u bytes, keccak256:", (unsigned)c->data_len);
        add_row(&b, t1, 0);
        add_hex_halves(&b, c->data_hash);
        if (r->fee_ppm == 0) {
            add_row(&b, "Protocol fee: none", 0);
        } else {
            snprintf(t1, sizeof(t1), "Protocol fee: %s of tokens received", pct);
            add_row(&b, t1, 0);
        }
    } else if (c->kind == BVCC_CALL_NATIVE) {
        snprintf(title, 24, "SEND %s", coin);
        add_row(&b, "To:", 0);
        add_address(&b, c->party, 0);
        fmt_amount(c->amount, 18, amt, sizeof(amt));
        snprintf(t1, sizeof(t1), "Amount: %s %s", amt, coin);
        add_icon_row(&b, t1, bvcc_eth_native_icon(r->chain_id), 0);
        fmt_amount(c->fee, 18, amt, sizeof(amt));
        snprintf(t1, sizeof(t1), "Protocol fee (%s): %s %s", pct, amt, coin);
        fmt_amount(c->net, 18, amt, sizeof(amt));
        snprintf(t2, sizeof(t2), "Recipient gets: %s %s", amt, coin);
        fee_rows(&b, r->fee_ppm, t1, t2);
    } else if (c->kind == BVCC_CALL_TRANSFER || c->kind == BVCC_CALL_APPROVE) {
        const char *symbol = c->token >= 0 ? token_symbol(c->token) : "TOKEN";
        if (c->token >= 0) {
            snprintf(t1, sizeof(t1), "Token: %s", symbol);
            add_icon_row(&b, t1, token_icon(c->token), 0);
        } else {
            add_row(&b, "Token: unknown, raw units", 1);
        }
        add_address(&b, c->target, 0);
        if (c->kind == BVCC_CALL_TRANSFER) {
            snprintf(title, 24, "SEND %s", symbol);
            add_row(&b, "To:", 0);
            add_address(&b, c->party, 0);
            token_amount(c->token, c->amount, amt, sizeof(amt));
            snprintf(t1, sizeof(t1), "Amount: %s", amt);
            add_row(&b, t1, 0);
            token_amount(c->token, c->fee, amt, sizeof(amt));
            snprintf(t1, sizeof(t1), "Protocol fee (%s): %s", pct, amt);
            token_amount(c->token, c->net, amt, sizeof(amt));
            snprintf(t2, sizeof(t2), "Total debited: %s", amt);
            fee_rows(&b, r->fee_ppm, t1, t2);
        } else {
            const int revoke = all_zero(c->amount, 32);
            snprintf(title, 24, "%s %s", revoke ? "REVOKE" : "APPROVE", symbol);
            const char *spender = known_spender(r->chain_id, c->party);
            if (spender) {
                snprintf(t1, sizeof(t1), "Spender: %s", spender);
                add_row(&b, t1, 0);
            } else {
                add_row(&b, "Spender:", 0);
            }
            add_address(&b, c->party, 0);
            if (revoke) {
                add_row(&b, "Allowance: 0 (revoke)", 0);
            } else if (all_ff(c->amount)) {
                add_row(&b, "Allowance: UNLIMITED", 1);
            } else {
                token_amount(c->token, c->amount, amt, sizeof(amt));
                snprintf(t1, sizeof(t1), "Allowance: %s", amt);
                add_row(&b, t1, 0);
            }
            add_row(&b, "Protocol fee: none", 0);
        }
    } else if (c->kind == BVCC_CALL_PERMIT2) {
        const char *symbol = c->token >= 0 ? token_symbol(c->token) : "TOKEN";
        const char *spender = known_spender(r->chain_id, c->party);
        const int revoke = all_zero(c->amount, 32);
        uint8_t until[32] = {0};
        snprintf(title, 24, "%s %s", revoke ? "REVOKE" : "APPROVE", symbol);
        if (c->token >= 0) {
            snprintf(t1, sizeof(t1), "Token: %s", symbol);
            add_icon_row(&b, t1, token_icon(c->token), 0);
        } else {
            add_row(&b, "Token: unknown, raw units", 1);
        }
        add_address(&b, c->token_address, 0);
        snprintf(t1, sizeof(t1), "Via Permit2, to:%s%s", spender ? " " : "", spender ? spender : "");
        add_row(&b, t1, 0);
        add_address(&b, c->party, 0);
        if (revoke) {
            add_row(&b, "Allowance: 0 (revoke)", 0);
        } else if (is_max_uint160(c->amount)) {
            add_row(&b, "Allowance: UNLIMITED", 1);
        } else {
            token_amount(c->token, c->amount, amt, sizeof(amt));
            snprintf(t1, sizeof(t1), "Allowance: %s", amt);
            add_row(&b, t1, 0);
        }
        for (unsigned i = 0; i < 6; i++) until[31 - i] = (uint8_t)(c->expiration >> (8 * i));
        if (c->expiration == 0) snprintf(amt, sizeof(amt), "this block only");
        else utc_or_never(until, amt, sizeof(amt));
        snprintf(t1, sizeof(t1), "Until: %s", amt);
        add_row(&b, t1, 0);
        add_row(&b, "Protocol fee: none", 0);
    } else if (c->kind == BVCC_CALL_ROUTER) {
        const int native_out = all_zero(c->token_out_address, 20);
        snprintf(title, 24, "SWAP");
        snprintf(t1, sizeof(t1), "Router: %s", UNIVERSAL_ROUTER_NAME);
        add_row(&b, t1, 0);
        add_address(&b, c->target, 0);
        router_side(&b, c->exact_out ? "Sell at most: " : "Sell: ", c->native_in ? coin : NULL, c->token, c->token_address, c->amount,
                    c->native_in ? bvcc_eth_native_icon(r->chain_id) : c->token >= 0 ? token_icon(c->token) : 0,
                    native_out ? bvcc_eth_native_icon(r->chain_id) : c->token_out >= 0 ? token_icon(c->token_out) : 0);
        /* The amount bought on its own row leaves room for the two logos beside "Sell". */
        add_row(&b, "Receive at least:", !native_out && c->token_out < 0);
        router_side(&b, "", native_out ? coin : NULL, c->token_out, c->token_out_address, c->amount_out_min, 0, 0);
        if (all_zero(c->amount_out_min, 32)) add_row(&b, "NO MINIMUM: you may receive nothing", 1);
        if (c->with_permit) add_row(&b, "With the Permit2 permit you signed", 0);
        if (c->app_fee_ppm) {
            char app[24];
            fmt_ppm(c->app_fee_ppm, app, sizeof(app));
            snprintf(t1, sizeof(t1), "App fee: %s, to another address", app);
            add_row(&b, t1, 0);
        }
        add_self_row(&b, "Recipient: this wallet");
        if (c->fee_applies) {
            snprintf(t1, sizeof(t1), "Protocol fee: %s of %s received", pct, c->token_out >= 0 ? token_symbol(c->token_out) : "the tokens");
            token_amount(c->token_out, c->fee, amt, sizeof(amt));
            snprintf(t2, sizeof(t2), "(at least %s)", amt);
            fee_rows(&b, r->fee_ppm, t1, t2);
        } else {
            add_row(&b, "Protocol fee: none", 0);
        }
    } else if (c->kind == BVCC_CALL_SWAP) {
        snprintf(title, 24, "SWAP");
        snprintf(t1, sizeof(t1), "Router: %s", ROUTER_NAME);
        add_row(&b, t1, 0);
        add_address(&b, c->target, 0);
        if (c->native_in) {
            fmt_amount(c->amount, 18, amt, sizeof(amt));
            snprintf(t1, sizeof(t1), "Sell: %s %s (as %s)", amt, coin, token_symbol(c->token));
        } else {
            token_amount(c->token, c->amount, amt, sizeof(amt));
            snprintf(t1, sizeof(t1), "Sell: %s", amt);
        }
        add_icon_row(&b, t1, c->native_in ? bvcc_eth_native_icon(r->chain_id) : token_icon(c->token),
                     token_icon(c->token_out));
        /* The amount on its own row leaves room for the two logos beside "Sell" (they span two rows). */
        add_row(&b, "Receive at least:", 0);
        token_amount(c->token_out, c->amount_out_min, amt, sizeof(amt));
        add_row(&b, amt, 0);
        fmt_ppm(c->pool_fee, pct, sizeof(pct));
        snprintf(t1, sizeof(t1), "Pool fee tier: %s", pct);
        fmt_ppm(r->fee_ppm, pct, sizeof(pct));
        add_row(&b, t1, 0);
        if (memcmp(c->party, r->sender, 20) == 0) {
            add_self_row(&b, "Recipient: this wallet");
            snprintf(t1, sizeof(t1), "Protocol fee: %s of %s received", pct, token_symbol(c->token_out));
            token_amount(c->token_out, c->fee, amt, sizeof(amt));
            snprintf(t2, sizeof(t2), "(at least %s)", amt);
            fee_rows(&b, r->fee_ppm, t1, t2);
        } else {
            add_row(&b, "Recipient: OTHER ADDRESS", 1);
            add_address(&b, c->party, 1);
            add_row(&b, "Protocol fee: none", 0);
        }
    } else if (c->kind == BVCC_CALL_POSITION) {
        position_rows(r, c, coin, pct, title, &b);
    } else if (c->kind == BVCC_CALL_AAVE) {
        aave_rows(r, c, coin, pct, title, &b);
    } else {
        return 0;
    }
    return b.overflow ? 0 : b.n;
}

unsigned bvcc_eth_summary_rows(const bvcc_uop_review *r, bvcc_row *rows, unsigned max_rows) {
    row_buffer b = {rows, max_rows, 0, 0};
    char t[160], amt[128];
    const char *name = bvcc_eth_chain_name(r->chain_id);
    snprintf(t, sizeof(t), "Network: %s (%lu)", name ? name : "?", (unsigned long)r->chain_id);
    add_icon_row(&b, t, bvcc_eth_network_icon(r->chain_id), 0);
    add_row(&b, "From (this device's wallet):", 0);
    add_address(&b, r->sender, 0);
    account_row(&b, r->account_version, r->fee_ppm);
    fmt_amount(r->max_gas_cost, 18, amt, sizeof(amt));
    snprintf(t, sizeof(t), "Max network fee: %s %s", amt, bvcc_eth_native_symbol(r->chain_id));
    add_row(&b, t, 0);
    snprintf(t, sizeof(t), "Nonce: %llu", (unsigned long long)r->nonce);
    add_row(&b, t, 0);
    if (bvcc_eth_format_utc(r->valid_until, amt, sizeof(amt)) < 0) snprintf(amt, sizeof(amt), "?");
    snprintf(t, sizeof(t), "Expires: %s", amt);
    add_row(&b, t, 0);
    add_row(&b, "Operation hash:", 0);
    add_hex_halves(&b, r->user_op_hash);
    return b.overflow ? 0 : b.n;
}

/* One part of a review: its name and rows (0 rows: does not fit). */
typedef unsigned (*part_fn)(const void *review, unsigned part, char name[24], bvcc_row *rows, unsigned max_rows);

/* Splits `parts` parts into screens of BVCC_SCREEN_ROWS rows titled "<n>/<total> <NAME>"
 * (eth.js pageParts). Returns the number of screens (0 if a part does not fit) and fills
 * `title`, `rows` and `count` when `index` is below it. */
static unsigned page_parts(const void *review, unsigned parts, part_fn fn, bvcc_row *part, unsigned part_rows,
                           unsigned index, char title[24], bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count) {
    char name[24];
    unsigned total = 0, found = 0;
    *count = 0;
    title[0] = '\0';
    /* Pass 0 counts the screens; pass 1 fills screen `index`. */
    for (unsigned pass = 0; pass < 2; pass++) {
        unsigned screen = 0;
        for (unsigned p = 0; p < parts; p++) {
            unsigned n = fn(review, p, name, part, part_rows);
            if (n == 0) return 0;
            for (unsigned first = 0; first < n; first += BVCC_SCREEN_ROWS, screen++) {
                if (pass == 0 || screen != index) continue;
                unsigned take = n - first < BVCC_SCREEN_ROWS ? n - first : BVCC_SCREEN_ROWS;
                memcpy(rows, part + first, take * sizeof(bvcc_row));
                fit_icons(rows, take);
                *count = take;
                char full[64];
                snprintf(full, sizeof(full), "%u/%u %s", index + 1, total, name);
                size_t len = strlen(full) < 23 ? strlen(full) : 23;
                memcpy(title, full, len);
                title[len] = '\0';
                found = 1;
            }
        }
        total = screen;
        if (index >= total) return total;
    }
    return found ? total : 0;
}

static unsigned uop_part(const void *review, unsigned p, char name[24], bvcc_row *rows, unsigned max_rows) {
    const bvcc_uop_review *r = (const bvcc_uop_review *)review;
    if (p < r->call_count) return bvcc_eth_call_rows(r, p, name, rows, max_rows);
    snprintf(name, 24, "SUMMARY");
    return bvcc_eth_summary_rows(r, rows, max_rows);
}

unsigned bvcc_eth_screen(const bvcc_uop_review *r, unsigned index, char title[24], bvcc_row rows[BVCC_SCREEN_ROWS],
                         unsigned *count) {
    bvcc_row part[BVCC_PART_ROWS];
    return page_parts(r, (unsigned)r->call_count + 1u, uop_part, part, BVCC_PART_ROWS, index, title, rows, count);
}

unsigned bvcc_eth_binding_rows(const uint8_t wallet[20], const uint8_t factory[20], const uint8_t implementation[20],
                               const uint8_t fingerprint[32], bvcc_row *rows, unsigned max_rows) {
    row_buffer b = {rows, max_rows, 0, 0};
    uint8_t version;
    uint32_t fee_ppm;
    if (!bvcc_eth_account_logic(implementation, factory, 0, &version, &fee_ppm)) return 0;
    add_row(&b, "Binds this key. Same address on every chain.", 0);
    add_row(&b, "Wallet address:", 0);
    add_address(&b, wallet, 0);
    add_row(&b, "Factory:", 0);
    add_address(&b, factory, 0);
    account_row(&b, version, fee_ppm);
    add_row(&b, "This device key (SHA-256):", 0);
    add_hex_halves(&b, fingerprint);
    return b.overflow ? 0 : b.n;
}

unsigned bvcc_eth_contact_rows(const uint8_t address[20], const char *name, const char *replaces, bvcc_row *rows,
                               unsigned max_rows) {
    row_buffer b = {rows, max_rows, 0, 0};
    char t[BVCC_ROW_CHARS + 1], a[43];
    if (!name || !bvcc_contact_name_ok(name, strlen(name))) return 0;
    if (replaces && !bvcc_contact_name_ok(replaces, strlen(replaces))) return 0;
    snprintf(t, sizeof(t), "Name: %s", name);
    add_row_tone(&b, t, 0, BVCC_TONE_CONTACT);
    add_row(&b, "Address:", 0);
    bvcc_eth_checksum(address, a);
    add_row(&b, a, 0); /* not add_address: the screen is about this very address */
    if (replaces) {
        snprintf(t, sizeof(t), "Replaces the name: %s", replaces);
        add_row(&b, t, 1);
    }
    add_row(&b, "Check every character against a source", 1);
    add_row(&b, "you trust, not only this computer.", 1);
    add_row(&b, "Reviews will then show under it:", 0);
    snprintf(t, sizeof(t), "Contact: %s", name);
    add_row_tone(&b, t, 0, BVCC_TONE_CONTACT);
    return b.overflow ? 0 : b.n;
}

// ---------------------------------------------------------------------------
// Messages and typed data for dApps (ERC-1271 / ERC-7739).
// Mirrors eth.js reviewMessageRequest / messageScreens and reviewTypedRequest /
// typedScreens. The device derives its wallet from its own key and rebuilds every
// digest it signs from the fields it shows.
// ---------------------------------------------------------------------------

static const char ACCOUNT_EIP712_NAME[] = "BVCC Quantum Wallet";
static const char ACCOUNT_EIP712_VERSION[] = "1";
static const char SIWE_SUFFIX[] = " wants you to sign in with your Ethereum account:";
static const char PERMIT2_SINGLE_TYPE[] = "PermitSingle(PermitDetails details,address spender,uint256 sigDeadline)"
                                          "PermitDetails(address token,uint160 amount,uint48 expiration,uint48 nonce)";
static const char PERMIT2_DETAILS_TYPE[] = "PermitDetails(address token,uint160 amount,uint48 expiration,uint48 nonce)";
static const char PERMIT2_BATCH_TYPE[] = "PermitBatch(PermitDetails[] details,address spender,uint256 sigDeadline)"
                                         "PermitDetails(address token,uint160 amount,uint48 expiration,uint48 nonce)";
static const char PERMIT_2612_TYPE[] =
    "Permit(address owner,address spender,uint256 value,uint256 nonce,uint256 deadline)";
/* Uniswap Permit2, the same address on every chain. */
#define MSG_PART_ROWS 96u

static int erc1271_logic(const uint8_t implementation[20], const uint8_t factory[20], uint64_t chain_id,
                         uint8_t *version, uint32_t *fee_ppm) {
    return bvcc_eth_account_logic(implementation, factory, chain_id, version, fee_ppm);
}

static void keccak_update_text(bvcc_keccak_ctx *c, const char *text) {
    bvcc_keccak256_update(c, (const uint8_t *)text, strlen(text));
}

/* keccak256("\x19\x01" || separator || structHash) */
static void typed_data_hash(const uint8_t separator[32], const uint8_t struct_hash[32], uint8_t out[32]) {
    static const uint8_t PREFIX[2] = {0x19, 0x01};
    bvcc_keccak_ctx c;
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, PREFIX, 2);
    bvcc_keccak256_update(&c, separator, 32);
    bvcc_keccak256_update(&c, struct_hash, 32);
    bvcc_keccak256_final(&c, out);
}

/* EIP-712 domain separator; `version` NULL for a domain without one (Permit2). */
static void domain_separator(const char *name, const char *version, uint64_t chain_id, const uint8_t contract[20],
                             uint8_t out[32]) {
    uint8_t h[32], w[32];
    bvcc_keccak_ctx c;
    keccak_text(version ? "EIP712Domain(string name,string version,uint256 chainId,address verifyingContract)"
                        : "EIP712Domain(string name,uint256 chainId,address verifyingContract)",
                h);
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, h, 32);
    keccak_text(name, h);
    bvcc_keccak256_update(&c, h, 32);
    if (version) {
        keccak_text(version, h);
        bvcc_keccak256_update(&c, h, 32);
    }
    word_u64(w, chain_id);
    bvcc_keccak256_update(&c, w, 32);
    word_address(w, contract);
    bvcc_keccak256_update(&c, w, 32);
    bvcc_keccak256_final(&c, out);
}

/* EIP-191: keccak256("\x19Ethereum Signed Message:\n" || decimal length || message). */
static void eip191_hash(const uint8_t *message, size_t len, uint8_t out[32]) {
    char prefix[48];
    int n = snprintf(prefix, sizeof(prefix), "\x19" "Ethereum Signed Message:\n%u", (unsigned)len);
    bvcc_keccak_ctx c;
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, (const uint8_t *)prefix, (size_t)n);
    bvcc_keccak256_update(&c, message, len);
    bvcc_keccak256_final(&c, out);
}

/* ERC-7739 TypedDataSign digest over the account's domain fields (salt 0); the type string is
 * `type_len` bytes, not NUL-terminated (a blind request's points into the request). */
static void typed_data_sign_digest_n(uint64_t chain_id, const uint8_t wallet[20], const uint8_t app_separator[32],
                                     const char *contents_name, const char *contents_type, size_t type_len,
                                     const uint8_t contents_hash[32], uint8_t out[32]) {
    uint8_t typehash[32], st[32], h[32], w[32];
    bvcc_keccak_ctx c;
    bvcc_keccak256_init(&c);
    keccak_update_text(&c, "TypedDataSign(");
    keccak_update_text(&c, contents_name);
    keccak_update_text(&c, " contents,string name,string version,uint256 chainId,address verifyingContract,bytes32 salt)");
    bvcc_keccak256_update(&c, (const uint8_t *)contents_type, type_len);
    bvcc_keccak256_final(&c, typehash);
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, typehash, 32);
    bvcc_keccak256_update(&c, contents_hash, 32);
    keccak_text(ACCOUNT_EIP712_NAME, h);
    bvcc_keccak256_update(&c, h, 32);
    keccak_text(ACCOUNT_EIP712_VERSION, h);
    bvcc_keccak256_update(&c, h, 32);
    word_u64(w, chain_id);
    bvcc_keccak256_update(&c, w, 32);
    word_address(w, wallet);
    bvcc_keccak256_update(&c, w, 32);
    memset(w, 0, 32);
    bvcc_keccak256_update(&c, w, 32);
    bvcc_keccak256_final(&c, st);
    typed_data_hash(app_separator, st, out);
}

static void typed_data_sign_digest(uint64_t chain_id, const uint8_t wallet[20], const uint8_t app_separator[32],
                                   const char *contents_name, const char *contents_type,
                                   const uint8_t contents_hash[32], uint8_t out[32]) {
    typed_data_sign_digest_n(chain_id, wallet, app_separator, contents_name, contents_type, strlen(contents_type),
                             contents_hash, out);
}

/* eth.js domainSeparator: the EIP-712 domain of the fields a blind request has, in the standard order. */
static void blind_domain_separator(const bvcc_typed_review *r, uint8_t out[32]) {
    static const char *const FIELDS[] = {"string name", "string version", "uint256 chainId", "address verifyingContract",
                                         "bytes32 salt"};
    char type[128] = "EIP712Domain(";
    uint8_t h[32], w[32];
    bvcc_keccak_ctx c;
    int first = 1;
    for (unsigned i = 0; i < 5; i++) {
        if (!(r->domain_fields & (1u << i))) continue;
        if (!first) strcat(type, ",");
        strcat(type, FIELDS[i]);
        first = 0;
    }
    strcat(type, ")");
    keccak_text(type, h);
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, h, 32);
    if (r->domain_fields & BVCC_DOMAIN_NAME) {
        keccak_text(r->name, h);
        bvcc_keccak256_update(&c, h, 32);
    }
    if (r->domain_fields & BVCC_DOMAIN_VERSION) {
        keccak_text(r->version, h);
        bvcc_keccak256_update(&c, h, 32);
    }
    if (r->domain_fields & BVCC_DOMAIN_CHAIN_ID) bvcc_keccak256_update(&c, r->domain_chain, 32);
    if (r->domain_fields & BVCC_DOMAIN_VERIFYING_CONTRACT) {
        word_address(w, r->verifying);
        bvcc_keccak256_update(&c, w, 32);
    }
    if (r->domain_fields & BVCC_DOMAIN_SALT) bvcc_keccak256_update(&c, r->salt, 32);
    bvcc_keccak256_final(&c, out);
}

/* Rows a text takes once wrapped, line by line (an empty line is one row). */
static size_t text_row_count(const uint8_t *m, size_t n) {
    size_t rows = 0, start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || m[i] == '\n') {
            size_t len = i - start;
            rows += len == 0 ? 1 : (len + BVCC_ROW_CHARS - 1) / BVCC_ROW_CHARS;
            start = i + 1;
        }
    }
    return rows;
}

typedef struct {
    const uint8_t *domain;
    size_t domain_len;
    const uint8_t *address; /* 42 characters, "0x" + hex */
    int chain;              /* 0 no "Chain ID: " line, 1 valid, -1 invalid */
    uint64_t chain_id;
} siwe_fields;

/* Sign-In with Ethereum (EIP-4361) fields, as eth.js parseSiwe. Returns 1 for SIWE. */
static int parse_siwe(const uint8_t *m, size_t n, siwe_fields *f) {
    const size_t suffix = sizeof(SIWE_SUFFIX) - 1;
    size_t e0 = 0;
    while (e0 < n && m[e0] != '\n') e0++;
    if (e0 == n || e0 <= suffix || memcmp(m + e0 - suffix, SIWE_SUFFIX, suffix) != 0) return 0;
    size_t s1 = e0 + 1, e1 = s1;
    while (e1 < n && m[e1] != '\n') e1++;
    if (e1 - s1 != 42 || m[s1] != '0' || m[s1 + 1] != 'x') return 0;
    for (size_t i = 2; i < 42; i++) {
        const uint8_t ch = m[s1 + i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) return 0;
    }
    f->domain = m;
    f->domain_len = e0 - suffix;
    f->address = m + s1;
    f->chain = 0;
    f->chain_id = 0;
    for (size_t start = 0; start <= n;) {
        size_t end = start;
        while (end < n && m[end] != '\n') end++;
        if (end - start >= 10 && memcmp(m + start, "Chain ID: ", 10) == 0) {
            const size_t vlen = end - start - 10;
            int ok = vlen >= 1 && vlen <= 15;
            uint64_t v = 0;
            for (size_t i = 0; ok && i < vlen; i++) {
                const uint8_t ch = m[start + 10 + i];
                if (ch < '0' || ch > '9') ok = 0;
                else v = v * 10u + (uint64_t)(ch - '0');
            }
            f->chain = ok ? 1 : -1;
            f->chain_id = v;
            break;
        }
        if (end == n) break;
        start = end + 1;
    }
    return 1;
}

bvcc_uop_status bvcc_eth_review_msg(const uint8_t *r, size_t len, const uint8_t public_key_hash[32],
                                    bvcc_msg_review *out) {
    memset(out, 0, sizeof(*out));
    if (r == NULL || len < BVCC_MSG_HEADER_BYTES) return BVCC_UOP_FORMAT;
    const size_t n = (size_t)be_read(r + 48, 2);
    if (n < 1 || n > BVCC_MSG_MAX_BYTES || len != BVCC_MSG_HEADER_BYTES + n) return BVCC_UOP_FORMAT;
    const uint64_t chain_id = be_read(r, 8);
    if (bvcc_eth_chain_name(chain_id) == NULL) return BVCC_UOP_CHAIN;
    if (!erc1271_logic(r + 28, r + 8, chain_id, &out->account_version, &out->fee_ppm)) {
        out->account_version = 0;
        out->fee_ppm = 0;
        return BVCC_UOP_IMPLEMENTATION;
    }
    out->chain_id = chain_id;
    memcpy(out->factory, r + 8, 20);
    memcpy(out->implementation, r + 28, 20);
    bvcc_eth_clone_address(out->factory, out->implementation, public_key_hash, out->wallet);
    out->message = r + BVCC_MSG_HEADER_BYTES;
    out->message_len = n;
    int text = 1;
    for (size_t i = 0; i < n; i++) {
        const uint8_t ch = out->message[i];
        if (!(ch == '\n' || (ch >= 0x20 && ch <= 0x7e))) text = 0;
    }
    if (!text) {
        out->mode = BVCC_MSG_HEX;
    } else if (text_row_count(out->message, n) > BVCC_MAX_TEXT_ROWS) {
        out->mode = BVCC_MSG_LONG;
    } else {
        siwe_fields f;
        out->mode = parse_siwe(out->message, n, &f) ? BVCC_MSG_SIWE : BVCC_MSG_TEXT;
    }
    uint8_t account[32], st[32], h[32];
    eip191_hash(out->message, n, out->eip191);
    keccak_text("PersonalSign(bytes prefixed)", h);
    bvcc_keccak_ctx c;
    bvcc_keccak256_init(&c);
    bvcc_keccak256_update(&c, h, 32);
    bvcc_keccak256_update(&c, out->eip191, 32);
    bvcc_keccak256_final(&c, st);
    domain_separator(ACCOUNT_EIP712_NAME, ACCOUNT_EIP712_VERSION, chain_id, out->wallet, account);
    typed_data_hash(account, st, out->digest);
    return BVCC_UOP_OK;
}

/* Each line of a text as rows (eth.js textRows). */
static void add_text_rows(row_buffer *b, const uint8_t *m, size_t n) {
    static char line[BVCC_MSG_MAX_BYTES + 1];
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || m[i] == '\n') {
            memcpy(line, m + start, i - start);
            line[i - start] = '\0';
            add_row_tone(b, line, 0, BVCC_TONE_TEXT); /* the dApp's own words: never coloured as ours */
            start = i + 1;
        }
    }
}

/* Summary of a message or permit: network, wallet, account and the hash the dApp checks. */
static void signing_summary(row_buffer *b, uint64_t chain_id, const uint8_t wallet[20], uint8_t version,
                            const char *label, const uint8_t hash[32]) {
    char t[96];
    const char *name = bvcc_eth_chain_name(chain_id);
    snprintf(t, sizeof(t), "Network: %s (%lu)", name ? name : "?", (unsigned long)chain_id);
    add_icon_row(b, t, bvcc_eth_network_icon(chain_id), 0);
    add_row(b, "Signing as (this device's wallet):", 0);
    add_address(b, wallet, 0);
    snprintf(t, sizeof(t), "Account: v%u.%u, ERC-1271 signatures", (unsigned)(version / 10u), (unsigned)(version % 10u));
    add_row(b, t, 0);
    add_row(b, label, 0);
    add_hex_halves(b, hash);
}

static void message_rows(const bvcc_msg_review *r, char name[24], row_buffer *b) {
    static const char HEX[] = "0123456789abcdef";
    static char text[2 * BVCC_MSG_MAX_BYTES + 64];
    const uint8_t *m = r->message;
    const size_t n = r->message_len;
    snprintf(name, 24, r->mode == BVCC_MSG_SIWE ? "SIGN-IN" : "MESSAGE");
    if (r->mode == BVCC_MSG_HEX || r->mode == BVCC_MSG_LONG) {
        add_row(b, r->mode == BVCC_MSG_HEX ? "Not plain text, shown in hex:" : "Too many lines, shown in hex:", 1);
        for (size_t i = 0; i < n; i++) {
            text[2 * i] = HEX[m[i] >> 4];
            text[2 * i + 1] = HEX[m[i] & 15u];
        }
        text[2 * n] = '\0';
        add_row(b, text, 0);
        return;
    }
    if (r->mode == BVCC_MSG_TEXT) {
        snprintf(text, sizeof(text), "Message (%u bytes):", (unsigned)n);
        add_row(b, text, 0);
        add_text_rows(b, m, n);
        return;
    }
    siwe_fields f;
    parse_siwe(m, n, &f);
    memcpy(text, "Website: ", 9);
    memcpy(text + 9, f.domain, f.domain_len);
    text[9 + f.domain_len] = '\0';
    add_row(b, text, 0);
    int same = 1;
    for (size_t i = 0; i < 40; i++) {
        uint8_t ch = f.address[2 + i];
        if (ch >= 'A' && ch <= 'F') ch = (uint8_t)(ch - 'A' + 'a');
        const uint8_t byte = r->wallet[i / 2];
        if (ch != (uint8_t)HEX[i % 2 ? byte & 15u : byte >> 4]) same = 0;
    }
    if (same) {
        add_row(b, "Account: this wallet", 0);
    } else {
        add_row(b, "Account: NOT THIS WALLET", 1);
        memcpy(text, f.address, 42);
        text[42] = '\0';
        add_row(b, text, 1);
    }
    if (f.chain == -1) {
        add_row(b, "Chain ID in message: invalid", 1);
    } else if (f.chain == 1 && f.chain_id != r->chain_id) {
        snprintf(text, sizeof(text), "Chain ID in message: %llu", (unsigned long long)f.chain_id);
        add_row(b, text, 1);
    }
    add_row(b, "Message:", 0);
    add_text_rows(b, m, n);
}

static unsigned msg_part(const void *review, unsigned p, char name[24], bvcc_row *rows, unsigned max_rows) {
    const bvcc_msg_review *r = (const bvcc_msg_review *)review;
    row_buffer b = {rows, max_rows, 0, 0};
    if (p == 0) {
        message_rows(r, name, &b);
    } else {
        snprintf(name, 24, "SUMMARY");
        signing_summary(&b, r->chain_id, r->wallet, r->account_version, "Message hash (EIP-191):", r->eip191);
    }
    return b.overflow ? 0 : b.n;
}

unsigned bvcc_eth_msg_screen(const bvcc_msg_review *r, unsigned index, char title[24], bvcc_row rows[BVCC_SCREEN_ROWS],
                             unsigned *count) {
    static bvcc_row part[MSG_PART_ROWS];
    return page_parts(r, 2, msg_part, part, MSG_PART_ROWS, index, title, rows, count);
}

static int printable_label(const uint8_t *p, size_t n) {
    if (n < 1 || n > 40) return 0;
    for (size_t i = 0; i < n; i++) {
        if (p[i] < 0x20 || p[i] > 0x7e) return 0;
    }
    return 1;
}

/* Kind 4 body: the domain fields, the type string (checked as an ERC-7739 account reads it,
 * OpenZeppelin ERC7739Utils.decodeContentsDescr in implicit mode) and the contents hash. */
static int parse_blind_typed(const uint8_t *body, size_t bl, bvcc_typed_review *out, const uint8_t **type,
                             size_t *type_len) {
    size_t at = 1;
    if (bl < 1 || (body[0] & ~0x1fu)) return 0;
    out->domain_fields = body[0];
    for (unsigned k = 0; k < 2; k++) {
        if (!(out->domain_fields & (k == 0 ? BVCC_DOMAIN_NAME : BVCC_DOMAIN_VERSION))) continue;
        const size_t n = at < bl ? body[at] : 0;
        if (n < 1 || n > 40 || at + 1 + n > bl || !printable_label(body + at + 1, n)) return 0;
        memcpy(k == 0 ? out->name : out->version, body + at + 1, n);
        at += 1 + n;
    }
    if (out->domain_fields & BVCC_DOMAIN_CHAIN_ID) {
        if (at + 32 > bl) return 0;
        memcpy(out->domain_chain, body + at, 32);
        at += 32;
    }
    if (out->domain_fields & BVCC_DOMAIN_VERIFYING_CONTRACT) {
        if (at + 20 > bl) return 0;
        memcpy(out->verifying, body + at, 20);
        at += 20;
    }
    if (out->domain_fields & BVCC_DOMAIN_SALT) {
        if (at + 32 > bl) return 0;
        memcpy(out->salt, body + at, 32);
        at += 32;
    }
    if (at + 2 > bl) return 0;
    const size_t tl = (size_t)be_read(body + at, 2);
    at += 2;
    if (tl < 1 || tl > BVCC_BLIND_TYPE_MAX_BYTES || at + tl + 32 != bl) return 0;
    const uint8_t *t = body + at;
    size_t name_len = 0;
    for (size_t i = 0; i < tl; i++) {
        if (t[i] < 0x20 || t[i] > 0x7e) return 0;
    }
    if (t[tl - 1] != ')') return 0;
    while (name_len < tl && t[name_len] != '(') {
        const uint8_t ch = t[name_len];
        if (ch == ' ' || ch == ',' || ch == ')') return 0;
        name_len++;
    }
    if (name_len < 1 || name_len > 40 || name_len == tl) return 0;
    memcpy(out->contents_name, t, name_len);
    memcpy(out->contents_hash, t + tl, 32);
    *type = t;
    *type_len = tl;
    return 1;
}

bvcc_uop_status bvcc_eth_review_typed(const uint8_t *r, size_t len, const uint8_t public_key_hash[32],
                                      int blind_typed, bvcc_typed_review *out) {
    memset(out, 0, sizeof(*out));
    if (r == NULL || len < 49) return BVCC_UOP_FORMAT;
    const uint8_t kind = r[0];
    if (kind == BVCC_TYPED_BLIND && !blind_typed) return BVCC_UOP_BLIND_TYPED;
    if (kind != BVCC_TYPED_PERMIT2_SINGLE && kind != BVCC_TYPED_PERMIT_2612 && kind != BVCC_TYPED_PERMIT2_BATCH &&
        kind != BVCC_TYPED_BLIND) return BVCC_UOP_TYPED;
    const uint8_t *body = r + 49;
    const size_t bl = len - 49;
    const uint8_t *spender = NULL, *deadline = NULL, *type = NULL;
    size_t type_len = 0;
    if (kind == BVCC_TYPED_BLIND) {
        if (!parse_blind_typed(body, bl, out, &type, &type_len)) {
            memset(out, 0, sizeof(*out));
            return BVCC_UOP_FORMAT;
        }
    } else if (kind == BVCC_TYPED_PERMIT2_BATCH) {
        const size_t n = bl ? body[0] : 0;
        if (n < 1 || n > BVCC_MAX_PERMIT_BATCH || bl != 1 + 52 * n + 52) return BVCC_UOP_FORMAT;
        for (size_t i = 0; i < n; i++) {
            const uint8_t *d = body + 1 + 52 * i;
            memcpy(out->batch_token[i], d, 20);
            memcpy(out->batch_amount[i] + 12, d + 20, 20);
            memcpy(out->batch_expiration[i] + 26, d + 40, 6);
            memcpy(out->batch_nonce[i] + 26, d + 46, 6);
        }
        out->batch_count = (uint8_t)n;
        spender = body + 1 + 52 * n;
        deadline = spender + 20;
    } else if (kind == BVCC_TYPED_PERMIT2_SINGLE) {
        if (bl != 104) return BVCC_UOP_FORMAT;
        memcpy(out->token, body, 20);
        memcpy(out->amount + 12, body + 20, 20);
        memcpy(out->expiration + 26, body + 40, 6);
        memcpy(out->nonce + 26, body + 46, 6);
        spender = body + 52;
        deadline = body + 72;
    } else {
        if (bl < 22) return BVCC_UOP_FORMAT;
        const size_t nl = body[20];
        if (nl < 1 || nl > 40 || bl < 22 + nl) return BVCC_UOP_FORMAT;
        const size_t vl = body[21 + nl];
        if (vl < 1 || vl > 40 || bl != 22 + nl + vl + 20 + 96) return BVCC_UOP_FORMAT;
        if (!printable_label(body + 21, nl) || !printable_label(body + 22 + nl, vl)) return BVCC_UOP_FORMAT;
        memcpy(out->token, body, 20);
        memcpy(out->name, body + 21, nl);
        memcpy(out->version, body + 22 + nl, vl);
        spender = body + 22 + nl + vl;
        memcpy(out->amount, spender + 20, 32);
        memcpy(out->nonce, spender + 52, 32);
        deadline = spender + 84;
    }
    if (spender) memcpy(out->spender, spender, 20);
    if (deadline) memcpy(out->deadline, deadline, 32);
    const uint64_t chain_id = be_read(r + 1, 8);
    if (bvcc_eth_chain_name(chain_id) == NULL) {
        memset(out, 0, sizeof(*out));
        return BVCC_UOP_CHAIN;
    }
    if (!erc1271_logic(r + 29, r + 9, chain_id, &out->account_version, &out->fee_ppm)) {
        memset(out, 0, sizeof(*out));
        return BVCC_UOP_IMPLEMENTATION;
    }
    out->kind = kind;
    out->chain_id = chain_id;
    memcpy(out->factory, r + 9, 20);
    memcpy(out->implementation, r + 29, 20);
    bvcc_eth_clone_address(out->factory, out->implementation, public_key_hash, out->wallet);

    uint8_t h[32], w[32];
    bvcc_keccak_ctx c;
    if (kind == BVCC_TYPED_BLIND) {
        blind_domain_separator(out, out->app_separator);
        typed_data_sign_digest_n(chain_id, out->wallet, out->app_separator, out->contents_name, (const char *)type,
                                 type_len, out->contents_hash, out->digest);
    } else if (kind == BVCC_TYPED_PERMIT2_BATCH) {
        uint8_t details[32], list[32];
        bvcc_keccak_ctx all;
        domain_separator("Permit2", NULL, chain_id, PERMIT2_ADDRESS, out->app_separator);
        bvcc_keccak256_init(&all);
        for (unsigned i = 0; i < out->batch_count; i++) {
            bvcc_keccak256_init(&c);
            keccak_text(PERMIT2_DETAILS_TYPE, h);
            bvcc_keccak256_update(&c, h, 32);
            word_address(w, out->batch_token[i]);
            bvcc_keccak256_update(&c, w, 32);
            bvcc_keccak256_update(&c, out->batch_amount[i], 32);
            bvcc_keccak256_update(&c, out->batch_expiration[i], 32);
            bvcc_keccak256_update(&c, out->batch_nonce[i], 32);
            bvcc_keccak256_final(&c, details);
            bvcc_keccak256_update(&all, details, 32);
        }
        bvcc_keccak256_final(&all, list);
        bvcc_keccak256_init(&c);
        keccak_text(PERMIT2_BATCH_TYPE, h);
        bvcc_keccak256_update(&c, h, 32);
        bvcc_keccak256_update(&c, list, 32);
        word_address(w, out->spender);
        bvcc_keccak256_update(&c, w, 32);
        bvcc_keccak256_update(&c, out->deadline, 32);
        bvcc_keccak256_final(&c, out->contents_hash);
        typed_data_sign_digest(chain_id, out->wallet, out->app_separator, "PermitBatch", PERMIT2_BATCH_TYPE,
                               out->contents_hash, out->digest);
    } else if (kind == BVCC_TYPED_PERMIT2_SINGLE) {
        uint8_t details[32];
        domain_separator("Permit2", NULL, chain_id, PERMIT2_ADDRESS, out->app_separator);
        bvcc_keccak256_init(&c);
        keccak_text(PERMIT2_DETAILS_TYPE, h);
        bvcc_keccak256_update(&c, h, 32);
        word_address(w, out->token);
        bvcc_keccak256_update(&c, w, 32);
        bvcc_keccak256_update(&c, out->amount, 32);
        bvcc_keccak256_update(&c, out->expiration, 32);
        bvcc_keccak256_update(&c, out->nonce, 32);
        bvcc_keccak256_final(&c, details);
        bvcc_keccak256_init(&c);
        keccak_text(PERMIT2_SINGLE_TYPE, h);
        bvcc_keccak256_update(&c, h, 32);
        bvcc_keccak256_update(&c, details, 32);
        word_address(w, out->spender);
        bvcc_keccak256_update(&c, w, 32);
        bvcc_keccak256_update(&c, out->deadline, 32);
        bvcc_keccak256_final(&c, out->contents_hash);
        typed_data_sign_digest(chain_id, out->wallet, out->app_separator, "PermitSingle", PERMIT2_SINGLE_TYPE,
                               out->contents_hash, out->digest);
    } else {
        domain_separator(out->name, out->version, chain_id, out->token, out->app_separator);
        bvcc_keccak256_init(&c);
        keccak_text(PERMIT_2612_TYPE, h);
        bvcc_keccak256_update(&c, h, 32);
        word_address(w, out->wallet);
        bvcc_keccak256_update(&c, w, 32);
        word_address(w, out->spender);
        bvcc_keccak256_update(&c, w, 32);
        bvcc_keccak256_update(&c, out->amount, 32);
        bvcc_keccak256_update(&c, out->nonce, 32);
        bvcc_keccak256_update(&c, out->deadline, 32);
        bvcc_keccak256_final(&c, out->contents_hash);
        typed_data_sign_digest(chain_id, out->wallet, out->app_separator, "Permit", PERMIT_2612_TYPE,
                               out->contents_hash, out->digest);
    }
    typed_data_hash(out->app_separator, out->contents_hash, out->app_hash);
    return BVCC_UOP_OK;
}

/* "YYYY-MM-DD HH:MM:SS UTC", or "never (far future)" from 2^35 on (eth.js utcOrNever). */
static void utc_or_never(const uint8_t v[32], char *out, size_t cap) {
    if (!all_zero(v, 27) || v[27] >= 8) {
        snprintf(out, cap, "never (far future)");
    } else if (bvcc_eth_format_utc(be_read(v + 27, 5), out, cap) < 0) {
        snprintf(out, cap, "?");
    }
}

static int is_max_uint160(const uint8_t v[32]) {
    if (!all_zero(v, 12)) return 0;
    for (unsigned i = 12; i < 32; i++) {
        if (v[i] != 0xff) return 0;
    }
    return 1;
}

static void spender_rows(row_buffer *b, uint64_t chain_id, const uint8_t spender_address[20]) {
    char t[160];
    const char *spender = known_spender(chain_id, spender_address);
    if (spender) {
        snprintf(t, sizeof(t), "Spender: %s", spender);
        add_row(b, t, 0);
    } else {
        add_row(b, "Spender:", 0);
    }
    add_address(b, spender_address, 0);
}

static void typed_rows(const bvcc_typed_review *r, char name[24], row_buffer *b) {
    char t[160], v[96];
    if (r->kind == BVCC_TYPED_BLIND) {
        snprintf(name, 24, "BLIND TYPED DATA");
        add_row(b, "NOT DECODED: blind typed data is on", 1);
        if (r->domain_fields & BVCC_DOMAIN_NAME) {
            snprintf(t, sizeof(t), "App: %s", r->name);
            add_row(b, t, 0);
        } else {
            add_row(b, "App: no name", 1);
        }
        if (r->domain_fields & BVCC_DOMAIN_VERSION) {
            snprintf(t, sizeof(t), "Version: %s", r->version);
            add_row(b, t, 0);
        }
        if (r->domain_fields & BVCC_DOMAIN_VERIFYING_CONTRACT) {
            add_row(b, "Contract:", 0);
            add_address(b, r->verifying, 0);
        }
        if (r->domain_fields & BVCC_DOMAIN_CHAIN_ID) {
            uint8_t w[32];
            word_u64(w, r->chain_id);
            const int same = memcmp(w, r->domain_chain, 32) == 0;
            fmt_amount(r->domain_chain, 0, v, sizeof(v));
            snprintf(t, sizeof(t), "Domain network: %s%s", v, same ? "" : " (NOT this network)");
            add_row(b, t, !same);
        }
        if (r->domain_fields & BVCC_DOMAIN_SALT) {
            add_row(b, "Salt:", 0);
            add_hex_halves(b, r->salt);
        }
        snprintf(t, sizeof(t), "Type: %s", r->contents_name);
        add_row(b, t, 0);
        add_row(b, "Data hash (keccak256):", 0);
        add_hex_halves(b, r->contents_hash);
        return;
    }
    if (r->kind == BVCC_TYPED_PERMIT2_BATCH) {
        snprintf(name, 24, "PERMIT2");
        spender_rows(b, r->chain_id, r->spender);
        for (unsigned i = 0; i < r->batch_count; i++) {
            const int tok = known_token(r->chain_id, r->batch_token[i]);
            if (tok >= 0) {
                snprintf(t, sizeof(t), "Token: %s", token_symbol(tok));
                add_icon_row(b, t, token_icon(tok), 0);
            } else {
                add_row(b, "Token: unknown, raw units", 1);
            }
            add_address(b, r->batch_token[i], 0);
            if (is_max_uint160(r->batch_amount[i])) {
                add_row(b, "Amount: UNLIMITED", 1);
            } else {
                token_amount(tok, r->batch_amount[i], v, sizeof(v));
                snprintf(t, sizeof(t), "Amount: %s", v);
                add_row(b, t, 0);
            }
            utc_or_never(r->batch_expiration[i], v, sizeof(v));
            snprintf(t, sizeof(t), "Allowance expires: %s", v);
            add_row(b, t, 0);
            fmt_amount(r->batch_nonce[i], 0, v, sizeof(v));
            snprintf(t, sizeof(t), "Nonce: %s", v);
            add_row(b, t, 0);
        }
        utc_or_never(r->deadline, v, sizeof(v));
        snprintf(t, sizeof(t), "Signature valid until: %s", v);
        add_row(b, t, 0);
        return;
    }
    const int token = known_token(r->chain_id, r->token);
    if (r->kind == BVCC_TYPED_PERMIT2_SINGLE) {
        snprintf(name, 24, "PERMIT2");
        if (token >= 0) {
            snprintf(t, sizeof(t), "Token: %s", token_symbol(token));
            add_icon_row(b, t, token_icon(token), 0);
        } else {
            add_row(b, "Token: unknown, raw units", 1);
        }
    } else {
        snprintf(name, 24, "TOKEN PERMIT");
        if (token >= 0) snprintf(t, sizeof(t), "Token: %s (%s)", r->name, token_symbol(token));
        else snprintf(t, sizeof(t), "Token: %s", r->name);
        /* The name is the dApp's; the logo only ever comes from the token's address. */
        add_icon_row(b, t, token >= 0 ? token_icon(token) : BVCC_ICON_NONE, 0);
    }
    add_address(b, r->token, 0);
    const char *spender = known_spender(r->chain_id, r->spender);
    if (spender) {
        snprintf(t, sizeof(t), "Spender: %s", spender);
        add_row(b, t, 0);
    } else {
        add_row(b, "Spender:", 0);
    }
    add_address(b, r->spender, 0);
    const int unlimited = r->kind == BVCC_TYPED_PERMIT2_SINGLE ? is_max_uint160(r->amount) : all_ff(r->amount);
    if (unlimited) {
        add_row(b, "Amount: UNLIMITED", 1);
    } else {
        token_amount(token, r->amount, v, sizeof(v));
        snprintf(t, sizeof(t), "Amount: %s", v);
        add_row(b, t, 0);
    }
    if (r->kind == BVCC_TYPED_PERMIT2_SINGLE) {
        utc_or_never(r->expiration, v, sizeof(v));
        snprintf(t, sizeof(t), "Allowance expires: %s", v);
        add_row(b, t, 0);
        utc_or_never(r->deadline, v, sizeof(v));
        snprintf(t, sizeof(t), "Signature valid until: %s", v);
        add_row(b, t, 0);
    } else {
        utc_or_never(r->deadline, v, sizeof(v));
        snprintf(t, sizeof(t), "Deadline: %s", v);
        add_row(b, t, 0);
    }
    fmt_amount(r->nonce, 0, v, sizeof(v));
    snprintf(t, sizeof(t), "Nonce: %s", v);
    add_row(b, t, 0);
}

#define CONTACTS_PER_PART 3u

static unsigned contacts_part(const void *review, unsigned p, char name[24], bvcc_row *rows, unsigned max_rows) {
    const bvcc_contact_batch *batch = (const bvcc_contact_batch *)review;
    row_buffer b = {rows, max_rows, 0, 0};
    char t[BVCC_ROW_CHARS + 1], a[43];
    snprintf(name, 24, "SAVE CONTACTS");
    const unsigned parts = (batch->count + CONTACTS_PER_PART - 1u) / CONTACTS_PER_PART;
    if (p >= parts) { /* the reminder */
        add_row(&b, "Check every character against a source", 1);
        add_row(&b, "you trust, not only this computer.", 1);
        add_row(&b, "Reviews will then show each name", 0);
        add_row(&b, "under its address.", 0);
        return b.overflow ? 0 : b.n;
    }
    for (unsigned i = p * CONTACTS_PER_PART; i < batch->count && i < (p + 1u) * CONTACTS_PER_PART; i++) {
        const bvcc_contact *k = &batch->list[i];
        if (!bvcc_contact_name_ok(k->name, strlen(k->name))) return 0;
        if (i > p * CONTACTS_PER_PART) add_row(&b, "", 0);
        snprintf(t, sizeof(t), "Name: %s", k->name);
        add_row_tone(&b, t, 0, BVCC_TONE_CONTACT);
        bvcc_eth_checksum(k->address, a);
        add_row(&b, a, 0);
        if (batch->replaces && batch->replaces[i][0]) {
            snprintf(t, sizeof(t), "Replaces the name: %s", batch->replaces[i]);
            add_row(&b, t, 1);
        }
    }
    return b.overflow ? 0 : b.n;
}

unsigned bvcc_eth_contacts_screen(const bvcc_contact_batch *batch, unsigned index, char title[24],
                                  bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count) {
    bvcc_row part[BVCC_SCREEN_ROWS];
    *count = 0;
    title[0] = '\0';
    if (!batch || !batch->list || batch->count == 0 || batch->count > BVCC_CONTACTS_MAX) return 0;
    const unsigned parts = (batch->count + CONTACTS_PER_PART - 1u) / CONTACTS_PER_PART + 1u;
    return page_parts(batch, parts, contacts_part, part, BVCC_SCREEN_ROWS, index, title, rows, count);
}

static unsigned typed_part(const void *review, unsigned p, char name[24], bvcc_row *rows, unsigned max_rows) {
    const bvcc_typed_review *r = (const bvcc_typed_review *)review;
    row_buffer b = {rows, max_rows, 0, 0};
    if (p == 0) {
        typed_rows(r, name, &b);
    } else {
        snprintf(name, 24, "SUMMARY");
        signing_summary(&b, r->chain_id, r->wallet, r->account_version, "Typed data hash:", r->app_hash);
    }
    return b.overflow ? 0 : b.n;
}

unsigned bvcc_eth_typed_screen(const bvcc_typed_review *r, unsigned index, char title[24],
                               bvcc_row rows[BVCC_SCREEN_ROWS], unsigned *count) {
    bvcc_row part[BVCC_PART_ROWS];
    return page_parts(r, 2, typed_part, part, BVCC_PART_ROWS, index, title, rows, count);
}

// ---------------------------------------------------------------------------
// Boot self-test
// ---------------------------------------------------------------------------

int bvcc_eth_selftest(void) {
    static const uint8_t EMPTY[32] = {0xc5, 0xd2, 0x46, 0x01, 0x86, 0xf7, 0x23, 0x3c, 0x92, 0x7e, 0x7d,
                                      0xb2, 0xdc, 0xc7, 0x03, 0xc0, 0xe5, 0x00, 0xb6, 0x53, 0xca, 0x82,
                                      0x27, 0x3b, 0x7b, 0xfa, 0xd8, 0x04, 0x5d, 0x85, 0xa4, 0x70};
    static const uint8_t ABC[32] = {0x4e, 0x03, 0x65, 0x7a, 0xea, 0x45, 0xa9, 0x4f, 0xc7, 0xd4, 0x7b,
                                    0xa8, 0x26, 0xc8, 0xd6, 0x67, 0xc0, 0xd1, 0xe6, 0xe3, 0x3a, 0x64,
                                    0xa0, 0x36, 0xec, 0x44, 0xf5, 0x8f, 0xa1, 0x2d, 0x6c, 0x45};
    /* EIP-55 example address. */
    static const uint8_t EIP55[20] = {0x5a, 0xae, 0xb6, 0x05, 0x3f, 0x3e, 0x94, 0xc9, 0xb9, 0xa0,
                                      0x9f, 0x33, 0x66, 0x94, 0x35, 0xe7, 0xef, 0x1b, 0xea, 0xed};
    /* Synthetic key A of BVCC_Quantum_Wallet_Account/test/fixtures/synthetic-v0.7.json. */
    static const uint8_t FACTORY[20] = {[16] = 0xb0, [17] = 0xcc, [18] = 0x00, [19] = 0x04};
    static const uint8_t IMPLEMENTATION[20] = {[16] = 0xb0, [17] = 0xcc, [18] = 0x00, [19] = 0x03};
    static const uint8_t KEY_HASH[32] = {0xc0, 0x7b, 0x1b, 0x4d, 0x14, 0xea, 0xe5, 0x40, 0xef, 0x80, 0x48,
                                         0x24, 0x6a, 0x59, 0xba, 0xb7, 0x65, 0xfb, 0x2d, 0x99, 0xdc, 0xeb,
                                         0x66, 0x9f, 0x4d, 0x42, 0x2d, 0x37, 0x4d, 0xc4, 0x33, 0xe1};
    static const uint8_t WALLET[20] = {0xa7, 0x7d, 0x50, 0x80, 0x51, 0x1b, 0xa4, 0x81, 0x50, 0x00,
                                       0xde, 0xe4, 0x9c, 0x9c, 0xf3, 0x09, 0x87, 0x5c, 0xc3, 0x0d};
    static const uint8_t BINDING[32] = {0xde, 0x36, 0x4c, 0xcd, 0x08, 0xd3, 0x1b, 0x07, 0xb9, 0x20, 0x08,
                                        0xcc, 0x65, 0xa2, 0xac, 0x0f, 0x93, 0x38, 0x2b, 0xa6, 0x64, 0x0e,
                                        0x9b, 0x15, 0xae, 0x7d, 0xc0, 0x0b, 0xdc, 0xee, 0x20, 0xef};
    uint8_t h[32], wallet[20], wei[32] = {0};
    char text[48];
    int ok = 1;

    bvcc_keccak256(NULL, 0, h);
    ok &= memcmp(h, EMPTY, 32) == 0;
    bvcc_keccak256((const uint8_t *)"abc", 3, h);
    ok &= memcmp(h, ABC, 32) == 0;
    bvcc_eth_checksum(EIP55, text);
    ok &= strcmp(text, "0x5aAeb6053F3E94C9b9A09f33669435E7Ef1BeAed") == 0;
    bvcc_eth_clone_address(FACTORY, IMPLEMENTATION, KEY_HASH, wallet);
    ok &= memcmp(wallet, WALLET, 20) == 0;
    bvcc_eth_binding_digest(wallet, KEY_HASH, h);
    ok &= memcmp(h, BINDING, 32) == 0;
    wei[25] = 0x23; wei[26] = 0x86; wei[27] = 0xf2; wei[28] = 0x6f; wei[29] = 0xc1; /* 10^16 */
    ok &= bvcc_eth_format_units(wei, 18, text, sizeof(text)) > 0 && strcmp(text, "0.01") == 0;
    ok &= bvcc_eth_format_utc(1800003600u, text, sizeof(text)) > 0 && strcmp(text, "2027-01-15 09:00:00 UTC") == 0;
    /* 0.15 % of 1 ETH = 0.0015 ETH; the 1.0 logic is pinned with that fee. */
    uint8_t one_eth[32] = {0}, fee[32];
    uint8_t version = 0;
    uint32_t fee_ppm = 0;
    one_eth[24] = 0x0d; one_eth[25] = 0xe0; one_eth[26] = 0xb6; one_eth[27] = 0xb3;
    one_eth[28] = 0xa7; one_eth[29] = 0x64; /* 10^18 = 0x0de0b6b3a7640000 */
    ok &= bvcc_eth_account_logic(ACCOUNT_LOGIC[0].address, ACCOUNT_LOGIC[0].factory, 421614u, &version, &fee_ppm) &&
          version == 10 && fee_ppm == 1500;
    fee_of(one_eth, fee_ppm, fee);
    ok &= bvcc_eth_format_units(fee, 18, text, sizeof(text)) > 0 && strcmp(text, "0.0015") == 0;
    ok &= !bvcc_eth_account_logic(ACCOUNT_LOGIC[1].address, ACCOUNT_LOGIC[1].factory, 421614u, NULL, NULL); /* test pair */
    ok &= !bvcc_eth_account_logic(LOGIC_V1, ACCOUNT_LOGIC[1].factory, 421614u, NULL, NULL); /* 1.0 logic, test factory */
    ok &= !bvcc_eth_account_logic(ACCOUNT_LOGIC[1].address, ACCOUNT_LOGIC[1].factory, 0, NULL, NULL); /* test pair binding */
    /* 1.0 wallet of the key whose 24 words are "abandon" x23 + "art" (zero entropy). */
    static const uint8_t ZERO_KEY_HASH[32] = {0xe9, 0x08, 0x91, 0x27, 0x25, 0x52, 0xe9, 0xe5, 0x6e, 0x85, 0xb5,
                                              0x12, 0xb5, 0x15, 0x0f, 0x67, 0xf0, 0xa7, 0x06, 0x0a, 0xb1, 0xb3,
                                              0x6d, 0xd1, 0xa3, 0x23, 0x28, 0xaa, 0x9c, 0x1f, 0x76, 0xed};
    bvcc_eth_wallet_address(ZERO_KEY_HASH, wallet);
    bvcc_eth_checksum(wallet, text);
    ok &= strcmp(text, "0x2D8984CbbbaE200c50e03A26aa0EA749f7cc92d8") == 0;
    return ok;
}
