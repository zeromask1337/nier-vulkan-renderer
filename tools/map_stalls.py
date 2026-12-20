#!/usr/bin/env python3
"""Find outlying D3D11 Map calls in complete CPU and GPU records."""
from paired import rows
from pacing import ROOT
from collections import defaultdict

def main():
    trials={w["run"]:w for w in rows(ROOT/"trials.csv")}
    data=defaultdict(list)
    for r in rows(ROOT/"stalls.csv"):
        n=r["run"]
        t=trials[n]
        if not t["match"]:continue
        for f in rows(ROOT/n/"timeline.csv"):
            key=n.split("_")[0] if n.startswith(("v203T","v201C","v202C")) else ("accepted" if t["match"]=="1" else "path mismatch")
            data[key].append((float(f["map"]),n,int(f["frame"]),float(f["dt"]),float(f["idle"]),float(f["dry"])))
    for key,v in data.items():
        print(key,"frames",len(v),"map above 1, 5, 15 ms",*(sum(t>x for t,*_ in v)for x in [1,5,15]))
        for t,n,f,dt,idle,dry in sorted(v,reverse=True)[:3]:
            print(n,f,"map=%.3f frame=%.3f idle=%.3f dry=%.3f"%(t,dt,idle,dry))

if __name__=="__main__":main()
