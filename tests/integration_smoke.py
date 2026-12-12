"""Optional native integration fixture for a provisioned Windows Bedrock 26.65 server."""
import argparse
import json
import os
from pathlib import Path
import shutil
import sys
from types import SimpleNamespace
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/tools"))
from run import Server, pack_event, stage


def start(folder, directory, index):
    return Server([sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes",
                   "--server-folder", str(folder)], folder, directory / f"start-{index}.log",
                  os.environ.copy())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", required=True, type=Path)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--port", type=int, default=31800)
    parser.add_argument("--script-profile", action="store_true")
    parser.add_argument("--spark", type=Path)
    args = parser.parse_args()
    args.runtime = args.runtime.resolve(strict=True)
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=False)
    folder = args.out / "server"
    _, packs = stage(SimpleNamespace(runtime=args.runtime, plugin=args.plugin.resolve(strict=True),
                     seed=4310926, world_template=None, packs=1, duration=10), folder, "C",
                     {"mode": "script-computation"}, args.port, "bedrock_server.exe")

    if args.spark:
        spark = folder / "plugins/spark"
        spark.mkdir()
        shutil.copy2(args.spark.resolve(strict=True), spark.parent / "endstone_spark.dll")
        (spark / "config.toml").write_text("backgroundProfiler = false\nallocationRateMetrics = false\n")
    cfg = folder / "plugins/optimizer/config.json"
    channel = packs[0]["channel"]
    for index in (1, 2):
        server = start(folder, args.out, index)
        try:
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled", timeout=120)
            server.request("eo help", "/eo help")
            server.request("eo version", "Endstone Optimizer v0.1.0")
            server.request("eo compatibility", r"Windows x86-64 \| Supported")
            server.request("eo modules", "network v0.1.0: unavailable")
            server.request("eo invalid", "Invalid arguments")
            server.request("eo debug on", "Verbose diagnostics enabled")
            server.request("eo debug off", "Verbose diagnostics disabled")
            if index == 1:
                original = cfg.read_text(encoding="utf-8")
                cfg.write_text('{"schema_version":1,"telemetry":{"sample_interval_ticks":0}}', encoding="utf-8")
                server.request("eo reload", "Configuration rejected")
                cfg.write_text(original, encoding="utf-8")
                server.request("eo reload", "Configuration reloaded")
            pack_event(server, channel, "start 32 300", "started")
            server.request("eo benchmark start", "Benchmark recording started")
            if args.spark and index == 1:
                server.send("spark profiler start --interval 4 --save-to-file")
            if args.script_profile:
                server.send("script profiler start")
            time.sleep(5 if args.script_profile or args.spark else 2)
            if args.script_profile:
                server.send("script profiler stop")
            if args.spark and index == 1:
                server.send("spark profiler stop --save-to-file")
            server.request("eo tps", r"Sampled TPS \d+\.\d+ .* MSPT \d+\.\d+")
            server.request("eo stats", "History samples")
            stopped = pack_event(server, channel, "stop", "stopped")
            if not stopped["results"] or stopped["failures"]:
                raise RuntimeError(f"Unexpected workload counters: {stopped}")
            server.request("eo benchmark stop", "Report queued:")
            report = server.wait(r"Report ready: (benchmark-[\d-]+)").group(1)
            document = json.loads((cfg.parent / "reports" / report / "report.json").read_text())
            if not document["samples"] or document["individual_ticks"] is not None:
                raise RuntimeError("Unexpected native report contents")
            server.request("eo report", "Report queued:")
        finally:
            result = server.close()
        if not result["graceful_shutdown"]:
            raise RuntimeError("Unclean server shutdown")
        if args.spark and index == 1 and not any(spark.glob("profiles/*.sparkprofile")):
            raise RuntimeError("Spark local profile was not created")
        print(f"Same-world startup {index} passed | {stopped['results']} workload operations", flush=True)


if __name__ == "__main__":
    main()
