#!/usr/bin/env python3
"""Estimates the min-entropy of the BVCC Quantum Wallet touch step with NIST SP 800-90B.

Reads the samples recorded by collect-touch.ps1 (lines "S <session> <x> <y> <z> <t_us>"),
splits them into one stream per feature, writes each stream as a binary file of symbols,
and runs the official non-IID estimator (usnistgov/SP800-90B_EntropyAssessment, ea_non_iid)
on it. The streams:

  x, y, z   least significant bits of the raw XPT2046 readings (sensor noise)
  dt        least significant bits of the microseconds between consecutive accepted samples
            of one session (timing jitter)

each at 8 and at 4 bits per symbol. The wallet hashes all features of every sample, so the
min-entropy per sample is at least that of the best single stream (the joint distribution
cannot have a likelier outcome than any of its marginals). That bound is what this reports,
per sample and per 15-second session (600 samples, the wallet's minimum), with the number of
d6 rolls it equals (log2(6) = 2.585 bits per roll).

SP 800-90B asks for at least 1,000,000 samples; with fewer the tool still runs, but the
result is only indicative. Run in WSL:

  python3 analyze-touch.py data/touch-samples.txt [--tool ~/SP800-90B_EntropyAssessment/cpp/ea_non_iid]
"""
import argparse
import math
import os
import re
import subprocess
import sys
import tempfile

LOG2_6 = math.log2(6)
SESSION_SAMPLES = 600


def load(path):
    sessions, current, key = [], [], None
    with open(path, encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("# run") or line.startswith("BVCC_TOUCH_SAMPLER"):
                if current:
                    sessions.append(current)
                current, key = [], None
                continue
            m = re.fullmatch(r"S (\d+) (\d+) (\d+) (\d+) (\d+)", line)
            if not m:
                continue
            s, x, y, z, t = (int(v) for v in m.groups())
            if key is not None and s != key:
                sessions.append(current)
                current = []
            key = s
            current.append((x, y, z, t))
    if current:
        sessions.append(current)
    return sessions


def streams(sessions):
    out = {"x": [], "y": [], "z": [], "dt": []}
    for session in sessions:
        prev_t = None
        for x, y, z, t in session:
            out["x"].append(x)
            out["y"].append(y)
            out["z"].append(z)
            if prev_t is not None and t > prev_t:
                out["dt"].append(t - prev_t)
            prev_t = t
    return out


def estimate(tool, values, bits):
    mask = (1 << bits) - 1
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
        f.write(bytes(v & mask for v in values))
        name = f.name
    try:
        run = subprocess.run([tool, name, str(bits)], capture_output=True, text=True)
    finally:
        os.unlink(name)
    text = run.stdout + run.stderr
    if "alphabet consists of 1 symbol" in text:
        return 0.0  # a constant stream, such as z on a capacitive panel (no pressure reading)
    m = re.search(r"min\(H_original, \d+ X H_bitstring\): ([0-9.]+)", text) or re.search(r"H_original: ([0-9.]+)", text)
    if not m:
        raise RuntimeError("ea_non_iid gave no estimate:\n" + text[-800:])
    return float(m.group(1))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("samples")
    ap.add_argument("--tool", default=os.path.expanduser("~/SP800-90B_EntropyAssessment/cpp/ea_non_iid"))
    args = ap.parse_args()

    sessions = load(args.samples)
    data = streams(sessions)
    n = len(data["x"])
    complete = sum(1 for s in sessions if len(s) >= SESSION_SAMPLES)
    print(f"{n} samples in {len(sessions)} sessions ({complete} with at least {SESSION_SAMPLES} samples)")
    if n < 1000:
        sys.exit("Too few samples to estimate anything; record more.")
    if n < 1_000_000:
        print(f"NOTE: SP 800-90B asks for 1,000,000 samples; with {n} the estimates are indicative only.")

    results = {}
    for bits in (8, 4):
        for name in ("x", "y", "z", "dt"):
            h = estimate(args.tool, data[name], bits)
            results[(name, bits)] = h
            print(f"  {name:>2} low {bits} bits: {h:.4f} bits/sample (of {bits})")

    (best_name, best_bits), best = max(results.items(), key=lambda kv: kv[1])
    per_session = best * SESSION_SAMPLES
    print()
    print(f"Lower bound per sample (best single stream, {best_name} low {best_bits} bits): {best:.4f} bits")
    print(f"Per 15 s session ({SESSION_SAMPLES} samples): {per_session:.1f} bits = {per_session / LOG2_6:.1f} d6 rolls")
    print("Caveat: consecutive samples come from one continuous movement; ea_non_iid's predictors")
    print("account for that dependence within each stream, not across features.")


if __name__ == "__main__":
    main()
