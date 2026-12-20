"""Audit historical controller targets versus the scoring reference."""
from pathlib import Path
import math,statistics
from route import Curve,score,sample
from pathcmp import read

def review(root,ref,old):
    totals=passed=target_old=would_stop=intercepted=0
    stops=[]
    for row in read(root/"trials.csv"):
        n=row["run"]
        if row["match"] not in ("0","1") or n=="v197Steer_01":continue
        samples=read(root/n/"steering.csv")
        post=[x for x in samples if 12.5<float(x["t"])<24]
        if not post:raise ValueError(n)
        def delta(point):
            expected=old[round(float(point["t"])*10)]
            return math.hypot(float(point["refX"])-expected[1],float(point["refZ"])-expected[2])
        target_old+=int(max(map(delta,post))<.0001)
        totals+=1
        passed+=int(row["match"])
        actual=sample(root/n)
        hits=[i/10 for i,(a,b) in enumerate(zip(ref.points,actual)) if math.dist(a[1:4],b[1:4])>2.5]
        if hits:
            stops.append(hits[0]);would_stop+=1
            intercepted+=1-int(row["match"])
    print(root.parts[-3],f"{passed}/{totals} passed, {target_old} followed legacy targets after the bend")
    print(f"2.5 m early stop on {would_stop} runs at median {statistics.median(stops):.2f} s, {intercepted} previously rejected")
    print(f"Saved trajectory time with this stop alone, excluding reset and approach, {sum(25-s for s in stops):.1f} s")

if __name__=="__main__":
    root=Path(__file__).resolve().parents[2]
    ref=Curve(sample(root/"nvr22/results/pacing/v197Steer_01"))
    old=sample(root/"nvr2/results/v193Bmove")
    print("Legacy target scored by controller reference. P95, maximum, end, yaw P95, pass")
    print(score(ref,old))
    for folder in ("nvr21","nvr22"):
        review(root/folder/"results/pacing",ref,old)
