#!/usr/bin/env python3
"""Sample game I/O, its main task and the backing block device in diagnostic trials."""
import argparse
import csv
import os
from pathlib import Path
import time

now = time.monotonic_ns

def values(text):
    return {s[0].rstrip(":"):int(s[1]) for line in text.splitlines()
            if len(s := line.split()) >= 2 and s[1].isdigit()}

def stat(text):
    # The comm field can contain spaces and closing parentheses.
    q=text.rsplit(')',1)[1].split()
    return dict(minflt=int(q[7]),majflt=int(q[9]),uticks=int(q[11]),sticks=int(q[12]),
                threads=int(q[17]),birth=int(q[19]),rss_pages=int(q[21]))

def run(pid, device, start_ns, stop_ns, output, period_ms=20):
    if not device.isalnum() or stop_ns<=start_ns or period_ms<1:
        raise ValueError("Invalid device or interval")
    proc=Path("/proc")/str(pid)
    task=proc/"task"/str(pid)
    disk=Path("/sys/class/block")/device/"stat"
    birth=stat((proc/"stat").read_text())["birth"]
    period=round(period_ms*1e6)
    deadline=start_ns
    result=[]
    while deadline<=stop_ns:
        wait=deadline-now()
        if wait>0:
            time.sleep(wait/1e9)
        t=now()
        aggregate=stat((proc/"stat").read_text())
        if aggregate.pop("birth")!=birth:
            raise RuntimeError("PID was reused")
        io=values((proc/"io").read_text())
        cpu,queued,slices=map(int,(task/"schedstat").read_text().split()[:3])
        main=values((task/"status").read_text())
        wchan=(task/"wchan").read_text().strip()
        info=list(map(int,disk.read_text().split()))
        result.append(dict(mono_ns=t,late_ns=t-deadline,
            rchar=io["rchar"],read_bytes=io["read_bytes"],syscr=io["syscr"],
            write_bytes=io["write_bytes"],syscw=io["syscw"],**aggregate,
            cpu_ns=cpu,queue_ns=queued,slices=slices,wchan=wchan,
            voluntary=main["voluntary_ctxt_switches"],involuntary=main["nonvoluntary_ctxt_switches"],
            device=device,reads=info[0],sectors=info[2],read_ms=info[3],
            writes=info[4],busy_ms=info[9],probe_ns=now()-t))
        deadline+=max(1,(now()-deadline)//period+1)*period
    with output.open("x",newline="") as f:
        writer=csv.DictWriter(f,fieldnames=result[0])
        writer.writeheader()
        writer.writerows(result)

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("pid",type=int)
    p.add_argument("device")
    p.add_argument("start_ns",type=int)
    p.add_argument("stop_ns",type=int)
    p.add_argument("output",type=Path)
    p.add_argument("--period-ms",type=float,default=20)
    run(**vars(p.parse_args()))
