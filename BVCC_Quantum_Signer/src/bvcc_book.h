#pragma once
// The device's contacts (bvcc_contacts.h), kept in NVS (namespace "bvcc_book", key "book_v1") and
// encrypted with AES-256-GCM under a key derived from the unlocked ML-DSA private key:
// SHA-256("BVCC-QW-CONTACTS-v1" || private key). Only an unlocked device can read or change them,
// and a record from another key or edited in flash does not decrypt. ERASE (and the fifth wrong PIN)
// erases the whole NVS partition, contacts included.
// Record: "BVCC-BOOK-v1" | nonce 12 | AES-256-GCM(serialized list) with its 16-byte tag
// (additional data: the label). No contacts: no record.
// Only the application loop may call these functions.
#include <stddef.h>
#include <stdint.h>
#include "bvcc_contacts.h"
namespace bvcc_book {
enum Result { OK, EMPTY, INVALID, ERROR_STATE };
// OK: `count` contacts in `list`. EMPTY: none saved. INVALID: a record that does not decrypt or
// parse (then `count` is 0). ERROR_STATE: NVS could not be read.
Result load(const uint8_t *secretKey, size_t secretKeyLen, bvcc_contact list[BVCC_CONTACTS_MAX], unsigned &count);
// Encrypts and writes the list (or deletes the record when `count` is 0), then reads it back.
bool save(const uint8_t *secretKey, size_t secretKeyLen, const bvcc_contact *list, unsigned count);
}
