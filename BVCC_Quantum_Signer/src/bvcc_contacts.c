#include "bvcc_contacts.h"

#include <string.h>

static int name_char_ok(char c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return 1;
    return c == ' ' || c == '.' || c == '-' || c == '_' || c == '\'' || c == '&' || c == '#' || c == '+' ||
           c == '(' || c == ')' || c == '/';
}

int bvcc_contact_name_ok(const char *name, size_t len) {
    if (!name || len == 0 || len > BVCC_CONTACT_NAME_MAX) return 0;
    if (name[0] == ' ' || name[len - 1] == ' ') return 0;
    for (size_t i = 0; i < len; i++) {
        if (!name_char_ok(name[i])) return 0;
        if (name[i] == ' ' && i > 0 && name[i - 1] == ' ') return 0;
    }
    return 1;
}

static int is_zero(const uint8_t address[20]) {
    uint8_t any = 0;
    for (unsigned i = 0; i < 20; i++) any |= address[i];
    return any == 0;
}

const bvcc_contact *bvcc_contacts_find(const bvcc_contact *list, unsigned count, const uint8_t address[20]) {
    if (!list) return NULL;
    for (unsigned i = 0; i < count; i++) {
        if (memcmp(list[i].address, address, 20) == 0) return &list[i];
    }
    return NULL;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

int bvcc_contacts_find_name(const bvcc_contact *list, unsigned count, const char *name) {
    if (!list || !name) return -1;
    for (unsigned i = 0; i < count; i++) {
        const char *a = list[i].name, *b = name;
        while (*a && *b && lower(*a) == lower(*b)) { a++; b++; }
        if (*a == '\0' && *b == '\0') return (int)i;
    }
    return -1;
}

bvcc_contact_result bvcc_contacts_check(const bvcc_contact *list, unsigned count, const uint8_t address[20],
                                        const char *name) {
    if (!name || !bvcc_contact_name_ok(name, strlen(name))) return BVCC_CONTACT_BAD_NAME;
    if (is_zero(address)) return BVCC_CONTACT_BAD_ADDRESS;
    const bvcc_contact *same = bvcc_contacts_find(list, count, address);
    const int named = bvcc_contacts_find_name(list, count, name);
    if (named >= 0 && &list[named] != same) return BVCC_CONTACT_NAME_TAKEN;
    if (same) return BVCC_CONTACT_RENAMED;
    if (count >= BVCC_CONTACTS_MAX) return BVCC_CONTACT_FULL;
    return BVCC_CONTACT_ADDED;
}

bvcc_contact_result bvcc_contacts_put(bvcc_contact *list, unsigned *count, const uint8_t address[20],
                                      const char *name) {
    const bvcc_contact_result r = bvcc_contacts_check(list, *count, address, name);
    if (r < 0) return r;
    bvcc_contact *slot = (bvcc_contact *)bvcc_contacts_find(list, *count, address);
    if (!slot) {
        slot = &list[*count];
        memcpy(slot->address, address, 20);
        (*count)++;
    }
    memset(slot->name, 0, sizeof(slot->name));
    memcpy(slot->name, name, strlen(name));
    return r;
}

int bvcc_contacts_remove(bvcc_contact *list, unsigned *count, unsigned index) {
    if (index >= *count) return 0;
    for (unsigned i = index; i + 1 < *count; i++) list[i] = list[i + 1];
    (*count)--;
    memset(&list[*count], 0, sizeof(list[*count]));
    return 1;
}

size_t bvcc_contacts_encode(const bvcc_contact *list, unsigned count, uint8_t *out, size_t cap) {
    if (count > BVCC_CONTACTS_MAX || cap < 2) return 0;
    size_t n = 0;
    out[n++] = BVCC_CONTACTS_VERSION;
    out[n++] = (uint8_t)count;
    for (unsigned i = 0; i < count; i++) {
        const size_t len = strlen(list[i].name);
        if (!bvcc_contact_name_ok(list[i].name, len) || n + 21 + len > cap) return 0;
        memcpy(out + n, list[i].address, 20);
        out[n + 20] = (uint8_t)len;
        memcpy(out + n + 21, list[i].name, len);
        n += 21 + len;
    }
    return n;
}

int bvcc_contacts_decode(const uint8_t *in, size_t len, bvcc_contact list[BVCC_CONTACTS_MAX], unsigned *count) {
    *count = 0;
    memset(list, 0, BVCC_CONTACTS_MAX * sizeof(bvcc_contact));
    if (!in || len < 2 || in[0] != BVCC_CONTACTS_VERSION || in[1] > BVCC_CONTACTS_MAX) return 0;
    const unsigned total = in[1];
    size_t at = 2;
    unsigned n = 0;
    for (unsigned i = 0; i < total; i++) {
        if (at + 21 > len) goto bad;
        const size_t name_len = in[at + 20];
        if (at + 21 + name_len > len || !bvcc_contact_name_ok((const char *)in + at + 21, name_len)) goto bad;
        char name[BVCC_CONTACT_NAME_MAX + 1] = {0};
        memcpy(name, in + at + 21, name_len);
        if (bvcc_contacts_check(list, n, in + at, name) != BVCC_CONTACT_ADDED) goto bad;
        memcpy(list[n].address, in + at, 20);
        memcpy(list[n].name, name, name_len);
        n++;
        at += 21 + name_len;
    }
    if (at != len) goto bad;
    *count = n;
    return 1;
bad:
    memset(list, 0, BVCC_CONTACTS_MAX * sizeof(bvcc_contact));
    return 0;
}
