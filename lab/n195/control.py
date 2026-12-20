from pathlib import Path
import struct,mmap,os,sys
lab=Path(__file__).resolve().parents[1]
# This is a Linux path. Pass the corresponding Z: path to the Proton process.
file=Path(os.environ.get("NVR_LAB_FILE",lab/'n195/timing.bin'))
header="lean.h" if os.environ.get("NVR_LAB")=="lean" else "timing.h"
defs=(Path(__file__).with_name(header).read_text().split("enum Kind : u32 {")[1].split("}")[0])
names=["unused"]+[x.split("=")[0].strip() for x in defs.split(",")]
def init(n=1<<21):
    if not 1<=n<=2**26: raise ValueError("invalid event capacity")
    if header=="lean.h":
        flags=Path("/proc/cpuinfo").read_text().split("flags",1)[1].splitlines()[0].split()
        clock=Path("/sys/devices/system/clocksource/clocksource0/current_clocksource")
        if not {"rdtscp","nonstop_tsc","constant_tsc"}<=set(flags) or clock.read_text().strip()!="tsc":
            raise RuntimeError("Lean trace needs a synchronized, invariant TSC")
        if file.exists():
            raise FileExistsError("Use a new private trace file for each launch")
    with open(file,"xb" if header=="lean.h" else "wb") as f:
        f.truncate(64+32*n)
        f.write(struct.pack("<6I",0,0,0,0,n,0x195acceb))
    with open(file,"r+b") as f,mmap.mmap(f.fileno(),0) as mm:
        for i in range(4096,len(mm),4096):mm[i]=0
def read():
    with file.open("rb") as f:return struct.unpack("<6I",f.read(24))
def mark(i,v):
    with open(file,"r+b") as f,mmap.mmap(f.fileno(),4096) as mm:struct.pack_into("<I",mm,4*i,v)
def switch(bits):mark(1,bits)
def arm(on):mark(0,int(on))
if __name__=="__main__":
    for cmd in sys.argv[1:]:
        if cmd=="init":init()
        elif cmd=="start":arm(True)
        elif cmd=="stop":arm(False)
        elif cmd=="reset":
            assert not read()[0]
            mark(2,0);mark(3,0)
        else:switch(int(cmd,0))
    print(read())
