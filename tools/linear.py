"""Generate the private linear AO modules from authored GLSL."""
from pathlib import Path
import struct
import subprocess
import sys

for grid in (False, True):
    out = Path(sys.argv[1]) / ("v32" if grid else "v3")
    out.mkdir(exist_ok=True)
    flags = ["-DSCENE_GRID"] if grid else []
    with (out / "linear.inc").open("w") as header:
        for shader in ("R14_LIN4", "R15_LIN4", "R16_LIN_FULLDEPTH"):
            name = shader + ("_GRID" if grid else "")
            binary = out / (name + ".spv")
            subprocess.run(["glslc", "-O", *flags, f"shaders/{shader}.frag", "-o", binary], check=True)
            print("static constexpr unsigned " + name + "[] = {", file=header)
            for word, in struct.iter_unpack("<I", binary.read_bytes()):
                print(hex(word) + ",", file=header)
            print("};", file=header)
