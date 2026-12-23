#!/bin/sh
# Runs the firmware's review (src/bvcc_eth.c, bvcc_router.c, bvcc_positions.c, bvcc_aave.c, bvcc_contacts.c) and eth.js on the same
# requests, real Uniswap swap and position calls, real Aave calls and random mutations of them, and fails on any difference in status, screen
# text or logo. With AddressSanitizer and UndefinedBehaviorSanitizer.
#   sh compare.sh [seed] [mutations]      (after `npm ci --ignore-scripts` in BVCC_Quantum_Wallet_Web)
set -e
cd "$(dirname "$0")"
dir="${TMPDIR:-/tmp}/bvcc_compare"
mkdir -p "$dir"
gcc -std=c99 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I../BVCC_Quantum_Signer/src screens.c ../BVCC_Quantum_Signer/src/bvcc_eth.c ../BVCC_Quantum_Signer/src/bvcc_router.c \
  ../BVCC_Quantum_Signer/src/bvcc_positions.c ../BVCC_Quantum_Signer/src/bvcc_aave.c ../BVCC_Quantum_Signer/src/bvcc_contacts.c -o "$dir/screens"
node ../BVCC_Quantum_Wallet_Account/tools/compare-firmware.mjs "$dir" "${1:-1}" "${2:-20000}"
"$dir/screens" < "$dir/requests.txt" > "$dir/firmware.txt"
if cmp -s "$dir/expected.txt" "$dir/firmware.txt"; then
  echo "firmware and eth.js agree on every request"
else
  diff "$dir/expected.txt" "$dir/firmware.txt" | head -20
  echo "DIFFERENCES"
  exit 1
fi
