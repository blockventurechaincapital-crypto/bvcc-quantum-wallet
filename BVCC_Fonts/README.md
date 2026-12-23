# BVCC fonts

`gen-s3-fonts.py` generates `../BVCC_Quantum_Signer/src/bvcc_s3_fonts.h`, the text font of the ESP32-S3 3.5-inch board, and with `--board cyd` `../BVCC_Quantum_Signer/src/bvcc_cyd_fonts.h`, the same lettering for the 2.8-inch board in its own 6s × 8s cells (since firmware 1.3.6).

The firmware lays out its screens for 320 × 240 with the classic 6 × 8 Adafruit text cell (sizes 1, 2 and 3). The S3 draws those screens at the panel's 480 × 320, so a size-`s` cell becomes 9s × 32s/3 pixels there. The script renders **DejaVu Sans Mono Bold** into exactly those cells, with 4-bit anti-aliased coverage, the baseline where the classic font has it, and a horizontal stretch that fills the wider cell. Printable ASCII only.

```bash
pip install pillow
python3 gen-s3-fonts.py --board cyd    # the 2.8-inch board's font
python3 gen-s3-fonts.py --font /usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf \
                        --out ../BVCC_Quantum_Signer/src/bvcc_s3_fonts.h --preview preview.png
```

On Debian or Ubuntu the font comes with the `fonts-dejavu-core` package. The header records the SHA-256 of the font file it was made from. DejaVu fonts are under the Bitstream Vera license with DejaVu changes in the public domain; see `../THIRD_PARTY_NOTICES.md`.
