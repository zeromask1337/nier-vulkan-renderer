#!/usr/bin/env python3
"""Aggregate newly observed same-process task births and CPU sample locations.
Observations are a lower bound. Tasks that begin and end between scans are missed.
The module identifies where CPU cycles were sampled, not the thread creator.
"""
from pathlib import Path
import csv,sys
from collections import Counter
from statistics import median

def read(p):
    with p.open() as f:return list(csv.DictReader(f))

def report(p):
    tasks=read(p/'tasks.csv')
    hz=int(read(p/'clock.csv')[0]['ticks_per_second'])
    assert hz>0
    assert len({x['id'] for x in tasks})==len(tasks)
    starts=Counter(int(x['start_ticks']) for x in tasks)
    windows=Counter(int(x['first_ns']) for x in tasks)
    durations=[(int(x["last_ns"])-int(x["first_ns"]))/1e6 for x in tasks]
    counts=Counter()
    for r in read(p/'modules.csv'):counts[r['module']]+=int(r['samples'])
    totals={k:sum(int(r.get(k,0)) for r in tasks)
            for k in ('samples','lost','invalid','throttled','skipped','nonuser','other_id','retrograde')}
    if sum(counts.values())!=totals["samples"]:raise ValueError("unaccounted sample")
    print(p.name,len(tasks),'new tasks, ticks/s',hz,'median observed ms',round(median(durations),2))
    print(totals)
    print("first observed by batch",sorted(Counter(windows.values()).items()))
    print("same birth tick",sorted(Counter(starts.values()).items()))
    print("location",counts.most_common(6))
    if (p/'hot.csv').is_file():
        hot=Counter()
        for r in read(p/'hot.csv'):hot[int(r['game_rva_block'])]+=int(r['samples'])
        assert sum(hot.values())==counts['game']
        print("game regions (fine bins around pause loop)" if (p/"duration.csv").exists() else "game 64-byte regions",[(hex(k),v)for k,v in hot.most_common(8)])
    return tasks
if __name__=="__main__":
    for raw in sys.argv[1:]:report(Path(raw))
