#!/usr/bin/env python3
"""Measure a fresh uncapped game process using the observer and NVML sampler."""
import argparse
import csv
from pathlib import Path
from statistics import mean, median
import subprocess
import sys
import time

import paired

SAMPLER = Path(__file__).resolve().parents[2] / "lighting" / "tools" / "bench" / "gpu.py"
FIELDS = ["i", "mode", "start", "stop", "frames", "mean_ms", "fps", "median_ms",
          "p99_ms", "indexed", "draws", "passes", "pipelines", "MHz", "GPU", "C", "W"]


def sample(observer, out, seconds, settle, count):
    intervals = []
    with (out / "summary.csv").open("x", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(FIELDS)
        for i in range(count):
            time.sleep(settle)
            start = time.monotonic_ns()
            time.sleep(seconds)
            stop = time.monotonic_ns()
            time.sleep(.6)  # observer flushes each 16 frames
            all_rows = paired.rows(observer)
            if not all_rows or int(all_rows[-1]["mono_ns"]) < stop:
                raise RuntimeError("Wait for a live observer with completed frames")
            frames = [r for r in all_rows
                      if start < int(r["mono_ns"]) - int(1e6*float(r["dt_ms"]))
                      and int(r["mono_ns"]) <= stop]
            gpu = [r for r in paired.rows(out / "gpu.csv") if start < int(r["mono_ns"]) <= stop]
            if len(frames) < 20 or not gpu:
                raise ValueError("Insufficient frames or NVML samples")

            def average(rows, key):
                return round(mean(float(row[key]) for row in rows), 4)

            values = [float(r["dt_ms"]) for r in frames]
            writer.writerow([i, 1, start, stop, len(frames), round(mean(values), 4),
                             round(1000/mean(values), 3), round(median(values), 4),
                             round(paired.percentile(values, .99), 4),
                             *(average(frames, k) for k in ("indexed", "draws", "passes")),
                             sum(int(r["pipelines"]) for r in frames),
                             *(average(gpu, k) for k in ("core_mhz", "gpu_pct", "temp_c", "power_w"))])
            stream.flush()
            intervals.append((start, stop))
            print(f"Window {i+1}  {len(frames)} frames  {1000/mean(values):.3f} FPS", flush=True)

    with (out / "frames.csv").open("x", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=all_rows[0].keys())
        writer.writeheader()
        writer.writerows(r for r in all_rows if intervals[0][0] <= int(r["mono_ns"]) <= intervals[-1][1])
    paired.describe(paired.read(out), out.name, None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observer", type=Path, help="frames-<game PID>.csv from the observer")
    parser.add_argument("output", type=Path, help="a new trial directory")
    parser.add_argument("--route", action="store_true", help="one 19.8 s window instead of three 3.9 s windows")
    args = parser.parse_args()
    if not args.observer.is_file() or not SAMPLER.is_file():
        parser.error("Missing observer CSV or validation kit sampler")
    args.output.mkdir()
    with (args.output / "gpu.csv").open("x") as stream:
        gpu = subprocess.Popen([sys.executable, "-Bu", SAMPLER], stdout=stream)
        try:
            settings = (19.8, .55, 1) if args.route else (3.9, 1.4, 3)
            sample(args.observer, args.output, *settings)
        finally:
            gpu.terminate()
            gpu.wait()


if __name__ == "__main__":
    main()
