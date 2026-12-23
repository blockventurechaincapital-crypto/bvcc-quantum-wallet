#pragma once
// BVCC Quantum Wallet: the device's address book (contacts).
// A contact is an address the user saved on the device with a name, after checking it on the
// device's screen and holding SAVE. Review screens then show "Contact: <name>" under that
// address (bvcc_eth.c add_address, eth.js addressRows). The computer can propose a contact
// (USB CONTACT_ADD) but only the device's HOLD SAVE stores it, and only the device deletes one.
// Plain C99 without Arduino dependencies: BVCC_Quantum_Signer_HostTests runs it on a PC.
// The firmware keeps the list encrypted in NVS (bvcc_book.cpp).
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BVCC_CONTACTS_MAX 32u
#define BVCC_CONTACT_NAME_MAX 20u
/* Serialized list: version u8 (1) | count u8 | count x (address 20 | nameLength u8 | name). */
#define BVCC_CONTACTS_VERSION 1u
#define BVCC_CONTACTS_BLOB_MAX (2u + BVCC_CONTACTS_MAX * (21u + BVCC_CONTACT_NAME_MAX))

typedef struct {
    uint8_t address[20];
    char name[BVCC_CONTACT_NAME_MAX + 1];
} bvcc_contact;

/* 1 if `name` (`len` bytes, no terminator needed) is a valid contact name: 1 to 20 characters
 * of A-Z a-z 0-9, space and . - _ ' & # + ( ) /, without a leading, trailing or double space.
 * No ':' so a name never reads as a screen label. */
int bvcc_contact_name_ok(const char *name, size_t len);

/* The contact for `address`, or NULL. */
const bvcc_contact *bvcc_contacts_find(const bvcc_contact *list, unsigned count, const uint8_t address[20]);

/* Index of the contact named `name` (ASCII case-insensitive), or -1. */
int bvcc_contacts_find_name(const bvcc_contact *list, unsigned count, const char *name);

typedef enum {
    BVCC_CONTACT_ADDED = 0,
    BVCC_CONTACT_RENAMED = 1,    /* the address was already saved: its name was replaced */
    BVCC_CONTACT_FULL = -1,      /* BVCC_CONTACTS_MAX contacts already */
    BVCC_CONTACT_NAME_TAKEN = -2, /* another address has this name */
    BVCC_CONTACT_BAD_NAME = -3,
    BVCC_CONTACT_BAD_ADDRESS = -4 /* the zero address */
} bvcc_contact_result;

/* What saving (`address`, `name`) would do, without changing the list. */
bvcc_contact_result bvcc_contacts_check(const bvcc_contact *list, unsigned count, const uint8_t address[20],
                                        const char *name);

/* Saves (`address`, `name`): a new contact goes last; a saved address keeps its place and gets
 * the new name. Returns the bvcc_contacts_check result; the list changes only when it is >= 0. */
bvcc_contact_result bvcc_contacts_put(bvcc_contact *list, unsigned *count, const uint8_t address[20],
                                      const char *name);

/* Removes contact `index`, keeping the order of the others. Returns 1, or 0 if out of range. */
int bvcc_contacts_remove(bvcc_contact *list, unsigned *count, unsigned index);

/* Serializes the list. Returns the number of bytes, or 0 if it does not fit `cap` or is invalid. */
size_t bvcc_contacts_encode(const bvcc_contact *list, unsigned count, uint8_t *out, size_t cap);

/* Parses a serialized list: exact length, version 1, valid names, no zero address and no
 * repeated address or name. Returns 1 and fills `list` and `count`, or 0 (then `count` is 0). */
int bvcc_contacts_decode(const uint8_t *in, size_t len, bvcc_contact list[BVCC_CONTACTS_MAX], unsigned *count);

#ifdef __cplusplus
}
#endif
