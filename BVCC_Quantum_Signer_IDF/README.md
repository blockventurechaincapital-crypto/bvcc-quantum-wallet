# BVCC Quantum Signer — ESP-IDF build

This folder builds the same firmware as [`../BVCC_Quantum_Signer`](../BVCC_Quantum_Signer) with **ESP-IDF 6.1.1** instead of the Arduino IDE. The source is the sketch itself: nothing is copied or changed for this build.

Only an ESP-IDF build can turn on secure boot and flash encryption, and since firmware 1.4.0 only it installs **signed firmware updates over USB** (see [Signed updates](#signed-updates)). It comes in two forms:

- the **normal** (open) build turns on **neither** secure boot nor flash encryption and burns **no eFuses**: a board flashed with it can go back to the Arduino build at any time, and its vault, PIN and contacts stay where they are;
- the **secure** build (the ESP32-S3 since firmware 1.4.4, the 2.8-inch board since 1.4.7) turns on secure boot with BVCC's release keys and flash encryption at its first start, for good: see [Secure build](#secure-build).

The two are different programs for a board: since 1.4.7 the image header names the open build `BVCC_Quantum_Signer_Open` and the secure one `BVCC_Quantum_Signer`, and a board installs only updates of the build it runs.

## What it uses

The same code the Arduino build compiles, at the same versions, fetched by `fetch-deps.sh`, which checks every commit:

| Component | Version | Commit |
| --- | --- | --- |
| [ESP-IDF](https://github.com/espressif/esp-idf) | v6.1.1 | `051e4c4eb20346e043cdd47bc388fde75ff8af63` |
| [arduino-esp32](https://github.com/espressif/arduino-esp32) (as the `arduino` component) | 4.0.0 | `bc8ab15634eb0402d39e1e259a5a4a29be3e6e1c` |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) | 1.17.4 | `3b8364267c3ee6e16bad91bc2101aefbd5b5915f` |
| [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) | 2.0.0 | `249bc2b105bdeb0022f7e4762e77a38e94aa0d7b` |
| [Adafruit ST7735 and ST7789 Library](https://github.com/adafruit/Adafruit-ST7735-Library) | 1.12.0 | `d568339f957380ceb05dda57f6712c2704a6394f` |
| [XPT2046_Touchscreen](https://github.com/PaulStoffregen/XPT2046_Touchscreen) | 1.4 | `d57f64c8b5f2bc5b8d10d121550806eeff7b06d9` |
| [esp32-arduino-lib-builder](https://github.com/espressif/esp32-arduino-lib-builder) (its `arduino_tinyusb` component only, for the S3) | release/v6.1 build | `1088015c61d6a2e24c1e32e1d88640ec95e4507e` |
| [TinyUSB](https://github.com/hathach/tinyusb) (S3) | master | `db48be663bc5ee8b7958fce005f42b7689090642` |

These are the versions in `tools/<chip>-libs/4.0.0/versions.txt` of the Arduino ESP32 package 4.0.0, and the core and library files are identical to the ones the Arduino IDE compiles. The ESP-IDF configuration starts from the one Espressif built the Arduino libraries with (`sdkconfig.arduino.<target>`, copied unchanged); `sdkconfig.bvcc*` holds this firmware's changes:

- the Arduino build's partition table (`partitions.csv`, byte for byte the same table), so the vault in NVS at `0x9000` stays put;
- the flash settings the Arduino build writes (2.8-inch: DIO, 40 MHz, 4 MB, no PSRAM; S3: QIO, 80 MHz, 16 MB, octal PSRAM at 80 MHz);
- a reproducible build (`CONFIG_APP_REPRODUCIBLE_BUILD`);
- only the Arduino libraries the firmware uses (SPI and Wire);
- signed updates (1.4.0): an update is accepted only with an RSA-3072 signature in the Secure Boot V2 format by a key that also signed the running firmware (`CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`, `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`); the build itself makes unsigned images (`CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES` off), signed afterwards, offline;
- the trial boot of a new version (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`, no anti-rollback eFuse);
- on the 2.8-inch board, chip revision 3.0 or later (`CONFIG_ESP32_REV_MIN_3`): the Secure Boot V2 format needs it. `esptool` prints the revision (`chip_id` or `identificar.bat`); the Arduino build still runs on older chips.

`fetch-deps.sh` adjusts the fetched sources in three places, all build files: one CMake file per display library (one name for the core, only the sources the firmware uses), an `idf_component.yml` for the core without the component-registry libraries the firmware does not use (Zigbee, RainMaker, speech recognition…), and two public requirements of the core (`esp_driver_gpio`, `esp_netif`) that ESP-IDF 6.1 no longer passes on through other components but the core's headers include.

## Build

On Linux or WSL, with ESP-IDF v6.1.1 installed:

```bash
git clone --depth 1 --branch v6.1.1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32,esp32s3
python3 ~/esp/esp-idf/tools/idf_tools.py install cmake ninja
bash build.sh            # both boards; or: bash build.sh esp32 / bash build.sh esp32s3
```

`bash build.sh esp32s3 secure` (or `esp32`) builds the secure firmware and `bash build.sh esp32s3 rehearsal` the same with virtual eFuses, in `esp32s3-secure` and `esp32s3-rehearsal`. `BUILD_ROOT` chooses where the build folders go (default `build/`). Each board's folder holds `bootloader/bootloader.bin`, `partition_table/partition-table.bin`, `ota_data_initial.bin`, `BVCC_Quantum_Signer_Open.bin` (`BVCC_Quantum_Signer.bin` in a secure build; unsigned, padded to 64 KB) and `flash_args` with their offsets; `build.sh` prints their SHA-256.

## Reproducible

Two builds of the same source give the same files, byte for byte, wherever the folders are: ESP-IDF's reproducible-build option replaces its own paths and leaves out the build date and time, the sketch's path is mapped the same way (`main/CMakeLists.txt`), the version in the image header is the sketch's `BVCC_FIRMWARE_VERSION`, not a git description, and `build.sh` sets `SOURCE_DATE_EPOCH=0`, so the date and time the Arduino core's debug report holds are fixed (1 January 1970). The images also carry no path of the computer that built them, unlike the Arduino IDE's.

## Signed updates

From firmware 1.4.0, the board installs a new version sent over USB by the dashboard or the console (`UPDATE_*` commands, see the firmware's README) only if all of this holds, checked on the board:

1. the SHA-256 of the bytes received is the one the computer announced;
2. ESP-IDF accepts the image: headers, checksum, this chip, and an RSA-3072 signature (Secure Boot V2 format) by **a key that also signed the firmware running now**;
3. it is this program (the same project name) and a **newer** version;
4. the user approves it on the board: the UPDATE FIRMWARE screen (version, size, SHA-256, signing key), HOLD INSTALL, then the PIN.

The image goes to the other app partition; the running firmware is untouched until the board restarts. The new version then boots **on trial**: it is kept once the PIN opens the vault (or when there is no vault). If it stops before that (a crash, a failed self-test, a vault it cannot read), the bootloader starts the previous version again, and that version reports it once on its PIN screen.

### Sign

```bash
. ~/esp/esp-idf/export.sh
espsecure sign-data --version 2 --keyfile signing-key.pem --output BVCC_Quantum_Signer-signed.bin build/esp32/BVCC_Quantum_Signer.bin
espsecure verify-signature --version 2 --keyfile signing-key.pub.pem BVCC_Quantum_Signer-signed.bin
espsecure digest-sbv2-public-key --keyfile signing-key.pem --output key-digest.bin   # the key's SHA-256, as the board shows it
```

The signed file is the unsigned image followed by one 4096-byte signature sector. The image is reproducible; the signature is not (RSA-PSS uses a random salt). To check a signed release against the source, build it yourself and compare your `BVCC_Quantum_Signer.bin` with the signed file without its last 4096 bytes.

The keys BVCC publishes are listed by their digest in `src/bvcc_update.c` and in the console's `update.js`; the board shows the name of the one that signed an update:

| Name on the board | Key digest (SHA-256) | Signs |
| --- | --- | --- |
| BVCC TEST KEY, tests only (in orange) | `c31cd8fccb9e7d6884c5b594c2bfa390af53411a84e8b7d0aad8dd3bdf9e3e96` | Test builds only, never a release. Its private key is not in this repository. |
| BVCC KEY 1 (main) | `a9b3aab44b26c78cfe7230a821c20566d47fabe2e043b800b3f47dd169071dd4` | Releases, and the bootloader of the secure build. |
| BVCC KEY 2 (reserve) | `84bff24928060fd4d2e4a3765c0af85f00e2148236758e587a119e7a8fdda4b0` | The bootloader of the secure build; releases only if key 1 is lost or revoked. |
| BVCC KEY 3 (reserve) | `fbce4e9ae140d46ba2af43a2cef01812183bd92943f75aca64a244fa1dfa07d5` | As key 2. |

Releases are signed offline, in the same format as `espsecure` above. `check-signed.sh` checks a signed file against your own build with `espsecure`: the image part byte for byte, every signature block, and the key digests:

```bash
bash check-signed.sh build/esp32s3-secure/BVCC_Quantum_Signer.bin signed.bin a9b3aab44b26c78cfe7230a821c20566d47fabe2e043b800b3f47dd169071dd4
```

### What this protects, and what it does not

Signed updates stop a computer or a web page from installing firmware through the wallet's own USB protocol: an image that is not signed by a trusted key, or that the user does not approve with HOLD INSTALL and the PIN, is never booted. With the normal build, anyone holding the board can still flash any firmware with `esptool`; on the 2.8-inch board even without pressing a button, since its USB bridge drives BOOT and RESET. The secure build closes that: its chip boots from flash nothing that a release key has not signed.

## Secure build

`bash build.sh esp32s3 secure` adds `sdkconfig.secure` (and `sdkconfig.secure.<chip>`) to the normal configuration. It is what the dashboard's **secure installation** writes (it erases the board first):

- Secure Boot V2 with RSA-3072 (`CONFIG_SECURE_BOOT_V2_ENABLED`). The build makes unsigned images, signed offline: the ESP32-S3 bootloader by all three release keys, everything else by key 1. The ESP32 of the 2.8-inch board holds one key digest, so key 1 alone: it has no reserve.
- Flash encryption (XTS-AES-128 on the S3, AES-256 on the ESP32), installed in **development** mode (`CONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT`, `CONFIG_SECURE_INSECURE_ALLOW_DL_MODE`): the ROM's USB download mode stays, so the board can be flashed again over USB with signed firmware if a version ever cannot update itself. That mode also lets someone holding the board load a program of their own into its RAM, until the next restart; the chip's flash cache is off there (`DIS_DOWNLOAD_ICACHE`, `DIS_DOWNLOAD_DCACHE`), so such a program reads only ciphertext.
- NVS encryption, its keys kept in an encrypted `nvs_keys` partition (`CONFIG_NVS_ENCRYPTION`, `CONFIG_NVS_SEC_KEY_PROTECT_USING_FLASH_ENC`): the vault, the PIN attempts, the settings and the contacts.
- Its own partition table at `0x10000` (`partitions-secure.csv`), since the secure bootloader and its signature sector do not fit below `0x8000`: NVS at `0x11000`, OTA data at `0x16000`, NVS keys at `0x18000`, the two app slots at `0x20000` and `0x160000` (1.25 MB each).

At the **first start**, the bootloader (ESP-IDF's code, not BVCC's):

1. reads the signature blocks appended to itself and burns the digest of each public key into an eFuse key block (`SECURE_BOOT_DIGEST0` to `2` on the S3, `BLOCK2` on the ESP32). On the S3 it would revoke the slots left empty, which is why its bootloader carries all three keys;
2. checks that the app is signed by one of them;
3. generates a random flash encryption key into an eFuse key block that cannot be read back, and encrypts the bootloader, the partition table, the app and the NVS keys in place;
4. turns secure boot on and JTAG off.

That takes a minute or two, with the screen dark; the board must stay powered. From then on the ROM starts only a bootloader signed by one of those keys, the bootloader only such an app, and an update must be signed by one of them too (the digests read from the eFuses). INFO reports `SECURITY=DEVELOPMENT`.

**Sealing** (firmware 1.4.7, SEAL BOARD in the board's menu) takes it to release mode, never back: the firmware burns the eFuse that turns the ROM download mode off (`DIS_DOWNLOAD_MODE`; `UART_DOWNLOAD_DIS` on the ESP32) and then calls `esp_flash_encryption_set_release_mode()`. That function alone would leave the S3 in ESP-IDF's *secure download mode*, which still reads, erases and writes the flash; with the download mode off there is nothing left to talk to over USB but the wallet itself.

`bash build.sh esp32s3 rehearsal` (or `esp32`) adds `sdkconfig.rehearsal` to the secure build: virtual eFuses kept in flash (`CONFIG_EFUSE_VIRTUAL`, and `partitions-rehearsal.csv` with an `efuse_em` partition). It goes through the same first start without burning any real eFuse, and INFO reports `SECURITY=REHEARSAL`. Use it to go through the whole process, every key included, before securing a real board.

**Firmware 1.4.8.** Each build was made twice, from different folders, with the same result. The signed files are the ones the dashboard installs; the signed app is also what it sends as an update.

| Build | File | Offset | SHA-256 as built (unsigned) | SHA-256 signed |
| --- | --- | --- | --- | --- |
| S3, secure | `bootloader/bootloader.bin` | `0x0` | `ec9272a73bda4bc76c5d63250114a3a27b00b2dacb1853774769024a3c21e49a` | `340c1a3b707cf143eb72e90e41b906fd0d4e33394b5265e5b66e1a7f4adb5838` (keys 1, 2 and 3; the same since 1.4.5) |
| S3, secure | `partition_table/partition-table.bin` | `0x10000` | `11a7a2ae94cf104d6ffec13ff1f777d9c63712a914ce409c2eb7991748a35da1` | not signed |
| S3, secure | `ota_data_initial.bin` | `0x16000` | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` | not signed |
| S3, secure | `BVCC_Quantum_Signer.bin` | `0x20000` | `d5ade70451aa0d855e1008b4a383e29aa56fcf51cba867adc581bf15c8dbfc8c` | `51d8449adf2f5623c1507b5e8fc0d0de47bf5ba172859863ed91e0331d54e650` (key 1) |
| 2.8-inch, secure | `bootloader/bootloader.bin` | `0x1000` | `c6cf937a5884916be19936d5395f85ab43026446202ca1f7a46fc2e902e97040` | `48cec13cbeb31132648178e5f6f1ae0481b3d235cd89d5d7d2e4711c8a9dda5e` (key 1) |
| 2.8-inch, secure | `partition_table/partition-table.bin` | `0x10000` | `11a7a2ae94cf104d6ffec13ff1f777d9c63712a914ce409c2eb7991748a35da1` | not signed |
| 2.8-inch, secure | `ota_data_initial.bin` | `0x16000` | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` | not signed |
| 2.8-inch, secure | `BVCC_Quantum_Signer.bin` | `0x20000` | `af8ec84eead8b55369d07364fc8522b23697b7272d1f2d943130b73ec46aa1c6` | `32c53bff28d66103026c848d43836af8f60d136f7b3f94fbae0166d8bd13fdae` (key 1) |
| S3, open | `bootloader/bootloader.bin` | `0x0` | `92b182b008e95728f79077b09a311616d5334dfb1966b9cf094b46fc49103a56` | not signed |
| S3, open | `partition_table/partition-table.bin` | `0x8000` | `148b959cbff1c38aa8e1d5c0ba9d612c54997b945e56a63f41223eef650653a1` | not signed |
| S3, open | `ota_data_initial.bin` | `0xe000` | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` | not signed |
| S3, open | `BVCC_Quantum_Signer_Open.bin` | `0x10000` | `54d54b184175970be5d659b92afa8168259475cc1fa96604ddf2f539fe3e1aa5` | `cfede21d9b15eeccff0e824877dc76cc4dbf9cec53e1bdb92a8f086016420188` (key 1) |
| 2.8-inch, open | `bootloader/bootloader.bin` | `0x1000` | `b286393dd222774d67cdadf2d1c233d6cba65e3a9bf34830937b65988a747fc4` | not signed |
| 2.8-inch, open | `partition_table/partition-table.bin` | `0x8000` | `148b959cbff1c38aa8e1d5c0ba9d612c54997b945e56a63f41223eef650653a1` | not signed |
| 2.8-inch, open | `ota_data_initial.bin` | `0xe000` | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` | not signed |
| 2.8-inch, open | `BVCC_Quantum_Signer_Open.bin` | `0x10000` | `974ba558118392fd21010c75a415c46a731a4cce307479f8bccf912baa3a17d1` | `50846b455d47f620c837aa4f0254662345501cab4d63112e332515f647a7ceef` (key 1) |

## Flash

Same offsets as the Arduino build (`flash_args`):

| | Bootloader | Partition table | OTA data | App |
| --- | --- | --- | --- | --- |
| 2.8-inch (ESP32) | `0x1000` | `0x8000` | `0xe000` | `0x10000` |
| S3 (ESP32-S3) | `0x0` | `0x8000` | `0xe000` | `0x10000` |
| S3, secure build | `0x0` | `0x10000` | `0x16000` | `0x20000` |
| 2.8-inch, secure build | `0x1000` | `0x10000` | `0x16000` | `0x20000` |

Flash the **signed** app: the board accepts updates only from firmware that carries a signature, since it trusts the keys that signed it. The first 1.4 firmware goes on over USB this way (it also brings the new bootloader with the trial boot); later versions can come through the dashboard.

NVS (`0x9000`–`0xdfff`) is not written: the vault, the PIN attempts and the contacts are kept. On the S3, put the board in download mode by hand first (hold BOOT, press RESET, release BOOT), as for the Arduino build. Flashing over USB also writes the initial OTA data: the board starts the image at `0x10000` again, whichever version an update had installed.

The secure build is installed by the dashboard's secure installation, which erases the whole flash first; the offsets are in the table above. A secured board in development mode can be flashed again over USB only with signed images, written encrypted (`esptool write-flash --encrypt`); BVCC has not needed it so far. A sealed board cannot be flashed over USB at all.
