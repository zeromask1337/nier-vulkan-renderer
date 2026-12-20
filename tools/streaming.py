#!/usr/bin/env python3
"""Compare equal-work traversals and validate the submission counters."""
from pathlib import Path
from statistics import median, mean
from collections import defaultdict
from paired import rows
from pacing import ROOT, check

MIB=2**20

def equal_work():
    totals={r["run"]:r for r in rows(ROOT/"stalls.csv")}
    trials={r["run"]:r for r in rows(ROOT/"trials.csv") if r["match"]}
    first=totals["v202D_00"]
    print("First pass",first["Mesh"],"mesh calls,",first["Hit"],"of",first["Find"],
          "hits, %.2f MiB avoided"%(int(first["Hit_bytes"])/MIB))
    groups=defaultdict(list)
    for i in range(1,10):
        name=f"v202D_{i:02d}"
        r=totals[name]
        check(r["mode"]==trials[name]["mode"],name+" treatment")
        mode=int(r["mode"])
        check(mode in (7880,16072,32456), "Unknown streaming mode")
        if mode!=32456:
            check(not int(r["Find"]), "Cache active in control")
        else:
            check(int(r["Find"])>0, "Cache inactive")
        if int(r["Mesh_bytes"])!=223458490 or int(r["Mesh"])!=90:
            print("Different load count",name,r["Mesh"])
            continue
        groups[mode].append(r)
    for mode,g in sorted(groups.items()):
        def med(key):
            return median(float(r[key]) for r in g)
        hits=sum(int(r["Hit"]) for r in g)
        lookups=sum(int(r["Find"]) for r in g)
        matched=sum(int(trials[r["run"]]["match"]) for r in g)
        # Durations on worker threads can overlap. Lookup, mesh and initializer
        # are disjoint regions. Init contains CopyCPU and any initializer waits.
        work=median(sum(float(r[k+"_ms"]) for k in ("Find","Mesh","Init")) for r in g)
        print(f"{mode} n={len(g)} ({matched} in route gate) hits={hits}/{lookups} "
              f"median upload={med('CopyCPU_bytes')/MIB:.2f} MiB "
              f"avoided={med('Hit_bytes')/MIB:.2f} MiB "
              f"lookup={med('Find_ms'):.2f} mesh={med('Mesh_ms'):.2f} "
              f"init={med('Init_ms'):.2f} combined={work:.2f} ms "
              f"peak_lock={med('InitLock_max_ms'):.2f} ms "
              f"dry={med('dry_ms'):.2f} ms")
    def ratio(key,g):
        return median(int(x[key])/int(x["frames"]) for x in g)
    for prefix in ("v199CPU","v202D","v203R"):
        g=[r for n,r in totals.items() if n.startswith(prefix+"_") and not n.endswith("_00")]
        for mode in sorted({r["mode"] for r in g},key=int):
            v=[r for r in g if r["mode"]==mode and r.get("weak")]
            if v:
                print(f"{prefix} {mode} n={len(v)} per frame weak={ratio('weak',v):.3f} "
                      f"DXVK={ratio('dxvk',v):.3f} vkQueueSubmit={ratio('submit_vk',v):.3f}")

def stationary():
    groups=defaultdict(list)
    for p in sorted(ROOT.glob("*/weak.csv")):
        r,=rows(p)
        w,=rows(p.parent/"summary.csv")
        check(w["mode"]==r["mask"], str(p)+" treatment")
        count=int(r["games"])
        check(count>100 and abs(int(r["explicit"])-count)<=3,str(p)+" frame rate")
        check(min(map(int,r.values()))>=0,str(p)+" negative count")
        groups[(p.parent.name.split("_")[0],int(w["mode"]))].append((r,w))
    check(groups, "Missing stationary tests")
    for (name,mode),g in sorted(groups.items()):
        def per(k):
            return sum(int(r[k]) for r,_ in g)/sum(int(r["games"]) for r,_ in g)
        print(f"{name} {mode} n={len(g)} per frame weak={per('weak'):.3f} "
              f"submissions={per('submissions'):.3f} seed={per('seed'):.3f}, "
              f"mean={mean(float(w['mean_ms']) for _,w in g):.4f} ms")

if __name__=="__main__":
    equal_work()
    stationary()
