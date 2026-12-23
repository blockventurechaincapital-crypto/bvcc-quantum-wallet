# BVCC Quantum Wallet console (1.4.0)

A local USB console for the BVCC Quantum Wallet device with firmware 1.4.x. It reads the device's public key, sends signing requests and verifies every signature in the browser with FIPS 204 ML-DSA-65. It never contacts a network: its Content Security Policy sets `connect-src 'none'`. For day-to-day use the BVCC Wallet dashboard does the same over Web Serial and adds the network; this console is the minimal, offline tool for testing the device.

It provides three flows:

- **Sign a message (dApp sign-in):** a `personal_sign` request (`MSG`) for the device's wallet on Arbitrum Sepolia.
- **Create wallet:** the binding signature that creates the device's ERC-4337 account, from a deployment file.
- **Sign UserOperation:** one UserOperation for that account, from a request file: a batch of up to four native sends, ERC-20 transfers or approvals, Uniswap swaps, Uniswap liquidity position calls and Aave V3 calls, with the protocol fee shown.

`public/eth.js` is the reference encoder: request layouts, review screens, digests and the token table. `public/router.js` bounds a Universal Router call (what can leave the wallet and what has to reach it), `public/positions.js` reads Uniswap v4 and v3 position calls (what goes in and comes out, the range and its prices), `public/aave.js` reads Aave V3 calls (supply, withdraw, borrow, repay, collateral, E-Mode, the borrowing allowance) and `public/tokens.js` holds the listed token names; the firmware mirrors all four. `public/update.js` reads a signed firmware file (board, version, SHA-256, signing keys) and builds the UPDATE FIRMWARE screen the device will show for it, as the firmware's `src/bvcc_update.c` does. The contract tools (`../BVCC_Quantum_Wallet_Account/tools/bvcc-eth.mjs`) re-export it, and the firmware's host-test vectors are generated from it, so the device's screens are checked against it character for character.

## Run locally

Node.js 20.19 or newer and desktop Chrome or Edge. In this directory:

```bash
npm ci --ignore-scripts
npm audit signatures
npm test
npm start
```

Open http://127.0.0.1:4175/ (the server answers only on that host name). Close Arduino Serial Monitor first, then choose the device in the browser's port picker: the CH340 of the 2.8-inch board, or the ESP32-S3's own USB port (vendor 0x303A). The link uses 115200 baud, 8N1, no flow control.

The console recognises older firmware in a read-only diagnostic mode; signing requires firmware 1.4.x (a patch release keeps the protocol). It works with any device: it reads the public key and shows its SHA-256 fingerprint, which you compare with **SETTINGS → INFO** on the device. PIN entry, identity creation and recovery happen on the device's touchscreen only.

## On-chain flows (Anvil and Arbitrum Sepolia)

Before it sends anything, the console applies the device's own review rules (`public/eth.js`) and shows what the device will display. Approve on the device only if its screens match.

**Create wallet**

1. Load a deployment file written by `script/Deploy.s.sol` (for example `evidence/deployment-421614.json`).
2. The console computes the wallet address from the device key, the factory and the implementation. The device refuses a logic and factory pair it does not pin (`UNSUPPORTED_ACCOUNT`), derives the same address itself and shows it on its CREATE WALLET screen.
3. Select **Confirm on wallet** and hold APPROVE on the device.
4. The console verifies the reply and the binding signature, then offers `wallet-binding.json` for the `RegisterKey` and `CreateWallet` scripts.

**Sign UserOperation**

1. Load a request file written by `PrepareUserOp`.
2. The console shows the device's screens row for row: one screen per call (SEND, APPROVE or REVOKE, SWAP, a liquidity screen or an Aave screen) with amounts, recipients and the protocol fee, then a SUMMARY with network, wallet, account, maximum network fee, nonce, expiry and `userOpHash`. Warning rows appear in orange on both.
3. The console refuses a request the device would refuse, one that has expired and one that expires within a minute by the computer's clock. It warns about validity longer than an hour.
4. Select **Review on wallet**, compare each screen, tap NEXT, and hold APPROVE on the SUMMARY.
5. The console verifies the reply and the signature, then offers the signed file for `CheckRejections` and `SubmitUserOp`.

## USB protocol

Printable ASCII lines, LF or CRLF, lowercase hex. Each command carries a fresh 16-byte request ID (32 hex characters), and every reply to it begins with the same tag.

```text
BVCC/1 <id> INFO
BVCC/1 <id> PUBKEY
BVCC/1 <id> BIND  <factory: 40 hex> <implementation: 40 hex>
BVCC/1 <id> UOP   <BVCC-UOP-v1 request in hex>
BVCC/1 <id> MSG   <BVCC-MSG-v1 request in hex>
BVCC/1 <id> TYPED <BVCC-TYPED-v1 request in hex>
BVCC/1 <id> CONTACTS
BVCC/1 <id> CONTACT_ADD <address: 40 hex> <name: hex of its ASCII>
BVCC/1 <id> CONTACTS_ADD <count>[ <address: 40 hex><name: hex of its ASCII>]...
BVCC/1 <id> UPDATE_BEGIN <size>
BVCC/1 <id> UPDATE_DATA <offset> <base64 of 1 to 4096 bytes>
BVCC/1 <id> UPDATE_END <SHA-256 of the file: 64 hex>
BVCC/1 <id> UPDATE_ABORT
```

| Command | Reply after `BVCC/1 <id> ` |
| --- | --- |
| `INFO` | `INFO 1.4.8 ML-DSA-65 <state> DICE=100 BLIND=<0\|1> BLIND_TYPED=<0\|1> UPDATE=<0\|1\|TRIAL> SECURITY=<NONE\|REHEARSAL\|DEVELOPMENT\|RELEASE>` |
| `PUBKEY` | `PUBKEY <3904 hex characters>` |
| `BIND` | `PENDING`, optional `HOLD_REQUIRED`, then `BOUND <wallet> <publicKeyHash> <6618 hex>` |
| `UOP` | `PENDING`, optional `HOLD_REQUIRED`, then `SIGNED_UOP <sender> <userOpHash> <6618 hex>` |
| `MSG` | `PENDING`, optional `HOLD_REQUIRED`, then `SIGNED_MSG <wallet> <digest> <6618 hex>` |
| `TYPED` | `PENDING`, optional `HOLD_REQUIRED`, then `SIGNED_TYPED <wallet> <digest> <6618 hex>` |
| `CONTACTS` | `CONTACTS <count>` then, for each contact, ` <address: 40 hex><name: 2 to 40 hex>` (unlocked device only) |
| `CONTACT_ADD` | `PENDING`, optional `HOLD_REQUIRED`, then `CONTACT_SAVED <address: 40 hex>` after HOLD SAVE on the device |
| `CONTACTS_ADD` | `PENDING`, optional `HOLD_REQUIRED`, then `CONTACTS_SAVED <count>` after one HOLD SAVE on the last SAVE CONTACTS screen |
| `UPDATE_BEGIN` | `UPDATE_READY 0` (unlocked device with the ESP-IDF build only) |
| `UPDATE_DATA` | `UPDATE_OK <next offset>` |
| `UPDATE_END` | `PENDING`, optional `HOLD_REQUIRED`, then `UPDATE_INSTALLED <version>` after HOLD INSTALL and the PIN; the device restarts |
| `UPDATE_ABORT` | `UPDATE_ABORTED` |

A signing request can instead end with `REJECTED`, `TIMEOUT` (120 s) or `ERROR <code>`: `BUSY`, `LOCKED`, `NO_KEY`, `CRYPTO`, `COMMAND`, `REQUEST_FORMAT`, `UNSUPPORTED_CHAIN`, `UNSUPPORTED_ENTRY_POINT`, `UNSUPPORTED_ACCOUNT`, `UNSUPPORTED_CALL`, `UNSUPPORTED_GAS`, `UNSUPPORTED_NONCE`, `UNSUPPORTED_TYPED_DATA`, `BLIND_TYPED_DATA_OFF` or `INVALID_EXPIRY`; a contact with `CONTACT_SELF`, `CONTACT_NAME`, `CONTACT_NAME_TAKEN`, `CONTACTS_FULL` or `CONTACTS_STORAGE`; a firmware update with `UPDATE_UNSUPPORTED`, `UPDATE_SIZE`, `UPDATE_WRITE`, `UPDATE_HASH`, `UPDATE_SIGNATURE`, `UPDATE_PROGRAM`, `UPDATE_NOT_NEWER`, `UPDATE_NOT_STARTED`, `UPDATE_CANCELLED`, `UPDATE_INSTALL` or `UPDATE_INTERNAL`.

- BLIND SIGNING and BLIND TYPED DATA (`BLIND=1`, `BLIND_TYPED=1`) turn themselves off on the device after one signature that needed them, when it locks and at boot.
- A firmware update (1.4.0, `WalletSerial.updateFirmware`) is checked again by the device: the SHA-256, the image and its RSA-3072 signature by a key of the running firmware, the program and a newer version; then it shows UPDATE FIRMWARE and installs only after HOLD INSTALL and the PIN. The new version runs on trial (`UPDATE=TRIAL`) until the PIN opens the vault. `update.js` names the keys BVCC publishes (the test key and, since 1.4.5, the three release keys); a secured board (`SECURITY=DEVELOPMENT` or `RELEASE`; the ESP32-S3 since 1.4.4, the 2.8-inch board since 1.4.7) accepts only the release keys burned in its eFuses. Since 1.4.7 the open and the secure builds are different programs (`BVCC_Quantum_Signer_Open` and `BVCC_Quantum_Signer`), and a board takes only updates of its own. See `../BVCC_Quantum_Signer_IDF/README.md`.
- A contact's name appears on the device as `Contact: <name>` under that address on every review screen. The console reads the list once it has the public key, so its previews show the same rows.

- The console discards a reply whose wallet, key hash, sender, digest or `userOpHash` differs from what it computed.
- On-chain signatures cover a 32-byte digest the device rebuilds from the fields it displays (context `BVCC-QW-v1`); dApp signatures are ERC-7739 digests for the device's own wallet. They can never substitute for each other.
- A disconnect ends the console's request. A request still on the device's screen can be rejected there, or it expires.
- Untagged `INFO`, `PUBKEY` and `LOCK` lines remain for the Arduino Serial Monitor.

## Tests and dependencies

`npm test` (66 tests) covers framing and the request lifecycle with a simulated port, the firmware status lines, an ML-DSA-65 signature generated independently with OpenSSL, the binding and UserOperation previews against signatures from the physical device, typed-data requests (including `PermitBatch`), refusals with the device's status names, the token table, and liquidity positions: the tick-to-price math at its ends, the price formats, and the screens and refusals for calls captured from app.uniswap.org (`test/fixtures/positions-uniswap.json`); and Aave: the requests app.aave.com sent to a BVCC wallet, 145 real Arbitrum One calls of the Pool and the gateway (`test/fixtures/aave-arbitrum.json`, each sender replaced), the compact form, the borrowing allowance and the refusals (another address, another pool, the stable rate, unused bits, unknown reserves); and contacts: the name rule, the `Contact:` row under a saved address, the SAVE CONTACT screen, the warning for an address that only looks like a contact, the row tones (what reaches this wallet, and a message's own words never coloured), SAVE CONTACTS, and the `CONTACTS`, `CONTACT_ADD` and `CONTACTS_ADD` exchanges with their refusals; and firmware updates: reading a signed file and refusing what is not one, versions, the UPDATE FIRMWARE rows, base64, the `UPDATE` field of INFO, and the whole `UPDATE_*` exchange, including refusals and an aborted transfer.

The verifier uses [@noble/post-quantum 0.7.1](https://github.com/paulmillr/noble-post-quantum/releases/tag/0.7.1); Keccak-256 comes from @noble/hashes 2.4.0. The lockfile pins the registry tarballs and their SHA-512 integrity values.
