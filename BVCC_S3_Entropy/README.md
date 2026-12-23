# BVCC S3 entropy test

A measurement-only test of the two entropy inputs that change on the ESP32-S3 3.5-inch board: the chip's hardware RNG and its capacitive touchscreen. The dice are the same on every board.

| File | What it is |
| --- | --- |
| `BVCC_S3_Entropy/BVCC_S3_Entropy.ino` | Measurement-only sketch: no key, no vault, no NVS access, no Wi-Fi or Bluetooth. `RNG <k>` streams block `k` of `esp_fill_random` output (32 KiB) with the entropy source on from startup, as in the wallet. `TOUCH <n>` shows the wallet's capture box and streams every sample the wallet's touch step would accept on this board, in the format of `../BVCC_Touch_Entropy`. Its `src/` holds copies of the firmware's board and display files. |
| `medir-entropia-s3.ps1` | Windows PowerShell recorder: 31 RNG blocks (1,015,808 bytes, sequence-checked, bad blocks requested again), then 10 touch sessions, to `data/rng-<stamp>.txt` and `data/touch-<stamp>.txt`. |
| `analyze-rng.py` | Output checks of the RNG (byte χ², monobit, serial correlation, repeated or constant blocks, compression) and NIST SP 800-90B's IID test suite (`ea_iid`). |

The recorded bytes are published test data: they must never be used as a seed.

## Procedure

1. Build the sketch for **ESP32S3 Dev Module** with the firmware's S3 settings, except **USB Mode: Hardware CDC and JTAG**, and **Erase All Flash Before Sketch Upload: Disabled**, so that a wallet's encrypted vault stays in flash:
   ```bash
   arduino-cli compile --fqbn "esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,FlashMode=qio,USBMode=hwcdc,CDCOnBoot=cdc,PartitionScheme=default,CPUFreq=240,EraseFlash=none" BVCC_S3_Entropy
   ```
2. Upload it (hold BOOT, press and release RESET, release BOOT), close the Serial Monitor and run `powershell -NoProfile -ExecutionPolicy Bypass -File medir-entropia-s3.ps1 -Port COM5`. Move a finger inside the box when the screen asks.
3. In WSL or Linux: `python3 -I analyze-rng.py data/rng-<stamp>.txt` and `python3 -I ../BVCC_Touch_Entropy/analyze-touch.py data/touch-<stamp>.txt`. Both use the NIST tools from [usnistgov/SP800-90B_EntropyAssessment](https://github.com/usnistgov/SP800-90B_EntropyAssessment), built from source.
4. Flash the wallet firmware back.

The results of the development board are in `../docs/entropy.md`.
