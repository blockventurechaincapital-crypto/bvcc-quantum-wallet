# qrcodegen (vendored)

QR Code generator library (C) by Project Nayuki, MIT License (the notice is at the top of each file).

- Source: https://github.com/nayuki/QR-Code-generator, tag `v1.8.0`, files `c/qrcodegen.c` and `c/qrcodegen.h`, unmodified.
- SHA-256 of each file: `SHA256SUMS` (check with `sha256sum -c SHA256SUMS`).
- Use in the firmware: the wallet address screen (firmware 0.9.0) encodes the EIP-55 address. No heap, no I/O: the caller passes fixed buffers.
