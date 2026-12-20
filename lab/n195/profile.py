#!/usr/bin/env python3
"""Control the private Windows event buffer and Linux Vulkan tracer as one interval."""
from pathlib import Path
import re,struct,mmap,os,sys,shutil,time,csv,gzip
from control import arm, read, mark, switch, names, lab, file
from bench import atomic,measure
import subprocess as sub
runs=lab/'n195/runs'
def wait(p,limit=6):
    end=time.monotonic()+limit
    while not p.is_file():
        f=p.with_suffix(".full")
        if f.exists():raise RuntimeError("Too few unused timestamps ("+f.read_text().strip()+") for another measurement. Relaunch the private session.")
        if time.monotonic()>=end:raise TimeoutError(p)
        time.sleep(.025)
def start(tag,flags,mode=1):
    assert not (runs/'request').exists() and not (runs/'stop').exists()
    assert not (runs/(tag+'.start')).exists()
    a,b,n,bad,cap,sig=read()
    assert not a and sig==0x195acceb
    mark(2,0);mark(3,0)
    switch(flags)
    atomic(runs/'request',f"{tag} {mode} 12000")
    wait(runs/(tag+'.start'))
    arm(True)
def stop(tag):
    arm(False)
    atomic(runs/'stop',1)
    wait(runs/(tag+'.meta.csv'))
    active,bits,n,lost,cap,sig=read()
    print('DXVK',n,'lost',lost,'mask',bits)
    root=lab/'test'/tag
    for p in list(runs.glob(tag+'.*.csv')):
        p.rename(root/p.name)
    print((root/(tag+'.meta.csv')).read_text().strip())
    assert n>0 and n<=cap and not lost and not active
    with file.open('rb') as f,open(root/'d3d.bin','wb') as out:
        f.seek(64);out.write(f.read(32*n))
def run(pid,wid,tag,flags=0,sec=25,move=False,mode=1):
    if not re.fullmatch(r"v[a-zA-Z0-9_]{1,39}",tag):
        raise ValueError("use a unique trial name such as v001")
    if not str(pid).isdigit() or not 1<=float(sec)<=45:
        raise ValueError("expected the game PID and 1 to 45 seconds")
    if (lab/"test"/tag).exists():
        raise ValueError("reuse of a completed or interrupted run name")
    if int(move):
        raise ValueError("This capture tool records manual movement. Use 0 for move.")
    sample=os.getenv("SAMPLES")=="1"
    if sample:
        out=runs/(tag+".perf")
        out.mkdir()
        perf=sub.Popen(["n195/samples",str(pid),str(out),str(int(float(sec)+10))])
        wait(out/"cpu.start")
    start(tag,int(flags),int(mode))
    try:
        measure(pid,tag,str(flags),float(sec),["trial"],1.,None)
    finally:
        if sample:atomic(out/"cpu.stop",1)
        stop(tag)
        if sample:
            assert perf.wait(timeout=10)==0
            out.rename(lab/"test"/tag/"perf")
if __name__=="__main__":run(*sys.argv[1:])
