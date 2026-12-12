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
from capture import safe_export
from profiles import parse
from run import PINNED_BDS, Server, pack_event, sha256, stage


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
    parser.add_argument("--provision", action="store_true", help="Provision BDS with the pinned official Endstone launcher")
    parser.add_argument("--version", default="0.3.0")
    parser.add_argument("--spark", type=Path)
    args = parser.parse_args()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=False)
    args.runtime = args.runtime.resolve(strict=not args.provision)
    binary = "bedrock_server.exe" if os.name == "nt" else "bedrock_server"
    if args.provision and not (args.runtime / binary).is_file():
        args.runtime.mkdir(parents=True, exist_ok=False)
        upstream = start(args.runtime, args.out, "provision")
        try:
            upstream.wait(r"Version: 1\.26\.65\.1\b", timeout=180)
            upstream.wait(r"Server started\.", timeout=150)
        finally:
            upstream.close()
    digest = sha256(args.runtime / binary)
    expected_build, expected_digest = PINNED_BDS[os.name]
    if digest != expected_digest:
        raise RuntimeError("Unverified BDS executable")
    print(f"Test BDS SHA-256 {digest}", flush=True)
    folder = args.out / "server"
    _, packs = stage(SimpleNamespace(runtime=args.runtime, plugin=args.plugin.resolve(strict=True),
                     seed=4310926, world_template=None, packs=1, duration=10,
                     extended=True, incidents=True, monitoring_off=False), folder,
                     "D" if args.version != "0.1.0" else "C",
                     {"mode": "script-computation"}, args.port,
                     "bedrock_server.exe" if os.name == "nt" else "bedrock_server")

    if args.spark:
        spark = folder / "plugins/spark"
        spark.mkdir()
        shutil.copy2(args.spark.resolve(strict=True), spark.parent /
                     ("endstone_spark.dll" if os.name == "nt" else "endstone_spark.so"))
        (spark / "config.toml").write_text("backgroundProfiler = false\nallocationRateMetrics = false\n")
    cfg = folder / "plugins/optimizer/config.json"
    channel = packs[0]["channel"]
    if args.version != "0.1.0":
        config = json.loads(cfg.read_text())
        config["analysis"].update(extended_resources=True, incidents=True, spike_mspt=1)
        if args.version == "0.3.0":
            config["entity_analysis"].update(enabled=True, shadow_validation=True, interval_seconds=5)
        cfg.write_text(json.dumps(config), encoding="utf-8")
    for index in (1, 2):
        launched = time.time()
        server = start(folder, args.out, index)
        try:
            build = server.wait(r"Build ID: (\d+)", timeout=120).group(1)
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled", timeout=120)
            if build != expected_build:
                raise RuntimeError("Unexpected BDS build")
            print(f"Test BDS build {build}", flush=True)
            server.request("eo help", "/eo help")
            server.request("eo version", "Endstone Optimizer v" + args.version)
            server.request("eo compatibility", r"Windows x86-64 \| Supported" if os.name == "nt"
                           else r"Linux x86-64 \| Partially supported")
            server.request("eo modules", "network v0.1.0: unavailable")
            if args.version == "0.3.0":
                server.request("eo optimize modules", "snapshot-grid.*research_only")
                server.request("eo optimize info entity-query", "No verified interception")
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
                server.request("spark profiler start --interval 4 --save-to-file", "Profiler is now running")
            if args.script_profile:
                server.request("script profiler start", "Profiler started")
            time.sleep(5 if args.script_profile or args.spark else 2)
            if args.script_profile:
                saved_profile = server.request("script profiler stop", r"Profile saved to '([^'\r\n]+\.cpuprofile)'")
                source = Path(saved_profile[1])
                if not source.is_absolute():
                    source = folder / source
                approved = [folder / "logs/profiles"]
                if os.name == "nt" and os.environ.get("APPDATA"):
                    approved.append(Path(os.environ["APPDATA"]) / "Minecraft Bedrock Server/logs/profiles")
                profile = parse(safe_export(source, approved, ".cpuprofile", launched))
                if not profile["sample_count"]:
                    raise RuntimeError("Empty script profiler output")
                print(f"Parsed {profile['sample_count']} script CPU samples", flush=True)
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
            if args.version == "0.3.0":
                state = document["optimization"]
                if not document["entity_observations"] or state["active_engine_modules"] or not state["validation"]["matched"]:
                    raise RuntimeError("Missing entity observation or shadow-validation evidence")
                server.request("eo entities stats", "Sampled loaded actors")
            if not document["samples"] or document["individual_ticks"] is not None:
                raise RuntimeError("Unexpected native report contents")
            if args.version != "0.1.0":
                server.request("eo ticks", "Completed-tick series unavailable")
                server.request("eo profile status", "Ordinary telemetry|Spark enabled|Spark unavailable")
                server.request("eo memory", "Process working set bytes")
                server.request("eo spikes", "Incident [0-9]+")
                server.request("eo report html", "Report queued:")
                exported = server.wait(r"Report ready: (history-[\d-]+)").group(1)
                if not (cfg.parent / "reports" / exported / "index.html").is_file():
                    raise RuntimeError("Missing HTML report")
            else:
                server.request("eo report", "Report queued:")
        finally:
            result = server.close()
        if not result["graceful_shutdown"]:
            raise RuntimeError("Unclean server shutdown")
        if args.spark and index == 1:
            profiles = list(spark.glob("profiles/*.sparkprofile"))
            if not profiles or parse(profiles[0])["kind"] != "native":
                raise RuntimeError("Spark local execution profile was not parsed")
            print("Parsed local Spark native execution stacks", flush=True)
        print(f"Same-world startup {index} passed | {stopped['results']} workload operations", flush=True)


if __name__ == "__main__":
    main()
