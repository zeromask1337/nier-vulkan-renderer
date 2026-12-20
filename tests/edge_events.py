#!/usr/bin/env python3
"""Locate D24 prepass, shadow mask and main draw group from a private trace."""
import sys,csv
with open(sys.argv[1]) as f:
    draws=[r for r in csv.DictReader(f) if r["kind"]=="draw"]
cascades = ("2952dda34e38a08c46269f2937ec3d349f8797cbb1cfca473c83d13f7ea82757",
            "c6a42cc80f18bd457c9dbe26896013ade46f54a684459a21588ad13f739ad1cb")
projectors = ("80db319b9ae3a9978692ccf9636a48b0ad2794a9826a68883b184954507057e8",
              "40b17179e6dffc32fe0c438ecc2b08c017c4424dc35cf7353438a338e2731501")
mask=[r for r in draws if r["frag"] in cascades+projectors]
if len(mask)<4 or mask[0]["depth"]!="0":
    raise ValueError("no direct shadow draw")
pair = projectors if mask[0]["frag"]==projectors[0] else cascades
if mask[0]["frag"]!=pair[0] or any(row["frag"]!=pair[1] for row in mask[1:]):
    raise ValueError("ambiguous mask family")
first=int(mask[0]["event"])
pre=[r for r in draws if int(r["event"])<first and r["depth"]!="0" and r["frag"].strip("0") and r["target"]!="0"]
# Alpha-tested geometry may follow the opaque material group.
before=next(r for r in reversed(pre) if r["depth"]==mask[-1]["depth"])
if before["depth"]!=mask[-1]["depth"] or any(d["depth"]!="0" or d["target"]!=mask[-1]["target"] for d in mask[1:-1]):
    raise ValueError("different prepass depth")
scene=[r for r in draws if int(r["event"])>int(mask[-1]["event"]) and r["depth"]==before["depth"] and r["count"]!="4"]
print(first,mask[-1]["event"],scene[0]["event"],before["event"],*(m["event"] for m in mask[1:-1]))
