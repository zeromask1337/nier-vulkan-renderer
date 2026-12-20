#!/usr/bin/env python3
"""Generate the portable comparison chart using only the verified trial table."""
from pathlib import Path
import argparse
import csv
import json

REPORT = Path(__file__).resolve().parents[1]
LABELS = {
    "S": "Standard 8× MSAA", "N": "Optimized 8×", "A": "Native, AA off",
    "Q": "FSR Quality", "B": "FSR Balanced", "P": "FSR Performance",
}


def dataset():
    with (REPORT / "results/summary.csv").open(newline="") as stream:
        table = {r["run"]: r for r in csv.DictReader(stream)}
    scenes = {}
    for location in ("route", "center", "lane"):
        scenes[location] = []
        for key, name in LABELS.items():
            version = "v192" if key in "QBP" else "v191"
            r = table[version+key+location]
            scenes[location].append([key, name, float(r["fps"]), float(r["p99_ms"]),
                                     float(r["percent_within_budget"]), int(r["frames"])])
    for location, before, after in (("southern", "v188move", "v193Bmove"),
                                    ("overlook", "v188south", "v193Bsouth")):
        scenes[location] = []
        for key, name, tag in (("R", "Balanced · prior", before), ("B", "Balanced · new", after)):
            r = table[tag]
            scenes[location].append([key, name, float(r["fps"]), float(r["p99_ms"]),
                                     float(r["percent_within_budget"]), int(r["frames"])])
    return scenes


PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>NieR Vulkan Renderer 2 · 1440p</title>
<style>
*{box-sizing:border-box}
body{margin:0;color:var(--foreground,#282b31);font:14px/1.45 var(--font-sans,system-ui,sans-serif)}
main{margin:0 auto;max-width:860px}
header{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:8px;margin-bottom:12px}
h1{font-size:16px;line-height:1.32;margin:0;font-weight:650;letter-spacing:-.02em}
.small{color:var(--muted-foreground,#666b72);font-size:12px}
select{max-width:100%;font:inherit;font-size:13px;font-weight:500;line-height:1.3;border-radius:var(--radius,7px);border:1px solid var(--border,#c5c6ca);padding:6px;color:var(--foreground,#303037);background:var(--card,#fff)}
button{font:inherit;font-size:12px;line-height:1.2;background:transparent;color:inherit;padding:7px 10px;border:1px solid var(--border,#d6d6d8);border-radius:var(--radius,7px);cursor:pointer}
button[aria-pressed=true]{background:var(--secondary,#eeeff2);font-weight:650;border-color:var(--ring,#878b92)}
nav{display:flex;flex-wrap:wrap;gap:5px;margin-bottom:12px}
button:focus-visible,select:focus-visible{outline:2px solid var(--ring,#337ad6);outline-offset:2px}
.metric{display:grid;grid-template-columns:139px minmax(40px,1fr) 66px;column-gap:9px;align-items:center;font-size:13px;font-variant-numeric:tabular-nums}
.axis{grid-column:2;position:relative;height:22px;color:var(--muted-foreground,#666b72);font-size:11px}
.axis span{position:absolute;white-space:nowrap;top:0}
.start{left:0}.target{left:var(--mark);transform:translateX(-50%);color:var(--foreground,#282b31);font-weight:550}
.end{right:0}
.name,.number,.bar{height:36px;display:flex;align-items:center}
.name{white-space:nowrap}
.number{white-space:nowrap;justify-content:flex-end;font-weight:600}
.bar{position:relative}
.bar::before{content:"";height:16px;border-radius:4px;width:100%;background:var(--secondary,#eff0f2)}
.bar i{position:absolute;left:0;height:16px;width:var(--fill);background:var(--chart-4,#707b91);border-radius:4px}
.bar.up i{background:var(--chart-2,#00816d)}
.bar::after{content:"";position:absolute;top:0;bottom:0;left:var(--mark);border-left:1.5px dashed var(--foreground,#26282d);opacity:.83}
.metric.noMark .bar::after,.metric.noMark .target{display:none}
.notes{margin-top:12px;padding-top:10px;border-top:1px solid var(--border,#ddd)}
.notes p{margin:0 0 4px}
@media(max-width:470px){.metric{grid-template-columns:116px minmax(34px,1fr) 62px;font-size:12px;column-gap:6px}.axis{font-size:10px}button{padding:7px}h1{font-size:15px}}
@media(max-width:320px){.metric{grid-template-columns:99px minmax(34px,1fr) 56px;font-size:11px;gap:0 4px}.axis .end{display:none}.name{white-space:normal}}
</style></head>
<body><main>
<header><div><h1>1440p output on the GTX 980 Ti</h1>
<div class="small">High settings · Uncapped · No frame generation</div></div>
<select id="scene" aria-label="Test location"><option value="route">Moving route</option><option value="center">Access point</option><option value="lane">Grassy lane</option><option value="southern">Southern route</option><option value="overlook">Southern overlook</option></select></header>
<nav aria-label="Frame statistics">
<button type="button" aria-pressed="true" data-column="2">Average FPS</button>
<button type="button" aria-pressed="false" data-column="3">p99 time</button>
<button type="button" aria-pressed="false" data-column="4">Within 8.33 ms</button>
</nav>
<div class="metric" id="chart" role="group" aria-label="Benchmark results"></div>
<div class="notes small" aria-live="polite">
<p id="sample"></p>
<p id="method"></p>
</div></main>
<script>
const data=DATASET;
const chart=document.getElementById("chart");
const scene=document.getElementById("scene");
let column=2;
function cell(cls,label=""){
  const el=document.createElement("div");
  el.className=cls;
  el.textContent=label;
  chart.appendChild(el);
  return el;
}
function draw(){
  const rows=data[scene.value];
  const [cap,target,unit,precision,description]={
    2:[180,120,"",1,"Higher is better. The line marks 120 FPS."],
    3:[13,1000/120," ms",2,"Lower is better. The line marks 8.33 ms."],
    4:[100,null,"%",2,"Higher is better. Each frame has 8.33 ms at 120 FPS."]
  }[column];
  chart.replaceChildren();
  chart.classList.toggle("noMark",target===null);
  chart.style.setProperty("--mark",(100*target/cap)+"%");
  const axis=cell("axis");
  for(const [cls,t] of [["start","0"],["target",column===3?"8.33":"120"],["end",String(cap)+(column===4?"%":"")]]){
    const s=document.createElement("span");s.className=cls;s.textContent=t;axis.appendChild(s);
  }
  cell("small");
  for(const r of rows){
    cell("name",r[1]);
    const v=r[column];
    const b=cell("bar"+("QBP".includes(r[0])?" up":""));
    b.style.setProperty("--fill",(v*100/cap)+"%");
    b.appendChild(document.createElement("i"));
    b.setAttribute("aria-hidden","true");
    cell("number",v.toFixed(precision)+unit);
  }
  const total=rows.reduce((n,r)=>n+r[5],0).toLocaleString("en-US");
  document.getElementById("sample").textContent=description+" "+total+" frames across "+rows.length+" runs.";
  document.getElementById("method").textContent=rows.length===2
    ? "Diagnostic runs with FSR Balanced at 1504×848 input. The new history filter uses a lookup table. Camera positions and moving paths differ slightly."
    : "All six modes use the Vulkan mod. Optimized 8× keeps depth coverage and reduces color samples. FSR uses a lower scene resolution and a 1440p HUD.";
}
for(const btn of document.querySelectorAll("button"))btn.addEventListener("click",()=>{
  column=Number(btn.dataset.column);
  for(const b of document.querySelectorAll("button"))b.setAttribute("aria-pressed",String(btn===b));
  draw();
});
scene.addEventListener("change",draw);
draw();
</script></body></html>"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    args = parser.parse_args()
    args.file.write_text(PAGE.replace("DATASET", json.dumps(dataset())), encoding="utf-8")
