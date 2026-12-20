#!/usr/bin/env python3
"""Align Wine QPC, vkQueuePresentKHR, command buffer GPU times and CPU stalls."""
from pathlib import Path
from collections import defaultdict, Counter
import bisect,os,struct,sys,math,statistics,csv,gzip
from statistics import median,mean
from control import names
from intervals import Intervals
from bench import percentile,save
def read(p):
    with (p.open('rt') if p.exists() else gzip.open(str(p)+".gz","rt")) as f:yield from csv.DictReader(f)
def clock(samples):
    keys=[x for x,y in samples]
    def f(t):
        j=min(max(bisect.bisect_left(keys,t),1),len(keys)-1)
        x,y=samples[j-1];x1,y1=samples[j]
        return t+y+round(max(0,min(t-x,x1-x))*(y1-y)/(x1-x))
    return f
def align(d,presents):
    def score(shift):
        errors=[presents[f+shift][0]-t for t,b,tid,a,f in d[5][::5] if f+shift in presents]
        if len(errors)<len(d[5])*.12:return math.inf
        c=median(errors)
        return median(abs(v-c) for v in errors)
    ranks=sorted((score(k),k) for k in range(-80,81))
    mad,k=ranks[0]
    assert mad<350000 and mad<ranks[1][0],ranks[:3]
    samples=[(t,((presents[f+k][0]-t)+(presents[f+k][1]-b))//2) for t,b,tid,a,f in d[5] if f+k in presents]
    pts=[]
    for i in range(0,len(samples),42):
        sub=samples[i:i+42]
        if len(sub)<5:continue
        pts.append((int(median(a for a,b in sub)),int(median(b for a,b in sub))))
    cvt=clock(pts)
    err=[abs(cvt(t)-t-b) for t,b in samples]
    print('QPC shift',k,'p99 residual us',round(percentile(err,.99)/1e3,1),'max',round(max(err)/1e3,1))
    return k,cvt
def trace(root):
    tag=root.name
    def vk(key):return read(root/(tag+"."+key+".csv"))
    frame={int(r["frame"]):r for r in read(root/"frames.csv")}
    a=next(read(root/"summary.csv"));start=int(a["start"])
    print(tag,"fps",a["fps"],"p99",a["p99_ms"],"late",a["late"],"over12",a["long"])
    meta=next(vk("meta"));assert all(int(meta[k])==0 for k in ("skipped","errors")),meta
    assert float(meta["period_ns"])==1
    cal=list(vk("clock"))
    assert not any(int(r['result']) for r in cal)
    gpuclock=clock([(int(r["tick"]),int(r["mono_ns"])-int(r["tick"]))for r in cal])
    print("calibration",len(cal),"max deviation us",max(int(r["deviation_ns"]) for r in cal)/1000)
    cpu=defaultdict(list);present={};submits={};subframes=defaultdict(list)
    for r in vk("cpu"):
        op=r["op"];q,f,t,b,j=[int(r[k]) for k in ("queue","present","in_ns","out_ns","id")]
        cpu[op].append((t,b,f,j,q))
        if op=='present':present[f]=(t,b)
        if op.startswith('submit'):submits[j]=(t,b,f,q)
    delta=[present[f][0]-int(x["mono_ns"])for f,x in frame.items()]
    print("observer |delta| p99 us",round(percentile(list(map(abs,delta)),.99)/1000,1))
    assert percentile(list(map(abs,delta)),.99)<200000
    spans={};first={};ends={}
    unavailable=[]; bound={int(x["cb"]) for x in vk("commands")}
    for r in vk("gpu"):
        if not int(r["available"]):
            assert int(r["cb"]) not in bound
            unavailable.append(int(r["cb"]));continue
        i=int(r["cb"]);t=gpuclock(int(r["tick"]))
        if r["op"]=="CB+":first[i]=t
        if r["op"]=="CB-":ends[i]=t
    assert len(unavailable)==int(meta["missing"]) and int(meta["result"])==int(bool(unavailable))
    print("unsubmitted timestamp queries",len(unavailable))
    assert len(first)+len(ends)+len(unavailable)==int(meta["queries"])
    for r in vk("commands"):
        j=int(r["submit"]);i=int(r["cb"])
        if int(r["family"])!=0 or i not in first or i not in ends:continue
        t,b,f,q=submits[j]
        subframes[f].append((j,t,b,first[i],ends[i]))
    d=defaultdict(list)
    for t,b,tid,k,arg in struct.iter_unpack("<QQIIQ",(root/"d3d.bin").read_bytes()):
        assert k>0 and b>=t
        d[k].append((t*100,b*100,tid,k,arg))
    shift,cvt=align(d,present)
    events={};games={};lat={};driver={};app={};qpc={}
    for k,l in d.items():
        events[k]=sorted((cvt(t),cvt(b),tid,k,x) for t,b,tid,k,x in l)
        if k in (1,3,5,7):qpc[k]={x+shift:(t,b) for t,b,tid,k,x in events[k]}
    games=qpc[1];lat=qpc[3]
    return locals()

def report(z,savefiles=True,detail=False):
    ev=z["events"];f=z["frame"];gp=z["subframes"];game=z["games"];pres=z["present"];qpc=z["qpc"]
    # Keep whole-span totals above, but attribute only the overlapping part
    # to each interval here. Count new resources once, even across a boundary.
    threads={r[2] for r in ev[1]}
    if len(threads)!=1: raise ValueError("ambiguous game thread")
    main=threads.pop()
    windows=defaultdict(lambda: Intervals([]),{k:Intervals(v) for k,v in ev.items()})
    def delay(t,b,k,tid=None,other=False):
        return windows[k].peak(t,b,tid,other)/1e6
    def duration(x,k):
        return (x[k][1]-x[k][0])/1e6
    dry=defaultdict(list)
    tail=0;last=0
    for i,spans in sorted(gp.items()):
        for j,t,b,a,e in spans:
            if last!=j and tail>0 and t>tail:dry[i].append((tail,t))
            last=j;tail=max(e,tail)
    tail={i:max(x[-1] for x in l) for i,l in gp.items()}
    for k in (13,14,21,20,19,23,16,17,25,11,9,3,4):
        v=ev.get(k,[])
        if v:
            a=[(b-t)/1e6 for t,b,*_ in v]
            print(names[k],len(a),'median/p99/max',*(round(x,3) for x in [median(a),percentile(a,.99),max(a)]),
                  'count>1',sum(x>1 for x in a),Counter(q[-1] for q in v) if k in (13,14) else '')
    out=[]
    for i,row in f.items():
        t,b=pres[i-1][0],pres[i][0]
        u,v=game[i-1][1],game[i][0]
        g=tail[i-1];g2=tail[i]
        last=g
        empty=sum(b-a for a,b in dry[i])/1e6
        submit=gp[i][0][1]
        r=dict(frame=i,ts=(b-z['start'])/1e9,dt=float(row["dt_ms"]),gpuDelta=(g2-g)/1e6,
           dry=empty,gpuRest=(g2-g)/1e6-empty,lead=(g-submit)/1e6,
           ahead=(g2-b)/1e6,game=(v-u)/1e6,latency=duration(qpc[3],i-1),image=duration(qpc[1],i),
           present=duration(pres,i),cs=(qpc[7][i][0]-v)/1e6,
           acquire=delay(u,game[i][1],4),shadow=delay(t,b,13),depth=delay(t,b,14),
           idle=delay(t,b,9),busy=delay(t,b,11),buf=delay(t,b,19,main),tex=delay(t,b,20,main),mesh=delay(t,b,21,main),
           pos=delay(t,b,23,main),draw=delay(t,b,25,main),map=delay(t,b,15,main),sync=delay(t,b,17,main),
           other_buf=delay(t,b,19,main,True),other_tex=delay(t,b,20,main,True),
           other_mesh=delay(t,b,21,main,True),other_map=delay(t,b,15,main,True),
           main_cbuf=windows[19].starts_in(t,b,main),main_ctex=windows[20].starts_in(t,b,main),
           cbuf=windows[19].starts_in(t,b),ctex=windows[20].starts_in(t,b),pso=int(row['pipelines']))
        out.append({k:round(x,5) for k,x in r.items()})
    if savefiles:save(z['root']/"timeline.csv",out)
    keys="frame ts dt gpuDelta dry lead ahead game latency image cs shadow idle busy cbuf ctex mesh pos".split()
    if detail:keys=list(out[0])
    print(" ".join(keys))
    for r in out:
        if r["dt"]>12 or r["dry"]>2.5:
            print(" ".join(str(round(r[k],2)) for k in keys))
    print("long",sum(e['dt']>12 for e in out),"empty>1ms",sum(e['dry']>1 for e in out),
        "dry ms",round(sum(e['dry']for e in out),2),"dry max",max(e["dry"] for e in out))
    return out
if __name__=="__main__":
    for n in sys.argv[1:]:report(trace(Path(n)))
