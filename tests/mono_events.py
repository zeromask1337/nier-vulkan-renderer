#!/usr/bin/env python3
"""Locate D24 prepass, shadow mask and main draw group from a private trace."""
import sys,csv
with open(sys.argv[1]) as f:
    draws=[r for r in csv.DictReader(f) if r["kind"]=="draw"]
mask=[r for r in draws if r["frag"] in ("2952dda34e38a08c46269f2937ec3d349f8797cbb1cfca473c83d13f7ea82757","97670df9785fea9bc449329c67e4e5f2963d0f6585a58d998c79b5df6a53132a","c6a42cc80f18bd457c9dbe26896013ade46f54a684459a21588ad13f739ad1cb")]
if len(mask)!=2 or mask[0]["depth"]=="0":
    raise ValueError("expected packed and reference mask")
first=int(mask[0]["event"])
pre=[r for r in draws if int(r["event"])<first and r["depth"]!="0" and r["frag"].strip("0") and r["target"]!="0"]
before=next(r for r in reversed(pre) if r['vert'].startswith(('94615c','a0f4d5','993628','8ed1a9')) or r['frag'].startswith('20c974'))
if any(before["depth"]!=m["depth"] for m in mask):
    raise ValueError("different prepass depth")
scene=[r for r in draws if int(r["event"])>int(mask[-1]["event"]) and r["depth"]==before["depth"] and r["count"]!="4"]
print(first,mask[1]["event"] if len(mask)==2 else 0,scene[0]["event"],before["event"])
