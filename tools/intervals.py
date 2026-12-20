#!/usr/bin/env python3
"""Pair GPU begin/end events within a single command buffer and real submission order.

NVIDIA GTX 980 Ti timestamps have a one nanosecond period in this data set.
Markers labelled 'program' precede a draw group. They are never duration endpoints.
"""
import argparse
from collections import Counter, defaultdict
import csv
import gzip
from pathlib import Path
from statistics import median

FOLDER = Path(__file__).resolve().parents[1] / "results" / "timestamps"


def rows(path):
    with gzip.open(path, "rt", newline="") as stream:
        yield from csv.DictReader(stream)


def events(path):
    """Emit complete, paired graphics-queue intervals in their order of execution."""
    by_buffer = defaultdict(list)
    meta, = rows(path.with_name(path.name.replace(".gpu.", ".meta.")))
    if (int(meta["mode"]) != 2 or float(meta["period_ns"]) != 1.0 or
            any(int(meta[k]) for k in ("missing", "skipped", "errors", "result"))):
        raise ValueError(f"{path} invalid GPU trace or timestamp period")
    slots = set()
    for row in rows(path):
        slot = int(row["slot"])
        if row["available"] != "1" or slot in slots:
            raise ValueError(f"{path} missing or duplicate query {slot}")
        slots.add(slot)
        if row["family"] == "0" and row["op"] != "program":
            by_buffer[row["cb"]].append(row)
    # Query pools are shared across bursts. These traces reserve contiguous
    # runs in the pool and may start well above slot zero.
    if (not slots or len(slots) != int(meta["queries"]) or
            max(slots) - min(slots) + 1 != len(slots)):
        raise ValueError(f"{path} inconsistent query count")
    submitted = set()
    commands = path.with_name(path.name.replace(".gpu.", ".commands."))
    for command in rows(commands):
        cb = command["cb"]
        if cb not in by_buffer:
            continue
        if cb in submitted:
            raise ValueError(f"{path} ambiguous submission of command buffer {cb}")
        submitted.add(cb)
        start = None
        for row in by_buffer[cb]:
            op = row["op"]
            if op.endswith("+"):
                if start is not None:
                    raise ValueError(f"{path} incomplete interval in {cb}")
                start = row
            elif op.endswith("-"):
                if start is None or start["op"] != op[:-1]+"+":
                    raise ValueError(f"{path} unmatched end at {row['slot']}")
                ns = int(row["tick"]) - int(start["tick"])
                if ns < 0:
                    raise ValueError(f"{path} negative interval")
                yield op[:-1], row, ns / 1000
                start = None
            else:
                raise ValueError(f"{path} unknown event {op}")
        if start is not None:
            raise ValueError(f"{path} missing end in {cb}")
    if submitted != by_buffer.keys():
        raise ValueError(f"{path} unsubmitted buffer")


def collect(label):
    files = sorted(FOLDER.glob(label+"_????_2.gpu.csv.gz"))
    if not files:
        raise ValueError(f"No data for {label}")
    totals = defaultdict(list)
    for path in files:
        occurrence = Counter()
        for op, row, microseconds in events(path):
            fields = "ab" if op in ("dispatch", "copy", "blit") else "abcde"
            shape = (op, *(int(row[k]) for k in fields))
            occurrence[shape] += 1
            totals[(*shape, occurrence[shape])].append(microseconds)
            # Present composite ends each frame. Group repeated shapes by
            # ordinal within that frame. Do not join spans across commands.
            if op == "render" and row["a"] == "50":
                occurrence.clear()
    return totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("labels", nargs="*")
    parser.add_argument("--min-samples", type=int, default=23)
    parser.add_argument("--min-us", type=float, default=25.0)
    args = parser.parse_args()
    default = sorted({p.name.rsplit("_", 2)[0] for p in FOLDER.glob("*.gpu.csv.gz")})
    for label in args.labels or default:
        print(f"{label}     median µs    n   operation, dimensions, occurrence")
        for key, times in sorted(collect(label).items(), key=lambda item: -median(item[1])):
            mid = median(times)
            if len(times) >= args.min_samples and mid >= args.min_us:
                print(f"{mid:18.1f} {len(times):4d}  ", *key)


if __name__ == "__main__":
    main()
