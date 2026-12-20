from stalls import *
import contextlib,io
def brief(p):
    def metrics(v):
        return len(v),round(sum(v),2),round(max(v or [0]),2)
    if not (p/"summary.csv").exists():return
    s=next(read(p/"summary.csv"))
    short={k:round(float(s[k]),2) for k in ("fps","p99_ms","late","excess","long","worst")}
    if not (p/"d3d.bin").exists():print(p.name,s["mode"],*short.values());return
    with contextlib.redirect_stdout(io.StringIO()):
        z=trace(p);out=report(z)
    a=int(s["start"]);b=int(s["stop"])
    v={k:[(t,e,tid,arg)for t,e,tid,n,arg in vs if a<=t<=b]for k,vs in z["events"].items()}
    waits=lambda k:[(e-t)/1e6 for t,e,tid,arg in v.get(names.index(k),[])]
    print(p.name,s["mode"],*short.values(),"dry",round(sum(r["dry"]for r in out),2),
          "ticket",metrics(waits("Shadow"))[2],"mesh",*metrics(waits("Mesh")),
          "throttle",*metrics(waits("StageWait")),"initLock",*metrics(waits("InitLock")),
          "flushMax",metrics(waits("Flush"))[2],"position",*metrics(waits("Position")),flush=True)
    if os.getenv("DETAIL"):
        for n in ("StageWait","InitLock","Create","CopyCPU","LockHold","Run","Idle"):
            a0=[(round((t-a)/1e9,4),round((e-t)/1e6,2),tid,arg)for t,e,tid,arg in v.get(names.index(n),[]) if (e-t)>2000000]
            print(n,len(a0),sorted(a0,key=lambda x:-x[1])[:9])
if __name__=="__main__":
    for n in sys.argv[1:]:brief(Path(n))
