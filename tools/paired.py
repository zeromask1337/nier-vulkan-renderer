#!/usr/bin/env python3
"""Check observer frame logs against the experiment windows and resample whole pairs."""
if __name__ == "__main__":
    from pathlib import Path
    if Path(__file__).with_name("devbench_guard.py").is_file():
        from devbench_guard import require_devbench
        require_devbench()

import argparse
import csv
import gzip
from pathlib import Path
import math
import random
from statistics import mean, median
import sys


def rows(path):
    if path.exists():
        with path.open(newline="") as src:
            return list(csv.DictReader(src))
    with gzip.open(str(path) + ".gz", "rt", newline="") as src:
        return list(csv.DictReader(src))


def percentile(values, fraction):
    a = sorted(values)
    return a[min(len(a)-1, int(fraction*len(a)))]


def read(directory):
    frames = rows(directory / "frames.csv")
    if any(int(b["mono_ns"]) <= int(a["mono_ns"]) for a, b in zip(frames, frames[1:])):
        raise ValueError(f"{directory} has unordered timestamps")
    if any(not (0 < float(r["dt_ms"]) < math.inf) for r in frames):
        raise ValueError(f"{directory} has invalid intervals")
    windows = []
    for row in rows(directory / "summary.csv"):
        start, stop = int(row["start"]), int(row["stop"])
        span = [r for r in frames if start < int(r["mono_ns"])-int(float(r["dt_ms"])*1e6)
                and int(r["mono_ns"]) <= stop]
        times = [float(r["dt_ms"]) for r in span]
        if (len(times) != int(row["frames"]) or not times or
            abs(mean(times)-float(row["mean_ms"])) > 0.000051 or
            abs(1000/mean(times)-float(row["fps"])) > 0.00051):
            raise ValueError(f"{directory} window {row['i']} does not reproduce")
        if any(int(r["result"]) not in (0, 1000001003) for r in span):
            raise ValueError(f"{directory} has a failed presentation")
        windows.append((row["mode"], times))
    if not windows:
        raise ValueError("no measurements")
    return windows


def describe(windows, tag, paired):
    for mode in sorted({k for k, _ in windows}, key=lambda k: (len(k), k)):
        s = [win for k, win in windows if k == mode]
        ms = [v for win in s for v in win]
        print(f"{tag} mode {mode}   {len(s)} windows   {len(ms)} frames   "
              f"{1000/mean(ms):.3f} FPS   {mean(ms):.4f} ms   "
              f"median {median(ms):.4f} ms   p99 {percentile(ms,.99):.4f} ms")
    if paired is None:
        return
    a, b = paired
    if a == b or len(windows) % 2:
        raise ValueError("use complete A/B pairs")
    deltas = []
    for i in range(0, len(windows), 2):
        couple = dict(windows[i:i+2])
        if set(couple) != {a, b}:
            raise ValueError(f"mismatched controls at pair {i//2}")
        deltas.append(mean(couple[a])-mean(couple[b]))
    rng = random.Random(524220)
    samples = [sum(rng.choices(deltas, k=len(deltas)))/len(deltas) for _ in range(20000)]
    print(f"{a} to {b}   {sum(v>0 for v in deltas)}/{len(deltas)} faster pairs   "
          f"{mean(deltas):+.4f} ms saved   paired bootstrap 95% interval "
          f"[{percentile(samples,.025):+.4f}, {percentile(samples,.975):+.4f}] ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--paired", nargs=2, metavar=("BEFORE", "AFTER"))
    parser.add_argument("--start", type=int, default=0, help="first zero-based window")
    parser.add_argument("--stop", type=int, help="exclusive final window")
    args = parser.parse_args()
    w = read(args.directory)
    if not 0 <= args.start < (len(w) if args.stop is None else args.stop) <= len(w):
        parser.error("invalid window interval")
    describe(w[args.start:args.stop], args.directory.name, args.paired)


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError) as err:
        sys.exit(str(err))
