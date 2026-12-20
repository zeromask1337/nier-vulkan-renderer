#!/usr/bin/env python3
"""Aggregate capture metrics by selected sample count. Report motion and stills separately."""
from pathlib import Path
import argparse,csv,math
from statistics import median
DEFAULT=Path(__file__).resolve().parents[1]/"results"/"replay"
def table(f):
    with open(f) as stream:return list(csv.DictReader(stream))
def compare(rows,area,kind,stationary):
    chosen=[r for r in rows if r["area"]==area and r["kind"]==kind and
            ((int(r['clip']) in (1,6)) == stationary)]
    if not chosen:return
    def total(k):return sum(float(x[k])*int(x["pixels"]) for x in chosen)
    result=dict(area=area,mask=kind,state='still' if stationary else 'moving',samples=sum(int(x['pixels']) for x in chosen))
    for k in ("trail","abs","temporal"):
        base=total("base_"+k);test=total("test_"+k)
        if not (math.isfinite(base) and math.isfinite(test)):raise ValueError("Invalid input")
        result[k]=round(base/result["samples"],7)
        result["new_"+k]=round(test/result["samples"],7)
        result[k+"_pct"]=round(100*(test/base-1),3) if base else None
    return result
def validate(root,pattern,check=True):
    rows=[]
    for n in range(1,10):
        clip=table(root/(pattern.format(n)+".csv"))
        if [int(r['frame']) for r in clip]!=list(range(40)):raise ValueError("Incomplete replay")
        for i,r in enumerate(clip):
            changed=int(r["changed"])
            if (i%8==7)!=(changed>=0):raise ValueError("Missing or unexpected checkpoint")
            if changed>0 and check:raise ValueError("Reference mismatch")
            if int(r["reset"]) and int(r["active"]):raise ValueError("Invalid mask after reset")
        rows.extend(clip[4:])
    return [round(median(float(r[t]) for r in rows),3) for t in ("motion_us","graph_us")]
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root',type=Path,default=DEFAULT)
    p.add_argument('--write',action='store_true')
    a=p.parse_args()
    base=validate(a.root,"plain{}")
    print("base motion/graph µs",base)
    print("zero gain motion/graph µs",validate(a.root,"zero{}"))
    results=[]
    for name in ['response','guarded','dual','final']:
        f=a.root/(name+'.csv')
        if not f.exists():continue
        samples=table(f)
        print(name,"motion/graph µs",validate(a.root,("active" if name=="response" else name)+"{}g0.8",False))
        for area in ("lower","upper","skyline"):
            for kind in ("high_contrast","stable","covered","revealed"):
                for still in (False,True):
                    row=compare(samples,area,kind,still)
                    if row is None:continue
                    if area=="lower" and kind in ("high_contrast","stable"):
                        print(" ",kind,row['state'],row['samples'],*(row[t+"_pct"] for t in ["trail","abs","temporal"]))
                    results.append(dict(method=name,**row))
    if a.write:
        with (a.root/"comparison.csv").open("w") as f:
            w=csv.DictWriter(f,fieldnames=results[0])
            w.writeheader();w.writerows(results)
