"""Short event windows for the lean DXVK diagnostic build only."""
import os
import time
from pathlib import Path
import struct
import control

def record(output, run, enabled=True):
    """Set up out of band and retain only occupied records, after disarming."""
    if control.header!="lean.h":
        raise RuntimeError("Set NVR_LAB=lean for short event windows")
    if control.read()[0]:
        raise RuntimeError("trace already active")
    if not enabled:
        return run()
    control.mark(2,0)
    control.mark(3,0)
    control.arm(True)
    try:
        ret=run()
    finally:
        control.arm(False)
    time.sleep(.10)
    active,bits,count,dropped,capacity,sig=control.read()
    if active or dropped or count>capacity or sig!=0x195acceb or not count:
        raise RuntimeError(f"invalid capture {count}, dropped {dropped}")
    output=Path(output)
    with control.file.open("rb") as f:
        f.seek(64)
        data=f.read(32*count)
    if len(data)!=32*count or any(t>b or not tid or not 1<=kind<len(control.names)
            for t,b,tid,kind,arg in struct.iter_unpack("<QQIIQ",data)):
        raise ValueError("partial trace")
    with output.open("xb") as f:
        f.write(data)
    print("lean",bits,count,"events, dropped",dropped,flush=True)
    return ret
