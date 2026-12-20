#!/usr/bin/env python3
"""Find the six sparse draws and the full scene boundaries from the workload."""
import csv,sys
def events(file):
    with open(file) as f:
        return [r for r in csv.DictReader(f) if r["kind"]=="draw"]
f=events(sys.argv[1])
shaders=["b99f66eca72d9edccc2ccdad6232e54a604e56f1854c02bf2d1f0fddb1e6ca00",
         "024ccbd526d5ba90b6f7349aca2d8f225eb8d4580de4aa860be7fe51d5667381",
         "f3343ef332d15200fdc912d30c1190fdc57c76c59283876a8af45097b83d9302"]*2
start,=[i for i in range(len(f)-6) if [v["frag"] for v in f[i:i+6]]==shaders]
first=start+6
last=first
while last+1<len(f) and all(f[last+1][key]==f[first][key] for key in ["target","depth"]):
    last+=1
if last-first<100:
    raise RuntimeError("no main pass following effect")
print(*(r["event"] for r in f[start:first+1]),f[last]["event"])
