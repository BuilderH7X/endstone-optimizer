
"""Prove which planned overworld columns Bedrock persisted after a bounded generation run."""

import argparse
import itertools
from importlib.metadata import version
import json
import math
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
from statistics import median
from types import SimpleNamespace


CHUNK_TAGS = {0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33,
              0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D,
              0x3E, 0x3F, 0x40, 0x41, 0x76}
TERRAIN_TAGS = {"2f", "30"}
TERRAIN_METADATA = {"2b", "2c", "2d", "2e", "36", "3b", "3c", "3f", "40", "76"}


def chunk_record_key(key):
    position, dimension = (8, 0) if len(key) in (9, 10) else (12, None)
    if len(key) not in (9, 10, 13, 14):
        return None
    tag = key[position]
    if tag not in CHUNK_TAGS or len(key) != position + 1 + (tag == 0x2F):
        return None
    if dimension is None:
        dimension = struct.unpack_from("<i", key, 8)[0]
    x, z = struct.unpack_from("<ii", key)
    section = struct.unpack_from("<b", key, position + 1)[0] if tag == 0x2F else None
    return x, z, dimension, f"{tag:02x}", section


def classify_column(column):
    if not column:
        return "no_chunk_records"
    tags = {entry["tag"] for entry in column if entry["size"]}
    if tags & TERRAIN_TAGS:
        return "terrain_payload"
    if tags & TERRAIN_METADATA:
        return "metadata_without_terrain"
    return "auxiliary_records_only"


def terrain_records(column):
    return [entry for entry in column if entry["tag"] in TERRAIN_TAGS]


def persistence_verdict(*, storage_verified, edited_control):
    if not storage_verified:
        return "storage_evidence_failed"
    if edited_control:
        return "edited_control_verified"
    return "reopening_origin_unverified"


def disk_columns(path):
    from amulet.leveldb import LevelDB

    columns = defaultdict(list)
    globals_found = {}
    db = LevelDB(str(path), create_if_missing=False)
    try:
        for key, value in db.iterate():
            if key in (b"LevelChunkMetaDataDictionary", b"BiomeData", b"BiomeIdsTable", b"DimensionNameIdTable"):
                globals_found[key.decode("ascii")] = {"size": len(value), "sha256": sha256(value).hexdigest()}
            if record := chunk_record_key(key):
                x, z, dimension, tag, section = record
                if dimension == 0:
                    if db.get(key) != value:
                        raise RuntimeError("Direct key lookup disagrees with the chunk-record scan")
                    evidence = {"tag": tag, "section": section, "size": len(value), "sha256": sha256(value).hexdigest()}
                    if tag in ("2c", "76") and len(value) == 1:
                        evidence["value"] = value[0]
                    if tag == "36" and len(value) == 4:
                        evidence["value"] = struct.unpack("<i", value)[0]
                    if tag == "2f" and value:
                        evidence["encoding"] = value[0]
                    columns[f"{x},{z}"].append(evidence)
    finally:
        db.close()
    return {"columns": columns, "shared_records": globals_found}


def snapshot_database(reader, path):
    # LevelDB may create a lock or log when opened. Only open a throwaway copy of the stopped world.
    with tempfile.TemporaryDirectory(dir=path.parents[2]) as scratch:
        copied = Path(scratch) / "db"
        shutil.copytree(path, copied)
        snapshot = json.loads(subprocess.check_output([reader, __file__, "--inspect-copy", copied], text=True, timeout=120))
        snapshot["db_bytes"] = sum(item.stat().st_size for item in path.iterdir() if item.is_file())
        return snapshot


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


def wait_readable(server, x, z, y=64, dx=8, dz=8):
    block = f"{16*x+dx},{y},{16*z+dz}"
    matched = rf"(?:Successfully found the block at {block}\.|The block at {block} is (.*?) \(expected: .*?\))"
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        result = server.request(f"testforblock {block.replace(',', ' ')} air",
                                matched + "|Cannot test for block outside of the world", timeout=5)
        if re.search(matched, result[0]):
            return result[1] or "Air"
        time.sleep(.2)
    raise RuntimeError(f"Planned chunk ({x}, {z}) did not become readable")


def mark_fixture_column(server, x, z):
    # Positive control for deliberate block writes in the disposable world.
    # Y=311 is above natural terrain for this fixed fixture. Keep existing blocks.
    server.request(f"setblock {16*x+8} 311 {16*z+8} gold_block keep", r"Block placed", timeout=5)


def script_command(server, command, timeout=8):
    reply = server.request(f"scriptevent eo:persistence {command}",
                           r"EO_PERSISTENCE_RESULT (\{.*\})|EO_PERSISTENCE_ERROR (.*)", timeout=timeout)
    if reply[2]:
        raise RuntimeError(f"Fixture script failed: {reply[2]}")
    return json.loads(reply[1])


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


def request_native_save(server, x, z, operation="save"):
    state = native_state_pattern(x, z)
    deadline = time.monotonic() + 30
    highest_state = 0
    while time.monotonic() < deadline:
        result = server.request(f"eochunkresearch state {x} {z}", state, timeout=5)
        highest_state = max(highest_state, int(result[1]))
        if result[2] == "true" and operation == "save":
            return "already_reported_saved", highest_state
        if result[3] == "true" or (operation == "world-save" and int(result[1]) == 11):
            saved = server.request(f"eochunkresearch {operation} {x} {z}", state, timeout=10)
            return ("submitted" if saved[4] == "true" else "not_submitted"), highest_state
        time.sleep(.2)
    return "never_loaded", highest_state


def run_probe(args):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
    from packs import generate
    from run import STATUS, Server, bedrock_process, cpu_seconds, sha256 as file_digest, stage, write_json

    runtime_version = None if args.standalone else version("endstone")
    expected_version = "0.11.18"
    if args.native_save:
        expected_version = "0.11.18+chunkprobe.1"
    if args.native_deferred:
        expected_version = "0.11.18+chunkprobe.3"
    if args.native_world_save:
        expected_version = "0.11.18+chunkprobe.4"
    if not args.standalone and runtime_version != expected_version:
        raise RuntimeError(f"Unexpected installed Endstone build for this experiment: {runtime_version}")
    executable = "bedrock_server.exe" if sys.platform == "win32" else "bedrock_server"
    if file_digest(args.runtime / executable) != args.executable_sha256:
        raise RuntimeError("The research runtime digest did not match the pinned Bedrock executable")
    center_x, center_z = args.center_chunk
    plan = json.loads(subprocess.check_output(
        [args.tool, "plan-chunks", str(16*center_x), str(16*center_z), "exact", str(args.count), "square"],
        text=True, timeout=15))
    coordinates = [tuple(chunk) for chunk in plan["coordinates"]]
    if len(coordinates) != args.count or len(set(coordinates)) != args.count or coordinates[0] != tuple(args.center_chunk):
        raise RuntimeError("Unexpected coordinate plan for the fixed fixture")
    keys = {f"{x},{z}" for x, z in coordinates}
    folder = args.out / "server"
    options = SimpleNamespace(runtime=args.runtime, seed=4310926, world_template=None, packs=0)
    command = [str(folder / executable)] if args.standalone else [
        sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]
    database = folder / "worlds/eo-bench/db"
    results = {}
    evidence = {key: {"readable": False} for key in sorted(keys)}
    protected = "-64,-128"
    protected_history = {}
    save_results = defaultdict(int)
    env = os.environ.copy()
    if sys.platform != "win32" and args.standalone:
        env["LD_LIBRARY_PATH"] = str(folder) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    env.pop("ENDSTONE_CHUNK_RESEARCH", None)
    env.pop("ENDSTONE_IDLE_CHUNK_BUDGET_RESEARCH", None)
    if args.native_save or args.native_deferred or args.native_world_save:
        env["ENDSTONE_CHUNK_RESEARCH"] = "1"
    if args.native_world_save:
        env["ENDSTONE_CHUNK_POLL_TRACE"] = "1"
    areas = list(rectangles(coordinates))
    coverage = [(x, z) for x1, z1, x2, z2 in areas for z in range(z1, z2 + 1) for x in range(x1, x2 + 1)]
    if len(coverage) != args.count or set(coverage) != set(coordinates):
        raise RuntimeError("Temporary areas must cover each planned coordinate exactly once")
    if args.hold_areas and len(areas) > 10:
        raise RuntimeError(f"Held coverage needs {len(areas)} areas, above the stock limit of ten")
    if args.restart_after_areas is not None and not 0 < args.restart_after_areas < len(areas):
        raise RuntimeError("The restart must split the planned areas into two nonempty batches")
    if any((1 + x2 - x1 + 2 * args.halo) * (1 + z2 - z1 + 2 * args.halo) > 100
           for x1, z1, x2, z2 in areas):
        raise RuntimeError("A probe rectangle including its halo exceeds 100 chunks")
    args.out.mkdir(parents=True)
    stage(options, folder, "A" if args.standalone else "B", {}, args.port, executable)
    if args.script_ticket:
        pack = generate("chunk-persistence", 1, folder / "behavior_packs")
        permissions = folder / "config/default/permissions.json"
        permissions.parent.mkdir(parents=True, exist_ok=True)
        write_json(permissions, {"allowed_modules": ["@minecraft/server"]})
        write_json(database.parent / "world_behavior_packs.json",
                   [{key: pack[key] for key in ("pack_id", "version")}])
    with (folder / "server.properties").open("a") as properties:
        properties.write(f"server-ip=127.0.0.1\nmax-threads={args.workers}\n")
        if args.server_generation:
            properties.write("client-side-chunk-generation-enabled=false\n")
    held_names = []
    batches = {"generate": areas}
    if args.restart_after_areas is not None:
        split = args.restart_after_areas
        batches = {"checkpoint": areas[:split], "generate": areas[split:]}
    modes = ["baseline", *batches, "reopen"]
    if args.script_ticket:
        modes.append("readback")
    for mode in modes:
        server = Server(command, folder, args.out / f"{mode}.log", env)
        try:
            server.wait(r"Version: 1\.26\.71\.1\b", timeout=120)
            server.wait(r"Build ID: " + ("54583804" if sys.platform == "win32" else "54583820") + r"\b")
            if runtime_version is not None:
                server.wait(rf"This server is running Endstone version: {re.escape(runtime_version)}(?=\s|$)")
            server.wait(r"Server started\.")
            server.bedrock = bedrock_process(server, folder / executable)
            server.request("list", r"0/\d+ players online")
            if mode == "baseline":
                server.request(f"setworldspawn {16*center_x} 110 {16*center_z}", r"(?i)set.*world spawn")
                if args.existing_control:
                    server.request("tickingarea add -1024 64 -2048 -1009 64 -2033 eo_existing true", "Added ticking area")
                    try:
                        wait_readable(server, -64, -128)
                        mark_fixture_column(server, -64, -128)
                    finally:
                        server.request("tickingarea remove eo_existing", "Removed ticking area")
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
                cpu_start = cpu_seconds(server.bedrock)
                elapsed = []
                mspt = []
                pending_peaks = []
                for index, (x1, z1, x2, z2) in enumerate(areas if mode == "readback" else batches[mode]):
                    begin = time.monotonic()
                    name = f"eo_disk_probe_{index}"
                    halo = args.halo
                    sx, sz, ex, ez = 16*(x1-halo), 16*(z1-halo), 16*(x2+halo), 16*(z2+halo)
                    if args.script_ticket:
                        ticket = script_command(server, f"add {sx} {sz} {ex} {ez}", timeout=40)
                        if not ticket["fullyLoaded"] or ticket["count"] != (ex//16 - sx//16 + 1) * (ez//16 - sz//16 + 1):
                            raise RuntimeError(f"Engine did not report the expected area fully ticking: {ticket}")
                        pending_peaks.append(ticket["ticks"])
                    else:
                        server.request(f"tickingarea add {sx} 64 {sz} {ex} 64 {ez} {name} true", "Added ticking area")
                    try:
                        for z in range(z1, z2 + 1):
                            for x in range(x1, x2 + 1):
                                entry = evidence[f"{x},{z}"]
                                if mode != "readback":
                                    entry["first_block"] = wait_readable(server, x, z)
                                    entry["readable"] = True
                                if args.script_ticket:
                                    observed = script_command(server, f"sample {16*x+8} {16*z+8}")
                                    if not observed["loaded"] or observed["blocks"][0] != "minecraft:bedrock":
                                        raise RuntimeError(f"Expected the natural bedrock floor in sampled chunk ({x}, {z})")
                                    entry["after_restart_sample" if mode == "readback" else "live_sample"] = observed
                                if args.mark_fixture:
                                    mark_fixture_column(server, x, z)
                                if mode != "readback" and (args.native_save or args.native_world_save):
                                    operation = "world-save" if args.native_world_save else "save"
                                    outcome, state = request_native_save(server, x, z, operation)
                                    save_results[outcome] += 1
                                    entry["native_state"] = state
                                    entry["save_submission"] = outcome
                        if args.backup_snapshot and not args.hold_areas:
                            results.setdefault("backup_snapshot_s", []).append(save_for_backup(server))
                        if args.script_ticket and mode != "readback" and args.settle_seconds:
                            time.sleep(args.settle_seconds)
                        if not args.standalone:
                            for _ in range(3):
                                mspt.append(float(server.request("status", STATUS, timeout=5)[2]))
                    finally:
                        if args.script_ticket:
                            if script_command(server, "remove")["active"]:
                                raise RuntimeError("Fixture ticking area remained active after release")
                        elif args.hold_areas:
                            held_names.append(name)
                        else:
                            server.request(f"tickingarea remove {name}", "Removed ticking area")
                    elapsed.append(time.monotonic() - begin)
                duration = time.monotonic() - started
                memory = server.bedrock.memory_info()
                timings = sorted(mspt)
                results[f"{mode}_metrics"] = {"wall_s": duration, "area_wall_s": elapsed,
                                              "cpu_s": cpu_seconds(server.bedrock) - cpu_start,
                                              "sampled_mspt": mspt, "median_mspt": median(timings) if timings else None,
                                              "p95_mspt": timings[math.ceil(.95 * len(timings)) - 1] if timings else None,
                                              "peak_rss_bytes": getattr(memory, "peak_wset", None),
                                              "ticket_completion_ticks": pending_peaks,
                                              "pending_engine_requests": None}
                if mode != "readback":
                    results["readable_s"] = results.get("readable_s", 0) + duration
                if args.backup_snapshot and args.hold_areas:
                    results["backup_snapshot_s"] = [save_for_backup(server)]
                if args.settle_seconds and not args.script_ticket:
                    time.sleep(args.settle_seconds)
                if args.native_world_save and mode == "generate":
                    counts = server.request("eochunkresearch queue 0 0",
                                            r"EO_CHUNK_QUEUE calls=(\d+) empty=(\d+) budget_unavailable=(\d+) dequeued=(\d+)")
                    results["queue_diagnostic"] = dict(zip(("polls", "empty", "budget_unavailable", "dequeued"),
                                                           map(int, counts.groups()), strict=True))
            if mode != "generate" or not args.hold_areas:
                server.request("tickingarea list", r"(?i)no ticking areas")
        finally:
            shutdown = server.close()
        if not shutdown["graceful_shutdown"]:
            raise RuntimeError("Failed to close the disposable server gracefully")
        if mode == "readback":
            results["readback_shutdown"] = shutdown
            continue
        snap = snapshot_database(args.reader, database)
        all_columns = snap["columns"]
        if args.existing_control:
            protected_history[mode] = terrain_records(all_columns.get(protected, []))
            if not protected_history["baseline"]:
                raise RuntimeError("The existing-world control did not establish persistent terrain")
        selected = {key: terrain_records(all_columns[key]) for key in keys
                    if classify_column(all_columns.get(key)) == "terrain_payload"}
        counts = defaultdict(int)
        for key in evidence:
            records = all_columns.get(key, [])
            classification = classify_column(records)
            evidence[key][mode] = {"classification": classification, "records": records}
            counts[classification] += 1
        results[mode] = {"selected_columns": len(selected), "coverage": dict(counts),
                         "db_bytes": snap["db_bytes"], "shared_records": snap["shared_records"],
                         "shutdown": shutdown, "selected": selected}
    before = results["baseline"].pop("selected")
    after = results["generate"].pop("selected")
    reopened = results["reopen"].pop("selected")
    checkpoint = results.get("checkpoint", {}).pop("selected", {})
    matched_blocks = sum(1 for entry in evidence.values() if entry.get("live_sample") is not None
                         and entry["live_sample"] == entry.get("after_restart_sample"))
    finalized = sum(any(item["tag"] == "36" and item.get("value") == 2 for item in entry["generate"]["records"])
                    for entry in evidence.values())
    results |= {"pinned_executable_sha256": args.executable_sha256, "count": args.count,
                "spawn_blocks": [16*center_x, 110, 16*center_z], "platform": sys.platform,
                "areas": 0 if args.native_deferred else len(areas), "held_through_stop": args.hold_areas,
                "settle_seconds": args.settle_seconds, "native_save_results": dict(save_results),
                "endstone_runtime": runtime_version, "mark_fixture": args.mark_fixture,
                "restart_after_areas": args.restart_after_areas,
                "new_selected_columns": len(after.keys() - before.keys()),
                "preserved_previous_columns": all(after.get(k) == v for k, v in before.items()),
                "preserved_checkpoint_columns": all(after.get(k) == v for k, v in checkpoint.items()),
                "reopen_exact_subchunks": after == reopened,
                "halo_chunks": args.halo, "server_generation_only": args.server_generation,
                "workers": args.workers, "script_ticket": args.script_ticket, "standalone": args.standalone,
                "readable_coordinates": sum(entry["readable"] for entry in evidence.values()),
                "finalized_state_2_coordinates": finalized,
                "matching_block_samples_after_restart": matched_blocks if args.script_ticket else None,
                "reopened_without_regeneration": None,
                "preserved_existing_control": all(records == protected_history["baseline"]
                                                  for records in protected_history.values()) if args.existing_control else None,
                "coordinates": evidence}
    storage_verified = (
        len(after) == args.count and finalized == args.count
        and (not args.script_ticket or matched_blocks == args.count)
        and results["preserved_existing_control"] is not False
        and all(results[key] for key in ("reopen_exact_subchunks", "preserved_previous_columns",
                                        "preserved_checkpoint_columns"))
    )
    verdict = persistence_verdict(storage_verified=storage_verified, edited_control=args.mark_fixture)
    results["persistence_verdict"] = verdict
    write_json(args.out / "result.json", results)
    print(json.dumps({key: value for key, value in results.items() if key != "coordinates"}, indent=2))
    if verdict == "storage_evidence_failed":
        raise RuntimeError("Selected saved coverage or reopened terrain bytes did not match")
    if verdict == "reopening_origin_unverified":
        raise RuntimeError("Stored terrain evidence passed, but no verified engine witness identifies its reopening origin")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path)
    parser.add_argument("--executable-sha256")
    parser.add_argument("--tool", type=Path)
    parser.add_argument("--reader", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--count", type=int, choices=[1, 4, 16, 64, 100, 500, 1000, 5000], default=100)
    parser.add_argument("--port", type=int, default=41926)
    parser.add_argument("--hold-areas", action="store_true")
    parser.add_argument("--settle-seconds", type=int, choices=range(0, 361), default=0, metavar="0..360")
    parser.add_argument("--backup-snapshot", action="store_true")
    parser.add_argument("--halo", type=int, choices=[0, 1, 2], default=0)
    parser.add_argument("--workers", type=int, choices=range(1, 9), default=8)
    parser.add_argument("--server-generation", action="store_true")
    parser.add_argument("--standalone", action="store_true")
    parser.add_argument("--center-chunk", type=int, nargs=2, default=(-128, -128))
    parser.add_argument("--script-ticket", action="store_true")
    parser.add_argument("--existing-control", action="store_true")
    native_mode = parser.add_mutually_exclusive_group()
    native_mode.add_argument("--native-save", action="store_true")
    native_mode.add_argument("--native-deferred", action="store_true")
    native_mode.add_argument("--native-world-save", action="store_true")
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
                                     args.mark_fixture or args.restart_after_areas is not None or args.settle_seconds
                                     or args.script_ticket or args.halo):
            parser.error("Use --count 1 and no ticking-area or block-edit options for a deferred request")
        if args.script_ticket and (args.count > 64 or args.mark_fixture or args.hold_areas or args.backup_snapshot):
            parser.error("Use a short, unmodified-terrain run with the temporary script ticket")
        if args.standalone and (args.native_save or args.native_deferred or args.native_world_save):
            parser.error("Native research commands require an isolated Endstone build")
        if args.native_world_save and (args.count != 1 or not args.script_ticket):
            parser.error("The world-save probe permits one fully ticking target per process")
        if any(abs(value) > 4000 for value in args.center_chunk):
            parser.error("Probe center must be within the disposable fixture bounds")
        if args.existing_control and args.center_chunk not in ((-128, -128), [-128, -128]):
            parser.error("The existing-world control uses the fixed default target center")
        args.out = args.out.resolve()
        args.runtime = args.runtime.resolve(strict=True)
        run_probe(args)
