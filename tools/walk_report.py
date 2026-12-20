#!/usr/bin/env python3
"""Pool every timing window and also report the route-selected subset."""
import csv
import io
import sys
from pacing import trial, metrics, ROOT, check

SERIES = ("v206Move", "v211Move", "v212Move", "v213Move", "v214Move")


def records():
    for group in SERIES:
        folders = sorted(ROOT.glob(group + "_*"))
        if not folders:
            continue
        windows = [trial(folder, ROOT / "v197Steer_01")[0] for folder in folders]
        check(len({m["mode"] for m,ms in windows}) == 1, "configuration mismatch")
        for subset in ("all", "matched", "matched_no_pipeline"):
            selected = [(m,ms) for m,ms in windows if subset=="all" or
                        (m["match"] and (subset=="matched" or m["pipelines"]==0))]
            if not selected:
                continue
            data = [ms for m,intervals in selected for ms in intervals]
            stats = metrics(data)
            row = dict(series=group, subset=subset, walks=len(selected), total=len(windows),
                       pipelines=sum(m["pipelines"] for m,ms in selected))
            for col in ("frames","fps","mean_ms","p99_ms","late_pct","worst","late","long"):
                row[col] = round(stats[col],5)
            yield row


def render():
    data = list(records())
    stream = io.StringIO()
    writer = csv.DictWriter(stream, fieldnames=data[0].keys())
    writer.writeheader()
    writer.writerows(data)
    return stream.getvalue().encode()


if __name__ == "__main__":
    sys.stdout.buffer.write(render())
