#!/usr/bin/env python3
"""Act as a local Steam command to verify the wrapper without starting a game."""
from pathlib import Path
import hashlib
import os
import struct
import subprocess
import sys

def verify(image):
    launch=Path.cwd()
    base=launch.parent.parent
    assert launch.name.startswith(".run.") and (launch.stat().st_mode & 0o077)==0
    assert image.parent==launch and not image.is_symlink() and image.stat().st_nlink==1
    assert image.name=="NieRAutomata.exe"
    assert os.environ["NVR_SCREEN_MENU"]=="1"
    assert Path(os.environ["NVR_MENU_FILE"][2:]).resolve()==base/"fsr-mode.txt"
    assert os.environ["NIER_SCENE"]=="1" and os.environ["DXVK_FRAME_RATE"]=="0"
    assert set(os.environ["VK_INSTANCE_LAYERS"].split(":")) >= {
        "VK_LAYER_LOCAL_nier_renderer","VK_LAYER_LOCAL_nier_per_pixel"}
    sys.path.insert(0,str(base/"bridge"))
    import menu
    assert image.read_bytes()[0x3b8:0x3c0]==b".nvrscr\0"
    with image.open("rb") as f:
        f.seek(0x3b8+20)
        off,=struct.unpack("<I",f.read(4))
        f.seek(off)
        program=bytearray(f.read((base/"bridge/bin/screen.bin").stat().st_size))
    start=struct.unpack_from("<I",program,4+13*4)[0]
    preset=struct.unpack_from("<I",program,start)[0]
    assert preset==menu.mode(base/"bridge")
    program[start:start+4]=(base/"bridge/bin/screen.bin").read_bytes()[start:start+4]
    assert hashlib.sha256(program).hexdigest()==menu.SCREEN
    archive=launch/"data"/menu.english.ARCHIVE
    assert archive.is_file() and not archive.is_symlink() and archive.stat().st_nlink==1
    assert all((launch/f).is_file() for f in ("dxgi.dll","d3d11.dll","nier_engine_opt.dll","dinput8.dll","AutomataHighFPS.ini"))
    assert os.environ["NVR_ENGINE_OPT_STAGED"] == "1"
    assert not (launch/"xinput1_4.dll").exists()
    print("Verified launch-private menu, UI archive, both Vulkan layers, uncapped DXVK, choice",menu.MODES[preset])

def exercise(base,exe):
    assert not list((base/"bridge").glob(".run.*"))
    assert all((base/"bridge/deps"/f).is_file() for f in ("dinput8.dll","AutomataHighFPS.ini"))
    env=dict(os.environ,SteamAppId="524220",NIER_FSR="balanced",NIER_FOG="compact",NIER_GEOMETRY_CACHE="1")
    app=[str(base/"run.sh"),sys.executable,"-IB",str(Path(__file__).resolve()),"--check",str(exe)]
    subprocess.run(app,check=True,env=env)
    assert not list((base/"bridge").glob(".run.*"))
    print("Temporary launch image cleaned up")

if __name__=="__main__":
    if not __debug__:raise SystemExit("Require validation enabled")
    a,b=sys.argv[1:]
    if a=="--check":verify(Path(b))
    else:exercise(Path(a).resolve(),Path(b).resolve())
