#!/usr/bin/env python3
"""Check a three-way crossover, including runs with route deviations."""
import argparse
from itertools import permutations, combinations
from pathlib import Path
from statistics import mean, median
from paired import rows
from pacing import trial, check, metrics, paired_stats, ROOT, BUDGET, COLUMNS

def blocks(root, name, modes, skip_cold=False, latin=False, four=False):
    check(not (latin and four), "Choose a single schedule")
    paths = sorted(p for p in root.glob(name + "_*") if p.is_dir())
    if skip_cold:
        check(paths and paths[0].name == f"{name}_00", "Missing cold traversal")
        (cold, _), = trial(paths.pop(0), root / "v197Steer_01")
        check(cold["mode"] == modes[-1], "Wrong cold treatment")
        print("First traversal", cold["mode"], "fps={fps:.3f} p99={p99_ms:.4f} "
              "late={late_pct:.3f}% worst={worst:.2f} pipelines={pipelines} match={match}".format(**cold))
    expected=9 if latin else 12 if four else 18
    check(len(paths) == expected, f"{name} needs {expected} completed trials")
    order = []
    windows = []
    for i, p in enumerate(paths, start=int(skip_cold)):
        check(p.name == f"{name}_{i:02}", "Wrong run sequence")
        (m, ms), = trial(p,root / "v197Steer_01")
        check("match" in m, "Missing route samples")
        check(len(ms) > 2000, "Too few intervals")
        window, = rows(p/"summary.csv")
        start, end = int(window["start"]), int(window["stop"])
        check(not order or start > last, "Nonsequential runs")
        check(abs((end - start) / 1e9 - 25) < .02, "Wrong route duration")
        last = end
        order.append(m["mode"])
        windows.append((m,ms))
    triples=list(zip(order[::3],order[1::3],order[2::3]))
    if four:
        check(len(set(triples))==4 and all(sorted(t)==sorted(modes) for t in triples),
              "Four distinct treatment orders required")
        for a,b in combinations(modes,2):
            check(sum(t.index(a)<t.index(b) for t in triples)==2,"Unbalanced treatment pair")
    elif latin:
        check(all(sorted(seq)==sorted(modes) for seq in [*triples,*zip(*triples)]),
              "Expected a Latin square of three treatments")
    else:
        check(sorted(triples) == sorted(permutations(modes)), "Expected each treatment order once")
    return windows

def pool(entries):
    ms = [x for _, values in entries for x in values]
    s = metrics(ms)
    # A streak cannot continue across a boundary between trials.
    s["streak"] = max(m["streak"] for m, _ in entries)
    s["runs"] = len(entries)
    s["avg_excess"] = s["excess"] / len(entries)
    s["avg_long"] = s["long"] / len(entries)
    s["avg_p99"] = mean(m["p99_ms"] for m, _ in entries)
    s["pipelines"] = sum(m["pipelines"] for m, _ in entries)
    return s

def report(windows, modes):
    for match in [True,False]:
        for mode in modes:
            entries = [(m,ms) for m,ms in windows if m["mode"]==mode and (m["match"] or not match)]
            if entries:
                s = pool(entries)
                print("matched" if match else "all", mode, "runs={runs} fps={fps:.3f} "
                    "p99={p99_ms:.4f} late={late_pct:.3f}% worst={worst:.2f} "
                    "max_streak={streak} >12ms/run={avg_long:.2f} excess/run={avg_excess:.2f} "
                    "pipelines={pipelines}".format(**s))
        for a,b in combinations(modes,2):
            selected=[(m,ms) for m,ms in windows if m["mode"] in (a,b)]
            if match and not any(l[0]["match"] and r[0]["match"]
                                 for l,r in zip(selected[::2],selected[1::2])):
                print("No paired matches for",a,b)
                continue
            stats, dropped=paired_stats(selected,a,b,match=match)
            print(a, "minus", b, "paired blocks", stats[0]["pairs"], "excluded", dropped)
            if match:
                pairs=[(l,r) for l,r in zip(selected[::2],selected[1::2])
                       if l[0]["match"] and r[0]["match"]]
                clean=[p for p in pairs if all(not e[0]["pipelines"] for e in p)]
                for label,subset in [("paired",pairs),("without pipeline creation",clean)]:
                    if not subset or (label!="paired" and len(subset)==len(pairs)):continue
                    for mode in (a,b):
                        s=pool([e for p in subset for e in p if e[0]["mode"]==mode])
                        print(" ",label,mode,"n={runs} fps={fps:.3f} p99={p99_ms:.4f} "
                              "late={late_pct:.3f}% worst={worst:.2f} streak={streak} "
                              ">12ms/run={avg_long:.2f} excess/run={avg_excess:.2f}".format(**s))
            for s in stats:
                if s["metric"] in ("p99_ms","mean_ms","long","late_pct","excess"):
                    print("  {metric} {delta:+.4f} 95% [{lower:+.4f}, {upper:+.4f}] "
                          "improved {improved}/{pairs}".format(**s))

if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root", type=Path, default=ROOT)
    p.add_argument("--series", default="v199Move")
    p.add_argument("--skip-cold", action="store_true", help="Report trial 00 separately")
    p.add_argument("--latin", action="store_true", help="Three blocks, each treatment once per position")
    p.add_argument("--four", action="store_true", help="Four distinct orders, every pair balanced")
    p.add_argument("--modes", nargs=3, default=["0","3656","7752"])
    args=p.parse_args()
    report(blocks(args.root,args.series,args.modes,args.skip_cold,args.latin,args.four), args.modes)
