#!/usr/bin/env python3
"""Join slow application intervals with the main-thread scheduler observations.
A repeated sample of a wait channel describes where the thread was parked.
It cannot identify a synchronization object or its owner.
"""
import argparse,bisect,csv,gzip
from collections import Counter
from pathlib import Path

def data(p):
    with (gzip.open(p,'rt') if p.suffix=='.gz' else p.open()) as f:
        yield from csv.DictReader(f)

def classify(observed):
    if len(observed)<2:return {}
    first,last=observed[0],observed[-1]
    wall=last[0]-first[0]
    cpu,queued=[last[i]-first[i] for i in [1,2]]
    if wall<=0 or cpu<0 or queued<0:raise ValueError('bad counters')
    parked=[]
    for a,b in zip(observed,observed[1:]):
        if a[1:4]==b[1:4] and b[0]-a[0]<2_500_000 and a[4:]==b[4:]:
            parked.append((a[4],a[5],b[0]-a[0]))
    counts=Counter()
    for ch,op,dt in parked:counts[(ch,op)]+=dt
    (channel,operation),dt=counts.most_common(1)[0] if counts else (('-','-'),0)
    return dict(observed_ms=round(wall/1e6,3),cpu_ms=round(cpu/1e6,3),
                queue_ms=round(queued/1e6,3),switches=last[3]-first[3],wchan=channel,
                op=operation,unchanged_ms=round(dt/1e6,3))

def report(path,traces,ms):
    series=[(int(r['mono_ns']),int(r['cpu_ns']),int(r['queue_ns']),int(r['slices']),r['wchan'],r['op']) for r in data(path)]
    times=[x[0] for x in series]
    if not all(b>a for a,b in zip(times,times[1:])):raise ValueError('out of order')
    result=[]
    for folder in traces:
        start=int(next(data(folder/"summary.csv"))["start"])
        for r in data(folder/"aligned.csv.gz"):
            dur=float(r["app_ms"])
            if dur<ms:continue
            t=start+round(1e9*float(r["app_start_s"]))
            b=t+round(1e6*dur)
            if times[0]>t or times[-1]<b:continue
            obs=series[bisect.bisect_left(times,t):bisect.bisect_left(times,b)]
            info=classify(obs)
            if info:result.append(dict(run=folder.name,frame=r['frame'],ts=round((t-start)/1e9,3),app_ms=round(dur,3),**info))
    return sorted(result,key=lambda r:-r["app_ms"])

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("samples",type=Path)
    p.add_argument("traces",type=Path,nargs="+")
    p.add_argument("--ms",default=10.,type=float)
    a=p.parse_args()
    slow=report(a.samples,a.traces,a.ms)
    if not slow:raise SystemExit("No slow intervals with matching samples")
    import sys
    w=csv.DictWriter(sys.stdout,fieldnames=slow[0]);w.writeheader()
    w.writerows(slow)
