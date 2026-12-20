#!/usr/bin/env python3
"""Attribute long off-CPU intervals on the private game main thread.

Sample only Linux scheduling counters, the kernel wait channel and the syscall
class. Never record call arguments, descriptor numbers or user pointers.
A long interval is bracketed by consecutive observations of unchanged CPU time.
"""
import argparse, csv, os, time
from pathlib import Path
from collections import Counter
now=time.monotonic_ns
def kind(fields):
    if fields[:1]==[b'16'] and len(fields)>2:
        nr=int(fields[2],0)&0xffff
        if nr==0x4e82:return "ntsync_any"
        if nr==0x4e83:return "ntsync_all"
        return "ioctl"
    return {b"running":"run",b"202":"futex",b"35":"nanosleep",b"230":"clock_nanosleep",
            b"7":"poll",b"0":"read",b"1":"write",b"232":"epoll_wait",b"271":"ppoll",
            b"9":"mmap",b"11":"munmap"}.get(fields[0],"other") if fields else "none"

def run(pid,seconds,ms,output,syscalls=False):
    if not (.5<=ms<=50 and 1<=seconds<=600):raise ValueError("invalid span")
    proc=Path("/proc")/str(pid)
    if (proc/"comm").read_text().strip()!="NieRAutomata.ex":raise RuntimeError("game required")
    files=[os.open(proc/k,os.O_RDONLY) for k in (("schedstat","wchan","syscall") if syscalls else ("schedstat","wchan"))]
    step=round(ms*1e6)
    rows=[]
    t=start=now()
    try:
        while t<start+int(seconds*1e9):
            if (wait:=t-now())>0:time.sleep(wait/1e9)
            a=now()
            cpu,queue,slices=map(int,os.pread(files[0],128,0).split()[:3])
            ch=os.pread(files[1],80,0).decode().strip()
            op=kind(os.pread(files[2],512,0).split()) if syscalls else "uncharted"
            b=now()
            rows.append((a,cpu,queue,slices,ch,op,a-t,b-a))
            t+=step*max(1,1+(b-t)//step)
    finally:
        for fd in files:os.close(fd)
    with output.open("x",newline="") as f:
        w=csv.writer(f)
        w.writerow("mono_ns cpu_ns queue_ns slices wchan op late_ns probe_ns".split())
        w.writerows(rows)
    print("samples",len(rows),"p99 cost us",sorted(r[-1] for r in rows)[int(.99*len(rows))]/1e3)
    print(Counter(r[5] for r in rows))
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("pid",type=int)
    p.add_argument("seconds",type=float)
    p.add_argument("output",type=Path)
    p.add_argument("--ms",default=1.,type=float)
    p.add_argument("--syscalls",action="store_true",help="Include the slower /proc syscall observation")
    run(**vars(p.parse_args()))
