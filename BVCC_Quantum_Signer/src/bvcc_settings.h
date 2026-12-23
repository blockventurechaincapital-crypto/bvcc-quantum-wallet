#pragma once
// User settings outside the vault (NVS namespace "bvcc_cfg"). There are two, both off unless
// the user turns them on: blind signing of calls the device cannot decode, and blind signing of
// EIP-712 typed data it cannot decode. Erasing the account erases the whole NVS partition, so
// they return to off.
namespace bvcc_settings {
bool blindSigning();                  // false if unset or unreadable
bool setBlindSigning(bool enabled);    // true when stored and read back
bool blindTypedData();                // false if unset or unreadable
bool setBlindTypedData(bool enabled);  // true when stored and read back
}
