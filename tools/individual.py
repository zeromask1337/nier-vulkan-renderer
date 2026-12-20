#!/usr/bin/env python3
"""Verify the individual FSR scene-pass and streaming comparisons."""
from collections import Counter
from statistics import median
from paired import rows
from pacing import ROOT, trial, check, paired_stats

def single():
    for name,a,b in (("v198Blight","8","72"),("v198Bfog","8","520"),
                     ("v198Bseed","8","136"),("v198Bweld","8","264"),
                     ("v199Bcompact","3656","7752")):
        data=trial(ROOT/name)
        check(len(data)==12 and Counter(m["mode"] for m,ms in data[::2])=={a:3,b:3},
              name+" unbalanced")
        stats,_=paired_stats(data,a,b)
        print(name,"control",a,"test",b,"6 pairs", "invalid pre-fix depth" if b=="136" else "")
        for r in stats[:2]:
            print("  {metric} {delta:+.5f} ms [{lower:+.5f},{upper:+.5f}] {improved}/{pairs}".format(**r))

def stream():
    stats={r["run"]:r for r in rows(ROOT/"stalls.csv")}
    trials={r["run"]:r for r in rows(ROOT/"trials.csv")}
    for label in ("v197B","v197Steer"):
        complete=[r for k,r in stats.items() if k.startswith(label+"_") and
                  (label!="v197Steer" or trials[k]["match"]=="1")]
        for mode in ("0","8"):
            group=[r for r in complete if r["mode"]==mode]
            check(group and all(r["mode"]==trials[r["run"]]["mode"] for r in group),
                  label+" missing treatment")
            print(label,mode,"runs",len(group),"stage waits",sum(int(x["StageWait"]) for x in group),
                  "peak ms",max(float(x["StageWait_max_ms"]) for x in group))
    data=[stats[f"v199CPU_{i:02}"] for i in range(1,17)]
    modes={"8","1032","2056","3080"}
    for i in range(4):
        for g in (data[i::4],data[4*i:4*i+4]):
            check({r["mode"] for r in g}==modes,"Unbalanced CPU treatments")
    for gate in (False,True):
        subset=[r for r in data if not gate or trials[r["run"]]["match"]=="1"]
        print("Matched" if gate else "All",len(subset),"warm trials")
        for bit,metric in ((2048,"InitLock_max_ms"),(1024,"Mesh_ms")):
            for yes in (False,True):
                group=[r for r in subset if bool(int(r["mode"])&bit)==yes and
                       (bit!=1024 or int(r["Mesh"])==90)]
                check(group,"No CPU observations")
                extra="" if bit==1024 else " alloc count="+str(sum(int(r["AllocMem"]) for r in group))
                print(f"  {bit} on={yes} {metric} n={len(group)} "
                      f"median={median(float(r[metric]) for r in group):.3f}"+extra)
if __name__=="__main__":
    stream()
    single()
