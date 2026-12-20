#!/usr/bin/env python3
"""Locate missed deadlines along the unwarped 25 s walk.

Use intervals ending in each one-second bin, reporting excluded paths separately.
All times are measured at the external Vulkan present wrapper.
"""
from pathlib import Path
import argparse, csv
from collections import defaultdict
from statistics import median
from pacing import trial, metrics, rows, ROOT
def bins(folder,ref):
    (m,ms),=trial(folder,ref)
    window=rows(folder/"summary.csv")[0]
    start=int(window["start"])
    duration=int(window["stop"])-start
    fragments=defaultdict(list)
    for r in rows(folder/'frames.csv'):
        t=int(r['mono_ns'])-start
        dt=float(r['dt_ms'])
        if int(dt*1e6)<t<=duration:
            fragments[min(t//10**9,24)].append(dt)
    # A moving trial can end a few milliseconds past the nominal deadline.
    if len(ms)!=sum(map(len,fragments.values())):raise ValueError("short segment")
    if len(fragments)!=25:raise ValueError("missing seconds")
    return m,fragments
def report(root,patterns,all_paths=False):
    selected=sorted(set(p for pattern in patterns for p in root.glob(pattern) if (p/'summary.csv').exists()))
    modes=defaultdict(list)
    for p in selected:
        m,chunks=bins(p,root/'v197Steer_01')
        if all_paths or m['match']:modes[m['mode']].append(chunks)
    for mode,trials in sorted(modes.items()):
        for sec in range(25):
            k=metrics([d for t in trials for d in t[sec]])
            each=[metrics(t[sec]) for t in trials]
            yield dict(mode=mode,second=sec,n=len(trials),frames=k['frames'],median=round(k['median_ms'],3),
                       p99=round(k['p99_ms'],3),late=k['late'],late_pct=round(k['late_pct'],3),long=k['long'],
                       excess_per_walk=round(k['excess']/len(trials),3),
                       median_late=median(v['late'] for v in each),max_ms=round(k['worst'],3))
if __name__=="__main__":
    import sys
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root",type=Path,default=ROOT)
    p.add_argument("patterns",nargs="+")
    p.add_argument("--all-paths",action="store_true")
    records=list(report(**vars(p.parse_args())))
    if not records:raise SystemExit("No qualified routes")
    w=csv.DictWriter(sys.stdout,fieldnames=records[0]);w.writeheader();w.writerows(records)
