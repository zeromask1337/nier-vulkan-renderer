#!/usr/bin/env python3
"""Assemble the measurement kit from an explicit list of diagnostic inputs."""
import argparse
import hashlib
from pathlib import Path
import stat
from zipfile import ZipFile, ZipInfo, ZIP_STORED, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
FOLDER = "nier-vulkan-2.2-validation/"
TOOLS = """blocks batching pacing paired pathcmp phases replay_report sysprobe_report
task_batches thread_report wait_report spin_report walk_report validate_preview package_validation"""
LAB = """bench.py control.py gpu.py intervals.py lean.h lean.py record.py samples.cpp stalls.py
sysprobe.py thread_lifetime.cpp timing.h waits.py"""
EXTRA = """README.md REPORT.md tests/sequence_replay.cpp tests/test_analysis.py
lab/README.md lab/build.sh lab/build-diagnostic.sh lab/lean.patch lab/sequence.hpp
lab/sequence.py lab/contrast.py lab/frames.py lab/reactive.patch lab/guarded.patch
lab/scoped.patch lab/dual.patch lab/gap/frame.cpp lab/gap/gap.json
lab/observer/vk.json lab/observer/camera.hpp lab/observer/trace.cpp"""
RECORDS = (
    ".csv", ".csv.gz", "/lean.bin.gz", "/trace.log", "/events.log",
    "/reactive-211.log", "/check-211.log", "/extra.txt", "/cache.txt",
    "/gpu-validation.log", "/configuration.txt"
)


def files():
    for path in EXTRA.split():
        yield ROOT / path
    for name in TOOLS.split():
        yield ROOT / "tools" / (name + ".py")
    for name in LAB.split():
        yield ROOT / "lab" / "n195" / name
    for name in ("motion.comp", "motion.hpp", "bridge.hpp", "graph.hpp"):
        yield ROOT / "lab" / "pilot" / "pre-mask" / name
    for f in (ROOT / "results").rglob("*"):
        if f.is_dir() and not f.is_symlink():
            continue
        if not str(f).endswith(RECORDS):
            raise ValueError(f"unlisted record type {f}")
        yield f


def write(target):
    objects = sorted(files())
    if len(set(objects)) != len(objects):
        raise ValueError("duplicate paths")
    manifest = []
    def put(z, name, data, executable=False):
        item = ZipInfo(FOLDER + name, (2026, 12, 16, 12, 0, 0))
        item.create_system = 3
        item.external_attr = (stat.S_IFREG | (0o755 if executable else 0o644)) << 16
        z.writestr(item, data, compress_type=ZIP_STORED if name.endswith(".gz") else ZIP_DEFLATED)
    with ZipFile(target, "x") as z:
        for f in objects:
            if f.resolve() != f or not f.is_file():
                raise ValueError(f"expected regular file {f}")
            data = f.read_bytes()
            if (b"/" + b"home/") in data and not f.name.endswith(".gz"):
                raise ValueError(f"private absolute path in {f}")
            name = f.relative_to(ROOT).as_posix()
            manifest.append(f"{hashlib.sha256(data).hexdigest()}  {name}\n")
            put(z, name, data, f.suffix == ".sh")
        put(z, "SHA256SUMS", "".join(manifest).encode())
    with ZipFile(target, "r") as z:
        if z.testzip() is not None:
            raise ValueError("bad archive")
    print("PASS", len(objects), "verified inputs,", target.stat().st_size, "archive bytes")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("target", type=Path)
    write(p.parse_args().target)
