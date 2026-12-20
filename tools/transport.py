#!/usr/bin/env python3
"""Extract timing samples for stream uploads, texture uploads and depth-only clears."""
import argparse
from collections import defaultdict
import csv
from pathlib import Path
import statistics


def rows(file):
    with file.open(newline="") as stream:
        return list(csv.DictReader(stream))


def extract(folder, name, part):
    prefix = f"{name}_{part:02}00_2."
    meta, = rows(folder / (prefix + "meta.csv"))
    assert all(int(meta[k]) == 0 for k in ("missing", "errors", "skipped", "result"))
    period = float(meta["period_ns"])
    assert period > 0
    heap = rows(folder / (prefix + "memory.csv"))
    heap = {int(r["id"]): r for r in heap}
    assert int(heap[0]["local"]) and not int(heap[1]["local"])
    yield ("heap", 0, int(heap[0]["usage"]), int(heap[0]["budget"]))
    yield ("heap", 1, int(heap[1]["usage"]), int(heap[1]["budget"]))
    marks = {}
    for d in rows(folder / (prefix + "gpu.csv")):
        if int(d["family"]) != 0:
            continue
        op, edge = d["op"][:-1], d["op"][-1]
        if op not in ("buffer", "upload", "render"):
            continue
        assert int(d["available"])
        token = d["cb"], op
        tick = int(d["tick"])
        if edge == "+":
            marks[token] = tick
            continue
        if edge != "-" or token not in marks:
            continue
        start = marks.pop(token)
        assert tick >= start
        ns = round((tick - start) * period)
        if op == "render":
            # 8-sample 2560x1440 pass without color or any draw.
            if [int(d[k]) for k in "abcdgh"] != [0, 2560, 1440, 8, 0, 0]:
                continue
            op = "depth"
        size = int(d["b"]) if op == "buffer" else 0
        if op != "buffer" or size:
            yield op, ns, size, 0


def report(samples):
    by_scene = defaultdict(lambda: defaultdict(list))
    for sample in samples:
        by_scene[sample["scene"]][sample["operation"]].append(sample)
    for name, data in by_scene.items():
        print(name)
        for key in ("depth", "buffer", "upload"):
            series = data[key]
            if series:
                ns = [int(x["ns_or_heap"]) for x in series]
                size = sum(int(x["bytes"]) for x in series)
                print(f"  {key:8} n={len(ns)} median={statistics.median(ns)/1000:.3f} us"
                      f" total={sum(ns)/1e6:.3f} ms total_bytes={size or 'unrecorded'}")
        local = [int(x["bytes"]) for x in data["heap"] if x["ns_or_heap"] == "0"]
        if local:
            print(f"  GPU heap {(statistics.mean(local)/2**30):.3f} GiB")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--traces", type=Path)
    parser.add_argument("--scenes", nargs="+")
    parser.add_argument("--rounds", type=int, default=2)
    args = parser.parse_args()
    if args.traces:
        if not args.scenes or args.rounds < 1:
            parser.error("Provide scenes and at least one round")
        with args.samples.open("w", newline="") as stream:
            out = csv.writer(stream, lineterminator="\n")
            out.writerow(["scene", "round", "operation", "ns_or_heap", "bytes", "heap_budget"])
            for name in args.scenes:
                for n in range(args.rounds):
                    for row in extract(args.traces, name, n):
                        out.writerow([name, n, *row])
    report(rows(args.samples))


if __name__ == "__main__":
    main()
