"""Audit one contiguous batch. Every attempt counts, including interrupted pilots."""
from pathlib import Path
import math
import sys
from route import Curve,score,sample,read

ROOT=Path(__file__).resolve().parents[2]
REFERENCE=ROOT/"nvr22/results/pacing/v197Steer_01"

def evaluate(batch,curve):
    attempts=sorted(d for d in batch.iterdir() if d.is_dir() and d.name.isnumeric())
    if not attempts or [int(p.name) for p in attempts]!=list(range(len(attempts))):
        raise ValueError(f"{batch} is not a continuous series")
    for d in attempts:
        if not (d/"gate.csv").exists() and not (d/"gate.csv.gz").exists():
            yield d.name,0,"incomplete",None
            continue
        row,=read(d/"gate.csv")
        if row["result"]!="complete":
            if int(row["match"])!=0:raise ValueError("An aborted walk is never a success")
            yield d.name,0,row["result"],None
            continue
        data=read(d/"camera-sample.csv")
        path=[tuple(float(r[k]) for k in ("t","x","z","y","yaw")) for r in data]
        if len(path)!=251 or any(t!=i/10 for i,(t,*_) in enumerate(path)):
            raise ValueError("Invalid timeline")
        metrics=score(curve,path)
        for k,m in zip(("p95","max","end","yaw95","match"),metrics):
            if not math.isclose(m,float(row[k]),rel_tol=1e-8,abs_tol=1e-8):
                raise ValueError(f"{d.name} inconsistent {k}")
        yield d.name,metrics[4],row["result"],metrics[:4]

def qualify(rows):
    # Commission against the full batch. No sliding window, no best-of filter.
    return len(rows)>=20 and sum(r[1] for r in rows)*20>=len(rows)*19

def audit(batch):
    curve=Curve(sample(REFERENCE))
    rows=list(evaluate(batch,curve))
    passed=sum(r[1] for r in rows)
    print(f"{batch.name} {passed}/{len(rows)} passed. Gate", "met" if qualify(rows) else "unmet")
    for i,ok,what,metrics in rows:
        if not ok:print("  failed",i,what,metrics or "")
    return qualify(rows)
if __name__=="__main__":
    if len(sys.argv)<2:raise SystemExit("Pass each pilot directory")
    for name in sys.argv[1:]:audit(Path(name))
