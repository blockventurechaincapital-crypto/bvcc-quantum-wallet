# BVCC touch entropy measurement (NIST SP 800-90B)

The firmware creates an identity from three inputs mixed with SHA-256: the ESP32 hardware RNG, 100 rolls of a d6 (about 258 bits by themselves) and 15 seconds of finger movement on the touchscreen. The dice and the RNG are what the design relies on. The touch step is not credited with any entropy until it is measured, and this folder measures it.

| File | What it is |
|---|---|
| `BVCC_Touch_Sampler/BVCC_Touch_Sampler.ino` | Measurement-only sketch. It streams every touch sample that the wallet's touch step would accept: same pins, mapping, capture box, raw ranges, 20 ms minimum gap, 50 ms active-time rule and 25 ms loop. It has no key, no vault and no NVS access. |
| `collect-touch.ps1` | Windows PowerShell recorder. Appends the sampler's lines to `data\touch-samples.txt`. |
| `analyze-touch.py` | Runs the official NIST non-IID estimator (`ea_non_iid` from [usnistgov/SP800-90B_EntropyAssessment](https://github.com/usnistgov/SP800-90B_EntropyAssessment), built from source; measured with commit `87c104d`) on one stream per feature. The streams are the low 8 and 4 bits of the raw x, y and pressure readings, and of the microseconds between samples. |

## Procedure

1. In Arduino IDE, check that **Tools → Erase All Flash Before Sketch Upload** is **Disabled**. Then flash `BVCC_Touch_Sampler`. The wallet's encrypted vault stays in flash.
2. Close the Serial Monitor and run `powershell -ExecutionPolicy Bypass -File collect-touch.ps1 -Port COM3`.
3. Move the finger inside the box as you would when creating a wallet, in many sessions. Each session ends after 15 s of movement. More samples give better estimates: SP 800-90B asks for 1,000,000, which is hours of movement. About 20 minutes gives an indicative figure.
4. Stop with Ctrl+C, then flash the wallet firmware back.
5. In WSL, run `python3 analyze-touch.py data/touch-samples.txt`.

The ESP32-S3 board is measured with `../BVCC_S3_Entropy`, which records its touch samples in the same format; `analyze-touch.py` reads both. A stream that never changes (the S3's capacitive controller reports a constant pressure) counts as 0 bits.

## Reading the result

The wallet hashes every feature of every sample. The min-entropy of a sample is therefore at least that of its best single feature stream, since a joint distribution has no likelier outcome than any of its marginals. The script reports that lower bound:
- per sample;
- per session of 600 samples, the wallet's minimum;
- as an equivalent number of d6 rolls (2.585 bits each).

**Limits.**
- With fewer than 1,000,000 samples the estimate is indicative, not a validation.
- The estimators account for dependence within each stream, not across features.
- The result describes this board, this sensor and this person's movement.
