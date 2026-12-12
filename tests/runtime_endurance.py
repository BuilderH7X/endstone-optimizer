"""Run isolated headless stress and saved-world reopening on the hosted runtime."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys

runtime, plugin = map(Path, sys.argv[1:3])
runner = [sys.executable, "benchmarks/tools/run.py", "--runtime", runtime, "--plugin", plugin,
          "--variants", "D", "--extended"]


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
    return {"requested_minutes": minutes, "measurement_s": trial["measurement_s"],
            "phases": trial["workload_phases"], "reopen_phases": second["workload_phases"],
            "operations": sum(v["results"] for v in trial["workload"].values()),
            "reopen_operations": sum(v["results"] for v in second["workload"].values()),
            "mean_sampled_mspt": trial["sampled_mspt_mean"], "minimum_sampled_tps": trial["sampled_tps_min"],
            "peak_sampled_rss": trial["resident_bytes_peak_sample"],
            "waves": len(trial.get("world_region_waves", []))}


with ThreadPoolExecutor(max_workers=3) as executor:
    cases = ((15, "script-entity", 5, 32000), (30, "world-mixed-cycle", 10, 32020),
             (60, "world-extended-cycle", 5, 32040))
    futures = [executor.submit(verify, *case) for case in cases]
    for future in futures:
        print(json.dumps(future.result()), flush=True)
