"""Private stationary A/B screen at the southern overlook, on a screen build."""
from pathlib import Path
import math
import os
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent / "n195"))
import control
from bench import measure

def counters():
    with control.file.open("rb") as f:
        return struct.unpack("<8I",f.read(32))[6:]

def check(pid):
    process=Path("/proc")/str(int(pid))
    if (process/"comm").read_text().strip()!="NieRAutomata.ex":
        raise RuntimeError("Not the game process")
    if str(control.file.resolve()) not in (process/"maps").read_text():
        raise RuntimeError("Not the matching private test session")
    with open("cam","rb") as camera:
        camera.seek(max(0,os.fstat(camera.fileno()).st_size-512))
        c=list(map(float,camera.read().split(b"\n")[-2].split(b",")))
    if not (math.hypot(c[1]-247.35,c[3]-69.55)<1.9 and abs(math.degrees(math.atan2(c[9],c[7]))-115.9)<2.8):
        raise ValueError(f"Outside stationary target {c}")
    return c

def run(pid,label,first,second,seconds="6.1",reverse=False):
    a,b=int(first),int(second)
    if a==b or not (0<=a<16 and 0<=b<16) or not 1<=float(seconds)<=120:
        raise ValueError("Check masks or duration")
    order=[a,b,b,a,a,b]
    if reverse:
        order.extend([b,a,b,a,a,b])
    print(check(pid))
    before=counters()
    previous=control.read()[1]
    try:
        trials=measure(pid,label,",".join(map(str,order)),float(seconds),["@mask"],.98)
        print(check(pid))
        if any(t["polls"] or t["throttle"] or t["pipelines"] for t in trials):
            raise RuntimeError("Reject interrupted block")
        delta=[(x-y)&0xffffffff for x,y in zip(counters(),before)]
        if (a|b)&2 and not delta[0] or (a|b)&4 and not delta[1]:
            raise RuntimeError("Requested shader substitution did not fire")
        (Path("test")/label/"verified.txt").write_text("lighting and depth binds "+str(delta)+"\n")
        print(delta)
    finally:
        control.switch(previous)

if __name__=="__main__":
    run(*sys.argv[1:])
