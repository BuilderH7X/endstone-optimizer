"""Compare pinned stock Phase 8 and Phase 9 stacks on one reference host."""
import argparse
import json
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old-python", type=Path, required=True)
    parser.add_argument("--old-code", type=Path, required=True, help="A clean checkout of v0.8.0")
    parser.add_argument("--old-runtime", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    configurations = {
        "old": (args.old_python.resolve(strict=True), args.old_code / "benchmarks/tools/run.py", args.old_runtime),
        "new": (sys.executable, Path(__file__).with_name("run.py"), args.runtime),
    }
    port = 39600
    for scenario, extras in (
        ("idle", []),
        ("script-mixed", ["--packs", "20", "--weight", "12"]),
        ("world-chunk-ramp", []),
    ):
        for pair in range(1, 4):
            trials = {}
            for label in ("old", "new") if pair != 2 else ("new", "old"):
                interpreter, run, runtime = configurations[label]
                output = args.out / f"{scenario}-{pair}-{label}"
                subprocess.run([interpreter, run, "--runtime", runtime, "--out", output, "--scenario", scenario,
                                "--variants", "B", "--repeats", "1", "--duration", "35", "--warmup", "8",
                                "--port", str(port), "--interval", "1", "--extended", *extras], check=True)
                trials[label] = json.loads((output / "01-B/trial.json").read_text(encoding="utf-8"))
                port += 2
            old, new = trials["old"], trials["new"]
            if (old["packs"] != new["packs"] or old["world_state"] != new["world_state"]
                or any(value != new["server_properties"].get(key) for key, value in old["server_properties"].items()
                       if key not in ("server-port", "server-portv6"))):
                raise RuntimeError("The parent workloads or world/pack inputs differ")


if __name__ == "__main__":
    main()
