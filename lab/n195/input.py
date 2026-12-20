"""Private, explicitly bound game input. Refuse desktop, stale pid or any focus change."""
import os, sys, time, ctypes as c, subprocess as sub, signal, atexit
from pathlib import Path
from time import monotonic_ns as now
from bench import until

class Controller:
    def __init__(self,pid,wid):
        self.pid,self.wid=int(pid),int(wid)
        assert not sys.flags.optimize and os.environ["DISPLAY"]==":1"==Path("X-display").read_text().strip()
        assert "nier-vk-game.service" in Path(f"/proc/{pid}/cgroup").read_text()
        assert Path(f"/proc/{pid}/comm").read_text().strip()=="NieRAutomata.ex"
        for service in ["nier-vk-gs","nier-vk-game"]:
            sub.run(["systemctl","--user","is-active","--quiet",service],check=True)
        x=self.x=c.CDLL("libX11.so.6");self.xt=c.CDLL("libXtst.so.6")
        x.XOpenDisplay.restype=c.c_void_p
        x.XDefaultRootWindow.restype=c.c_ulong
        x.XInternAtom.restype=c.c_ulong
        self.d=c.c_void_p(x.XOpenDisplay(b":1"));assert self.d.value
        self.root=x.XDefaultRootWindow(self.d)
        self.atoms={k:x.XInternAtom(self.d,k.encode(),1) for k in ("_NET_ACTIVE_WINDOW","_NET_WM_PID","WM_CLASS")}
        assert all(self.atoms.values())
        self.check()
        self.down=set()
        atexit.register(self.release)
    def release(self):
        if not self.down:return
        try:
            self.check()
            for k in tuple(self.down):self.key(k,False)
            self.x.XSync(self.d,0)
        except Exception:pass
    def prop(self,w,k):
        typ=c.c_ulong();bits=c.c_int();n=c.c_ulong();more=c.c_ulong();buf=c.c_void_p()
        assert self.x.XGetWindowProperty(self.d,c.c_ulong(w),c.c_ulong(self.atoms[k]),0,128,False,0,
              c.byref(typ),c.byref(bits),c.byref(n),c.byref(more),c.byref(buf))==0
        assert buf.value and n.value>0
        try:
            if bits.value==32:return c.cast(buf,c.POINTER(c.c_ulong))[0]
            assert bits.value==8
            return c.string_at(buf,n.value)
        finally:self.x.XFree(buf)
    def check(self):
        assert self.prop(self.root,"_NET_ACTIVE_WINDOW")==self.wid
        assert self.prop(self.wid,"_NET_WM_PID")==self.pid
        assert b"steam_app_524220" in self.prop(self.wid,"WM_CLASS").split(b'\0')
    def key(self,name,down):
        k=self.x.XKeysymToKeycode(self.d,self.x.XStringToKeysym(name.encode()))
        assert k
        if down:self.down.add(name)
        assert self.xt.XTestFakeKeyEvent(self.d,k,int(down),0)
        self.x.XFlush(self.d)
        if not down:self.down.discard(name)
    def hold(self,k,s):
        assert k in ("w","s","a","d") and 0<s<=25
        self.check()
        t=now()
        try:
            self.key(k,True)
            end=t+round(s*1e9)
            while end-now()>250000000:
                time.sleep(.20);self.check()
            until(end)
        finally:self.key(k,False)
        return t,now()
    def move(self,x,y,n):
        assert abs(x)<=200 and abs(y)<=150 and 1<=n<=100
        for i in range(n):
            if i%10==0:self.check()
            self.xt.XTestFakeRelativeMotionEvent(self.d,x,y,0);self.x.XFlush(self.d)
            time.sleep(.018)
    def __del__(self):
        if getattr(self,"d",None) and self.d.value:self.x.XCloseDisplay(self.d)
def stop(*args):
    raise KeyboardInterrupt
if __name__=="__main__":
    signal.signal(signal.SIGTERM,stop)
    p=Controller(*sys.argv[1:3])
    if len(sys.argv)==3:sys.exit(0)
    t=int(sys.argv[3])
    rows=[]
    for start,k,d in [(-.225,"w",6.65),(7.29,"s",7.43),(15.43,"w",4.08),(20.06,"s",5.33)]:
        until(t+round(start*1e9))
        a,b=p.hold(k,d);rows.append(f"{k},{a},{b},{(a-t)/1e9:.6f},{(b-a)/1e9:.6f}")
    (Path(sys.argv[4])/"keytimes.csv").write_text("key,in_ns,out_ns,start_s,hold_s\n"+"\n".join(rows)+"\n")
