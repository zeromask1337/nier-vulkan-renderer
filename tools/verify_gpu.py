#!/usr/bin/env python3
"""Pair the diagnostic renderer records with calibrated GPU bursts."""
from analyze import read, write, require
import argparse
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('gpu',type=Path)
p.add_argument('renders',type=Path)
args=p.parse_args()
data=read(args.renders)
bursts=read(args.gpu/'bursts.csv')
require(len(bursts)==16,'missing burst')
rows=[]
compact=[]
for b in bursts:
    active=int(b['scene'][-1])
    begin=int(b['begin_ns'])
    end=int(b['end_ns'])
    records=[s for s in data if begin-1_000_000 < int(s['ns']) <= end+1_000_000]
    require(len(records)==80, 'timestamps did not align')
    require(all(int(s['enabled'])==active and not int(s['failed']) and int(s['programs'])>=3 for s in records),
            'not in expected mode')
    counts={k:int(records[-1][k])-int(records[0][k]) for k in ('rigid','instanced','skinned')}
    require(all((n>0 if active else n==0) for n in counts.values()),'no evidence of depth work')
    rows.append(dict(run=b['run'],enabled=active,**counts))
    compact.extend(records)
write(args.gpu/'matched.csv',rows)
if args.renders.resolve()!=(args.gpu/'renderer.csv').resolve():
    write(args.gpu/'renderer.csv',compact)
print(len(rows),'GPU bursts matched the expected depth renderer modes')
