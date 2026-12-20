#!/usr/bin/env python3
"""Verify the frozen public measurements. No game installation or GPU needed."""
import io
import csv
import subprocess
import sys
from pathlib import Path
from statistics import median
from paired import rows
from pacing import check
import replay_report
import wait_report
import walk_report

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "results"


def shortcuts():
    for name in ("v205Keys", "v206Keys", "v206CleanSuper", "v211Keys"):
        p = OUT / "keys" / name
        trials = rows(p / "shortcut.csv")
        frames = rows(p / "frames.csv")
        log = (p / "events.log").read_text()
        affected = name == "v205Keys"
        check(("160x31" in log) == affected, name + " size")
        check("1504x848 to 2560x1440" in log, name + " FSR")
        check([s["action"] for s in trials] == ["baseline"] + ["chord"] * 5,
              "bad key sequence")
        for i, t in enumerate(trials):
            a, b = int(t["start"]), int(t["stop"])
            ff = [r for r in frames if a <= int(r["mono_ns"]) <= b]
            check(len(ff) > 100, name + " incomplete")
            errors = sum(int(f["result"]) not in (0, 1000001003) for f in ff)
            check(errors == int(t["failures"]) == int(affected and i == 1),
                  name + " inconsistent present result")
    print("PASS shortcut control and 15 patched key trials")


def replays():
    p = OUT / "replay"
    cases = ["plain{}", "zero{}", "guardzero{}", "scoped/plain{}", "scoped/scoped{}"]
    for pattern in cases:
        replay_report.validate(p, pattern)
    for pattern in ["active{}g0.8", "guarded{}g0.8", "dual{}g0.8", "final{}g0.8"]:
        replay_report.validate(p, pattern, check=False)
    savings = []
    for i in range(1, 10):
        ref = rows(p / f"guarded{i}g0.8.csv")
        final = rows(p / f"final{i}g0.8.csv")
        for a,b in zip(ref, final, strict=True):
            fields = a.keys() - {"motion_us", "graph_us"}
            check(all(a[k] == b[k] for k in fields), "different enabled mask summary")
            if i in (1, 6):
                check(int(b["active"]) == 0, "stationary mask activity")
        plain, scoped = (rows(p / "scoped" / f"{label}{i}.csv") for label in ("plain","scoped"))
        def cost(clip):
            return median(float(r["graph_us"]) for r in clip[5:])
        savings.append(cost(plain) - cost(scoped))
    for record in rows(p / "comparison.csv"):
        method = record.pop("method")
        expected = replay_report.compare(rows(p / (method + ".csv")), record["area"],
                                         record["mask"], record["state"] == "still")
        check({k: str(v) if v is not None else "" for k, v in expected.items()} == record,
              "inconsistent reconstruction metric")
    for filename in ["gpu-validation.log","reactive-211.log", "check-211.log", "live-211.csv", "scoped/validation.csv"]:
        text = (p / filename).read_text().lower()
        check(not any(k in text for k in ("vuid", "error", "warning", "sync-hazard", "fail")),
              filename + " validation output")
        if filename.endswith(".csv"):
            check(len(text.splitlines()) == 41, "incomplete replay validation")
    print("PASS 9 × 40 frames, 45 bypass checkpoints, active-mask summaries and aggregate metrics")
    print("Median per-clip FSR graph saving (µs)", round(median(savings), 3),
          "range", round(min(savings), 3), round(max(savings), 3))


def scheduler():
    data = OUT / "system"
    for name, sample, pattern in [("longsite210", "site210main", "v210Link_*"),
                                  ("long210", "waits210", "v210Cache_*")]:
        expected = wait_report.report(data / (sample + ".csv.gz"),
                                      sorted((OUT / "pacing").glob(pattern)), 10.)
        out = io.StringIO()
        writer = csv.DictWriter(out, fieldnames=expected[0].keys())
        writer.writeheader()
        writer.writerows(expected)
        check(out.getvalue().encode() == (data / (name + ".csv")).read_bytes(), name)
    print("PASS scheduler interval joins")


def verify():
    shortcuts()
    replays()
    scheduler()
    check(walk_report.render() == (OUT / "walks.csv").read_bytes(), "invalid walk table")
    for script in ("tests/test_analysis.py", "tools/pacing.py", "tools/spin_report.py"):
        subprocess.run([sys.executable, "-B", str(ROOT / script)], check=True)
    print("PASS offline validation")


if __name__ == "__main__":
    verify()
