"""Measure bounded saturation on an isolated Endstone server without clients."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


def run_ladder(runtime, plugin, out, ladder, levels):
    scenario = {"combined": "world-mixed-cycle", "computation": "script-heavy",
                "distributed": "entity-query-distributed", "custom-ai": "entity-ai-obstacles"}.get(ladder, "script-mixed")
    variant = "B" if ladder == "item-boundary" else "D"
    for index, (packs, weight, entities, fixed) in enumerate(levels):
        case = out / (f"{ladder}-{weight}mobs" if ladder == "custom-ai" else f"{ladder}-{packs}p-{entities}e")
        case.mkdir()
        with TemporaryDirectory(prefix="trial-", dir=case) as temporary:
            attempt = Path(temporary) / "bench"
            command = [
                sys.executable, "benchmarks/tools/run.py", "--runtime", runtime, "--plugin", plugin,
                "--out", attempt, "--scenario", scenario, "--packs", str(packs),
                "--weight", str(weight), "--entities", str(entities), "--variants", variant,
                "--extended", "--repeats", "3", "--port", str(32100 + index * 8),
                "--warmup", "10", "--duration", "35", "--interval", "2",
                "--stress-limits", "--recovery-seconds", "6",
            ]
            if fixed:
                command.append("--fixed-work")
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                    check=False, encoding="utf-8", errors="replace")
            (case / "runner.log").write_text(result.stdout, encoding="utf-8")
            if (attempt / "environment.json").is_file():
                shutil.copyfile(attempt / "environment.json", case / "environment.json")
            records = sorted(attempt.glob("*/trial.json"))
            trials = []
            for record in records:
                trial_output = case / record.parent.name
                trial_output.mkdir()
                for filename in ("samples.csv", "trial.json", "workload-phases.json"):
                    shutil.copyfile(record.parent / filename, trial_output / filename)
                trial = json.loads(record.read_text(encoding="utf-8"))
                world = record.parent / "server/worlds/eo-bench"
                trial["saved_world_bytes"] = sum(file.stat().st_size for file in world.rglob("*") if file.is_file())
                trial["owned_entities"] = sum(row["live_entities"] for row in trial["workload"].values())
                trials.append(trial)
            errors = []
            for log in sorted(attempt.glob("*/server.log")):
                with log.open(encoding="utf-8") as stream:
                    errors.extend(line.strip() for line in stream if re.search(r"script_mixed_\d+ .*Error", line))
            (case / "script-errors.log").write_text("\n".join(errors[:32]), encoding="utf-8")
            passed = len(trials) == 3 and result.returncode == 0 and all(
                row["sampled_tps_min"] >= 18 and row["sampled_mspt_mean"] < 50
                and not row["safety_stop"] and row["graceful_shutdown"]
                and all(not row["workload_phases"][phase] for phase in ("warmup", "measurement", "after_measurement"))
                for row in trials
            )
            results = {
                "ladder": ladder, "scenario": scenario, "variant": variant, "packs": packs, "weight": weight, "fixed_total": fixed,
                "requested_entities": entities, "sustained": passed, "runner_exit": result.returncode,
                "trials": [
                    {key: row[key] for key in (
                        "entity_count", "sampled_tps_min", "sampled_mspt_mean", "resident_bytes_peak_sample",
                        "cpu_percent_one_core", "measurement_s", "safety_stop", "graceful_shutdown", "saved_world_bytes",
                        "workload_phases", "owned_entities",
                    )} for row in trials
                ],
            }
            if result.returncode:
                print(result.stdout[-2500:], flush=True)
            print(json.dumps(results), flush=True)
            if not passed:
                break


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("plugin", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("ladder", choices=("scaled", "fixed", "entity", "combined", "computation", "distributed", "custom-ai", "item-boundary"))
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    pack_counts = (1, 5, 10, 20, 30, 50, 75, 100, 150, 200)
    entity_counts = (50, 100, 250, 500, 1000, 2000)
    workloads = {
        "scaled": [(count, 12, 0, False) for count in pack_counts],
        "fixed": [(count, 200, 0, True) for count in pack_counts if count >= 5],
        "entity": [(1, 12, count, False) for count in entity_counts],
        "distributed": [(1, 12, count, False) for count in entity_counts],
        "custom-ai": [(1, count, 0, False) for count in (50, 100, 250)],
        "item-boundary": [(count, 200, 0, True) for count in (60, 64, 65, 66)],
        "computation": [(count, 2, 0, False) for count in pack_counts],
        "combined": [(packs, 12, entities, False) for packs, entities in zip((5, 10, 20, 50), entity_counts)],
    }
    run_ladder(args.runtime, args.plugin, args.out, args.ladder, workloads[args.ladder])


if __name__ == "__main__":
    main()
