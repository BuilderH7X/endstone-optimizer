
"""Prove which planned overworld columns Bedrock persisted after a bounded generation run."""

import argparse
import itertools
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
    # Horizontal contiguous runs select only planner coordinates and stay within the game's area limit.
    by_z = sorted((z, x) for x, z in coordinates)
    for z, row in itertools.groupby(by_z, key=lambda pair: pair[0]):
        for _, run in itertools.groupby(enumerate(x for _, x in row), key=lambda item: item[1] - item[0]):
            xs = [x for _, x in run]
            for offset in range(0, len(xs), 100):
                yield z, xs[offset:offset + 100]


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


def run_probe(args):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
    from run import Server, bedrock_process, sha256 as file_digest, stage, write_json

    args.out.mkdir(parents=True)
    executable = "bedrock_server.exe" if sys.platform == "win32" else "bedrock_server"
    if file_digest(args.runtime / executable) != args.executable_sha256:
        raise RuntimeError("The research runtime digest did not match the pinned Bedrock executable")
    plan = json.loads(subprocess.check_output(
        [args.tool, "plan-chunks", "-2048", "-2048", "exact", str(args.count), "square"], text=True, timeout=15))
    coordinates = [tuple(chunk) for chunk in plan["coordinates"]]
    assert len(set(coordinates)) == args.count and coordinates[0] == (-128, -128)
    keys = {f"{x},{z}" for x, z in coordinates}
    folder = args.out / "server"
    options = SimpleNamespace(runtime=args.runtime, seed=4310926, world_template=None, packs=0)
    stage(options, folder, "B", {}, args.port, executable)
    with (folder / "server.properties").open("a") as properties:
        properties.write("server-ip=127.0.0.1\n")
    command = [sys.executable, "-u", "-m", "endstone", "--no-interactive", "--yes", "--server-folder", str(folder)]
    database = folder / "worlds/eo-bench/db"
    results = {}
    for mode in ("baseline", "generate", "reopen"):
        server = Server(command, folder, args.out / f"{mode}.log", os.environ.copy())
        try:
            server.wait(r"Version: 1\.26\.71\.1\b", timeout=120)
            server.wait(r"This server is running Endstone version: 0\.11\.18\b")
            server.wait(r"Server started\.")
            server.bedrock = bedrock_process(server, folder / executable)
            server.request("list", r"0/\d+ players online")
            if mode == "baseline":
                server.request("setworldspawn -2048 110 -2048", r"(?i)set.*world spawn")
            if mode == "generate":
                started = time.monotonic()
                elapsed = []
                for z, xs in rectangles(coordinates):
                    begin = time.monotonic()
                    server.request(f"tickingarea add {16*xs[0]} 64 {16*z} {16*xs[-1]} 64 {16*z} eo_disk_probe true",
                                   "Added ticking area")
                    try:
                        for x in xs:
                            wait_readable(server, x, z)
                    finally:
                        server.request("tickingarea remove eo_disk_probe", "Removed ticking area")
                    elapsed.append(time.monotonic() - begin)
                results["generation_s"] = time.monotonic() - started
                results["area_wall_s"] = elapsed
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
    results |= {"pinned_executable_sha256": args.executable_sha256, "count": args.count,
                "spawn_blocks": [-2048, 110, -2048], "platform": sys.platform,
                "new_selected_columns": len(after.keys() - before.keys()),
                "preserved_previous_columns": all(after.get(k) == v for k, v in before.items()),
                "reopen_exact_subchunks": after == reopened}
    write_json(args.out / "result.json", results)
    print(json.dumps(results, indent=2))
    if len(after) != args.count or not (results["reopen_exact_subchunks"] and results["preserved_previous_columns"]):
        raise RuntimeError("Selected saved coverage or reopened terrain bytes did not match")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path)
    parser.add_argument("--executable-sha256")
    parser.add_argument("--tool", type=Path)
    parser.add_argument("--reader", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--count", type=int, choices=[100, 500, 1000, 5000, 10000], default=100)
    parser.add_argument("--port", type=int, default=41926)
    parser.add_argument("--inspect-copy", type=Path)
    args = parser.parse_args()
    if args.inspect_copy:
        print(json.dumps(disk_columns(args.inspect_copy)))
    else:
        if not all((args.runtime, args.executable_sha256, args.tool, args.reader, args.out)):
            parser.error("The fixture requires a pinned runtime, tool, LevelDB reader, and isolated output directory")
        assert not args.out.exists()
        args.out = args.out.resolve()
        args.runtime = args.runtime.resolve(strict=True)
        run_probe(args)
