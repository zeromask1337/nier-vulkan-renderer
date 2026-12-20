#!/usr/bin/env python3
"""Archive anonymized timing data. Never copy binaries, private paths or live traces."""
from pathlib import Path
import contextlib, io, csv, gzip, os, statistics, shutil, sys, re, hashlib, struct
from stalls import trace, report, read, names
from bench import rows

lab=Path(__file__).resolve().parents[1]
dst=lab/"derived"

def save(p, data):
    if not isinstance(data,bytes):
        buf=io.StringIO()
        data=iter(data)
        first=next(data,None)
        if not first:return
        w=csv.DictWriter(buf,fieldnames=first.keys())
        w.writeheader();w.writerow(first);w.writerows(data)
        data=buf.getvalue().encode()
    if p.suffix==".gz":data=gzip.compress(data,compresslevel=4,mtime=0)
    if p.exists() and p.read_bytes()==data:return
    q=p.with_suffix(".tmp")
    q.write_bytes(data);q.replace(p)

def cpu(p,out):
    info=next(read(p/(p.name+".meta.csv")))
    if int(info["skipped"]) or int(info["errors"]):
        save(out/"trace.csv",[dict(complete=0,**info)])
        return
    with contextlib.redirect_stdout(io.StringIO()):
        z=trace(p);t=report(z)
    save(out/"timeline.csv.gz",t)
    m=next(read(p/"summary.csv"));a,b=int(m["start"]),int(m["stop"])
    residual=[abs(z["cvt"](x)-x-y) for x,y in
              ((x,((z["present"][f+z["shift"]][0]-x)+(z["present"][f+z["shift"]][1]-y))//2)
               for x,y,tid,k,f in z["d"][5] if f+z["shift"] in z["present"])]
    save(out/"trace.csv",[dict(complete=1,**info,
        shift=z["shift"],p99_qpc_ns=sorted(residual)[int(.99*len(residual))],
        cal_ns=max(int(r["deviation_ns"]) for r in z["cal"]),
        unsubmitted=len(z["unavailable"]),events=sum(len(events) for events in z["events"].values()))])
    include="StageWait StageFlush StageSignal InitLock AllocMem FreeMem KeepMem Position Shadow Depth Mesh Wind CopyCPU Light Find Hit Init".split()
    def events():
        for name in include:
            if name not in names:continue
            for t,e,tid,k,arg in z["events"].get(names.index(name),[]):
                if a<=t<=b:
                    yield dict(event=name,t_ns=t-a,elapsed_ns=e-t,tid=tid,arg=arg)
    save(out/"spans.csv.gz",events())
    for name in ["memory","clock"]:
        save(out/(name+".csv.gz"),(p/(p.name+"."+name+".csv")).read_bytes())
    def count(k,flag=None):
        return sum(a<=t<=b and (flag is None or arg==flag)
                   for t,e,tid,kind,arg in z["events"].get(names.index(k),[]))
    save(out/"submission.csv",[dict(explicit=count("Flush",0),sync=count("Flush",1),
          strong=count("Flush",2),weak=count("Flush",3),total=count("Flush"),
          requests=count("Submit"),dxvk=count("Execute"),chunks=count("Dispatch"),
          seeds=count("Seed"),variants=count("Light"),mapped=count("Map"),
          submit_vk=sum(a<=t<=b for t,b1,f,q in z["submits"].values()))])
    # Archive the exact raw input hashes used for reduction without including
    # captures, the Windows process image or raw Linux profile records.
    raw=[p/"d3d.bin",*sorted(p.glob(p.name+".*.csv"))]
    save(out/"sources.csv",[dict(name=f.name,size=f.stat().st_size,sha256=hashlib.sha256(f.read_bytes()).hexdigest()) for f in raw])

def archive(p, native, cursors):
    assert re.fullmatch(r"v[a-zA-Z0-9_]+",p.name)
    if not (p/"summary.csv").exists():raise ValueError((p,'not complete'))
    out=dst/p.name
    out.mkdir(exist_ok=True,parents=True)
    for name in ("summary","frames","gpu","camera","keytimes","steering"):
        q=p/(name+".csv")
        if not q.exists():
            if name in ("keytimes","steering"):continue
            raise FileNotFoundError(q)
        save(out/(q.name+("" if name=="summary" else ".gz")),q.read_bytes())
    if (p/"weak.csv").exists():save(out/"weak.csv",(p/"weak.csv").read_bytes())
    if native:save(out/"native.txt",b"Native 2560x1440 AA off\n")
    if (p/"d3d.bin").exists() and (cursors or not (out/"trace.csv").exists()):cpu(p,out)
    print(p.name,flush=True)

if __name__=="__main__":
    for raw in sys.argv[1:]:archive(Path(raw),os.getenv("NATIVE")=="1",os.getenv("REDO")=="1")
