# BVCC hardware RNG benchmark

A diagnostic sketch and a Python host tool that capture the ESP32's hardware random number generator on the wallet board and run statistical checks on it. The sketch has no wallet functions, writes nothing to flash and changes no eFuse; it is only for measuring. Never use its output as a seed.

The wallet firmware enables the RNG's entropy source at start-up and keeps it on (`bootloader_random_enable()`, mode **ALWAYS**). The sketch can capture in three modes to compare:

| Mode | Entropy source |
| --- | --- |
| `OFF` | disabled |
| `ON` | enabled and disabled again for every 32-byte block |
| `ALWAYS` | enabled from start-up and through the whole capture (what the wallet does) |

## Run it

1. Flash `BVCC_RNG_Benchmark/BVCC_RNG_Benchmark.ino` with the same board settings as the wallet, including **Erase All Flash Before Sketch Upload: Disabled** (see [Install the firmware](../README.md#install-the-firmware); `build_opt.h` is not needed here). It replaces the wallet firmware but leaves the wallet's encrypted vault in NVS untouched. Flash the wallet back afterwards, again with erasing disabled.
2. Close the Serial Monitor, then on the computer:
   ```bash
   python -m pip install -r requirements.txt
   python test_host.py                                   # tests of the host tool, no board needed
   python benchmark.py capture --port COM3 --mode ALWAYS --blocks 49024
   ```
   Use the board's port (`COM3`, `/dev/ttyUSB0`, …). The link runs at 460,800 baud. Each capture goes to a new `results/<timestamp>/` folder: the raw `.bin`, `capture.json` (transfer and timing) and `analysis.json` (statistics).
3. `python benchmark.py capture --mode all --blocks 1000` compares the three modes; `python benchmark.py analyze <file.bin> …` re-runs the statistics on a capture.

`results/` holds the analyses of the captures made for the project on 2026-12-06 (the raw `.bin` files are not included; they are 9.4 MB and can be captured again). [`docs/entropy.md`](../docs/entropy.md) summarises them.

## What the statistics can and cannot show

The checks are bit frequency, byte χ², Shannon entropy per byte, repeated 32-byte blocks, the longest run of equal bits and correlation at several lags. They detect a broken or stuck generator. They do not measure min-entropy: the ESP32 post-processes its RNG output, so even the `OFF` mode passes them. That is why the wallet does not rely on the hardware RNG alone (see [`docs/entropy.md`](../docs/entropy.md)).
