#include "bvcc_positions.h"

#include <stdio.h>
#include <string.h>

// Mirrors positions.js, function by function. Every decoder returns 0 to refuse the call.

#define MAX_TRAILING 64u
#define MIN_TICK (-887272)
#define MAX_TICK 887272
#define MAX_LP_FEE 1000000u

#define SEL_MODIFY 0xdd46508fu
#define SEL_MULTICALL 0xac9650d8u
#define SEL_INITIALIZE 0xf7020405u
#define SEL_PERMIT_BATCH 0x002a3e3au
#define SEL_PERMIT 0x2b67b570u
#define SEL_MINT 0x88316456u
#define SEL_INCREASE 0x219f5d17u
#define SEL_DECREASE 0x0c49ccbeu
#define SEL_COLLECT 0xfc6f7865u
#define SEL_BURN 0x42966c68u
#define SEL_REFUND_ETH 0x12210e8au
#define SEL_UNWRAP_WETH9 0x49404b7cu
#define SEL_SWEEP_TOKEN 0xdf2ab5bbu
enum { A_INCREASE = 0x00, A_DECREASE = 0x01, A_MINT = 0x02, A_BURN = 0x03, A_SETTLE_PAIR = 0x0d,
       A_TAKE_PAIR = 0x11, A_CLOSE = 0x12, A_SWEEP = 0x14 };

static const uint8_t NATIVE[20] = {0};
static const uint8_t MSG_SENDER[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
/* MIN_SQRT_PRICE and MAX_SQRT_PRICE, big-endian */
static const uint8_t MIN_SQRT[32] = {[27] = 0x01, 0x00, 0x02, 0x76, 0xa3};
static const uint8_t MAX_SQRT[32] = {[12] = 0xff, 0xfd, 0x89, 0x63, 0xef, 0xd1, 0xfc, 0x6a, 0x50, 0x64, 0x88, 0x49,
                                      0x5d, 0x95, 0x1d, 0x52, 0x63, 0x98, 0x8d, 0x26};

/* ---- ABI words of a byte range --------------------------------------------- */

typedef struct { const uint8_t *p; size_t n; } view;

static int zeros(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (p[i]) return 0;
    return 1;
}
static const uint8_t *word(view v, size_t at) { return at <= v.n && v.n - at >= 32 ? v.p + at : NULL; }
static int small(view v, size_t at, uint32_t *out) {
    const uint8_t *w = word(v, at);
    if (!w || !zeros(w, 28)) return 0;
    *out = ((uint32_t)w[28] << 24) | ((uint32_t)w[29] << 16) | ((uint32_t)w[30] << 8) | w[31];
    return 1;
}
static int expect(view v, size_t at, size_t value) {
    uint32_t n;
    return small(v, at, &n) && n == value;
}
static int size_at(view v, size_t at, size_t *out) {
    uint32_t n;
    if (!small(v, at, &n) || n > v.n) return 0;
    *out = n;
    return 1;
}
static int address_at(view v, size_t at, uint8_t out[20]) {
    const uint8_t *w = word(v, at);
    if (!w || !zeros(w, 12)) return 0;
    memcpy(out, w + 12, 20);
    return 1;
}
/* A word below 2^bits (bits a multiple of 8), copied whole. */
static int uint_at(view v, size_t at, unsigned bits, uint8_t out[32]) {
    const uint8_t *w = word(v, at);
    if (!w || !zeros(w, 32 - bits / 8)) return 0;
    if (out) memcpy(out, w, 32);
    return 1;
}
static int any_word(view v, size_t at, uint8_t out[32]) {
    const uint8_t *w = word(v, at);
    if (!w) return 0;
    memcpy(out, w, 32);
    return 1;
}
static int int24_at(view v, size_t at, int32_t *out) {
    const uint8_t *w = word(v, at);
    if (!w) return 0;
    const int32_t low = (int32_t)(((uint32_t)w[29] << 16) | ((uint32_t)w[30] << 8) | w[31]);
    if (w[0] & 0x80) {
        for (unsigned i = 0; i < 29; i++) if (w[i] != 0xff) return 0;
        if (!(w[29] & 0x80)) return 0;
        *out = low - (1 << 24);
    } else {
        if (!zeros(w, 29) || (w[29] & 0x80)) return 0;
        *out = low;
    }
    return 1;
}
static int blob(view v, size_t at, view *content, size_t *end) {
    size_t n;
    if (!size_at(v, at, &n)) return 0;
    const size_t padded = (n + 31) / 32 * 32;
    if (v.n - at - 32 < padded || !zeros(v.p + at + 32 + n, padded - n)) return 0;
    content->p = v.p + at + 32;
    content->n = n;
    *end = at + 32 + padded;
    return 1;
}
/* `bytes[]` of `count` elements at `at`. */
static int blobs(view v, size_t at, size_t count, view *list, size_t *end) {
    if (!expect(v, at, count)) return 0;
    const size_t base = at + 32;
    size_t next = 32 * count;
    for (size_t i = 0; i < count; i++) {
        size_t e;
        if (!expect(v, base + 32 * i, next) || !blob(v, base + next, &list[i], &e)) return 0;
        next = e - base;
    }
    *end = base + next;
    return 1;
}
static int words(view v, size_t n) { return v.n == 32 * n; }
static uint32_t selector_of(view v) {
    return ((uint32_t)v.p[0] << 24) | ((uint32_t)v.p[1] << 16) | ((uint32_t)v.p[2] << 8) | v.p[3];
}
static view args(view call) { view a = {call.p + 4, call.n - 4}; return a; }
static int lt(const uint8_t a[20], const uint8_t b[20]) { return memcmp(a, b, 20) < 0; }
static int is_zero32(const uint8_t v[32]) { return zeros(v, 32); }

/* multicall(bytes[]): its calls (each at least a selector), `trailing` bytes allowed after them. */
static int multicall_parts(view data, size_t trailing, view parts[4], size_t *count) {
    view v = args(data);
    size_t n, end;
    if (!expect(v, 0, 0x20) || !size_at(v, 0x20, &n) || n < 1 || n > 4) return 0;
    if (!blobs(v, 0x20, n, parts, &end) || v.n - end > trailing) return 0;
    for (size_t i = 0; i < n; i++) if (parts[i].n < 4) return 0;
    *count = n;
    return 1;
}

/* ---- v4 ------------------------------------------------------------------- */

typedef struct { uint8_t currency0[20], currency1[20]; uint32_t fee; int32_t tick_spacing; uint8_t hooks[20]; } pool_key;

static int read_pool_key(view v, size_t at, pool_key *k) {
    uint32_t fee;
    if (!address_at(v, at, k->currency0) || !address_at(v, at + 32, k->currency1)) return 0;
    if (!uint_at(v, at + 64, 24, NULL) || !small(v, at + 64, &fee)) return 0;
    if (!int24_at(v, at + 96, &k->tick_spacing) || !address_at(v, at + 128, k->hooks)) return 0;
    if (!lt(k->currency0, k->currency1)) return 0;
    if (fee != BVCC_POS_DYNAMIC_FEE && fee > MAX_LP_FEE) return 0;
    if (k->tick_spacing < 1 || k->tick_spacing > 32767) return 0;
    k->fee = fee;
    return 1;
}
static int same_key(const pool_key *a, const pool_key *b) {
    return memcmp(a->currency0, b->currency0, 20) == 0 && memcmp(a->currency1, b->currency1, 20) == 0 &&
           a->fee == b->fee && a->tick_spacing == b->tick_spacing && memcmp(a->hooks, b->hooks, 20) == 0;
}
static int to_self(const uint8_t a[20], const uint8_t self[20]) {
    return memcmp(a, self, 20) == 0 || memcmp(a, MSG_SENDER, 20) == 0;
}
static int hook_data(view p, size_t head, uint16_t *bytes) {
    view content;
    size_t end;
    if (!expect(p, 32 * (head - 1), 32 * head) || !blob(p, 32 * head, &content, &end) || end != p.n) return 0;
    *bytes = (uint16_t)content.n;
    return 1;
}

typedef struct { bvcc_position *out; pool_key key; } v4_state;

/* The currencies a pair action or two CLOSE_CURRENCY name, in the order given. */
static int pair_of(const uint8_t *codes, const view *p, size_t i, const uint8_t self[20], uint8_t c[2][20]) {
    if (codes[i] == A_SETTLE_PAIR) return words(p[i], 2) && address_at(p[i], 0, c[0]) && address_at(p[i], 32, c[1]);
    if (codes[i] == A_TAKE_PAIR) {
        uint8_t recipient[20];
        return words(p[i], 3) && address_at(p[i], 0, c[0]) && address_at(p[i], 32, c[1]) &&
               address_at(p[i], 64, recipient) && to_self(recipient, self);
    }
    return words(p[i], 1) && words(p[i + 1], 1) && address_at(p[i], 0, c[0]) && address_at(p[i + 1], 0, c[1]);
}
static int sweep_ok(view p, const uint8_t self[20]) {
    uint8_t currency[20], to[20];
    return words(p, 2) && address_at(p, 0, currency) && address_at(p, 32, to) &&
           memcmp(currency, NATIVE, 20) == 0 && to_self(to, self);
}
/* `shape`: the action codes as a string literal, e.g. "\x02\x0d"; its length is explicit, as a
 * code may be 0x00 (INCREASE_LIQUIDITY). */
static int codes_are(const uint8_t *codes, size_t n, const char *shape, size_t shape_len) {
    return shape_len == n && memcmp(codes, shape, n) == 0;
}
#define SHAPE_IS(lit) codes_are(codes, n, lit, sizeof(lit) - 1)

static int modify_liquidities(view data, const uint8_t value[32], const uint8_t self[20], size_t trailing,
                              bvcc_position *out, pool_key *key) {
    view v = args(data), u, acts, p[4];
    size_t end, e1, e2;
    if (!expect(v, 0, 0x40) || !blob(v, 0x40, &u, &end) || v.n - end > trailing) return 0;
    if (!expect(u, 0, 0x40) || !blob(u, 0x40, &acts, &e1) || !expect(u, 32, e1)) return 0;
    const size_t n = acts.n;
    if (n < 2 || n > 4) return 0;
    if (!blobs(u, e1, n, p, &e2) || e2 != u.n) return 0;
    const uint8_t *codes = acts.p;
    out->version = 4;
    uint8_t c[2][20];

    if (SHAPE_IS("\x02\x0d") || SHAPE_IS("\x02\x0d\x14")) {
        view m = p[0];
        out->action = BVCC_POS_MINT;
        if (!read_pool_key(m, 0, key)) return 0;
        if (!int24_at(m, 160, &out->tick_lower) || !int24_at(m, 192, &out->tick_upper)) return 0;
        if (!any_word(m, 224, out->liquidity)) return 0;
        out->has_liquidity = 1;
        if (!uint_at(m, 256, 128, out->pay[0]) || !uint_at(m, 288, 128, out->pay[1])) return 0;
        out->has_pay = 1;
        uint8_t owner[20];
        if (!address_at(m, 320, owner) || !hook_data(m, 12, &out->hook_data_bytes)) return 0;
        const int32_t lo = out->tick_lower, hi = out->tick_upper;
        if (lo >= hi || lo < MIN_TICK || hi > MAX_TICK || lo % key->tick_spacing || hi % key->tick_spacing) return 0;
        if (!to_self(owner, self)) return 0;
        if (!pair_of(codes, p, 1, self, c)) return 0;
        if (memcmp(c[0], key->currency0, 20) != 0 || memcmp(c[1], key->currency1, 20) != 0) return 0;
        out->refund = (uint8_t)(n == 3);
        if (out->refund && !sweep_ok(p[2], self)) return 0;
        out->fee = key->fee;
        out->tick_spacing = key->tick_spacing;
        memcpy(out->hooks, key->hooks, 20);
    } else if (SHAPE_IS("\x00\x12\x12") || SHAPE_IS("\x00\x12\x12\x14") ||
               SHAPE_IS("\x00\x0d") || SHAPE_IS("\x00\x0d\x14")) {
        view m = p[0];
        if (!expect(m, 128, 0xa0)) return 0;
        out->action = BVCC_POS_INCREASE;
        if (!any_word(m, 0, out->token_id) || !any_word(m, 32, out->liquidity)) return 0;
        out->has_token_id = out->has_liquidity = 1;
        if (!uint_at(m, 64, 128, out->pay[0]) || !uint_at(m, 96, 128, out->pay[1])) return 0;
        out->has_pay = 1;
        if (!hook_data(m, 5, &out->hook_data_bytes)) return 0;
        if (!pair_of(codes, p, 1, self, c) || !lt(c[0], c[1])) return 0;
        out->refund = (uint8_t)(codes[n - 1] == A_SWEEP);
        if (out->refund && !sweep_ok(p[n - 1], self)) return 0;
    } else if (SHAPE_IS("\x01\x11") || SHAPE_IS("\x01\x12\x12") ||
               SHAPE_IS("\x03\x11") || SHAPE_IS("\x03\x12\x12")) {
        view m = p[0];
        if (codes[0] == A_DECREASE) {
            if (!any_word(m, 0, out->token_id) || !any_word(m, 32, out->liquidity)) return 0;
            out->has_token_id = out->has_liquidity = 1;
            if (!uint_at(m, 64, 128, out->receive[0]) || !uint_at(m, 96, 128, out->receive[1])) return 0;
            out->has_receive = 1;
            if (!hook_data(m, 5, &out->hook_data_bytes)) return 0;
            out->action = is_zero32(out->liquidity) ? BVCC_POS_COLLECT : BVCC_POS_DECREASE;
        } else {
            out->action = BVCC_POS_BURN;
            out->burns = 1;
            if (!any_word(m, 0, out->token_id)) return 0;
            out->has_token_id = 1;
            if (!uint_at(m, 32, 128, out->receive[0]) || !uint_at(m, 64, 128, out->receive[1])) return 0;
            out->has_receive = 1;
            if (!hook_data(m, 4, &out->hook_data_bytes)) return 0;
        }
        if (!pair_of(codes, p, 1, self, c) || !lt(c[0], c[1])) return 0;
    } else {
        return 0;
    }
    memcpy(out->currencies, c, sizeof(c));
    out->has_currencies = 1;

    /* ETH: only for a deposit of the native currency, with the unused part swept back. */
    const int native = memcmp(c[0], NATIVE, 20) == 0;
    const int has_value = !is_zero32(value);
    if (out->has_pay) {
        if (out->refund && !native) return 0;
        if (has_value && (!native || !out->refund)) return 0;
        if (native && !is_zero32(out->pay[0]) && !has_value) return 0;
    } else if (has_value) {
        return 0;
    }
    return 1;
}

static int initialize_pool(view call, pool_key *key, uint8_t sqrt_price[32]) {
    view v = args(call);
    if (!words(v, 6) || !read_pool_key(v, 0, key) || !uint_at(v, 160, 160, sqrt_price)) return 0;
    return memcmp(sqrt_price, MIN_SQRT, 32) >= 0 && memcmp(sqrt_price, MAX_SQRT, 32) < 0;
}

/* permit / permitBatch through the PositionManager: owner, spender and tokens. */
static int permit_call(view call, uint32_t selector, const uint8_t self[20], const uint8_t manager[20],
                       uint8_t tokens[2][20], size_t *count) {
    view v = args(call), sig;
    uint8_t owner[20], spender[20];
    size_t sig_at, end;
    if (!address_at(v, 0, owner) || memcmp(owner, self, 20) != 0) return 0;
    if (selector == SEL_PERMIT) {
        if (!address_at(v, 32, tokens[0]) || !uint_at(v, 64, 160, NULL) || !uint_at(v, 96, 48, NULL) ||
            !uint_at(v, 128, 48, NULL)) return 0;
        *count = 1;
        if (!address_at(v, 160, spender) || !expect(v, 224, 0x100)) return 0;
        sig_at = 0x100;
    } else {
        size_t n;
        if (!expect(v, 32, 0x60) || !expect(v, 0x60, 0x60) || !address_at(v, 0x80, spender)) return 0;
        if (!size_at(v, 0xc0, &n) || n < 1 || n > 2) return 0;
        for (size_t i = 0; i < n; i++) {
            const size_t at = 0xe0 + 128 * i;
            if (!address_at(v, at, tokens[i]) || !uint_at(v, at + 32, 160, NULL) || !uint_at(v, at + 64, 48, NULL) ||
                !uint_at(v, at + 96, 48, NULL)) return 0;
        }
        *count = n;
        sig_at = 0xe0 + 128 * n;
        if (!expect(v, 64, sig_at)) return 0;
    }
    if (memcmp(spender, manager, 20) != 0) return 0;
    return blob(v, sig_at, &sig, &end) && end == v.n;
}

static int decode_v4(view data, const uint8_t value[32], const uint8_t self[20], const uint8_t manager[20],
                     bvcc_position *out) {
    pool_key key;
    const uint32_t selector = selector_of(data);
    if (selector == SEL_MODIFY) return modify_liquidities(data, value, self, MAX_TRAILING, out, &key);
    if (selector != SEL_MULTICALL) return 0;
    view parts[4];
    size_t count;
    if (!multicall_parts(data, MAX_TRAILING, parts, &count) || count < 2 || count > 3) return 0;
    int has_init = 0, has_permit = 0;
    pool_key init_key;
    uint8_t tokens[2][20];
    size_t token_count = 0;
    for (size_t i = 0; i + 1 < count; i++) {
        const uint32_t s = selector_of(parts[i]);
        if (s == SEL_INITIALIZE && !has_init && !has_permit) {
            if (!initialize_pool(parts[i], &init_key, out->init_sqrt_price)) return 0;
            has_init = 1;
        } else if ((s == SEL_PERMIT_BATCH || s == SEL_PERMIT) && !has_permit) {
            if (!permit_call(parts[i], s, self, manager, tokens, &token_count)) return 0;
            has_permit = 1;
        } else {
            return 0;
        }
    }
    if (selector_of(parts[count - 1]) != SEL_MODIFY) return 0;
    if (!modify_liquidities(parts[count - 1], value, self, 0, out, &key)) return 0;
    if (has_init && (out->action != BVCC_POS_MINT || !same_key(&init_key, &key))) return 0;
    if (has_permit) {
        if (!out->has_pay) return 0;
        for (size_t i = 0; i < token_count; i++) {
            if (memcmp(tokens[i], NATIVE, 20) == 0) return 0;
            if (memcmp(tokens[i], out->currencies[0], 20) != 0 && memcmp(tokens[i], out->currencies[1], 20) != 0) return 0;
        }
    }
    out->has_init = (uint8_t)has_init;
    out->permit = (uint8_t)has_permit;
    return 1;
}

/* ---- v3 ------------------------------------------------------------------- */

typedef struct { uint32_t s; view v; } v3_call;

static int v3_id(view v, bvcc_position *out) {
    uint8_t id[32];
    if (!any_word(v, 0, id)) return 0;
    if (out->has_token_id && memcmp(out->token_id, id, 32) != 0) return 0;
    memcpy(out->token_id, id, 32);
    out->has_token_id = 1;
    return 1;
}

static int finish_v3(bvcc_position *out, const uint8_t value[32]) {
    return out->has_pay || is_zero32(value);
}

static int decode_v3(view data, const uint8_t value[32], const uint8_t self[20], const uint8_t weth[20],
                     bvcc_position *out) {
    v3_call calls[4];
    size_t count;
    out->version = 3;
    if (selector_of(data) == SEL_MULTICALL) {
        view parts[4];
        if (!multicall_parts(data, MAX_TRAILING, parts, &count)) return 0;
        for (size_t i = 0; i < count; i++) {
            calls[i].s = selector_of(parts[i]);
            calls[i].v = args(parts[i]);
        }
    } else {
        /* A lone call may carry the trailing tag too. */
        const uint32_t s = selector_of(data);
        size_t w;
        switch (s) {
            case SEL_MINT: w = 11; break;
            case SEL_INCREASE: w = 6; break;
            case SEL_DECREASE: w = 5; break;
            case SEL_COLLECT: w = 4; break;
            case SEL_BURN: w = 1; break;
            default: return 0;
        }
        view a = args(data);
        if (a.n < 32 * w || a.n - 32 * w > MAX_TRAILING) return 0;
        a.n = 32 * w;
        calls[0].s = s;
        calls[0].v = a;
        count = 1;
    }
    const int has_value = !is_zero32(value);
#define SHAPE1(a) (count == 1 && calls[0].s == (a))
#define SHAPE2(a, b) (count == 2 && calls[0].s == (a) && calls[1].s == (b))

    if (SHAPE1(SEL_MINT) || SHAPE2(SEL_MINT, SEL_REFUND_ETH) || SHAPE1(SEL_INCREASE) || SHAPE2(SEL_INCREASE, SEL_REFUND_ETH)) {
        view v = calls[0].v;
        if (calls[0].s == SEL_MINT) {
            uint8_t owner[20];
            if (!words(v, 11)) return 0;
            out->action = BVCC_POS_MINT;
            if (!address_at(v, 0, out->currencies[0]) || !address_at(v, 32, out->currencies[1])) return 0;
            if (!lt(out->currencies[0], out->currencies[1])) return 0;
            if (!uint_at(v, 64, 24, NULL) || !small(v, 64, &out->fee)) return 0;
            if (!int24_at(v, 96, &out->tick_lower) || !int24_at(v, 128, &out->tick_upper)) return 0;
            if (out->tick_lower >= out->tick_upper || out->tick_lower < MIN_TICK || out->tick_upper > MAX_TICK) return 0;
            if (!any_word(v, 160, out->pay[0]) || !any_word(v, 192, out->pay[1])) return 0;
            if (!address_at(v, 288, owner) || memcmp(owner, self, 20) != 0) return 0;
            out->has_currencies = 1;
        } else {
            if (!words(v, 6)) return 0;
            out->action = BVCC_POS_INCREASE;
            if (!v3_id(v, out) || !any_word(v, 32, out->pay[0]) || !any_word(v, 64, out->pay[1])) return 0;
            out->raw = 1;
        }
        out->has_pay = 1;
        if (count == 2) {
            if (!words(calls[1].v, 0)) return 0;
            out->refund = 1;
        }
        if (has_value && !out->refund) return 0;
        if (out->refund && !has_value) return 0;
        if (out->action == BVCC_POS_MINT && has_value && memcmp(out->currencies[0], weth, 20) != 0 &&
            memcmp(out->currencies[1], weth, 20) != 0) return 0;
    } else if (SHAPE1(SEL_BURN)) {
        if (!words(calls[0].v, 1)) return 0;
        out->action = BVCC_POS_BURN;
        out->burns = 1;
        if (!v3_id(calls[0].v, out)) return 0;
    } else {
        /* [decreaseLiquidity] collect [unwrapWETH9 + sweepToken, either order] [burn] */
        size_t i = 0;
        if (calls[0].s == SEL_DECREASE) {
            view v = calls[0].v;
            if (!words(v, 5) || !v3_id(v, out)) return 0;
            if (!uint_at(v, 32, 128, out->liquidity)) return 0;
            out->has_liquidity = 1;
            if (!any_word(v, 64, out->receive[0]) || !any_word(v, 96, out->receive[1])) return 0;
            out->has_receive = 1;
            i = 1;
        }
        if (i >= count || calls[i].s != SEL_COLLECT) {
            if (i == 1 && count == 1) {
                out->action = BVCC_POS_DECREASE;
                out->raw = 1;
                return finish_v3(out, value);
            }
            return 0;
        }
        view c = calls[i].v;
        uint8_t recipient[20];
        if (!words(c, 4) || !v3_id(c, out) || !uint_at(c, 64, 128, NULL) || !uint_at(c, 96, 128, NULL)) return 0;
        if (!address_at(c, 32, recipient)) return 0;
        out->collects = 1;
        i++;
        if (memcmp(recipient, self, 20) == 0) {
            out->raw = 1;
        } else if (memcmp(recipient, NATIVE, 20) == 0) {
            /* Collected into the manager, then unwrapped and swept to this wallet. */
            if (i + 1 >= count) return 0;
            const v3_call *a = &calls[i], *b = &calls[i + 1];
            const v3_call *unwrap = a->s == SEL_UNWRAP_WETH9 ? a : b->s == SEL_UNWRAP_WETH9 ? b : NULL;
            const v3_call *sweep = a->s == SEL_SWEEP_TOKEN ? a : b->s == SEL_SWEEP_TOKEN ? b : NULL;
            if (!unwrap || !sweep) return 0;
            uint8_t to1[20], to2[20], token[20], min_weth[32], min_token[32];
            if (!words(unwrap->v, 2) || !words(sweep->v, 3)) return 0;
            if (!any_word(unwrap->v, 0, min_weth) || !address_at(unwrap->v, 32, to1)) return 0;
            if (!address_at(sweep->v, 0, token) || !any_word(sweep->v, 32, min_token) || !address_at(sweep->v, 64, to2)) return 0;
            if (memcmp(to1, self, 20) != 0 || memcmp(to2, self, 20) != 0) return 0;
            if (memcmp(token, weth, 20) == 0 || memcmp(token, NATIVE, 20) == 0) return 0;
            const int weth_first = lt(weth, token);
            memcpy(out->currencies[0], weth_first ? weth : token, 20);
            memcpy(out->currencies[1], weth_first ? token : weth, 20);
            memcpy(out->sweep_mins[0], weth_first ? min_weth : min_token, 32);
            memcpy(out->sweep_mins[1], weth_first ? min_token : min_weth, 32);
            out->has_currencies = out->has_sweep_mins = out->unwraps = 1;
            i += 2;
        } else {
            return 0;
        }
        if (i + 1 == count && calls[i].s == SEL_BURN) {
            if (!words(calls[i].v, 1) || !v3_id(calls[i].v, out)) return 0;
            out->burns = 1;
            i++;
        }
        if (i != count) return 0;
        if (!out->has_liquidity) out->action = out->burns ? BVCC_POS_BURN : BVCC_POS_COLLECT;
        else out->action = is_zero32(out->liquidity) ? BVCC_POS_COLLECT : BVCC_POS_DECREASE;
    }
#undef SHAPE1
#undef SHAPE2
    return finish_v3(out, value);
}

int bvcc_positions_decode(const uint8_t *data, size_t len, const uint8_t value[32], uint8_t version,
                          const uint8_t self[20], const uint8_t manager[20], const uint8_t weth[20],
                          bvcc_position *out) {
    memset(out, 0, sizeof(*out));
    if (!data || len < 4) return 0;
    view d = {data, len};
    const int ok = version == 4 ? decode_v4(d, value, self, manager, out) : decode_v3(d, value, self, weth, out);
    if (!ok) memset(out, 0, sizeof(*out));
    return ok;
}

/* ---- prices: unsigned integers of up to 896 bits ------------------------------ */

#define LIMBS 28
typedef struct { uint32_t l[LIMBS]; } big; /* least significant first */

static void big_set(big *a, uint32_t v) { memset(a, 0, sizeof(*a)); a->l[0] = v; }
static void big_from_be(big *a, const uint8_t *b, size_t n) {
    memset(a, 0, sizeof(*a));
    for (size_t i = 0; i < n; i++) {
        const size_t bit = 8 * (n - 1 - i);
        a->l[bit / 32] |= (uint32_t)b[i] << (bit % 32);
    }
}
static int big_is_zero(const big *a) {
    for (int i = 0; i < LIMBS; i++) if (a->l[i]) return 0;
    return 1;
}
static int big_cmp(const big *a, const big *b) {
    for (int i = LIMBS - 1; i >= 0; i--) if (a->l[i] != b->l[i]) return a->l[i] < b->l[i] ? -1 : 1;
    return 0;
}
static int big_mul_small(big *a, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < LIMBS; i++) {
        carry += (uint64_t)a->l[i] * m;
        a->l[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return carry == 0;
}
static int big_mul(const big *a, const big *b, big *out) {
    big r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < LIMBS; i++) {
        if (!a->l[i]) continue;
        uint64_t carry = 0;
        for (int j = 0; j < LIMBS; j++) {
            if (i + j >= LIMBS) {
                if (b->l[j] || carry) return 0;
                continue;
            }
            carry += (uint64_t)a->l[i] * b->l[j] + r.l[i + j];
            r.l[i + j] = (uint32_t)carry;
            carry >>= 32;
        }
        if (carry) return 0;
    }
    *out = r;
    return 1;
}
static int big_pow10(big *a, unsigned k) {
    for (unsigned i = 0; i < k; i++) if (!big_mul_small(a, 10)) return 0;
    return 1;
}
static int big_add(big *a, const big *b) {
    uint64_t carry = 0;
    for (int i = 0; i < LIMBS; i++) {
        carry += (uint64_t)a->l[i] + b->l[i];
        a->l[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return carry == 0;
}
static void big_sub(big *a, const big *b) { /* a >= b */
    uint64_t borrow = 0;
    for (int i = 0; i < LIMBS; i++) {
        const uint64_t sub = (uint64_t)b->l[i] + borrow;
        borrow = a->l[i] < sub ? 1u : 0u;
        a->l[i] = (uint32_t)((uint64_t)a->l[i] - sub);
    }
}
static int big_bits(const big *a) {
    for (int i = LIMBS - 1; i >= 0; i--) {
        if (!a->l[i]) continue;
        int b = 32;
        while (!(a->l[i] >> (b - 1))) b--;
        return 32 * i + b;
    }
    return 0;
}
static int big_shl(big *a, unsigned bits) {
    if (bits && big_bits(a) + (int)bits > 32 * LIMBS) return 0;
    while (bits) {
        const unsigned s = bits > 31 ? 31 : bits;
        uint32_t carry = 0;
        for (int i = 0; i < LIMBS; i++) {
            const uint32_t next = a->l[i] >> (32 - s);
            a->l[i] = (a->l[i] << s) | carry;
            carry = next;
        }
        bits -= s;
    }
    return 1;
}
static void big_shr(big *a, unsigned bits) {
    while (bits) {
        const unsigned s = bits > 31 ? 31 : bits;
        uint32_t carry = 0;
        for (int i = LIMBS - 1; i >= 0; i--) {
            const uint32_t next = a->l[i] << (32 - s);
            a->l[i] = (a->l[i] >> s) | carry;
            carry = next;
        }
        bits -= s;
    }
}
/* q = floor(a / b), b non-zero. */
static void big_div(const big *a, const big *b, big *q) {
    big r;
    memset(&r, 0, sizeof(r));
    memset(q, 0, sizeof(*q));
    for (int bit = big_bits(a) - 1; bit >= 0; bit--) {
        big_shl(&r, 1);
        r.l[0] |= (a->l[bit / 32] >> (bit % 32)) & 1u;
        if (big_cmp(&r, b) >= 0) {
            big_sub(&r, b);
            q->l[bit / 32] |= 1u << (bit % 32);
        }
    }
}
static int big_digits(const big *a) {
    big t = *a, ten, q;
    int n = 0;
    big_set(&ten, 10);
    if (big_is_zero(&t)) return 1;
    while (!big_is_zero(&t)) {
        big_div(&t, &ten, &q);
        t = q;
        n++;
    }
    return n;
}

/* num/den >= 10^k */
static int ge_pow10(const big *num, const big *den, int k, int *ok) {
    big a = *num, b = *den;
    if (k >= 0) *ok &= big_pow10(&b, (unsigned)k);
    else *ok &= big_pow10(&a, (unsigned)-k);
    return big_cmp(&a, &b) >= 0;
}

static void trim(char *t) {
    if (!strchr(t, '.')) return;
    size_t n = strlen(t);
    while (n && t[n - 1] == '0') t[--n] = '\0';
    if (n && t[n - 1] == '.') t[--n] = '\0';
}

/* positions.js formatSignificant */
static int format_significant(const big *num, const big *den, char *out, size_t cap) {
    if (big_is_zero(num)) return snprintf(out, cap, "0");
    int ok = 1, e = big_digits(num) - big_digits(den);
    while (ge_pow10(num, den, e + 1, &ok) && ok) e++;
    while (!ge_pow10(num, den, e, &ok) && ok) e--;
    if (!ok) return -1;
    const int k = 5 - e;
    big n = *num, d = *den, q, two_n, two_d;
    if (k >= 0) ok &= big_pow10(&n, (unsigned)k);
    else ok &= big_pow10(&d, (unsigned)-k);
    two_n = n;
    two_d = d;
    ok &= big_mul_small(&two_n, 2) && big_mul_small(&two_d, 2) && big_add(&two_n, &d);
    if (!ok) return -1;
    big_div(&two_n, &two_d, &q);
    uint32_t qv = q.l[0];
    if (qv == 1000000u) { qv = 100000u; e++; }
    char s[16], t[96];
    snprintf(s, sizeof(s), "%06lu", (unsigned long)qv);
    if (e >= 12 || e < -6) {
        snprintf(t, sizeof(t), "%c.%s", s[0], s + 1);
        trim(t);
        return snprintf(out, cap, "%se%c%d", t, e < 0 ? '-' : '+', e < 0 ? -e : e);
    }
    if (e >= 5) {
        int w = snprintf(t, sizeof(t), "%s", s);
        for (int i = 0; i < e - 5; i++) t[w++] = '0';
        t[w] = '\0';
    } else if (e >= 0) {
        snprintf(t, sizeof(t), "%.*s.%s", e + 1, s, s + e + 1);
        trim(t);
    } else {
        int w = snprintf(t, sizeof(t), "0.");
        for (int i = 0; i < -e - 1; i++) t[w++] = '0';
        snprintf(t + w, sizeof(t) - (size_t)w, "%s", s);
        trim(t);
    }
    return snprintf(out, cap, "%s", t);
}

static const uint32_t TICK_FACTORS[19][4] = {
    /* most significant limb first */
    {0xfff97272u, 0x373d4132u, 0x59a46990u, 0x580e213au}, {0xfff2e50fu, 0x5f656932u, 0xef12357cu, 0xf3c7fdccu},
    {0xffe5cacau, 0x7e10e4e6u, 0x1c3624eau, 0xa0941cd0u}, {0xffcb9843u, 0xd60f6159u, 0xc9db5883u, 0x5c926644u},
    {0xff973b41u, 0xfa98c081u, 0x472e6896u, 0xdfb254c0u}, {0xff2ea164u, 0x66c96a38u, 0x43ec78b3u, 0x26b52861u},
    {0xfe5dee04u, 0x6a99a2a8u, 0x11c461f1u, 0x969c3053u}, {0xfcbe86c7u, 0x900a88aeu, 0xdcffc83bu, 0x479aa3a4u},
    {0xf987a725u, 0x3ac41317u, 0x6f2b074cu, 0xf7815e54u}, {0xf3392b08u, 0x22b70005u, 0x940c7a39u, 0x8e4b70f3u},
    {0xe7159475u, 0xa2c29b74u, 0x43b29c7fu, 0xa6e889d9u}, {0xd097f3bdu, 0xfd2022b8u, 0x845ad8f7u, 0x92aa5825u},
    {0xa9f74646u, 0x2d870fdfu, 0x8a65dc1fu, 0x90e061e5u}, {0x70d869a1u, 0x56d2a1b8u, 0x90bb3df6u, 0x2baf32f7u},
    {0x31be135fu, 0x97d08fd9u, 0x81231505u, 0x542fcfa6u}, {0x09aa508bu, 0x5b7a84e1u, 0xc677de54u, 0xf3e99bc9u},
    {0x005d6af8u, 0xdedb8119u, 0x6699c329u, 0x225ee604u}, {0x00002216u, 0xe584f5fau, 0x1ea92604u, 0x1bedfe98u},
    {0x00000000u, 0x048a1703u, 0x91f7dc42u, 0x444e8fa2u},
};

int bvcc_positions_sqrt_at_tick(int32_t tick, uint8_t out[32]) {
    const uint32_t abs = (uint32_t)(tick < 0 ? -tick : tick);
    if (abs > (uint32_t)MAX_TICK) return 0;
    big ratio;
    if (abs & 1u) {
        static const uint8_t first[16] = {0xff, 0xfc, 0xb9, 0x33, 0xbd, 0x6f, 0xad, 0x37,
                                          0xaa, 0x2d, 0x16, 0x2d, 0x1a, 0x59, 0x40, 0x01};
        big_from_be(&ratio, first, 16);
    } else {
        big_set(&ratio, 1);
        big_shl(&ratio, 128);
    }
    for (int i = 0; i < 19; i++) {
        if (!(abs & (2u << i))) continue;
        big f;
        memset(&f, 0, sizeof(f));
        for (int k = 0; k < 4; k++) f.l[k] = TICK_FACTORS[i][3 - k];
        big_mul(&ratio, &f, &ratio);
        big_shr(&ratio, 128);
    }
    if (tick > 0) {
        big max, q;
        memset(&max, 0, sizeof(max));
        for (int k = 0; k < 8; k++) max.l[k] = 0xffffffffu;
        big_div(&max, &ratio, &q);
        ratio = q;
    }
    const int round_up = ratio.l[0] != 0;
    big_shr(&ratio, 32);
    if (round_up) {
        big one;
        big_set(&one, 1);
        big_add(&ratio, &one);
    }
    memset(out, 0, 32);
    for (int i = 0; i < 8; i++)
        for (int b = 0; b < 4; b++) out[31 - 4 * i - b] = (uint8_t)(ratio.l[i] >> (8 * b));
    return 1;
}

int bvcc_positions_format_price(const uint8_t sqrt_price[32], unsigned decimals0, unsigned decimals1,
                                char *out, size_t cap) {
    big s, num, den;
    big_from_be(&s, sqrt_price, 32);
    if (!big_mul(&s, &s, &num) || !big_pow10(&num, decimals0)) return -1;
    big_set(&den, 1);
    if (!big_shl(&den, 192) || !big_pow10(&den, decimals1)) return -1;
    return format_significant(&num, &den, out, cap);
}

void bvcc_positions_usable_ticks(int32_t tick_spacing, int32_t *min_tick, int32_t *max_tick) {
    *min_tick = -(MAX_TICK / tick_spacing) * tick_spacing;
    *max_tick = (MAX_TICK / tick_spacing) * tick_spacing;
}
