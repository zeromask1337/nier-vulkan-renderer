"""Report within-session, same-camera ABBAAB comparisons. Never mix presets or routes."""
from pathlib import Path
import gzip,sys,statistics,csv
def read(p):
    stream=p.open() if p.exists() else gzip.open(str(p)+".gz","rt")
    with stream as f:return list(csv.DictReader(f))
def profile(root):
    data=read(root/'summary.csv')
    camera=read(root/'camera.csv')
    frame=read(root/'frames.csv')
    base=data[0]['mode'];other=data[1]['mode']
    assert base!=other and len(data)%2==0
    assert len(camera)>10
    epochs=[]
    for win in data:
        assert int(win['polls'])==0 and int(win['throttle'])==0 and not int(win['pipelines']),win
        times=[float(x['dt_ms']) for x in frame if int(win['start'])<int(x['mono_ns'])-1e6*float(x['dt_ms']) and int(x['mono_ns'])<=int(win['stop'])]
        assert len(times)==int(win['frames'])
        epochs.append((win['mode'],times))
    print(root.name,"order",','.join(k for k,t in epochs),"camera XZ range",*[round(max(v)-min(v),3) for v in ([float(x[k]) for x in camera] for k in ('x','z'))])
    groups=[]
    for mode in [base,other]:
        vals=sorted(t for m,times in epochs if m==mode for t in times)
        percentile=lambda p:vals[int(p*len(vals))]
        print(mode,len(vals),'fps mean frame time p50 p99 latePct',*[round(v,5) for v in (1000/statistics.mean(vals),statistics.mean(vals),statistics.median(vals),percentile(.99),100*sum(v>1000/120 for v in vals)/len(vals))])
        groups.append(statistics.mean(vals))
    deltas=[]
    for a,b in zip(epochs[::2],epochs[1::2]):
        assert set((a[0],b[0]))=={base,other}
        deltas.append((1 if a[0]==base else -1)*(statistics.mean(b[1])-statistics.mean(a[1])))
    print("B-A ms",round(groups[-1]-groups[0],5),'pairs',*[round(v,5) for v in deltas])
if __name__=="__main__":
    for d in sys.argv[1:]:profile(Path(d))
