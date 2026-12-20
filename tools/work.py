#!/usr/bin/env python3
"""Join RenderDoc counters to the shader stages of each Vulkan PSO."""
import csv, sys, struct
from collections import defaultdict, Counter
from pathlib import Path
DEFAULTS=dict(ib=0,offset=0,size=0,bytes=0,vb=0,voff=0,stride=0,pso=0,cs_pso=0)
def model(b):
 i=5
 while i<len(b):
  n=b[i]>>16
  if b[i]&65535==15:return {0:'vert',4:'frag',5:'comp'}.get(b[i+1],'other')
  if not n:break
  i+=n
 return 'unknown'
def parse(directory):
 def load(name):
  with (directory/(name+'.csv')).open() as f:
   for row in csv.DictReader(f):
    for k,v in row.items():
     try:row[k]=float(v) if k=='time_us' else int(v)
     except ValueError:pass
    yield row
 shaders={}
 for s in load("stages"):
  i=s['shader']
  b=(directory/'private'/f'{i}.spv').read_bytes()
  shaders[i]=(model(memoryview(b).cast('I')),s['sha256'])
 parents=defaultdict(set)
 with open(directory/'resources.csv') as f:
  for row in csv.reader(f):
   r,k,d,*p=map(int,row)
   if k==12:parents[r].update(p)
   if k==10:
    for x in p:parents[x].add(r)
 def pso(i):
  q=[i]
  seen=set()
  answer=dict(vert='',frag='',comp='')
  while q:
   t=q.pop()
   if t in seen:continue
   seen.add(t)
   if t in shaders:
    m,h=shaders[t]
    if m in answer:answer[m]=h
   else:q.extend(parents[t])
  return answer
 counters={r['event']:r for r in load("counters")}
 states=defaultdict(lambda:DEFAULTS.copy())
 draws=[]
 for r in sorted(load("commands"),key=lambda r:r['event']):
  cmd=r['cmd']
  e=r['event']
  s=states[r['arg1']]
  if cmd.startswith('vkCmdBindPipeline'):
   s['pso' if not r['arg2'] else 'cs_pso']=r['arg3']
  if cmd.startswith('vkCmdBindIndexBuffer'):
   s.update(ib=r['arg2'],offset=r['arg3'],size=r['arg4'],bytes=(2 if r['arg5']==0 else 4))
  if cmd.startswith('vkCmdBindVertexBuffers') and not r['arg2']:
   s.update(vb=r['arg4'],voff=r['arg5'],stride=r['arg7'])
  if not cmd.startswith(('vkCmdDraw','vkCmdDispatch')) or e not in counters:continue
  t=counters[e].copy()
  t.update(s)
  t.update(pso(s['pso' if t['kind']=='draw' else 'cs_pso']))
  draws.append(t)
 return draws,shaders
def totals(draws):
 def field(k):return sum(r[k] or 0 for r in draws)
 return (len(draws),sum(r['samples']==0 for r in draws),field('vs'),field('ps'),field('samples'),round(field('time_us')))
def main(directory):
 rows,sh=parse(directory)
 with open(directory/'work.csv','w') as f:
  w=csv.DictWriter(f,fieldnames=rows[0].keys());w.writeheader();w.writerows(rows)
 names={h:i for i,(k,h) in sh.items()}
 groups=defaultdict(list)
 for r in rows:
  groups[r['target'],r['depth'],names.get(r['vert'],0),names.get(r['frag'] or r['comp'],0)].append(r)
 print('target,depth,vs,fs_or_cs,n,empty,vertices,fragments,samples,replay_us')
 for key,g in sorted(groups.items(),key=lambda z:-totals(z[1])[-1]):
  print(*key,*totals(g),sep=',')
if __name__=='__main__':main(Path(sys.argv[1]))
