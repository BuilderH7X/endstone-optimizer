"""Run isolated Bedrock/Endstone trials against an officially provisioned BDS directory."""
import argparse
import csv
import hashlib
import importlib.metadata
import json
import os
import platform
import re
import shutil
import socket
import statistics
import subprocess
import sys
import threading
import time
from collections import deque
from contextlib import ExitStack
from pathlib import Path

import psutil
from packs import MAX_PACKS, ROOT, SCRIPT_MODES, distribute, generate
from capture import capture, spark_enabled, script_enabled, stage_spark

SCENARIOS = json.loads((ROOT / "scenarios/phase1.json").read_text())
SCENARIOS.update(json.loads((ROOT / "scenarios/phase2.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase3.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase4.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase5.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase9.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase10_realistic.json").read_text()))
SCENARIOS.update(json.loads((ROOT / "scenarios/phase11_isolated_ops.json").read_text()))
OPTIMIZER = ("C", "D", "E", "F", "G")
OPTIMIZER_FILENAME = "endstone_optimizer.dll" if os.name == "nt" else "endstone_optimizer.so"
BDS_VERSION = "1.26.70.3"
PINNED_BDS = {
    "nt": ("53798458", "d3a63550e2a8c414941cfed0db71460ecf02b5abb62ce63d65eb9a44b6f684dd"),
    "posix": ("53798479", "99974bcda94f033a3b715e159a2b6b55da684a9fbe2eb9dfec1d4506f5ed46d7"),
}
PINNED_RUNTIME_PROFILES = {
    BDS_VERSION: PINNED_BDS,
    "1.26.71.1": {
        "nt": ("54583804", "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0"),
        "posix": ("54583820", "e8acca93e468e523677c2958c9c93c1aab8e26e85c38a7cced9aa1c85514c765"),
    },
}
STATUS = re.compile(r"Current TPS: ([\d.]+) .*? MSPT: ([\d.]+)ms")
MARKER = re.compile(r"EO_BENCH (\w+) (started|marked|stopped|expired) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)")
DIMENSION = re.compile(r'- Dimension "([^"]+)": (\d+) loaded chunks, (\d+) entities')
ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]|§.")


def sha256(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def write_json(file, data):
    file.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def cpu_model():
    if os.name == "nt":
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                                r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
                return winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
        except OSError:
            pass
    else:
        try:
            for line in Path("/proc/cpuinfo").read_text(encoding="utf-8").splitlines():
                key, _, value = line.partition(":")
                if key.strip() == "model name":
                    return value.strip()
        except OSError:
            pass
    return platform.processor() or platform.machine()


def properties(port, seed):
    return {"server-name": "EO isolated benchmark", "server-port": port, "server-portv6": port + 1,
            "transport": "raknet", "online-mode": "true", "allow-list": "true", "enable-lan-visibility": "false",
            "emit-server-telemetry": "false", "level-name": "eo-bench", "level-seed": seed,
            "view-distance": 10, "tick-distance": 4, "max-players": 1, "difficulty": "peaceful",
            "allow-cheats": "true", "content-log-console-output-enabled": "true"}


def optimizer_binary(options, variant):
    if variant == "C":
        for phase in ("baseline_plugin", "phase3_plugin", "phase2_plugin", "phase1_plugin"):
            if binary := getattr(options, phase, None):
                return binary
    return options.plugin


def fixture_tick_limit(options):
    return max(76000, 20 * (options.duration + int(getattr(options, "warmup", 0)) + 120))


def stage(options, destination, variant, scenario, port, executable):
    upstream = {"behavior_packs", "data", "definitions", "resource_packs", "world_templates",
                "version.txt", "profanity_filter.wlist", "packetlimitconfig.json", executable}
    shutil.copytree(options.runtime, destination, ignore=lambda folder, names:
                    [] if Path(folder) != options.runtime else [name for name in names if name not in upstream])
    props = properties(port, options.seed)
    if getattr(options, "loopback", False):
        props["server-ip"] = "127.0.0.1"
    if (max_threads := getattr(options, "bds_max_threads", None)) is not None:
        props["max-threads"] = max_threads
    (destination / "server.properties").write_text(
        "".join(f"{key}={value}\n" for key, value in props.items()), encoding="utf-8")
    write_json(destination / "allowlist.json", [])
    world = destination / "worlds/eo-bench"
    if options.world_template:
        shutil.copytree(options.world_template, world, ignore=shutil.ignore_patterns("world_behavior_packs.json",
                                                                                    "world_resource_packs.json"))
    else:
        world.mkdir(parents=True)
    packs = []
    if scenario.get("mode"):
        modes = scenario.get("pack_modes", [scenario["mode"]])
        for index in range(1, options.packs + 1):
            mode = modes[(index - 1) % len(modes)]
            packs.append(generate(mode, index, destination / "behavior_packs", tick_limit=fixture_tick_limit(options)))
        if getattr(options, "official_pack_tool", None):
            source = destination.parent / "original-packs"
            source.mkdir()
            for pack in packs:
                name = pack["channel"]
                (destination / "behavior_packs" / name).rename(source / name)
            workspace = destination.parent / "pack-optimization"
            subprocess.run([options.official_pack_tool, "optimize-packs", options.runtime / executable, source, workspace],
                           check=True, timeout=200)
            evidence = json.loads((workspace / "result.json").read_text(encoding="utf-8"))
            if not evidence["original_unchanged"]:
                raise RuntimeError("Original pack verification failed")
            for pack in packs:
                name = pack["channel"]
                (workspace / "output" / name).rename(destination / "behavior_packs" / name)
                pack["representation"] = "official_archive"
                pack["original_bytes"] = sum(row["bytes"] for path, row in evidence["original_files"].items()
                                             if path.startswith(name + "/"))
                pack["optimized_bytes"] = sum(row["bytes"] for path, row in evidence["optimized_files"].items()
                                              if path.startswith(name + "/"))
        (destination / "config/default").mkdir(parents=True)
        write_json(destination / "config/default/permissions.json", {"allowed_modules": ["@minecraft/server"]})
        write_json(world / "world_behavior_packs.json",
                   [{key: pack[key] for key in ("pack_id", "version")} for pack in packs])
    if variant in OPTIMIZER:
        plugins = destination / "plugins"
        plugins.mkdir()
        binary = optimizer_binary(options, variant)
        shutil.copy2(binary, plugins / OPTIMIZER_FILENAME)
        # The data directory spelling comes from Endstone's native plugin loader.
        data = plugins / "optimizer"
        data.mkdir()
        cfg = json.loads((ROOT.parent / "config/config.json").read_text())
        cfg["benchmark"]["enabled"] = True
        cfg["diagnostics"]["enabled"] = False
        cfg["telemetry"]["history_capacity"] = max(16, options.duration * 2 + 30)
        if variant == "C":
            if not (getattr(options, "baseline_plugin", None) or getattr(options, "phase3_plugin", None)):
                cfg["schema_version"] = 2 if getattr(options, "phase2_plugin", None) else 1
                if cfg["schema_version"] == 1:
                    cfg.pop("analysis", None)
                cfg.pop("entity_analysis", None)
        else:
            cfg["analysis"]["extended_resources"] = options.extended
            cfg["analysis"]["incidents"] = options.incidents
            cfg["adaptive"]["enabled"] = getattr(options, "adaptive", False)
            cfg["telemetry"]["enabled"] = not options.monitoring_off
            cfg["entity_analysis"].update(enabled=getattr(options, "entity_analysis", False),
                shadow_validation=getattr(options, "shadow_entities", False), interval_seconds=5)
        write_json(data / "config.json", cfg)
    if spark_enabled(variant):
        stage_spark(options.spark_plugin, destination)
    if variant != "A":
        metrics = destination / "plugins/bstats"
        metrics.mkdir(parents=True, exist_ok=True)
        (metrics / "config.toml").write_text("enabled = false\n", encoding="utf-8")
        (destination / "endstone.toml").write_text('',
                                                  encoding="utf-8")
    return props, packs


class Server:
    def __init__(self, command, folder, log, env, observe=None):
        self.log = log
        self.records = deque(maxlen=4096)
        self.condition = threading.Condition()
        self.sequence = 0
        self.bedrock = None
        self.observe = observe
        self.launch_time = time.monotonic()
        self.process = subprocess.Popen(command, cwd=folder, env=env, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        text=True, encoding="utf-8", errors="replace", bufsize=1)
        self.reader = threading.Thread(target=self.read)
        self.reader.start()

    def read(self):
        with self.process.stdout, self.log.open("w", encoding="utf-8") as log:
            for raw in self.process.stdout:
                line = ANSI.sub("", raw).rstrip()
                if self.observe is not None:
                    self.observe(line, time.monotonic() - self.launch_time)
                log.write(line + "\n")
                log.flush()
                with self.condition:
                    self.sequence += 1
                    self.records.append((self.sequence, line))
                    self.condition.notify_all()

    def send(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def wait(self, pattern, after=0, timeout=30):
        compiled = re.compile(pattern)
        end = time.monotonic() + timeout
        with self.condition:
            while True:
                for index, line in self.records:
                    match = compiled.search(line) if index > after else None
                    if match:
                        return match
                if self.process.poll() is not None or time.monotonic() >= end:
                    raise RuntimeError(f"Server did not emit {compiled.pattern!r}. See {self.log.name}.")
                self.condition.wait(min(1, max(0, end - time.monotonic())))

    def request(self, command, pattern, timeout=30):
        checkpoint = self.sequence
        self.send(command)
        return self.wait(pattern, checkpoint, timeout)

    def close(self):
        started = time.monotonic()
        graceful = self.process.poll() is None
        try:
            if graceful:
                self.send("stop")
            self.process.wait(timeout=30)
        except (BrokenPipeError, subprocess.TimeoutExpired):
            graceful = False
            if self.bedrock and self.bedrock.pid != self.process.pid:
                try:
                    self.bedrock.kill()
                except psutil.NoSuchProcess:
                    pass
            self.process.kill()
            self.process.wait(timeout=10)
        finally:
            self.process.stdin.close()
            self.reader.join(timeout=10)
        return {"graceful_shutdown": graceful and self.process.returncode == 0,
                "shutdown_s": time.monotonic() - started, "exit_code": self.process.returncode}


def pack_pattern(channel, phase):
    matcher = MARKER.pattern.replace("(\\w+)", f"({re.escape(channel)})").replace(
        "(started|marked|stopped|expired)", f"({phase})")
    return matcher


def pack_counters(match):
    return dict(zip(("calls", "results", "failures", "checksum", "live_entities", "pending"),
                    map(int, match.groups()[2:])))


def wait_for_spawn_fixture(server):
    readable = (r"Successfully found the block at 8,64,8\.|The block at 8,64,8 is .*\(expected: .*\)")
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        result = server.request("testforblock 8 64 8 air",
                                readable + "|Cannot test for block outside of the world|Unknown command",
                                timeout=5)
        if re.search(readable, result[0]):
            return
        if "Unknown command" in result[0]:
            break
        time.sleep(.25)
    raise RuntimeError("Spawn fixture block was not readable")


def pack_event(server, channel, command, phase):
    return pack_counters(server.request(f"scriptevent eobench:{channel} {command}", pack_pattern(channel, phase)))


def pack_events(server, commands, phase, batch):
    if not batch:
        return {channel: pack_event(server, channel, command, phase) for channel, command in commands}
    counters = {}
    # Bedrock dropped commands when more than 15 were queued together in the Windows test.
    batch_size = 10
    for offset in range(0, len(commands), batch_size):
        group = commands[offset:offset + batch_size]
        checkpoint = server.sequence
        for channel, command in group:
            server.send(f"scriptevent eobench:{channel} {command}")
        for channel, _ in group:
            counters[channel] = pack_counters(server.wait(pack_pattern(channel, phase), checkpoint))
    return counters


def cpu_seconds(process):
    ticks = process.cpu_times()
    return ticks.user + ticks.system


def bedrock_process(server, binary):
    root = psutil.Process(server.process.pid)
    paths = [root] + root.children(recursive=True)
    for process in paths:
        try:
            if Path(process.exe()).resolve() == binary.resolve():
                return process
        except (psutil.AccessDenied, psutil.NoSuchProcess):
            continue
    raise RuntimeError("Could not identify the Bedrock process in the owned launcher tree")


def measure(server, process, variant, seconds, interval, trigger=None, complete=None,
            track_chunks=False, before_sample=None, stress_limits=False):
    rows = []
    start = time.monotonic()
    first_cpu = cpu_seconds(process)
    initial_threads = {thread.id: thread.user_time + thread.system_time for thread in process.threads()}
    deadline = start + seconds
    while time.monotonic() < deadline:
        if before_sample:
            before_sample(time.monotonic() - start)
        tps = mspt = chunks = None
        if variant != "A":
            status_checkpoint = server.sequence
            status = server.request("status", STATUS)
            tps, mspt = map(float, status.groups())
            if track_chunks:
                match = server.wait(r'- Dimension "Overworld": (\d+) loaded chunks', status_checkpoint)
                chunks = int(match[1])
        now = time.monotonic()
        memory = process.memory_info()
        io = process.io_counters()
        rows.append({"elapsed_s": now - start, "tps": tps, "mspt": mspt,
                     "cpu_time_s": cpu_seconds(process), "resident_bytes": memory.rss,
                     "private_bytes": getattr(memory, "private", None),
                     "virtual_address_bytes": memory.vms if os.name == "posix" else None,
                     "peak_resident_bytes": getattr(memory, "peak_wset", None),
                     "read_transfer_bytes": io.read_bytes, "write_transfer_bytes": io.write_bytes,
                     "threads": process.num_threads()})
        if track_chunks:
            rows[-1]["overworld_loaded_chunks"] = chunks
        if stress_limits:
            reason = None
            if memory.rss > 3 * 1024**3:
                reason = "resident memory exceeded 3 GiB"
            elif shutil.disk_usage(Path.cwd()).free < 3 * 1024**3:
                reason = "free disk space fell below 3 GiB"
            elif variant != "A" and len(rows) >= 3 and all(row["tps"] < 18 or row["mspt"] >= 50 for row in rows[-3:]):
                reason = "three consecutive TPS/MSPT samples crossed the limit"
            rows[-1]["safety_stop"] = reason
            if reason:
                break
        if trigger:
            trigger(mspt, now - start)
        due = min(deadline, start + len(rows) * interval)
        if complete:
            while time.monotonic() < due and not complete():
                time.sleep(min(.1, max(0, due - time.monotonic())))
            if complete():
                break
        else:
            time.sleep(max(0, due - time.monotonic()))
    duration = time.monotonic() - start
    thread_cpu = sorted(({"tid": thread.id, "cpu_s_delta": thread.user_time + thread.system_time - initial_threads[thread.id]}
                         for thread in process.threads() if thread.id in initial_threads),
                        key=lambda row: -row["cpu_s_delta"])[:32]
    return rows, duration, 100 * (cpu_seconds(process) - first_cpu) / duration, thread_cpu


def trial(options, directory, variant, scenario, port):
    executable = "bedrock_server.exe" if os.name == "nt" else "bedrock_server"
    expected_build, expected_digest = PINNED_RUNTIME_PROFILES[options.bds_version][os.name]
    runtime_digest = sha256(options.runtime / executable)
    if runtime_digest != expected_digest:
        raise ValueError("Benchmark runtime executable differs from the pinned BDS binary")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("0.0.0.0", port))
    folder = directory / "server"
    props, packs = stage(options, folder, variant, scenario, port, executable)
    optimizer_digest = sha256(folder / "plugins" / OPTIMIZER_FILENAME) if variant in OPTIMIZER else None
    env = os.environ.copy()
    env["PYTHONUNBUFFERED"] = "1"
    if os.name != "nt":
        env["LD_LIBRARY_PATH"] = str(folder) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    command = [str(folder / executable)] if variant == "A" else [
        sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]
    t0 = time.monotonic()
    server = Server(command, folder, directory / "server.log", env)
    try:
        runtime = server.wait(rf"Version: ({re.escape(options.bds_version)})\b", timeout=120).group(1)
        build = server.wait(r"Build ID: (\d+)").group(1)
        if build != expected_build:
            raise RuntimeError("Running BDS build differs from the pinned benchmark build")
        server.wait(r"Server started\.", timeout=120)
        startup = time.monotonic() - t0
        server.bedrock = bedrock_process(server, folder / executable)
        telemetry_enabled = variant in OPTIMIZER and (variant == "C" or not options.monitoring_off)
        recording = telemetry_enabled and not options.no_recording
        if variant in OPTIMIZER:
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled")
            server.request("eo status", r"Safe profile \| active modules 0 \| telemetry " + ("active" if telemetry_enabled else "disabled"))
        if spark_enabled(variant):
            server.wait(r"Enabling spark v0\.6\.3\b")
        if scenario.get("clear_tick_areas"):
            server.send("tickingarea remove_all")
        if not scenario.get("prepare_during_measurement"):
            for command in scenario.get("prepare", []):
                server.send(command)
        if scenario.get("ticking_area"):
            try:
                if options.world_template:
                    server.request("tickingarea remove eo_bench",
                                   r"Removed ticking area|No ticking areas named eo_bench exist")
                server.request("tickingarea add circle 0 64 0 2 eo_bench true", "Added ticking area")
                wait_for_spawn_fixture(server)
            except RuntimeError as error:
                write_json(directory / "setup-failure.json", {"stage": "spawn_fixture", "reason": str(error)})
                raise
        if scenario.get("obstacles"):
            server.request("fill -8 98 -8 24 98 24 stone", "blocks filled|Successfully filled")
            server.request("fill 8 99 -8 8 101 15 stone", "blocks filled|Successfully filled")
        if scenario.get("distributed"):
            for x, z in ((32, 0), (-32, 0), (0, 32), (0, -32)):
                server.request(f"tickingarea add circle {x} 64 {z} 1 eo_dist_{x}_{z} true", "Added ticking area")
        if scenario.get("entities"):
            for number in range(scenario["entities"]):
                # Await completion to keep the console input queue bounded during setup.
                x, z = number % 16, (number // 16) % 16
                if scenario.get("distributed"):
                    dx, dz = ((32, 0), (-32, 0), (0, 32), (0, -32))[number % 4]
                    x, z = x + dx, z + dz
                # The first summon can race world preload on slower hosts.
                for attempt in range(40 if number == 0 else 3):
                    response = server.request(f"summon chicken {x} 150 {z}",
                                              r"Object successfully summoned|Unable to summon object")
                    if response[0] == "Object successfully summoned":
                        break
                    time.sleep(.25)
                else:
                    raise RuntimeError(f"Unable to prepare entity {number + 1}")
        affinity = None
        if options.cpu_affinity is not None:
            allowed = server.bedrock.cpu_affinity()
            if not set(options.cpu_affinity).issubset(allowed):
                raise RuntimeError(f"Requested CPU affinity is outside the process allowance {allowed}")
            server.bedrock.cpu_affinity(options.cpu_affinity)
            affinity = sorted(server.bedrock.cpu_affinity())
            if affinity != sorted(options.cpu_affinity):
                raise RuntimeError("OS did not apply the requested CPU affinity")
        active = list(zip(packs, distribute(len(packs), scenario.get("weight", 1), options.fixed_work)))
        # Batch markers to keep the per-pack measurement windows aligned.
        batch_events = scenario.get("mode") in (*SCRIPT_MODES, "script-computation", "dimension-repeated",
                                                   "dimension-reused") and len(active) > 1
        channels = [pack["channel"] for pack, _ in active]
        start_commands = []
        for index, (pack, weight) in enumerate(active):
            if scenario.get("pack_modes") and not options.fixed_work:
                weight = max(1, weight - index % 3)
            is_phase4 = any(pack["channel"].startswith(mode.replace("-", "_") + "_") for mode in SCRIPT_MODES)
            start_commands.append((pack["channel"], f"start {weight} {fixture_tick_limit(options) if is_phase4 else 12000}"))
        pack_events(server, start_commands, "started", batch_events)
        stop_commands = [(channel, "stop") for channel in channels]
        mark_commands = [(channel, "mark") for channel in channels]
        time.sleep(options.warmup)
        marks = {}
        if recording:
            server.request("eo benchmark start", r"Benchmark recording started")
        warmup = pack_events(server, stop_commands, "stopped", batch_events) if options.work_ticks else {}
        region_waves = []

        def cycle_regions(elapsed):
            wave = len(region_waves)
            if elapsed < wave * scenario["region_cycle_s"]:
                return
            areas = scenario["region_cycle_areas"]
            if wave:
                for index in range(areas):
                    server.request(f"tickingarea remove eo_cycle_{index}", "Removed ticking area")
            centres = []
            for index in range(areas):
                x, z = 1024 + wave * 128, 1024 + index * 128
                server.request(f"tickingarea add circle {x} 64 {z} 1 eo_cycle_{index} true", "Added ticking area")
                centres.append((x, z))
            region_waves.append({"elapsed_s": elapsed, "centres": centres})

        advisor_checks = []

        def before_sample(elapsed):
            if "region_cycle_s" in scenario:
                cycle_regions(elapsed)
            if options.advisor_interval and elapsed >= (len(advisor_checks) + 1) * options.advisor_interval:
                match = server.request("eo advisor analyze", r"Advisor (collecting|observed|stale_or_unavailable)")
                advisor_checks.append({"elapsed_s": elapsed, "state": match[1]})

        captures = []
        triggered = None
        with ExitStack() as stack:
            def start_capture(mspt, elapsed):
                nonlocal captures, triggered
                if triggered is None and mspt is not None and mspt >= options.trigger_mspt:
                    triggered = {"source": "sampled_mspt", "elapsed_s": elapsed, "mspt": mspt,
                                 "capture": "post_trigger", "retrospective": False}
                    captures = stack.enter_context(capture(server, folder, directory, variant, options))
            if not options.trigger_mspt:
                captures = stack.enter_context(capture(server, folder, directory, variant, options))
            ends = {}
            if options.work_ticks:
                checkpoint = server.sequence
                patterns = {pack["channel"]: re.compile(pack_pattern(pack["channel"], "expired")) for pack, _ in active}
                commands = [(pack["channel"], f"start {weight} {options.work_ticks}") for pack, weight in active]
                marks = pack_events(server, commands, "started", batch_events)

                def complete():
                    with server.condition:
                        for index, line in server.records:
                            if index <= checkpoint:
                                continue
                            for channel, pattern in patterns.items():
                                if channel not in ends and (match := pattern.search(line)):
                                    ends[channel] = pack_counters(match)
                    return len(ends) == len(patterns)
            else:
                complete = None
                marks = pack_events(server, mark_commands, "marked", batch_events)
                warmup = marks
            # Marks acknowledge the preceding batch before chunk requests enter the console queue.
            if scenario.get("prepare_during_measurement"):
                for command in scenario["prepare"]:
                    server.send(command)
            rows, duration, cpu, thread_cpu = measure(server, server.bedrock, variant, options.duration, options.interval,
                                                       start_capture if options.trigger_mspt else None, complete,
                                                       track_chunks=options.scenario.startswith("world-"),
                                                       before_sample=before_sample if options.advisor_interval or
                                                       "region_cycle_s" in scenario else None,
                                                       stress_limits=options.stress_limits)
            if complete is None:
                ends = pack_events(server, mark_commands, "marked", batch_events)
            elif not complete():
                raise RuntimeError("Fixed-work trial timed out before every pack completed")
        totals = {}
        post_measurement = pack_events(server, stop_commands, "stopped", batch_events) if not options.work_ticks else ends
        for channel in channels:
            measured = ends[channel]
            totals[channel] = {key: measured[key] - marks[channel][key] for key in ("calls", "results", "failures")}
            totals[channel].update({key: measured[key] for key in ("checksum", "live_entities", "pending")})
            totals[channel]["live_entities_at_start"] = marks[channel]["live_entities"]
        report = None
        if recording:
            server.request("eo benchmark stop", "Report queued:")
            identifier = server.wait(r"Report ready: (benchmark-[\d-]+)").group(1)
            report = next((folder / "plugins").glob(f"*/reports/{identifier}/report.json"))
            shutil.copytree(report.parent, directory / "optimizer")
            report = json.loads(report.read_text())
        recovery = None
        if options.recovery_seconds:
            recovery_rows, _, _, _ = measure(server, server.bedrock, variant, options.recovery_seconds, options.interval)
            recovery = [{"elapsed_s": row["elapsed_s"], "tps": row["tps"], "mspt": row["mspt"]}
                        for row in recovery_rows]
    finally:
        shutdown = server.close()
    if not shutdown["graceful_shutdown"]:
        raise RuntimeError(f"Server did not shut down cleanly in {directory.name}")
    phase_failures = {"warmup": sum(row["failures"] for row in warmup.values()),
                      "measurement": sum(row["failures"] for row in totals.values()),
                      "after_measurement": sum(post_measurement[k]["failures"] - ends[k]["failures"] for k in ends),
                      "pending_at_measurement_end": sum(row["pending"] for row in totals.values())}
    write_json(directory / "workload-phases.json", phase_failures)
    if not options.stress_limits and (phase_failures["measurement"] or phase_failures["after_measurement"]):
        raise RuntimeError(f"Workload recorded failures: {phase_failures}")
    tps = [row["tps"] for row in rows if row["tps"] is not None]
    mspt = [row["mspt"] for row in rows if row["mspt"] is not None]
    observed_dimensions = {}
    if variant != "A":
        with server.condition:
            for _, line in server.records:
                matched = DIMENSION.search(line)
                if matched:
                    observed_dimensions[matched[1]] = {"loaded_chunks": int(matched[2]), "entities": int(matched[3])}
    result = {
        "variant": variant, "scenario": options.scenario, "bedrock": runtime, "build_id": build,
        "bedrock_sha256": runtime_digest, "startup_s": startup, **shutdown,
        "applied_cpu_affinity": affinity,
        "endstone": importlib.metadata.version("endstone") if variant != "A" else None,
        "optimizer": report["plugin"] if report else None,
        "optimizer_sha256": optimizer_digest,
        "warmup_s": options.warmup, "requested_measurement_s": options.duration, "measurement_s": duration,
        "server_properties": props, "world_state": "template copy" if options.world_template else "new seeded world",
        "packs": packs, "plugin_names": (["optimizer"] if variant in OPTIMIZER else []) + (["spark"] if spark_enabled(variant) else []),
        "profiling": "coarse console status and external process sampling",
        "profiling_config": {"spark": spark_enabled(variant), "script": script_enabled(variant),
            "spark_interval": options.spark_interval if spark_enabled(variant) else None,
            "allocation_sampling": options.allocations if spark_enabled(variant) else None,
            "worker_threads": options.workers if spark_enabled(variant) else None,
            "slow_tick_ms": options.slow_tick_ms if spark_enabled(variant) else None},
        "profiles": captures, "profile_trigger": triggered, "thread_cpu": thread_cpu,
        "monitoring": {"enabled": telemetry_enabled,
                       "recorded": recording, "adaptive": variant in OPTIMIZER[1:] and options.adaptive,
                       "entity_analysis": variant in OPTIMIZER[1:] and options.entity_analysis,
                       "incidents": variant in OPTIMIZER[1:] and options.incidents},
        "advisor_checks": advisor_checks,
        "measurement_type": "fixed_work" if options.work_ticks else "fixed_duration_throughput",
        "work_ticks_per_pack": options.work_ticks,
        "resident_bytes_final": rows[-1]["resident_bytes"], "resident_bytes_peak_sample": max(row["resident_bytes"] for row in rows),
        "pack_count_mode": "fixed script calls/tick" if options.fixed_work else "scaled script calls/tick",
        "workload": totals, "workload_phases": phase_failures, "player_count": 0,
        "entity_count": sum(row["entities"] for row in observed_dimensions.values()) if observed_dimensions else None,
        "final_sampled_dimensions": observed_dimensions, "cpu_percent_one_core": cpu,
        "resident_bytes_mean": statistics.mean(row["resident_bytes"] for row in rows),
        "sampled_tps_mean": statistics.mean(tps) if tps else None, "sampled_tps_min": min(tps) if tps else None,
        "safety_stop": rows[-1].get("safety_stop"),
        "sampled_mspt_mean": statistics.mean(mspt) if mspt else None,
        "sampled_mspt_median": statistics.median(mspt) if mspt else None,
        "individual_tick_statistics": None,
        "optimizer_callback_us": report["callback_us"] if report else None,
        "entity_observations": report.get("entity_observations") if report else None,
        "optimization": report.get("optimization") if report else None,
    }
    chunk_rows = [row for row in rows if row.get("overworld_loaded_chunks") is not None]
    if chunk_rows:
        result["world_load"] = {"first_observed_1400_chunks_s": next(
            (row["elapsed_s"] for row in chunk_rows if row["overworld_loaded_chunks"] >= 1400), None),
            "peak_sampled_overworld_chunks": max(row["overworld_loaded_chunks"] for row in chunk_rows)}
    if region_waves:
        result["world_region_waves"] = region_waves
    if recovery is not None:
        result["recovery_samples"] = recovery
    with (directory / "samples.csv").open("w", newline="", encoding="utf-8") as file:
        writer = csv.DictWriter(file, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)
    write_json(directory / "trial.json", result)
    return result


def summary(trials):
    metrics = ("sampled_tps_mean", "sampled_tps_min", "sampled_mspt_mean", "sampled_mspt_median",
               "cpu_percent_one_core", "resident_bytes_mean", "startup_s")
    groups = {}
    for variant in dict.fromkeys(row["variant"] for row in trials):
        bucket = [row for row in trials if row["variant"] == variant]
        groups[variant] = {}
        for key in metrics:
            values = [row[key] for row in bucket if row[key] is not None]
            groups[variant][key] = {"median": statistics.median(values), "min": min(values), "max": max(values)} if values else None
    return groups


def equivalent(first, second):
    if not first["workload"] and not second["workload"]:
        return "unknown"
    def counts(trial):
        return {channel: tuple(row[key] for key in ("calls", "results", "failures"))
                for channel, row in trial["workload"].items()}
    return "yes (captured counters)" if counts(first) == counts(second) else "no"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--bds-version", choices=PINNED_RUNTIME_PROFILES, default=BDS_VERSION)
    parser.add_argument("--loopback", action="store_true", help="Bind the disposable server to localhost")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--plugin", type=Path)
    parser.add_argument("--phase1-plugin", type=Path)
    parser.add_argument("--phase2-plugin", type=Path, help="Use the published Phase 2 binary as variant C")
    parser.add_argument("--phase3-plugin", type=Path, help="Use the published Phase 3 binary as variant C")
    parser.add_argument("--baseline-plugin", type=Path, help="Use a current-schema optimizer binary as variant C")
    parser.add_argument("--entity-analysis", action="store_true")
    parser.add_argument("--adaptive", action="store_true", help="Allow the controller to defer optional entity scans")
    parser.add_argument("--advisor-interval", type=int, default=0,
                        help="Run explicit advisor analyses every N seconds during sampling")
    parser.add_argument("--no-recording", action="store_true", help="Leave telemetry active without collecting a benchmark report")
    parser.add_argument("--shadow-entities", action="store_true")
    parser.add_argument("--spark-plugin", type=Path)
    parser.add_argument("--spark-interval", type=int, choices=(1, 2, 4, 10), default=4)
    parser.add_argument("--allocation-interval", type=int, default=524287)
    parser.add_argument("--allocations", action="store_true")
    parser.add_argument("--workers", action="store_true")
    parser.add_argument("--slow-tick-ms", type=int)
    parser.add_argument("--extended", action="store_true")
    parser.add_argument("--incidents", action="store_true")
    parser.add_argument("--monitoring-off", action="store_true")
    parser.add_argument("--trigger-mspt", type=float, help="Start at most one post-trigger local capture per trial")
    parser.add_argument("--scenario", choices=SCENARIOS, default="idle")
    parser.add_argument("--variants", nargs="+", choices=("A", "B", "C", "D", "E", "F", "G"), default=["B", "C"])
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--warmup", type=float, default=60)
    parser.add_argument("--duration", type=int, default=120)
    parser.add_argument("--interval", type=float, default=5)
    parser.add_argument("--stress-limits", action="store_true",
                        help="Stop measurement at sustained saturation or the memory/disk guard")
    parser.add_argument("--recovery-seconds", type=int, default=0,
                        help="Sample Endstone TPS/MSPT after stopping the workload and its recording")
    parser.add_argument("--seed", type=int, default=4310926)
    parser.add_argument("--official-pack-tool", type=Path, help="Bake staged original fixtures with the verified native Windows toolkit")
    parser.add_argument("--bds-max-threads", type=int, help="Override stock BDS max-threads in the isolated trial")
    parser.add_argument("--cpu-affinity", type=int, nargs="+", help="Constrain the staged Windows Bedrock process after fixture setup")
    parser.add_argument("--port", type=int, default=31000)
    parser.add_argument("--packs", type=int)
    parser.add_argument("--fixed-work", action="store_true", help="Split per-tick weight across active packs")
    parser.add_argument("--work-ticks", type=int, help="Use a fixed number of executed callbacks per active pack")
    parser.add_argument("--weight", type=int)
    parser.add_argument("--entities", type=int, choices=(0, 50, 100, 250, 500, 1000, 2000))
    parser.add_argument("--compiler", default="unrecorded")
    parser.add_argument("--world-template", type=Path)
    options = parser.parse_args()
    if options.bds_max_threads is not None and not 0 <= options.bds_max_threads <= 256:
        parser.error("BDS max-threads must be 0–256")
    if options.cpu_affinity is not None and (len(set(options.cpu_affinity)) != len(options.cpu_affinity) or
            min(options.cpu_affinity) < 0 or os.name != "nt" or not hasattr(psutil.Process, "cpu_affinity")):
        parser.error("Process-wide affinity experiments require Windows and distinct, nonnegative logical CPU IDs")
    options.runtime = options.runtime.resolve(strict=True)
    options.out = options.out.resolve()
    if options.runtime == options.out or options.runtime in options.out.parents:
        parser.error("Output must be outside the upstream runtime directory")
    for variant in options.variants:
        binary = optimizer_binary(options, variant)
        if variant in OPTIMIZER and (not binary or not binary.is_file()):
            parser.error(f"{variant} requires the compiled optimizer plugin")
        if spark_enabled(variant) and (not options.spark_plugin or not options.spark_plugin.is_file()):
            parser.error(f"{variant} requires a separate Spark plugin")
    if options.official_pack_tool:
        if os.name != "nt":
            parser.error("The official baker is Windows-only")
        options.official_pack_tool = options.official_pack_tool.resolve(strict=True)
    if not 4096 <= options.allocation_interval <= 1_000_000_000 or (
            options.slow_tick_ms is not None and not 1 <= options.slow_tick_ms <= 1000):
        parser.error("Invalid profiling interval or slow-tick threshold")
    if options.trigger_mspt is not None and (not 0 < options.trigger_mspt <= 1000 or
                                              not all(spark_enabled(v) or script_enabled(v) for v in options.variants)):
        parser.error("Incident trigger requires a profiler variant and a positive finite threshold")
    if options.duration > 300 and any(spark_enabled(v) or script_enabled(v) for v in options.variants):
        parser.error("Profile capture trials are capped at 300 seconds")
    if options.allocations and (options.workers or options.slow_tick_ms):
        parser.error("Allocation capture cannot combine with thread or slow-tick filters")
    if options.advisor_interval and (not 1 <= options.advisor_interval < options.duration or options.monitoring_off or
                                     any(variant not in OPTIMIZER[1:] for variant in options.variants)):
        parser.error("Advisor sampling requires current optimizer variants with monitoring enabled and a shorter interval")
    if options.adaptive and not options.entity_analysis:
        parser.error("--adaptive requires --entity-analysis")
    if options.shadow_entities and not options.entity_analysis:
        parser.error("--shadow-entities requires --entity-analysis")
    scenario = SCENARIOS[options.scenario].copy()
    options.packs = options.packs if options.packs is not None else int("mode" in scenario)
    if options.weight is not None:
        scenario["weight"] = options.weight
    if options.entities is not None:
        scenario["entities"] = options.entities
    limit = {"custom-entity-ai": 250, "entity-lifecycle": 8}.get(scenario.get("mode"), 64)
    weight = scenario.get("weight", 1)
    per_pack_weight = (weight + options.packs - 1) // options.packs if options.fixed_work and options.packs > 0 else weight
    if not (1 <= options.repeats <= 20 and 0 <= options.warmup <= 180 and 1 <= options.duration <= 14400
            and options.interval >= 1 and 0 <= options.packs <= MAX_PACKS and 1 <= per_pack_weight <= limit
            and 1024 <= options.port and options.port + 2 * options.repeats * len(options.variants) <= 65535):
        parser.error("Repeat count, timing, pack count, weight or port outside bounds")
    multi_pack_fixed = (scenario.get("mode") in ("script-entity", "dimension-repeated", "dimension-reused") or
                        (options.fixed_work and scenario.get("mode") == "script-dimension"))
    if options.duration > 3600 and any(mode not in SCRIPT_MODES for mode in scenario.get("pack_modes", [scenario.get("mode")])):
        parser.error("Extended duration requires stable Script API benchmark fixtures")
    if options.stress_limits and ("A" in options.variants or options.work_ticks is not None):
        parser.error("Stress limits require an Endstone throughput trial")
    if options.work_ticks is not None and (not 1 <= options.work_ticks <= 2400 or not options.packs
                                           or options.trigger_mspt or (options.packs != 1 and not multi_pack_fixed)
                                           or scenario.get("pack_modes") or scenario.get("mode") in
                                           ("scheduler-stress", "custom-entity-ai", "mixed-workload")):
        parser.error("Use 1–2400 fixed callbacks with one bounded pack or a supported multi-pack fixture, and no auto trigger")
    if not 0 <= options.recovery_seconds <= 60 or (options.recovery_seconds and (
            not options.packs or options.work_ticks or "A" in options.variants
            or options.interval > options.recovery_seconds)):
        parser.error("Recovery requires an Endstone throughput workload and 1–60 seconds of post-stop sampling")
    if options.packs and not scenario.get("mode"):
        parser.error("This scenario has no scripted pack")
    if scenario.get("template_required") and not options.world_template:
        parser.error("This scenario needs a pregenerated world template")
    if options.world_template:
        options.world_template = options.world_template.resolve(strict=True)
        if options.world_template in options.out.parents:
            parser.error("Output must be outside the world template")
    options.out.mkdir(parents=True, exist_ok=False)
    environment = {"cpu_model": cpu_model(), "physical_cores": psutil.cpu_count(logical=False),
                   "logical_cores": psutil.cpu_count(), "ram_bytes": psutil.virtual_memory().total,
                   "os": platform.platform(), "compiler": options.compiler, "scenario_settings": scenario}
    write_json(options.out / "environment.json", environment)
    results = []
    comparisons = []
    for repeat in range(1, options.repeats + 1):
        variant_order = options.variants if repeat % 2 else reversed(options.variants)
        group = {}
        for variant in variant_order:
            directory = options.out / f"{repeat:02}-{variant}"
            directory.mkdir()
            entry = trial(options, directory, variant, scenario, options.port + 2 * len(results))
            results.append(entry)
            group[variant] = entry
            print(f"Trial {repeat} {variant} finished | sampled MSPT {entry['sampled_mspt_mean']} | "
                  f"CPU one-core % {entry['cpu_percent_one_core']:.2f}", flush=True)
        baseline = options.variants[0]
        for variant in options.variants[1:]:
            first, second = group[baseline], group[variant]
            differences = {key: second[key] - first[key] for key in
                           ("sampled_mspt_mean", "cpu_percent_one_core", "resident_bytes_mean")
                           if first[key] is not None and second[key] is not None}
            comparisons.append({"repeat": repeat, "baseline": baseline, "variant": variant,
                "measurement_type": first["measurement_type"], "equivalent_work": equivalent(first, second),
                "differences": differences, "completed_calls_per_s": [
                    sum(p["calls"] for p in row["workload"].values()) / row["measurement_s"] for row in (first, second)]})
    groups = summary(results)
    write_json(options.out / "results.json", {"environment": environment, "trials": results,
                                              "summary": groups, "comparisons": comparisons})
    rows = ["# Benchmark summary", "", f"Scenario: {options.scenario}", "",
            "Metrics are sampled telemetry and process measurements.", "",
            "| Variant | Sampled mean MSPT median | CPU % of one core median | Mean RSS bytes median |",
            "| --- | ---: | ---: | ---: |"]
    for variant, metrics in groups.items():
        selected = [metrics[key] for key in ("sampled_mspt_mean", "cpu_percent_one_core", "resident_bytes_mean")]
        values = ["unavailable" if item is None else f"{item['median']:.3f}" for item in selected]
        rows.append("| " + " | ".join([variant] + values) + " |")
    for pair in comparisons:
        rows.append(f"\n- Pair {pair['repeat']} equivalent work: {pair['equivalent_work']}.")
    (options.out / "summary.md").write_text("\n".join(rows) + "\n", encoding="utf-8")
    print(f"Results saved to {options.out.name}", flush=True)


if __name__ == "__main__":
    main()
