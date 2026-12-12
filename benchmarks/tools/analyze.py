"""Generate offline reports from explicit captures. Never uploads profile data."""
import argparse
import hashlib
from html import escape
import json
from pathlib import Path
import re
import statistics
import sys

from profiles import data, json_file, parse


def inventory(root, world=None, advisory=False):
    supplied_root = root.absolute()
    root = supplied_root.resolve(strict=True)
    active = set()
    if world:
        requested = world.absolute()
        anchor = supplied_root if requested.is_relative_to(supplied_root) else root
        if not requested.is_relative_to(anchor):
            raise ValueError("World must be inside the server root")
        expected = root / requested.relative_to(anchor)
        actual = expected.resolve(strict=True)
        if actual != expected:
            raise ValueError("World must be inside the server root without links")
        for name in ("world_behavior_packs.json", "world_resource_packs.json"):
            source = actual / name
            if source.is_file() and source.resolve() == source.absolute():
                records = json_file(source)
                if isinstance(records, list):
                    active.update((str(row.get("pack_id", "")).lower(), tuple(row.get("version") or []))
                                  for row in records if isinstance(row, dict) and isinstance(row.get("version"), list)
                                  and all(type(item) is int for item in row["version"]))
    packs = []
    for directory in ("behavior_packs", "development_behavior_packs", "resource_packs",
                      "development_resource_packs"):
        folder = root / directory
        if not folder.is_dir() or folder.resolve() != folder:
            continue
        for count, path in enumerate(folder.iterdir(), 1):
            if count > 4096:
                raise ValueError("Inventory directory exceeds limit")
            manifest = path / "manifest.json"
            if not manifest.is_file() or manifest.resolve() != manifest.absolute():
                continue
            try:
                doc = json_file(manifest)
                if not isinstance(doc, dict) or not isinstance(doc.get("header"), dict):
                    continue
                header = doc["header"]
                uuid = str(header.get("uuid", "")).lower()[:64]
                version = header.get("version")
                modules = doc.get("modules", [])
                dependencies = doc.get("dependencies", [])
                if not isinstance(modules, list) or not isinstance(dependencies, list):
                    continue
                scripts = [{k: str(module.get(k, ""))[:256] for k in ("uuid", "entry", "language")}
                           for module in modules[:128] if isinstance(module, dict) and module.get("type") == "script"]
                install = {"type": "behavior" if "behavior" in directory else "resource",
                           "folder": path.name[:128], "name": str(header.get("name", ""))[:256], "uuid": uuid,
                           "version": version, "active": ((uuid, tuple(version)) in active
                                      if world and isinstance(version, list)
                                      and all(type(item) is int for item in version) else None),
                           "scripts": scripts, "dependencies": [
                               {key: str(dep[key])[:128] for key in ("module_name", "uuid", "version") if key in dep}
                               for dep in dependencies[:128] if isinstance(dep, dict)]}
                if advisory:
                    install["static_advice"] = static_advice(path, scripts)
                packs.append(install)
            except (OSError, ValueError, TypeError):
                packs.append({"folder": path.name[:128], "status": "unreadable manifest"})
    return packs


def static_advice(folder, scripts):
    """Conservative lexical hints limited to explicit entry points."""
    hints = []
    for script in scripts:
        candidate = folder / script["entry"]
        if not candidate.resolve().is_relative_to(folder) or candidate.resolve() != candidate.absolute():
            continue
        try:
            with candidate.open("rb") as stream:
                content = stream.read(256 * 1024 + 1)
            if len(content) > 256 * 1024:
                continue
        except OSError:
            continue
        reader = content.decode("utf-8", errors="replace")
        reader = re.sub(r'''//[^\n]*|/\*[\s\S]*?\*/|"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*' ''',
                        "", reader, flags=re.VERBOSE)
        for name in ("getEntities", "getDimension", "getComponent", "getBlock", "runCommand", "runInterval",
                     "runTimeout", "runJob"):
            count = len(re.findall(r"\.\s*" + name + r"\s*\(", reader))
            if count:
                hints.append({"operation": name, "lexical_sites": count, "confidence": "advisory only"})
    return hints


def attribution(profiles, packs):
    result = {}
    for profile in profiles:
        if profile["kind"] != "script":
            continue
        for thread in profile["threads"]:
            for frame in thread["hotspots"]:
                folder = frame["pack_folder"]
                matches = [pack for pack in packs if folder and pack.get("folder") == folder
                           and pack.get("type") == "behavior" and pack.get("scripts")
                           and pack.get("active") is not False]
                certainty = "probable" if len(matches) == 1 else "ambiguous" if matches else "unknown"
                # File-path matches alone do not confirm actual module identity.
                owner = matches[0]["uuid"] if len(matches) == 1 else None
                key = (certainty, owner)
                entry = result.setdefault(key, {"confidence": certainty, "pack_uuid": owner,
                                         "delta_us": 0, "samples": 0, "hotspots": []})
                entry["delta_us"] += frame["self"]
                entry["samples"] += frame["samples"] or 0
                if frame["self"] and len(entry["hotspots"]) < 20:
                    entry["hotspots"].append(frame["name"])
    return list(result.values())


def summary(document):
    if isinstance(document.get("summary"), dict):
        return document["summary"]
    keys = ("sampled_mspt_mean", "sampled_tps_mean", "cpu_percent_one_core", "resident_bytes_mean")
    return {key: document.get(key) for key in keys}


def compare(first, second):
    if first.get("measurement") and second.get("measurement") and first["measurement"] != second["measurement"]:
        raise ValueError("Incompatible measurement types")
    if first.get("scenario") and second.get("scenario") and first["scenario"] != second["scenario"]:
        raise ValueError("Benchmark scenarios differ")
    first_profile = first.get("profiling_config")
    second_profile = second.get("profiling_config")
    a, b = summary(first), summary(second)
    deltas = {key: {"before": value, "after": b[key], "difference": b[key] - value,
                    "percent": (b[key] - value) / value * 100 if value else None}
              for key, value in a.items() if type(value) in (float, int) and type(b.get(key)) in (float, int)}
    return {"metrics": deltas, "work_before": first.get("workload"), "work_after": second.get("workload"),
            "profiling_before": first_profile, "profiling_after": second_profile,
            "interpretation": "Report throughput differences over measured time; control semantics and environment."}


def compare_profiles(first, second):
    if (first["kind"], first["unit"]) != (second["kind"], second["unit"]):
        raise ValueError("Incompatible profile kinds or units")
    def shares(profile):
        return {(thread["name"], row["module"], row["name"], row["location"]): row["self_share"]
                for thread in profile["threads"] for row in thread["hotspots"] if row["self_share"] is not None}
    a, b = shares(first), shares(second)
    changes = [{"thread": key[0], "module": key[1], "function": key[2], "location": key[3],
                "before_share": a.get(key), "after_share": b.get(key),
                "difference": b.get(key, 0) - a.get(key, 0)} for key in a.keys() | b.keys()]
    return {"unit": first["unit"], "interval_before": first.get("interval"),
            "interval_after": second.get("interval"),
            "changes": sorted(changes, key=lambda row: -abs(row["difference"]))[:500],
            "interpretation": "Relative share shifts depend on comparable thread selection and workload."}


def table(columns, rows):
    return ("<table><thead><tr>" + "".join(f"<th>{escape(c)}</th>" for c in columns) +
            "</tr></thead><tbody>" + "".join("<tr>" + "".join(f"<td>{escape(str(v))}</td>" for v in row)
                                            + "</tr>" for row in rows) + "</tbody></table>")


def html(report):
    observed = report.get("telemetry") or {}
    samples = observed.get("samples", [])
    charts = []
    for key, heading in (("tps", "Sampled TPS"), ("mspt", "Sampled MSPT"),
                         ("resident_bytes", "Process working set"), ("cpu_pct_one_core", "CPU percent of one core")):
        values = [(i, row.get(key)) for i, row in enumerate(samples) if type(row.get(key)) in (float, int)]
        values = [(i, val) for i, val in values if 0 <= val <= 1e15]
        if not values:
            continue
        maxval = max(value for _, value in values) or 1
        points = " ".join(f"{16 + i * 568 / max(1, len(samples) - 1):.2f},{120 - val * 106 / maxval:.2f}"
                          for i, val in values)
        charts.append(f'<section><h2>{heading}</h2><p>Scale 0–{maxval:.4g} · {len(values)} observations</p>'
                      f'<svg viewBox="0 0 600 130" role="img" aria-label="{heading}">'
                      f'<polyline points="{points}"/></svg></section>')
    charts = "".join(charts)
    visuals = []
    profile_data = []
    for profile in report["profiles"]:
        headings = ("Function", "Module", "Self weight", "Inclusive weight", "Samples", "Confidence")
        for thread in profile["threads"]:
            rows = [(r["name"], r["module"], f'{r["self"]:.2f}', f'{r["inclusive"]:.2f}',
                     r["samples"] if r["samples"] is not None else "Unavailable", r["confidence"])
                    for r in thread["hotspots"][:30]]
            visuals.append(f'<section><h2>{escape(profile["kind"])} · {escape(thread["name"])}</h2>'
                           f'<p>Weight unit {escape(profile["unit"])}</p>{table(headings, rows)}</section>')
            profile_data.append({"label": f'{profile["kind"]} · {thread["name"]} · {profile["unit"]}',
                                 "nodes": thread["nodes"]})
    payload = json.dumps(profile_data, ensure_ascii=True, allow_nan=False).replace("<", "\\u003c")
    packs = table(("Pack", "Type", "Active"), [(p.get("name") or p["folder"], p.get("type", ""),
                                               p.get("active")) for p in report["packs"]])
    add_ons = table(("Confidence", "Pack UUID", "Self delta µs", "Samples"),
                    [(r["confidence"], r["pack_uuid"] or "Unavailable", r["delta_us"], r["samples"])
                     for r in report["attribution"]])
    incident = observed.get("incidents", [])
    times = table(("Timestamp UTC ms", "Trigger", "Observation"),
                  [(r.get("timestamp_ms"), r.get("trigger"), r.get("mspt")) for r in incident])
    entity_samples = observed.get("entity_observations", [])
    entity_rows = table(("Uptime s", "Loaded actors", "Processed", "Peak per cell", "Single scan µs", "Repeated scans µs"),
        [(row.get("uptime_s"), row.get("loaded_entities"), row.get("processed"), (row.get("density") or {}).get("highest_count"),
          row.get("single_scan_us"), row.get("repeated_scan_us")) for row in entity_samples])
    population = [row.get("loaded_entities") for row in entity_samples]
    entity_chart = ""
    if population and all(type(value) is int and 0 <= value <= 1e9 for value in population):
        scale = max(population) or 1
        points = " ".join(f"{16 + i * 568 / max(1, len(population) - 1):.2f},{120 - value * 106 / scale:.2f}"
                          for i, value in enumerate(population))
        entity_chart = (f'<p>Loaded actors per observation · scale 0–{scale}</p>'
                        '<svg viewBox="0 0 600 130" role="img" aria-label="Loaded actor population">'
                        f'<polyline points="{points}"/></svg>')
    module_status = observed.get("optimization") or {}
    modules = table(("Module", "State", "Scope / reason"),
                    [(row.get("id"), row.get("state"), row.get("reason", row.get("scope")))
                     for row in module_status.get("modules", [])])
    validation = escape(json.dumps(module_status.get("validation"), indent=2))
    compatibility = {key: observed.get(key) for key in ("plugin", "endstone", "bedrock", "api", "architecture")}
    workload = report.get("benchmark") or {}
    throughput_rows = []
    seconds = workload.get("measurement_s")
    for pack, counters in (workload.get("workload") or {}).items():
        calls, results = counters.get("calls"), counters.get("results")
        throughput = calls / seconds if type(calls) is int and type(seconds) in (int, float) and seconds > 0 else None
        result_size = results / calls if type(results) is int and type(calls) is int and calls > 0 else None
        throughput_rows.append((pack, calls, results, throughput, result_size, counters.get("failures")))
    workload_table = table(("Pack", "Completed calls", "Reported results", "Calls/s", "Results/call", "Errors"),
                           throughput_rows)
    return """<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport"
content="width=device-width,initial-scale=1"><title>Endstone Optimizer performance report</title>
<style>
:root{color-scheme:dark;--text:#e5eee9;--muted:#a5b8b0;--accent:#50e3a4;--line:#263a35}
*{box-sizing:border-box} body{margin:0;background:#121817;color:var(--text);font:16px system-ui,sans-serif}
main{max-width:1120px;margin:auto;padding:4vw} h1{font-size:clamp(2rem,5vw,3.5rem);letter-spacing:-.04em}
h2{font-size:1.2rem;color:var(--accent);margin-top:0} p{color:var(--muted)} section{background:#1b2523;
border:1px solid var(--line);border-radius:12px;padding:20px;margin-bottom:16px;overflow:auto} .grid{
display:grid;grid-template-columns:repeat(auto-fit,minmax(min(340px,100%),1fr));gap:16px} table{
border-collapse:collapse;width:100%;font-size:.86rem} td,th{padding:8px;text-align:left;overflow-wrap:anywhere;
border-bottom:1px solid var(--line)} svg{width:100%;display:block;background:#15201e}
polyline{stroke:#61acff;stroke-width:2;fill:none} canvas{display:block;width:100%;height:360px;background:#15201e;
margin-top:12px} input,button,select{font:inherit;color:var(--text);background:#263a35;border:1px solid #4a6b62;
padding:6px;margin:3px} pre{white-space:pre-wrap;overflow-wrap:anywhere}
</style><main><h1>Server performance</h1><p>Endstone Optimizer · Local analysis</p>
<div class="grid">""" + charts + """</div>
<section><h2>Completed ticks</h2><p>Continuous completed-tick durations are unavailable from stock Endstone.</p></section>
<section id="flame" hidden><h2>Flame graph</h2><select id="thread" aria-label="Profile and thread"></select>
<input id="search" aria-label="Search functions" placeholder="Search functions"><button id="reset">Reset zoom</button>
<canvas id="graph" aria-label="Sample-weight flame graph"></canvas><p id="details">Choose a frame to zoom.</p></section>
""" + "".join(visuals) + f"""<section><h2>Add-on inventory</h2>{packs}{add_ons}</section>
<section><h2>Incident timeline</h2>{times}</section>
<section><h2>Entity observations</h2>{entity_chart}{entity_rows}<p>Density is observed occupancy. Spatial coordinates are omitted.</p></section>
<section><h2>Optimization capabilities</h2>{modules}<pre>{validation}</pre></section>
<section><h2>Benchmark workload counters</h2>{workload_table}</section>
<section><h2>Compatibility and benchmark context</h2><pre>{escape(json.dumps(compatibility, indent=2))}</pre>
<pre>{escape(json.dumps({k: workload.get(k) for k in ('scenario','variant','measurement_s','workload','profiling_config')}, indent=2))}</pre>
<p>Profile weights and TPS/MSPT samples represent different observation types. Use comparable workload and profiler settings for measured comparisons.</p></section>
</main><script id="profile-data" type="application/json">{payload}</script>""" + r"""
<script>
const profiles=JSON.parse(document.getElementById('profile-data').textContent);
if(profiles.length){
 const section=document.getElementById('flame'), selector=document.getElementById('thread');
 const canvas=document.getElementById('graph'), search=document.getElementById('search'), details=document.getElementById('details');
 section.hidden=false; let selected=-1, rects=[];
 profiles.forEach((p,i)=>selector.add(new Option(p.label,String(i))));
 function draw(){
  const nodes=profiles[+selector.value].nodes, width=canvas.clientWidth, ctx=canvas.getContext('2d'), q=search.value.toLowerCase();
  canvas.width=width;canvas.height=360;ctx.font='12px system-ui';rects=[];
  const roots=selected>=0?[selected]:nodes.flatMap((node,i)=>node.parent===-1?[i]:[]);
  const total=roots.reduce((sum,i)=>sum+nodes[i].inclusive,0);
  function row(indices,x,y,scale){
   if(y>340)return;
   for(const i of indices){const n=nodes[i], w=n.inclusive*scale;
    if(w>=1){ctx.fillStyle=q&&n.name.toLowerCase().includes(q)?'#ffd166':n.confidence==='unresolved'?'#687e8b':'#398a6c';
     ctx.fillRect(x,y,Math.max(1,w-1),19);rects.push({x,y,w,i});
     if(w>22){ctx.save();ctx.beginPath();ctx.rect(x,y,w-3,19);ctx.clip();ctx.fillStyle='#fff';ctx.fillText(n.name,x+4,y+14);ctx.restore();}
     row(n.children,x,y+21,scale);}
    x+=w;
   }
  }
  if(total>0)row(roots,0,4,width/total);
 }
 function hit(event){return rects.find(r=>event.offsetX>=r.x&&event.offsetX<r.x+r.w&&event.offsetY>=r.y&&event.offsetY<r.y+19);}
 canvas.onmousemove=e=>{const r=hit(e);if(!r)return;const n=profiles[+selector.value].nodes[r.i];
 details.textContent=n.module+' '+n.name+' | inclusive '+n.inclusive.toFixed(2)+' | self '+n.self.toFixed(2)+' | '+n.confidence
  +' | samples '+(n.samples??'unavailable');};
 canvas.onclick=e=>{const r=hit(e);if(r){selected=r.i;draw();}};
 document.getElementById('reset').onclick=selector.onchange=()=>{selected=-1;draw();}; search.oninput=draw;
 window.addEventListener('resize',draw);draw();
}
</script></html>"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, action="append", default=[])
    parser.add_argument("--telemetry", type=Path)
    parser.add_argument("--trial", type=Path)
    parser.add_argument("--server", type=Path)
    parser.add_argument("--world", type=Path)
    parser.add_argument("--static", action="store_true", dest="advisory")
    parser.add_argument("--compare", type=Path, nargs=2)
    parser.add_argument("--compare-profiles", type=Path, nargs=2)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    if len(args.profile) > 8:
        parser.error("At most eight captures per report")
    if args.world and not args.server:
        parser.error("--world requires --server")
    profiles, sources = [], []
    for path in args.profile:
        source = {"name": path.name, "format": path.suffix}
        try:
            source["sha256"] = hashlib.sha256(data(path)).hexdigest()
            profiles.append(parse(path))
            source["status"] = "parsed"
        except (OSError, ValueError, TypeError) as error:
            source.update(status="unavailable", reason=str(error) if isinstance(error, ValueError) else type(error).__name__)
        sources.append(source)
    packs = inventory(args.server, args.world, args.advisory) if args.server else []
    report = {"schema_version": 2, "telemetry": json_file(args.telemetry) if args.telemetry else None,
              "benchmark": json_file(args.trial) if args.trial else None, "profiles": profiles,
              "sources": sources, "packs": packs, "attribution": attribution(profiles, packs),
              "comparison": compare(*(json_file(path) for path in args.compare)) if args.compare else None,
              "profile_comparison": compare_profiles(*(parse(path) for path in args.compare_profiles))
              if args.compare_profiles else None}
    args.out.mkdir(parents=True, exist_ok=False)
    (args.out / "report.json").write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    (args.out / "index.html").write_text(html(report), encoding="utf-8")
    print(f"Generated report with {len(profiles)} parsed capture(s) and {len(packs)} inventory record(s).")
    if len(profiles) != len(sources):
        return 2
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, TypeError, KeyError, AttributeError) as error:
        sys.exit(f"Report unavailable: {error}")
