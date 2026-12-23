# BVCC Brand — the logo on the device

`gen-brand.py` turns the original BVCC Wallet logo (`source/bvcc_w.png`, 1254 × 1254, gold on transparent) into the images the firmware draws, `../BVCC_Quantum_Signer/src/bvcc_brand.h`, and the previews in `preview/`.

Each image is a 4-bit alpha mask averaged from the original at the exact size the board shows it, so its edges are smooth, and the firmware draws it in one colour:

| Image | 2.8-inch board | ESP32-S3 (its own pixels) | Part of the logo |
| --- | --- | --- | --- |
| `LOGO` (start screen) | 240 × 149 | 322 × 199 | whole |
| `SAVER` (lock screen) | 120 × 75 | 180 × 112 | whole |
| `ICON` (header) | 30 × 29 | 45 × 39 | the wallet, without the letters |
| `RAIN` (lock screen rain) | 12 × 12 | 18 × 18 | the wallet, without the letters |

The S3 shows the 320 × 240 layout 1.5 times wider and 4/3 taller, so its logo and icon keep the logo's true proportions inside the same boxes. Both lock screens bounce the gold logo over columns of the wallet falling in dark grey (`../BVCC_Quantum_Signer/vault_ui.h`); `preview/s3-lock.png` shows one frame of the S3's.

```bash
python3 gen-brand.py   # Pillow
```

The BVCC logo is the project's own mark.
