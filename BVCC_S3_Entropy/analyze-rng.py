#!/usr/bin/env python3
"""Checks the ESP32-S3 hardware RNG output recorded by medir-entropia-s3.ps1.

The file holds hex lines of 32 bytes from esp_fill_random, with the entropy source on from
startup as in the wallet. These are output checks of the RNG, not a measurement of its noise
source: the chip conditions the noise before software can read it. They catch the failures
that matter for a wallet (a stuck or repeating generator, a biased or correlated output,
compressible data), and run NIST SP 800-90B's IID test suite (ea_iid) on the bytes.

  python3 analyze-rng.py data/rng-<stamp>.txt [--tool ~/SP800-90B_EntropyAssessment/cpp/ea_iid]
"""
import argparse
import collections
import lzma
import math
import os
import re
import subprocess
import sys
import tempfile
import zlib


def load(path):
    out = bytearray()
    with open(path, encoding="ascii", errors="replace") as f:
        for n, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if not re.fullmatch(r"[0-9a-f]{64}", line):
                sys.exit(f"line {n}: not 64 hex digits")
            out += bytes.fromhex(line)
    return bytes(out)


def checks(data):
    n = len(data)
    counts = collections.Counter(data)
    expected = n / 256
    chi2 = sum((counts.get(v, 0) - expected) ** 2 / expected for v in range(256))
    # chi-square with 255 degrees of freedom: mean 255, sd ~22.6; 99.9% bounds about 190..330
    ones = sum(bin(b).count("1") for b in data)
    bits = 8 * n
    monobit_z = (ones - bits / 2) / math.sqrt(bits / 4)
    mean = sum(data) / n
    num = sum((data[i] - mean) * (data[i + 1] - mean) for i in range(n - 1))
    den = sum((b - mean) ** 2 for b in data)
    serial = num / den
    blocks = [data[i:i + 32] for i in range(0, n - n % 32, 32)]
    repeated = len(blocks) - len(set(blocks))
    constant = sum(1 for b in blocks if len(set(b)) == 1)
    most = max(counts.values()) / n
    return {
        "bytes": n,
        "chi2 (255 df, 99.9% range ~190..330)": round(chi2, 1),
        "monobit z (|z| < 3.3)": round(monobit_z, 2),
        "mean byte (127.5)": round(mean, 3),
        "serial correlation (|r| < 0.004)": round(serial, 5),
        "most common byte share (1/256 = 0.0039)": round(most, 5),
        "Shannon entropy bits/byte (8)": round(-sum(c / n * math.log2(c / n) for c in counts.values()), 5),
        "zlib ratio (>= 1.0)": round(len(zlib.compress(data, 9)) / n, 4),
        "xz ratio (>= 1.0)": round(len(lzma.compress(data, preset=9)) / n, 4),
        "repeated 32-byte blocks (0)": repeated,
        "constant 32-byte blocks (0)": constant,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--tool", default=os.path.expanduser("~/SP800-90B_EntropyAssessment/cpp/ea_iid"))
    ap.add_argument("--no-nist", action="store_true")
    a = ap.parse_args()
    data = load(a.file)
    print(f"{a.file}: {len(data)} bytes")
    for k, v in checks(data).items():
        print(f"  {k}: {v}")
    if a.no_nist:
        return
    if not os.path.exists(a.tool):
        sys.exit(f"NIST tool not found: {a.tool}")
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "rng.bin")
        with open(path, "wb") as f:
            f.write(data[:1000000])
        r = subprocess.run([a.tool, "-i", "-a", "-v", path, "8"], capture_output=True, text=True)
    keep = [l for l in r.stdout.splitlines()
            if "of Permutation test rounds" not in l and re.search(r"H_original|H_bitstring|min\(H|\*\* (Passed|Failed)|\*", l)]
    print("NIST SP 800-90B ea_iid (first 1,000,000 bytes, 8 bits per symbol; 8 is the maximum):")
    for l in keep:
        print("  " + l.strip())
    if r.returncode != 0:
        print(r.stderr.strip()[-800:])


if __name__ == "__main__":
    main()
