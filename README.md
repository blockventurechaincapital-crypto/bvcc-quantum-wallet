# BVCC Quantum Wallet

A post-quantum hardware wallet that you build yourself. An ESP32 board holds an **ML-DSA-65** key (FIPS 204), shows every request on its own screen and signs only after you hold APPROVE on its touchscreen. On chain, that key owns an **ERC-4337 smart account**. The account checks the ML-DSA-65 signature in the EVM, so no elliptic-curve key can move its funds.

> **Experimental, in public testing.** Version 1.0 is deployed on Ethereum, Arbitrum One, Base, BNB Chain and Polygon, and on the Arbitrum Sepolia testnet. Its contracts and firmware, and some of the libraries they build on, have not been audited by an independent third party yet. Try it on testnet first. **If you use it on a mainnet, use small amounts and do so at your own risk.** See [Risks and disclaimer](#risks-and-disclaimer).

<p align="center">
  <img src="docs/images/s3-logo.webp" width="32%" alt="The BVCC Quantum Wallet on the ESP32-S3 3.5-inch board, showing its start-up screen">
  <img src="docs/images/s3-device-ready.webp" width="32%" alt="The ESP32-S3 3.5-inch board showing DEVICE READY: ADDRESS, SETTINGS and HOLD LOCK">
  <img src="docs/images/board-summary.webp" width="32%" alt="The 2.8-inch board showing the SUMMARY screen of a UserOperation: network, wallet, account v1.0, fee, nonce, expiry and hash">
</p>
<p align="center"><sub>Illustrations of the device's screens: start-up and the main screen on the ESP32-S3 3.5-inch board, and the summary it signs on the 2.8-inch board.</sub></p>

## How it works

```text
 ESP32 board (firmware)              computer (USB serial)              chain
 ┌───────────────────────┐   BVCC/1 requests   ┌──────────────────┐   UserOperation    ┌──────────────────────────┐
 │ ML-DSA-65 key (vault) │ <────────────────── │ dashboard or     │ ─────────────────> │ EntryPoint v0.9          │
 │ review screens        │ ──────────────────> │ local console    │   (bundler)        │ BVCCQuantumAccount       │
 │ HOLD APPROVE          │  signature + hashes │ (untrusted)      │                    │   └ ML-DSA-65 verifier   │
 └───────────────────────┘                     └──────────────────┘                    └──────────────────────────┘
```

- **The device decides what it signs.** The computer sends a request; the device decodes it, rebuilds the hash it signs from the fields it shows, and derives its own wallet address. It refuses chains, contracts and calls it cannot show (unless blind signing is turned on, see below).
- **It reads Uniswap and Aave.** Swaps from app.uniswap.org are shown as the most you sell and the least you receive, which is what the router guarantees, and Permit2 approvals as token, spender, limit and expiry. Liquidity positions on Uniswap v4 and v3 (create, add, remove, collect fees, close) are shown as the pool, the price range, the most each token can cost or the least each token returns, and where the position NFT and the tokens go. On Aave V3 (app.aave.com), supplying, withdrawing, borrowing and repaying, through the Pool or, for the native coin, Aave's gateway, are shown as the token and the amount, always for this wallet and at the variable rate, together with the collateral switch, E-Mode and the allowance that lets the gateway borrow in the wallet's name. It knows 1,304 tokens by name on its five mainnets, 99 of them with a logo.
- **Contacts.** Addresses saved on the board with a name (up to 32) are shown as `Contact: <name>` under the address on every screen that has it, and an address that only starts and ends like a contact (address poisoning) gets an orange warning instead. The computer can propose a contact, but the board stores it only after you check it and hold **SAVE**, and only the board deletes one. The list is kept encrypted under the board's key.
- **One wallet address on every chain.** The address depends only on the factory and the key, so the same 24 words give the same key and the same wallet on every network.
- **dApps.** The account implements ERC-1271 with ERC-7739, so dApps can check sign-in messages, Permit2 and EIP-2612 permits signed by the device.

## Repository layout

| Folder | What it is |
| --- | --- |
| [`BVCC_Quantum_Signer`](BVCC_Quantum_Signer) | Arduino firmware 1.4.8 for both boards: key creation (dice, touch and hardware RNG), encrypted vault, PIN, menus, review screens, USB protocol. |
| [`BVCC_Quantum_Signer_IDF`](BVCC_Quantum_Signer_IDF) | The same firmware built with ESP-IDF 6.1.1 instead of the Arduino IDE, with the same core and libraries at pinned commits; reproducible byte for byte. Since firmware 1.4.0 it installs signed updates over USB, which the Arduino IDE build cannot. Its secure build (the ESP32-S3, and the 2.8-inch board since 1.4.7) turns on secure boot, with BVCC's release keys, and flash encryption. |
| [`BVCC_Quantum_Signer_HostTests`](BVCC_Quantum_Signer_HostTests) | The firmware's Ethereum module (`src/bvcc_eth.c`, `src/bvcc_router.c`, `src/bvcc_positions.c`, `src/bvcc_aave.c`) and update helpers (`src/bvcc_update.c`) run on a PC with sanitizers: every review screen is compared character for character with the console's reference encoder. |
| [`BVCC_Quantum_Wallet_Account`](BVCC_Quantum_Wallet_Account) | Solidity contracts (Foundry): the account `BVCCQuantumAccount`, its factory, the ML-DSA-65 verifier, deployment scripts, tests and deployment evidence. |
| [`BVCC_Quantum_Wallet_Web`](BVCC_Quantum_Wallet_Web) | Local USB console (Web Serial) and `public/eth.js` with `router.js`, `positions.js` and `aave.js`, the reference encoder shared by the console, the contract tools and the firmware test vectors; `update.js` reads signed firmware files. |
| [`BVCC_Logos`](BVCC_Logos) | Sources and converter of the network and token logos the device draws. |
| [`BVCC_Brand`](BVCC_Brand) | Generator of the BVCC logo images the device draws (start screen, header, lock screen, the S3's falling wallets), smooth at each board's size. |
| [`BVCC_Fonts`](BVCC_Fonts) | Generator of both boards' anti-aliased font, from DejaVu Sans Mono Bold. |
| [`BVCC_Hardware_Entropy_Benchmark`](BVCC_Hardware_Entropy_Benchmark) | Diagnostic sketch and host tool that capture the board's hardware RNG and test it, with the project's results. |
| [`BVCC_Touch_Entropy`](BVCC_Touch_Entropy) | Measurement of the touch step's entropy with NIST SP 800-90B. |
| [`BVCC_S3_Entropy`](BVCC_S3_Entropy) | Measurement of the ESP32-S3 board's hardware RNG and touchscreen, with the results in `docs/entropy.md`. |
| [`docs`](docs) | [Where the key comes from](docs/entropy.md) (seed, dice, commitment, audit mode, RNG test results) and the images of this page. |

The BVCC Wallet dashboard also integrates the device (its `/quantum` page, WalletConnect and its bundler). Its code lives in the dashboard's own repository.

## Hardware

The same firmware builds for two boards; the same 24 words give the same key and the same wallet on either.

| Board | What it has |
| --- | --- |
| **ESP32-2432S028** (2.8 inch) | ESP32-WROOM, 4 MB flash, 240 × 320 ST7789 display, XPT2046 resistive touch and a CH340 USB-serial bridge (the board used in development is marked TPM408-2.8). The cheapest and easiest to find, which is why it came first. |
| **ESP32-S3 3.5 inch** (JC3248W535 design, sold with a case) | ESP32-S3, 16 MB flash, 8 MB PSRAM, 320 × 480 AXS15231B display over QSPI with capacitive touch, and the chip's own USB. The firmware draws its screens natively at 480 × 320, with anti-aliased text. |

Both boards can run with secure boot and flash encryption, turned on in the chip's eFuses by the secure installation (the ESP32-S3 since firmware 1.4.4, the 2.8-inch board since 1.4.7): see [Installing from the browser](#installing-from-the-browser).

<p align="center">
  <img src="docs/images/photos/device-splash.webp" width="45%" alt="Photo of the ESP32-2432S028 board, yellow PCB marked TPM408-2.8, showing the BVCC Quantum Wallet start-up screen">
  <img src="docs/images/photos/device-ready.webp" width="45%" alt="Photo of the board showing the DEVICE READY menu: ADDRESS, SETTINGS and HOLD LOCK">
</p>
<p align="center"><sub>The development board (ESP32-2432S028, marked TPM408-2.8 on the edge of the PCB). Real photos, screens unedited, taken with firmware 0.10.1; later firmware draws the same screens with its new version labels.</sub></p>

<p align="center">
  <img src="docs/images/photos/s3-splash.webp" width="24%" alt="Photo of the ESP32-S3 3.5-inch board in its black case, showing the BVCC Wallet start-up screen">
  <img src="docs/images/photos/s3-pin.webp" width="24%" alt="Photo of the S3 board's PIN pad: UNLOCK WALLET, digits, DEL, HOLD OK, CANCEL, 5 attempts left">
  <img src="docs/images/photos/s3-ready.webp" width="24%" alt="Photo of the S3 board's DEVICE READY menu: ADDRESS, SETTINGS and HOLD LOCK, key 25710f5f…a0a3ac">
  <img src="docs/images/photos/s3-security.webp" width="24%" alt="Photo of the S3 board's SECURITY menu: WORDS, ERASE and BLIND SIGNING: OFF">
</p>
<p align="center"><sub>The ESP32-S3 3.5-inch board in its case: start-up, PIN pad, the menu with the same key as the 2.8-inch board, and the security menu. Real photos, screens unedited, taken with firmware 1.2.0.</sub></p>

## Install the firmware

### What you need

- An **ESP32-2432S028** or an **ESP32-S3 3.5-inch** board, and a USB cable that carries data (some cables only charge).
- A computer with Windows, macOS or Linux, and **Arduino IDE 2** ([arduino.cc/en/software](https://www.arduino.cc/en/software)).
- For the first start: a six-sided die (100 rolls) and paper to write down 24 words.

### 1. Install the ESP32 core

1. In Arduino IDE open **File → Preferences** and add this line to **Additional boards manager URLs**:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Open **Tools → Board → Boards Manager**, search for **esp32** (by Espressif Systems) and install version **4.0.0**.

### 2. Install the libraries

Open **Sketch → Include Library → Manage Libraries** and install these versions:

| Library | Version | Author |
| --- | --- | --- |
| Adafruit GFX Library | 2.0.0 | Adafruit (accept **Install all** when it offers Adafruit BusIO) |
| Adafruit ST7735 and ST7789 Library | 1.12.0 | Adafruit |
| XPT2046_Touchscreen | 1.4 | Paul Stoffregen (only used by the 2.8-inch board) |

### 3. Download the code

Download this repository (**Code → Download ZIP**, or `git clone`) and unzip it, for example to `C:\bvcc-quantum-wallet`. Do not rename the `BVCC_Quantum_Signer` folder: Arduino needs it to have the same name as the `.ino` file inside.

### 4. Set the path in `build_opt.h`

Arduino copies only some file types to its build folder, and the ML-DSA library needs files from this folder (`zetas.inc` and its configuration). `BVCC_Quantum_Signer/build_opt.h` therefore holds two include paths that must be **absolute**. Open it with a text editor and replace `C:/path/to/bvcc-quantum-wallet` with the folder where you unzipped the repository, using forward slashes:

```text
-I"C:/bvcc-quantum-wallet/BVCC_Quantum_Signer/src/mldsa"
-I"C:/bvcc-quantum-wallet/BVCC_Quantum_Signer/src/mldsa/src"
```

On macOS or Linux the path looks like `/Users/you/bvcc-quantum-wallet/...` or `/home/you/bvcc-quantum-wallet/...`. Write nothing else in that file: it holds compiler options only, with no comments.

### 5. Open the sketch and choose the settings

Open `BVCC_Quantum_Signer/BVCC_Quantum_Signer.ino` (**File → Open**), connect the board by USB and set the **Tools** menu. For the **2.8-inch board**:

| Setting | Value |
| --- | --- |
| Board | **ESP32 Dev Module** |
| CPU Frequency | 240 MHz (WiFi/BT) |
| Flash Frequency | 40 MHz |
| Flash Mode | DIO |
| Flash Size | 4 MB (32 Mb) |
| Partition Scheme | **Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)** |
| PSRAM | Disabled |
| Erase All Flash Before Sketch Upload | **Disabled** |
| Port | the board's serial port (`COM3`, `/dev/ttyUSB0`, `/dev/cu.wchusbserial…`) |

If no port appears, install the **CH340** USB driver from the chip maker (WCH) and plug the board in again.

For the **ESP32-S3 3.5-inch board**:

| Setting | Value |
| --- | --- |
| Board | **ESP32S3 Dev Module** |
| CPU Frequency | 240 MHz (WiFi) |
| Flash Mode | **QIO 80MHz** |
| Flash Size | **16MB (128Mb)** |
| Partition Scheme | **Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)** |
| PSRAM | **OPI PSRAM** |
| USB Mode | **USB-OTG (TinyUSB)** |
| USB CDC On Boot | **Enabled** |
| Upload Mode | **UART0 / Hardware CDC** |
| Erase All Flash Before Sketch Upload | **Disabled** |

The firmware refuses to build with another USB mode: in the chip's Hardware CDC mode, the signals a browser toggles when it opens the serial port reset the chip.

### 6. Upload

1. Close the Serial Monitor, the web console and the dashboard: only one program can use the port.
2. Click **Upload** (→). Compiling takes a few minutes the first time; firmware 1.4.0 uses about 757 KB (57 %) of the app partition on the 2.8-inch board and 910 KB (69 %) on the S3.
3. **2.8-inch board:** if the upload stops at `Connecting...`, hold the board's **BOOT** button until writing starts.
4. **ESP32-S3:** the firmware ignores the USB port's reset signals, so the computer cannot put the board in download mode by itself. Before each upload hold **BOOT**, press and release **RESET**, release BOOT, then choose the port that appears and upload. Press RESET when it finishes. In use, the board shows up as a different port.

### 7. Check that it works

Open **Tools → Serial Monitor** at **115200** baud and press the board's **RST** (or **RESET**) button. The start-up must include:

```text
RNG_STARTUP_OK
BIP39_SELFTEST_OK
VAULT_SELFTEST_OK
ETH_SELFTEST_OK
BLIND_SIGNING=0
```

Any failed self-test locks the device; it then shows an error instead of the menu. The screen shows the BVCC logo while it starts, and the PIN pad on a device that already holds a wallet.

### 8. First start

On the touchscreen:

1. Touch **CREATE WALLET**, or **RESTORE WALLET** to type in the 24 words of an existing wallet.
2. For a new wallet, the device first shows a commitment to its hardware randomness; touch **DICE**. Roll a six-sided die **100 times** and enter each result (**UNDO** fixes a mistake, **NEXT** when all 100 are in). Then move a finger inside the box for 15 seconds, and hold **USE**.
3. **Write down the 24 words** (**NEXT** through the pages) and keep them offline: they are the only backup. The same words give the same key and the same wallet on any board.
4. Choose an **8-digit PIN** and type it again. The fifth wrong PIN erases the device (the 24 words restore it).
5. The menu opens. **ADDRESS** shows your wallet and **SETTINGS → INFO** the key fingerprint. To create the wallet on chain and use it, open the BVCC Wallet dashboard's `/quantum` page in Chrome or Edge and connect the board by USB.

From then on, the PIN pad unlocks the device, and every operation is reviewed screen by screen on the board before you hold **APPROVE**:

<p align="center">
  <img src="docs/images/photos/device-pin.webp" width="24%" alt="Photo of the PIN pad: UNLOCK WALLET, digits, DEL, HOLD OK, CANCEL, 5 attempts left">
  <img src="docs/images/photos/device-approve.webp" width="24%" alt="Photo of the screen 1/3 APPROVE USDC: token, spender Uniswap SwapRouter02, allowance 6 USDC, no fee">
  <img src="docs/images/photos/device-swap.webp" width="24%" alt="Photo of the screen 2/3 SWAP: router, sell 6 USDC, receive at least, pool fee, recipient this wallet, protocol fee 0.15 % of the WETH received">
  <img src="docs/images/photos/device-signed.webp" width="24%" alt="Photo of the SIGNED result screen: signature sent via USB, DONE">
</p>
<p align="center"><sub>On the 2.8-inch board: unlocking, then a USDC → WETH swap from the dashboard: approval, swap and the signed result. Real photos, screens unedited (firmware 0.10.1).</sub></p>

### Updating the firmware

Repeat steps 4 to 7 with **Erase All Flash Before Sketch Upload: Disabled**. The encrypted vault lives in the board's NVS partition and survives the upload, so the wallet and the PIN stay. With **Enabled**, the upload erases the wallet and you have to restore it from the 24 words.

**Signed updates from the dashboard (firmware 1.4.0).** A board running the ESP-IDF build ([`BVCC_Quantum_Signer_IDF`](BVCC_Quantum_Signer_IDF)) can be updated without a cable change or an IDE: on the dashboard's wallet page, the board's card shows its firmware version and a *New firmware update* notice when a newer signed version is listed. The board checks the file again (its SHA-256, its RSA-3072 signature by a key of the running firmware, the program and a newer version), shows UPDATE FIRMWARE with the version, size, SHA-256 and signing key, and installs it only after **HOLD INSTALL** and the **PIN**. The new version runs on trial and is kept once the PIN opens the vault; if it does not start, the board goes back to the previous version by itself. Since firmware 1.4.7, SETTINGS → FIRMWARE → **GO BACK** returns to the version an update replaced, without a computer. The first ESP-IDF firmware goes on over USB, and the Arduino IDE build cannot install updates. Test builds are signed with a test key; since firmware 1.4.5, releases are signed offline with BVCC's release keys ([digests](SECURITY.md#firmware-signing-keys)), the only ones a secured board accepts.

### Installing from the browser

The BVCC Wallet dashboard will also install the firmware from the browser (Chrome or Edge, over Web Serial). This installer is working but **not in the public dashboard yet**: on its BVCC Quantum Wallet page, *Install the firmware*, then the board and the mode.

- **Reversible:** the ESP-IDF build signed with BVCC's main release key, with no eFuses. The board can be erased later and used for anything, as with the Arduino IDE.
- **Secure** (the ESP32-S3 since firmware 1.4.4, the 2.8-inch board since 1.4.7): the secure build, signed with BVCC's release keys. It erases the board; at its first start the board burns the release key digests (three on the S3, one on the 2.8-inch board, which has room for only one) and a flash encryption key into its eFuses and encrypts its flash, which takes a minute or two (do not unplug it). **This cannot be undone:** from then on the board runs only firmware signed by BVCC, is updated from the dashboard, and cannot be used for anything else. Create or restore the wallet on it afterwards; SETTINGS → INFO shows *Protection: DEVELOPMENT*.

**Sealing** (firmware 1.4.7). Once a secured board has updated itself at least once, SETTINGS → FIRMWARE → **SEAL BOARD** (HOLD SEAL, then the PIN) turns its USB download mode off for ever. The board still signs and installs updates over its normal USB connection, but only signed ones the user approves on it; it can no longer be flashed by cable, not even by its owner.

Which key signs what (the digests are in [SECURITY.md](SECURITY.md#firmware-signing-keys), the SHA-256 of every file in [`BVCC_Quantum_Signer_IDF`](BVCC_Quantum_Signer_IDF/README.md#secure-build)):

| Installation | Bootloader | App |
| --- | --- | --- |
| 2.8-inch, reversible | not signed | BVCC KEY 1 |
| 2.8-inch, secure | BVCC KEY 1 | BVCC KEY 1 |
| S3, reversible | not signed | BVCC KEY 1 |
| S3, secure | BVCC KEY 1, 2 and 3 | BVCC KEY 1 |
| Updates from the dashboard, every board | | BVCC KEY 1 |

Without secure boot the chip does not check its bootloader, so the reversible ones are not signed. The app is: a reversible board takes only updates signed by a key that signed the app it runs, and a secured one only those signed by a key whose digest is in its eFuses. The dashboard refuses any file signed with the test key.

Before writing anything the dashboard checks the chip (its model, its revision, that no eFuse key is used yet) and every file against its published list. How the secure build works: [`BVCC_Quantum_Signer_IDF`](BVCC_Quantum_Signer_IDF/README.md#secure-build).

### From the command line

```bash
arduino-cli core install esp32:esp32@4.0.0 \
  --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install "Adafruit GFX Library@2.0.0" "Adafruit ST7735 and ST7789 Library@1.12.0" "XPT2046_Touchscreen@1.4"
# 2.8-inch board
FQBN="esp32:esp32:esp32:PSRAM=disabled,PartitionScheme=default,CPUFreq=240,FlashMode=dio,FlashFreq=40,FlashSize=4M"
# ESP32-S3 3.5-inch board (BOOT + RESET before the upload)
# FQBN="esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,FlashMode=qio,USBMode=default,CDCOnBoot=cdc,UploadMode=default,PartitionScheme=default,CPUFreq=240"
arduino-cli compile --fqbn "$FQBN" BVCC_Quantum_Signer
arduino-cli upload  --fqbn "$FQBN" -p /dev/ttyUSB0 BVCC_Quantum_Signer
```

`build_opt.h` must hold your absolute path here too (step 4).

## Use it

The wallet is used from the **BVCC Wallet dashboard**: [bvccwallet.blockventurechaincapital.com/quantum](https://bvccwallet.blockventurechaincapital.com/quantum), in Chrome or Edge on a computer (they support Web Serial, the USB link to the board). The full guide is at [/docs/quantum](https://bvccwallet.blockventurechaincapital.com/docs/quantum).

1. **Prepare the board.** Install the firmware and create (or restore) the key: see [Install the firmware](#install-the-firmware).
2. **Connect.** Open `/quantum`, plug in the board, choose it in the browser's port list and unlock it with the PIN on its screen. The page reads the public key and shows your wallet address, the same on every network.
3. **Create the wallet** on the network you choose. The board shows **CREATE WALLET** with the address and its key fingerprint; hold **APPROVE**. A wallet connected to the page (MetaMask or WalletConnect) pays the three creation transactions: `registerA` and `registerT` store the key's precomputation (once per key and network) and `createWallet` deploys the wallet.
4. **Fund it.** Send the network's coin (ETH, BNB, POL) and tokens to the wallet address. The coin also pays the gas of each operation.
5. **Use it.** From the dashboard you send coins and tokens, approve, swap on Uniswap, and collect fees from or close your Uniswap liquidity positions (**Positions**). dApps connect over **WalletConnect**: sign-in (Sign-In with Ethereum), Permit2 and EIP-2612 permits, and transactions, including swaps and liquidity positions on app.uniswap.org and supplying, withdrawing, borrowing and repaying on app.aave.com. Every operation appears on the board screen by screen, with amounts, recipients and the fee, and is signed only when you hold **APPROVE** there. Calls the board cannot decode are refused unless you turn on **BLIND SIGNING** (Settings → Security), which turns itself off after that signature, when the board locks and when it restarts. Save the addresses you send to in **Address book → Save on device** to see their names on the board. Each signature costs about 3.7 M gas to check on chain, so a dApp that asks for one batch (EIP-5792, "atomic batch signing" in the dashboard settings) is cheaper than one that asks for a permit and then a transaction: a Uniswap swap that needs a new permit is 3 signatures and about 12 M gas one step at a time, and 1 signature and about 4.4 M gas as a batch. Turn batches on only for dApps you trust, and read every call of the batch on the board before you approve.

For tests without the dashboard, the local console in [`BVCC_Quantum_Wallet_Web`](BVCC_Quantum_Wallet_Web) reads the key, signs messages and signs operations prepared with the Foundry scripts, all offline.

## Fees

| What | Cost | Who pays |
| --- | --- | --- |
| **BVCC protocol fee** | **0.15 %** per applicable transaction, the same rate as the BVCC Agent Wallet | the wallet, inside the same transaction |
| Native-coin send | 0.15 % taken out of the amount (the recipient gets 99.85 %) | |
| ERC-20 transfer | 0.15 % added on top of the amount | |
| Swap or other call | 0.15 % of the tokens it brings into the wallet | |
| Approvals, sign-in messages and permits | no protocol fee | |
| **Network gas per operation** | about 4 M gas, most of it the on-chain ML-DSA-65 check (cents on Arbitrum, Base or Polygon; more on Ethereum, depending on the gas price) | the wallet's own coin balance |
| **Creating the wallet** | about 14 M gas for `registerA` + `registerT` (once per key and network) and 4 M gas for `createWallet` | the wallet connected to the page |

The fee is charged by the account contract itself and goes to the BVCC fee wallet `0x3e3eb089169a7315a994947465ce5f5FC3A307D4`. The board shows it on every screen before you approve, computed exactly as the contract computes it.

## Build and test

| Part | Requirements | Commands |
| --- | --- | --- |
| Firmware | Arduino IDE 2 or `arduino-cli`, ESP32 core 4.0.0, Adafruit GFX Library 2.0.0, Adafruit ST7735 and ST7789 Library 1.12.0, XPT2046_Touchscreen 1.4 | see [Install the firmware](#install-the-firmware) |
| Firmware (ESP-IDF, reproducible) | Linux or WSL, ESP-IDF v6.1.1 | `bash BVCC_Quantum_Signer_IDF/build.sh` (see its README) |
| Host tests | gcc (WSL or Linux), Node.js for `compare.sh` | `sh BVCC_Quantum_Signer_HostTests/run.sh` and `sh BVCC_Quantum_Signer_HostTests/compare.sh` |
| Contracts | Foundry 1.7.1, solc 0.8.37 | `cd BVCC_Quantum_Wallet_Account && sha256sum -c --quiet vendor/SHA256SUMS && forge test` |
| Console | Node.js 20.19+ | `cd BVCC_Quantum_Wallet_Web && npm ci --ignore-scripts && npm test && npm start` |

Results on 2026-12-18, run from this repository: host tests 14,315 checks with 0 failures, `compare.sh 3 5000` 11,532 requests on which the firmware and the reference encoder agree (3,197 of them showing a contact, some only looking like one), `forge test` 69 passed, console `npm test` 57 passed. The ESP-IDF build, run twice from different folders (the second with every dependency fetched again), gave the same images byte for byte for both boards.

On 2026-12-21, for firmware 1.4.8: host tests 14,315 checks and 172 update checks with 0 failures (from this repository), console `npm test` 67 passed, and the four ESP-IDF builds (open and secure, for both boards), each run twice from different folders, gave the same images byte for byte.

The contract tools and the firmware vectors import `BVCC_Quantum_Wallet_Web/public/eth.js` and its pinned dependencies, so run `npm ci --ignore-scripts` in `BVCC_Quantum_Wallet_Web` before using `BVCC_Quantum_Wallet_Account/tools`.

## Deployments

The contracts deploy with CREATE2 through the standard deployer, so they have the same addresses on every chain:

| Contract | Address |
| --- | --- |
| EntryPoint v0.9 (canonical) | `0x433709009B8330FDa32311DF1C2AFA402eD8D009` |
| `MLDSAKeyFactory` | `0xCaED55D314A5E9B52a6Bf26b11374D31a16feB1D` |
| `BVCCMLDSA65SignerVerifier` | `0x50C47499b075eaB1998FF7F0cFa1dF51940D1900` |
| `BVCCQuantumAccount` (logic) | `0x8F33388673ac70561F22981E9B981cf890bE6Ceb` |
| `BVCCQuantumWalletFactory` | `0x6c8DC03e110423a7F9e3379c693E8184a076493F` |

- **Arbitrum Sepolia:** all four contracts are deployed; the 1.0 logic and factory since 2026-12-14 ([logic](https://sepolia.arbiscan.io/tx/0xbe755c4a61b137661d088b1e87dd9885eb2405d9997ea37c269322497c2c8c8e), [factory](https://sepolia.arbiscan.io/tx/0xae0a4d81467816ceca501af92e8a79073b666e4e877d2fc63f353921913696c1); [evidence](BVCC_Quantum_Wallet_Account/evidence/arbitrum-sepolia)).
- **Arbitrum One:** all four contracts are deployed since 2026-12-14 ([key factory](https://arbiscan.io/tx/0xdbb1703155fdb22f40d5c376eb51b851a0178d152df0b1c82ed1d619aa0f8e20), [verifier](https://arbiscan.io/tx/0xec5715d7dc5b156f569d0264d919337582056434a22dbe616b9da5ba4fb9c3ad), [logic](https://arbiscan.io/tx/0xa4f43c89e42970af4971cabd2412744300d8a9bddc2916d24a15e7bc2f864aec), [factory](https://arbiscan.io/tx/0x763a2205205227d8f0245dc4a7c034e66e4ef7070e2bb57f9b07f9a7602c30db); [evidence](BVCC_Quantum_Wallet_Account/evidence/arbitrum-one)).
- **Base:** all four contracts are deployed since 2026-12-23 ([key factory](https://basescan.org/tx/0xf9444608e1eefaf5cb14a85d755193b4f11c452b3d2ac1fe1c03ad31a401f4de), [verifier](https://basescan.org/tx/0x3599cccdf7fba897bd07bfffdfe41eac228801a188f7fdc33f1131baca205c32), [logic](https://basescan.org/tx/0x48e5698cc2b5fa6f9aa185cd157f9b5301279ee6182911db09ed2279cf32b761), [factory](https://basescan.org/tx/0xdf3aec1cc26701775b1055e543daafabd7280c00bc3f6c4ea2738a4601bd31da); [evidence](BVCC_Quantum_Wallet_Account/evidence/base)).
- **Ethereum:** all four contracts are deployed since 2026-12-23 ([key factory](https://etherscan.io/tx/0x27af07fac79d201b295c3bbb89796ce19565737e2edb1f314bf7f86733bfcacc), [verifier](https://etherscan.io/tx/0x503a7188b187932abbb61931421ba1d3b6f2cff76f2236252d1dbbbee1dd3062), [logic](https://etherscan.io/tx/0x1e5494a4beea937fa65b4147565213c50b4fa348e5a401b19ad4803ccf8fecfc), [factory](https://etherscan.io/tx/0x5422e652383058ba2ca52fb84fa52608e3ed9a8f437344d4616e31bf6bdcd0e6); [evidence](BVCC_Quantum_Wallet_Account/evidence/ethereum)).
- **BNB Chain:** all four contracts are deployed since 2026-12-23 ([key factory](https://bscscan.com/tx/0x79291addb224a4164f31cc769424e43e4f090fff56a79708c7c4ec8c625e2deb), [verifier](https://bscscan.com/tx/0x39b5e0c1cb6f97abcedb1f7ba0b531e97cac4afe6193c99f90b807417ef69f78), [logic](https://bscscan.com/tx/0x3d582855c097a3c7bc2cbb314639b99d1e0fabd7d734997bb8acca4b4627d70f), [factory](https://bscscan.com/tx/0xec7e0359d8a55c5cb22447e21ae0ac845c274408ecfe5b5313edcdf37cdf57ba); [evidence](BVCC_Quantum_Wallet_Account/evidence/bnb-chain)).
- **Polygon:** all four contracts are deployed since 2026-12-23 ([key factory](https://polygonscan.com/tx/0x77a0baeb9959264a0aa71160415bcbfef4230bda59de32f38a2823f4b470d1d4), [verifier](https://polygonscan.com/tx/0x27e5870a90422de311e4ab226b06e30f9b51c794267a6f1b31c221ebd62994a7), [logic](https://polygonscan.com/tx/0x5d879c83ef658cb60c1b0daafa4cfb327fa621e587a1537e64412b440d515844), [factory](https://polygonscan.com/tx/0x8f4d58cdc729df8d603b483a977f19db286cc8cb157697c0400a604e953094bf); [evidence](BVCC_Quantum_Wallet_Account/evidence/polygon)).

Each operation costs about 4 M gas, most of it the ML-DSA-65 check. That is above the ERC-7562 limit of the public shared mempool, so operations go through a bundler that accepts about 4.5 M verification gas (the dashboard's does) or are submitted directly with `handleOps`.

## Security

What the design protects:

- The private key is created on the device and never leaves it. The computer, the dashboard and the bundler are untrusted: they can refuse to relay, but cannot make the device sign something other than what it shows.
- Signatures are bound to one wallet, one chain and one purpose: a UserOperation authorization can never be used as a dApp signature, or the other way round.
- The account logic is not upgradeable and has no administrator. The factory admin (`0x3145Bd5e2489d8bDdAb17F23F26F07Ac5aD55A4c`) can only stop the creation of new wallets, for good; the account that deploys the contracts and the fee wallet have no permission.

The key is created on the device from the hardware RNG, 100 dice rolls and touch, mixed with SHA-256; the dice alone exceed 256 bits. Details and test results: [docs/entropy.md](docs/entropy.md).

Known limits of both boards today:

- **No secure element.** On a board without the secure installation (the Arduino IDE build, the normal ESP-IDF build, the dashboard's reversible installation) there is no flash encryption or secure boot either: someone holding the board can read its flash and try every 8-digit PIN offline (PBKDF2-HMAC-SHA256, 100,000 rounds), reset the attempt counter, or flash a modified firmware. The signed updates of firmware 1.4.0 only stop a computer from installing firmware through the wallet's own update protocol.
- **The secure installation** (the ESP32-S3 since firmware 1.4.4, the 2.8-inch board since 1.4.7) turns on secure boot with BVCC's release keys and flash encryption: the flash holds only ciphertext and the board boots only firmware a release key signed. Until the board is sealed it is in Espressif's development mode, which keeps the USB download mode: someone holding the board can still erase it, or write back an earlier copy of its encrypted flash to reset the PIN attempts (every PIN must then still be tried on the board itself), or load a program into its RAM until the next restart, which cannot read the wallet but could imitate the PIN screen. Sealing turns the download mode off for good; a sealed board whose two firmware versions both failed to start could not be repaired, only replaced (the 24 words restore the wallet). The 2.8-inch board holds a single key digest: if BVCC's main key were lost, a secured one could not be updated again.
- **Not audited.** The contracts, the firmware and the SKALE `mldsa-solidity` library they use have not had an independent audit.
- **Blind signing** (Settings → Security, both off by default): BLIND SIGNING lets the device sign calls it cannot decode, BLIND TYPED DATA EIP-712 data it cannot decode (orders, listings), where a single signature can hand over tokens without any transaction. Keep them off unless you have checked the request elsewhere. Since firmware 1.3.3 each one turns itself off after one signature that needed it, when the board locks and when it restarts.

Report vulnerabilities as described in [SECURITY.md](SECURITY.md). What is and is not audited: [Risks and disclaimer](#risks-and-disclaimer).

## Risks and disclaimer

BVCC Quantum Wallet is experimental software. Using it carries risk, including the loss of the funds it holds. **If you use it on a mainnet, use small amounts and do so at your own risk.**

**Not audited by a third party yet.** No independent party has audited:

- the contracts, firmware and console in this repository;
- [SKALE `mldsa-solidity`](https://github.com/skalenetwork/mldsa-solidity), the on-chain ML-DSA-65 verifier every account relies on;
- [mldsa-native](https://github.com/pq-code-package/mldsa-native), the ML-DSA-65 code on the device. Its authors check parts of it formally (CBMC proofs of memory safety, constant-time checks), but we know of no published independent audit;
- [@noble/post-quantum](https://github.com/paulmillr/noble-post-quantum), used by the dashboard and the console to check signatures. Its author has self-audited it.

**What we do to reduce the risk.**

- **Contract tests:** 67 tests run against the real EntryPoint v0.9 and signatures recorded from the physical device. They include forged, altered, expired and replayed operations.
- **Firmware tests:** 14,315 host checks with sanitizers. Every review screen is compared character for character with the reference encoder, on fixed vectors and on tens of thousands of real and mutated Uniswap calls.
- **Attack tests on a fork:** liquidity and Aave calls the device accepts, including hostile variants, were executed against the real Uniswap and Aave contracts on an Arbitrum One fork, checking that no more left the wallet and no less reached it than the screens said.
- **Independent cross-check:** two separate ML-DSA-65 implementations (the device's mldsa-native and noble) produce the same keys byte for byte, and the on-chain verifier accepts signatures from both.
- **Pinned dependencies:** every dependency is fixed by version or commit, and vendored code is pinned by SHA-256.
- **Firmware signing keys:** made and used only on an offline computer; only their public digests are published. A signed release can be checked against your own reproducible build (`check-signed.sh` in [`BVCC_Quantum_Signer_IDF`](BVCC_Quantum_Signer_IDF)).
- **Reviews:** internal and AI-assisted security reviews, with their findings fixed.
- **Private reporting:** vulnerabilities can be reported privately ([SECURITY.md](SECURITY.md)).

**What can go wrong.**

- **Lost or locked funds.** A defect in the contracts, the verifier or the firmware could cause loss of funds or lock them for good: the account cannot be upgraded and has no recovery other than its 24 words.
- **Physical access.** Neither board has a secure element or flash encryption yet, so someone with physical access to one could attack the stored key.
- **The 24 words.** They are the only backup. Nobody, including the authors, can recover them for you.
- **Irreversible transactions.** Blockchain transactions cannot be reversed.

**No warranty.** The software is provided "as is", without warranty of any kind, and the authors are not liable for any loss arising from its use, as set out in sections 15 and 16 of the [GPL-3.0](LICENSE). BlockVenture Chain Capital is a Web3 brand and project, not a bank, broker, custodian or regulated financial institution. Nothing here is financial advice. You are responsible for complying with the laws that apply to you.

## License

GPL-3.0, see [LICENSE](LICENSE). The Solidity sources keep their per-file MIT headers. Third-party code and assets are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
