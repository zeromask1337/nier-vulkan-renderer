#!/usr/bin/env python3
"""Check every presentation window in the validation kit and emit summary tables."""
if __name__ == "__main__":
    from pathlib import Path
    if Path(__file__).with_name("devbench_guard.py").is_file():
        from devbench_guard import require_devbench
        require_devbench()

from pathlib import Path
from statistics import mean, median
import csv
import argparse

import paired

RESULTS = Path(__file__).resolve().parents[1] / "results"
PROFILES = {"S": "Native standard", "N": "Native optimized", "A": "Native AA off",
            "Q": "FSR Quality", "B": "FSR Balanced", "P": "FSR Performance"}
PAIRS = {"v167LaneFast": ("0","4"), "v169LaneFast": ("0","1"),
         "v177LaneHdr": ("0","9"), "v177SouthHdr": ("0","9")}

def verify(directory):
    windows = paired.read(directory)
    gpu = paired.rows(directory / "gpu.csv")
    frames = paired.rows(directory / "frames.csv")
    meta = paired.rows(directory / "summary.csv")
    end = 0
    for i, row in enumerate(meta):
        start, stop = int(row["start"]), int(row["stop"])
        if start < end or stop <= start or i != int(row["i"]):
            raise ValueError(f"{directory} unordered windows")
        end = stop
        ms = windows[i][1]
        if (abs(median(ms)-float(row["median_ms"])) > .000051 or
                abs(paired.percentile(ms,.99)-float(row["p99_ms"])) > .000051):
            raise ValueError(f"{directory} tail mismatch")
        if not any(start < int(r["mono_ns"]) <= stop for r in gpu):
            raise ValueError(f"{directory} no GPU sample in window")
        if directory.name.startswith(("v191", "v192", "v193")):
            # Extra eight dispatches are the reconstruction kernel and AMD's seven stages.
            rows = [r for r in frames if start < int(r["mono_ns"])-int(float(r["dt_ms"])*1e6)
                    and int(r["mono_ns"]) <= stop]
            expected = 12 if directory.name[4] in "QBP" else 4
            deviations = [(int(r["frame"]), int(r["dispatches"])) for r in rows
                          if int(r["dispatches"]) != expected]
            # Two excluded windows have a 14/10 split. The observer counts
            # recording events between presentation calls, not GPU completions.
            allowed = {
                ("v191Pwallroute", 0): [(27867, 14), (27868, 10)],
                ("v192Pwallcenter", 2): [(27435, 14), (27436, 10)],
            }.get((directory.name, i), [])
            if len(rows) != len(ms) or deviations != allowed:
                raise ValueError(f"{directory} unexpected dispatch count {deviations[:8]}")
    return windows

def result_rows(directory, windows):
    for mode in sorted(set(k for k,_ in windows)):
        grouped = [t for k,t in windows if k==mode]
        times = [v for w in grouped for v in w]
        yield [directory.name,mode,len(grouped),len(times),round(1000/mean(times),3),
               round(mean(times),4),round(median(times),4),round(paired.percentile(times,.99),4),
               sum(t>1000/120 for t in times),round(mean(t<=1000/120 for t in times)*100,2)]

def check_replays(root):
    depth = root / "replay" / "r167rd"
    fog = root / "replay" / "s169"
    captures = list(depth.glob("4-*.csv"))
    if len(captures)!=9 or len(list(fog.glob("*.csv")))!=19:
        raise ValueError("Missing replay")
    for p in captures:
        r, = paired.rows(p)
        if int(r["ds_changed"]) or int(r["restored"]) or not int(r["negative"]):
            raise ValueError(f"{p} depth/stencil mismatch or missing negative control")
        if p.stem[2:] in ("cityTree","cityFar","cityRoad"):
            hdr, = paired.rows(depth / ("hdr"+p.name))
            if int(hdr["hdr_gt1"])>3 or int(hdr["hdr_control"])==0:
                raise ValueError(f"{p} HDR threshold")
        elif int(r["gt8"])>831:
            raise ValueError(f"{p} changed display threshold")
    for p in fog.glob("*.csv"):
        compact, restore = paired.rows(p)
        if (int(restore["different"]) or int(compact["over8"])>5419 or
                float(compact["psnr"])<46.887 or int(compact["range"])<30):
            raise ValueError(f"{p} compact fog threshold")
    print("PASS 9 depth replays, including 3 pre-grade controls, and 19 fog replays")

def check_runtime(root):
    sizes = {"Q": "1712x960", "B": "1504x848", "P": "1280x720"}
    logs = [(191, mode) for mode in PROFILES] + [(192, mode) for mode in sizes]
    for build, mode in logs:
        text = (root / "runtime" / f"v{build}{mode}.txt").read_text()
        if "Setting display mode: 2560x1440@144" not in text:
            raise ValueError(f"{mode} missing output mode")
        if mode in sizes:
            if f"NVR FSR 3.1.4 {sizes[mode]} to 2560x1440 graph bytes=" not in text:
                raise ValueError(f"{mode} missing graph initialization")
            for n in (3600, 7200, 10800):
                if f"frames={n} dispatch={n} presents={n-1} next=1" not in text:
                    raise ValueError(f"{mode} missing reconstruction checkpoint {n}")
        elif "NVR FSR" in text:
            raise ValueError(f"FSR active on native profile {mode}")
    print("PASS 9 display modes, 6 reconstruction graphs and 18 counter checkpoints")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=RESULTS)
    parser.add_argument("--write", action="store_true",help="write summary table from the validated intervals")
    parser.add_argument("--partial", action="store_true",help="allow an incomplete release grid")
    args = parser.parse_args()
    root = args.root
    dirs = {s.parent.name:s.parent for s in sorted(root.glob("*/summary.csv"))}
    grid = {"v191"+prof+scene for prof in PROFILES for scene in ("center","route","lane")}
    grid.update("v192"+prof+scene for prof in "QBP" for scene in ("center","route","lane"))
    expected = grid | set(PAIRS) | {"v193Bsouth", "v193Bmove",
                                    "v188south","v188Psouth","v188Qsouth",
                                    "v188move","v188Psecond","v188Qmove","v188Pmove"}
    if not args.partial and not expected.issubset(dirs):
        raise ValueError("Missing trials "+str(expected-set(dirs)))
    check_replays(root)
    if not args.partial:
        check_runtime(root)
    table = [["run","mode","windows","frames","fps","mean_ms","median_ms","p99_ms",
              "above_8_333_ms","percent_within_budget"]]
    for name,p in dirs.items():
        w = verify(p)
        if name in PAIRS:
            if len(w) != 24:
                raise ValueError(f"{name} must have 12 pairs")
            paired.describe(w,name,PAIRS[name])
        if name in grid and len(w) != (1 if name.endswith("route") else 3):
            raise ValueError(f"{name} has unexpected number of windows")
        if name in ("v193Bsouth", "v193Bmove"):
            if len(w) != (3 if name.endswith("south") else 1):
                raise ValueError(f"{name} incomplete southern run")
        for row in result_rows(p,w):
            table.append(row)
            if name in grid:
                print(f"{name:16s} {row[3]:5d} frames  {row[4]:7.3f} FPS  "
                      f"p99 {row[7]:7.4f} ms  {row[9]:6.2f}% on budget")
    if args.write:
        with (root/"summary.csv").open("w", newline="") as stream:
            csv.writer(stream).writerows(table)
    else:
        expected_rows = [[str(value) for value in row] for row in table]
        with (root/"summary.csv").open(newline="") as stream:
            if expected_rows != list(csv.reader(stream)):
                raise ValueError("Mismatched totals")
    print(f"PASS {len(dirs)} trials  {sum(r[3] for r in table[1:])} presentations")
if __name__=="__main__":
    main()
