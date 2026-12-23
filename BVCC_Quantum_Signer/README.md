# BVCC Quantum Signer — firmware 1.4.8

Arduino firmware for the BVCC Quantum Wallet. It creates and stores an ML-DSA-65 key, shows every request on its screen and signs only after HOLD APPROVE. One source tree builds for two boards; the build picks the board from the chip it is compiled for (`src/bvcc_board.h`):

| Board | Chip | Display and touch | USB | Built with |
| --- | --- | --- | --- | --- |
| **ESP32-2432S028** (2.8 inch) | ESP32-WROOM, 4 MB flash | 240 × 320 ST7789 over SPI, XPT2046 resistive touch | CH340 USB-serial bridge | Tools → Board: **ESP32 Dev Module** |
| **ESP32-S3 3.5 inch** (JC3248W535 design) | ESP32-S3, 16 MB flash, 8 MB PSRAM | 320 × 480 AXS15231B over QSPI, capacitive touch on I2C | the chip's own USB, TinyUSB CDC | Tools → Board: **ESP32S3 Dev Module** |

The BVCC logo (start screen, header, lock screen) comes from `src/bvcc_brand.h`: smooth 4-bit masks made from the original logo at the exact size each board draws it (`../BVCC_Brand`). Both lock screens bounce the logo in gold over columns of the BVCC wallet falling in dark grey; the 2.8-inch board, without memory for a whole frame, redraws only the cells that change and composes the logo with the rain under it.

Both boards write with DejaVu Sans Mono Bold with smooth edges: the S3 in its frame (`src/bvcc_s3_fonts.h`), the 2.8-inch board in the classic 6 × 8 cells (`src/bvcc_cyd_fonts.h`, `src/bvcc_cyd_display.cpp`). Its panel cannot be read back, so the display remembers the solid rectangles it has drawn (header, cards, buttons) and smooths each letter against the colour under it.

The screens are laid out once, for 320 × 240. The 2.8-inch board draws them directly. The S3 draws every element natively at 480 × 320 (`src/bvcc_s3_display.cpp`): anti-aliased text from a font generated from DejaVu Sans Mono Bold (`src/bvcc_s3_fonts.h`, `../BVCC_Fonts`), anti-aliased buttons and filtered logos, in a PSRAM frame buffer sent whole to the panel, and only once a screen is finished. Touch positions map back to the same layout, so both boards have the same buttons in the same places. The same 24 words give the same key and the same wallet on either board.

## Build

Step-by-step installation, from Arduino IDE to the first start: [Install the firmware](../README.md#install-the-firmware). In short, Arduino IDE 2 (or `arduino-cli`) with:

- **Core:** esp32 by Espressif 4.0.0.
- **Libraries:** Adafruit GFX Library 2.0.0 (with Adafruit BusIO), Adafruit ST7735 and ST7789 Library 1.12.0, XPT2046_Touchscreen 1.4 (Paul Stoffregen). The S3 build uses the first two; the touch library is only needed by the 2.8-inch board.
- **2.8-inch board:** ESP32 Dev Module, CPU 240 MHz, flash 4 MB, DIO at 40 MHz, PSRAM disabled, partition scheme **Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)**.
- **ESP32-S3 board:** ESP32S3 Dev Module, CPU 240 MHz, flash **16MB (128Mb)**, **QIO 80MHz**, PSRAM **OPI PSRAM**, partition scheme **Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)**, USB Mode **USB-OTG (TinyUSB)**, USB CDC On Boot **Enabled**, Upload Mode **UART0 / Hardware CDC**. The firmware refuses to build with another USB mode: in the chip's Hardware CDC mode, the serial-port signals a browser toggles when it opens the port reset the chip.
- **Erase All Flash Before Sketch Upload: Disabled** when you update a board that already holds a wallet: the encrypted vault lives in NVS and survives the upload.

**Set the path in `build_opt.h` before the first build.** Arduino copies only some file types into its build folder, and the vendored ML-DSA library needs its configuration header and `zetas.inc` from this folder. `build_opt.h` therefore adds two include paths, and they must be absolute. Replace `C:/path/to/bvcc-quantum-wallet` in both lines with the folder that holds this repository, with forward slashes (for example `C:/Users/you/bvcc-quantum-wallet/BVCC_Quantum_Signer/src/mldsa`). The file holds compiler flags only, with no comments.

```bash
# 2.8-inch board
arduino-cli compile --fqbn "esp32:esp32:esp32:PSRAM=disabled,PartitionScheme=default,CPUFreq=240,FlashMode=dio,FlashFreq=40,FlashSize=4M" BVCC_Quantum_Signer
# ESP32-S3 3.5-inch board
arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,FlashMode=qio,USBMode=default,CDCOnBoot=cdc,UploadMode=default,PartitionScheme=default,CPUFreq=240" BVCC_Quantum_Signer
```

Firmware 1.4.0 uses about 757 KB (57 %) of the app partition on the 2.8-inch board and 910 KB (69 %) on the S3 with the Arduino IDE. The ESP-IDF build of the same code ([`../BVCC_Quantum_Signer_IDF`](../BVCC_Quantum_Signer_IDF)) is smaller and reproducible, and it is the only one that installs signed updates (see [Firmware updates](#firmware-updates)).

**Uploading to the S3.** The firmware ignores the USB serial-port signals, so a computer cannot reset the S3 or put it in download mode by itself, not even the uploader. Before each upload, hold **BOOT**, press and release **RESET**, release BOOT, and upload to the port that appears; press RESET when it finishes. In use, the S3 shows up as a different serial port (USB vendor 0x303A).

At boot the serial monitor (115200 baud) prints `RNG_STARTUP_OK`, `BIP39_SELFTEST_OK`, `VAULT_SELFTEST_OK` and `ETH_SELFTEST_OK`; any failed self-test locks the device.

`-DBVCC_AUDIT_MODE=1` builds an audit firmware: after showing the 24 words it offers HOLD DISCARD, which deletes the new identity and reveals its inputs over USB so `../BVCC_Quantum_Wallet_Account/tools/verify-audit.mjs` can recompute the seed. Never use an audit build for a real wallet.

## Using the device

1. **Create the identity.** Roll one six-sided die 100 times and enter each result (about 258 bits on their own), then move a finger on the screen for 15 seconds. Both are mixed by SHA-256 with the ESP32 hardware RNG; the touch step is credited with no entropy until it is measured (`../BVCC_Touch_Entropy`). Before the first roll the device shows a commitment to its hardware randomness.
2. **Write down the 24 words** (BIP-39 English). They are the only backup: the same words give the same key and the same wallet on any board.
3. **Choose an 8-digit PIN.** The 32-byte seed is stored encrypted with AES-GCM under a key derived from the PIN with PBKDF2-HMAC-SHA256 (100,000 rounds, about 14 s to unlock). **The fifth wrong PIN erases the vault.**
4. **Menu (READY):**
   - **ADDRESS:** the device's wallet as a QR code and in EIP-55 form. It is the same on every chain.
   - **SETTINGS → INFO:** firmware, key fingerprint, wallet, networks, blind-signing state.
   - **SETTINGS → SECURITY:** **WORDS** (after the PIN again), **ERASE** (erases the whole NVS partition), **BLIND SIGNING** and **BLIND TYPED DATA**.
   - **SETTINGS → CONTACTS:** the saved contacts, five per page. A touch opens one: its name and full address, and **HOLD DELETE**.
   - **Firmware updates** (ESP-IDF build, since 1.4.0) come from the computer: see [Firmware updates](#firmware-updates).
   - **HOLD LOCK.** The device also locks itself after 5 minutes without a touch or a request.

## What the device signs

Requests arrive over USB serial as `BVCC/1 <request id> <command>` lines (115200 baud, 8N1), from the BVCC Wallet dashboard or the local console in `../BVCC_Quantum_Wallet_Web`.

| Command | Shows | Signs | Reply |
| --- | --- | --- | --- |
| `INFO`, `PUBKEY` | — | — | firmware, state, blind setting; the 1,952-byte public key |
| `BIND` | CREATE WALLET: wallet, factory, account version and fee, key fingerprint | the wallet binding | `BOUND` |
| `UOP` | one screen per call (SEND, APPROVE/REVOKE, Permit2 APPROVE, SWAP, NEW POSITION, ADD LIQUIDITY, REMOVE LIQUIDITY, COLLECT FEES, CLOSE POSITION, or BLIND CALL), then SUMMARY: network, wallet, account, maximum network fee, nonce, expiry, `userOpHash` | the UserOperation digest | `SIGNED_UOP` |
| `MSG` | MESSAGE or SIGN-IN (Sign-In with Ethereum: website, account and chain checks), the EIP-191 hash | ERC-7739 PersonalSign for the device's own wallet | `SIGNED_MSG` |
| `TYPED` | PERMIT2 (`PermitSingle`, or `PermitBatch` for up to 2 tokens) or TOKEN PERMIT (EIP-2612): spender, then token, amount, expiry and nonce of each token | ERC-7739 TypedDataSign for the device's own wallet | `SIGNED_TYPED` |

Every request can also end in `REJECTED`, `TIMEOUT` (120 s) or `ERROR <code>`. Every address appears in full, every hash in full on two lines, and APPROVE (held for 300 ms) appears only on the last screen.

The device never takes its wallet address from the computer: it derives it from its own key and the factory. It rebuilds each digest from the fields it shows, and refuses what it cannot show:

- **Chains:** Ethereum (1), Arbitrum One (42161), Base (8453), BNB Chain (56), Polygon (137), Arbitrum Sepolia (421614) and Anvil (31337) only.
- **Contracts:** the account logic and factory must be the pinned BVCC Quantum Wallet 1.0 pair (on Anvil also the Foundry test pair, never in a binding); EntryPoint v0.9 only.
- **Calls:** batches of 1 to 4 calls and up to 8,192 bytes of callData:
  - native sends, ERC-20 `transfer` and `approve`, and Permit2 `approve` (token, spender, limit and expiry);
  - Uniswap SwapRouter02 `exactInputSingle` between known tokens;
  - Uniswap Universal Router 2.1.2 `execute`, as app.uniswap.org sends it: V2, V3 and V4 routes, exact input or output, ETH in or out, a Permit2 permit inside and an app fee of up to 3 %. The device does not follow the route; it states what the router guarantees: **the most that leaves the wallet and the least that has to reach it**, or the swap reverts. It refuses a call that pays any other address, leaves tokens in the router or sells more than one token. See `src/bvcc_router.c`.

  - Uniswap liquidity positions, as app.uniswap.org and the dashboard send them: the v4 `PositionManager` (`modifyLiquidities`, and `multicall` with a pool initialization and a Permit2 permit) and the v3 `NonfungiblePositionManager` (`mint`, `increaseLiquidity`, `decreaseLiquidity`, `collect`, `burn`, with `refundETH`, `unwrapWETH9` and `sweepToken`). The device shows the position number, the pool with its fee and hooks, the price range computed from the ticks, **the most each token can cost** when liquidity goes in, **the least of each token that reaches the wallet** when it comes out, and where the position NFT and the tokens go. It refuses a call that mints the NFT to, or pays, any address other than the wallet, sends ETH where nothing can use it, or carries actions in an order the web apps do not send. A v4 pool with hooks is shown with an orange warning, because a hook is a contract the device has not reviewed. A v3 call on an existing position does not name its tokens; the device then shows the amounts in raw units under an orange note. See `src/bvcc_positions.c`.
  - Aave V3, as app.aave.com sends it: the Pool (`supply`, `supplyWithPermit`, `withdraw`, `borrow`, `repay`, `repayWithPermit`, `repayWithATokens`, `setUserUseReserveAsCollateral`, `setUserEMode`, and on Arbitrum One their compact L2Pool forms, which name the token by its reserve number), the native coin's `WrappedTokenGateway` (`depositETH`, `withdrawETH`, `borrowETH`, `repayETH`) and the allowance `borrowETH` needs (`approveDelegation` on the wrapped coin's variable debt token). The device shows the token and the amount, or all of it for a full withdrawal or repayment. It refuses a call that acts for, or pays, any address other than the wallet, uses another pool or the stable rate, sets bits a compact call does not use, or has a byte more or less than the standard encoding. An allowance to borrow in the wallet's name names the borrower if it is Aave's gateway and is shown in orange otherwise. See `src/bvcc_aave.c`.

  Amounts and the protocol fee are computed as the contract computes them.
- **Typed data:** Permit2 `PermitSingle` and `PermitBatch` (up to 2 tokens, what Uniswap asks for to create a position), and EIP-2612 `Permit`; any other EIP-712 data only blind, with BLIND TYPED DATA on.

**Blind signing** (SETTINGS → SECURITY, off by default) lets a UserOperation carry other calls: the device then shows a BLIND CALL screen with the contract, function selector, value and data hash, under an orange warning. Turning it on needs HOLD ENABLE; turning it off is one tap. Since firmware 1.3.3 it also **turns itself off** after one signature that needed it, when the device locks (HOLD LOCK, auto-lock, USB `LOCK`) and at boot, and so does BLIND TYPED DATA: each one is on for one blind signature at most. While either is on, every screen shows an orange **BLIND** tag in the header.

**Blind typed data** (SETTINGS → SECURITY, off by default, since firmware 1.3.2) is the same for EIP-712 data the device does not decode: a TYPED request of kind 4 carries the dApp's domain fields, the type string and the struct hash of the message. The device computes the domain separator from the fields it shows (app name, version, contract, network, salt), so those are the ones it signs for, checks the type string as an ERC-7739 account reads it, and shows a BLIND TYPED DATA screen with the app, contract, network, type and data hash under an orange warning, then signs the ERC-7739 TypedDataSign digest. A domain for another network than the request's is shown in orange. With the setting off it answers `ERROR BLIND_TYPED_DATA_OFF`.

**Contacts** (since firmware 1.3.3): addresses the user saved on the device with a name of up to 20 characters (letters without accents, digits, spaces and `. - _ ' & # + ( ) /`, no `:`). Every address row of every review is followed by `Contact: <name>` when the address is one of them, and by an orange `NOT <name>: only looks like it` when it is not but starts and ends like one (the same first and last four hex digits, what a wallet shows of an address): the address-poisoning trick. The computer may read the list (`CONTACTS`) and propose one contact (`CONTACT_ADD`) or several (`CONTACTS_ADD`, since 1.3.4); the device then shows SAVE CONTACT, or SAVE CONTACTS with three a screen, with each name and full address, and stores them only after one **HOLD SAVE**. A saved address keeps its place and gets the new name (the screen shows the name it replaces). Only the device deletes a contact. It refuses its own wallet, a name another address has (in any case), the zero address and a 33rd contact. The list (32 at most) is kept in NVS (`bvcc_book/book_v1`), encrypted with AES-256-GCM under a key derived from the unlocked ML-DSA private key, so it is readable only by an unlocked device with that key, and ERASE removes it with everything else.

**Colours of the review rows** (since firmware 1.3.4): the label, up to the first `: `, grey and the value white; a contact's name light blue; what reaches this wallet (`Recipient: this wallet`, `Position NFT to: this wallet`, `For: this wallet` on an Aave deposit) green; warnings orange. The colour comes from the code that builds each row (`bvcc_row.tone`), never from text in a request, so a dApp cannot make its own words green; the text of a message is drawn all white.

## Firmware updates

Since firmware 1.4.0, the ESP-IDF build installs new versions sent over USB, from the dashboard (the board's card, on the wallet page) or any program that speaks its protocol. Every step is checked on the board, and nothing changes until the user approves:

| Command | Reply |
| --- | --- |
| `UPDATE_BEGIN <size>` | `UPDATE_READY 0`; the board, unlocked (READY), shows RECEIVING FIRMWARE with a CANCEL button |
| `UPDATE_DATA <offset> <base64>` | `UPDATE_OK <next offset>`: 1 to 4096 bytes a line, in order, written to the other app partition |
| `UPDATE_END <SHA-256 of the file>` | `PENDING`, then the review; `UPDATE_INSTALLED <version>` and a restart, or `REJECTED`, `TIMEOUT`, `ERROR UPDATE_*` |
| `UPDATE_ABORT` | `UPDATE_ABORTED` |

At `UPDATE_END` the board checks the SHA-256 of what arrived, lets ESP-IDF check the image and its **RSA-3072 signature by a key that also signed the running firmware**, and checks that it is this program and a newer version. It then shows UPDATE FIRMWARE: the new and the running version, the size, the file's SHA-256 (to compare with the computer and the release), and the signing key with its name (the test key in orange). **HOLD INSTALL**, then the **PIN**, install it; the board restarts with the new version **on trial**, kept once the PIN opens the vault. If it does not get there (a crash, a failed self-test, a vault it cannot read), the bootloader starts the previous version, which says so once on its PIN screen. INFO reports `UPDATE=1` (installs updates), `UPDATE=TRIAL` (a version on trial) or `UPDATE=0` (the Arduino IDE build, which cannot check signatures and refuses every update with `ERROR UPDATE_UNSUPPORTED`).

Since firmware 1.4.4, INFO also reports how the board is protected, and SETTINGS → INFO shows it as **Protection**: `SECURITY=NONE` (no secure boot, no flash encryption), `DEVELOPMENT` or `RELEASE` (the secure installation, in Espressif's development or release mode) or `REHEARSAL` (the same build with virtual eFuses, for tests). A secured board trusts the keys whose digests are burned in its eFuses: BVCC's three release keys (`BVCC KEY 1 (main)`, `BVCC KEY 2 (reserve)`, `BVCC KEY 3 (reserve)`, since 1.4.5).

**Going back** (since 1.4.7): the version an update replaced stays in the other half of the flash until the next update. SETTINGS → FIRMWARE shows it, and **GO BACK** (hold, then the PIN) boots it, on trial like any update, without a computer. It is offered only if that version is older, complete, signed by a key the board trusts and has not already failed to start. The wallet, the PIN and the contacts stay.

**Sealing** (since 1.4.7): on a board with the secure installation, SETTINGS → FIRMWARE → **SEAL BOARD** (HOLD SEAL, then the PIN) turns off the ROM's USB download mode and moves flash encryption to release mode, in the eFuses, **for ever**. From then on the only way to change its firmware is a signed update the user approves on the board. It is offered only once the board has a previous version to go back to, so after it has updated itself at least once. A version that broke updates could not be repaired over USB on a sealed board: GO BACK, and the wallet's 24 words on another board, are what remains.

How to build and sign an update, and what signed updates do and do not protect against: [`../BVCC_Quantum_Signer_IDF`](../BVCC_Quantum_Signer_IDF/README.md#signed-updates).

Token names come only from the firmware's tables, keyed by chain and contract address, never from text in a request. The 27 pinned by hand have a logo (22 × 22 px); `src/bvcc_tokens.h` adds 1,277 more, 221 of them with one of 89 more logos (LINK, UNI, AAVE, SHIB, ONDO, PYUSD…, `../BVCC_Logos`), from CoinGecko's 1,000 largest coins, the main wrapped ones and PureFi's UFI, with the name and decimals each contract returns (`../BVCC_Quantum_Wallet_Account/tools/gen-token-list.mjs`). A name says which contract it is, not that the token is worth anything. When two contracts in use on a chain share a name, the start of the address is added: `AERO(9401)`. Unknown tokens are shown by address, in raw units, in orange.

## Code

| File | Contents |
| --- | --- |
| `BVCC_Quantum_Signer.ino` | Screens, touch, serial protocol, lock and request flow. |
| `vault_ui.h`, `recovery_ui.h`, `menu_ui.h`, `eth_ui.h` | Identity creation and PIN, words and restore, menus, review screens. |
| `src/bvcc_eth.c` | Request parsing, review rows and digests (plain C99, tested on a PC by `../BVCC_Quantum_Signer_HostTests`). |
| `src/bvcc_router.c` | What a Universal Router call can take from the wallet and has to give it (plain C99, same tests). |
| `src/bvcc_positions.c` | Uniswap v4 and v3 position calls: what goes in, what comes out, the range and the prices (plain C99, same tests). |
| `src/bvcc_aave.c` | Aave V3 calls: the Pool, the native coin's gateway and its debt token, with the Arbitrum One reserve numbers (plain C99, same tests). |
| `src/bvcc_contacts.c` | Contact names, the list's rules and its stored form (plain C99, same tests). |
| `update_ui.h`, `src/bvcc_ota.cpp` | Firmware updates: the USB commands and screens, and ESP-IDF's update, signature and trial-boot functions (unsupported in the Arduino IDE build). |
| `src/bvcc_update.c` | Update helpers: base64, versions, the signing keys BVCC lists and the UPDATE FIRMWARE rows (plain C99, same tests). |
| `src/bvcc_board.h` | Board selection and pins of the two boards. |
| `src/bvcc_s3_display.cpp`, `src/bvcc_s3_fonts.h` | The S3's native 480 × 320 renderer and its generated font. |
| `src/bvcc_tokens.h` | The listed token names, generated. |
| `src/bvcc_crypto.c`, `src/bvcc_entropy.cpp`, `src/bvcc_recovery.c` | RNG and ML-DSA calls, entropy collection, BIP-39. |
| `src/bvcc_vault.cpp`, `src/bvcc_settings.cpp` | Encrypted seed and PIN attempts in NVS (`bvcc_vault/seed_v1`), blind-signing settings (`bvcc_cfg/blind`, `bvcc_cfg/blind712`); the last update undone is noted in `bvcc_cfg/ota_rb`. |
| `src/bvcc_book.cpp` | The encrypted contact list in NVS (`bvcc_book/book_v1`). |
| `src/mldsa`, `src/qrcodegen` | Vendored mldsa-native and Nayuki QR code generator (see `../THIRD_PARTY_NOTICES.md`). |

## Limits of these boards

The protection depends on how the firmware was installed:

| Installation | Secure boot | Flash encryption | Who can change the firmware |
| --- | --- | --- | --- |
| Arduino IDE, the normal ESP-IDF build or the dashboard's reversible installation (both boards) | No | No | Anyone holding the board, with `esptool` |
| ESP-IDF secure installation of the ESP32-S3 (since 1.4.4) | Yes: BVCC's three release keys | Yes: XTS-AES-128 | Only firmware signed by a BVCC release key |
| ESP-IDF secure installation of the 2.8-inch board (since 1.4.7) | Yes: BVCC's main release key (the ESP32 holds one digest) | Yes: AES-256 | Only firmware signed by that key |

Without the secure installation:

- **Flash can be read.** Someone holding the board can read its NVS over USB and try all 10^8 PINs offline; with 100,000 PBKDF2 rounds a GPU needs minutes to hours. The 5-attempt limit binds only someone typing on the touchscreen.
- **The attempt counter is not authenticated:** someone who can write the flash can reset it.
- **No secure boot:** a modified firmware could be flashed over USB with `esptool`. Signed updates (1.4.0) only cover the wallet's own update protocol.

With the secure installation:

- The flash holds only ciphertext, under a key generated in the chip that cannot be read back: the vault cannot be copied for an offline PIN search.
- The chip boots from flash only a bootloader and a firmware signed by a release key whose digest is in its eFuses, and JTAG is off. That cannot be undone: the board stays a BVCC wallet.
- **Until it is sealed** (SEAL BOARD, 1.4.7) the board is in Espressif's development mode, which keeps the ROM's USB download mode, so a board can be flashed again over USB with firmware signed by a release key. Someone holding it can erase it, or write back an earlier copy of its encrypted flash, which resets the PIN attempts; every PIN must then still be tried on the board itself. They can also load their own program into its RAM, until the next restart: it cannot read the wallet, but it could imitate the PIN screen. If the board has been out of your hands, unplug it and plug it in again before you type the PIN. Sealing the board turns the download mode off for good.
- There is still no secure element: the chip is not hardened against fault injection or power analysis.

The 2.8-inch board (ESP32) has no room for reserve keys: if BVCC's main key were lost, a secured one could never be updated again. The key and the wallet do not change with the installation: restore the same 24 words.
