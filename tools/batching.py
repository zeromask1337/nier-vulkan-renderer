#!/usr/bin/env python3
"""Compare optional batching policies using one viewpoint and a balanced moving sequence."""
from statistics import median
from itertools import permutations
from paired import rows
from pacing import trial, check, ROOT, paired_stats
from blocks import blocks, report, pool

NAMES={"32456":"usual", "65224":"18 chunks", "97992":"40 chunks"}
def static(root=ROOT):
    data=[]
    for i in range(18):
        p=root/f"v203Weak_{i:02d}"
        (m,ms),=trial(p)
        w,=rows(p/"weak.csv")
        check(w["mask"]==m["mode"],"Mismatched policy")
        data.append((m,ms,w))
    order=[m["mode"] for m,ms,w in data]
    check(sorted(zip(order[::3],order[1::3],order[2::3]))==sorted(permutations(NAMES)), "Bad ordering")
    for mode,name in NAMES.items():
        group=[(m,ms,w) for m,ms,w in data if m["mode"]==mode]
        s=pool([(m,ms) for m,ms,w in group])
        def per(k):
            return sum(int(w[k]) for m,ms,w in group)/sum(int(w["games"]) for m,ms,w in group)
        print(f"{name} stationary {s['fps']:.2f} FPS, p99 {s['p99_ms']:.3f} ms, "
              f"weak {per('weak'):.3f}, sync {per('sync'):.3f}, requests {per('submissions'):.3f} per frame")
    for mode in list(NAMES)[1:]:
        stats,_=paired_stats([(m,ms) for m,ms,w in data if m["mode"] in ("32456",mode)],"32456",mode)
        for k in stats[:2]:
            print(NAMES[mode],"{metric} {delta:+.4f} [{lower:+.4f},{upper:+.4f}], improved {improved}/{pairs}".format(**k))

def moving(root=ROOT):
    modes=list(NAMES)
    data=blocks(root,"v203R",modes,True,True)
    sums={r["run"]:r for r in rows(root/"stalls.csv")}
    print("Moving with CPU and GPU tracing enabled")
    for mode,name in NAMES.items():
        g=[sums[m["run"]] for m,ms in data if m["mode"]==mode and m["match"]]
        if not g:
            print(name, "no matched route")
            continue
        print(name, "matched",len(g),"of",sum(m["mode"]==mode for m,_ in data))
        check(all(x["mode"]==mode for x in g),"Counter mode")
        def ratio(k):
            return sum(int(x[k]) for x in g)/sum(int(x["frames"]) for x in g)
        print(f"{name} weak {ratio('weak'):.3f}, sync {ratio('sync'):.3f}, Vulkan submits "
              f"{ratio('submit_vk'):.3f} per frame, median dry time {median(float(x['dry_ms']) for x in g):.2f} ms")
    report(data,modes)
if __name__=="__main__":
    static()
    moving()
