#!/usr/bin/env python3
"""Count and classify active spatial lighting variants in a private replay."""
import csv
from pathlib import Path
import struct
import sys


def specialization(blob, surfaces=False):
    # The validated rewrite leaves one OpNop after each OpCopyObject.
    if len(blob)%4 or len(blob) < 20:
        raise ValueError("invalid SPIR-V size")
    code = struct.unpack(f"<{len(blob)//4}I", blob)
    if code[0] != 0x07230203:
        raise ValueError("invalid magic")
    offset, kinds, values, samples = 5, set(), {}, set()
    reused = False
    while offset < len(code):
        size, op = divmod(code[offset], 65536)
        end = offset+size
        if not size or end > len(code):
            raise ValueError("truncated instruction")
        if op == 43 and size == 4:
            values[code[offset+2]]=code[offset+3]
        if op == 87 and size == 5:
            samples.add(code[offset+2])
        if op == 83 and size == 4 and end<len(code) and code[end]==0x10000:
            target = code[offset+3]
            if target in samples:
                reused = True
                offset=end
                continue
            value=values[target]
            if value not in (0,65535):
                raise ValueError("unknown variant")
            kinds.add(value)
        offset=end
    if surfaces:
        return int(reused)
    return (65535 in kinds)+2*(0 in kinds)


def run(parent, surfaces=False):
    usage = {}
    programs = {}
    with (parent / "work.csv").open() as f:
        for draw in csv.DictReader(f):
            if draw["frag"]:
                key=draw["frag"]
                usage.setdefault(key, [0,0])
                usage[key][0]+=1
                usage[key][1]+=int(draw["ps"])
    with (parent / "stages.csv").open() as f:
        for shader, n, sha in csv.reader(f):
            if sha not in usage:
                continue
            flags = specialization((parent / "private" / f"{shader}.spv").read_bytes(), surfaces)
            if flags:
                programs[shader]=flags
                print(shader, flags, *usage[sha], file=sys.stderr)
    print(len(programs))


if __name__ == "__main__":
    run(Path(sys.argv[1]), "--surfaces" in sys.argv[2:])
