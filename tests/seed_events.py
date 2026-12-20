#!/usr/bin/env python3
"""Verify the early draws have exact, later color-writing counterparts."""
import csv
from pathlib import Path
import sys

def events(directory, width="2560", height="1440", samples="8"):
    with (directory / "images.csv").open() as f:
        targets = {t["texture"] for t in csv.DictReader(f)
                   if (t["width"], t["height"], t["format"], t["samples"]) ==
                   (width, height, "R32_FLOAT", samples)}
    with (directory / "work.csv").open() as f:
        work = list(csv.DictReader(f))
    def args(r):
        return r["count"], r["instances"], r["first"], r["base"]
    def key(r):
        return tuple(r[x] for x in ("ib", "offset", "size", "bytes", "vb", "voff", "stride", "target", "depth"))
    chosen = []
    cursor = 0
    for i, draw in enumerate(work):
        if draw["target"] not in targets or draw["kind"] != "draw" or draw["frag"]:
            continue
        if not draw["vert"] or draw["instances"] != "1" or draw["base"] != "0" or draw["ps"] != "0":
            raise ValueError(f"unrecognized depth-only draw {draw['event']}")
        if any(args(row) == args(draw) and row["kind"] == "draw" for row in work[cursor:i]):
            raise ValueError(f"ambiguous draw {draw['event']}")
        if not any(row["frag"] and args(draw) == args(row) and key(draw) == key(row)
                   for row in work[i+1:]):
            raise ValueError(f"unpaired depth draw {draw['event']}")
        cursor = i+1
        chosen.append((*args(draw), "0"))
    if not chosen:
        raise ValueError("no early draws")
    return chosen

if __name__ == "__main__":
    if len(sys.argv) not in [2,4]:
        sys.exit("seed_events.py DIRECTORY [FSR_WIDTH FSR_HEIGHT]")
    grid = sys.argv[2:] + ["1"] if len(sys.argv)==4 else []
    for packet in events(Path(sys.argv[1]), *grid):
        print(*packet)
