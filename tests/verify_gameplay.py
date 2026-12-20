"""Verify live presentation sizes and the final scanout after each resource rebuild."""
from pathlib import Path
import re
root=Path(__file__).resolve().parents[1]/"results"/"menu"
profiles={
    "2560x1440":["2560x1440","1712x960","1504x848","1280x720","848x480"],
    "1920x1080":["1920x1080","1280x720","1136x640","960x540","640x360"],
}
modes=("Native AA","Quality","Balanced","Performance","Ultra Perf.")
seen=set()
off=set()
n=0
for name in ("renderer-228.log","renderer-228r.log"):
    lines=(root/name).read_text().splitlines()
    scan=None
    for line in lines:
        if line.startswith(("warn:","err:")):
            raise RuntimeError(line)
        if "Setting display mode:" in line:
            scan,hz=line.split()[-1].split("@")
            assert hz=="144" and scan in profiles,line
            n+=1
        if "NVR buffers " in line:
            size,output=re.search(r"buffers (\d+x\d+) FSR output (\d+x\d+)",line).groups()
            if output=="0x0" and size in profiles:
                assert scan==size
                off.add(size)
        if "NVR FSR presenting " in line:
            source,display=line.split("presenting ")[1].split(" -> ")
            assert display==scan==output and size==source,(line,size,output,scan)
            seen.add((display,modes[profiles[display].index(source)]))
    if name=="renderer-228r.log":
        assert "1280x720 -> 1920x1080" in next(x for x in lines if "NVR FSR presenting " in x)
assert off==set(profiles) and seen=={(d,m) for d in profiles for m in modes}
print(f"Verified {n} fullscreen mode settings, {len(seen)} FSR pairs, {len(off)} Off controls, and a 1080p Quality relaunch")
