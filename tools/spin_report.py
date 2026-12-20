#!/usr/bin/env python3
"""Check profile accounting and join presentation timestamps to sampled spin activity.

Only v211Scan, v212Scan and v214Scan split individual instructions within this code region.
The join is coarse (50 ms). Includes every walk, even a route mismatch. Adjacent
frames in the same bin are correlated. Never interpret rates as a causal effect.
"""
import argparse
from collections import Counter
from pathlib import Path
from statistics import median
from pacing import BUDGET, rows, check, metrics

ROOT = Path(__file__).resolve().parents[1] / "results"
BIN = 50_000_000
# Three instructions (pause, decrement, branch). Exclude the return at +0x7.
LOOP = {0xa7e5e0, 0xa7e5e2, 0xa7e5e5}


def aggregate(folder):
    tasks = rows(folder / "tasks.csv")
    samples = Counter({int(x["id"]): int(x["samples"]) for x in tasks})
    check(len(tasks) == len(samples) > 0, "duplicate task or empty scan")
    modules, game, profile, spin = (Counter() for _ in range(4))
    for row in rows(folder / "modules.csv"):
        key, count = int(row["id"]), int(row["samples"])
        check(key in samples and count > 0, "bad module")
        modules[key] += count
        if row["module"] == "game":
            game[key] += count
    check(modules == samples, "module total mismatch")
    for row in rows(folder / "hot.csv"):
        key, count = int(row["id"]), int(row["samples"])
        address = int(row["game_rva_block"])
        check(key in game and count > 0, "bad game count")
        profile[key] += count
        if address in LOOP:
            spin[int(row["bin_50ms"])] += count
    check(game == profile, "game total mismatch")
    check(spin, "missing fine-grained bins")
    for t in tasks:
        check(int(t["first_ns"]) <= int(t["last_ns"]), "negative lifetime")
        check(int(t["invalid"]) == int(t["nonuser"]), "unexpected rejected record")
        check(not any(int(t[k]) for k in ("throttled","lost","other_id","retrograde")),
              "incomplete event stream")
    return tasks, sum(samples.values()), sum(game.values()), spin


def join(trial, spin, bursts, lo, hi):
    meta, = rows(trial / "summary.csv")
    start, stop = int(meta["start"]), int(meta["stop"])
    total = 0
    for frame in rows(trial / "frames.csv"):
        end, ms = int(frame["mono_ns"]), float(frame["dt_ms"])
        if start < end - int(ms * 1e6) and end <= stop:
            total += 1
            # Keep complete 50 ms bins only. A long approach can run beyond
            # the fixed observation period, which is not evidence of idle time.
            if lo <= end // BIN < hi:
                yield ms, spin.get(end // BIN, 0), end // BIN in bursts
    check(int(meta["frames"]) == total, "bad frame coverage")


def summarize(root, name):
    tasks, n, game, spin = aggregate(root / "system" / name)
    births = Counter(int(t["start_ticks"]) for t in tasks)
    first = Counter(int(t["first_ns"]) for t in tasks)
    dur = [(int(t["last_ns"]) - int(t["first_ns"])) / 1e6 for t in tasks]
    # A cluster is a sweep discovering at least three new tasks. Compare
    # only the containing 50 ms interval to the rest of the same timed walks.
    bursts = {stamp // BIN for stamp, count in first.items() if count >= 3}
    scan = root / "system" / name
    start = int(rows(scan / "clock.csv")[0]["mono_ns"])
    seconds = int(rows(scan / "duration.csv")[0]["planned_seconds"])
    lo = (start + BIN - 1) // BIN
    hi = (start + seconds * 1_000_000_000) // BIN
    intervals = [item for p in sorted((root / "pacing").glob(name + "_*"))
                 for item in join(p, spin, bursts, lo, hi)]
    check(intervals, "no matching intervals")
    print(name, "new", len(tasks), "median observed ms", round(median(dur), 2),
          "skipped", sum(int(t["skipped"]) for t in tasks))
    print("first sweep", Counter(first.values()).most_common(3),
          "birth tick", Counter(births.values()).most_common(3))
    print("accepted", n, "in game", game, "pause loop", sum(spin.values()),
          "share %", round(100 * sum(spin.values()) / n, 3))
    for active in (True, False):
        group = [ms for ms, count, _ in intervals if bool(count) == active]
        if not group:
            continue
        m = metrics(group)
        print("sampled spin" if active else "no sampled spin", "frames", len(group),
              "over budget", sum(t > BUDGET for t in group),
              "late %", round(m["late_pct"], 3), "over 12 ms", m["long"],
              "P99", round(m["p99_ms"], 3))

    for clustered in (True, False):
        group = [ms for ms, _, inside in intervals if inside == clustered]
        if not group:
            continue
        m = metrics(group)
        print("births" if clustered else "other bins", "frames", len(group),
              "over budget", m["late"], "late %", round(m["late_pct"], 3),
              "over 12 ms", m["long"], "P99", round(m["p99_ms"], 3))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("names", nargs="*", default=["v211Scan","v212Scan","v214Scan"])
    args = parser.parse_args()
    for name in args.names:
        summarize(args.root, name)
