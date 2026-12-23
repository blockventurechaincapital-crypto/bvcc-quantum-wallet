/* Reads "<BVCC-UOP-v1 request hex> <public key hash hex> <blind 0|1> <contacts: stored list hex, or ->" lines
 * and prints, per line, the
 * review status and every screen bvcc_eth.c draws: compare.sh compares them with eth.js. Each request
 * is copied into a buffer of its exact size, so AddressSanitizer reports any read past its end. */
#include "bvcc_eth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned nibble(int c) { return c <= '9' ? (unsigned)(c - '0') : (unsigned)(c - 'a' + 10); }
static void from_hex(const char *s, size_t n, uint8_t *out) {
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t)(nibble(s[2 * i]) << 4 | nibble(s[2 * i + 1]));
}

int main(void) {
    static char line[40000];
    static bvcc_uop_review review;
    static bvcc_contact contacts[BVCC_CONTACTS_MAX];
    static uint8_t blob[BVCC_CONTACTS_BLOB_MAX];
    while (fgets(line, sizeof line, stdin)) {
        char *request = strtok(line, " \n"), *key = strtok(NULL, " \n"), *blind = strtok(NULL, " \n"),
             *book = strtok(NULL, " \n");
        if (!request || !key || !blind || !book || strlen(key) != 64) return 1;
        unsigned contact_count = 0;
        if (strcmp(book, "-") != 0) {
            const size_t len = strlen(book) / 2;
            if (len > sizeof(blob)) return 1;
            from_hex(book, len, blob);
            if (!bvcc_contacts_decode(blob, len, contacts, &contact_count)) return 1;
        }
        bvcc_eth_set_contacts(contact_count ? contacts : NULL, contact_count);
        const size_t n = strlen(request) / 2;
        uint8_t hash[32], *bytes = malloc(n ? n : 1);
        if (!bytes) return 1;
        from_hex(request, n, bytes);
        from_hex(key, 32, hash);
        const int status = (int)bvcc_eth_review_uop(bytes, n, hash, blind[0] == '1', &review);
        printf("%d", status);
        for (unsigned i = 0, total = status == 0 ? 1u : 0u; i < total; i++) {
            char title[24];
            bvcc_row rows[BVCC_SCREEN_ROWS];
            unsigned count = 0;
            total = bvcc_eth_screen(&review, i, title, rows, &count);
            if (!total) {
                printf("|no screen");
                break;
            }
            printf("|%s", title);
            for (unsigned j = 0; j < count; j++) {
                printf("~%s%c%s", rows[j].warn ? "!" : " ", rows[j].tone < 4 ? " cst"[rows[j].tone] : '?', rows[j].text);
                for (unsigned k = 0; k < 2; k++) if (rows[j].icons[k]) printf(" @%s", bvcc_eth_icon_name(rows[j].icons[k]));
            }
        }
        printf("\n");
        free(bytes);
    }
    return 0;
}
