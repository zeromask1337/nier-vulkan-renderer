#!/usr/bin/env python3
"""Verify the reduced CPU records and GPU timelines from a private test session."""
import argparse
from collections import defaultdict
import io
import csv
from statistics import median, mean

from paired import rows
from pacing import ROOT, check


def schedule(p):
    stat, = rows(p/"samples.csv")
    check(int(stat['enabled']) == int(stat['running']) > 0 and
          int(stat['lost']) == int(stat['throttle']) == 0, "Invalid perf counters")
    result = rows(p/"scheduler.csv")
    window, = rows(p/"summary.csv")
    baseline = {r["frame"]:float(r["dt_ms"]) for r in rows(p/"frames.csv")
                if float(r["dt_ms"]) > 12 and int(window["start"]) <
                int(r["mono_ns"])-round(float(r["dt_ms"])*1e6) and
                int(r["mono_ns"])<=int(window["stop"])}
    check([x["frame"] for x in result] == list(baseline), "Missing scheduler events")
    for r in result:
        spans = [float(r[k]) for k in ("voluntary_ms","preempt_ms","other_ms")]
        check(min(spans)>=0 and abs(sum(spans) - baseline[r["frame"]])<.000002 and
              abs(sum(spans)-float(r["dt_ms"]))<.000002, "Bad scheduler split")
    print(f"PASS {len(result)} slow intervals in {p.name}, {stat['invalid']} rejected perf records")


def inspect(p):
    meta, = rows(p/"trace.csv")
    if meta["complete"] != "1":
        check(int(meta["skipped"]) or int(meta["errors"]), f"{p} missing skip reason")
        return None
    check(int(meta["skipped"]) == int(meta["errors"]) == 0, f"{p} lost timestamp records")
    check(int(meta["unsubmitted"]) == int(meta["missing"]), f"{p} submitted GPU query missing")
    check(int(meta["p99_qpc_ns"]) < 200000, f"{p} clock alignment")
    clocks = rows(p/"clock.csv")
    check(max(int(x["deviation_ns"]) for x in clocks) == int(meta["cal_ns"]), f"{p} calibration")
    check(all(int(x["result"]) == 0 for x in clocks), f"{p} bad clock result")
    check(len(clocks)>5 and all(int(x['mono_ns']) < int(y['mono_ns'])
          and int(x['tick']) < int(y['tick']) for x,y in zip(clocks,clocks[1:])),
          f"{p} unordered timestamps")
    timeline = rows(p/"timeline.csv")
    frames = rows(p/"frames.csv")
    check(len(timeline)==len(frames), f"{p} length mismatch")
    for e,f in zip(timeline,frames):
        check(e["frame"]==f["frame"] and abs(float(e["dt"])-float(f["dt_ms"]))<.000006,
              f"{p} wrong present alignment")
        check(float(e["dry"])>=0, f"{p} invalid empty queue interval")
    summary, = rows(p/"summary.csv")
    result = dict(run=p.name, mode=summary['mode'], frames=int(summary['frames']),
                  qpc_p99_us=int(meta["p99_qpc_ns"])/1000,
                  calibration_max_us=int(meta["cal_ns"])/1000,
                  dry_ms=sum(float(x['dry']) for x in timeline),
                  max_dry_ms=max(float(x['dry']) for x in timeline))
    events=defaultdict(list)
    for x in rows(p/"spans.csv"):
        check(0<=int(x["t_ns"])<=int(summary["stop"])-int(summary["start"])
              and int(x["elapsed_ns"])>=0, f"{p} out-of-window event")
        events[x["event"]].append((int(x["elapsed_ns"])/1e6,int(x["arg"])))
    for k in ("StageWait","InitLock","Shadow","Depth","Mesh","Position","CopyCPU",
              "AllocMem","FreeMem","KeepMem","Find","Hit","Init"):
        values = [dt for dt,arg in events[k] if not k.endswith("Mem") or arg==(8<<48)+(64<<20)]
        result[k]=len(values)
        result[k+"_ms"]=sum(values)
        result[k+"_max_ms"]=max(values,default=0)
    for k in ("Find","Hit","CopyCPU","Mesh"):
        result[k+"_bytes"]=sum(arg for dt,arg in events[k])
    check(result["Hit"]<=result["Find"] and result["Hit_bytes"]<=result["Find_bytes"],
          f"{p} invalid geometry lookup accounting")
    keys="explicit sync strong weak total requests dxvk chunks seeds variants mapped submit_vk".split()
    totals = dict.fromkeys(keys, "")
    if (p/"submission.csv").exists():
        counts, = rows(p/"submission.csv")
        check(set(keys)==counts.keys(), f"{p} incomplete submission totals")
        totals = {k:int(counts[k]) for k in keys}
        check(min(totals.values())>=0 and sum(totals[k] for k in keys[:4])==totals["total"],
              f"{p} invalid flush counts")
        check(totals["submit_vk"] > 0 and totals["chunks"] > 0, f"{p} no submissions")
    result.update(totals)
    for k in ("Shadow","Depth"):
        result[k+"_timeout"]=sum(a==2 for dt,a in events[k])
    lights=events["Light"]
    result["light_frames"]=len(lights)
    for i in range(4):
        result["lights_"+str(i)]=mean((arg>>(16*i)) & 65535 for dt,arg in lights) if lights else 0
    return {k:round(v,5) if isinstance(v,float) else v for k,v in result.items()}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write",action="store_true")
    args=parser.parse_args()
    schedule(ROOT/"v196Bcold")
    records=[]
    for f in sorted(ROOT.glob("*/trace.csv")):
        result=inspect(f.parent)
        if result is None:print("Excluded incomplete GPU trace",f.parent.name)
        else:records.append(result)
    check(records, "No calibrated traces")
    data=io.StringIO()
    writer=csv.DictWriter(data,fieldnames=records[0].keys())
    writer.writeheader()
    writer.writerows(records)
    out=ROOT/"stalls.csv"
    if args.write:out.write_bytes(data.getvalue().encode())
    else:check(out.read_bytes()==data.getvalue().encode(),"Inconsistent stall aggregate")
    print(f"PASS {len(records)} traces, {sum(x['frames'] for x in records)} measured frames")
    warm=[x for x in records if x['run'].startswith('v199CPU_') and x['run']!='v199CPU_00']
    for flag in [0,2048]:
        group=[x for x in warm if int(x['mode'])&2048==flag]
        if group:
            print(f"Host retention {90 if flag else 20}s, {len(group)} trials, "
                  f"{sum(x['AllocMem'] for x in group)} slow-pool allocations, "
                  f"{sum(x['AllocMem_ms'] for x in group):.3f} ms total allocated on the CPU, "
                  f"{median(x['InitLock_max_ms'] for x in group):.3f} ms median of peak waits")
    for flag in [0,1024]:
        group=[x for x in warm if int(x['mode'])&1024==flag and x["Mesh"]==90]
        if group:print(f"One-pass mesh copy {bool(flag)}, {len(group)} 90-mesh trials, "
                       f"{median(x['Mesh_ms'] for x in group):.3f} ms median CPU work")
if __name__=="__main__":
    main()
