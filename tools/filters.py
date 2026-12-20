#!/usr/bin/env python3
"""Compare FP16 RGBA readbacks from frame 17 of the moving HDR fixture."""
import argparse
from pathlib import Path
import numpy as np


def read(path):
    pixels = np.fromfile(path, dtype="<f2").reshape(-1, 4)[:, :3].astype(np.float32)
    if not len(pixels) or not np.isfinite(pixels).all():
        raise ValueError(f"{path} missing or nonfinite pixels")
    return pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("variants", type=Path, nargs="+")
    args = parser.parse_args()
    ref = read(args.reference)
    print("variant,pixels,changed,mae_rgb,rmse_rgb,peak_rgb,above_0.01,above_0.1")
    for path in args.variants:
        test = read(path)
        if test.shape != ref.shape:
            raise ValueError(f"{path} wrong dimensions")
        diff = np.abs(test - ref)
        peak = diff.max(axis=1)
        print(f"{path.name},{len(peak)},{np.count_nonzero(peak)},"
              f"{diff.mean(dtype=np.float64):.9f},{np.sqrt(np.mean(diff*diff, dtype=np.float64)):.9f},"
              f"{peak.max():.7f},{(peak>.01).sum()},{(peak>.1).sum()}")


if __name__ == "__main__":
    main()
