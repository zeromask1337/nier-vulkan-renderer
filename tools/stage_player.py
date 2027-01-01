"""Assemble the local player update alongside the existing copy. No Steam writes."""
import hashlib
from pathlib import Path
import shutil
import sys
import os

def digest(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()

def verified(base):
    names=set()
    for line in (base/"SHA256SUMS").read_text().splitlines():
        expected,name=line.split("  ",1)
        f=base/name
        if not f.is_file() or f.is_symlink() or base.resolve() not in f.resolve().parents or digest(f)!=expected:
            raise ValueError(f"Local changes to {f}, refusing replacement")
        names.add(name)
    return names

def write(base,names):
    data="".join(f"{digest(base/name)}  {name}\n" for name in sorted(names))
    (base/"SHA256SUMS").write_text(data)
    if verified(base)!=names:raise IOError("Verification failed")

def stage(old,new,work):
    names=verified(old)
    bridge=verified(old/"bridge")
    additions={
        "bridge/bin/nier_engine_opt.dll", "bridge/src/nier_opt_loader.h", "bridge/src/window.patch",
        "bridge/opt/host.hpp", "bridge/opt/host.cpp", "bridge/opt/README.md",
        "bridge/opt/trampoline.hpp", "bridge/opt/trampoline.cpp",
        "tests/engine_opt.cpp", "tests/test_engine_opt.py",
        "bridge/bin/screen.bin", "bridge/src/screen.ld", "bridge/src/screen.s",
        "bridge/src/companion.patch", "bridge/src/menu.patch", "bridge/english.py", "bridge/menu.py",
        "temporal/input_views.hpp", "temporal/test_device.hpp", "tests/gpu.sh",
        "tests/test_menu.py", "tests/reactive.cpp",
    }
    names|=additions
    bridge|={name[len("bridge/"):] for name in additions if name.startswith("bridge/")}
    if new.is_symlink() or new.exists() or old.is_symlink() or any((old/"bridge").glob(".run.*")):
        raise ValueError("Staging path occupied or game running")
    new.mkdir(mode=0o700,parents=True)
    for name in sorted(names-{"bridge/SHA256SUMS"}):
        source=work/name
        if (source.is_symlink() or not source.is_file() or name.lower().endswith((".exe",".dat",".cpk",".rdc"))
                or name.startswith("bridge/deps/")):raise ValueError(name)
        if name.lower().endswith(".dll") and name not in {
            "bridge/bin/dxgi.dll", "bridge/bin/d3d11.dll", "bridge/bin/nier_engine_opt.dll"
        }:raise ValueError(name)
        dest=new/name
        dest.parent.mkdir(parents=True,exist_ok=True)
        if name=="tests/run.sh":
            dest.write_text(source.read_text().replace("python3 -B tests/test_analysis.py\n",""))
            dest.chmod(0o755)
        else:
            shutil.copy(source,dest)
    for dep in ["AutomataHighFPS.ini","dinput8.dll"]:
        depfile=old/"bridge/deps"/dep
        if depfile.is_file() and not depfile.is_symlink():
            (new/"bridge/deps").mkdir(exist_ok=True)
            shutil.copy(depfile,new/"bridge/deps"/dep)
    write(new/"bridge",bridge)
    write(new,names)
    print(f"Verified {len(names)} files in {new}")

if __name__=="__main__":
    stage(Path(sys.argv[1]),Path(sys.argv[2]),Path(__file__).resolve().parents[1])
