#include "bvcc_update.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

long bvcc_base64_decode(const char *in, size_t len, uint8_t *out, size_t cap) {
    if (!in || len == 0 || len % 4) return -1;
    size_t n = 0;
    for (size_t i = 0; i < len; i += 4) {
        const int last = i + 4 == len;
        int v[4];
        int pad = 0;
        for (size_t k = 0; k < 4; k++) {
            if (in[i + k] == '=') {
                if (!last || k < 2) return -1;
                v[k] = 0;
                pad++;
            } else {
                if (pad) return -1; /* data after '=' */
                v[k] = b64_value(in[i + k]);
                if (v[k] < 0) return -1;
            }
        }
        const unsigned long word = ((unsigned long)v[0] << 18) | ((unsigned long)v[1] << 12) | ((unsigned long)v[2] << 6) | (unsigned long)v[3];
        /* canonical: the bits a padded group drops must be zero */
        if ((pad == 1 && (v[2] & 3)) || (pad == 2 && (v[1] & 15))) return -1;
        const size_t take = (size_t)(3 - pad);
        if (n + take > cap) return -1;
        out[n++] = (uint8_t)(word >> 16);
        if (take > 1) out[n++] = (uint8_t)(word >> 8);
        if (take > 2) out[n++] = (uint8_t)word;
    }
    return (long)n;
}

int bvcc_version_parse(const char *s, unsigned v[3]) {
    if (!s) return 0;
    for (int part = 0; part < 3; part++) {
        if (*s < '0' || *s > '9') return 0;
        if (*s == '0' && s[1] >= '0' && s[1] <= '9') return 0; /* no leading zeros */
        unsigned long x = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            x = x * 10u + (unsigned long)(*s - '0');
            if (++digits > 5 || x > 65535u) return 0;
            s++;
        }
        v[part] = (unsigned)x;
        if (part < 2) {
            if (*s != '.') return 0;
            s++;
        }
    }
    return *s == '\0';
}

int bvcc_version_compare(const unsigned a[3], const unsigned b[3]) {
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

int bvcc_update_key_digest(const uint8_t block[1216], void (*sha256)(const uint8_t *, size_t, uint8_t[32]),
                           uint8_t digest[32]) {
    if (!block || !sha256 || block[0] != 0xE7 || block[1] != 0x02) return 0;
    sha256(block + 36, 812 - 36, digest);
    return 1;
}

/* Keys that sign BVCC firmware: the SHA-256 of each public key (espsecure digest-sbv2-public-key). */
static const struct {
    uint8_t digest[32];
    const char *name;
    int test;
} KEYS[] = {
    /* The test key of firmware 1.4: signs test builds only, never a release. */
    {{0xc3, 0x1c, 0xd8, 0xfc, 0xcb, 0x9e, 0x7d, 0x68, 0x84, 0xc5, 0xb5, 0x94, 0xc2, 0xbf, 0xa3, 0x90,
      0xaf, 0x53, 0x41, 0x1a, 0x84, 0xe8, 0xb7, 0xd0, 0xaa, 0xd8, 0xdd, 0x3b, 0xdf, 0x9e, 0x3e, 0x96},
     "BVCC TEST KEY, tests only", 1},
    /* The release keys, made and used offline: key 1 signs releases, keys 2 and 3 are reserves.
       A secured board has the digests of the three in its eFuses. */
    {{0xa9, 0xb3, 0xaa, 0xb4, 0x4b, 0x26, 0xc7, 0x8c, 0xfe, 0x72, 0x30, 0xa8, 0x21, 0xc2, 0x05, 0x66,
      0xd4, 0x7f, 0xab, 0xe2, 0xe0, 0x43, 0xb8, 0x00, 0xb3, 0xf4, 0x7d, 0xd1, 0x69, 0x07, 0x1d, 0xd4},
     "BVCC KEY 1 (main)", 0},
    {{0x84, 0xbf, 0xf2, 0x49, 0x28, 0x06, 0x0f, 0xd4, 0xd2, 0xe4, 0xa3, 0x76, 0x5c, 0x0a, 0xf8, 0x5f,
      0x00, 0xe2, 0x14, 0x82, 0x36, 0x75, 0x8e, 0x58, 0x7a, 0x11, 0x9e, 0x7a, 0x8f, 0xdd, 0xa4, 0xb0},
     "BVCC KEY 2 (reserve)", 0},
    {{0xfb, 0xce, 0x4e, 0x9a, 0xe1, 0x40, 0xd4, 0x6b, 0xa2, 0xaf, 0x43, 0xa2, 0xce, 0xf0, 0x18, 0x12,
      0x18, 0x3b, 0xd9, 0x29, 0x43, 0xf7, 0x5a, 0xca, 0x64, 0xa2, 0x44, 0xfa, 0x1d, 0xfa, 0x07, 0xd5},
     "BVCC KEY 3 (reserve)", 0},
};

const char *bvcc_update_key_name(const uint8_t digest[32], int *test) {
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if (memcmp(KEYS[i].digest, digest, 32) == 0) {
            if (test) *test = KEYS[i].test;
            return KEYS[i].name;
        }
    }
    if (test) *test = 0;
    return NULL;
}

static void row(bvcc_row *r, int warn, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void row(bvcc_row *r, int warn, const char *fmt, ...) {
    memset(r, 0, sizeof(*r));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->text, sizeof(r->text), fmt, ap);
    va_end(ap);
    r->warn = (uint8_t)(warn ? 1 : 0);
}

static void hex(const uint8_t *p, size_t n, char *out) {
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = digits[p[i] >> 4];
        out[2 * i + 1] = digits[p[i] & 15];
    }
    out[2 * n] = '\0';
}

/* 1,310,720 */
static void thousands(uint32_t n, char out[16]) {
    char digits[11];
    const int len = snprintf(digits, sizeof(digits), "%lu", (unsigned long)n);
    int k = 0;
    for (int i = 0; i < len; i++) {
        if (i && (len - i) % 3 == 0) out[k++] = ',';
        out[k++] = digits[i];
    }
    out[k] = '\0';
}

unsigned bvcc_update_rows(const bvcc_update_review *u, bvcc_row rows[BVCC_SCREEN_ROWS]) {
    char a[65], b[65], size[16];
    unsigned n = 0;
    row(&rows[n++], 0, "Install: v%u.%u.%u", u->version[0], u->version[1], u->version[2]);
    row(&rows[n++], 0, "Running now: v%u.%u.%u", u->running[0], u->running[1], u->running[2]);
    thousands(u->size, size);
    row(&rows[n++], 0, "Size: %s bytes", size);
    hex(u->sha256, 32, a);
    row(&rows[n++], 0, "SHA-256 of the file:");
    memcpy(b, a, 32); b[32] = '\0';
    row(&rows[n++], 0, "%s", b);
    row(&rows[n++], 0, "%s", a + 32);
    int test = 0;
    const char *name = bvcc_update_key_name(u->key_digest, &test);
    hex(u->key_digest, 32, a);
    if (name) row(&rows[n++], test, "Signed by: %s", name);
    else row(&rows[n++], 1, "Signed by: a key BVCC does not list");
    row(&rows[n++], 0, "Key: %.16s...%s", a, a + 48);
    row(&rows[n++], 0, "Your PIN next. If the new version does not");
    row(&rows[n++], 0, "start, v%u.%u.%u returns by itself.", u->running[0], u->running[1], u->running[2]);
    return n;
}
