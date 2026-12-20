"""Private-display walk pilot. The scoring reference is also the steering reference."""
from bisect import bisect_right
from pathlib import Path
from math import cos,sin,dist,hypot,radians,atan2,degrees,isfinite
import csv
import signal
import sys
import time
from time import monotonic_ns as now
HERE=Path(__file__).resolve().parent
sys.path[:0]=[str(HERE/"n195"),str(HERE.parent/"tools")]
from bench_lock import exclusive
from pathcmp import sample, read

LIMIT=2.5
KEYS=((-0.225,"w",6.65),(7.29,"s",7.43),(15.43,"w",4.08),(20.06,"s",5.33))
def angle(x):
    return (x+180)%360-180
def clamp(x,a,b):
    return min(b,max(a,x))
def anchor(x,z,yaw):
    r=radians(yaw)
    return x+4*cos(r),z+4*sin(r)
def interpolate(rows,t):
    t=clamp(t,0,25)
    i=min(249,int(t*10))
    u=t*10-i
    a,b=rows[i:i+2]
    return (t,*(x+(y-x)*u for x,y in zip(a[1:4],b[1:4])),a[4]+angle(b[4]-a[4])*u)

class Curve:
    def __init__(self,points):
        if len(points)!=251 or not all(all(map(isfinite,p)) for p in points):
            raise ValueError("Invalid reference")
        self.points=points
        self.xy=[anchor(x,z,h) for _,x,z,_,h in points]
        self.arc=[0.]
        for a,b in zip(self.xy,self.xy[1:]):
            self.arc.append(self.arc[-1]+dist(a,b))
    def error(self,t,x,z,y,h):
        _,a,b,c,heading=interpolate(self.points,t)
        if not all(map(isfinite,(t,x,z,y,h))):
            raise ValueError("Invalid camera")
        # Score on the original timeline. Geometry can change the steering
        # target but can never hide a lagging or leading walk in the score.
        return dist((x,z,y),(a,b,c)),abs(angle(heading-h))
    def guide(self,t,x,z,h,k):
        # Limit the projection to a local arc around the expected position.
        # The route reverses direction three times and crosses the same bank.
        u,v=anchor(x,z,h)
        _,_,_,_,heading=interpolate(self.points,t)
        j=clamp(round(t*10),0,250)
        candidates=[]
        for i in range(max(j-4,0),min(250,j+4)):
            a,b=self.xy[i]
            w,l=self.xy[i+1]
            dx,dz=w-a,l-b
            norm=dx*dx+dz*dz
            if norm<1e-8:continue
            f=clamp(((u-a)*dx+(v-b)*dz)/norm,0.,1.)
            px,pz=a+f*dx,b+f*dz
            s=self.arc[i]+f*(self.arc[i+1]-self.arc[i])
            cost=(u-px)**2+(v-pz)**2+.12*(s-self.arc[j])**2
            candidates.append((cost,px,pz,s))
        if not candidates:return 0.,0.,0.
        _,px,pz,s=min(candidates)
        # Smooth bearing over 0.6 m of upcoming travel without crossing
        # the nominal turn or the riverbank pause.
        ahead=min(self.arc[-1],s+.6)
        i=clamp(bisect_right(self.arc,ahead)-1,0,249)
        f=clamp((ahead-self.arc[i])/max(1e-6,self.arc[i+1]-self.arc[i]),0.,1.)
        desired=interpolate(self.points,clamp((i+f)/10,t-.12,t+.16))[4]
        theta=radians(heading)
        lateral=-(px-u)*sin(theta)+(pz-v)*cos(theta)
        # A backwards leg inverts the relation of camera yaw and lateral motion.
        correction=clamp(lateral*(5.2 if k=="w" else -5.2),-3.4,3.4)
        if 11.15<t<12.15:correction*=.35
        return angle(desired+correction-h),lateral,s-self.arc[j]

def write(file,fields,rows):
    with open(file,"x",newline="") as stream:
        w=csv.writer(stream)
        w.writerow(fields.split(","))
        w.writerows(rows)

def pilot(ctrl,curve,root):
    from nav import cam
    from bench import until
    keys=[];control=[];trajectory=[]
    base=now()+500_000_000
    previous=-1
    latest=now()
    def observe(k=None):
        nonlocal previous,latest
        x,z,h,y,frame=cam()
        t=(now()-base)/1e9
        if previous==frame:
            if now()-latest>350_000_000:raise RuntimeError("Stale camera")
            return
        previous=frame;latest=now()
        e,d=curve.error(t,x,z,y,h)
        trajectory.append((t,frame,x,z,y,h,e,d))
        if 0<=t<=25 and e>LIMIT:
            raise Diverged(f"{e:.3f} m at {t:.3f} s")
        if not k:return 0.
        error,side,along=curve.guide(t,x,z,h,k)
        step=0
        # Reversals can kick the follow camera in the opposite direction
        # to its recorded turn. Correct before the next long stride.
        turn=7.3<t<8.4 or 15.45<t<16.6 or 20.1<t<21.2
        if (.52 if turn else .56)<abs(error)<22 and d<18:
            step=round(clamp(error*(29 if turn else 18),-185 if turn else -68,185 if turn else 68))
            ctrl.xt.XTestFakeRelativeMotionEvent(ctrl.d,step,0,0)
            ctrl.x.XFlush(ctrl.d)
        control.append((t,frame,x,z,h,*interpolate(curve.points,t)[1:3],interpolate(curve.points,t)[4],side,step,along))
        _,rx,rz,_,yaw=interpolate(curve.points,t)
        return (x-rx)*cos(radians(yaw))+(z-rz)*sin(radians(yaw))
    try:
        for start,k,duration in KEYS:
            start_ns=base+round(start*1e9)
            end=start_ns+round(duration*1e9)
            while start>0 and now()<start_ns-(320000000 if start==15.43 else 90000000):
                ctrl.check()
                observe()
                until(min(start_ns,now()+80000000))
            if start==15.43:
                # The engine picks one of two automatic turn directions at
                # a 180-degree reversal. Bias it just before the key onset.
                for lead in (230,145,65):
                    until(start_ns-lead*1000000)
                    ctrl.check()
                    observe()
                    delta=angle(110.3-cam()[2])
                    if abs(delta)>.3:
                        ctrl.xt.XTestFakeRelativeMotionEvent(ctrl.d,round(clamp(delta*21,-49,49)),0,0)
                        ctrl.x.XFlush(ctrl.d)
            until(start_ns);ctrl.check()
            actual=now()
            if actual-start_ns>35000000:raise RuntimeError("Late key onset")
            try:
                # A short diagonal input makes the direction of each 180
                # degree character turn deterministic before the camera follows.
                turn_key={7.29:"d",15.43:"a",20.06:"a"}.get(start)
                if turn_key:ctrl.key(turn_key,True)
                try:
                    ctrl.key(k,True)
                    if turn_key:until(start_ns+57000000)
                finally:
                    if turn_key:ctrl.key(turn_key,False)
                tick=start_ns
                while end-tick>100000000:
                    tick+=90000000;until(tick);ctrl.check()
                    elapsed=(tick-base)/1e9
                    guide=(tick-start_ns)%180000000==0 or 15.5<elapsed<16.45
                    offset=observe(k if guide else None)
                    if 5.65<elapsed<5.74 and offset is not None:
                        # Initial starts vary by up to a metre. End at the
                        # same riverbank waypoint to keep the return in phase.
                        end-=round(clamp((offset-.05)/6.3,-.29,.21)*1e9)
                    if 14.28<elapsed<14.34 and offset is not None:
                        # Reach the measured turn waypoint before reversing.
                        end+=round(clamp((offset-.12)/6.3,-.33,.26)*1e9)
                until(end)
            finally:ctrl.key(k,False)
            b=now()
            keys.append((k,actual,b,(actual-base)/1e9,(b-actual)/1e9))
    finally:
        write(root/"keytimes.csv","key,in_ns,out_ns,start_s,hold_s",keys)
        write(root/"steering.csv","t,frame,x,z,yaw,refX,refZ,refYaw,lateral,step,arc_error",control)
        write(root/"trajectory.csv","t,frame,x,z,y,yaw,distance,angle",trajectory)
    return base

class Diverged(Exception):pass

def score(curve,points):
    errors=[curve.error(i/10,x,z,y,yaw) for i,(_,x,z,y,yaw) in enumerate(points)]
    if len(errors)!=251:raise ValueError("Missing trajectory points")
    p=sorted(d for d,_ in errors)
    yaw=sorted(y for _,y in errors)
    return (p[238],p[-1],errors[-1][0],yaw[238],int(p[238]<=2 and p[-1]<=LIMIT and errors[-1][0]<=2 and yaw[238]<=4))

def results(curve,root,base,frame_ns):
    # Reconstruct the camera clock from the observer's own frame timestamps.
    # Do not use the wall time of a controller poll to judge a moving route.
    import bisect
    timed=[]
    for row in read(root/"trajectory.csv"):
        f=int(row["frame"])
        if f in frame_ns:
            timed.append(((frame_ns[f]-base)/1e9,*(float(row[k]) for k in ("x","z","y","yaw"))))
    if not timed or timed[0][0]>.25 or timed[-1][0]<24.75 or any(not 0<b[0]-a[0]<.35 for a,b in zip(timed,timed[1:])):
        raise RuntimeError("Short or discontinuous pilot")
    points=[]
    for i in range(251):
        t=i/10
        j=clamp(bisect.bisect_left(timed,(t,)),1,len(timed)-1)
        a,b=timed[j-1:j+1]
        f=clamp((t-a[0])/(b[0]-a[0]),0,1)
        points.append((t,*(x+(y-x)*f for x,y in zip(a[1:],b[1:]))))
    write(root/"camera-sample.csv","t,x,z,y,yaw",points)
    return score(curve,points)

def run(pid,wid,reference,label,count):
    import re
    from input import stop
    from nav import Nav,cam
    from bench import subset
    if not __debug__ or not re.fullmatch(r"[a-zA-Z0-9_-]+",label) or not 1<=int(count)<=30:
        raise ValueError("Invalid pilot arguments")
    if Path(reference).name!="v197Steer_01":raise ValueError("Use the scoring reference")
    signal.signal(signal.SIGTERM,stop)
    ctrl=Nav(pid,wid)
    curve=Curve(sample(Path(reference)))
    parent=Path("test")/label
    parent.mkdir()
    log=Path("logs")/f"frames-{int(pid)}.csv"
    for i in range(int(count)):
        if (parent/"stop").exists():break
        root=parent/f"{i:02d}"
        root.mkdir()
        # Recheck after the avatar and chase camera finish decelerating.
        for retry in range(3):
            ctrl.south(247.38,69.4,116.35,.61,6)
            time.sleep(.8)
            ctrl.aim(116.35,.55,4)
            time.sleep(.35)
            x,z,h,y,f=cam()
            if hypot(x-247.38,z-69.4)<=.82 and abs(angle(h-116.35))<=1.05:break
        else:raise RuntimeError("Start point outside tolerance")
        start=max(0,log.stat().st_size-8192)
        print("starting",i,cam(),flush=True)
        try:
            with exclusive():
                base=pilot(ctrl,curve,root)
                frames=subset(log,start)
                r=results(curve,root,base,{int(x["frame"]):int(x["mono_ns"]) for x in frames})
            print("route",i,r,flush=True)
            record=(*r,"complete")
        except Diverged as exc:
            print("abort",i,exc,flush=True)
            record=("","","","",0,str(exc))
        finally:
            ctrl.release()
        write(root/"gate.csv","p95,max,end,yaw95,match,result",[record])
        if not record[4] and (i+1<int(count)):
            print("Stop this pilot batch at first miss",flush=True)
            break
        time.sleep(.66)

if __name__=="__main__":
    run(*sys.argv[1:])
