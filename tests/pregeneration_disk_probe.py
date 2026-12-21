
"""Prove which planned overworld columns Bedrock persisted after a bounded generation run."""

import argparse
import itertools
from importlib.metadata import version
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from collections import defaultdict
from hashlib import sha256
from types import SimpleNamespace


def disk_columns(path):
    from amulet.leveldb import LevelDB

    columns = defaultdict(list)
    db = LevelDB(str(path), create_if_missing=False)
    try:
        for key, value in db.iterate():
            if len(key) == 10 and key[8] == 0x2F and value:
                columns[struct.unpack_from("<ii", key)].append((key[9], sha256(value).hexdigest()))
    finally:
        db.close()
    return {f"{x},{z}": sorted(sections) for (x, z), sections in columns.items()}


def snapshot_database(reader, path):
    # LevelDB may create a lock or log when opened. Only open a throwaway copy of the stopped world.
    with tempfile.TemporaryDirectory(dir=path.parents[2]) as scratch:
        copied = Path(scratch) / "db"
        shutil.copytree(path, copied)
        return json.loads(subprocess.check_output([reader, __file__, "--inspect-copy", copied], text=True, timeout=120))


def rectangles(coordinates):
    rows = defaultdict(list)
    for z, row in itertools.groupby(sorted((z, x) for x, z in coordinates), key=lambda pair: pair[0]):
        for _, run in itertools.groupby(enumerate(x for _, x in row), key=lambda item: item[1] - item[0]):
            xs = [x for _, x in run]
            for offset in range(0, len(xs), 100):
                span = xs[offset:offset + 100]
                rows[span[0], span[-1]].append(z)
    for (x_min, x_max), zs in sorted(rows.items()):
        height = 100 // (x_max - x_min + 1)
        for _, run in itertools.groupby(enumerate(zs), key=lambda item: item[1] - item[0]):
            streak = [z for _, z in run]
            for offset in range(0, len(streak), height):
                band = streak[offset:offset + height]
                yield x_min, band[0], x_max, band[-1]


def wait_readable(server, x, z):
    block = f"{16*x+8},64,{16*z+8}"
    matched = rf"Successfully found the block at {block}\.|The block at {block} is .*?\(expected: .*?\)"
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        result = server.request(f"testforblock {block.replace(',', ' ')} air",
                                matched + "|Cannot test for block outside of the world", timeout=5)
        if re.search(matched, result[0]):
            return
        time.sleep(.2)
    raise RuntimeError(f"Planned chunk ({x}, {z}) did not become readable")


def mark_fixture_column(server, x, z):
    # Positive control for deliberate block writes in the disposable world.
    # Y=311 is above natural terrain for this fixed fixture. Keep existing blocks.
    server.request(f"setblock {16*x+8} 311 {16*z+8} gold_block keep", r"Block placed", timeout=5)


def save_for_backup(server):
    server.send("save hold")
    began = time.monotonic()
    try:
        deadline = began + 60
        while time.monotonic() < deadline:
            reply = server.request("save query", r"(?i)ready to be copied|files are not ready|saving\.\.\.|syntax error|no save", timeout=8)
            if "ready to be copied" in reply[0].lower():
                return time.monotonic() - began
            if re.search(r"(?i)syntax error|no save", reply[0]):
                raise RuntimeError("The disposable server did not start a backup save")
            time.sleep(.5)
        raise RuntimeError("Backup snapshot did not become ready")
    finally:
        server.request("save resume", r"(?i)resum", timeout=10)


def native_state_pattern(x, z):
    return (rf"EO_CHUNK_RESEARCH {x} {z} "
            r"state=(\d+) before=(true|false) eligible=(true|false) submitted=(true|false) after=(true|false)")


def request_native_save(server, x, z):
    state = native_state_pattern(x, z)
    deadline = time.monotonic() + 30
    highest_state = 0
    while time.monotonic() < deadline:
        result = server.request(f"eochunkresearch state {x} {z}", state, timeout=5)
        highest_state = max(highest_state, int(result[1]))
        if result[2] == "true":
            return "already_reported_saved", highest_state
        if result[3] == "true":
            saved = server.request(f"eochunkresearch save {x} {z}", state, timeout=5)
            return ("submitted" if saved[4] == "true" else "not_submitted"), highest_state
        time.sleep(.2)
    return "never_loaded", highest_state


def run_probe(args):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
    from run import Server, bedrock_process, sha256 as file_digest, stage, write_json

    runtime_version = version("endstone")
    expected_version = "0.11.18"
    if args.native_save:
        expected_version = "0.11.18+chunkprobe.1"
    if args.native_deferred:
        expected_version = "0.11.18+chunkprobe.3"
    if runtime_version != expected_version:
        raise RuntimeError(f"Unexpected installed Endstone build for this experiment: {runtime_version}")
    executable = "bedrock_server.exe" if sys.platform == "win32" else "bedrock_server"
    if file_digest(args.runtime / executable) != args.executable_sha256:
        raise RuntimeError("The research runtime digest did not match the pinned Bedrock executable")
    plan = json.loads(subprocess.check_output(
        [args.tool, "plan-chunks", "-2048", "-2048", "exact", str(args.count), "square"], text=True, timeout=15))
    coordinates = [tuple(chunk) for chunk in plan["coordinates"]]
    if len(coordinates) != args.count or len(set(coordinates)) != args.count or coordinates[0] != (-128, -128):
        raise RuntimeError("Unexpected coordinate plan for the fixed fixture")
    keys = {f"{x},{z}" for x, z in coordinates}
    folder = args.out / "server"
    options = SimpleNamespace(runtime=args.runtime, seed=4310926, world_template=None, packs=0)
    command = [sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]
    database = folder / "worlds/eo-bench/db"
    results = {}
    save_results = defaultdict(int)
    env = os.environ.copy()
    env.pop("ENDSTONE_CHUNK_RESEARCH", None)
    if args.native_save or args.native_deferred:
        env["ENDSTONE_CHUNK_RESEARCH"] = "1"
    areas = list(rectangles(coordinates))
    coverage = [(x, z) for x1, z1, x2, z2 in areas for z in range(z1, z2 + 1) for x in range(x1, x2 + 1)]
    if len(coverage) != args.count or set(coverage) != set(coordinates):
        raise RuntimeError("Temporary areas must cover each planned coordinate exactly once")
    if args.hold_areas and len(areas) > 10:
        raise RuntimeError(f"Held coverage needs {len(areas)} areas, above the stock limit of ten")
    if args.restart_after_areas is not None and not 0 < args.restart_after_areas < len(areas):
        raise RuntimeError("The restart must split the planned areas into two nonempty batches")
    args.out.mkdir(parents=True)
    stage(options, folder, "B", {}, args.port, executable)
    with (folder / "server.properties").open("a") as properties:
        properties.write("server-ip=127.0.0.1\n")
    held_names = []
    batches = {"generate": areas}
    if args.restart_after_areas is not None:
        split = args.restart_after_areas
        batches = {"checkpoint": areas[:split], "generate": areas[split:]}
    for mode in ("baseline", *batches, "reopen"):
        server = Server(command, folder, args.out / f"{mode}.log", env)
        try:
            server.wait(r"Version: 1\.26\.71\.1\b", timeout=120)
            server.wait(rf"This server is running Endstone version: {re.escape(runtime_version)}(?=\s|$)")
            server.wait(r"Server started\.")
            server.bedrock = bedrock_process(server, folder / executable)
            server.request("list", r"0/\d+ players online")
            if mode == "baseline":
                server.request("setworldspawn -2048 110 -2048", r"(?i)set.*world spawn")
            elif mode == "reopen":
                for name in reversed(held_names):
                    server.request(f"tickingarea remove {name}", "Removed ticking area")
            elif args.native_deferred:
                x, z = coordinates[0]
                pattern = native_state_pattern(x, z)
                initial = server.request(f"eochunkresearch state {x} {z}", pattern, timeout=5)
                started = time.monotonic()
                requested = server.request(f"eochunkresearch deferred {x} {z}", pattern, timeout=10)
                outcome, peak = request_native_save(server, x, z)
                results["deferred"] = {"initial_state": int(initial[1]), "request_state": int(requested[1]),
                                       "highest_polled_state": peak, "outcome": outcome,
                                       "observation_s": time.monotonic() - started}
            else:
                started = time.monotonic()
                elapsed = results.setdefault("area_wall_s", [])
                for index, (x1, z1, x2, z2) in enumerate(batches[mode]):
                    begin = time.monotonic()
                    name = f"eo_disk_probe_{index}"
                    server.request(f"tickingarea add {16*x1} 64 {16*z1} {16*x2} 64 {16*z2} {name} true",
                                   "Added ticking area")
                    try:
                        for z in range(z1, z2 + 1):
                            for x in range(x1, x2 + 1):
                                wait_readable(server, x, z)
                                if args.mark_fixture:
                                    mark_fixture_column(server, x, z)
                                if args.native_save:
                                    outcome, _ = request_native_save(server, x, z)
                                    save_results[outcome] += 1
                        if args.backup_snapshot and not args.hold_areas:
                            results.setdefault("backup_snapshot_s", []).append(save_for_backup(server))
                    finally:
                        if args.hold_areas:
                            held_names.append(name)
                        else:
                            server.request(f"tickingarea remove {name}", "Removed ticking area")
                    elapsed.append(time.monotonic() - begin)
                results["readable_s"] = results.get("readable_s", 0) + time.monotonic() - started
                if args.backup_snapshot and args.hold_areas:
                    results["backup_snapshot_s"] = [save_for_backup(server)]
                if args.settle_seconds:
                    time.sleep(args.settle_seconds)
            if mode != "generate" or not args.hold_areas:
                server.request("tickingarea list", r"(?i)no ticking areas")
        finally:
            shutdown = server.close()
        if not shutdown["graceful_shutdown"]:
            raise RuntimeError("Failed to close the disposable server gracefully")
        all_columns = snapshot_database(args.reader, database)
        selected = {key: all_columns[key] for key in keys & all_columns.keys()}
        results[mode] = {"stored_columns_in_world": len(all_columns), "selected_columns": len(selected),
                         "shutdown": shutdown, "selected": selected}
    before = results["baseline"].pop("selected")
    after = results["generate"].pop("selected")
    reopened = results["reopen"].pop("selected")
    checkpoint = results.get("checkpoint", {}).pop("selected", {})
    results |= {"pinned_executable_sha256": args.executable_sha256, "count": args.count,
                "spawn_blocks": [-2048, 110, -2048], "platform": sys.platform,
                "areas": 0 if args.native_deferred else len(areas), "held_through_stop": args.hold_areas,
                "settle_seconds": args.settle_seconds, "native_save_results": dict(save_results),
                "endstone_runtime": runtime_version, "mark_fixture": args.mark_fixture,
                "restart_after_areas": args.restart_after_areas,
                "new_selected_columns": len(after.keys() - before.keys()),
                "preserved_previous_columns": all(after.get(k) == v for k, v in before.items()),
                "preserved_checkpoint_columns": all(after.get(k) == v for k, v in checkpoint.items()),
                "reopen_exact_subchunks": after == reopened}
    write_json(args.out / "result.json", results)
    print(json.dumps(results, indent=2))
    if len(after) != args.count or not all(results[key] for key in (
        "reopen_exact_subchunks", "preserved_previous_columns", "preserved_checkpoint_columns"
    )):
        raise RuntimeError("Selected saved coverage or reopened terrain bytes did not match")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path)
    parser.add_argument("--executable-sha256")
    parser.add_argument("--tool", type=Path)
    parser.add_argument("--reader", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--count", type=int, choices=[1, 100, 500, 1000, 5000], default=100)
    parser.add_argument("--port", type=int, default=41926)
    parser.add_argument("--hold-areas", action="store_true")
    parser.add_argument("--settle-seconds", type=int, choices=range(0, 361), default=0, metavar="0..360")
    parser.add_argument("--backup-snapshot", action="store_true")
    native_mode = parser.add_mutually_exclusive_group()
    native_mode.add_argument("--native-save", action="store_true")
    native_mode.add_argument("--native-deferred", action="store_true")
    parser.add_argument("--mark-fixture", action="store_true")
    parser.add_argument("--restart-after-areas", type=int)
    parser.add_argument("--inspect-copy", type=Path)
    args = parser.parse_args()
    if args.inspect_copy:
        print(json.dumps(disk_columns(args.inspect_copy)))
    else:
        if not all((args.runtime, args.executable_sha256, args.tool, args.reader, args.out)):
            parser.error("The fixture requires a pinned runtime, tool, LevelDB reader, and isolated output directory")
        if args.restart_after_areas is not None and args.hold_areas:
            parser.error("Remove each temporary ticking area before a checkpoint restart")
        if args.native_deferred and (args.count != 1 or args.hold_areas or args.backup_snapshot or
                                     args.mark_fixture or args.restart_after_areas is not None or args.settle_seconds):
            parser.error("Use --count 1 and no ticking-area or block-edit options for a deferred request")
        args.out = args.out.resolve()
        args.runtime = args.runtime.resolve(strict=True)
        run_probe(args)
