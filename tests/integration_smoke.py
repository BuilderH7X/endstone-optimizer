"""Optional native integration fixture for a provisioned Bedrock 26.70 server."""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
from types import SimpleNamespace
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/tools"))
from capture import local_script_profile
from packs import generate
from profiles import parse
from run import BDS_VERSION, PINNED_BDS, Server, bedrock_process, pack_event, sha256, stage, wait_for_spawn_fixture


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
    parser.add_argument("--version", default="0.9.0")
    parser.add_argument("--expected-endstone", default="0.11.17", help="Expected loader version in the isolated test")
    parser.add_argument("--spark", type=Path)
    parser.add_argument("--pack-tools", type=Path, help="Exercise the native Phase 8 offline tools")
    parser.add_argument("--dimension-sdk-probe", type=Path, help="Run the isolated C++ public SDK fixture")
    parser.add_argument("--actor-scan", action="store_true", help="Measure 200 synchronous actor scans with 100 chickens")
    args = parser.parse_args()
    if args.actor_scan and not args.dimension_sdk_probe:
        parser.error("--actor-scan requires --dimension-sdk-probe")
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=False)
    args.runtime = args.runtime.resolve(strict=not args.provision)
    binary = "bedrock_server.exe" if os.name == "nt" else "bedrock_server"
    if args.provision and not (args.runtime / binary).is_file():
        args.runtime.mkdir(parents=True, exist_ok=False)
        upstream = start(args.runtime, args.out, "provision")
        try:
            upstream.wait(rf"Version: {re.escape(BDS_VERSION)}\b", timeout=180)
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

    persistence = []
    dimension = None
    if args.version in ("0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
        persistence = [generate("script-properties", index, folder / "behavior_packs") for index in (1, 2)]
        dimension = generate("script-dimension", 1, folder / "behavior_packs")
        pack_list = folder / "worlds/eo-bench/world_behavior_packs.json"
        pack_list.write_text(json.dumps([{key: pack[key] for key in ("pack_id", "version")}
                                         for pack in packs + persistence + [dimension]]), encoding="utf-8")

    if args.dimension_sdk_probe:
        shutil.copy2(args.dimension_sdk_probe.resolve(strict=True), folder / "plugins" /
                     ("endstone_dimension_sdk_probe.dll" if os.name == "nt" else "endstone_dimension_sdk_probe.so"))
    if args.spark:
        spark = folder / "plugins/spark"
        spark.mkdir()
        shutil.copy2(args.spark.resolve(strict=True), spark.parent /
                     ("endstone_spark.dll" if os.name == "nt" else "endstone_spark.so"))
        (spark / "config.toml").write_text("backgroundProfiler = false\nallocationRateMetrics = false\n")
    cfg = folder / "plugins/optimizer/config.json"
    baked_pack = None
    if args.pack_tools:
        tool = args.pack_tools.resolve(strict=True)
        source_pack = folder / "behavior_packs" / packs[0]["channel"]
        inspection = json.loads(subprocess.check_output([tool, "inspect", source_pack], timeout=25))
        if not inspection["script_entries"]:
            raise RuntimeError("Native pack inspection did not find script entries")
        reviewed_plan = subprocess.check_output([tool, "tune", "safe", folder / "server.properties"], timeout=25)
        if json.loads(reviewed_plan)["recommendations"]:
            raise RuntimeError("Safe profile generated a configuration change")
        pack_input = args.out / "authorized-input"
        pack_input.mkdir()
        staged = pack_input / source_pack.name
        shutil.copytree(source_pack, staged)
        before = {path.relative_to(staged): sha256(path) for path in staged.rglob("*") if path.is_file()}
        workspace = args.out / "pack-optimization"
        output = workspace / "output"
        if os.name == "nt":
            subprocess.run([tool, "optimize-packs", args.runtime / binary, pack_input, workspace],
                           check=True, timeout=75)
            bake = json.loads((workspace / "result.json").read_text())
            if not bake["original_unchanged"] or bake["bds_sha256"] != digest:
                raise RuntimeError("Missing native pack optimization evidence")
        else:
            workspace.mkdir()
            plan = workspace / "plan.json"
            plan.write_text(json.dumps({"input_directory": str(pack_input), "output_directory": str(output),
                                        "mode": "brarchive", "verbose_logging": False}), encoding="utf-8")
            subprocess.run([args.runtime / binary, f"PackOptimizerConfigPath={plan}"], cwd=workspace,
                           check=True, timeout=75)
        baked_pack = output / source_pack.name
        original = json.loads((staged / "manifest.json").read_text(encoding="utf-8"))
        baked = json.loads((baked_pack / "manifest.json").read_text(encoding="utf-8"))
        archive_version = baked["header"].pop("pack_optimization_version", None)
        archive = baked_pack / "__brarchive/scripts.brarchive"
        if original != baked or not isinstance(archive_version, str) or not archive.is_file() or not archive.stat().st_size:
            raise RuntimeError("Pack archive failed manifest or integrity verification")
        if before != {path.relative_to(staged): sha256(path) for path in staged.rglob("*") if path.is_file()}:
            raise RuntimeError("Pack optimization changed the staged source")
        print(f"Official brarchive volume: {archive.stat().st_size} bytes", flush=True)
    channel = packs[0]["channel"]
    if args.version != "0.1.0":
        config = json.loads(cfg.read_text())
        config["analysis"].update(extended_resources=True, incidents=True, spike_mspt=1)
        if args.version in ("0.3.0", "0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
            config["entity_analysis"].update(enabled=True, shadow_validation=True, interval_seconds=5)
        cfg.write_text(json.dumps(config), encoding="utf-8")
    for index in (1, 2):
        if index == 2 and baked_pack is not None:
            source_pack.rename(args.out / "loose-pack-backup")
            shutil.copytree(baked_pack, source_pack)
            print("Reopening with the official optimized workload pack", flush=True)
        launched = time.time()
        server = start(folder, args.out, index)
        try:
            build = server.wait(r"Build ID: (\d+)", timeout=120).group(1)
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled", timeout=120)
            server.wait(r"Server started\.", timeout=120)
            if build != expected_build:
                raise RuntimeError("Unexpected BDS build")
            print(f"Test BDS build {build}", flush=True)
            if os.name == "nt" and args.version == "0.9.0":
                server.wait(r"Packet limit config updated", timeout=30)
            if args.dimension_sdk_probe:
                probe = server.wait(r"EO_DIMENSION_SDK (?:lookups 12000 mismatches 0|unavailable)")
                if probe[0].endswith("unavailable"):
                    raise RuntimeError("The SDK dimension probe could not resolve the three vanilla dimensions")
                print(probe[0], flush=True)
                if args.version in ("0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
                    if index == 1:
                        server.request("tickingarea add circle 8 64 8 1 eo_probe true", "Added ticking area")
                    for _ in range(80):
                        status = server.request("eochunkprobe ready", r"EO_CHUNK_SDK (ready|not_ready|failed)")
                        if status[1] == "ready":
                            break
                        time.sleep(.25)
                    else:
                        raise RuntimeError("The probe chunk did not load")
                    if args.version in ("0.8.0", "0.9.0"):
                        wait_for_spawn_fixture(server)
                    for material in (("stone", "glass") if index == 1 else ("glass",)):
                        if index == 1:
                            server.request(f"fill 0 105 0 15 105 15 {material}", "blocks filled|Successfully filled")
                        marker = server.request(f"eochunkprobe {material}",
                            rf"EO_CHUNK_SDK (?:{material} serial 256 combined 256 capture_us [\d.]+ "
                            r"serial_us [\d.]+ dispatch_join_us [\d.]+|not_ready|failed)")
                        if "combined 256" not in marker[0]:
                            raise RuntimeError(f"Public chunk snapshot check failed: {marker[0]}")
                        print(marker[0], flush=True)
                if args.version in ("0.6.0", "0.7.0", "0.8.0", "0.9.0"):
                    checkpoint = server.sequence
                    requested = time.monotonic()
                    server.request("tickingarea add circle 1024 64 1024 1 eo_boundary true", "Added ticking area")
                    loaded = server.wait(r"EO_CHUNK_EVENT v1 load 64 64 owner (true|false)", checkpoint)
                    if loaded[1] != "true":
                        raise RuntimeError("Chunk load callback left the owner thread")
                    load_ms = (time.monotonic() - requested) * 1000
                    checkpoint = server.sequence
                    requested = time.monotonic()
                    server.request("tickingarea remove eo_boundary", "Removed ticking area")
                    unloaded = server.wait(r"EO_CHUNK_EVENT v1 unload 64 64 owner (true|false)", checkpoint, timeout=90)
                    if unloaded[1] != "true":
                        raise RuntimeError("Chunk unload callback left the owner thread")
                    unload_ms = (time.monotonic() - requested) * 1000
                    print(f"Chunk lifecycle v1 on owner thread | load {load_ms:.1f} ms | unload {unload_ms:.1f} ms",
                          flush=True)
                if args.actor_scan and index == 1:
                    server.request("gamerule domobspawning false", "false")
                    # The seeded chunk fixture creates the floor under these actors.
                    for i in range(100):
                        server.request(f"summon chicken {i % 10 + 1} 107 {i // 10 + 1}",
                                       "Object successfully summoned|Successfully summoned")
                    for _ in range(5):
                        marker = server.request("eochunkprobe actors",
                            r"EO_ACTOR_SCAN actors (\d+) capacity (\d+) scans 200 visits (\d+) ordered (true|false) us ([\d.]+)")
                        if int(marker[1]) < 100 or int(marker[3]) != 200 * int(marker[1]) or marker[4] != "true":
                            raise RuntimeError(f"Actor scan parity failed: {marker[0]}")
                        print(marker[0], flush=True)
            for pack in persistence:
                probe = pack["channel"]
                verb = "store" if index == 1 else "verify"
                marker = server.request(f"scriptevent eobench:{probe} {verb}",
                                        rf"EO_PERSIST {probe} {verb} (passed|failed)")
                if marker[1] != "passed":
                    raise RuntimeError(f"Pack-scoped persistence failed for {probe}")
                print(f"Pack-scoped persistence {probe} {verb} passed", flush=True)
            if dimension:
                probe = dimension["channel"]
                pack_event(server, probe, "start 6 30", "started")
                server.wait(rf"EO_BENCH {probe} expired 180 180 0 32580 0 0")
                print("Dimension identity and exception contract passed (180 checks)", flush=True)
                server.request("eo optimize info script-dimension", "No verified Script API dimension resolver")
                server.request("eo optimize enable script-dimension", "Engine activation unavailable: no verified implementation")
            server.request("eo help", "/eo help")
            if args.version in ("0.8.0", "0.9.0"):
                server.request("eo hardware", "startup_affinity_logical")
                server.request("eo advisor status", "Profile safe")
                server.request("eo advisor analyze", "Advisor (collecting|observed|stale_or_unavailable)")
                server.request("eo tune recommend", "No supported configuration proposal" if
                               args.expected_endstone == "0.11.17" else "Tuning requires the pinned BDS")
            server.request("eo version", "Endstone Optimizer v" + args.version)
            platform_name = "Windows" if os.name == "nt" else "Linux"
            support = "Supported" if os.name == "nt" else "Partially supported"
            if args.expected_endstone != "0.11.17":
                support = "Unsupported"
            server.request("eo compatibility", rf"{platform_name} x86-64 \| {support}")
            server.request("eo modules", "network v0.1.0: unavailable")
            if args.version in ("0.3.0", "0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
                server.request("eo optimize modules", "snapshot-grid.*research_only")
                server.request("eo optimize info entity-query", "No verified interception")
            server.request("eo invalid", "Invalid arguments")
            server.request("eo debug on", "Verbose diagnostics enabled")
            server.request("eo debug off", "Verbose diagnostics disabled")
            if index == 1:
                original = cfg.read_text(encoding="utf-8")
                cfg.write_text('{"schema_version":1,"telemetry":{"sample_interval_ticks":0}}', encoding="utf-8")
                server.request("eo reload", "Configuration rejected")
                if dimension:
                    for schema in (1, 2):
                        cfg.write_text(json.dumps({"schema_version": schema}), encoding="utf-8")
                        server.request("eo reload", "Configuration reloaded")
                        server.request("eo status", r"active modules 0")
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
                profile = parse(local_script_profile(folder, saved_profile[1], launched))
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
            if args.version in ("0.3.0", "0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
                state = document["optimization"]
                if not document["entity_observations"] or state["active_engine_modules"] or not state["validation"]["matched"]:
                    raise RuntimeError("Missing entity observation or shadow-validation evidence")
                server.request("eo entities stats", "Sampled loaded actors")
            if args.version in ("0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0"):
                parallel = document["optimization"]["parallel"]
                topology = parallel["topology"]
                runtime = document["optimization"]["runtime"]
                if runtime["endstone"] != args.expected_endstone:
                    raise RuntimeError(f"Unexpected Endstone loader version: {runtime['endstone']}")
                if parallel["optimizer_workers"] or parallel["engine_worker_budget"] is not None:
                    raise RuntimeError("Research build advertised an active engine worker budget")
                if args.version == "0.9.0" and document["optimization"]["evidence"] != {
                        "schema_version": 1, "measurement_category": "sampled_runtime_monitoring",
                        "runtime_build_id": None, "stock_engine_workers_observed": None}:
                    raise RuntimeError("Unexpected optimization evidence schema")
                if topology["schema_version"] != 1 or not topology["os_online_logical"]:
                    raise RuntimeError(f"Cannot verify topology output: {topology}")
                print(f"Verified startup topology {topology}", flush=True)
            if args.version in ("0.8.0", "0.9.0"):
                if index == 1 and args.expected_endstone == "0.11.17":
                    plan = cfg.parent / "pregeneration.json"
                    plan.write_text(json.dumps({"world": "eo-bench", "seed": 4310927, "dimension": "overworld",
                        "chunk_x": 80, "chunk_z": 80, "width": 1, "depth": 1, "disk_budget_mib": 64,
                        "cpu_percent_one_core": 500, "mspt_limit": 45}), encoding="utf-8")
                    server.request("eo pregenerate start confirm", "world name or seed differs")
                    plan.write_text(plan.read_text(encoding="utf-8").replace("4310927", "4310926"), encoding="utf-8")
                    server.request("eo pregenerate start confirm", "waiting_for_headroom")
                    server.request("eo pregenerate pause", '"state":"paused"')
                    server.request("eo pregenerate resume", "waiting_for_headroom")
                    server.request("eo pregenerate cancel", '"state":"canceled"')
                    checkpoint = server.sequence
                    server.request("eo pregenerate start confirm", "waiting_for_headroom")
                    progress = server.wait(r'PREGEN-003.*"state":"loaded_targets_observed"', checkpoint, timeout=70)
                    print(progress[0], flush=True)
                    if (cfg.parent / "pregeneration-active").exists():
                        raise RuntimeError("Temporary pregeneration marker was not cleared")
                    document_plan = json.loads(plan.read_text(encoding="utf-8"))
                    document_plan.update(chunk_x=112, chunk_z=112, width=16, depth=16)
                    plan.write_text(json.dumps(document_plan), encoding="utf-8")
                    checkpoint = server.sequence
                    server.request("eo pregenerate start confirm", "waiting_for_headroom")
                    server.wait(r"Added ticking area from .* marked for preload", checkpoint, timeout=55)
                    server.request("eo pregenerate cancel", '"state":"canceled"')
                    if (cfg.parent / "pregeneration-active").exists():
                        raise RuntimeError("Cancel did not clear the active operation")
                    print("Verified cancellation after ticking area creation", flush=True)
                server.request("eo advisor export", "Report queued:")
                advisor_id = server.wait(r"Report ready: (advisor-[\d-]+)").group(1)
                advisor_doc = json.loads((cfg.parent / "reports" / advisor_id / "report.json").read_text())
                valid_tuning = (advisor_doc["tuning"].get("profile") == "safe" if args.expected_endstone == "0.11.17"
                                else "error" in advisor_doc["tuning"])
                if (advisor_doc["advisor"]["schema_version"] != 1 or not valid_tuning
                        or not advisor_doc["advisor"]["evidence"]["system_memory"]["physical_bytes"]):
                    raise RuntimeError("Advisor report schema or safe tuning failed")
                if index == 1 and args.version == "0.9.0":
                    reports = cfg.parent / "reports"
                    backup = cfg.parent / "reports-fixture-backup"
                    reports.rename(backup)
                    reports.write_text("fixture reserves the report path", encoding="utf-8")
                    try:
                        checkpoint = server.sequence
                        server.request("eo advisor export", "Report queued:")
                        server.wait(r"BENCHMARK-005.* Report export failed", checkpoint)
                    finally:
                        reports.unlink()
                        backup.rename(reports)
                    print("Verified failed report export preserves earlier results", flush=True)
            if not document["samples"] or document["individual_ticks"] is not None:
                raise RuntimeError("Unexpected native report contents")
            if args.version != "0.1.0":
                server.request("eo ticks", "Completed-tick series unavailable")
                server.request("eo profile status", "Ordinary telemetry|Spark enabled|Spark unavailable")
                server.request("eo memory", "Process working set bytes")
                server.request("eo spikes", "Incident [0-9]+")
                optimization_export = args.version in ("0.3.0", "0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0", "0.9.0") and index == 2
                server.request("eo report optimization" if optimization_export else "eo report html", "Report queued:")
                category = "optimization" if optimization_export else "history"
                exported = server.wait(rf"Report ready: ({category}-[\d-]+)").group(1)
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

    if os.name == "posix" and args.version == "0.9.0":
        server = start(folder, args.out, "eof-signal")
        try:
            server.wait(r"Server started\.", timeout=120)
            server.bedrock = bedrock_process(server, folder / binary)
            server.process.stdin.close()
            try:
                server.process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                pass
            else:
                raise RuntimeError("Closing stdin unexpectedly stopped the ready server")
            server.process.terminate()
            if server.process.wait(timeout=30) != 0:
                raise RuntimeError("Endstone launcher signal forwarding did not shut down cleanly")
            print("EOF kept the server running and SIGTERM reached the owned Bedrock child", flush=True)
        finally:
            if server.process.poll() is None:
                if server.bedrock:
                    server.bedrock.kill()
                server.process.kill()
                server.process.wait(timeout=10)
            server.reader.join(timeout=10)


if __name__ == "__main__":
    main()
