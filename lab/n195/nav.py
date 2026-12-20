#!/usr/bin/env python3
"""Follow camera bearing and verify private game route checkpoints."""
from input import Controller
import sys, time, math, os, signal
from pathlib import Path
from statistics import median

def cam():
    with open("cam","rb") as f:
        f.seek(max(0,os.fstat(f.fileno()).st_size-512))
        s=f.read().split(b"\n")[-2].split(b",")
        assert len(s)==10
        a=list(map(float,s))
    return a[1],a[3],math.degrees(math.atan2(a[9],a[7])),a[2],int(a[0])
def show(s=""):
    a=cam()
    print(f"{s:9s} {a[4]:6d} x{a[0]:7.2f} z{a[1]:7.2f} d{a[2]:+6.1f} y{a[3]:4.1f}",flush=True)
    return a
def angle(x):return (x+180)%360-180
def diff(x,z,theta):
    u,v,d,*_=cam()
    r=math.radians(d)
    f=(x-u)*math.cos(r)+(z-v)*math.sin(r)
    e=-(x-u)*math.sin(r)+(z-v)*math.cos(r)
    return f,e,angle(theta-d)
class Nav(Controller):
    def aim(self,t,tol=2.,count=5):
        for i in range(count):
            d=cam()[2]
            delta=angle(t-d)
            if abs(delta)<tol:return d
            x=62 if abs(delta)>22 and i==0 else 47 if abs(delta)>22 else 18
            k=max(2,min(96,round((.70 if i else .84)*abs(delta)/(x*(.0206 if x>20 else .0295)))))
            f=cam()[4]
            self.move(x if delta>0 else -x,0,k)
            time.sleep(.36 if k>10 else .28)
            if cam()[4]==f:raise RuntimeError('No fresh camera data')
        if abs(angle(t-cam()[2]))>tol+2:raise RuntimeError('Angle did not converge')
        return cam()[2]
    def south(self,x=247,z=69.8,d=115,limit=.68,tries=7):
        show("initial")
        assert math.dist(cam()[:2],(x,z))<36
        for i in range(tries):
            self.aim(d,1.15)
            time.sleep(.35)
            f,e,delta=diff(x,z,d)
            show("adjust")
            if math.hypot(f,e)<=limit and abs(delta)<1.9:return True
            if abs(delta)>2:continue
            if abs(f)>abs(e):k="w" if f>0 else "s";v=f
            else:k="d" if e>0 else "a";v=e
            self.hold(k,min(4,max(.093,abs(v)/5.68+.032)))
            time.sleep(.73)
        show("exit")
        return False

if __name__=="__main__":
    p=Nav(*sys.argv[1:3])
    args=sys.argv[3:]
    if args[0]=="reset":sys.exit(0 if p.south(*map(float,args[1:])) else 2)
    if args[0]=="aim":p.aim(*map(float,args[1:]));show()
    if args[0]=="step":
        for op in args[1:]:
            if op[0] in "aswd" and op[1]=='/':p.hold(op[0],float(op[2:]));time.sleep(.78)
            else:p.aim(float(op))
            show(op)
