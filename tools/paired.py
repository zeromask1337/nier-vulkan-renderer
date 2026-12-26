#!/usr/bin/env python3
"""Check observer frame logs against the experiment windows and resample whole pairs."""
if __name__ == "__main__":
    from pathlib import Path
    if Path(__file__).with_name("devbench_guard.py").is_file():
        from devbench_guard import require_devbench
        require_devbench()

import argparse
from bisect import bisect_right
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


def checked_windows(directory):
    """Yield the summary, complete frames and durations for each verified window."""
    frames = rows(directory / "frames.csv")
    ends = [int(r["mono_ns"]) for r in frames]
    if any(b <= a for a, b in zip(ends, ends[1:])):
        raise ValueError(f"{directory} has unordered timestamps")
    durations = [float(r["dt_ms"]) for r in frames]
    if any(not (0 < dt < math.inf) for dt in durations):
        raise ValueError(f"{directory} has invalid intervals")
    summary = rows(directory / "summary.csv")
    if not summary:
        raise ValueError("no measurements")
    for row in summary:
        start, stop = int(row["start"]), int(row["stop"])
        # End timestamps are ordered. Starts may not be, so check the
        # complete-frame rule for every candidate, including the last one.
        lo, hi = bisect_right(ends, start), bisect_right(ends, stop)
        indices = [i for i in range(lo, hi) if start < ends[i] - int(durations[i] * 1e6)]
        times = [durations[i] for i in indices]
        if len(times) != int(row["frames"]) or not times:
            raise ValueError(f"{directory} window {row['i']} does not reproduce")
        average = mean(times)
        if (abs(average-float(row["mean_ms"])) > 0.000051 or
                abs(1000/average-float(row["fps"])) > 0.00051):
            raise ValueError(f"{directory} window {row['i']} does not reproduce")
        span = [frames[i] for i in indices]
        if any(int(r["result"]) not in (0, 1000001003) for r in span):
            raise ValueError(f"{directory} has a failed presentation")
        yield row, span, times


def read(directory):
    return [(row["mode"], times) for row, _, times in checked_windows(directory)]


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
