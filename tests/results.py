#!/usr/bin/env python3
"""Verify same-frame outputs, observer evidence and paired benchmark tables."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
results=root/'results'
def read(file):
    with open(file) as f:
        return list(csv.DictReader(f))

def verify_replay(stem, base, test):
    data=read(results/(stem+'.csv'))
    assert len(data)==49
    assert len({r['event'] for r in data})==1
    assert all(int(r['draws'])>300 for r in data)
    inputs={}
    for variant in (base,test,'restored'):
        samples=[r for r in data if r['variant']==variant]
        assert len(samples)==16
        for r in samples:
            assert int(r['bytes'])==2560*1440*4 and not int(r['changed_bytes'])
        hashes={(r['attachment'],int(r['sample'])):r['sha256'] for r in samples}
        assert set(hashes)=={(k,i) for i in range(8) for k in ('color','depthStencil')}
        if inputs:
            assert hashes==inputs
        else:
            inputs=hashes
    negative=[r for r in data if r['variant']=='negative']
    assert len(negative)==1 and int(negative[0]['changed_bytes'])>1_000_000
    print(stem, '16/16 matched, negative control detected')

def verify_windows(name):
    with tempfile.TemporaryDirectory() as temp:
        dest=Path(temp)
        for k in ('windows.csv','targets.csv','nvml.csv','frames.csv.gz'):
            (dest/k).write_bytes((results/name/k).read_bytes())
        subprocess.run([sys.executable,'-B',root/'tools/analyze.py',dest],check=True)
        for k in ('runs.csv','summary.csv','pairs.csv'):
            assert (dest/k).read_bytes()==(results/name/k).read_bytes()

verify_replay('gate','reference','native')
verify_replay('courtyard','reference','native')
verify_replay('installed','installed','bridge')
verify_windows('paired')
verify_windows('copy')
timings=read(results/'gpu/summary.csv')
assert len(timings)==4 and all(int(t['cycles'])==int(t['calibrated'])==316 for t in timings)
for scene in ('gate','courtyard'):
    data=read(results/(scene+'-uses.csv'))
    destinations=[r['texture'] for r in data if r['format']=='D24S8' and r['samples']=='8' and r['usage']=='CopyDst']
    assert len(destinations)==1
    assert {r['usage'] for r in data if r['texture']==destinations[0]}=={'Barrier','Discard','CopyDst'}
print('PASS replay, observer consistency, depth copy uses, GPU timing coverage')
