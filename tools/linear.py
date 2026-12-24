"""Generate the private linear AO modules from authored GLSL."""
from pathlib import Path
import struct
import subprocess
import sys

out = Path(sys.argv[1]) / "v3"
out.mkdir(exist_ok=True)
with (out / "linear.inc").open("w") as header:
    for name in ("R14_LIN4", "R15_LIN4", "R16_LIN_FULLDEPTH"):
        binary = out / (name + ".spv")
        subprocess.run(["glslc", "-O", f"shaders/{name}.frag", "-o", binary], check=True)
        print("static constexpr unsigned " + name + "[] = {", file=header)
        for word, in struct.iter_unpack("<I", binary.read_bytes()):
            print(hex(word) + ",", file=header)
        print("};", file=header)
