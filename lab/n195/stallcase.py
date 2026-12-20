from stalls import *
import contextlib,io
import sys
p=Path(sys.argv[1])
with contextlib.redirect_stdout(io.StringIO()):
    z=trace(p);out=report(z)
k=int(sys.argv[2]) if len(sys.argv)>2 else max(out,key=lambda r:r["dt"])["frame"]
base=z["present"][k-1][0]
def rel(t):return (t-base)/1e6
print("around",k,rel(z["present"][k][0]),"ms")
for e in out:
    if k-1<=e["frame"]<=k+1:print(*[str(x)+"="+str(round(e[x],3))for x in ["frame","dt","game","dry","gpuDelta","lead","idle","busy"]])
rows=[]
for kind,lst in z["events"].items():
  name=names[kind]
  if name=="Dispatch":continue
  for a,b,tid,q,arg in lst:
    if -7<rel(a)<rel(z["present"][k][0])+3 and (b-a>850000 or name in ("Game","Child","Present","Shadow","Capture","StageWait")):
      rows.append([a,name,round(rel(a),2),round(rel(b),2),tid,arg])
print("event start end TID parameter")
for r in sorted(rows)[:50]:print(*r[1:])
