#!/usr/bin/env python3
"""Build the seven FSR 3.1.4 compute stages and reflect set 0 from their SPIR-V."""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess as sp

REV = "c6efa6bf7f2027b3ec94f28578bb5965eabb9e55"
STAGES = ("prepare_inputs", "luma_pyramid", "shading_change_pyramid", "shading_change",
          "prepare_reactivity", "luma_instability", "accumulate")
OPTIONS = ("LOW_RESOLUTION_MOTION_VECTORS=1", "HDR_COLOR_INPUT=1",
           "INVERTED_DEPTH=0",
           "APPLY_SHARPENING=0", "JITTERED_MOTION_VECTORS=0")
KERNELS = {"reference": 0, "table": 1, "approximate": 2}

def decode(blob):
    w = struct.unpack(f"<{len(blob)//4}I", blob)
    if w[0] != 0x07230203:
        raise ValueError("Invalid shader module")
    pos = 5
    names, bindings, sets, size = {}, {}, {}, None
    while pos < len(w):
        op, count = w[pos] & 65535, w[pos] >> 16
        if not count or pos + count > len(w):
            raise ValueError("Invalid instruction")
        a = w[pos+1:pos+count]
        if op == 5:
            names[a[0]] = struct.pack(f"<{len(a)-1}I", *a[1:]).split(b"\0")[0].decode()
        if op == 71 and a[1] in (33, 34):
            (bindings if a[1] == 33 else sets)[a[0]] = a[2]
        if op == 16 and a[1] == 17:
            size = a[2:]
        pos += count
    if not size or not bindings or set(bindings) != set(sets) or any(sets.values()):
        raise ValueError("Expected one descriptor set and literal local dimensions")
    result = sorted((n, names[i]) for i, n in bindings.items())
    if len(set(bindings.values())) != len(result):
        raise ValueError("Duplicate descriptor binding")
    return size, result, w

def build(root, dest, kernel="table"):
    rev = sp.check_output(["git","-C", root, "rev-parse","HEAD"], text=True).strip()
    if rev != REV:
        raise ValueError(f"Expected FidelityFX SDK v1.1.4 at {REV}")
    dest.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(root/"LICENSE.txt", dest/"LICENSE-FidelityFX.txt")
    gpu = root/"sdk/include/FidelityFX/gpu"
    shaders = root/"sdk/src/backends/vk/shaders/fsr3upscaler"
    flags = ["-DFFX_GPU=1", "-DFFX_GLSL=1", "-DFFX_HALF=0"]
    flags += ["-DFFX_FSR3UPSCALER_OPTION_"+flag for flag in OPTIONS]
    flags.append(f"-DFFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE={KERNELS[kernel]}")
    out = ["#pragma once", '#include <cstdint>', '#include <cstddef>',
           "namespace nvr::fsr {",
           "struct Slot { uint32_t binding; const char* name; };",
           "struct Shader { const char* name; const uint32_t* code; size_t bytes; const Slot* slots; size_t count; uint32_t x,y,z; };"]
    stages = []
    for name in STAGES:
        source = shaders/f"ffx_fsr3upscaler_{name}_pass.glsl"
        path = dest/f"{name}.spv"
        sp.run(["glslangValidator","-V","--target-env","vulkan1.2","-S","comp",
                "-I"+str(gpu), "-I"+str(gpu/"fsr3upscaler"), *flags, source, "-o", path], check=True)
        sp.run(["spirv-val","--target-env","vulkan1.2",path], check=True)
        size, slots, words = decode(path.read_bytes())
        out.append(f"inline constexpr uint32_t module_{name}[]={{")
        out.extend(",".join(hex(v) for v in words[i:i+12])+"," for i in range(0,len(words),12))
        out.append("};")
        out.append(f"inline constexpr Slot slots_{name}[]={{")
        for idx, key in slots:
            if not key.isidentifier() or not key.isascii():
                raise ValueError("Invalid descriptor name")
            out.append(f'{{{idx},"{key}"}},')
        out.append("};")
        local = ",".join(map(str,size))
        stages.append(f'{{"{name}",module_{name},sizeof(module_{name}),slots_{name},{len(slots)},{local}}},')
        print(name, size, len(slots), hashlib.sha256(path.read_bytes()).hexdigest())
    out += ["inline constexpr Shader stages[]={",*stages,"};","}"]
    (dest/"fsr_stages.hpp").write_text("\n".join(out)+"\n")
    motion = Path(__file__).with_name("motion.comp")
    module = dest/"motion.spv"
    args = ["glslangValidator","-V","--target-env","vulkan1.2","-S","comp",motion]
    sp.run([*args,"-o",module],check=True)
    sp.run(["spirv-val","--target-env","vulkan1.2",module],check=True)
    sp.run([*args,"--vn","nvr_motion","-o",dest/"fsr_motion.hpp"],check=True)
    print("motion",hashlib.sha256(module.read_bytes()).hexdigest())

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--history-filter", choices=KERNELS, default="table",
                        help="Use table for a release rebuild. Alternatives are lab controls.")
    args = parser.parse_args()
    build(args.sdk, args.output, args.history_filter)

