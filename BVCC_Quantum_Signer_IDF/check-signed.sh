#!/usr/bin/env bash
# Checks a signed BVCC firmware file against the image built from the source, with Espressif's own espsecure:
#  - the signed file is the unsigned image followed by one 4096-byte signature sector, nothing else changed;
#  - espsecure verifies every signature block with the public key the block carries;
#  - espsecure's digest of each of those keys is the expected one, in the expected order.
# Usage: bash check-signed.sh <unsigned image> <signed file> <key digest>...
#   (a digest is 64 hex characters, spaces allowed if quoted; give the keys in the order of the blocks)
# Needs ESP-IDF (IDF_PATH, default ~/esp/esp-idf) for espsecure and its Python packages.
set -eu
[ $# -ge 3 ] || { echo "Usage: bash check-signed.sh <unsigned image> <signed file> <key digest>..."; exit 2; }
U=$1; S=$2; shift 2
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" > /dev/null 2>&1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ul=$(stat -c %s "$U")
[ "$(stat -c %s "$S")" -eq $((ul + 4096)) ] || { echo "FAIL: $S is not $U plus one 4096-byte signature sector"; exit 1; }
cmp -s -n "$ul" "$U" "$S" || { echo "FAIL: the image part of $S differs from $U"; exit 1; }
# Each block's public key (n, e) as a PEM file, for espsecure.
python3 - "$S" "$T" "$ul" <<'P'
import sys, struct
from cryptography.hazmat.primitives.asymmetric.rsa import RSAPublicNumbers
from cryptography.hazmat.primitives import serialization
path, out, offset = sys.argv[1], sys.argv[2], int(sys.argv[3])
sector = open(path, "rb").read()[offset:]
count = 0
while count < 3 and sector[count * 1216:count * 1216 + 2] == b"\xe7\x02":
    block = sector[count * 1216:(count + 1) * 1216]
    n = int.from_bytes(block[36:420], "little")
    e = struct.unpack("<I", block[420:424])[0]
    pem = RSAPublicNumbers(e, n).public_key().public_bytes(serialization.Encoding.PEM,
                                                           serialization.PublicFormat.SubjectPublicKeyInfo)
    open(f"{out}/k{count}.pem", "wb").write(pem)
    count += 1
open(f"{out}/count", "w").write(str(count))
P
c=$(cat "$T/count")
[ "$c" -eq $# ] || { echo "FAIL: $c signature block(s), $# expected"; exit 1; }
i=0
for want in "$@"; do
  want=$(echo "$want" | tr -d ' ' | tr 'A-F' 'a-f')
  espsecure verify-signature --version 2 --keyfile "$T/k$i.pem" "$S" > "$T/v.log" 2>&1 \
    || { cat "$T/v.log"; echo "FAIL: block $i does not verify"; exit 1; }
  espsecure digest-sbv2-public-key --keyfile "$T/k$i.pem" --output "$T/d$i.bin" > /dev/null 2>&1
  got=$(od -An -tx1 -v "$T/d$i.bin" | tr -d ' \n')
  [ "$got" = "$want" ] || { echo "FAIL: block $i is signed by key $got"; exit 1; }
  echo "block $i: valid, key $got"
  i=$((i + 1))
done
echo "OK: $S = $U + $# valid signature block(s) by the expected keys (SHA-256 $(sha256sum "$S" | cut -d' ' -f1))"
