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
import sys
import threading
import time
import uuid
import zlib
from pathlib import Path
from collections import deque
from types import SimpleNamespace
from urllib.request import Request, urlopen
from zipfile import ZipFile

import psutil

from packs import NAMESPACE, generate
from run import Server, bedrock_process, sha256, stage, write_json

BDS = "1.26.71.1"
ARCHIVE_HASH = {
    "nt": "eb4e3845b3d4bb31b4bbb520fa0c102e4106e2f94df3dd9b17dc57273d2d29ed",
    "posix": "dfc2a3ff333d486442b774afac16ea1ef45bdb6f52bdd894add89573fbba2bb6",
}
MARKERS = {
    "bds_start_banner": re.compile(r"Starting Server"),
    "bds_version_banner": re.compile(rf"Version: {re.escape(BDS)}\b"),
    "endstone_version_banner": re.compile(r"This server is running Endstone version: 0\.11\.18\b"),
    "world_open_reported": re.compile(r"Opening level "),
    "pack_stack_reported": re.compile(r"Pack Stack"),
    "network_listener_reported": re.compile(r"IPv[46] supported, port:|Accepting clients on"),
    "server_ready_reported": re.compile(r"Server started\."),
}
PLUGIN_MARKER = re.compile(r"EO_STARTUP v1 (plugin_(?:load|enable)_(?:begin|end))(?: (\d+))?$")
VERSION = re.compile(rf"Version: {re.escape(BDS)}\b")
BUILD = re.compile(r"Build ID: (\d+)")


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


def add_workload(folder, count):
    behavior, resources = [], []
    modes = ["script-computation", "script-properties", "script-block"]
    for index in range(1, count + 1):
        kind = index % 3
        if kind == 0:
            resources.append(resource_pack(folder / "resource_packs", index))
        else:
            mode = modes[(index // 3) % len(modes)] if kind == 1 else "custom-entity-ai"
            pack = generate(mode, index, folder / "behavior_packs", with_script=(kind == 1))
            behavior.append(pack | {"kind": "script" if kind == 1 else "behavior"})
    world = folder / "worlds/eo-bench"
    for name, packs in (("behavior", behavior), ("resource", resources)):
        if packs:
            write_json(world / f"world_{name}_packs.json",
                       [{key: pack[key] for key in ("pack_id", "version")} for pack in packs])
    if behavior:
        permissions = folder / "config/default/permissions.json"
        permissions.parent.mkdir(parents=True, exist_ok=True)
        write_json(permissions, {"allowed_modules": ["@minecraft/server"]})
    return [(pack["kind"], pack["sha256"]) for pack in behavior + resources]


def provision(folder):
    platform = "win" if os.name == "nt" else "linux"
    archive = folder / "official.zip"
    source = f"https://www.minecraft.net/bedrockdedicatedserver/bin-{platform}/bedrock-server-{BDS}.zip"
    with urlopen(Request(source, headers={"User-Agent": "Mozilla/5.0"}), timeout=90) as response, archive.open("wb") as target:
        while block := response.read(1024 * 1024):
            target.write(block)
    digest = sha256(archive)
    if digest != ARCHIVE_HASH[os.name]:
        raise RuntimeError(f"Official archive digest mismatch: {digest}")
    runtime = folder / "runtime"
    with ZipFile(archive) as package:
        package.extractall(runtime)
    binary = runtime / ("bedrock_server.exe" if os.name == "nt" else "bedrock_server")
    if os.name != "nt":
        binary.chmod(0o755)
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


def launch(folder, log, binary, mode, plugin, cpus):
    env = os.environ.copy()
    env.pop("EO_STARTUP_TRACE", None)
    if mode != "off":
        env["EO_STARTUP_TRACE"] = "1"
    command = [sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes",
               "--server-folder", str(folder)]
    if cpus:
        command[:0] = ["taskset", "-c", ",".join(map(str, cpus))]
    events, samples = {}, deque(maxlen=4096)
    dropped_samples = 0
    done = threading.Event()
    server = Server(command, folder, log, env,
                    lambda line, elapsed: observation(line, elapsed, events, mode != "off"))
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
        server.wait(VERSION.pattern, timeout=180)
        build = server.wait(BUILD.pattern).group(1)
        server.wait(r"This server is running Endstone version: 0\.11\.18\b")
        if plugin:
            server.wait(r"Endstone Optimizer v1\.1\.0-dev")
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled")
            if mode != "off":
                server.wait(r"EO_STARTUP v1 plugin_enable_end \d+")
        server.wait(MARKERS["server_ready_reported"].pattern, timeout=180)
        done.set()
        if worker.is_alive():
            worker.join()
        server.bedrock = bedrock_process(server, folder / binary.name)
        ready_resources = snapshot(server.bedrock)
        server.request("list", r"\b0/\d+ players online\b")
        console_ready = time.monotonic() - started
        status = server.request("status", r"Current TPS: ([\d.]+).*? MSPT: ([\d.]+)ms")
    finally:
        done.set()
        if worker.is_alive():
            worker.join()
        shutdown = server.close()
    if not shutdown["graceful_shutdown"] or server.bedrock.is_running():
        raise RuntimeError("The disposable server did not stop cleanly")
    if not (folder / "worlds/eo-bench/db/CURRENT").is_file():
        raise RuntimeError("The server did not retain a world database")
    return {"build": build, "profile": mode, "events": events, "ready_resources": ready_resources,
            "launcher_created_s": launcher_created_s, "console_ready_s": console_ready,
            "player_ready_s": None, "samples": list(samples), "dropped_samples": dropped_samples,
            "tps": float(status[1]), "mspt": float(status[2]), **shutdown}


def aggregate(trials):
    result = []
    groups = {}
    for trial in trials:
        group = (trial["packs"], trial["variant"], trial["world"])
        groups.setdefault(group, []).append(trial["events"]["server_ready_reported"]["elapsed_s"])
    for (packs, variant, world), values in sorted(groups.items()):
        values.sort()
        result.append({"packs": packs, "variant": variant, "world": world, "n": len(values),
                       "median_s": statistics.median(values), "min_s": values[0], "max_s": values[-1],
                       "p95_s": values[math.ceil(len(values) * .95) - 1],
                       "stdev_s": statistics.stdev(values) if len(values) > 1 else None})
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--repeats", type=int, default=5, choices=range(1, 11))
    parser.add_argument("--packs", type=int, nargs="+", default=[0], choices=[0, 10, 25, 50])
    parser.add_argument("--variants", nargs="+", default=["stock", "off", "light", "detailed"],
                        choices=["stock", "off", "light", "detailed"])
    parser.add_argument("--max-threads", type=int, choices=[1, 2, 3, 4, 6, 8, 16])
    parser.add_argument("--cpu-count", type=int, choices=[1, 2, 3, 4, 6])
    args = parser.parse_args()
    if importlib.metadata.version("endstone") != "0.11.18":
        parser.error("Install the pinned Endstone 0.11.18 runtime")
    cpus = None
    if args.cpu_count:
        if not hasattr(os, "sched_getaffinity"):
            parser.error("Pre-launch CPU affinity requires Linux")
        cpus = sorted(os.sched_getaffinity(0))[:args.cpu_count]
        if len(cpus) != args.cpu_count:
            parser.error("The requested CPUs are unavailable")
    output = args.out.resolve()
    output.mkdir(parents=True)
    runtime, binary = provision(output)
    # The archive is verified before extraction. Record the resulting executable too.
    provenance = {"endstone": "0.11.18", "bds": BDS, "archive_sha256": ARCHIVE_HASH[os.name],
                  "executable_sha256": sha256(binary), "plugin_sha256": sha256(args.plugin),
                  "logical_cpus": os.cpu_count(), "affinity": cpus, "max_threads": args.max_threads,
                  "file_cache": "uncontrolled", "seed": 4310926}
    write_json(output / "environment.json", provenance)
    trials = []
    for repeat in range(args.repeats):
        for count in args.packs:
            order = args.variants[repeat % len(args.variants):] + args.variants[:repeat % len(args.variants)]
            for variant in order:
                folder = output / f"trial-{repeat + 1}-{count}-{variant}"
                opts = SimpleNamespace(runtime=runtime, plugin=args.plugin.resolve(), seed=provenance["seed"],
                                       world_template=None, packs=0, duration=30, extended=False,
                                       incidents=False, monitoring_off=False, bds_max_threads=args.max_threads)
                port = 34810
                stage(opts, folder, "B" if variant == "stock" else "D", {}, port, binary.name)
                pack_digests = add_workload(folder, count)
                mode = "off" if variant == "stock" else variant
                for world in ("fresh", "reopened"):
                    report = launch(folder, folder / f"{world}.log", binary, mode, variant != "stock", cpus)
                    report.update(repeat=repeat + 1, packs=count, variant=variant, world=world,
                                  pack_digests=pack_digests)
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
