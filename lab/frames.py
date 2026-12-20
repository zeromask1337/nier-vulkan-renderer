"""Evaluate private replay data. No content is packaged."""
from pathlib import Path
import numpy as np
import sys
H,W=848,1504
HD,WD=1440,2560
C=H*W
K=HD*WD
frames=40

def table(bits):
    a=np.arange(1<<(bits+5),dtype=np.int32)
    return np.ldexp((a&((1<<bits)-1))+((a>>bits)>0)*(1<<bits),np.maximum(1,a>>bits)-15-bits).astype(np.float32)
R=table(6);B=table(5)

def luma(x):
    return R[x&2047]*.2126+R[(x>>11)&2047]*.7152+B[x>>22]*.0722

def source(n):
    f=Path(f"clip{n}.raw")
    hdr=np.fromfile(f,dtype='<u4',count=64)
    if list(hdr[:9])!=[0x5346564e,1,frames,8,W,H,WD,HD,136]:raise ValueError("wrong header")
    info=np.memmap(f,mode="r",offset=256,dtype="<f4",shape=(frames,34))
    raw=np.memmap(f,mode="r",offset=256+frames*136,dtype="<u4",shape=(frames,2,H,W))
    return raw[:,0],raw[:,1].view("<f4"),info

def output(name):
    f=Path(name+".bin")
    length=4*K+C
    if f.stat().st_size!=length*frames:raise ValueError(f"{name} incomplete")
    raw=np.memmap(f,mode="r",dtype=np.uint8,shape=(frames,length))
    return raw[:,0:4*K].view("<u4").reshape(frames,HD,WD),raw[:,4*K:].reshape(frames,H,W)

def eye(z,p):
    return p[4]+z*(p[5]-p[4])
