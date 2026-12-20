#!/usr/bin/env python3
"""Measure a fixed route or alternate stationary passes on the private display.
Run from the lab root. Only new observations are read from long-running logs."""
from pathlib import Path
import csv, os, sys, time, subprocess as sub, statistics, math, re, json, shutil
import signal
from time import monotonic_ns as now
from statistics import median, mean

def rows(path):
    with open(path,newline='') as f:return list(csv.DictReader(f))

def percentile(x,p):
    return sorted(x)[min(len(x)-1,int(p*len(x)))]

def window(i,mode,a,b,policy,data,tele):
    frames=[r for r in data if a<int(r['mono_ns'])-int(1e6*float(r['dt_ms'])) and int(r['mono_ns'])<=b]
    probes = [x for x in tele if x["mono_ns"] < b and x["mono_ns"]+x["probe_ns"] > a]
    if policy == "edge":
        assert not probes, "Unexpected NVML poll during a boundary-only window"
        gpu = [max((x for x in tele if x["mono_ns"]+x["probe_ns"] <= a), key=lambda x:x["mono_ns"]),
               min((x for x in tele if x["mono_ns"] >= b), key=lambda x:x["mono_ns"])]
    else:
        gpu = probes
    assert len(frames)>20 and gpu
    assert all(int(x['result']) in (0,1000001003) for x in frames)
    assert all(int(y['frame'])==int(x['frame'])+1 and
               abs(int(y['mono_ns'])-int(x['mono_ns'])-1e6*float(y['dt_ms']))<1.1 for x,y in zip(frames,frames[1:]))
    ms=[float(r['dt_ms']) for r in frames]
    assert sum(ms)>(b-a)/1e6-max(50.,max(ms)*3)
    def avg(k,data=frames):
        return round(mean(float(r[k]) for r in data),5)
    limit=1000/120
    streak=longest=0
    for v in ms:
        streak=streak+1 if v>limit else 0
        longest=max(streak,longest)
    return dict(i=i,mode=mode,start=a,stop=b,telemetry=policy,polls=len(probes),frames=len(ms),
       mean_ms=avg("dt_ms"),fps=round(1000/mean(ms),4),median_ms=round(median(ms),4),
       p99_ms=round(percentile(ms,.99),4),indexed=avg("indexed"),draws=avg("draws"),passes=avg("passes"),
       pipelines=sum(int(r["pipelines"]) for r in frames),MHz=avg("core_mhz",gpu),GPU=avg("gpu_pct",gpu),
       C=avg("temp_c",gpu),W=avg("power_w",gpu),
       late=sum(t>limit for t in ms),streak=longest,excess=round(sum(max(t-limit,0) for t in ms),3),
       long=sum(t>12 for t in ms),worst=round(max(ms),4),low_mhz=min(int(r['core_mhz']) for r in gpu),
       throttle=sum(int(r.get("throttle",0))!=0 for r in gpu))

def atomic(path,x):
    p=Path(path);t=p.with_suffix(".btmp");t.write_text(str(x)+"\n");t.replace(p)
def until(t):
    left=(t-now())/1e9
    if left>0:time.sleep(left)
def subset(path,pos):
    with open(path,"rb") as f:
        header=f.readline().decode().strip().split(",")
        f.seek(max(f.tell(),pos))
        if pos>len(','.join(header))+1:f.readline()
        return list(csv.DictReader([r.decode().rstrip() for r in f.readlines() if r.endswith(b"\n")],fieldnames=header))
def save(path,data):
    with open(path,"w",newline="") as out:
        w=csv.DictWriter(out,fieldnames=data[0].keys());w.writeheader();w.writerows(data)

def measure(pid,label,order,seconds,commands,settle,move=None,pre=None):
    if not __debug__:
        raise RuntimeError("Run benchmarks with validation enabled")
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
    from bench_lock import exclusive
    with exclusive():
        return _measure(pid,label,order,seconds,commands,settle,move,pre)

def _measure(pid,label,order,seconds,commands,settle,move,pre):
    assert re.fullmatch(r"[a-zA-Z0-9_-]+",label)
    root=Path("test")/label
    f=Path("logs")/f"frames-{pid}.csv"
    pos=max(0,f.stat().st_size-8192)
    root.mkdir()
    startcam=max(Path("cam").stat().st_size-512,0)
    windows=[]
    from gpu import Sampler
    tele=[]
    with Sampler() as sampler:
        if pre:pre()
        for i,val in enumerate(order.split(",")):
            policy="edge"
            for name,ctrl in zip(commands,val.split("."),strict=True):
                if name=="@mask":
                    from control import switch
                    switch(int(ctrl))
                elif name=="@poll":
                    policy={"0":"edge","1":"50ms"}[ctrl]
                else:atomic(name,ctrl)
            deadline=now()+int(settle*1e9)
            monitor=None
            if os.environ.get("PROBE_DEVICE"):
                output=root/("system.csv" if i==0 else f"system{i}.csv")
                monitor=sub.Popen([sys.executable,"-B",str(Path(__file__).with_name("sysprobe.py")),
                    str(pid),os.environ["PROBE_DEVICE"],str(deadline-250_000_000),
                    str(deadline+int(seconds*1e9)+250_000_000),str(output)])
            if move:actor=move(deadline,root)
            until(deadline-110_000_000)
            tele.append(sampler.read())
            until(deadline)
            a=now()
            stop=a+int(seconds*1e9)
            if policy=="50ms":
                tick=a+25_000_000
                while tick < stop-12_000_000:
                    until(tick)
                    tele.append(sampler.read())
                    tick=now()+50_000_000
            if move:
                # A rejected pilot releases its keys and exits as soon as the
                # camera leaves tolerance. Do not spend the remaining window
                # accepting samples for an invalid path.
                try:
                    code=actor.wait(timeout=max(0,(stop-now())/1e9))
                except sub.TimeoutExpired:
                    pass
                else:
                    if code:
                        if monitor and monitor.poll() is None:
                            monitor.terminate()
                            monitor.wait(timeout=5)
                        raise RuntimeError(f"Movement rejected, actor status {code}")
            until(stop)
            b=now()
            windows.append([i,val,a,b,policy])
            until(b+80_000_000)
            tele.append(sampler.read())
            if move and actor.wait(timeout=6)!=0:
                raise RuntimeError("Incomplete movement")
            if monitor and monitor.wait(timeout=6)!=0:
                raise RuntimeError("Missing I/O telemetry")
            time.sleep(.44)
    save(root/"gpu.csv",tele)
    data=subset(f,pos)
    assert data[-1] and int(data[-1]['mono_ns'])>=windows[-1][3]
    data=[r for r in data if windows[0][2]<=int(r["mono_ns"])<=windows[-1][3]]
    save(root/"frames.csv",data)
    report=[window(*w,data,tele) for w in windows]
    save(root/"summary.csv",report)
    with open("cam","rb") as c:
        c.seek(startcam)
        if startcam:c.readline()
        samples=[r.decode().strip() for r in c if r.endswith(b"\n") and r.count(b",")==9]
        (root/"camera.csv").write_text("frame,x,y,z,rx,ry,rz,fx,fy,fz\n"+"\n".join(samples)+"\n")
    for r in report:print(label,*[r[k] for k in ("i","mode","frames","fps","median_ms","p99_ms","late","long","worst","excess","pipelines","MHz","C","throttle")])
    return report


if __name__=="__main__":
    pid,name,order,seconds,*commands=sys.argv[1:]
    measure(pid,name,order,float(seconds),commands or ["trial"],float(os.getenv("SETTLE","1.2")))
