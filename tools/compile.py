#!/usr/bin/env python3
"""Build original shaders and generate C++ data from validated SPIR-V only."""
import hashlib
import pathlib
import struct
import subprocess
import sys

source = pathlib.Path(__file__).resolve().parents[1] / "shaders"
dest = pathlib.Path(sys.argv[1]).resolve()
dest.mkdir(parents=True, exist_ok=True)
code = ["#pragma once", "#include <cstdint>", "namespace nvr::shaders {"]
for name in ["rigid", "instanced", "skinned", "depth", "negative"]:
    target = dest / (name + ".spv")
    stage = "frag" if name in {"depth", "negative"} else "vert"
    subprocess.run(["glslc", "--target-env=vulkan1.2", "-O", "-D" + name.upper(),
                    source / ("depth." + stage), "-o", target], check=True)
    # Match the FP environment of the known material. GLSL clamp ordinarily
    # maps to FClamp, whose NaN behavior is not the required numeric clamp.
    asm = subprocess.check_output(["spirv-dis", target], text=True)
    lines = ["OpCapability SignedZeroInfNanPreserve"]
    for line in asm.splitlines():
        lines.append(line.replace(" FClamp ", " NClamp "))
        if line.strip().startswith("OpEntryPoint"):
            entry = line.split()[2]
            lines.append(f"OpExecutionMode {entry} SignedZeroInfNanPreserve 32")
    subprocess.run(["spirv-as", "--target-env", "spv1.5", "-o", target, "-"],
                   input="\n".join(lines)+"\n", check=True, text=True)
    subprocess.run(["spirv-val", "--target-env", "vulkan1.2", target], check=True)
    data = target.read_bytes()
    print(hashlib.sha256(data).hexdigest(), name)
    if name != "negative":
        code.append(f"inline constexpr uint32_t {name}[]={{")
        code.extend("  " + "".join(f"0x{v:08x}," for v, in struct.iter_unpack("<I", data[i:i+32]))
                    for i in range(0, len(data), 32))
        code.append("};")
code.append("}")
(dest / "shaders.hpp").write_text("\n".join(code)+"\n")
