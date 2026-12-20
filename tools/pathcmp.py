#!/usr/bin/env python3
"""Compare positions at the same time (not time-warped) across moving trials."""
from pathlib import Path
import math,csv,gzip,statistics,sys,bisect,os

def read(f):
    with (f.open('rt') if f.exists() else gzip.open(str(f)+'.gz','rt')) as s:return list(csv.DictReader(s))
def sample(root):
    frames=read(root/'frames.csv')
    start=int(read(root/'summary.csv')[0]['start'])
    ids={int(r['frame']):(int(r['mono_ns'])-start)/1e9 for r in frames}
    rows=read(root/'camera.csv')
    p=[(ids[int(r['frame'])],float(r['x']),float(r['z']),float(r['y']),math.degrees(math.atan2(float(r['fz']),float(r['fx']))))
       for r in rows if int(r['frame']) in ids]
    if len(p)<50 or p[0][0]>.25 or p[-1][0]<24.75:raise ValueError("short path")
    gaps=[b[0]-a[0] for a,b in zip(p,p[1:])]
    assert min(gaps)>0 and max(gaps)<.35
    out=[]
    for i in range(251):
        t=i/10
        j=max(1,min(len(p)-1,bisect.bisect_left(p,(t,))))
        a,b=p[j-1:j+1]
        l=min(1.,max(0.,(t-a[0])/(b[0]-a[0])))
        out.append(tuple(x+l*(y-x) for x,y in zip(a,b)))
    return out
def compare(ref,root):
    a=sample(ref);b=sample(root)
    d=[math.dist(x[1:4],y[1:4]) for x,y in zip(a,b)]
    yaw=[abs((x[4]-y[4]+180)%360-180) for x,y in zip(a,b)]
    return dict(start=d[0],end=d[-1],median=statistics.median(d),p95=sorted(d)[238],maximum=max(d),
                yaw95=sorted(yaw)[238],maxyaw=max(yaw))
if __name__=="__main__":
    ref=Path(sys.argv[1])
    for name in sys.argv[2:]:
        p=Path(name)
        try:
            print(p.name,{k:round(v,2) for k,v in compare(ref,p).items()})
            if os.environ.get('DETAIL'):
                print([(i//10,round(x,2),round(z,2),round(v)) for i,(t,x,z,y,v) in enumerate(sample(p)) if i%20==0])
        except (ValueError,AssertionError) as e:print(p.name,"invalid",e)
