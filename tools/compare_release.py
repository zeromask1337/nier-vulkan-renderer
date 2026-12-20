#!/usr/bin/env python3
"""Generate the self-contained NVR 2.1 chart from recorded presentation intervals."""
import argparse
import json
from pathlib import Path

from blocks import pool, blocks
from paired import rows
from pacing import trial, check, ROOT, BUDGET, metrics
from segments import analyze


def collect(prefix):
    group = []
    for path in sorted(ROOT.glob(prefix)):
        if not (path/"summary.csv").is_file(): continue
        for m,ms in trial(path, ROOT/"v197Steer_01", 4 if (path/"native.txt").exists() else 12):
            group.append((m,ms))
    check(group,"Missing comparison "+prefix)
    return group


def comparison(title, entries, note, moving=True, pair=False):
    """Compare matched and unfiltered groups using complete trial windows."""
    result = dict(title=title, note=note, moving=moving, pair=pair, sets=[])
    for filtered in (True,False) if moving else (False,):
        accepted = None
        if pair:
            groups = list(zip(*(e for label,e in entries)))
            check(len(entries)==2 and len(groups)==len(entries[0][1])==len(entries[1][1]), "Missing pair")
            accepted={m["run"] for pair_windows in groups
                      if (not filtered or all(m.get("match") for m,ms in pair_windows))
                      for m,ms in pair_windows}
        item=[]
        for label,group in entries:
            use=[(m,ms) for m,ms in group if
                 (m["run"] in accepted if accepted is not None else (not filtered or m.get("match")))]
            if not use: continue
            s=pool(use)
            row={k:round(s[k],5) for k in ("runs","fps","mean_ms","p99_ms","late","late_pct",
                                            "worst","avg_long","streak","frames","avg_excess")}
            row.update(label=label,total=len(group))
            if moving:
                paths=[ROOT/m["run"] for m,ms in use]
                seconds=list(analyze(paths,ROOT/"v197Steer_01",False,False))
                row["seconds"]=[[r[k] for k in ("mean_ms","p99_ms","late_pct","worst")] for r in seconds]
                check(len(seconds)==25 and sum(r["frames"] for r in seconds)==s["frames"], "Interval grouping")
            item.append(row)
        check(item,"No usable trials")
        result["sets"].append(item)
    return result


def make(draft):
    out=[]
    if not draft:
        all_walks=blocks(ROOT,"v203Move",["0","32456","97992"],four=True)
        active=(ROOT.parent/"runtime"/"candidate.txt").read_text().strip()
        check(active in ("32456","97992"),"Unknown candidate")
        walks=[w for w in all_walks if w[0]["mode"] in ("0",active)]
        data=[(n,[x for x in walks if x[0]["mode"]==k]) for k,n in
              [("0","Prior path"),(active,"Candidate")]]
        out.append(comparison("Paired walks",data,
            "Same process, paired 25 s walks. The detailed trace was off. The candidate includes compact fog and immutable buffer reuse. Matching keeps both walks in a pair or drops both. The first baseline walk created nine pipelines.",
            pair=True))
        out.append(comparison("Batching",[(label,[w for w in all_walks if w[0]["mode"]==key])
            for key,label in (("32456","Standard"),("97992","40 chunks"))],
            "Only the weak submission threshold changed. Both treatments used the same depth, lighting, fog and CPU changes. Each treatment came first in two of four blocks.",pair=True))
        release=collect("v204Move_*")
        check(len(release)>=3 and release[0][0]["run"]=="v204Move_00","Missing release walks")
        out.append(comparison("Player build", [("First visit",release[:1]),("Repeats",release[1:])],
            "Fresh launch with the player binaries. The first timed traversal and two repeats caught on the riverbank. We narrowed the starting position for the last three attempts and kept the original scoring rules. Disk and shader caches stayed warm."))
    early=collect("v199Move_*")
    data=[(n,[x for x in early if x[0]["mode"]==k]) for k,n in
          [("0","Prior path"),("3656","Full fog"),("7752","Compact fog")]]
    out.append(comparison("Fog choices", data,
        "All six treatment orders. Full fog adds the streaming, mesh and lighting changes plus full-grid fog filtering. Compact fog also shades the fog volume and its filters at half width and half height. Both exclude later depth, cache and submission changes."))
    return out


def chart_data(draft=False):
    return json.dumps(make(draft),ensure_ascii=False,separators=(",",":"),allow_nan=False).replace("<","\\u003c")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output",type=Path)
    parser.add_argument("--draft",action="store_true",help="Only the first completed experiment")
    args=parser.parse_args()
    args.output.write_text(PAGE.replace("##DATA##",chart_data(args.draft)),encoding="utf-8")


PAGE=r'''<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>NieR Vulkan 2.1 • Frame pacing</title>
<style>
:root{color-scheme:light dark;--ink:var(--foreground,CanvasText);--line:var(--border, color-mix(in srgb,currentColor 18%,transparent));--dim:color-mix(in srgb,var(--ink) 75%,transparent);--c0:var(--chart-3,light-dark(#936102,#ecb75e));--c1:var(--chart-1,light-dark(#106b70,#58cfbe));--c2:var(--chart-2,light-dark(#5650bd,#aa9fff));--round:var(--radius,8px)}
body{margin:0 auto;max-width:860px;color:var(--ink);font:14px/1.45 var(--font-sans,system-ui,sans-serif);font-variant-numeric:tabular-nums}
*{box-sizing:border-box}
header,.flex,.strip,.legend{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
p{margin:7px 0;color:var(--dim);font-size:12px}
h2{font-size:14px;margin:0;font-weight:650}
button,select{font:inherit;color:inherit;border:1px solid var(--line);border-radius:var(--round);padding:5px 10px;background:transparent;cursor:pointer}
button:focus-visible,select:focus-visible,input:focus-visible{outline:2px solid var(--ring,var(--c1));outline-offset:2px}
button[aria-pressed=true]{background:var(--secondary,color-mix(in srgb,currentColor 9%,transparent));font-weight:650;border-color:currentColor}
label{display:flex;align-items:center;gap:4px;font-size:12px}
input{accent-color:var(--c1)}
header{margin-bottom:10px}
nav{display:flex;gap:5px;flex-wrap:wrap}
.strip{font-size:12px;line-height:1.55;border-bottom:1px solid var(--line);padding-bottom:8px}
.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:18px;margin:15px 0 7px}
.scale{font-size:11px;display:flex;justify-content:space-between;color:var(--dim)}
.bar{position:relative;margin:8px 0 12px}
.track{height:10px;position:relative;border-radius:3px;background:color-mix(in srgb,currentColor 8%,transparent);margin:4px 0}
.fill{position:absolute;inset:0 auto 0 0;background:var(--c);border-radius:3px}
.mark{position:absolute;inset:-3px auto -3px 0;border-left:2px solid var(--ink)}
.bar .flex{font-size:12px;gap:3px}
.chart{margin-top:13px;border-top:1px solid var(--line);padding-top:13px}
#plot{width:100%;height:166px;display:block;touch-action:pan-y}
.legend{justify-content:flex-start;font-size:12px;gap:14px;margin:6px 0 0}
.dot{display:inline-block;width:10px;height:10px;margin-right:5px;border-radius:3px;background:var(--c)}
#seek{display:flex;align-items:center;gap:6px;color:var(--dim);font-size:12px}
input[type=range]{flex:1;min-width:50px}
output{display:block;font-size:12px;text-align:center;min-height:20px}
.table{overflow-x:auto;margin-top:8px}
table{width:100%;border-spacing:0;font-size:12px;white-space:nowrap}
th,td{text-align:right;font-weight:400;border-bottom:1px solid var(--line);padding:7px 3px}
th:first-child,td:first-child{text-align:left;padding-left:0}
thead th{font-weight:600}
@media(max-width:500px){body{font-size:13px}.grid{gap:10px}.bar .flex{font-size:11px}.table{margin-top:5px}button{padding:5px 7px}.scale{font-size:10px}#plot{height:148px}}
</style></head>
<body>
<header><nav id="nav" aria-label="Experiment"></nav><label><input id="all" type="checkbox">Include route mismatches</label></header>
<div class="strip"><strong>City Ruins · Southern overlook</strong><span>GTX 980 Ti · FSR Balanced · 1440p output</span></div>
<div class="grid"><section><h2>Average FPS</h2><div id="fps"></div></section><section><h2>99th percentile · ms</h2><div id="p99"></div></section></div>
<p>Ticks mark 120 FPS and 8.33 ms. Shorter frame times are better.</p>
<div class="chart">
<div class="flex"><h2>During the 25-second walk</h2><select id="metric" aria-label="Timeline metric"><option value="1">99th percentile · ms</option><option value="0">Mean · ms</option><option value="2">Over budget · %</option><option value="3">Worst · ms</option></select></div>
<div id="legend" class="legend"></div>
<svg id="plot" role="img" aria-label="Per-second intervals for the selected walks"></svg>
<div id="seek"><span>0 s</span><input id="time" type="range" min="0" max="24" value="24" aria-label="Inspect second"><span>25 s</span></div>
<output id="readout" for="time metric"></output>
</div>
<div class="table"><table><thead><tr><th>Path</th><th>Walks</th><th>Over 8.33 ms</th><th>Worst</th><th>Longest run¹</th></tr></thead><tbody id="metrics"></tbody></table></div>
<p id="note"></p>
<p>¹ Consecutive late intervals in one walk. Timings are pooled between Vulkan presentation calls. No frame generation. The game used High with MSAA, CAS and V-Sync off. The scene was rendered at 1504×848.</p>
<script>
"use strict";
const data=##DATA##;
const get=id=>document.getElementById(id);
let selection=0,group=[],bounds=null;
let buttons=data.map((s,i)=>{
 const b=document.createElement("button");b.type="button";b.textContent=s.title;
 b.onclick=()=>{selection=i;draw()};get("nav").appendChild(b);return b;
});
function color(i){return "var(--c"+i+")"}
function chip(i){return '<i class="dot" style="--c:'+color(i)+'"></i>'}
function bars(key,id,goal,scale,dp){
 const top=Math.max(scale,Math.ceil(Math.max(...group.map(d=>d[key]))*1.03));
 const rows=group.map((d,i)=>'<div class="bar" style="--c:'+color(i)+'"><div class="flex"><span>'+d.label+
 '</span><strong>'+d[key].toFixed(dp)+'</strong></div><div class="track"><span class="fill" style="width:'+
 (100*d[key]/top)+'%"></span><span class="mark" style="left:'+(100*goal/top)+'%"></span></div></div>');
 get(id).innerHTML=rows.join("")+'<div class="scale"><span>0</span><span>Target '+goal.toFixed(dp)+'</span><span>'+top+'</span></div>';
}
function plot(){
 const svg=get("plot"),w=svg.clientWidth,h=svg.clientHeight;
 const key=Number(get("metric").value),at=Number(get("time").value),pct=key===2;
 const values=group.flatMap(r=>r.seconds.map(d=>d[key]));
 const base=pct?0:Math.min(7,Math.floor(Math.min(...values)));
 const high=Math.max(pct?5:9,Math.ceil(Math.max(...values)*1.03));
 const max=high-base;
 const x=i=>36+(w-49)*i/25,y=v=>8+(high-v)*(h-23)/max;
 bounds=[x(0),x(25)];
 let s='<g font-size="10.5" fill="currentColor">';
 const line=(u,a,v,b,style)=>'<line x1="'+u+'" x2="'+v+'" y1="'+a+'" y2="'+b+'" '+style+'/>';
 for(let k=0;k<4;k++){
   const v=base+max*k/3;
   s+=line(x(0),y(v),x(25),y(v),'stroke="currentColor" opacity=".14"');
   s+='<text x="30" text-anchor="end" y="'+(y(v)+4)+'">'+v.toFixed(max>15?0:1)+'</text>';
 }
 if(!pct) s+=line(x(0),y(1000/120),x(25),y(1000/120),'stroke="currentColor" stroke-dasharray="4 4" opacity=".75"');
 s+='<rect x="'+x(at)+'" width="'+(x(1)-x(0))+'" y="6" height="'+(h-19)+'" fill="currentColor" opacity=".08"/>';
 for(const [i,d] of group.entries()){
    const points=d.seconds.map((r,j)=>x(j+.5)+','+y(r[key])).join(' ');
    s+='<polyline stroke="'+color(i)+'" fill="none" stroke-width="2.25" points="'+points+'" stroke-linejoin="round"/>';
    s+='<circle fill="'+color(i)+'" cx="'+x(at+.5)+'" cy="'+y(d.seconds[at][key])+'" r="3.3"/>';
 }
 svg.innerHTML=s+'</g>';
 get("readout").textContent=at+"–"+(at+1)+" s · "+group.map(r=>r.label+" "+r.seconds[at][key].toFixed(2)+(pct?"%":" ms")).join(" · ");
}
function draw(){
 const page=data[selection],index=get("all").checked?1:0;
 group=page.sets[index]||page.sets[0];
 buttons.forEach((b,i)=>b.setAttribute("aria-pressed",i===selection));
 bars("fps","fps",120,155,1);bars("p99_ms","p99",1000/120,11,2);
 get("metrics").innerHTML=group.map((r,i)=>"<tr><th>"+chip(i)+r.label+"</th><td>"+r.runs+"/"+r.total+
 "</td><td>"+r.late_pct.toFixed(2)+"%</td><td>"+r.worst.toFixed(2)+" ms</td><td>"+r.streak+"</td></tr>").join("");
 get("legend").innerHTML=group.map((r,i)=>"<span>"+chip(i)+r.label+"</span>").join("");
 let missing=page.sets[1]&&page.sets[1].length!==group.length;
 get("note").textContent=page.note+(missing?" A group has no matching walks. Include mismatches to inspect it.":"");
 plot();
}
get("all").onchange=draw;
get("metric").onchange=plot;
get("time").oninput=plot;
get("plot").onpointermove=e=>{
 if(!bounds||e.pointerType==="touch")return;
 const [left,right]=bounds;
 const idx=Math.floor((e.clientX-get("plot").getBoundingClientRect().left-left)*25/(right-left));
 get("time").value=Math.min(24,Math.max(0,idx));
 plot();
};
new ResizeObserver(plot).observe(get("plot"));draw();
</script></body></html>'''
if __name__=="__main__":
    main()
