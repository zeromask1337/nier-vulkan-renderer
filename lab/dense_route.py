"""Independently verify all camera records, including between steering polls."""
from pathlib import Path
import math
import csv
import gzip
import argparse
from route import Curve, sample, read, score, LIMIT
from score_pilot import REFERENCE,qualify

def export(root,frames,cam):
    # The controller stores its fixed monotonic time origin in every key row.
    # A reduced timebase is enough. Never use pilot frame durations as FPS data.
    times={}
    with frames.open() as f:
        for r in csv.DictReader(f):
            if r.get("mono_ns"):
                times[int(r["frame"])]=int(r["mono_ns"])
    points=[]
    with cam.open() as f:
        for r in csv.reader(f):
            if len(r)==10 and int(r[0]) in times:
                points.append([r[0],r[1],r[2],r[3],r[7],r[9]])
    for p in sorted(d for d in root.iterdir() if d.is_dir() and d.name.isnumeric()):
        if not (p/"camera-sample.csv.gz").exists():continue
        keys=read(p/"keytimes.csv")
        origins={int(r["in_ns"])-round(float(r["start_s"])*1e9) for r in keys}
        if len(keys)!=4 or len(origins)!=1:raise ValueError(f"{p} inconsistent key times")
        origin,=origins
        selected=[r for r in points if 0<=times[int(r[0])]-origin<=25_000_000_000]
        if len(selected)<200:raise ValueError(f"{p} missing observations")
        def store(name,heading,records):
            with gzip.open(p/(name+".csv.gz"),"wt",newline="") as stream:
                out=csv.writer(stream)
                out.writerow(heading.split(","))
                out.writerows(records)
        store("summary","start",[[origin]])
        store("frames","frame,mono_ns",[[r[0],times[int(r[0])]] for r in selected])
        store("camera","frame,x,y,z,fx,fz",selected)

def check(root):
    ref=Curve(sample(REFERENCE))
    rows=[]
    for p in sorted(d for d in root.iterdir() if d.is_dir() and d.name.isnumeric()):
        if int(p.name)!=len(rows):raise ValueError("Nonconsecutive attempt indices")
        if not (p/"camera.csv.gz").is_file():
            rows.append((p.name,0,"incomplete",0,0,0,0,0))
            continue
        checked=read(p/"gate.csv")[0]
        p95,maximum,end,yaw,matched=score(ref,sample(p))
        origin=int(read(p/"summary.csv")[0]["start"])
        times={int(r["frame"]):(int(r["mono_ns"])-origin)*1.e-9 for r in read(p/"frames.csv")}
        points=read(p/"camera.csv")
        raw=max(ref.error(times[int(r["frame"])],float(r["x"]),float(r["z"]),float(r["y"]),
                math.degrees(math.atan2(float(r["fz"]),float(r["fx"]))))[0] for r in points)
        valid=matched and raw<=LIMIT and checked["match"]=="1"
        rows.append((p.name,int(valid),len(points),p95,maximum,end,yaw,raw))
    print("trial,pass,observations,p95_m,max_m,end_m,p95_yaw_deg,raw_max_m")
    for row in rows:print(",".join(str(round(x,6)) if isinstance(x,float) else str(x) for x in row))
    return rows

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("batch",type=Path)
    parser.add_argument("--export",nargs=2,type=Path,metavar=("FRAMES","CAMERA"))
    args=parser.parse_args()
    if args.export:export(args.batch,*args.export)
    passed=check(args.batch)
    raise SystemExit(0 if qualify(passed) else 1)
