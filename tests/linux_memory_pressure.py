
"""Exercise the pinned disposable BDS under an isolated Linux cgroup v2 limit."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
from run import Server, bedrock_process, measure, pack_event, stage, write_json
from startup import BUILD, RUNTIMES, add_workload, observe_regions, provision

MIB = 1024**2


def set_limit(group, filename, value):
    subprocess.run(["sudo", "tee", str(group / filename)], input=f"{value}\n", text=True,
                   stdout=subprocess.DEVNULL, check=True)


def counters(group):
    events = {name: int(value) for name, value in
              (line.split() for line in (group / "memory.events").read_text().splitlines())}
    return {"events": events, "current_bytes": int((group / "memory.current").read_text()),
            "peak_bytes": int((group / "memory.peak").read_text())}


def enter(group, command):
    return ["sudo", "bash", "-ec", 'printf "%s\\n" "$$" > "$1/cgroup.procs"; shift; '
            'exec setpriv --reuid="$SUDO_UID" --regid="$SUDO_GID" --init-groups "$@"',
            "optimizer-fixture", str(group), *command]


def launcher(folder):
    return [sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]


def ready(server, binary):
    server.wait(r"Version: 1\.26\.71\.1\b", timeout=120)
    if server.wait(BUILD.pattern)[1] != "54583820":
        raise RuntimeError("Pressure fixture started an unexpected BDS build")
    server.wait(r"This server is running Endstone version: 0\.11\.18\b")
    server.wait(r"Endstone Optimizer v1\.1\.0-dev\b", timeout=120)
    server.wait(r"\[CORE-001\] Endstone Optimizer enabled", timeout=120)
    server.wait(r"Server started\.")
    server.request("list", r"0/\d+ players online")
    server.bedrock = bedrock_process(server, binary)


def phase(group, result, name, operation, require_pressure=True, headroom_mib=16, soft_limit=None):
    high = soft_limit
    if require_pressure and high is None:
        set_limit(group, "memory.high", "max")
        readings = []
        for _ in range(6):
            readings.append(int((group / "memory.current").read_text()))
            time.sleep(.12)
        high = max(710 * MIB, min(readings) + headroom_mib * MIB)
    if high is not None:
        set_limit(group, "memory.high", high)
    start = counters(group)
    began = time.monotonic()
    try:
        operation()
    finally:
        end = counters(group)
        changes = {k: v - start["events"][k] for k, v in end["events"].items()}
        result[name] = {"elapsed_s": time.monotonic() - began, "events_delta": changes,
                        "memory_high_bytes": high, "current_bytes": end["current_bytes"], "peak_bytes": end["peak_bytes"]}
    if require_pressure and not changes["high"]:
        result.setdefault("unverified_pressure_phases", []).append(name)
    if changes["oom_kill"]:
        raise RuntimeError(f"The cgroup killed a process during {name}")


def verify_report(server, folder):
    seq = server.sequence
    tag = server.request("eo report", r"Report queued: (history-[\d-]+)")[1]
    server.wait(rf"Report ready: {tag}\b", after=seq, timeout=60)
    report = json.loads((folder / "plugins/optimizer/reports" / tag / "report.json").read_text())
    if not report["samples"] or report["optimization"]["acceleration"]["active_profile"] != "safe":
        raise RuntimeError("The pressured report was empty or inconsistent")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--group", required=True, type=Path)
    args = parser.parse_args()
    group = args.group.resolve(strict=True)
    if group.parent != Path("/sys/fs/cgroup") or not group.name.startswith("eo-preview-pressure-"):
        parser.error("Use the disposable group created for this fixture")
    if (group / "cgroup.procs").read_text().strip():
        parser.error("The disposable cgroup must start empty")
    out = args.out.resolve()
    out.mkdir(parents=True)
    bds, archive = RUNTIMES["0.11.18"]
    runtime, binary = provision(out, bds, archive["posix"])
    world = out / "world"
    options = SimpleNamespace(runtime=runtime, plugin=args.plugin.resolve(), seed=4310926, world_template=None,
                              packs=0, duration=30, extended=False, incidents=False, monitoring_off=False)
    stage(options, world, "D", {}, 34910, binary.name)
    with (world / "server.properties").open("a") as properties:
        properties.write("server-ip=127.0.0.1\n")
    channels = {p.get("channel") for p in add_workload(world, 10, entity_stress=True)}
    computation = "script_computation_01"
    if computation not in channels:
        raise RuntimeError("The pressure fixture is missing its computation pack")

    result = {}
    ballast = '''import mmap, time
keep = bytearray(288 * 1024**2)
for i in range(0, len(keep), 4096):
    keep[i] = 1
print("ready", flush=True)
while True:
    size = 48 * 1024**2
    with mmap.mmap(-1, size, flags=mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS) as pulse:
        for i in range(0, size, 4096):
            pulse[i] = 1
        time.sleep(.28)
    time.sleep(.10)
'''
    set_limit(group, "memory.max", 1700 * MIB)
    set_limit(group, "memory.swap.max", 0)
    set_limit(group, "memory.high", 720 * MIB)
    server = reopened = None
    helper = subprocess.Popen(enter(group, [sys.executable, "-u", "-c", ballast]), stdout=subprocess.PIPE, text=True)
    try:
        if helper.stdout.readline().strip() != "ready":
            raise RuntimeError("Memory ballast failed to initialize")
        begin = counters(group)
        server = Server(enter(group, launcher(world)), world, out / "first.log", os.environ.copy())
        ready(server, world / binary.name)
        end = counters(group)
        result["world_load"] = {"events_delta": {k: v - begin["events"][k] for k, v in end["events"].items()},
                                "peak_bytes": end["peak_bytes"]}
        if not result["world_load"]["events_delta"]["high"]:
            result.setdefault("unverified_pressure_phases", []).append("world_load")
        if result["world_load"]["events_delta"]["oom_kill"]:
            raise RuntimeError("The cgroup killed a process during world load")

        def load():
            rows, seconds, _, _ = measure(server, server.bedrock, "B", 60, 2)
            marks = pack_event(server, computation, "mark", "marked")
            if marks["results"] <= 0 or marks["failures"]:
                raise RuntimeError("The pressured workload did not complete script operations")
            result["sustained_summary"] = {"duration_s": seconds, "script_results": marks["results"],
                                           "min_tps": min(row["tps"] for row in rows),
                                           "max_mspt": max(row["mspt"] for row in rows)}

        set_limit(group, "memory.high", "max")
        pack_event(server, computation, "start 4 3600", "started")
        try:
            phase(group, result, "sustained", load)
        finally:
            set_limit(group, "memory.high", "max")
            pack_event(server, computation, "stop", "stopped")
        def pressured_reports():
            before = counters(group)["events"]["high"]
            for _ in range(8):
                verify_report(server, world)
                if counters(group)["events"]["high"] > before:
                    return
                time.sleep(.3)

        # Keep the limit that just caused reclaim during the sustained workload.
        phase(group, result, "report", pressured_reports, soft_limit=result["sustained"]["memory_high_bytes"])
        try:
            phase(group, result, "regions", lambda: observe_regions(server, False), headroom_mib=8)
            result["regions"]["outcome"] = "completed_under_pressure"
        except RuntimeError as error:
            events = result["regions"]["events_delta"]
            if ("Server did not emit " not in str(error) or server.process.poll() is not None
                    or events["oom_kill"] or not events["high"]):
                raise
            result["regions"]["outcome"] = "timed_out_under_pressure"
        finally:
            set_limit(group, "memory.high", "max")

        if result["regions"]["outcome"] == "timed_out_under_pressure":
            for region in range(1, 5):
                server.send(f"tickingarea remove eo_acceleration_{region}")
            server.request("list", r"0/\d+ players online")
            phase(group, result, "recovered_regions", lambda: observe_regions(server, False), require_pressure=False)

        phase(group, result, "recovered_report", lambda: verify_report(server, world), require_pressure=False)
        result["shutdown"] = server.close()
        server = None
        if not result["shutdown"]["graceful_shutdown"]:
            raise RuntimeError("Pressure fixture did not shut down gracefully")

        scratch = out / "insufficient-memory"
        stage(options, scratch, "D", {}, 34912, binary.name)
        restricted = ["prlimit", f"--as={24 * MIB}", "--", *launcher(scratch)]
        failed = subprocess.run(restricted, cwd=scratch, capture_output=True, text=True, timeout=25)
        allocation_failure = bool(re.search(r"memoryerror|out of memory|not enough memory|cannot allocate memory|"
                                            r"failed to map segment", failed.stdout + failed.stderr, flags=re.I))
        result["insufficient_memory"] = {"exit_code": failed.returncode, "allocation_error": allocation_failure}
        if failed.returncode <= 0 or not allocation_failure or (scratch / "worlds/eo-bench/db/CURRENT").exists():
            raise RuntimeError("The scratch launch did not report a clean low-memory rejection before opening a database")

        reopened = Server(launcher(world), world, out / "reopen.log", os.environ.copy())
        ready(reopened, world / binary.name)
        result["reopen_markers"] = observe_regions(reopened, True)["saved_test_blocks_verified"]
        result["restart_shutdown"] = reopened.close()
        reopened = None
        if not result["restart_shutdown"]["graceful_shutdown"]:
            raise RuntimeError("The restored server failed to shut down gracefully")
        if result.get("unverified_pressure_phases"):
            raise RuntimeError(f"No cgroup high events in {result['unverified_pressure_phases']}")
    finally:
        set_limit(group, "memory.high", "max")
        for active in (server, reopened):
            if active is not None:
                result.setdefault("cleanup_shutdowns", []).append(active.close())
        startup_log = out / "first.log"
        if startup_log.is_file():
            markers = {"bds_ready": "Server started.", "plugin_enabled": "[CORE-001]",
                       "watchdog_detected": "watchdog", "fatal_detected": "Fatal error"}
            found = dict.fromkeys(markers, False)
            with startup_log.open(encoding="utf-8") as log:
                for line in log:
                    for key, text in markers.items():
                        found[key] |= text in line
            result["startup_markers"] = found
        result["cgroup"] = counters(group)
        write_json(out / "pressure.json", result)
        # Only the disposable ballast remains in the dedicated scope.
        set_limit(group, "cgroup.kill", 1)
        helper.communicate(timeout=15)


if __name__ == "__main__":
    main()
