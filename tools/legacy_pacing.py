#!/usr/bin/env python3
"""Locate missed 120 FPS deadlines within the southern moving trials."""
from itertools import groupby
from pathlib import Path
from statistics import mean, median
import csv
import sys
import paired

RESULTS = Path(__file__).resolve().parents[1] / "results"
LIMIT = 1000 / 120


def analyze(name, writer):
    d = RESULTS / name
    (_, intervals), = paired.read(d)
    row, = paired.rows(d / "summary.csv")
    start, stop = int(row["start"]), int(row["stop"])
    frames = [r for r in paired.rows(d / "frames.csv")
              if start < int(r["mono_ns"]) - int(float(r["dt_ms"]) * 1e6)
              and int(r["mono_ns"]) <= stop]
    if [float(r["dt_ms"]) for r in frames] != intervals:
        raise ValueError(f"{name} frame selection changed")
    camera = paired.rows(d / "camera.csv")
    first = int(camera[0]["frame"])
    if any(int(r["frame"]) != first + 10*i for i, r in enumerate(camera)):
        raise ValueError(f"{name} inconsistent camera sample spacing")
    # Use the nearest ten-frame camera sample for approximate coordinates.
    # This is a location hint. Camera and observer hooks have different stages.
    def position(r):
        i = (int(r["frame"]) - first + 5) // 10
        if not 0 <= i < len(camera):
            raise ValueError(f"{name} no camera sample")
        return [round(float(camera[i][a]), 1) for a in ("x", "z")]
    def one(label, rows):
        ms = [float(r["dt_ms"]) for r in rows]
        over = [v > LIMIT for v in ms]
        streak = max((sum(1 for _ in g) for k,g in groupby(over) if k), default=0)
        writer.writerow([name, label, len(ms), sum(over), streak,
                         round(1000/mean(ms),2), round(paired.percentile(ms,.99),3),
                         round(max(ms),3), round(median(float(r["present_ms"]) for r in rows),3),
                         round(mean(int(r["indexed"]) for r in rows)),
                         sum(int(r["pipelines"]) for r in rows),
                         sum(int(r["pipelines"]) > 0 and late for r,late in zip(rows,over)),
                         *position(rows[0]), *position(rows[-1])])
    one("total",frames)
    for i, span in groupby(frames, key=lambda r:(int(r["mono_ns"])-start)//1_000_000_000):
        one(i, list(span))


if __name__ == "__main__":
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["trial","second","frames","late","longest_late_streak","fps",
                     "p99_ms","worst_ms","median_present_ms","mean_indexed","pipelines",
                     "late_with_pipeline","start_x","start_z","end_x","end_z"])
    for name in ("v188move","v193Bmove"):
        analyze(name, writer)
