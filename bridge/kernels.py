#!/usr/bin/env python3
"""Build and validate the replacement compute shaders from supplied GLSL."""
from pathlib import Path
import argparse
import hashlib
import re
import struct
import subprocess
import tempfile

SRC = Path(__file__).resolve().parent / "shading" / "src"


def compile_kernel(source, name, target, scratch):
    tmp = scratch / f"{name}.spv"
    subprocess.run(["glslc", "-O", "--target-env=vulkan1.2", str(source), "-o", str(tmp)], check=True)
    assembly = subprocess.check_output(["spirv-dis", str(tmp)], text=True)
    # Use the actual entry point ID. Its numeric value varies between compilers.
    entries = re.findall(r'OpEntryPoint GLCompute (%\S+) "main"', assembly)
    if len(entries) != 1:
        raise ValueError(f"{name} requires exactly one compute entry point")
    entry = entries[0]
    edge = name in ("tiles_ctwo", "tiles_cfull")
    lines = ["OpCapability SignedZeroInfNanPreserve"] if edge else []
    for line in assembly.splitlines():
        lines.append(line)
        if not edge and line.strip() == "OpCapability Shader":
            lines.append("OpCapability SignedZeroInfNanPreserve")
        if line.strip().startswith("OpEntryPoint " if edge else f"OpExecutionMode {entry} LocalSize "):
            lines.append(f"OpExecutionMode {entry} SignedZeroInfNanPreserve 32")
    if sum("SignedZeroInfNanPreserve" in line for line in lines) != 2:
        raise ValueError("unexpected float controls")
    subprocess.run(["spirv-as", "--target-env", "spv1.5", "-o", str(tmp)],
                   input="\n".join(lines)+"\n", text=True, check=True)
    subprocess.run(["spirv-val", "--target-env", "vulkan1.2", str(tmp)], check=True)
    data = tmp.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    lines = [f"static constexpr unsigned {name}Words[]={{"]
    for i in range(0, len(data), 32):
        lines.append("".join(f"0x{x:08x}," for x, in struct.iter_unpack("<I", data[i:i+32])))
    lines += ["};", f'constexpr const char* {name}Hash="{digest}";']
    target.write_text("\n".join(lines)+"\n")
    print(source.name, digest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare generated and checked-in files")
    parser.add_argument("--output", type=Path, help="write headers and SPIR-V files into this directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        products = []
        variants = ("tiles_a", "tiles_ctwo", "tiles_cfull")
        for source, name in [("tiles.comp", "tile"), ("points.comp", "point"),
                             *((v+".comp", v) for v in variants)]:
            header = root / f"{name}_words.inc"
            compile_kernel(SRC / source, name, header, root)
            if args.check and name not in variants and header.read_bytes() != (SRC / header.name).read_bytes():
                raise SystemExit(f"Shader mismatch in {header.name}")
            if name not in variants or args.output:
                products.append(header)
        if args.output:
            args.output.mkdir(exist_ok=True, parents=True)
            products += sorted(root.glob("*.spv"))
        if args.output or not args.check:
            for file in products:
                (args.output or SRC).joinpath(file.name).write_bytes(file.read_bytes())


if __name__ == "__main__":
    main()
