#!/usr/bin/env python3
"""Alternate the bridge and native renderer in one warmed process, with identical instrumentation."""
import argparse
import csv
import time
from pathlib import Path

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('folder', type=Path)
p.add_argument('pid', type=int)
p.add_argument('scene', choices=['gate', 'courtyard'])
p.add_argument('--seconds', type=int, default=7)
p.add_argument('--copy-test',action='store_true',help='Use only with the separate lab lifetime observer')
args = p.parse_args()
root = args.folder
switch = root/'enable'
order = '01101001' if args.scene == 'gate' else '10010110'
name = 'life' if args.copy_test else 'render'
assert (root/f'{name}-{args.pid}.csv').is_file()
assert args.seconds >= 4
with (root/(args.scene+'.windows')).open('x') as out:
    table = csv.writer(out)
    table.writerow(['scene','window','enabled','start','stop'])
    for i, mode in enumerate(order):
        temp = switch.with_suffix('.next')
        temp.write_text(mode+'\n')
        temp.replace(switch)
        time.sleep(2)
        start = time.monotonic_ns()
        time.sleep(args.seconds)
        stop = time.monotonic_ns()
        table.writerow([args.scene, i, mode, start, stop])
        out.flush()
        print(args.scene, i, mode, 'done', flush=True)
switch.write_text('0\n' if args.copy_test else '1\n')
time.sleep(1)
