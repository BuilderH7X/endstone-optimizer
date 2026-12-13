"""Run matched monitoring controls and a ten-minute Windows memory comparison."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("plugin", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)

    def run(name, scenario, options, *extra):
        output = args.out / name
        subprocess.run([sys.executable, "benchmarks/tools/run.py", "--runtime", args.runtime,
                        "--plugin", args.plugin, "--out", output, "--repeats", "1",
                        "--scenario", scenario, *options, *extra], check=True)
        for folder in sorted(output.glob("01-*")):
            result = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
            with (folder / "samples.csv").open(newline="", encoding="utf-8") as source:
                samples = list(csv.DictReader(source))
            print(json.dumps({
                "case": name, "variant": result["variant"], "monitoring": result["monitoring"],
                "sampled_mspt_mean": result["sampled_mspt_mean"], "sampled_tps_min": result["sampled_tps_min"],
                "rss_peak": result["resident_bytes_peak_sample"], "cpu_percent_one_core": result["cpu_percent_one_core"],
                "callback_us": result["optimizer_callback_us"],
                "private_commit_first": samples[0]["private_bytes"], "private_commit_last": samples[-1]["private_bytes"],
                "operations": sum(row["results"] for row in result["workload"].values()),
                "safety_stop": result["safety_stop"], "graceful_shutdown": result["graceful_shutdown"],
            }), flush=True)

    for context, scenario, workload in (
        ("normal", "script-mixed", ("--packs", "10")),
        ("pressure", "world-mixed-cycle", ("--packs", "20", "--entities", "250")),
    ):
        common = (*workload, "--warmup", "10", "--duration", "45", "--interval", "2", "--stress-limits")
        for mode, variant, flags in (
            ("stock", "B", ()),
            ("disabled", "D", ("--monitoring-off",)),
            ("monitoring", "D", ("--no-recording",)),
            ("recording", "D", ()),
            ("diagnostics", "D", ("--entity-analysis", "--incidents", "--extended")),
            ("adaptive", "D", ("--entity-analysis", "--incidents", "--extended", "--adaptive")),
        ):
            run(f"{context}-{mode}", scenario, common, "--variants", variant, *flags)

    run("ten-minute-cycle", "world-mixed-cycle",
        ("--packs", "10", "--warmup", "10", "--duration", "600", "--interval", "5"),
        "--variants", "A", "B", "D", "--extended")


if __name__ == "__main__":
    main()
