"""Supply the existing recorder harness with BP calls in CB/index order.
Usage: python tests/bridge30_replay.py patched-dxvk BP
"""
import csv
import lzma
from collections import defaultdict
from pathlib import Path
import subprocess
import sys

dx, bp = map(Path, sys.argv[1:])
def read(file):
    with lzma.open(bp/file,'rt') as f:
        yield from csv.DictReader(f)

calls=defaultdict(list)
for row in read('dependencies.csv.xz'):
    calls[row['cb'],int(row['index'])].append(row)
barriers={(e['command_buffer'],int(e['index'])):e for e in read('gpu_events.csv.xz')
          if e['type']=='PipelineBarrier2'}
assert len(barriers)==8409
assert len({e['frame'] for e in barriers.values()})==100
fields='srcStageMask dstStageMask srcAccessMask dstAccessMask oldLayout newLayout aspect baseMip levelCount baseLayer layerCount image_id'.split()
out=[]
for (cb,i),event in sorted(barriers.items()):
    batch=calls[cb,i]
    assert batch and all(r['frame']==event['submit_frame'] and r['dependencyFlags']=='0x0' and
        r['dep_pNext']==r['pNext']=='0' and (r['kind']=='memory' or
        r['kind']=='image' and r['srcQ']==r['dstQ']=='4294967295') for r in batch)
    # Scope is limited to neighboring recorder events in the same interval.
    prev=barriers.get((cb,i-1))
    adjacent=prev and prev['id'].rsplit('.',1)[0]==event['id'].rsplit('.',1)[0]
    out.append(f"{int(bool(adjacent))} {len(batch)}")
    for r in batch:
        out.append(' '.join(str(int(r[k],0)) for k in fields))
subprocess.run([sys.executable,str(Path(__file__).with_name('release_join.py')),str(dx),'--bp'],
               input='\n'.join(out),text=True,check=True)
