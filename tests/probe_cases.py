"""Generate deterministic depth and probe inputs and run a local GPU oracle."""
import argparse
import csv
import io
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile


def inputs(root, seed, count, kind):
    rng = random.Random(seed)
    width, height = (96, 54) if seed % 2 else (64, 36)
    pixels = width * height
    depths = []
    for i in range(pixels):
        if kind == "boundary":
            depths.append([14, 14 - 2**-20, 14 + 2**-20, 2000, 1999.9998, -0.0, 0.00001][i % 7])
        elif kind == "sky":
            depths.append(2000.0)
        elif kind == "sheet":
            depths.append(7.5 + (i // width) / 300.0)
        elif kind == "scattered":
            depths.append(rng.uniform(-15, 75))
        else:
            depths.append(rng.choice((0.0005, rng.uniform(0, 25), 2000, 99.99998)))
    lens = [0.0] * 24
    lens[16] = rng.choice([0.72, 1.25, 0.95])
    lens[21] = rng.choice([1.3, 1.77, 0.5])
    records = []
    for i in range(count):
        b = [0.0] * 24
        b[3] = 1.0 if rng.random() > 0.25 else 0.0
        if kind in ("ties", "inactive", "tail", "one"):
            if kind == "inactive":
                b[3] = 0.0
            elif kind == "one":
                b[3] = float(i + 1 == count)
            elif kind == "tail":
                b[3] = float(i + 2 >= count)
            else:
                b[3] = 1.0
            b[4] = b[9] = b[14] = 1.0
            b[20:23] = [100.0] * 3
        else:
            for j in range(3):
                b[4+j*4:7+j*4] = [rng.uniform(-1, 1) for _ in range(3)]
                b[7+j*4] = rng.uniform(-20, 20)
                b[20+j] = rng.choice((0, 0.1, rng.uniform(0, 5)))
        records.extend(b)
    prefix = root / str(seed)

    def put(suffix, fmt, data):
        Path(f"{prefix}-{suffix}.dat").write_bytes(struct.pack(f"<{len(data)}{fmt}", *data))

    put("res7", "f", depths)
    put("5-1-0", "f", lens)
    put("5-1-1", "I", [width, height, pixels, 0])
    put("5-1-2", "f", [0.0, 1.0, 0.0, 0.0])
    put("5-9-0", "f", records)
    return prefix, pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", nargs="+", type=Path)
    parser.add_argument("--rounds", type=int, default=2)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    counts = [1, 2, 3, 7, 23, 31, 32, 33, 63, 64, 65, 95, 96, 97, 127, 128, 129, 130, 193, 257]
    shapes = ["ties", "scattered", "boundary", "sheet", "sky", "inactive", "tail", "one", "mixed"]
    cases = [(count, shapes[(i + 2 * r) % len(shapes)]) for r in range(args.rounds)
             for i, count in enumerate(counts)]
    cases += [(n, kind) for n in (33, 128, 129, 257) for kind in ("ties", "tail", "one", "scattered", "boundary")]
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(["seed", "count", "kind", "pixels", "candidate", "mismatches"])
    failed = False
    with tempfile.TemporaryDirectory() as work:
        for i, (n, kind) in enumerate(cases):
            seed = 814301 + i
            prefix, pixels = inputs(Path(work), seed, n, kind)
            r = subprocess.run([args.runner.resolve(), f"{prefix}@compare", "1", args.reference, *args.candidate],
                               capture_output=True, text=True, timeout=30)
            rows = list(csv.DictReader(io.StringIO(r.stdout)))
            if r.returncode or len(rows) != len(args.candidate) + 1:
                print(seed, n, kind, r.stderr, file=sys.stderr)
                failed = True
            for row in rows[1:]:
                count = int(row["mismatches"])
                failed |= count != 0
                out.writerow([seed, n, kind, pixels, Path(row["shader"]).name, count])
            sys.stdout.flush()
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
