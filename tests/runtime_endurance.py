"""Run isolated headless stress and saved-world reopening on the hosted runtime."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("runtime", type=Path)
parser.add_argument("plugin", type=Path)
parser.add_argument("--quick", action="store_true", help="Use one-, two-, and three-minute cases with saved-world reopening")
parser.add_argument("--hours", type=int, choices=(2, 4), help="Run one extended world-cycling case")
args = parser.parse_args()
if args.quick and args.hours:
    parser.error("Select either a short fixture or an extended case")
runner = [sys.executable, "benchmarks/tools/run.py", "--runtime", args.runtime, "--plugin", args.plugin,
          "--variants", "D", "--repeats", "1", "--extended"]


def verify(minutes, scenario, packs, port):
    out = Path("runs") / f"phase8-{minutes}m"
    reopen = Path("runs") / f"phase8-reopen-{minutes}m"
    subprocess.run([*runner, "--out", out, "--scenario", scenario, "--packs", str(packs),
                    "--duration", str(minutes * 60), "--warmup", "10", "--interval", "10", "--port", str(port)],
                   check=True, timeout=minutes * 60 + 180)
    subprocess.run([*runner, "--out", reopen, "--scenario", "script-mixed", "--packs", "1", "--duration", "15",
                    "--warmup", "3", "--interval", "1", "--port", str(port + 2),
                    "--world-template", out / "01-D/server/worlds/eo-bench"], check=True, timeout=150)
    trial = json.loads((out / "01-D/trial.json").read_text())
    second = json.loads((reopen / "01-D/trial.json").read_text())
    assert trial["measurement_s"] >= minutes * 60 and trial["graceful_shutdown"] and second["graceful_shutdown"]
    return {"requested_minutes": minutes, "scenario": scenario, "measurement_s": trial["measurement_s"],
            "phases": trial["workload_phases"], "reopen_phases": second["workload_phases"],
            "operations": sum(v["results"] for v in trial["workload"].values()),
            "reopen_operations": sum(v["results"] for v in second["workload"].values()),
            "mean_sampled_mspt": trial["sampled_mspt_mean"], "minimum_sampled_tps": trial["sampled_tps_min"],
            "peak_sampled_rss": trial["resident_bytes_peak_sample"],
            "waves": len(trial.get("world_region_waves", []))}


if args.hours:
    print(json.dumps(verify(args.hours * 60, "world-extended-cycle", 5, 32040)), flush=True)
    sys.exit(0)

with ThreadPoolExecutor(max_workers=3) as executor:
    durations = (1, 2, 3) if args.quick else (15, 30, 60)
    cases = zip(durations, ("script-entity", "world-mixed-cycle", "world-extended-cycle"),
                (5, 10, 5), (32000, 32020, 32040))
    futures = [executor.submit(verify, *case) for case in cases]
    for future in futures:
        print(json.dumps(future.result()), flush=True)
