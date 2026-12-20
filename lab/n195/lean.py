#!/usr/bin/env python3
"""Attribute synchronous stalls by Wine thread and align with the external present log.
No GPU completion timestamps are inferred from CPU timestamps.
"""
from pathlib import Path
from collections import Counter,defaultdict
import argparse, csv, gzip, struct, sys
from statistics import median
from stalls import align,read
from intervals import Intervals

def lean_names():
    text=Path(__file__).with_name("lean.h").read_text().split("enum Kind : u32 {")[1].split("}")[0]
    return ["unused"]+[x.split("=")[0].strip() for x in text.split(",")]

def calibrate(anchors):
    """Fit TSC cycles to nanoseconds using short, bracketed Wine QPC samples."""
    usable=sorted(((a+b)//2,qpc*100) for a,b,_,_,qpc in anchors if 0<=b-a<=12000)
    if len(usable)<24:raise ValueError("insufficient bracketed TSC clock samples")
    base_t,base_ns=usable[0]
    split=len(usable)//2
    slopes=[(n1-n0)/(t1-t0) for (t0,n0),(t1,n1) in zip(usable,usable[split:]) if t1>t0]
    ns_per_tick=median(slopes)
    if not .1<ns_per_tick<2:raise ValueError("invalid TSC frequency")
    offset=round(median(ns-base_ns-(t-base_t)*ns_per_tick for t,ns in usable))
    def convert(t):
        return base_ns+offset+round((t-base_t)*ns_per_tick)
    residual=sorted(abs(convert(t)-ns) for t,ns in usable)
    p99=residual[int(.99*len(residual))]
    if p99>10000 or max(residual)>50000:
        raise ValueError(f"TSC alignment failed p99={p99} ns max={max(residual)} ns")
    return convert,dict(mhz=round(1000/ns_per_tick,4),anchors=len(usable),p99_ns=p99,max_ns=max(residual))

def load_trace(path):
    names=lean_names()
    data=defaultdict(list)
    target=path/"lean.bin"
    with (target.open('rb') if target.exists() else gzip.open(str(target)+".gz","rb")) as f:
        for t,b,tid,k,v in struct.iter_unpack("<QQIIQ",f.read()):
            if t>b or not tid or not 1<=k<len(names):raise ValueError("partial event")
            data[names[k]].append((t,b,tid,k,v))
    if "Clock" in data:
        convert,fit=calibrate(data["Clock"])
        print("TSC",fit)
    else:
        convert=lambda t:t*100
    for key,group in data.items():
        data[key]=sorted((convert(t),convert(b),tid,k,x) for t,b,tid,k,x in group)
    threads={row[2] for row in data["Game"]}
    if len(threads)!=1:raise ValueError("ambiguous game thread")
    return data,threads.pop()

def route(x):
    return x&0xffffffff,x>>32&255,x>>40&255,x>>48&255,x>>56

def inspect(path,detail=False,save=None):
    rows,main=load_trace(path)
    frames=list(read(path/"frames.csv"))
    meta,=read(path/"summary.csv")
    start,stop=int(meta["start"]),int(meta["stop"])
    present={int(f["frame"]):(int(f["mono_ns"]),int(f["mono_ns"])+round(float(f["present_ms"])*1e6)) for f in frames}
    # Restrict the input to the captured segment in the pilot. For a full
    # recording this also removes controller setup and capture drain time.
    off,cvt=align({5:rows["Present"]},present)
    clockshift=median(cvt(p[0])-p[0] for p in rows["Present"])
    left=max(start,cvt(rows["Present"][0][0]))
    right=min(stop,cvt(rows["Present"][-1][1]))
    def select(group):
        return [(cvt(t),cvt(b),tid,k,x) for t,b,tid,k,x in group if
                t+clockshift<right+500000 and b+clockshift>=left-500000 and cvt(t)<right and cvt(b)>=left]
    # The common allocation point is deliberately excluded from interval indexes.
    events={k:select(g) for k,g in rows.items() if k not in ("MemRoute","Access","BudgetRefusal","Attempt")}
    intervals=defaultdict(lambda:Intervals([]),{k:Intervals(g) for k,g in events.items()})
    count=sum(left<=t<right for t,b in present.values())
    print(path.name,"main",main, "coverage",round((right-left)/1e9,3),"s",count,"presents")
    def group(tag):
        for t,b,tid,k,x in rows.get(tag,[]):
            if t+clockshift<left-500000 or t+clockshift>=right+500000:continue
            if left<=cvt(t)<right:yield x
    def mib(values):return round(sum(values)/2**20,3)
    print("copy MiB",mib(group("CopyCPU")),"hits",len(events.get("Hit",[])),
          mib(group("Hit")),"hit MiB; texture creates",len(events.get("Texture",[])))
    routes=Counter(route(x) for x in group("MemRoute"))
    fallback=Counter({key:n for key,n in routes.items() if key[1]&1 and key[3]==1})
    print("fallback",sum(fallback.values()),"requests, MiB/Present",round(sum(k[0]*n for k,n in fallback.items())/count/2**20,4),
          "driver alloc",len(events.get("VkAllocate",[])), "budget refusals",sum(1 for _ in group("BudgetRefusal")))
    if detail:
        print("fallback size/flags/type/heap/path",fallback.most_common(6))
        print("discard size/binding/properties",Counter((v&0xffffffff,v>>32&65535,v>>48) for v in group("Access")).most_common(10))
        for t,b,tid,k,x in events.get("CopyCPU",[]):
            if x>=1<<20:print("upload",round((t-start)/1e9,3),tid,x,round((b-t)/1e6,3))
        print("cache hits",Counter(group("Hit")).most_common(24))
    # Use aligned external present intervals for overlap. Also measure
    # differences between consecutive application Present calls for the
    # main thread. The two can be offset by queued work.
    stages=("Dispatch","EnqueueWait","EnqueueInsert","EnqueueSignal","EnqueueUnlock",
            "Map","MapCopy","MapLock","Discard","Throttle","Unmap","Mirror","Sync","Resource",
            "Flush","Latency","InitLock","DestroyBuffer","DestroyTexture","BufferSlow",
            "Buffer","Texture","Find","CopyCPU","DriverFree","VkAllocate")
    app={i+off:(t,b) for t,b,tid,k,i in events["Game"]}
    peak=defaultdict(list)
    for k in stages:
        for t,b,tid,_,v in events.get(k,[]):
            peak[k,tid==main].append((b-t,t,v))
    for (name,is_main),items in sorted(peak.items()):
        mx,t,x=max(items)
        if mx>=500000 or detail and mx>=100000:
            print("  %-6s %-15s n=%d >1ms=%d max=%.3f at %.3f arg=%s"%(
                "main" if is_main else "worker",name,len(items),sum(a>1e6 for a,*_ in items),
                mx/1e6,(t-start)/1e9,x))
    windows=[]
    for f in frames:
        i=int(f["frame"])
        if i not in app or i-1 not in app or i not in present or i-1 not in present:continue
        t,b=present[i-1][0],present[i][0]
        if t<left or b>right:continue
        u,v=app[i-1][0],app[i][0]
        r=dict(frame=i,ts=(b-start)/1e9,present_ms=(b-t)/1e6,app_ms=(v-u)/1e6,
               app_start_s=(u-start)/1e9,call_ms=(app[i-1][1]-u)/1e6)
        for tag in stages:
            r[tag]=intervals[tag].peak(u,v,main)/1e6
        for tag in ("Find","CopyCPU","Buffer","Texture","VkAllocate","DriverFree","InitLock","DestroyBuffer","DestroyTexture"):
            r["other_"+tag]=intervals[tag].peak(u,v,main,True)/1e6
        windows.append(r)
    if not windows:raise ValueError("no correlated frames")
    if save:
        dest=Path(save)/(path.name+".csv.gz")
        with gzip.open(dest,"xt") as f:
            w=csv.DictWriter(f,fieldnames=windows[0])
            w.writeheader()
            w.writerows(windows)
    if detail:
        for r in sorted(windows,key=lambda r:-r["app_ms"])[:6]:
            print("  app %d %.3fs %.3fms"%(r["frame"],r["app_start_s"],r["app_ms"]),
                " ".join(f"{key}={r[key]:.2f}" for key in stages if r[key]>.4))
    return windows

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--save",type=Path)
    parser.add_argument("--detail",action="store_true")
    parser.add_argument("paths",type=Path,nargs="+")
    args=parser.parse_args()
    for path in args.paths:
        inspect(path,args.detail,args.save)
