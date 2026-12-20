from pathlib import Path
import os,sys,time,struct,csv,re
from control import arm, read, mark, switch, names, lab, file
from bench import measure,save
pid,base,*order=sys.argv[1:]
assert re.fullmatch(r'v[a-zA-Z0-9_]+',base)
for i,mask in enumerate(order):
    label=base+f'_{i:02d}'
    assert not read()[0]
    mark(2,0);mark(3,0)
    switch(int(mask))
    time.sleep(.65)
    arm(True)
    try:
        r,=measure(pid,label,str(mask),2.7,["trial"],.35,None)
    finally:
        arm(False)
    time.sleep(.04)
    on,bits,n,lost,cap,sig=read()
    assert bits==int(mask) and sig==0x195acceb and not on and n and n<cap and not lost
    with file.open("rb")as f:
        f.seek(64)
        data=f.read(32*n)
    events=[(t,b,names[k],v)for t,b,tid,k,v in struct.iter_unpack("<QQIIQ",data)if k]
    assert len(events)==n
    games=[t for t,b,k,v in events if k=="Game"]
    start,stop=games[12],games[-13]
    totals=dict(games=0,explicit=0,sync=0,strong=0,weak=0,submissions=0,seed=0,chunk=0)
    keys={"Game":"games","Submit":"submissions","Seed":"seed","Dispatch":"chunk"}
    for t,b,k,v in events:
        if start<=t<stop:
            if k=="Flush":totals[("explicit","sync","strong","weak")[v]]+=1
            if k in keys:totals[keys[k]]+=1
    assert totals["games"]==len(games)-25
    save(Path("test")/label/"weak.csv",[dict(mask=bits,**totals)])
    count=totals.pop("games")
    print(label,bits,*(f"{k}={v/count:.2f}" for k,v in totals.items()),flush=True)
