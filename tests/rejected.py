#!/usr/bin/env python3
"""Verify visibility of marked draws in an unculled Vulkan replay."""

import csv
from collections import Counter
from pathlib import Path
import sys


def check(path):
    with (path / "rejected.csv").open() as f:
        ids = [r["event"] for r in csv.DictReader(f)]
    if not ids or len(ids) != len(set(ids)):
        raise ValueError(f"{path.name} has no marked events or duplicate markers")
    with (path / "counters.csv").open() as f:
        samples = {r["event"]: r for r in csv.DictReader(f)}
    counts = Counter()
    seen = []
    for key in ids:
        draw = samples[key]
        if draw["kind"] != "draw":
            raise ValueError(f"{path.name} event {key} is not a draw")
        for field in ("primitives", "vs", "ps", "samples"):
            counts[field] += int(draw[field])
        if int(draw["samples"]) != 0:
            seen.append(key)
    if not counts["vs"] or not counts["primitives"]:
        raise ValueError(f"{path.name} missing counter data")
    if seen:
        raise ValueError(f"{path.name} visible events {seen}")
    print(path.name, len(ids), *(counts[f] for f in ("primitives", "vs", "ps", "samples")), sep=",")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Pass at least one directory from the Vulkan replay inspector")
    print("view,marked,primitives,vertices,fragments,samples")
    for folder in sys.argv[1:]:
        check(Path(folder))
