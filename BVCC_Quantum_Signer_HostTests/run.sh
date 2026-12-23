#!/bin/sh
# Builds and runs the host tests of the firmware's src/bvcc_eth.c, bvcc_router.c, bvcc_positions.c, bvcc_aave.c, bvcc_contacts.c
# and bvcc_update.c (WSL or Linux, gcc),
# with AddressSanitizer and UndefinedBehaviorSanitizer.
set -e
cd "$(dirname "$0")"
out="${TMPDIR:-/tmp}/bvcc_test_eth"
gcc -std=c99 -Wall -Wextra -Werror -Wconversion -Wshadow -O2 \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I../BVCC_Quantum_Signer/src test_eth.c ../BVCC_Quantum_Signer/src/bvcc_eth.c ../BVCC_Quantum_Signer/src/bvcc_router.c \
  ../BVCC_Quantum_Signer/src/bvcc_positions.c ../BVCC_Quantum_Signer/src/bvcc_aave.c ../BVCC_Quantum_Signer/src/bvcc_contacts.c -o "$out"
"$out"
# Firmware updates (1.4.0): update_vectors.h, from BVCC_Quantum_Wallet_Account/tools/gen-update-vectors.mjs.
gcc -std=c99 -Wall -Wextra -Werror -Wconversion -Wshadow -O2 \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I../BVCC_Quantum_Signer/src test_update.c ../BVCC_Quantum_Signer/src/bvcc_update.c -o "${out}_update"
"${out}_update"
