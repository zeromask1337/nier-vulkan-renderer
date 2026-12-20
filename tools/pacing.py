#!/usr/bin/env python3
"""Recompute the cost of late frames and uncertainty using whole-trial pairs."""
import argparse
import csv
import io
import math
from pathlib import Path
import random
from statistics import median, mean

from paired import percentile, rows
from pathcmp import compare

BUDGET = 1000 / 120
ROOT = Path(__file__).resolve().parents[1] / "results" / "pacing"
COLUMNS = ["mean_ms", "p99_ms", "late", "late_pct", "long", "streak", "worst", "excess"]


def check(ok, message):
    if not ok:
        raise ValueError(message)


def metrics(ms):
    check(ms and all(0 < x < math.inf for x in ms), "Invalid frame durations")
    streak = longest = 0
    for x in ms:
        streak = streak + 1 if x > BUDGET else 0
        longest = max(longest, streak)
    late = sum(x > BUDGET for x in ms)
    return dict(frames=len(ms), fps=1000 / mean(ms), mean_ms=mean(ms),
                median_ms=median(ms), p99_ms=percentile(ms, .99), late=late,
                late_pct=100 * late / len(ms), long=sum(x > 12 for x in ms),
                streak=longest, worst=max(ms), excess=sum(max(x - BUDGET, 0) for x in ms))


def samples_in_window(telemetry, gpu, start, stop):
    """Include the full duration of every poll, even if its first call was early."""
    def end(x):
        return int(x["mono_ns"]) + int(x["probe_ns"])
    check(all(int(x["probe_ns"]) > 0 for x in gpu), "Bad poll duration")
    overlapping = [x for x in gpu if int(x["mono_ns"]) < stop and end(x)>start]
    if telemetry == "edge":
        check(not overlapping, "NVML poll inside boundary-only window")
        left = [x for x in gpu if end(x)<=start]
        right = [x for x in gpu if int(x["mono_ns"])>=stop]
        check(left and right, "Missing telemetry boundary")
        check(start-end(left[-1]) <= 500_000_000 and
              int(right[0]["mono_ns"])-stop <= 500_000_000, "Stale telemetry boundary")
        return [left[-1],right[0]], overlapping
    if telemetry=="50ms":
        check(len(overlapping) >= (stop-start)/90_000_000, "Polling arm was undersampled")
        return overlapping, overlapping
    check(telemetry=="legacy", "Unrecognized telemetry mode")
    return [x for x in gpu if start < int(x['mono_ns']) <= stop], overlapping


def check_window(p, r, data, gpu, dispatches=12):
    start, stop = int(r['start']), int(r['stop'])
    keep = [x for x in data if start < int(x['mono_ns']) - int(float(x['dt_ms']) * 1e6)
            and int(x['mono_ns']) <= stop]
    for x in keep:
        check(int(x["result"]) in (0, 1000001003), f"{p} failed present")
    for a, b in zip(keep, keep[1:]):
        check(int(b['frame']) == int(a['frame']) + 1 and
              abs(int(b['mono_ns']) - int(a['mono_ns']) - float(b['dt_ms']) * 1e6) < 1.1,
              f"{p} missing frames")
    ms = [float(x['dt_ms']) for x in keep]
    m = metrics(ms)
    gap = (stop - start) / 1e6 - sum(ms)
    check(-.01 < gap < max(50, max(ms) * 3), f"{p} incomplete interval")
    telemetry=r.get("telemetry","legacy")
    samples, overlap=samples_in_window(telemetry,gpu,start,stop)
    if "telemetry" in r:
        check(int(r["polls"])==len(overlap), "Inconsistent NVML count")
    check(samples, f"{p} missing telemetry")
    m.update(MHz=mean(float(x['core_mhz']) for x in samples),
             low_mhz=min(int(x['core_mhz']) for x in samples),
             C=mean(float(x['temp_c']) for x in samples),
             throttle=sum(int(x['throttle']) != 0 for x in samples),
             pipelines=sum(int(x['pipelines']) for x in keep),
             dispatch_deviations=sum(int(x['dispatches']) != dispatches for x in keep),
             dispatch_net=sum(int(x['dispatches']) - dispatches for x in keep))
    for key in m.keys() - {'late_pct', 'dispatch_deviations', 'dispatch_net'}:
        check(abs(m[key] - float(r[key])) < .000501, f"{p}/{r['i']} inconsistent {key}")
    m['run'], m['i'], m['mode'] = p.name, int(r['i']), r['mode']
    m["telemetry"],m["polls"]=telemetry,len(overlap)
    late=[(int(f["mono_ns"])-round(float(f["dt_ms"])*1e6),int(f["mono_ns"]))
          for f in keep if float(f["dt_ms"])>BUDGET]
    m["poll_late"]=sum(any(int(x["mono_ns"]) < b and int(x["mono_ns"])+int(x["probe_ns"])>a
                            for x in overlap) for a,b in late)
    return m, ms


def trial(p, ref=None, dispatches=12):
    data = rows(p / "frames.csv")
    gpu = rows(p / "gpu.csv")
    meta = rows(p / "summary.csv")
    for group in (data, gpu):
        check(all(int(x['mono_ns']) < int(y['mono_ns']) for x, y in zip(group, group[1:])),
              f"{p} log out of order")
    check(meta and all(int(x['i']) == i for i, x in enumerate(meta)), f"{p} bad window order")
    check(all(int(a['stop']) <= int(b['start']) for a, b in zip(meta, meta[1:])),
          f"{p} overlapping windows")
    moving = (p / "steering.csv.gz").exists() or (p / "steering.csv").exists()
    if moving:
        check(len(meta) == 1, f"{p} ambiguous route")
        keys = rows(p / "keytimes.csv")
        check([x["key"] for x in keys] == ["w","s","w","s"], f"{p} incomplete traversal")
        for r, secs in zip(keys, [6.65,7.43,4.08,5.33]):
            check(abs(float(r["hold_s"])-secs)<.1, f"{p} movement timing")
    out = []
    for r in meta:
        m, ms = check_window(p, r, data, gpu, dispatches)
        if moving and ref:
            d = compare(ref, p)
            m.update(path_p95=d["p95"], path_max=d["maximum"], yaw_p95=d["yaw95"], end=d["end"])
            m["match"] = int(d["p95"] <= 2 and d["end"] <= 2 and d["maximum"] <= 3 and d["yaw95"] <= 4)
        out.append((m,ms))
    return out


def paired_stats(windows, a, b, iterations=10000, match=True):
    """Resample adjacent AB or BA pairs. All signs denote control minus candidate."""
    check(a != b and len(windows) % 2 == 0, "Need complete A/B pairs")
    effects, dropped = [], []
    for i in range(0, len(windows), 2):
        couple = {m["mode"]:m for m,ms in windows[i:i+2]}
        check(set(couple)=={a,b}, "Unexpected pair ordering or missing trial")
        x, y = couple[a], couple[b]
        if match and not (x.get("match",1) and y.get("match",1)):
            dropped.append((x["run"], y["run"]))
            continue
        effects.append([x[k]-y[k] for k in COLUMNS])
    check(effects, "No matched pairs")
    rng = random.Random(524220)
    stats = []
    for key, delta in zip(COLUMNS, zip(*effects)):
        n = len(delta)
        boots = sorted(sum(rng.choices(delta, k=n))/n for _ in range(iterations))
        stats.append(dict(metric=key, pairs=n, delta=mean(delta), lower=boots[int(.025*iterations)],
                          upper=boots[int(.975*iterations)], improved=sum(x>0 for x in delta)))
    return stats, dropped


def table(windows):
    line = io.StringIO()
    columns = ["run","i","mode","frames","fps","mean_ms","median_ms","p99_ms","late","late_pct",
               "long","streak","worst","excess","MHz","low_mhz","C","throttle","pipelines",
               "telemetry","polls","poll_late","dispatch_deviations","dispatch_net","path_p95","path_max","yaw_p95","end","match"]
    writer = csv.DictWriter(line,fieldnames=columns)
    writer.writeheader()
    for m,ms in windows:
        writer.writerow({k:round(v,5) if isinstance(v,float) else v for k,v in m.items()})
    return line.getvalue().encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("patterns",nargs="*",help="Run names or patterns, in benchmark order")
    parser.add_argument("--root",type=Path,default=ROOT)
    parser.add_argument("--pair",nargs=2,metavar=("BEFORE","AFTER"))
    parser.add_argument("--all-paths",action="store_true",help="Include route mismatches in pair estimates")
    parser.add_argument("--write",action="store_true",help="Write the full validated trial table")
    args = parser.parse_args()
    ref = args.root / "v197Steer_01"
    paths = []
    for pattern in args.patterns or ['v*']:
        selected = sorted(d for d in args.root.glob(pattern) if (d/"summary.csv").exists())
        check(selected, f"No trials for {pattern}")
        paths.extend(selected)
    check(len(set(paths)) == len(paths), "Duplicates in selection")
    windows = []
    for d in paths:
        native = (d/"native.txt").exists()
        windows.extend(trial(d,ref,4 if native else 12))
    if not args.patterns:
        path = args.root/"trials.csv"
        if args.write:
            path.write_bytes(table(windows))
        else:
            check(path.read_bytes()==table(windows), "Inconsistent aggregate")
    print(f"PASS {len(paths)} trials, {len(windows)} windows, {sum(m['frames'] for m,_ in windows)} intervals")
    if args.patterns:
        for mode in sorted({m["mode"] for m,_ in windows}):
            entries = [(m,ms) for m,ms in windows if m["mode"]==mode]
            used = [(m,ms) for m,ms in entries if args.all_paths or m.get('match',1)]
            print(f"{mode} matched {len(used)}/{len(entries)} windows")
            if not used:continue
            f = [x for m,ms in used for x in ms]
            k = metrics(f)
            print("  probes",sum(m["polls"] for m,_ in used),"overlapped",sum(m["poll_late"] for m,_ in used),"of",k["late"],"late intervals")
            print("  pooled", " ".join(f"{key}={k[key]:.4f}" for key in ["fps","mean_ms","p99_ms","late_pct","worst"]))
            print("  trial means", " ".join(f"{key}={mean(m[key] for m,_ in used):.3f}" for key in COLUMNS))
    if args.pair:
        stats, dropped = paired_stats(windows,*args.pair,match=not args.all_paths)
        print("Excluded route pairs",dropped)
        for s in stats:
            print("{metric}  delta {delta:+.4f}  95% [{lower:+.4f}, {upper:+.4f}]  improved {improved}/{pairs}".format(**s))
if __name__=="__main__":
    main()
