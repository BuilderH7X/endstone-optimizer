"""Build original, bounded behavior packs with deterministic identities."""
import argparse
import hashlib
import json
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MODES = ("entity-query", "script-computation", "custom-entity-ai",
         "block-query", "scheduler-stress", "mixed-workload",
         "dimension-repeated", "dimension-reused", "dimension-multi",
         "query-empty-result", "query-radius", "query-box", "query-moving-centre", "query-large-result",
         "entity-lifecycle", "json-repeated", "json-reused")
SCRIPT_MODES = ("script-dimension", "script-entity", "script-block", "script-properties",
                "script-items", "script-callback", "script-mixed")
MODES += SCRIPT_MODES + ("chunk-persistence", "realistic-gameplay",
                        "op-dimension-valid", "op-entity-query", "op-player-query",
                        "op-block-query", "op-component-query", "op-redstone")
ISOLATED_OP_MODES = ("op-dimension-valid", "op-entity-query", "op-player-query",
                     "op-block-query", "op-component-query", "op-redstone")
NAMESPACE = uuid.UUID("182825c6-6ab1-499a-8e2d-84cf9d787370")
SCRIPT_API = "2.11.0"
MAX_PACKS = 200


def generate(mode, index, destination, *, tick_limit=76000, with_script=True):
    if mode not in MODES or not 1 <= index <= MAX_PACKS:
        raise ValueError("Invalid pack mode or index")
    channel = mode.replace("-", "_") + f"_{index:02}"
    entity = f"eobench:{channel}_mob"
    uid = lambda role: str(uuid.uuid5(NAMESPACE, f"{channel}:{role}"))
    manifest = {
        "format_version": 2,
        "header": {"name": f"EO {channel}", "description": "Isolated Endstone Optimizer benchmark",
                   "uuid": uid("pack"), "version": [0, 1, 0], "min_engine_version": [1, 26, 60]},
        "modules": [
            {"type": "data", "uuid": uid("data"), "version": [0, 1, 0]},
            {"type": "script", "language": "javascript", "uuid": uid("script"),
             "version": [0, 1, 0], "entry": "scripts/main.js"}],
        "dependencies": [{"module_name": "@minecraft/server", "version": SCRIPT_API}],
    }
    folder = destination / channel
    folder.mkdir(parents=True, exist_ok=False)
    entry = "lifecycle.js" if mode == "entity-lifecycle" else "main.js"
    if mode in SCRIPT_MODES:
        entry = "script_api.js"
    if mode == "realistic-gameplay":
        entry = "realistic_gameplay.js"
    if mode in ISOLATED_OP_MODES:
        entry = "isolated_ops.js"
    if mode in ("json-repeated", "json-reused"):
        entry = "value_serialization.js"
    if mode == "chunk-persistence":
        entry = "chunk_persistence.js"
    script = (ROOT / "pack" / entry).read_text(encoding="utf-8")
    if tick_limit > 76000 and mode in SCRIPT_MODES:
        script = script.replace("ticks > 76000", f"ticks > {tick_limit}")
    files = {
        "manifest.json": json.dumps(manifest, indent=2),
        "scripts/config.js": f"export const mode = {json.dumps(mode)};\n"
                             f"export const channel = {json.dumps(channel)};\n"
                             f"export const entityType = {json.dumps(entity)};",
        "scripts/main.js": script,
    }
    if mode in ("custom-entity-ai", "mixed-workload", "entity-lifecycle"):
        components = {
            "minecraft:type_family": {"family": ["eobench"]},
            "minecraft:health": {"value": 20, "max": 20},
            "minecraft:collision_box": {"width": 0.6, "height": 0.9},
            "minecraft:physics": {},
            "minecraft:movement": {"value": 0.25},
            "minecraft:movement.basic": {},
            "minecraft:navigation.walk": {"avoid_water": True},
            "minecraft:jump.static": {},
            "minecraft:behavior.random_stroll": {"priority": 2, "speed_multiplier": 1.0},
            "minecraft:behavior.random_look_around": {"priority": 3},
        }
        files["entities/benchmark_mob.json"] = json.dumps({
            "format_version": "1.21.0",
            "minecraft:entity": {"description": {"identifier": entity, "is_spawnable": False,
                                                "is_summonable": True}, "components": components}}, indent=2)
    if not with_script:
        manifest["modules"] = manifest["modules"][:1]
        del manifest["dependencies"]
        files["manifest.json"] = json.dumps(manifest, indent=2)
        del files["scripts/config.js"], files["scripts/main.js"]
    digest = hashlib.sha256()
    for path, body in sorted(files.items()):
        file = folder / path
        file.parent.mkdir(parents=True, exist_ok=True)
        data = (body.rstrip() + "\n").encode()
        file.write_bytes(data)
        digest.update(path.encode() + b"\0" + data + b"\0")
    return {"channel": channel, "pack_id": uid("pack"), "version": [0, 1, 0],
            "script_api": SCRIPT_API if with_script else None, "sha256": digest.hexdigest()}


def distribute(pack_count, weight, fixed):
    active = min(pack_count, weight) if fixed else pack_count
    if not active:
        return []
    if not fixed:
        return [weight] * active
    return [weight // active + (index < weight % active) for index in range(active)]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--mode", choices=MODES)
    parser.add_argument("--count", type=int, choices=range(1, MAX_PACKS + 1), default=1)
    args = parser.parse_args()
    for mode in [args.mode] if args.mode else MODES:
        for index in range(1, args.count + 1):
            print(json.dumps(generate(mode, index, args.destination)))
