"""Measure disposable BDS startup using log observations and optional OS sampling."""

import argparse
import csv
import hashlib
import importlib.metadata
import json
import math
import os
import re
import shutil
import statistics
import struct
import subprocess
import sys
import threading
import time
import platform
import uuid
import zlib
from pathlib import Path
from collections import deque
from types import SimpleNamespace
from urllib.request import Request, urlopen
from zipfile import ZipFile

import psutil

from packs import NAMESPACE, generate
from startup_io import summarize
from script_memory import capture_script_memory
from run import (Server, bedrock_process, measure, pack_events, sha256, stage,
                 wait_for_spawn_fixture, write_json)

RUNTIMES = {
    "0.11.18": ("1.26.71.1", {
        "nt": "eb4e3845b3d4bb31b4bbb520fa0c102e4106e2f94df3dd9b17dc57273d2d29ed",
        "posix": "dfc2a3ff333d486442b774afac16ea1ef45bdb6f52bdd894add89573fbba2bb6",
    }),
    "0.11.17": ("1.26.70.3", {
        "nt": "f6ab4f35d22a74bfe2cb578fe071d58a99ff37bda49baff455319dfd6a9cc82c",
        "posix": "495b0440c31fe2eb721fe9a3c57144456dda202e70c464fac96dc501670560fb",
    }),
}
MARKERS = {
    "bds_start_banner": re.compile(r"Starting Server"),
    "bds_version_banner": re.compile(r"Version: 1\.26\.(?:70\.3|71\.1)\b"),
    "endstone_version_banner": re.compile(r"This server is running Endstone version: 0\.11\.(?:17|18)\b"),
    "world_open_reported": re.compile(r"Opening level "),
    "pack_stack_reported": re.compile(r"Pack Stack"),
    "network_listener_reported": re.compile(r"IPv[46] supported, port:|Accepting clients on"),
    "server_ready_reported": re.compile(r"Server started\."),
}
PLUGIN_MARKER = re.compile(r"EO_STARTUP v1 (plugin_(?:(?:load|enable)_(?:begin|end)|fingerprint(?:_async)?))(?: (\d+))?$")
BUILD = re.compile(r"Build ID: (\d+)")
CHUNK_COUNT = r'- Dimension "Overworld": (\d+) loaded chunks'


def resource_pack(destination, index):
    name = f"eo_startup_{index:02}"
    pack_id = str(uuid.uuid5(NAMESPACE, name))
    version = [0, 1, 0]

    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))

    # An original, small RGBA texture so the fixture contains real resource data.
    color = bytes((index * 5 % 256, 88, 177, 255))
    image = b"\x89PNG\r\n\x1a\n"
    image += chunk(b"IHDR", struct.pack(">IIBBBBB", 16, 16, 8, 6, 0, 0, 0))
    image += chunk(b"IDAT", zlib.compress((b"\0" + color * 16) * 16))
    image += chunk(b"IEND", b"")
    files = {
        "manifest.json": json.dumps({
            "format_version": 2, "header": {"name": name, "description": "Startup measurement resource",
                "uuid": pack_id, "version": version, "min_engine_version": [1, 26, 70]},
            "modules": [{"type": "resources", "uuid": str(uuid.uuid5(NAMESPACE, name + ":module")),
                         "version": version}]}).encode(),
        "textures/item_texture.json": json.dumps({
            "resource_pack_name": name, "texture_name": "atlas.items",
            "texture_data": {name: {"textures": f"textures/items/{name}"}}}).encode(),
        f"textures/items/{name}.png": image,
    }
    digest = hashlib.sha256()
    for path, data in sorted(files.items()):
        output = destination / name / path
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(data)
        digest.update(path.encode() + b"\0" + data + b"\0")
    return {"pack_id": pack_id, "version": version, "sha256": digest.hexdigest(), "kind": "resource"}


def add_workload(folder, count, entity_stress=False):
    behavior, resources = [], []
    modes = ["script-computation", "script-properties", "script-block"]
    if entity_stress:
        modes.append("custom-entity-ai")
    for index in range(1, count + 1):
        kind = index % 3
        if kind == 0:
            resources.append(resource_pack(folder / "resource_packs", index))
        else:
            mode = modes[(index // 3) % len(modes)] if kind == 1 else "custom-entity-ai"
            pack = generate(mode, index, folder / "behavior_packs", with_script=(kind == 1))
            behavior.append(pack | {"kind": "script" if kind == 1 else "behavior", "mode": mode})
    world = folder / "worlds/eo-bench"
    for name, packs in (("behavior", behavior), ("resource", resources)):
        if packs:
            write_json(world / f"world_{name}_packs.json",
                       [{key: pack[key] for key in ("pack_id", "version")} for pack in packs])
    if behavior:
        permissions = folder / "config/default/permissions.json"
        permissions.parent.mkdir(parents=True, exist_ok=True)
        write_json(permissions, {"allowed_modules": ["@minecraft/server"]})
    return behavior + resources


def provision(folder, bds, archive_hash):
    platform = "win" if os.name == "nt" else "linux"
    archive = folder / "official.zip"
    source = f"https://www.minecraft.net/bedrockdedicatedserver/bin-{platform}/bedrock-server-{bds}.zip"
    with urlopen(Request(source, headers={"User-Agent": "Mozilla/5.0"}), timeout=90) as response, archive.open("wb") as target:
        while block := response.read(1024 * 1024):
            target.write(block)
    digest = sha256(archive)
    if digest != archive_hash:
        raise RuntimeError(f"Official archive digest mismatch: {digest}")
    runtime = folder / "runtime"
    with ZipFile(archive) as package:
        package.extractall(runtime)
    binary = runtime / ("bedrock_server.exe" if os.name == "nt" else "bedrock_server")
    if os.name != "nt":
        binary.chmod(0o755)
    # Endstone compares its own two-component version, for example 26.71.
    (runtime / "version.txt").write_text(bds.split(".", 1)[1].rsplit(".", 1)[0], encoding="utf-8")
    archive.unlink()
    return runtime, binary


def observation(line, elapsed, events, trace):
    if MARKERS["server_ready_reported"].search(line):
        events.setdefault("server_ready_reported", {"elapsed_s": elapsed})
    elif trace:
        if match := PLUGIN_MARKER.search(line):
            event = {"elapsed_s": elapsed}
            if match[2] is not None:
                event["callback_elapsed_us"] = int(match[2])
            events.setdefault(match[1], event)
            return
        for name, pattern in MARKERS.items():
            if name not in events and pattern.search(line):
                events[name] = {"elapsed_s": elapsed}


def snapshot(process, detailed=False):
    with process.oneshot():
        cpu = process.cpu_times()
        memory = process.memory_info()
        io = process.io_counters()
        result = {"cpu_s": cpu.user + cpu.system, "rss_bytes": memory.rss,
                  "read_bytes": io.read_bytes, "read_operations": io.read_count,
                  "thread_count": process.num_threads()}
        if hasattr(memory, "peak_wset"):
            result["os_peak_rss_bytes"] = memory.peak_wset
        if detailed:
            result["threads"] = [{"id": row.id, "cpu_s": row.user_time + row.system_time}
                                 for row in process.threads()]
            if hasattr(process, "num_ctx_switches"):
                context = process.num_ctx_switches()
                result["context_switches"] = context.voluntary + context.involuntary
        return result


def observe_regions(server, reopened):
    def resources():
        loaded = int(server.request("status", CHUNK_COUNT)[1])
        return snapshot(server.bedrock, detailed=True) | {"loaded_overworld_chunks": loaded}

    baseline = resources()
    ladder = []
    active = []
    try:
        for index, (x, z) in enumerate(((-513, -512), (-257, 256), (256, -257), (512, 512)), 1):
            name = f"eo_acceleration_{index}"
            started = time.monotonic()
            server.request(f"tickingarea add circle {x} 64 {z} 1 {name} true", "Added ticking area")
            active.append(name)
            accepted = time.monotonic()
            success = rf"Successfully found the block at {x},64,{z}\."
            wrong = rf"The block at {x},64,{z} is .*?\(expected: .*?\)"
            block_pattern = success + "|" + wrong + "|Cannot test for block outside of the world"
            def read_marker(place=False):
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline:
                    if place:
                        # The disposable area can still be loading after its first readable tick.
                        server.send(f"setblock {x} 64 {z} minecraft:glass")
                    answer = server.request(f"testforblock {x} 64 {z} glass", block_pattern, timeout=5)[0]
                    if re.search(success, answer):
                        return True
                    if not place and re.search(wrong, answer):
                        return False
                    time.sleep(.2)
                action = "write and verify the marker" if place else "read the chunk center"
                raise RuntimeError(f"Could not {action} at {x},64,{z} before the fixture deadline")

            saved_marker = read_marker()
            readable = time.monotonic()
            if reopened and not saved_marker:
                raise RuntimeError("A saved test block did not survive world reopening")
            if not reopened:
                read_marker(place=True)
            ladder.append({"active_ticking_areas": index, "request_accepted_s": accepted - started,
                           "center_readable_s": readable - started, **resources()})
    finally:
        for name in reversed(active):
            server.request(f"tickingarea remove {name}", "Removed ticking area")
    time.sleep(2)
    return {"baseline": baseline, "ladder": ladder, "two_seconds_after_removal": resources(),
            "saved_test_blocks_verified": reopened}


def time_legacy_pregeneration(server, folder):
    data = folder / "plugins/optimizer"
    write_json(data / "pregeneration.json", {"world": "eo-bench", "seed": 4310926, "dimension": "overworld",
               "chunk_x": -80, "chunk_z": 80, "width": 1, "depth": 1, "disk_budget_mib": 64,
               "cpu_percent_one_core": 500, "mspt_limit": 45})
    sequence = server.sequence
    started = time.monotonic()
    server.request("eo pregenerate start confirm", "waiting_for_headroom")
    server.wait(r'PREGEN-003.*"state":"loaded_targets_observed"', after=sequence, timeout=70)
    elapsed = time.monotonic() - started
    if (data / "pregeneration-active").exists():
        raise RuntimeError("Legacy pregeneration left an operation marker")
    return {"loaded_targets": 1, "wall_s": elapsed, "state": "loaded_targets_observed"}


def sustain(server, seconds, scripts, bds_only=False, capture_script=False):
    commands = []
    if scripts:
        server.request("tickingarea add circle 0 64 0 2 eo_sustain_spawn true", "Added ticking area")
    try:
        if scripts:
            wait_for_spawn_fixture(server)
            commands = [(pack["channel"], f"start {40 if pack['mode'] == 'custom-entity-ai' else 4} {(seconds + 45) * 20}")
                        for pack in scripts]
            pack_events(server, commands, "started", batch=True)
        rows, actual, cpu, threads = measure(server, server.bedrock, "A" if bds_only else "B", seconds, 2,
                                               track_chunks=not bds_only, stress_limits=True)
        script_memory = capture_script_memory(server) if capture_script else None
        return {"script_memory": script_memory, "duration_s": actual, "cpu_percent_one_core": cpu, "top_threads": threads, "samples": rows,
                "pack_results": pack_events(server, [(channel, "mark") for channel, _ in commands],
                                            "marked", batch=True)}
    finally:
        if scripts:
            try:
                pack_events(server, [(pack["channel"], "stop") for pack in scripts], "stopped", batch=True)
            finally:
                server.request("tickingarea remove eo_sustain_spawn", "Removed ticking area")


def linux_memory(process):
    keys = {"Rss", "Pss", "Pss_Anon", "Pss_File", "Pss_Shmem", "Anonymous", "Private_Dirty", "Swap"}
    root = Path("/proc") / str(process.pid)
    rollup = {}
    for line in (root / "smaps_rollup").read_text().splitlines():
        name, _, value = line.partition(":")
        if name in keys:
            rollup[name] = int(value.split()[0]) * 1024
    if {"Rss", "Pss_Anon", "Anonymous", "Private_Dirty"} - rollup.keys():
        raise RuntimeError("The Linux memory fixture did not obtain the required smaps fields")

    mappings = {}
    mimalloc_mapped = False
    for line in (root / "smaps").read_text().splitlines():
        header = re.match(r"^[0-9a-f]+-[0-9a-f]+\s+", line)
        if header:
            fields = line.split(maxsplit=5)
            path = fields[5] if len(fields) == 6 else ""
            mimalloc_mapped |= Path(path).name.startswith("libmimalloc.so")
            group = ("brk_heap" if path == "[heap]" else "anonymous" if not path or path.startswith("[anon:")
                     else "file" if path.startswith("/") else "other")
            totals = mappings.setdefault(group, {"count": 0, "rss_bytes": 0, "anonymous_bytes": 0})
            totals["count"] += 1
        elif line.startswith("Rss:"):
            totals["rss_bytes"] += int(line.split()[1]) * 1024
        elif line.startswith("Anonymous:"):
            totals["anonymous_bytes"] += int(line.split()[1]) * 1024
    return {"rollup_bytes": rollup, "mapping_totals": mappings, "mimalloc_mapped": mimalloc_mapped}


def allocator_sample(server):
    match = server.request("eomallocprobe", r"EO_ALLOCATOR (\{.*\}|unavailable)")
    if match[1] == "unavailable":
        raise RuntimeError("The pinned mimalloc statistics API is unavailable")
    return json.loads(match[1])


def soak(server, minutes, scripts, progress_file, memory_mode=None, allocator_probe=False):
    start = time.monotonic()
    target = minutes * 60
    segments = []
    baseline = linux_memory(server.bedrock) if memory_mode else None
    if allocator_probe:
        baseline["mimalloc"] = allocator_sample(server)
    has_history = memory_mode not in ("bds", "stock", "off")
    while time.monotonic() - start < target:
        remaining = target - (time.monotonic() - start)
        if remaining < 15:
            time.sleep(remaining)
            break
        segment_started = time.monotonic() - start
        segment = sustain(server, min(300, math.ceil(remaining)), scripts, bds_only=memory_mode == "bds")
        segment["started_s"] = segment_started
        segment["history_samples"] = (int(server.request("eo stats", r"History samples (\d+)")[1])
                                      if has_history else None)
        if memory_mode:
            segment["memory"] = linux_memory(server.bedrock)
        if allocator_probe:
            segment["memory"]["mimalloc"] = allocator_sample(server)
        segments.append(segment)
        elapsed = time.monotonic() - start
        write_json(progress_file, {"target_s": target, "elapsed_s": elapsed, "segments": segments,
                                   "memory_mode": memory_mode, "initial_memory": baseline})
        print(f"Soak checkpoint: {elapsed:.1f}/{target} s, history {segment['history_samples']}", flush=True)
        if segment["samples"][-1]["safety_stop"]:
            raise RuntimeError(f"Soak safety stop: {segment['samples'][-1]['safety_stop']}")
    result = {"target_s": target, "elapsed_s": time.monotonic() - start, "segments": segments,
              "memory_mode": memory_mode, "initial_memory": baseline}
    write_json(progress_file, result)
    return result


def measure_report_cost(server, folder):
    received = []
    for target in (32, 512, 1024):
        deadline = time.monotonic() + 90
        while True:
            sample_count = int(server.request("eo stats", r"History samples (\d+)")[1])
            if sample_count >= target:
                break
            if time.monotonic() >= deadline:
                raise RuntimeError("Telemetry history did not reach the report fixture size")
            time.sleep(.45)
        checkpoint = server.sequence
        started = time.monotonic()
        identifier = server.request("eo report", r"Report queued: (history-[\d-]+)")[1]
        server.wait(rf"Report ready: {identifier}\b", checkpoint, timeout=60)
        report = json.loads((folder / "plugins/optimizer/reports" / identifier / "report.json").read_text())
        acceleration = report["optimization"]["acceleration"]
        if (acceleration["schema_version"] != 1 or acceleration["active_profile"] != "safe"
                or acceleration["ram_chunk_cache"]["resident_chunks"] is not None):
            raise RuntimeError("The report acceleration capability contract is invalid")
        received.append({"rows": len(report["samples"]), "snapshot_us": report["report_snapshot_us"],
                         "caller_prepare_us": report["report_caller_prepare_us"],
                         "export_observed_s": time.monotonic() - started,
                         "sampled_mspt": report["sampled_mspt"]})
    return received


def launch(folder, log, binary, mode, optimizer_version, cpus, bds, endstone, region_world=None,
           legacy_pregen=False, sustained_seconds=0, scripts=(), workers=None, trace_file_io=False,
           report_cost=False, transport_probe=None, soak_minutes=0, soak_progress=None, memory_mode=None, allocator_probe=False, script_memory=False):
    env = os.environ.copy()
    env.pop("EO_STARTUP_TRACE", None)
    trace_plugin = optimizer_version == "1.1.0-dev" and mode != "off"
    if trace_plugin:
        env["EO_STARTUP_TRACE"] = "1"
    command = [sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes",
               "--server-folder", str(folder)]
    if memory_mode == "bds":
        env["LD_LIBRARY_PATH"] = str(folder)
        command = [str(folder / binary.name)]
    if cpus:
        mask = ",".join(map(str, cpus))
        if os.name == "nt":
            command[2:4] = [str(Path(__file__).with_name("affinity_launch.py")), mask]
        else:
            command[:0] = ["taskset", "-c", mask]
    trace_prefix = folder / (log.stem + "-io")
    if trace_file_io:
        command[:0] = ["strace", "-ff", "-qq", "-ttt", "-T", "-yy", "-s", "256", "-o", str(trace_prefix),
                       "-e", "trace=openat,openat2,newfstatat,statx,getdents64"]
    clock_bounds = {}
    events, samples = {}, deque(maxlen=4096)
    dropped_samples = 0
    done = threading.Event()
    def observe(line, elapsed):
        observation(line, elapsed, events, mode != "off")
        if trace_file_io:
            for marker in ("bds_start_banner", "server_ready_reported"):
                if marker not in clock_bounds and MARKERS[marker].search(line):
                    clock_bounds[marker] = time.time()
        if re.search(r"(Installing server v|Updating server from v|Download complete\. Verifying integrity)", line):
            events.setdefault("launcher_provisioning", {"elapsed_s": elapsed})
        if workers is not None and "Contents of server.properties:" in line:
            if match := re.search(r'"max-threads"\s*:\s*"?(\d+)"?', line):
                events["bds_reported_worker_limit"] = {"elapsed_s": elapsed, "value": int(match[1])}

    launch_epoch = time.time()
    server = Server(command, folder, log, env, observe)
    started = server.launch_time
    launcher_created_s = time.monotonic() - started

    def collect():
        nonlocal dropped_samples
        process = None
        while not done.is_set():
            try:
                if process is None:
                    process = bedrock_process(server, folder / binary.name)
                sample = snapshot(process, detailed=True)
                sample["elapsed_s"] = time.monotonic() - started
                if len(samples) == samples.maxlen:
                    dropped_samples += 1
                samples.append(sample)
            except (RuntimeError, psutil.Error):
                pass
            done.wait(0.05)

    worker = threading.Thread(target=collect)
    if mode == "detailed":
        worker.start()
    try:
        server.wait(rf"Version: {re.escape(bds)}\b", timeout=180)
        build = server.wait(BUILD.pattern).group(1)
        if memory_mode != "bds":
            server.wait(rf"This server is running Endstone version: {re.escape(endstone)}\b")
        if optimizer_version:
            server.wait(rf"Endstone Optimizer v{re.escape(optimizer_version)}\b")
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled")
            if trace_plugin:
                server.wait(r"EO_STARTUP v1 plugin_enable_end \d+")
        server.wait(MARKERS["server_ready_reported"].pattern, timeout=180)
        done.set()
        if worker.is_alive():
            worker.join()
        server.bedrock = bedrock_process(server, folder / binary.name)
        ready_resources = snapshot(server.bedrock)
        if cpus:
            applied = sorted(server.bedrock.cpu_affinity())
            if applied != cpus:
                raise RuntimeError(f"Expected BDS affinity {cpus}, observed {applied}")
            ready_resources["applied_affinity"] = applied
        server.request("list", r"\b0/\d+ players online\b")
        console_ready = time.monotonic() - started
        transport_observation = None
        if transport_probe:
            log_line = server.wait(r"Contents of server\.properties: (\{.*\})")[1]
            settings = json.loads(log_line)
            if (settings.get("transport") != transport_probe or settings.get("server-ip") != "127.0.0.1"
                    or any(settings.get(key) not in ("true", True) for key in ("online-mode", "allow-list"))):
                raise RuntimeError("BDS did not confirm the isolated transport and authentication settings")
            port = int(settings["server-port"])
            sockets = [row for row in server.bedrock.net_connections(kind="inet")
                       if row.laddr and row.laddr.port == port]
            transport_observation = {"protocol": transport_probe, "online_mode": True,
                                     "allowlist_enabled": True, "connected_clients": 0,
                                     "observed_server_port_sockets": len(sockets),
                                     "observed_loopback_only": all(s.laddr.ip in ("127.0.0.1", "::1") for s in sockets)
                                     if sockets else None}
        status = (None if memory_mode == "bds" else
                  server.request("status", r"Current TPS: ([\d.]+).*? MSPT: ([\d.]+)ms"))
        regions = None if region_world is None else observe_regions(server, region_world == "reopened")
        legacy = time_legacy_pregeneration(server, folder) if legacy_pregen else None
        sustained = sustain(server, sustained_seconds, scripts, capture_script=script_memory) if sustained_seconds else None
        soak_result = soak(server, soak_minutes, scripts, soak_progress, memory_mode, allocator_probe) if soak_minutes else None
        reports = measure_report_cost(server, folder) if report_cost else None
    finally:
        done.set()
        if worker.is_alive():
            worker.join()
        if server.bedrock is None:
            try:
                server.bedrock = bedrock_process(server, folder / binary.name)
            except (RuntimeError, psutil.Error):
                pass
        shutdown = server.close()
    if not shutdown["graceful_shutdown"] or server.bedrock.is_running():
        raise RuntimeError("The disposable server did not stop cleanly")
    if "launcher_provisioning" in events:
        raise RuntimeError("Discarding startup trial because the launcher installed or updated BDS")
    if workers is not None and events.get("bds_reported_worker_limit", {}).get("value") != workers:
        raise RuntimeError("BDS did not confirm the requested max-threads setting")
    if not (folder / "worlds/eo-bench/db/CURRENT").is_file():
        raise RuntimeError("The server did not retain a world database")
    file_io = None
    if trace_file_io:
        file_io = summarize(sorted(folder.glob(trace_prefix.name + ".*")), launch_epoch,
                            clock_bounds.get("bds_start_banner"), clock_bounds["server_ready_reported"])
        if not file_io["groups"]:
            raise RuntimeError("The file trace contained no recognized startup calls")
    return {"build": build, "profile": mode, "events": events, "ready_resources": ready_resources,
            "launcher_created_s": launcher_created_s, "console_ready_s": console_ready,
            "player_ready_s": None, "samples": list(samples), "dropped_samples": dropped_samples,
            "tps": float(status[1]) if status else None, "mspt": float(status[2]) if status else None, "region_probe": regions,
            "legacy_pregeneration": legacy, "sustained": sustained, "file_io": file_io,
            "soak": {"elapsed_s": soak_result["elapsed_s"], "target_s": soak_result["target_s"]} if soak_result else None,
            "report_cost": reports, "transport_probe": transport_observation, **shutdown}


def aggregate(trials):
    result = []
    groups = {}
    for trial in trials:
        group = (trial["packs"], trial["variant"], trial["world"], trial.get("cache_mode", "normal"))
        ready = trial["events"]["server_ready_reported"]["elapsed_s"]
        groups.setdefault(group, []).append(ready + trial.get("prefetch_s", 0))
    for (packs, variant, world, cache_mode), values in sorted(groups.items()):
        values.sort()
        result.append({"packs": packs, "variant": variant, "world": world, "cache_mode": cache_mode, "n": len(values),
                       "median_s": statistics.median(values), "min_s": values[0], "max_s": values[-1],
                       "p95_s": values[math.ceil(len(values) * .95) - 1],
                       "stdev_s": statistics.stdev(values) if len(values) > 1 else None})
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--endstone", choices=RUNTIMES, default="0.11.18")
    parser.add_argument("--repeats", type=int, default=5, choices=range(1, 11))
    parser.add_argument("--packs", type=int, nargs="+", default=[0], choices=[0, 10, 25, 50])
    parser.add_argument("--variants", nargs="+", default=["stock", "off", "light", "detailed"],
                        choices=["stock", "off", "light", "detailed"])
    parser.add_argument("--max-threads", type=int, choices=[1, 2, 3, 4, 6, 8, 16])
    parser.add_argument("--cpu-count", type=int, choices=[1, 2, 3, 4, 6])
    parser.add_argument("--port", type=int, default=34810)
    parser.add_argument("--region-probe", action="store_true")
    parser.add_argument("--legacy-pregen", action="store_true")
    parser.add_argument("--sustained-seconds", type=int, default=0)
    parser.add_argument("--trace-file-io", action="store_true")
    parser.add_argument("--cache-probe", type=Path, help="Compare cold and explicitly prewarmed BDS executable pages")
    parser.add_argument("--report-cost", action="store_true")
    parser.add_argument("--transport-probe", choices=["raknet", "nethernet"])
    parser.add_argument("--package-config", type=Path)
    parser.add_argument("--soak-minutes", type=int, choices=[3, 15, 120, 240])
    parser.add_argument("--memory-control", action="store_true")
    parser.add_argument("--bds-only", action="store_true")
    parser.add_argument("--script-memory", action="store_true")
    parser.add_argument("--allocator-probe", type=Path)
    args = parser.parse_args()
    if importlib.metadata.version("endstone") != args.endstone:
        parser.error(f"Install the pinned Endstone {args.endstone} runtime")
    if not 1024 <= args.port < 65535 or len(set(args.packs)) != len(args.packs) or len(set(args.variants)) != len(args.variants):
        parser.error("Use a valid port pair and unique workload counts and variants")
    if args.legacy_pregen and (args.endstone != "0.11.17" or args.packs != [0] or args.variants != ["off"]):
        parser.error("Legacy pregeneration requires the stable pairing, zero packs and variant off")
    if not 0 <= args.sustained_seconds <= 300:
        parser.error("Sustained trials have a 300 second limit")
    if args.trace_file_io and (sys.platform != "linux" or not shutil.which("strace")):
        parser.error("File tracing requires Linux and strace")
    if args.cache_probe and (sys.platform != "linux" or args.variants != ["stock"] or args.trace_file_io):
        parser.error("Cache experiments require Linux, the stock variant and no syscall trace")
    if args.report_cost and (args.variants != ["off"] or args.endstone != "0.11.18"):
        parser.error("Live report timing requires the development plugin with startup profiling off")
    if args.script_memory and (not args.sustained_seconds or 0 in args.packs):
        parser.error("Script memory diagnostics require a sustained run with script packs")
    if args.allocator_probe and (not args.memory_control or args.bds_only):
        parser.error("The allocator probe requires an Endstone memory control")
    if args.bds_only and (not args.memory_control or args.variants != ["stock"] or args.region_probe):
        parser.error("Standalone BDS requires the stock memory control without the Endstone region probe")
    if args.memory_control and (sys.platform != "linux" or not args.soak_minutes):
        parser.error("Memory controls require a Linux soak")
    if args.soak_minutes and (args.endstone != "0.11.18" or len(args.variants) != 1 or len(args.packs) != 1
                              or (not args.memory_control and (args.variants != ["off"] or args.packs != [10]))
                              or args.repeats != 1 or args.sustained_seconds or args.report_cost
                              or args.cache_probe or args.trace_file_io or args.transport_probe):
        parser.error("Soak requires one compatible 0.11.18 trial")
    bds, archive_hashes = RUNTIMES[args.endstone]
    archive_hash = archive_hashes[os.name]
    cpus = None
    if args.cpu_count:
        cpus = sorted(psutil.Process().cpu_affinity())[:args.cpu_count]
        if len(cpus) != args.cpu_count:
            parser.error("The requested CPUs are unavailable")
    output = args.out.resolve()
    output.mkdir(parents=True)
    runtime, binary = provision(output, bds, archive_hash)
    # The archive is verified before extraction. Record the resulting executable too.
    provenance = {"endstone": args.endstone, "bds": bds, "archive_sha256": archive_hash,
                  "executable_sha256": sha256(binary), "plugin_sha256": sha256(args.plugin),
                  "platform": platform.platform(), "machine": platform.machine(),
                  "logical_cpus": os.cpu_count(), "affinity": cpus, "max_threads": args.max_threads,
                  "schema_version": 1, "file_cache": "uncontrolled", "seed": 4310926, "bds_only": args.bds_only}
    if args.memory_control:
        provenance["mimalloc_purge_delay_ms"] = os.getenv("MIMALLOC_PURGE_DELAY")
        provenance["glibc_requested"] = os.getenv("LD_PRELOAD") == "libc.so.6"
    write_json(output / "environment.json", provenance)
    trials = []
    cache_probe = args.cache_probe.resolve(strict=True) if args.cache_probe else None
    for repeat in range(args.repeats):
        for count in args.packs:
            order = args.variants[repeat % len(args.variants):] + args.variants[:repeat % len(args.variants)]
            modes = ("cold", "warm") if repeat % 2 == 0 else ("warm", "cold")
            if not cache_probe:
                modes = ("normal",)
            for variant, cache_mode in ((variant, mode) for variant in order for mode in modes):
                folder = output / f"trial-{repeat + 1}-{count}-{variant}-{cache_mode}"
                opts = SimpleNamespace(runtime=runtime, plugin=args.plugin.resolve(), seed=provenance["seed"],
                                       world_template=None, packs=0, duration=30, extended=False,
                                       incidents=False, monitoring_off=False, bds_max_threads=args.max_threads)
                stage_variant = "A" if args.bds_only else "B" if variant == "stock" else "D"
                stage(opts, folder, stage_variant, {}, args.port, binary.name)
                if args.allocator_probe:
                    plugins = folder / "plugins"
                    plugins.mkdir(exist_ok=True)
                    shutil.copyfile(args.allocator_probe, plugins / "endstone_allocator_sdk_probe.so")
                if args.package_config and variant != "stock":
                    shutil.copyfile(args.package_config, folder / "plugins/optimizer/config.json")
                if args.soak_minutes and variant != "stock":
                    config_path = folder / "plugins/optimizer/config.json"
                    config = json.loads(config_path.read_text())
                    config["telemetry"].update(sample_interval_ticks=20, history_capacity=3600)
                    if args.memory_control:
                        config["telemetry"]["enabled"] = variant != "off"
                        config["analysis"]["extended_resources"] = variant == "detailed"
                    write_json(config_path, config)
                if args.report_cost:
                    config_path = folder / "plugins/optimizer/config.json"
                    config = json.loads(config_path.read_text())
                    config["telemetry"].update(sample_interval_ticks=1, history_capacity=1200)
                    write_json(config_path, config)
                with (folder / "server.properties").open("a", encoding="utf-8") as properties_file:
                    properties_file.write("server-ip=127.0.0.1\n")
                if args.transport_probe:
                    path = folder / "server.properties"
                    properties = path.read_text(encoding="utf-8")
                    path.write_text(properties.replace("transport=raknet\n", f"transport={args.transport_probe}\n", 1),
                                    encoding="utf-8")
                packs = add_workload(folder, count, entity_stress=bool(args.sustained_seconds or args.soak_minutes))
                scripts = [pack for pack in packs if pack["kind"] == "script"]
                mode = "off" if variant == "stock" or args.memory_control else variant
                optimizer_version = None if variant == "stock" else ("1.0.0" if args.endstone == "0.11.17" else "1.1.0-dev")
                worlds = ("fresh",) if cache_probe else ("fresh", "reopened")
                for world in worlds:
                    cache = {}
                    if cache_probe:
                        target = folder / binary.name
                        resident, total = map(int, subprocess.check_output(
                            [cache_probe, "cold", target], text=True, timeout=15).split())
                        if resident > total * .05:
                            raise RuntimeError("File-specific eviction left more than 5% resident")
                        cache = {"resident_before_prefetch": resident, "total_pages": total}
                        if cache_mode == "warm":
                            started = time.monotonic()
                            resident, _ = map(int, subprocess.check_output(
                                [cache_probe, "warm", target], text=True, timeout=15).split())
                            cache["prefetch_s"] = time.monotonic() - started
                            if resident < total * .95:
                                raise RuntimeError("The prefetch experiment warmed less than 95% of the executable")
                        cache["resident_before_launch"] = resident
                    report = launch(folder, folder / f"{world}.log", binary, mode, optimizer_version,
                                    cpus, bds, args.endstone, world if args.region_probe else None,
                                    args.legacy_pregen and world == "fresh",
                                    args.sustained_seconds if world == "fresh" else 0, scripts,
                                    args.max_threads, args.trace_file_io, args.report_cost and world == "fresh",
                                    args.transport_probe, args.soak_minutes if world == "fresh" else 0,
                                    output / "soak-progress.json",
                                    ("bds" if args.bds_only else variant) if args.memory_control else None,
                                    bool(args.allocator_probe), args.script_memory)
                    report.update(repeat=repeat + 1, packs=count, variant=variant, world=world, cache_mode=cache_mode, **cache,
                                  pack_digests=[(pack["kind"], pack["sha256"]) for pack in packs])
                    trials.append(report)
                    print(json.dumps({key: report[key] for key in ("build", "variant", "world", "packs", "tps", "mspt")}
                                     | {"ready_s": report["events"]["server_ready_reported"]["elapsed_s"]}), flush=True)
                    write_json(output / "trials.json", trials)
                shutil.rmtree(folder)
    summary = aggregate(trials)
    write_json(output / "summary.json", summary)
    with (output / "summary.csv").open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=summary[0])
        writer.writeheader()
        writer.writerows(summary)


if __name__ == "__main__":
    main()
