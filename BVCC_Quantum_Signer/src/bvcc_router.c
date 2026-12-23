#include "bvcc_router.h"

#include <string.h>

// Mirrors router.js, function by function. Every function returns 0 to refuse the call.

#define MAX_COMMANDS 12u
#define MAX_ACTIONS 12u
#define MAX_HOPS 6u
#define MAX_DELIVERIES 4u
#define MAX_LOOSE 8u
#define MAX_TRAILING 64u
#define MAX_APP_FEE_PPM 30000u /* 3 % */

static const uint8_t NATIVE[20] = {0};
static const uint8_t MSG_SENDER[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
static const uint8_t ADDRESS_THIS[20] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};

/* ---- 128-bit amounts ------------------------------------------------------- */

typedef struct { uint32_t limb[4]; } u128; /* least significant first */

static int u128_zero(const u128 *a) { return (a->limb[0] | a->limb[1] | a->limb[2] | a->limb[3]) == 0; }
static int u128_less(const u128 *a, const u128 *b) {
    for (int i = 3; i >= 0; i--) if (a->limb[i] != b->limb[i]) return a->limb[i] < b->limb[i];
    return 0;
}
/* a += b; 0 on overflow */
static int u128_add(u128 *a, const u128 *b) {
    uint64_t carry = 0;
    for (unsigned i = 0; i < 4; i++) {
        carry += (uint64_t)a->limb[i] + b->limb[i];
        a->limb[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return carry == 0;
}
/* a -= ceil(a * bips / 10000), for bips up to 10000 */
static void u128_take_bips(u128 *a, uint32_t bips) {
    uint32_t product[5];
    uint64_t carry = 0, rem = 0, borrow = 0;
    for (unsigned i = 0; i < 4; i++) {
        carry += (uint64_t)a->limb[i] * bips;
        product[i] = (uint32_t)carry;
        carry >>= 32;
    }
    product[4] = (uint32_t)carry;
    for (int i = 4; i >= 0; i--) {
        const uint64_t cur = (rem << 32) | product[i];
        product[i] = (uint32_t)(cur / 10000u);
        rem = cur % 10000u;
    }
    borrow = rem ? 1u : 0u; /* round the fee up */
    for (unsigned i = 0; i < 4; i++) {
        const uint64_t sub = (uint64_t)product[i] + borrow;
        borrow = a->limb[i] < sub ? 1u : 0u;
        a->limb[i] = (uint32_t)((uint64_t)a->limb[i] - sub);
    }
}
static void u128_to_word(const u128 *a, uint8_t out[32]) {
    memset(out, 0, 32);
    for (unsigned i = 0; i < 4; i++) {
        for (unsigned k = 0; k < 4; k++) out[31 - 4 * i - k] = (uint8_t)(a->limb[i] >> (8 * k));
    }
}

/* ---- ABI words of a byte range --------------------------------------------- */

typedef struct { const uint8_t *p; size_t n; } view;

static const uint8_t *word(view v, size_t at) { return at <= v.n && v.n - at >= 32 ? v.p + at : NULL; }
static int zeros(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (p[i]) return 0;
    return 1;
}
/* A word below 2^32. */
static int small(view v, size_t at, uint32_t *out) {
    const uint8_t *w = word(v, at);
    if (!w || !zeros(w, 28)) return 0;
    *out = ((uint32_t)w[28] << 24) | ((uint32_t)w[29] << 16) | ((uint32_t)w[30] << 8) | w[31];
    return 1;
}
static int length_at(view v, size_t at, size_t *out) {
    uint32_t n;
    if (!small(v, at, &n) || n > v.n) return 0;
    *out = n;
    return 1;
}
static int expect(view v, size_t at, size_t value) {
    uint32_t n;
    return small(v, at, &n) && n == value;
}
static const uint8_t *address_at(view v, size_t at) {
    const uint8_t *w = word(v, at);
    return w && zeros(w, 12) ? w + 12 : NULL;
}
static int flag_at(view v, size_t at, int *out) {
    uint32_t n;
    if (!small(v, at, &n) || n > 1) return 0;
    *out = (int)n;
    return 1;
}
static int amount_at(view v, size_t at, u128 *out) {
    const uint8_t *w = word(v, at);
    if (!w || !zeros(w, 16)) return 0;
    for (unsigned i = 0; i < 4; i++) {
        const uint8_t *b = w + 28 - 4 * i;
        out->limb[i] = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    }
    return 1;
}
/* `bytes` at `at`: its content and where the next element starts. */
static int blob(view v, size_t at, view *content, size_t *end) {
    size_t n;
    if (!length_at(v, at, &n)) return 0;
    const size_t padded = (n + 31) / 32 * 32;
    if (v.n - at - 32 < padded || !zeros(v.p + at + 32 + n, padded - n)) return 0;
    content->p = v.p + at + 32;
    content->n = n;
    *end = at + 32 + padded;
    return 1;
}
/* `bytes[]` at `at`, its elements laid out one after another. */
static int blobs(view v, size_t at, size_t count, view *list, size_t *end) {
    if (!expect(v, at, count)) return 0;
    const size_t base = at + 32;
    size_t next = 32 * count;
    for (size_t i = 0; i < count; i++) {
        size_t stop;
        if (!expect(v, base + 32 * i, next) || !blob(v, base + next, &list[i], &stop)) return 0;
        next = stop - base;
    }
    *end = base + next;
    return 1;
}
static int same(const uint8_t *a, const uint8_t *b) { return memcmp(a, b, 20) == 0; }

/* ---- Swaps ----------------------------------------------------------------- */

typedef struct {
    const uint8_t *token_in, *token_out, *recipient; /* recipient: V2 and V3 only */
    u128 sold, min;
    int known;       /* `sold` is stated (V4: 0 means what the router was credited with) */
    int bounded;     /* V2, V3: `sold` is an amount below 2^128 and not 0 */
    int user_pays;   /* V2, V3 */
} leg;

/* (recipient, amountIn, amountOutMin, ...) or (recipient, amountOut, amountInMax, ...) */
static int swap_amounts(view v, int exact_out, const uint8_t *in, const uint8_t *out, leg *l) {
    if (!in || !out || same(in, NATIVE) || same(out, NATIVE) || same(in, out)) return 0;
    l->token_in = in;
    l->token_out = out;
    l->recipient = address_at(v, 0);
    if (!l->recipient || !word(v, exact_out ? 64 : 32) || !amount_at(v, exact_out ? 32 : 64, &l->min) ||
        !flag_at(v, 128, &l->user_pays)) return 0;
    memset(&l->sold, 0, sizeof(l->sold));
    l->bounded = amount_at(v, exact_out ? 64 : 32, &l->sold) && !u128_zero(&l->sold);
    return 1;
}

/* Exact in (0x00) or out (0x01): an exact-output path runs backwards. */
static int swap_v3(view v, int exact_out, leg *l) {
    view path;
    size_t end, prices;
    if (!expect(v, 96, 0xc0) || !blob(v, 0xc0, &path, &end)) return 0;
    if (path.n < 43 || (path.n - 20) % 23 != 0 || (path.n - 20) / 23 > MAX_HOPS) return 0;
    const size_t hops = (path.n - 20) / 23;
    if (!expect(v, 160, end) || !length_at(v, end, &prices) || (prices != 0 && prices != hops)) return 0;
    if (v.n != end + 32 + 32 * prices) return 0;
    const uint8_t *first = path.p, *last = path.p + path.n - 20;
    return swap_amounts(v, exact_out, exact_out ? last : first, exact_out ? first : last, l);
}

/* Exact in (0x08). */
static int swap_v2(view v, leg *l) {
    size_t n, prices;
    if (!expect(v, 96, 0xc0) || !length_at(v, 0xc0, &n) || n < 2 || n > MAX_HOPS + 1) return 0;
    const size_t end = 0xc0 + 32 + 32 * n;
    for (size_t i = 0; i < n; i++) if (!address_at(v, 0xc0 + 32 + 32 * i)) return 0;
    if (!expect(v, 160, end) || !length_at(v, end, &prices) || (prices != 0 && prices != n - 1)) return 0;
    if (v.n != end + 32 + 32 * prices) return 0;
    return swap_amounts(v, 0, address_at(v, 0xc0 + 32), address_at(v, end - 32), l);
}

static int v4_amounts(view v, size_t at, int exact_out, const uint8_t *in, const uint8_t *out, leg *l) {
    u128 specified, limit;
    if (!in || !out || same(in, out) || !amount_at(v, at, &specified) || !amount_at(v, at + 32, &limit)) return 0;
    l->token_in = in;
    l->token_out = out;
    l->sold = exact_out ? limit : specified;
    l->min = exact_out ? specified : limit;
    l->known = exact_out || !u128_zero(&specified);
    return 1;
}
static int pool_fee(view v, size_t at) {
    uint32_t fee;
    return small(v, at, &fee) && fee < (1u << 24);
}

static int v4_single(view v, int exact_out, leg *l) {
    view hook_data;
    size_t end;
    int zero_for_one;
    const uint8_t *c0 = address_at(v, 32), *c1 = address_at(v, 64);
    if (!expect(v, 0, 0x20) || !c0 || !c1 || !pool_fee(v, 96) || !address_at(v, 160) || !flag_at(v, 192, &zero_for_one) ||
        !expect(v, 320, 0x140) || !blob(v, 352, &hook_data, &end) || end != v.n) return 0;
    return v4_amounts(v, 224, exact_out, zero_for_one ? c0 : c1, zero_for_one ? c1 : c0, l);
}

static int v4_path(view v, int exact_out, leg *l) {
    const size_t at = 32; /* the struct */
    size_t hops, prices;
    const uint8_t *first = NULL, *last = NULL, *own;
    if (!expect(v, 0, 0x20) || !expect(v, at + 32, 0xa0) || !length_at(v, at + 0xa0, &hops) || hops < 1 || hops > MAX_HOPS) return 0;
    const size_t base = at + 0xa0 + 32;
    size_t next = 32 * hops;
    for (size_t i = 0; i < hops; i++) {
        view hook_data;
        size_t end;
        const size_t key = base + next;
        if (!expect(v, base + 32 * i, next)) return 0;
        last = address_at(v, key);
        if (i == 0) first = last;
        if (!last || !pool_fee(v, key + 32) || !address_at(v, key + 96) || !expect(v, key + 128, 0xa0) ||
            !blob(v, key + 160, &hook_data, &end)) return 0;
        next = end - base;
    }
    if (!expect(v, at + 64, base + next - at) || !length_at(v, base + next, &prices) || (prices != 0 && prices != hops)) return 0;
    if (v.n != base + next + 32 + 32 * prices) return 0;
    own = address_at(v, at); /* currencyIn, or currencyOut of an exact-output swap */
    return v4_amounts(v, at + 96, exact_out, exact_out ? first : own, exact_out ? own : last, l);
}

/* ---- The whole call -------------------------------------------------------- */

typedef struct {
    const uint8_t *self, *weth, *router;
    const uint8_t *token_in; /* NULL: nothing sold yet */
    u128 sold;
    struct { const uint8_t *token; u128 min; int bought; } delivered[MAX_DELIVERIES]; /* what must reach the wallet */
    unsigned deliveries;
    const uint8_t *loose[MAX_LOOSE]; /* tokens put in the router that nothing has used or sent on yet */
    unsigned loose_count;
    const uint8_t *permit;
    uint32_t app_fee_ppm;
    unsigned swaps;
    int exact_out;
} state;

static int takes(state *s, const uint8_t *token, const u128 *most) {
    if (s->token_in && !same(s->token_in, token)) return 0;
    s->token_in = token;
    return u128_add(&s->sold, most);
}
static int gives(state *s, const uint8_t *token, const u128 *min, int bought) {
    unsigned i = 0;
    while (i < s->deliveries && !same(s->delivered[i].token, token)) i++;
    if (i == s->deliveries) {
        if (i == MAX_DELIVERIES) return 0;
        s->delivered[i].token = token;
        memset(&s->delivered[i].min, 0, sizeof(u128));
        s->delivered[i].bought = 0;
        s->deliveries++;
    }
    if (bought) s->delivered[i].bought = 1;
    return u128_add(&s->delivered[i].min, min);
}
static void used(state *s, const uint8_t *token) {
    for (unsigned i = 0; i < s->loose_count; i++) {
        if (!same(s->loose[i], token)) continue;
        s->loose[i] = s->loose[--s->loose_count];
        return;
    }
}
static int park(state *s, const uint8_t *token) {
    used(s, token);
    if (s->loose_count == MAX_LOOSE) return 0;
    s->loose[s->loose_count++] = token;
    return 1;
}
/* 1: the wallet, 0: the router, -1: anyone else, refused. */
static int to_wallet(const state *s, const uint8_t *recipient) {
    if (!recipient) return -1;
    if (same(recipient, s->self) || same(recipient, MSG_SENDER)) return 1;
    return same(recipient, ADDRESS_THIS) ? 0 : -1;
}
static int app_fee(state *s, uint32_t ppm) {
    s->app_fee_ppm += ppm; /* each at most 10^6, checked after every one */
    return s->app_fee_ppm <= MAX_APP_FEE_PPM;
}

/* SETTLE(currency, amount, payerIsUser), SETTLE_ALL(currency, max) */
static int v4_settle(state *s, const uint8_t *actions, const view *params, const leg *legs, size_t count, size_t i) {
    const view q = params[i];
    const int all = actions[i] == 0x0c;
    const uint8_t *token = address_at(q, 0);
    int user_pays = 1;
    if (!token || q.n != (all ? 64u : 96u) || (!all && !flag_at(q, 64, &user_pays))) return 0;
    /* with what the router holds, or native coin: never pulled from the wallet, it is the call's value */
    if (!user_pays || same(token, NATIVE)) {
        used(s, token);
        return 1;
    }
    /* The debt in `token` is what the swaps of this command sell of it, and what is taken of it by
     * amount: the PoolManager lends whatever was not bought. */
    u128 most = {{0, 0, 0, 0}}, stated;
    int bounded = 1, fits = 1;
    for (size_t k = 0; k < count; k++) {
        if (legs[k].token_in) {
            if (!same(legs[k].token_in, token)) continue;
            bounded &= legs[k].known;
            fits &= u128_add(&most, &legs[k].sold);
        } else if (actions[k] == 0x0e) {
            u128 taken;
            const uint8_t *t = address_at(params[k], 0);
            if (!t) return 0;
            if (!same(t, token)) continue;
            if (!amount_at(params[k], 64, &taken)) return 0;
            fits &= u128_add(&most, &taken);
        }
    }
    const uint8_t *w = word(q, 32);
    const int stated_fits = amount_at(q, 32, &stated);
    if (!all) {
        if (!stated_fits) return 0;
        if (!u128_zero(&stated)) return takes(s, token, &stated);
        return bounded && fits && takes(s, token, &most);
    }
    if (bounded && fits && (!stated_fits || u128_less(&most, &stated))) return w && takes(s, token, &most);
    return stated_fits && takes(s, token, &stated);
}

/* TAKE(currency, recipient, amount), TAKE_ALL(currency, min), TAKE_PORTION(currency, recipient, bips) */
static int v4_take(state *s, const uint8_t *actions, const view *params, leg *legs, size_t count, size_t i) {
    const view q = params[i];
    const uint8_t a = actions[i];
    const uint8_t *token = address_at(q, 0);
    if (!token || q.n != (a == 0x0f ? 64u : 96u)) return 0;
    if (a == 0x10) {
        uint32_t bips;
        if (!address_at(q, 32) || !small(q, 64, &bips) || bips > 10000u || !app_fee(s, bips * 100u)) return 0;
        for (size_t k = 0; k < i; k++) {
            if (legs[k].token_in && same(legs[k].token_out, token)) u128_take_bips(&legs[k].min, bips);
        }
        return 1;
    }
    u128 stated, bought = {{0, 0, 0, 0}};
    int consumed = 0;
    if (!amount_at(q, a == 0x0e ? 64 : 32, &stated)) return 0;
    for (size_t k = 0; k < count; k++) {
        if (legs[k].token_in && same(legs[k].token_in, token)) consumed = 1;
    }
    for (size_t k = 0; k < i; k++) {
        if (!legs[k].token_in || !same(legs[k].token_out, token)) continue;
        if (!u128_add(&bought, &legs[k].min)) return 0;
        memset(&legs[k].min, 0, sizeof(u128)); /* no longer there for a later TAKE */
    }
    /* all the credit: what the swaps before it bought */
    if ((a == 0x0f || u128_zero(&stated)) && !consumed && u128_less(&stated, &bought)) stated = bought;
    const int wallet = a == 0x0f ? 1 : to_wallet(s, address_at(q, 32));
    if (wallet < 0) return 0;
    return wallet ? gives(s, token, &stated, 1) : park(s, token);
}

static int swap_v4(state *s, view p) {
    view actions, params[MAX_ACTIONS];
    leg legs[MAX_ACTIONS];
    size_t at, stop;
    if (!expect(p, 0, 0x40) || !blob(p, 0x40, &actions, &at) || !expect(p, 32, at)) return 0;
    if (actions.n < 1 || actions.n > MAX_ACTIONS || !blobs(p, at, actions.n, params, &stop) || stop != p.n) return 0;
    memset(legs, 0, sizeof(legs)); /* token_in NULL: not a swap */
    for (size_t i = 0; i < actions.n; i++) {
        const uint8_t a = actions.p[i];
        if (a == 0x06 || a == 0x08) {
            if (!v4_single(params[i], a == 0x08, &legs[i])) return 0;
        } else if (a == 0x07 || a == 0x09) {
            if (!v4_path(params[i], a == 0x09, &legs[i])) return 0;
        } else {
            continue;
        }
        s->swaps++;
        if (a >= 0x08) s->exact_out = 1;
    }
    for (size_t i = 0; i < actions.n; i++) {
        const uint8_t a = actions.p[i];
        if (legs[i].token_in) continue;
        if (a == 0x0b || a == 0x0c) {
            if (!v4_settle(s, actions.p, params, legs, actions.n, i)) return 0;
        } else if (a == 0x0e || a == 0x0f || a == 0x10) {
            if (!v4_take(s, actions.p, params, legs, actions.n, i)) return 0;
        } else {
            return 0;
        }
    }
    return 1;
}

static int command(state *s, uint8_t c, view p) { /* 0x80, "may fail", is not among the accepted ones */
    const uint8_t *a = address_at(p, 0), *b;
    u128 min;
    if (c == 0x00 || c == 0x01 || c == 0x08) {
        leg l;
        memset(&l, 0, sizeof(l));
        if (!(c == 0x08 ? swap_v2(p, &l) : swap_v3(p, c == 0x01, &l))) return 0;
        s->swaps++;
        if (c == 0x01) s->exact_out = 1;
        if (l.user_pays) {
            if (!l.bounded || !takes(s, l.token_in, &l.sold)) return 0;
        } else {
            used(s, l.token_in);
        }
        const int wallet = to_wallet(s, l.recipient);
        return wallet < 0 ? 0 : wallet ? gives(s, l.token_out, &l.min, 1) : park(s, l.token_out);
    }
    if (c == 0x10) return swap_v4(s, p);
    if (!a) return 0;
    if (c == 0x0b) { /* WRAP_ETH(recipient, amount): the call's value, inside the router */
        if (p.n != 64 || to_wallet(s, a) != 0) return 0;
        used(s, NATIVE);
        return park(s, s->weth);
    }
    if (c == 0x0c) { /* UNWRAP_WETH(recipient, min) */
        const int wallet = to_wallet(s, a);
        if (p.n != 64 || wallet < 0) return 0;
        used(s, s->weth);
        return wallet ? amount_at(p, 32, &min) && gives(s, NATIVE, &min, 0) : park(s, NATIVE);
    }
    b = address_at(p, 32);
    if (c == 0x04) { /* SWEEP(token, recipient, min) */
        if (p.n != 96 || to_wallet(s, b) != 1 || !amount_at(p, 64, &min)) return 0;
        used(s, a);
        return gives(s, a, &min, 0);
    }
    if (c == 0x06 || c == 0x07) { /* PAY_PORTION(token, recipient, bips or 1e18ths) */
        const uint8_t *w = word(p, 64);
        if (p.n != 96 || !b || !w || !zeros(w, 24)) return 0;
        uint64_t part = 0;
        for (unsigned i = 24; i < 32; i++) part = (part << 8) | w[i];
        if (part > (c == 0x06 ? 10000u : 1000000000000000000u)) return 0;
        return app_fee(s, c == 0x06 ? (uint32_t)part * 100u : (uint32_t)((part + 999999999999u) / 1000000000000u));
    }
    if (c == 0x0a) { /* PERMIT2_PERMIT: one this wallet signed, for this router */
        view signature;
        size_t end;
        const uint8_t *spender = address_at(p, 128);
        if (s->permit || !expect(p, 192, 0xe0) || !spender || !same(spender, s->router) ||
            !blob(p, 0xe0, &signature, &end) || end != p.n) return 0;
        s->permit = a;
        return 1;
    }
    return 0;
}

int bvcc_router_decode(const uint8_t *data, size_t len, const uint8_t value[32], const uint8_t self[20],
                       const uint8_t weth[20], const uint8_t router[20], bvcc_router_swap *out) {
    view v, commands, list[MAX_COMMANDS];
    const view sent = {value, 32};
    size_t end, last;
    state s;
    memset(out, 0, sizeof(*out));
    memset(&s, 0, sizeof(s));
    if (len < 4) return 0;
    v.p = data + 4;
    v.n = len - 4;
    if (!expect(v, 0, 0x60) || !word(v, 64) || !blob(v, 0x60, &commands, &end) || !expect(v, 32, end)) return 0;
    if (commands.n < 1 || commands.n > MAX_COMMANDS || !blobs(v, end, commands.n, list, &last)) return 0;
    if (v.n - last > MAX_TRAILING || !amount_at(sent, 0, &s.sold)) return 0;
    s.self = self;
    s.weth = weth;
    s.router = router;
    s.token_in = u128_zero(&s.sold) ? NULL : NATIVE;
    for (size_t i = 0; i < commands.n; i++) if (!command(&s, commands.p[i], list[i])) return 0;
    if (s.swaps == 0 || s.loose_count != 0 || !s.token_in || u128_zero(&s.sold)) return 0;
    if (s.permit && !same(s.permit, s.token_in)) return 0;
    /* What it buys: the one token with a minimum; without any, the one token a swap pays out. */
    unsigned others = 0, sure = 0, paid = 0;
    int pick_sure = -1, pick_paid = -1;
    for (unsigned i = 0; i < s.deliveries; i++) {
        if (same(s.delivered[i].token, s.token_in)) continue;
        others++;
        if (!u128_zero(&s.delivered[i].min)) { sure++; pick_sure = (int)i; }
        if (s.delivered[i].bought) { paid++; pick_paid = (int)i; }
        else if (pick_paid < 0) pick_paid = (int)i;
    }
    int pick;
    if (sure) {
        if (sure != 1) return 0;
        pick = pick_sure;
    } else {
        if (others != 1 && paid != 1) return 0;
        pick = pick_paid;
    }
    memcpy(out->token_in, s.token_in, 20);
    memcpy(out->token_out, s.delivered[pick].token, 20);
    u128_to_word(&s.sold, out->amount_in);
    u128_to_word(&s.delivered[pick].min, out->amount_out_min);
    out->app_fee_ppm = s.app_fee_ppm;
    out->exact_out = (uint8_t)s.exact_out;
    out->permit = (uint8_t)(s.permit != NULL);
    return 1;
}
