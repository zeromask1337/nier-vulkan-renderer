#!/usr/bin/env python3
"""Check that the measured player and the release payload are the same build."""
from pathlib import Path
import hashlib
import math
import re
from statistics import median, mean
from paired import rows
from pacing import trial, check, ROOT as timing
from blocks import pool

src=Path(__file__).resolve().parents[1]
runtime=src/"results/runtime"
modes={"B":"1504x848","Q":"1712x960","P":"1280x720","N":None}

def stationary(name, size, south):
    p=timing/(name+("south" if south else "lane"))
    check((p/"native.txt").exists()==(size is None),p.name+" native marker")
    group=trial(p,dispatches=12 if size else 4)
    check(len(group)==3 and all(m["mode"]=="1" and m["frames"]>200 for m,ms in group),
          p.name+" incomplete stationary measurements")
    poses=rows(p/"camera.csv")
    x=median(float(r['x']) for r in poses)
    z=median(float(r['z']) for r in poses)
    angle=median(math.degrees(math.atan2(float(r['fz']),float(r['fx']))) for r in poses)
    tx,tz,ta=(247,69.8,115) if south else (2.6,311,-80)
    check(math.hypot(tx-x,tz-z)<2.5 and abs(ta-angle)<4,p.name+" wrong viewpoint")
    samples=rows(p/"gpu.csv")
    stats=pool(group)
    print(p.name,f"X={x:.2f} Z={z:.2f} angle={angle:.1f} "
          f"GPU={mean(float(r['gpu_pct']) for r in samples):.1f}% "
          f"peak={max(int(r['vram_mib']) for r in samples)} MiB",
          "fps={fps:.3f} p99={p99_ms:.4f} late={late_pct:.3f}% worst={worst:.2f} "
          "pipelines={pipelines}".format(**stats))

def player():
    hashes=(runtime/"player204.txt").read_text().splitlines()
    contents={}
    for line in hashes:
        h,n=line.split("  ")
        check(hashlib.sha256((src/n).read_bytes()).hexdigest()==h,n+" changed")
        contents[n]=h
    check({"bridge/bin/dxgi.dll","bridge/bin/d3d11.dll","bridge/shading/build/nier.so",
           "build/nvr.so","run.sh","bridge/run.sh"}<=contents.keys(), "Incomplete player hashes")
    print("PASS",len(contents),"player hashes")
    for w,h in ((428,240),(1712,960),(1504,848),(1280,720)):
        text=(runtime/f"test204-{w}.txt").read_text()
        target="640x360" if w==428 else "2560x1440"
        check(text.startswith("PASS GPU camera reprojection") and
              f"input {w}x{h}, display {target}" in text and
              "unstable flat pixels 0, reset bit-identical" in text, "Standalone FSR "+str(w))
    print("PASS standalone camera, reset and HDR fixtures")
    for mode,size in modes.items():
        name="v204"+mode
        timing_log=(runtime/("timing-"+name+".txt")).read_text().splitlines()
        check(timing_log==(runtime/"timing191.txt").read_text().splitlines() and
              timing_log[-1]=="frame limit -> unlimited 0",name+" timing controls")
        text=(runtime/(name+".txt")).read_text()
        check("NVR depth renderer ready." in text and "Setting display mode: 2560x1440@144" in text,
              name+" display or renderer")
        if size:
            check(f"NVR FSR 3.1.4 {size} to 2560x1440 graph bytes=" in text,name+" wrong graph")
            points=re.findall(r"NVR FSR frames=(\d+) dispatch=(\d+) presents=(\d+) next=1",text)
            check(len(points)>=2 and int(points[-1][0])>=3600 and
                  all(int(a)==int(b)==int(c)+1 for a,b,c in points),name+" graph stopped")
            fog=re.findall(r"compact fog passes=(\d+) composites=(\d+)",text)
            check(fog and int(fog[-1][1])>0 and all(int(a)==3*int(b) for a,b in fog), name+" fog chain")
            bil=re.findall(r"bilateral programs=2 draws=(\d+) fallback=(\d+) unverified=(\d+)",text)
            check(bil and int(bil[-1][0])>0 and all(a==b=="0" for d,a,b in bil),name+" fog fallback")
            print("PASS",name,size,points[-1][0],"gameplay frames,",fog[-1][1],"composites")
        else:
            check("NVR FSR" not in text, name+" reconstruction on native")
            print("PASS",name,"native")
        stationary(name,size,mode=="B")
    crossings("v204Move")

def crossings(series):
    paths=sorted(timing.glob(series+"_*"))
    check(len(paths)>=2,"Missing release traversals")
    walks=[]
    for i,p in enumerate(paths):
        check(p.name==f"{series}_{i:02}","Incomplete sequence")
        (m,ms),=trial(p,timing/"v197Steer_01")
        check(m["mode"]=="1" and m["frames"]>2000 and "match" in m,p.name+" failed")
        print(p.name,"match",m["match"],"fps",round(m["fps"],3),"dispatch deviations",m["dispatch_deviations"],
              "net",m["dispatch_net"],"throttle",m["throttle"])
        walks.append((m,ms))
    for label,group in [("First",walks[:1]),("Matched repeats",[x for x in walks[1:] if x[0]["match"]]),
                        ("All repeats",walks[1:]),("Matched crossings",[x for x in walks if x[0]["match"]]),
                        ("All crossings",walks)]:
        if not group:
            print(series,label,"no qualifying trials")
            continue
        print(series,label,"runs={runs} fps={fps:.3f} p99={p99_ms:.4f} late={late_pct:.3f}% worst={worst:.2f} "
                    "streak={streak} >12ms/run={avg_long:.2f} excess/run={avg_excess:.2f} "
                    "pipelines={pipelines}".format(**pool(group)))
if __name__=="__main__":player()
