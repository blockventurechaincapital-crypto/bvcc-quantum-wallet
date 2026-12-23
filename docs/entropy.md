# Where the key comes from

The device's ML-DSA-65 key comes from one 32-byte seed ξ, through FIPS 204 `ML-DSA.KeyGen_internal(ξ)`. The same 32 bytes are the BIP-39 entropy of the 24 recovery words, so the words give back exactly the same key, on this board or any other.

## How the seed is made

`BVCC_Quantum_Signer/src/bvcc_entropy.cpp` mixes three inputs with SHA-256:

| Input | What it is |
| --- | --- |
| `hw` | 32 bytes from the ESP32 hardware RNG, with its entropy source on from start-up (`bootloader_random_enable()`). Every 32-byte block is checked: a constant block, or a block equal to the previous one, stops key creation with an RNG fault. |
| `dice` | 100 rolls of one six-sided die, typed on the touchscreen (each 1 to 6). By themselves they carry log2(6^100) ≈ 258.5 bits, more than the 256-bit seed. |
| `touch` | 15 seconds of finger movement, at least 600 samples: `SHA-256("BVCC-TOUCH-v1" ‖ samples)`, each sample its x, y, pressure and time. |

```text
commitment = SHA-256("BVCC-COMMIT-v1" ‖ hw)              shown before the first roll
seed       = SHA-256("BVCC-ENTROPY-v1" ‖ hw ‖ dice ‖ touch)
words      = BIP-39 English encoding of seed               (24 words)
key        = ML-DSA-65 KeyGen_internal(seed)
```

- **The dice alone are enough.** The seed is unpredictable as long as one input is, and 100 honest rolls exceed 256 bits. A weak or broken hardware RNG does not weaken the key if the dice are rolled fairly.
- **The hardware input is fixed before the dice.** The device shows the commitment before the first roll, so `hw` cannot be changed afterwards to depend on the rolls.
- **The touch step is not credited.** It is mixed in, but the design counts no entropy for it. A first, indicative measurement on the ESP32-S3 board is below; it is far from the million samples SP 800-90B asks for, so the credit stays at zero.

## Checking the mix on the device (audit mode)

A firmware built with `-DBVCC_AUDIT_MODE=1` adds **HOLD DISCARD** after the 24 words: it deletes the new identity and sends `hw`, the dice and the touch digest over USB. `BVCC_Quantum_Wallet_Account/tools/verify-audit.mjs` then recomputes the commitment, the seed and the 24 words from them and compares them with what the device showed. An audit run was made on 2026-12-08 and every check matched. Its log is not published because it contains the 24 words of the discarded identity. A discarded identity is test data and must never hold funds. Release builds have audit mode off.

## Hardware RNG tests

`BVCC_Hardware_Entropy_Benchmark` captured the ESP32 RNG of the development board on 2026-12-06, in the mode the wallet uses (`ALWAYS`): six captures of 49,024 blocks (1,568,768 bytes, 12.5 million bits) each.

| Capture | Ones | Byte χ² p-value | Shannon entropy (bits/byte) | Repeated 32-byte blocks | Longest run of equal bits | Largest byte correlation (lags 1–256) |
| --- | --- | --- | --- | --- | --- | --- |
| 095037 | 49.968 % | 0.020 | 7.99986 | 0 | 22 | 0.0019 |
| 095413 | 50.015 % | 0.351 | 7.99988 | 0 | 21 | 0.0020 |
| 095514 | 50.004 % | 0.129 | 7.99987 | 0 | 23 | 0.0027 |
| 095617 | 49.997 % | 0.830 | 7.99989 | 0 | 30 | 0.0014 |
| 095723 | 50.013 % | 0.167 | 7.99987 | 0 | 23 | 0.0011 |
| 095827 | 49.998 % | 0.613 | 7.99989 | 0 | 26 | 0.0014 |

The board produced about 157 KB/s (203 µs per 32-byte block). A shorter comparison run (1,000 blocks per mode) gave 50.011 %, 50.101 % and 49.962 % ones for `OFF`, `ON` and `ALWAYS`, all with χ² p-values between 0.17 and 0.88. The full analyses are in `BVCC_Hardware_Entropy_Benchmark/results/`.

**What this shows.** The output is consistent with uniform random bytes and has no stuck values or repeats. One p-value of 0.020 among six is within what chance gives (about a one-in-four chance that at least one of six falls under 0.05).

**What it does not show.** These tests cannot measure how much real entropy the RNG has. The ESP32 post-processes its RNG output, so it looks uniform even with the entropy source off, as the `OFF` row shows. This is the reason the seed does not depend on the hardware RNG alone.

## ESP32-S3 board (2026-12-16)

`BVCC_S3_Entropy` recorded the S3's hardware RNG, with the entropy source on from startup as in the wallet, and its touchscreen.

**Hardware RNG**, 1,015,808 bytes (31 blocks of 32 KiB):

| Check | Result |
| --- | --- |
| Byte χ² (255 degrees of freedom) | 219 |
| Monobit z-score | 0.13 |
| Serial correlation of bytes | −0.002 |
| Repeated or constant 32-byte blocks | none |
| Compression (zlib, xz) | none: the data is incompressible |
| NIST SP 800-90B IID tests (`ea_iid`) | all passed |
| `ea_iid` initial entropy estimate | 7.891 bits per byte (the same tool gives 7.887 for the computer's `os.urandom`) |

The same caveat applies as above: the chip conditions its noise before software can read it, so these are output checks, not a measurement of the noise source.

**Touch**, 6,000 samples in 10 sessions (indicative, `ea_non_iid` per feature stream):

| Stream | Min-entropy per sample |
| --- | --- |
| Time between samples, low 8 bits | 4.06 bits (median gap 26.0 ms) |
| x, low 8 bits | 1.07 bits |
| y, low 8 bits | 0.63 bits |
| Pressure | 0 bits: the capacitive controller always reports the same value |

The best single stream gives a lower bound of about 4 bits per sample. With 6,000 samples this is an indication, not a validation, and the design still credits the touch step with nothing.
