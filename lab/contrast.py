#!/usr/bin/env python3
"""Measure reconstruction error on disocclusions. Use these as proxies.
Input is normalized, tone-compressed linear luma. Classify surfaces by depth, never
by either candidate's reactive mask. Report both the base and candidate on every
selected sample, including unchanged pixels.
"""
from frames import *
import csv
from collections import defaultdict

def interp(image,u,v):
    x=np.floor(u).astype('i4').clip(0,WD-2)
    y=np.floor(v).astype('i4').clip(0,HD-2)
    fx=u-x;fy=v-y
    a,b,c,d=[luma(image[y+j,x+i]) for i,j in [(0,0),(1,0),(0,1),(1,1)]]
    return (a+(b-a)*fx)*(1-fy)+(c+(d-c)*fx)*fy

def tone(y):
    return y/(y+.08)

def inspect(n,candidate,area="lower"):
    a,d,info=source(n)
    out0,_=output(f"plain{n}")
    out1,masks=output(candidate)
    if area=="lower":
        py,px=np.mgrid[546:734,480:1024].astype("f4")
    elif area=="upper":
        py,px=np.mgrid[342:546,480:1024].astype("f4")
    elif area=="skyline":
        py,px=np.mgrid[40:280:2,40:1464:2].astype("f4")
    else:raise ValueError(area)
    y=py.astype("i4");x=px.astype("i4")
    rows=defaultdict(Counter)
    for i in range(8,frames):
        p=info[i]
        if p[9].view('<u4')&255:continue
        # The current input was jittered, so evaluate each reconstruction at
        # the corresponding unjittered sample center on the output grid.
        ux=(px+.5-p[0])/W;uy=(py+.5-p[1])/H
        scene=eye(d[i,y,x],p)
        c0=(ux*2-1)*p[22]*scene;c1=(1-uy*2)*p[23]*scene;c2=p[24]*scene
        def dot(t):return c0*p[t]+c1*p[t+1]+c2*p[t+2]+p[t+3]
        w=dot(18)
        up=.5+.5*dot(10)/np.maximum(.0001,w)
        vp=.5-.5*dot(14)/np.maximum(.0001,w)
        ix=(up*W+info[i-1,0]-.5);iy=(vp*H+info[i-1,1]-.5)
        valid=(w>0)&(ix>=0)&(iy>=0)&(ix<W-1)&(iy<H-1)
        j=ix.astype('i4').clip(0,W-2);k=iy.astype('i4').clip(0,H-2)
        def footprint(field):
            return np.stack((field[k,j],field[k,j+1],field[k+1,j],field[k+1,j+1]))
        oldZ=eye(footprint(d[i-1]),info[i-1])
        oldY=tone(luma(footprint(a[i-1])))
        val=tone(luma(a[i,y,x]))
        delta=oldY.mean(axis=0)-val
        prevFar=oldZ.min(axis=0)
        prevNear=oldZ.max(axis=0)
        nowSubject=(scene>=2.6)&(scene<=5.4)
        wasSubject=(prevFar>=2.6)&(prevNear<=5.4)
        disocc=valid&(prevNear<w-.35)
        revealed=disocc&wasSubject
        covered=valid&(prevFar>w+.35)&nowSubject
        stable=valid&(prevNear<w+.05)&(prevFar>w-.05)&(np.abs(oldY-val)<.025).all(axis=0)
        cat={"revealed":revealed,"covered":covered,"stable":stable,
             "high_contrast":(revealed|covered)&(np.abs(delta)>.08)}
        v0=tone(interp(out0[i],ux*WD-.5,uy*HD-.5))
        v1=tone(interp(out1[i],ux*WD-.5,uy*HD-.5))
        before=tone(interp(out0[i-1],up*WD-.5,vp*HD-.5))
        after=tone(interp(out1[i-1],up*WD-.5,vp*HD-.5))
        for key,m in cat.items():
            npts=m.sum()
            if not npts: continue
            r=rows[key];r["pixels"]+=int(npts)
            r["active"]+=int((masks[i,y,x][m]!=0).sum())
            for tag,v,prior in (("base",v0,before),("test",v1,after)):
                err=v[m]-val[m]
                # Distance of output from the current input toward old input,
                # clipped at the actual luma contrast. Also retain absolute error
                # so reversing an artifact cannot produce a free win.
                r[tag+"_trail"]+=np.clip(np.sign(delta[m])*err,0,np.abs(delta[m])).sum()
                r[tag+"_abs"]+=np.abs(err).sum()
                r[tag+"_temporal"]+=np.abs(v[m]-prior[m]).sum()
    return [dict(clip=n,area=area,kind=key,**{k:(v if k=="pixels" else round(float(v)/r["pixels"],8)) for k,v in r.items()}) for key,r in rows.items()]

from collections import Counter
if __name__=="__main__":
    writer=None
    for target in sys.argv[1:]:
        n,area,method=target.split(":")
        rows=inspect(int(n),method,area)
        for row in rows:
            if writer is None:
                writer=csv.DictWriter(sys.stdout,fieldnames=row.keys());writer.writeheader()
            writer.writerow(row)
        sys.stdout.flush()
