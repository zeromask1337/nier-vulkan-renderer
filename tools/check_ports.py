#!/usr/bin/env python3
"""Check every saved result of the FSR grid, depth and lighting experiments."""
from pathlib import Path
import csv
import re
from pacing import check

ROOT=Path(__file__).resolve().parents[1]/"results"/"ports"
GRIDS=dict(native=(2560,1440),quality=(1712,960),balanced=(1504,848),performance=(1280,720))

def read(name):
    with (ROOT/name).open(newline="") as stream:
        return list(csv.DictReader(stream))

def synthetic():
    count=pixels=0
    for name,(w,h) in GRIDS.items():
        for axis in "hv":
            rows=read(f"{name}-{axis}.csv")
            check([r['scenario'] for r in rows]==list("012345"),"Missing synthetic case")
            for r in rows:
                check(r['mode']=='fog' and int(r['bytes'])==w*h*4, "Wrong fog fixture")
                check(int(r["changed"])==0 and int(r["restored"])==0 and int(r["control"])>0,
                      "Fog output mismatch or inactive control")
                check(all(int(r[f"distinct{i}"])>1 for i in range(4)), "Constant channel")
                count+=1
                pixels+=w*h
    print(f"PASS {count} full-grid bilateral comparisons, {pixels:,} pixel locations")

def depth(name,grid):
    rows=read(f"{name}-seed.csv")
    labels=["seeded","negative","unseeded","unaligned","restored"]
    expected=[(k,v) for k in labels for v in (("color",) if k=="negative" else ("color","depthStencil"))]
    check(expected==[(x["variant"],x["attachment"]) for x in rows],"Incomplete depth sequence")
    w,h=GRIDS[grid]
    variants={}
    for r in rows:
        key=r["variant"],r["attachment"]
        variants[key]=r
        check(r["event"]==rows[0]["event"] and r["draws"]==rows[0]["draws"]
              and int(r["draws"])>20 and r["sample"]=="0","Wrong prepass event")
        check(int(r["bytes"])==w*h*(4 if r["attachment"]=="color" else 5),"Wrong depth target")
        check(re.fullmatch(r"[a-f0-9]{64}",r["sha256"]),"Bad digest")
        same=r["variant"] not in ("negative","unaligned")
        check((int(r["changed_bytes"])==0)==same and 0<=int(r["changed_bytes"])<=int(r["bytes"]),
              "Depth positive or negative control failed")
        check((variants["seeded",r["attachment"]]["sha256"]==r["sha256"])==same,"Depth digest mismatch")
    delta=sum(int(v["changed_bytes"]) for (k,_),v in variants.items() if k=="unaligned")
    print(f"PASS {name} depth. Identical attachments, deliberately removing jitter changes {delta:,} bytes")

def lighting(name,grid):
    rows=read(f"{name}.csv")
    check([x["variant"] for x in rows]==["specialized","restoredLights","marker","repeated"],
          "Incomplete lighting sequence")
    w,h=GRIDS[grid]
    for r in rows:
        check((int(r["width"]),int(r["height"]))==(w,h) and int(r["bytes"])==w*h*4,
              "Wrong scene size")
        check(all(r[k]==rows[0][k] and int(r[k])>0 for k in ("event","draws","replacements")),
              "Wrong lighting event or no variants")
        same=r["variant"]!="marker"
        check(re.fullmatch(r"[a-f0-9]{64}",r["sha256"]) and (r["sha256"]==rows[0]["sha256"])==same,
              "Lighting digest mismatch")
        check((int(r["changed"])==0)==same and (int(r["pixels"])==0)==same
              and 0<=int(r["pixels"])<=int(r["changed"])<=4*int(r["pixels"])<=w*h*4,
              "Lighting positive or negative control failed")
    print(f"PASS {name} main HDR. Restoring point lists identical, marker changes {int(rows[2]['pixels']):,} pixels")

if __name__=="__main__":
    synthetic()
    for name in ("city200lane","city200road"):
        depth(name,"balanced")
        lighting(name,"balanced")
