#!/usr/bin/env python3
"""Attribute route costs by elapsed second. CPU and GPU intervals can overlap."""
from collections import defaultdict
from pathlib import Path
import argparse, csv, io, sys
from statistics import median, mean

from paired import rows, percentile
from pacing import metrics, check, BUDGET, ROOT, trial

def analyze(paths, ref, by_mode=True, match=True):
    frames, timing = defaultdict(list), defaultdict(list)
    counts, mismatches = defaultdict(int), defaultdict(int)
    for p in paths:
        (m,ms), = trial(p, ref, 4 if (p/"native.txt").exists() else 12)
        a = m['mode'] if by_mode else '*'
        if match and not m.get("match",0):
            mismatches[a]+=1
            continue
        meta, = rows(p/"summary.csv")
        start,stop=int(meta['start']),int(meta['stop'])
        log=rows(p/"frames.csv")
        # A recorded interval can start before the measurement boundary.
        used=[i for i,r in enumerate(log) if
              start < int(r["mono_ns"])-int(float(r["dt_ms"])*1e6)
              and int(r["mono_ns"])<=stop]
        check(len(used)==len(ms),"Expected single, moving window")
        has=(p/"timeline.csv.gz").exists() or (p/"timeline.csv").exists()
        gpu=rows(p/"timeline.csv") if has else None
        if has:check(len(gpu)==len(log), "Timestamp mismatch")
        counts[a]+=1
        for i,value in zip(used,ms):
            r=log[i]
            second=min(24,int((int(r["mono_ns"])-start)/1e9))
            frames[a,second].append(value)
            if has:
                check(r['frame']==gpu[i]['frame'], "Frame mismatch")
                timing[a,second].append(gpu[i])
    check(counts,"No matching walks")
    for mode,n in counts.items():
        check(set(i for m,i in frames if m==mode)==set(range(25)), "Incomplete walk")
        for sec in range(25):
            group=frames[mode,sec]
            d=metrics(group)
            out=dict(mode=mode, runs=n, excluded=mismatches[mode], second=sec, frames=len(group))
            out.update({k:d[k] for k in ("mean_ms","p99_ms","late","late_pct","long","excess","worst")})
            out["over_10"]=sum(x>10 for x in group)
            out["drawn_over_8_to_10"]=sum(BUDGET<x<=10 for x in group)
            if (mode,sec) in timing:
                recs=timing[mode,sec]
                check(len(recs)==len(group),"Mix of traced and non-traced trials")
                for field in ("dry","gpuDelta","gpuRest","game","latency","buf","tex","mesh","cbuf","ctex","shadow"):
                    seq=[float(r[field]) for r in recs]
                    out[field+"_sum"]=sum(seq)
                    out[field+"_median"]=median(seq)
                    out[field+"_p99"]=percentile(seq,.99)
            yield {k:round(v,5) if isinstance(v,float) else v for k,v in out.items()}

def csvdata(data):
    buf=io.StringIO()
    w=csv.DictWriter(buf,fieldnames=data[0].keys())
    w.writeheader();w.writerows(data)
    return buf.getvalue()

def top(data):
    for mode in sorted({x["mode"] for x in data},key=lambda s: int(s) if s.isdigit() else 0):
        group=[x for x in data if x["mode"]==mode]
        print(mode,group[0]["runs"],"runs. Time over budget ms",round(sum(x["excess"] for x in group),2))
        keys="second mean_ms p99_ms late_pct late over_10 long excess worst".split()
        if 'dry_sum' in group[0]:
            keys+=" dry_sum gpuRest_median gpuRest_p99 game_p99 mesh_sum ctex_sum".split()
        print(*keys)
        for row in sorted(group,key=lambda x:-x["excess"])[:8]:
            print(*(round(row[k],2) for k in keys))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root",type=Path,default=ROOT)
    p.add_argument("--all-paths",action="store_true")
    p.add_argument("--pool",action="store_true")
    p.add_argument("--csv",action="store_true")
    p.add_argument("pattern",nargs="?",default="v199Move_*")
    args=p.parse_args()
    paths=sorted(p for p in args.root.glob(args.pattern) if (p/"summary.csv").exists())
    results=list(analyze(paths,args.root/"v197Steer_01",not args.pool, not args.all_paths))
    if args.csv:sys.stdout.write(csvdata(results))
    else:top(results)
