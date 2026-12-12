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
from pathlib import Path

import psutil
from packs import ROOT, distribute, generate

SCENARIOS = json.loads((ROOT / "scenarios/phase1.json").read_text())
STATUS = re.compile(r"Current TPS: ([\d.]+) .*? MSPT: ([\d.]+)ms")
MARKER = re.compile(r"EO_BENCH (\w+) (started|marked|stopped|expired) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)")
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


def stage(options, destination, variant, scenario, port, executable):
    upstream = {"behavior_packs", "data", "definitions", "resource_packs", "world_templates",
                "version.txt", "profanity_filter.wlist", executable}
    shutil.copytree(options.runtime, destination, ignore=lambda folder, names:
                    [] if Path(folder) != options.runtime else [name for name in names if name not in upstream])
    props = properties(port, options.seed)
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
        for index in range(1, options.packs + 1):
            packs.append(generate(scenario["mode"], index, destination / "behavior_packs"))
        (destination / "config/default").mkdir(parents=True)
        write_json(destination / "config/default/permissions.json", {"allowed_modules": ["@minecraft/server"]})
        write_json(world / "world_behavior_packs.json",
                   [{key: pack[key] for key in ("pack_id", "version")} for pack in packs])
    if variant == "C":
        plugins = destination / "plugins"
        plugins.mkdir()
        shutil.copy2(options.plugin, plugins / options.plugin.name)
        # The data directory spelling comes from Endstone's native plugin loader.
        data = plugins / "optimizer"
        data.mkdir()
        cfg = json.loads((ROOT.parent / "config/config.json").read_text())
        cfg["benchmark"]["enabled"] = True
        cfg["diagnostics"]["enabled"] = False
        cfg["telemetry"]["history_capacity"] = max(16, options.duration * 2 + 30)
        write_json(data / "config.json", cfg)
    if variant != "A":
        metrics = destination / "plugins/bstats"
        metrics.mkdir(parents=True, exist_ok=True)
        (metrics / "config.toml").write_text("enabled = false\n", encoding="utf-8")
        (destination / "endstone.toml").write_text('[network]\nipv6 = false\n',
                                                  encoding="utf-8")
    return props, packs


class Server:
    def __init__(self, command, folder, log, env):
        self.log = log
        self.records = deque(maxlen=4096)
        self.condition = threading.Condition()
        self.sequence = 0
        self.bedrock = None
        self.process = subprocess.Popen(command, cwd=folder, env=env, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        text=True, encoding="utf-8", errors="replace", bufsize=1)
        self.reader = threading.Thread(target=self.read)
        self.reader.start()

    def read(self):
        with self.process.stdout, self.log.open("w", encoding="utf-8") as log:
            for raw in self.process.stdout:
                line = ANSI.sub("", raw).rstrip()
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


def pack_event(server, channel, command, phase):
    matcher = MARKER.pattern.replace("(\\w+)", f"({re.escape(channel)})").replace(
        "(started|marked|stopped|expired)", f"({phase})")
    match = server.request(f"scriptevent eobench:{channel} {command}", matcher)
    return dict(zip(("calls", "results", "failures", "checksum", "live_entities", "pending"),
                    map(int, match.groups()[2:])))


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


def measure(server, process, variant, seconds, interval):
    rows = []
    start = time.monotonic()
    first_cpu = cpu_seconds(process)
    deadline = start + seconds
    while time.monotonic() < deadline:
        tps = mspt = None
        if variant != "A":
            status = server.request("status", STATUS)
            tps, mspt = map(float, status.groups())
        now = time.monotonic()
        rows.append({"elapsed_s": now - start, "tps": tps, "mspt": mspt,
                     "cpu_time_s": cpu_seconds(process), "resident_bytes": process.memory_info().rss})
        time.sleep(max(0, min(deadline, start + len(rows) * interval) - time.monotonic()))
    duration = time.monotonic() - start
    return rows, duration, 100 * (cpu_seconds(process) - first_cpu) / duration


def trial(options, directory, variant, scenario, port):
    executable = "bedrock_server.exe" if os.name == "nt" else "bedrock_server"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("0.0.0.0", port))
    folder = directory / "server"
    props, packs = stage(options, folder, variant, scenario, port, executable)
    env = os.environ.copy()
    env["PYTHONUNBUFFERED"] = "1"
    if os.name != "nt":
        env["LD_LIBRARY_PATH"] = str(folder) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    command = [str(folder / executable)] if variant == "A" else [
        sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]
    t0 = time.monotonic()
    server = Server(command, folder, directory / "server.log", env)
    try:
        runtime = server.wait(r"Version: (1\.26\.65\.1)\b", timeout=120).group(1)
        build = server.wait(r"Build ID: (\d+)").group(1)
        server.wait(r"Server started\.", timeout=120)
        startup = time.monotonic() - t0
        server.bedrock = bedrock_process(server, folder / executable)
        if variant == "C":
            server.wait(r"\[CORE-001\] Endstone Optimizer enabled")
            server.request("eo status", r"Safe profile \| active modules 0 \| telemetry active")
        if not scenario.get("prepare_during_measurement"):
            for command in scenario.get("prepare", []):
                server.send(command)
        if scenario.get("ticking_area"):
            server.send("tickingarea add circle 0 64 0 2 eo_bench true")
            time.sleep(2)
        if scenario.get("entities"):
            for number in range(scenario["entities"]):
                # Await completion to keep the console input queue bounded during setup.
                x, z = number % 16, (number // 16) % 16
                for attempt in range(3):
                    response = server.request(f"summon chicken {x} 150 {z}",
                                              r"Object successfully summoned|Unable to summon object")
                    if response[0] == "Object successfully summoned":
                        break
                    time.sleep(.25)
                else:
                    raise RuntimeError(f"Unable to prepare entity {number + 1}")
        active = list(zip(packs, distribute(len(packs), scenario.get("weight", 1), options.fixed_work)))
        for pack, weight in active:
            pack_event(server, pack["channel"], f"start {weight} 12000", "started")
        time.sleep(options.warmup)
        marks = {pack["channel"]: pack_event(server, pack["channel"], "mark", "marked") for pack, _ in active}
        if variant == "C":
            server.request("eo benchmark start", r"Benchmark recording started")
        if scenario.get("prepare_during_measurement"):
            for command in scenario["prepare"]:
                server.send(command)
        rows, duration, cpu = measure(server, server.bedrock, variant, options.duration, options.interval)
        totals = {}
        for pack, _ in active:
            channel = pack["channel"]
            stopped = pack_event(server, channel, "stop", "stopped")
            totals[channel] = {key: stopped[key] - marks[channel][key] for key in ("calls", "results", "failures")}
            totals[channel].update({key: stopped[key] for key in ("checksum", "live_entities", "pending")})
        report = None
        if variant == "C":
            server.request("eo benchmark stop", "Report queued:")
            identifier = server.wait(r"Report ready: (benchmark-[\d-]+)").group(1)
            report = next((folder / "plugins").glob(f"*/reports/{identifier}/report.json"))
            shutil.copytree(report.parent, directory / "optimizer")
            report = json.loads(report.read_text())
    finally:
        shutdown = server.close()
    if not shutdown["graceful_shutdown"]:
        raise RuntimeError(f"Server did not shut down cleanly in {directory.name}")
    if any(pack["failures"] for pack in totals.values()):
        raise RuntimeError(f"Workload recorded failures: {totals}")
    tps = [row["tps"] for row in rows if row["tps"] is not None]
    mspt = [row["mspt"] for row in rows if row["mspt"] is not None]
    result = {
        "variant": variant, "scenario": options.scenario, "bedrock": runtime, "build_id": build,
        "bedrock_sha256": sha256(folder / executable), "startup_s": startup, **shutdown,
        "endstone": importlib.metadata.version("endstone") if variant != "A" else None,
        "optimizer": report["plugin"] if report else None,
        "optimizer_sha256": sha256(options.plugin) if variant == "C" else None,
        "warmup_s": options.warmup, "requested_measurement_s": options.duration, "measurement_s": duration,
        "server_properties": props, "world_state": "template copy" if options.world_template else "new seeded world",
        "packs": packs, "plugin_names": ["optimizer"] if variant == "C" else [],
        "profiling": "coarse console status and external process sampling; native profiler off",
        "pack_count_mode": "fixed script calls/tick" if options.fixed_work else "scaled script calls/tick",
        "workload": totals, "player_count": 0, "entity_count": None, "cpu_percent_one_core": cpu,
        "resident_bytes_mean": statistics.mean(row["resident_bytes"] for row in rows),
        "sampled_tps_mean": statistics.mean(tps) if tps else None, "sampled_tps_min": min(tps) if tps else None,
        "sampled_mspt_mean": statistics.mean(mspt) if mspt else None,
        "sampled_mspt_median": statistics.median(mspt) if mspt else None,
        "individual_tick_statistics": None,
        "optimizer_callback_us": report["callback_us"] if report else None,
    }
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
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--plugin", type=Path)
    parser.add_argument("--scenario", choices=SCENARIOS, default="idle")
    parser.add_argument("--variants", nargs="+", choices=("A", "B", "C"), default=["B", "C"])
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--warmup", type=float, default=60)
    parser.add_argument("--duration", type=int, default=120)
    parser.add_argument("--interval", type=float, default=5)
    parser.add_argument("--seed", type=int, default=4310926)
    parser.add_argument("--port", type=int, default=31000)
    parser.add_argument("--packs", type=int)
    parser.add_argument("--fixed-work", action="store_true")
    parser.add_argument("--weight", type=int)
    parser.add_argument("--entities", type=int, choices=(100, 250, 500, 1000))
    parser.add_argument("--compiler", default="unrecorded")
    parser.add_argument("--world-template", type=Path)
    options = parser.parse_args()
    options.runtime = options.runtime.resolve(strict=True)
    options.out = options.out.resolve()
    if options.runtime == options.out or options.runtime in options.out.parents:
        parser.error("Output must be outside the upstream runtime directory")
    if "C" in options.variants and (not options.plugin or not options.plugin.is_file()):
        parser.error("C requires the compiled optimizer plugin")
    scenario = SCENARIOS[options.scenario].copy()
    options.packs = options.packs if options.packs is not None else int("mode" in scenario)
    if options.weight is not None:
        scenario["weight"] = options.weight
    if options.entities is not None:
        scenario["entities"] = options.entities
    limit = 250 if scenario.get("mode") == "custom-entity-ai" else 64
    if not (1 <= options.repeats <= 20 and 0 <= options.warmup <= 180 and 1 <= options.duration <= 300
            and options.interval >= 1 and 0 <= options.packs <= 50 and 1 <= scenario.get("weight", 1) <= limit
            and 1024 <= options.port and options.port + 2 * options.repeats * len(options.variants) <= 65535):
        parser.error("Repeat count, timing, pack count, weight or port outside bounds")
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
        if "B" in group and "C" in group:
            first, second = group["B"], group["C"]
            differences = {key: second[key] - first[key] for key in
                           ("sampled_mspt_mean", "cpu_percent_one_core", "resident_bytes_mean")
                           if first[key] is not None and second[key] is not None}
            comparisons.append({"repeat": repeat, "equivalent_work": equivalent(first, second), "C_minus_B": differences})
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
