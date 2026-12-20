#!/usr/bin/env python3
"""Replay a private 1440p frame with groups of alternate fragment programs."""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PRESENT = "a96bcdaf4"


def rules(work, groups):
    present = [row for row in work if row["frag"].startswith(PRESENT)]
    if not present:
        raise ValueError("This capture has no matching presentation draw")
    event = int(present[-1]["event"])
    lines = []
    for index, group in enumerate(groups, 1):
        seen = set()
        for item in group:
            key, sep, path = item.partition("=")
            if not sep or not re.fullmatch(r"[a-f0-9]{9,64}", key) or "\n" in path:
                raise ValueError("Expected 9 to 64 hexadecimal digits followed by = and a shader path")
            ids = {row["frag"] for row in work if row["frag"].startswith(key) and
                   int(row["event"]) <= event}
            if len(ids) != 1 or ids & seen:
                raise ValueError(f"{key} must name one unambiguous module per group")
            seen.update(ids)
            spv = Path(path).resolve(strict=True)
            if not spv.is_file() or spv.suffix != ".spv":
                raise ValueError(f"Expected a compiled .spv file at {path}")
            lines.append(f"{index} {ids.pop()} {spv}\n")
    return event, "".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("work", type=Path, help="work.csv from this exact replay")
    parser.add_argument("headers", type=Path, help="matching RenderDoc api/replay directory")
    parser.add_argument("--group", nargs="+", required=True, action="append",
                        help="one or more fragment SHA256 prefixes and files, PREFIX=PATH")
    args = parser.parse_args()
    with args.work.open(newline="") as src:
        event, manifest = rules(list(csv.DictReader(src)), args.group)
    with tempfile.TemporaryDirectory(prefix="nvr-replay-") as tmp:
        folder = Path(tmp)
        rules_file = folder / "programs.txt"
        rules_file.write_text(manifest)
        layer = folder / "groups.so"
        exe = folder / "compare"
        common = [os.environ.get("CXX", "c++"), "-std=c++20", "-O2",
                  "-I", ROOT / "src", "-Wall", "-Wextra"]
        subprocess.run([*common, "-fPIC", "-shared", ROOT / "tests/group_layer.cpp",
                        "-o", layer, "-pthread", "-Wl,-z,defs", "-lcrypto"], check=True)
        subprocess.run([*common, "-std=c++17", "-DRENDERDOC_PLATFORM_LINUX", "-isystem", args.headers,
                        ROOT / "tests/groups.cpp", "-o", exe, "-Wl,--export-dynamic", "-lrenderdoc", "-lcrypto", "-ldl"],
                       check=True)
        name = "VK_LAYER_NVR_reference"
        definition = {"file_format_version": "1.1.2", "layer": {
            "name": name, "type": "GLOBAL", "library_path": str(layer), "api_version": "1.4.0",
            "implementation_version": "1", "description": "Private replay comparisons"}}
        (folder / "test.json").write_text(json.dumps(definition))
        env = dict(os.environ, VK_LOADER_LAYERS_DISABLE="~implicit~", VK_LAYER_PATH=tmp,
                   VK_INSTANCE_LAYERS=name, NVR_REPLAY_RULES=str(rules_file))
        subprocess.run([exe, args.capture, str(event), layer], env=env, check=True)


if __name__ == "__main__":
    main()
