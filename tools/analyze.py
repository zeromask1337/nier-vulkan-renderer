#!/usr/bin/env python3
"""Verify complete paired windows, export small reproducible datasets and compute paired effects."""
if __name__ == "__main__":
    from pathlib import Path
    if Path(__file__).with_name("devbench_guard.py").is_file():
        from devbench_guard import require_devbench
        require_devbench()

import argparse
import csv
import gzip
from pathlib import Path
from statistics import median, mean

def require(test, message):
    if not test:
        raise ValueError(message)

def read(file):
    op = gzip.open if file.suffix == '.gz' else open
    with op(file, 'rt', newline='') as f:
        return list(csv.DictReader(f))

def write(file, rows):
    op = gzip.open if file.suffix == '.gz' else open
    with op(file, 'wt', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=rows[0].keys(), lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)

def integer(rows):
    return [{k:int(v) for k,v in row.items()} for row in rows]

def trim(folder, pid, out, copy_test):
    obs = read(folder/f'frames-{pid}.csv')
    name = 'life' if copy_test else 'render'
    renderer = {r['frame']-int(not copy_test):r for r in integer(read(folder/f'{name}-{pid}.csv'))}
    gpu = read(folder/'gpu.csv')
    images = read(folder/f'images-{pid}.csv')
    swaps = [r for r in images if r['object']=='swapchain']
    windows = read(folder/'gate.windows') + read(folder/'courtyard.windows')
    first = int(windows[0]['start'])
    last = int(windows[-1]['stop'])
    swap = [s for s in swaps if int(s['mono_ns'])<=last][-1]
    require(int(swap['mono_ns'])<first, 'changed swapchain')
    prior = [r for r in images if r['object']=='target' and int(r['mono_ns'])<first and
             r['width']=='2560' and r['height']=='1440' and r['samples']=='8' and r['format'] in ['100','129','122']]
    require(set(r['format'] for r in prior)=={'100','129','122'}, 'missing MSAA8 target')
    write(out/'targets.csv', [swap]+prior)
    write(out/'windows.csv', windows)
    write(out/'nvml.csv', [r for r in gpu if first<=int(r['mono_ns'])<=last])
    frames = []
    for r in obs:
        if first<=int(r['mono_ns'])<=last:
            native = renderer[int(r['frame'])]
            frames.append({**r, **{'nvr_'+k:v for k,v in native.items()}})
    write(out/'frames.csv.gz',frames)
def metrics(a):
    ms=sorted(a)
    return dict(intervals=len(ms), fps=1000/mean(ms), mean_ms=mean(ms), median_ms=median(ms),
                p99_ms=ms[round(.99*(len(ms)-1))], budget_pct=100*sum(v<=1000/120 for v in ms)/len(ms))

def summarize(out):
    data = read(out/'frames.csv.gz')
    gpu = read(out/'nvml.csv')
    targets = read(out/'targets.csv')
    swap=targets[0]
    require(swap['object']=='swapchain' and swap['width']=='2560' and swap['height']=='1440'
            and swap['usage_or_mode']=='0','non-immediate or wrong size')
    require({'100','122','129'}=={s['format'] for s in targets[1:] if s['samples']=='8'
            and s['width']=='2560' and s['height']=='1440'}, 'not High MSAA8')
    copy_test = 'nvr_skipped' in data[0]
    results=[]
    pooled=[]
    paired=[]
    for scene,order in [('gate','01101001'),('courtyard','10010110')]:
        windows = [r for r in read(out/'windows.csv') if r['scene']==scene]
        require(''.join(w['enabled'] for w in windows)==order, 'unbalanced order')
        all_ms=[[],[]]
        streams=['nvr_'+k for k in ('rigid','instanced','skinned')]
        pairs=[]
        for i,w in enumerate(windows):
            a,b,mode=(int(w[k]) for k in ('start','stop','enabled'))
            f=[r for r in data if a<=int(r['mono_ns'])<b]
            nv=[r for r in gpu if a<=int(r['mono_ns'])<b]
            require(len(f)>200 and len(nv)>=15 and int(w['window'])==i,'insufficient data')
            ns=[int(r['mono_ns']) for r in f]
            require(ns[0]-a<1e8 and b-ns[-1]<1e8,'short window')
            require(all(int(r['nvr_frame'])==int(r['frame'])+int(not copy_test) and 0<=int(r['mono_ns'])-int(r['nvr_ns'])<5e6
                        for r in f),'unmatched observers')
            require(all(int(r['result'])==0 and int(r['dispatches'])==4 and int(r['indexed'])>=500 for r in f),
                    'not comparable gameplay')
            require(all(int(y['frame'])==int(x['frame'])+1 for x,y in zip(f,f[1:])), 'missing observation')
            if copy_test:
                require(all(int(r['nvr_armed'])==mode and int(r['nvr_warnings'])==0 and
                            int(r['nvr_reads'])==0 and int(r['nvr_other'])==0 for r in f),'unexpected use')
                counts={k:int(f[-1][k])-int(f[0][k]) for k in ('nvr_matching','nvr_discards','nvr_skipped')}
                require(abs(counts['nvr_matching']-len(f)+1)<=2 and
                        abs(counts['nvr_discards']-counts['nvr_matching'])<=1 and
                        counts['nvr_skipped']==mode*counts['nvr_matching'], 'wrong transfers')
            else:
                require(all(int(r['nvr_enabled'])==mode and int(r['nvr_programs'])>=3 and
                            int(r['nvr_failed'])==0 for r in f),'material or mode change')
                counts={k:int(f[-1][k])-int(f[0][k]) for k in streams}
                require(all(v>0 if mode else v==0 for v in counts.values()),'native draw count mismatch')
            intervals=[(y-x)/1e6 for x,y in zip(ns,ns[1:])]
            all_ms[mode].extend(intervals)
            report=dict(scene=scene,window=i,enabled=mode,**metrics(intervals),**counts,
                        gpu_pct=mean(float(r['gpu_pct']) for r in nv),
                        clock_mhz=mean(float(r['core_mhz']) for r in nv),
                        indexed=median(int(r['indexed']) for r in f),
                        compilations=sum(int(r['pipelines']) for r in f))
            results.append(report)
            if i%2==1:
                p0,p1=sorted(results[-2:],key=lambda t:t['enabled'])
                pairs.append(p1['mean_ms']-p0['mean_ms'])
        for mode, a in enumerate(all_ms):
            rows=[r for r in results if r['scene']==scene and r['enabled']==mode]
            audit = (dict(skipped=sum(r['nvr_skipped'] for r in rows)) if copy_test else
                     dict(native_indexed=sum(sum(r[k] for k in streams) for r in rows)))
            pooled.append(dict(scene=scene,enabled=mode,**metrics(a),
                               gpu_pct=mean(r['gpu_pct'] for r in rows),**audit))
        paired.append(dict(scene=scene,delta_ms=mean(pairs),best=min(pairs),worst=max(pairs),
                           improved_pairs=sum(p<0 for p in pairs),total_pairs=len(pairs)))
    write(out/'runs.csv',results)
    write(out/'summary.csv',pooled)
    write(out/'pairs.csv',paired)
    for row in pooled:
        print(row['scene'],row['enabled'],round(row['fps'],3),round(row['mean_ms'],4),
              row['skipped' if copy_test else 'native_indexed'])
    for row in paired:
        print(row)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('out',type=Path)
    p.add_argument('--folder',type=Path)
    p.add_argument('--pid',type=int)
    p.add_argument('--copy-test',action='store_true')
    args=p.parse_args()
    args.out.mkdir(exist_ok=True,parents=True)
    if args.folder:
        trim(args.folder,args.pid,args.out,args.copy_test)
    summarize(args.out)
