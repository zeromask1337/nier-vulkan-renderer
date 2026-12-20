#!/usr/bin/env python3
"""Use the separate full-frame observer in the development workspace."""
from pathlib import Path
import argparse
import sys
import time
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'profile'/'tools'))
from request import request

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("lab",type=Path)
parser.add_argument("view",choices=["gate","yard"])
args=parser.parse_args()
switch=args.lab/'logs'/'enable'
for i,mode in enumerate("01101001" if args.view=="gate" else "10010110"):
    temp=switch.with_suffix('.next')
    temp.write_text(mode+'\n')
    temp.replace(switch)
    time.sleep(1.4)
    request(args.lab/'spans',f'{args.view}{mode}_{i:02d}_2',2,80)
switch.write_text('1\n')
