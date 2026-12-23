#pragma once
// Firmware updates over USB (firmware 1.4.0), on ESP-IDF's OTA functions.
//
// Only the ESP-IDF build (BVCC_Quantum_Signer_IDF) can install updates: it is configured to accept an
// image only if it carries an RSA-3072 signature (Secure Boot V2 format) by a key that also signed the
// running firmware, and to boot a new version once on trial. The Arduino IDE build cannot check
// signatures, so in it every function here reports "unsupported" and nothing is ever installed.
#include <stddef.h>
#include <stdint.h>

#include "bvcc_update.h"

namespace bvcc_ota {
enum Result {
  OK,
  UNSUPPORTED,   // the Arduino IDE build, or a running image without a signature
  BAD_SIZE,      // not whole sectors, too small or too large, or data at the wrong offset
  WRITE,         // the flash write failed
  HASH,          // the bytes received are not the ones the computer said it sent
  SIGNATURE,     // not a valid image for this board, or not signed by a key this firmware trusts
  PROJECT,       // a valid, signed image of another program
  OLDER,         // the same version or an older one
  NO_TRANSFER,   // no update in progress
  INTERNAL,
};

bool supported();          // this build checks signatures and the running image is signed
// The chip's protection: "NONE" (no eFuses burned), "REHEARSAL" (secure boot and flash encryption on
// virtual eFuses: no protection, for testing), "DEVELOPMENT" (secure boot, flash encryption in development
// mode: still re-flashable over USB with signed images) or "RELEASE".
const char *security();
bool onTrial();            // this version was just installed and is not confirmed yet
void confirm();            // keep it: the bootloader will not go back
[[noreturn]] void rollback();  // give it up now: restart into the previous version
// An update that did not start and was undone, reported once: true and its version the first time.
bool takeRollbackNotice(char version[32]);

Result begin(uint32_t size);
Result write(uint32_t offset, const uint8_t *data, size_t len, uint32_t &next);
// Checks the whole image: its SHA-256, ESP-IDF's image and signature checks, program and version.
Result finish(const uint8_t sha256[32], bvcc_update_review &review);
void abort();              // drops the transfer or the checked image (the running firmware is untouched)
bool active();             // a transfer is open
uint32_t received();
uint32_t total();
bool install();            // the checked image boots next, on trial

// Going back (1.4.7): the version this one replaced is still in the other half of the flash until the next
// update. True and its version if it can boot here: this program, older, signed by a key the board trusts,
// and not one that already failed to start. goBack() makes it boot next, on trial like an update.
bool previous(char version[32]);
bool goBack();

// Sealing (1.4.7), for ever: a board in DEVELOPMENT mode goes to RELEASE and its ROM download mode is turned
// off, so it can only be updated by its own firmware. True once both are burned and read back.
bool sealable();
bool sealed();
bool seal();
}
