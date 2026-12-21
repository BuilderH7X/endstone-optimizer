"""Bounded streaming parser for large official BDS .cpuprofile files (handles >500k samples)."""
from collections import defaultdict
import json
from pathlib import Path
import sys


def parse_cpuprofile(path: Path, top_n: int = 25) -> dict:
    data = json.loads(path.read_text(encoding="utf-8"))
    nodes = {n["id"]: n for n in data["nodes"]}
    samples = data.get("samples", [])
    deltas = data.get("timeDeltas", [])
    self_us = defaultdict(float)
    self_cnt = defaultdict(int)
    for ref, dt in zip(samples, deltas):
        self_us[ref] += dt
        self_cnt[ref] += 1
    total_us = sum(self_us.values())
    by_fn = defaultdict(lambda: [0.0, 0])
    for nid, us in self_us.items():
        cf = nodes[nid]["callFrame"]
        fn = cf.get("functionName") or "(anonymous)"
        url = (cf.get("url") or "").replace("\\", "/").rsplit("/", 1)[-1]
        if "::" in fn:
            kind = "NATIVE"
        elif fn in ("(idle)", "(program)", "(garbage collector)"):
            kind = "IDLE_OR_GC"
        else:
            kind = "JS"
        key = (kind, fn, url)
        by_fn[key][0] += us
        by_fn[key][1] += self_cnt[nid]

    by_kind = defaultdict(float)
    for (kind, _, _), (us, _) in by_fn.items():
        by_kind[kind] += us

    non_idle_us = sum(us for k, us in by_kind.items() if k != "IDLE_OR_GC")
    hotspots = []
    for (kind, fn, url), (us, cnt) in sorted(by_fn.items(), key=lambda x: -x[1][0])[:top_n]:
        hotspots.append({
            "kind": kind,
            "function": fn,
            "file": url,
            "self_ms": round(us / 1000.0, 2),
            "self_pct_all": round(100.0 * us / total_us, 2) if total_us else 0.0,
            "self_pct_active": round(100.0 * us / non_idle_us, 2) if (kind != "IDLE_OR_GC" and non_idle_us) else 0.0,
            "samples": cnt,
        })
    return {
        "file": path.name,
        "nodes": len(nodes),
        "samples": len(samples),
        "total_ms": round(total_us / 1000.0, 1),
        "active_ms": round(non_idle_us / 1000.0, 1),
        "by_kind_ms": {k: round(v / 1000.0, 2) for k, v in sorted(by_kind.items(), key=lambda x: -x[1])},
        "by_kind_pct_all": {k: round(100.0 * v / total_us, 2) if total_us else 0.0 for k, v in sorted(by_kind.items(), key=lambda x: -x[1])},
        "hotspots": hotspots,
    }


if __name__ == "__main__":
    p = Path(sys.argv[1])
    res = parse_cpuprofile(p)
    print(f"File={res['file']} nodes={res['nodes']} samples={res['samples']} total_ms={res['total_ms']} active_ms={res['active_ms']}")
    print("Categories (ms / % of total):")
    for k, ms in res["by_kind_ms"].items():
        print(f"  {k:12s}: {ms:9.2f} ms  ({res['by_kind_pct_all'][k]:5.2f}%)")
    print("Top 25 exclusive functions:")
    for h in res["hotspots"]:
        print(f"  {h['self_pct_all']:6.2f}% ({h['self_pct_active']:6.2f}% active)  {h['self_ms']:8.2f} ms  {h['samples']:7d}  [{h['kind']:10s}] {h['function']}  ({h['file']})")
