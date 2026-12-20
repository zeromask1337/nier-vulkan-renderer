#!/usr/bin/env python3
"""Diagnostic deltas. Device-wide I/O includes unrelated processes."""
from pathlib import Path
import csv
import gzip
from statistics import median
import sys

def summary(rows):
    if len(rows)<2: raise ValueError("Too few counter samples")
    def delta(k):
        n = int(rows[-1][k])-int(rows[0][k])
        if n<0: raise ValueError(f"{k} reset")
        return n
    elapsed=delta("mono_ns")/1e9
    costs=[int(r["probe_ns"])/1e3 for r in rows]
    if not elapsed or len({r["device"] for r in rows})!=1: raise ValueError("Invalid sample")
    return dict(seconds=elapsed,samples=len(rows),median_us=median(costs),
        p99_us=sorted(costs)[int(.99*len(costs))],read_calls=delta("syscr"),
        logical_read_mib=delta("rchar")/2**20,charged_reads_mib=delta("read_bytes")/2**20,
        charged_write_mib=delta("write_bytes")/2**20,major=delta("majflt"),minor=delta("minflt"),
        main_on_cpu_pct=delta("cpu_ns")/1e7/elapsed,main_ready_pct=delta("queue_ns")/1e7/elapsed,
        voluntary=delta("voluntary"),involuntary=delta("involuntary"),
        device_read_mib=delta("sectors")/2048,device_busy_pct=delta("busy_ms")/10/elapsed)

def load(path):
    with (gzip.open(path,"rt") if path.suffix==".gz" else path.open()) as f:
        return list(csv.DictReader(f))

if __name__=="__main__":
    for raw in sys.argv[1:]:
        data=summary(load(Path(raw)))
        print(Path(raw).parent.name,Path(raw).name)
        print("  "+" ".join(f"{key}={v:.3f}" if isinstance(v,float) else f"{key}={v}" for key,v in data.items()))
