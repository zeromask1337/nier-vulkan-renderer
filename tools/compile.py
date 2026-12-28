#!/usr/bin/env python3
"""Build original shaders and generate C++ data from validated SPIR-V only."""
if __name__ == "__main__":
    from pathlib import Path
    if Path(__file__).with_name("devbench_guard.py").is_file():
        from devbench_guard import require_devbench
        require_devbench()

import hashlib
import pathlib
import struct
import subprocess
import sys

source = pathlib.Path(__file__).resolve().parents[1] / "shaders"
dest = pathlib.Path(sys.argv[1]).resolve()
dest.mkdir(parents=True, exist_ok=True)
code = ["#pragma once", "#include <cstdint>", "namespace nvr::shaders {"]
for name in ["half_particle_vs", "half_particle_fs", "half_particle_tiles_vs", "half_particle_tiles_gs", "half_particle_fast_fs",
             "rigid", "instanced", "skinned", "depth", "negative", "motion", "motion_zero", "motion_discard", "bloom_a", "cascade_c4",
             "cascade", "cascade_safe9", "cascade_fast", "cascade_projected", "volume", "fog_h", "fog_v", "volume_half", "fog_cell_h", "fog_cell_v", "fog_compact_h", "fog_compact_v", "fog_reconstruct", "mist", "dust", "dust_library", "dust_empty", "cutout", "cutout_skin"]:
    target = dest / (name + ".spv")
    stage = "vert" if name in {"rigid", "instanced", "skinned"} else "frag"
    program = name.split("_")[0] if name.startswith(("motion", "cascade", "dust", "cutout", "volume", "fog", "mist")) else "depth"
    if name.startswith(("fog_compact","fog_recon")):program="compact"
    if name in ("motion_discard","bloom_a"):program=name
    if name.startswith("half_particle_"):
        program = name.rsplit("_", 1)[0]
        stage = {"vs":"vert", "gs":"geom", "fs":"frag"}[name.rsplit("_", 1)[1]]
    subprocess.run(["glslc", "--target-env=vulkan1.2", "-O", "-D" + name.upper(),
                    source / f"{program}.{stage}", "-o", target], check=True)
    # Match the FP environment of the known material. GLSL clamp ordinarily
    # maps to FClamp, whose NaN behavior is not the required numeric clamp.
    if name != "bloom_a":
        asm = subprocess.check_output(["spirv-dis", target], text=True)
        lines = ["OpCapability SignedZeroInfNanPreserve"]
        for line in asm.splitlines():
            lines.append(line.replace(" FClamp ", " NClamp ").replace(" FMax ", " NMax ").replace(" FMin ", " NMin "))
            if line.strip().startswith("OpEntryPoint"):
                entry = line.split()[2]
                lines.append(f"OpExecutionMode {entry} SignedZeroInfNanPreserve 32")
        subprocess.run(["spirv-as", "--target-env", "spv1.5", "-o", target, "-"],
                       input="\n".join(lines)+"\n", check=True, text=True)
    subprocess.run(["spirv-val", "--target-env", "vulkan1.2", target], check=True)
    data = target.read_bytes()
    print(hashlib.sha256(data).hexdigest(), name)
    if name not in ("negative", "motion_zero", "dust_empty"):
        code.append(f"inline constexpr uint32_t {name}[]={{")
        code.extend("  " + "".join(f"0x{v:08x}," for v, in struct.iter_unpack("<I", data[i:i+32]))
                    for i in range(0, len(data), 32))
        code.append("};")
code.append("}")
(dest / "shaders.hpp").write_text("\n".join(code)+"\n")
