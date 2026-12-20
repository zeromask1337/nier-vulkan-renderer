#!/usr/bin/env python3
"""Check how many game tasks appear in each sweep and their measured activity.
Thread labels are session-local. A disappearing task last seen idle can have
been rescheduled between observations. Never assume a causal wakeup.
"""
import csv,sys,gzip
from collections import Counter,defaultdict
from pathlib import Path
from statistics import median

def batches(f):
    first={};last={}
    counts=Counter()
    for r in csv.reader(f):
        if r[0]=="mono_ns":continue
        t,k,c,q,s,kind=r
        v=(int(t),int(c),int(q),int(s))
        first.setdefault(k,v)
        last[k]=v
        counts[k]+=1
    t0=min(t for t,*_ in first.values())
    grouped=defaultdict(list)
    for k,v in first.items():grouped[v[0]].append(k)
    for t,keys in sorted(grouped.items()):
        span=[(last[k][0]-t)/1e6 for k in keys]
        cpu=[(last[k][1]-first[k][1])/1e6 for k in keys]
        yield dict(t=t,second=round((t-t0)/1e9,4),n=len(keys),changes=sum(counts[k]-1 for k in keys),
                   median_observed_ms=round(median(span),3),median_cpu_ms=round(median(cpu),3),
                   max_cpu_ms=round(max(cpu),3),observed_cpu_ms=round(sum(cpu),3))
if __name__=="__main__":
    with (gzip.open(sys.argv[1],"rt") if sys.argv[1].endswith(".gz") else open(sys.argv[1])) as f:
        rows=list(batches(f))
    w=csv.DictWriter(sys.stdout,fieldnames=rows[0]);w.writeheader();w.writerows(rows)
