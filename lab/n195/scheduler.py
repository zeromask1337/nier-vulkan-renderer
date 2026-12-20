#!/usr/bin/env python3
"""Reduce local Linux thread scheduling records without IPs, module paths or task IDs."""
from pathlib import Path
import sys, csv
from collections import Counter
from bench import rows, save


def reduce(root, dst):
    perf=root/"perf"
    main,=[r["tid"] for r in rows(perf/"tasks.csv") if r["role"]=="main"]
    counters,=[r for r in rows(perf/"counters.csv") if r["tid"]==main]
    assert int(counters["lost"])==0 and int(counters["throttle"])==0
    events=[]
    with (perf/"cycles.csv").open(newline="") as stream:
        for r in csv.DictReader(stream):
            if r["tid"]==main and r["kind"]!="ip":events.append((int(r["t"]),r["kind"]))
    assert len(events)==int(counters["switch"])
    events.sort()
    blocks=[(a,b,k) for (a,k),(b,k2) in zip(events,events[1:])
            if k in ("off","preempt") and k2=="on" and a<b]
    summary,=rows(root/"summary.csv")
    begin,end=int(summary["start"]),int(summary["stop"])
    lamps=[]
    for f in rows(root/"frames.csv"):
        t=int(f["mono_ns"])
        a=t-round(float(f["dt_ms"])*1e6)
        if a<=begin or t>end or t-a<=12000000:continue
        waits=Counter()
        for u,v,k in blocks:
            if u>=t:break
            if v<=a:continue
            waits[k]+=min(v,t)-max(u,a)
        assert sum(waits.values())<=t-a
        lamps.append(dict(frame=f["frame"],dt_ms=(t-a)/1e6,
                          voluntary_ms=waits["off"]/1e6,preempt_ms=waits["preempt"]/1e6,
                          other_ms=(t-a-sum(waits.values()))/1e6))
    dst.mkdir(exist_ok=True,parents=True)
    save(dst/"scheduler.csv",lamps)
    save(dst/"samples.csv",[{k:v for k,v in counters.items() if k!="tid"}])
    print("Main thread, >12 ms frames",len(lamps),
          "longest",sorted(lamps,key=lambda r:-r["dt_ms"])[:3])


if __name__=="__main__":
    reduce(Path(sys.argv[1]),Path(sys.argv[2]))
