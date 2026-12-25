"""Verify a packaged 1.0.0 -> 1.1.0 -> 1.0.0 transition in a disposable world."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
from types import SimpleNamespace
from urllib.request import urlopen
from zipfile import ZipFile

from integration_smoke import PINNED_BDS, generate, sha256, stage, start, wait_for_spawn_fixture
from release_package import PLATFORMS, verify

PREVIOUS = {
    "windows-x64": ("endstone-optimizer-v1.0.0-windows-x64.zip",
                    "c8032ea0929241ce39c71424131c1998c17c99c47aac2ce728fc2349f5607571"),
    "linux-x86-64": ("endstone-optimizer-v1.0.0-linux-x86-64.zip",
                     "956186aae8f10e84893715bd85334be06746fc644b86a26f8c0652aaf4ecbc53"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("archive", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--port", type=int, default=31930)
    args = parser.parse_args()
    platform = "windows-x64" if os.name == "nt" else "linux-x86-64"
    payload, _ = PLATFORMS[platform]
    executable = "bedrock_server.exe" if os.name == "nt" else "bedrock_server"
    build, digest = PINNED_BDS[os.name]
    runtime = args.runtime.resolve(strict=True)
    if sha256(runtime / executable) != digest:
        raise RuntimeError("Unverified BDS executable")
    directory = args.out.resolve()
    candidate = directory / "candidate"
    verify(args.archive, platform, candidate)
    name, previous_digest = PREVIOUS[platform]
    old_zip = directory / name
    url = f"https://github.com/BuilderH7X/endstone-optimizer/releases/download/v1.0.0/{name}"
    with urlopen(url, timeout=45) as source:
        data = source.read(32 * 1024 * 1024 + 1)
    if len(data) > 32 * 1024 * 1024:
        raise RuntimeError("Previous package exceeded download limit")
    old_zip.write_bytes(data)
    actual_digest = sha256(old_zip)
    if actual_digest != previous_digest:
        raise RuntimeError(f"Unverified v1.0.0 package ({len(data)} bytes, SHA-256 {actual_digest})")
    old_plugin = directory / payload
    with ZipFile(old_zip) as previous:
        old_plugin.write_bytes(previous.read(payload))

    folder = directory / "server"
    stage(SimpleNamespace(runtime=runtime, plugin=candidate / payload, seed=4310926,
                          world_template=None, packs=1, duration=10, extended=False,
                          incidents=False, monitoring_off=False), folder, "D",
          {"mode": "script-computation"}, args.port, executable)
    pack = generate("script-properties", 1, folder / "behavior_packs")
    channel = pack["channel"]
    world = folder / "worlds/eo-bench"
    (world / "world_behavior_packs.json").write_text(json.dumps([
        {key: pack[key] for key in ("pack_id", "version")}]), encoding="utf-8")
    config = folder / "plugins/optimizer/config.json"
    config.unlink()

    for version, binary, label in (("1.1.0", candidate / payload, "clean"),
                                   ("1.0.0", old_plugin, "previous"),
                                   ("1.1.0", candidate / payload, "upgrade"),
                                   ("1.0.0", old_plugin, "rollback")):
        shutil.copy2(binary, folder / "plugins" / payload)
        if label == "previous":
            config.write_text('{"schema_version":2,"telemetry":{"history_capacity":320}}\n', encoding="utf-8")
        snapshot = config.read_bytes() if config.exists() else None
        server = start(folder, directory, label)
        try:
            server.wait(rf"Build ID: {build}\b", timeout=120)
            server.wait(r"Server started\.", timeout=120)
            server.request("eo version", rf"Endstone Optimizer v{re.escape(version)}\b")
            server.request("eo status", "active modules 0")
            if label == "clean" and json.loads(config.read_text(encoding="utf-8"))["schema_version"] != 3:
                raise RuntimeError("Clean install did not create the current configuration")
            if snapshot is not None and config.read_bytes() != snapshot:
                raise RuntimeError("Startup overwrote existing configuration")
            if label != "clean":
                server.request("eo reload", "Configuration reloaded")
            if label == "clean":
                server.request("tickingarea add circle 8 64 8 1 eo_upgrade true", "Added ticking area")
            wait_for_spawn_fixture(server)
            verb = "store" if label == "clean" else "verify"
            outcome = server.request(f"scriptevent eobench:{channel} {verb}",
                                     rf"EO_PERSIST {channel} {verb} (passed|failed)")
            if outcome[1] != "passed":
                raise RuntimeError(f"Saved world property was incorrect during {label}")
            # The fixture clears the property after verification. Persist it again for the next startup.
            if label in {"previous", "upgrade"}:
                server.request(f"scriptevent eobench:{channel} store", rf"EO_PERSIST {channel} store passed")
        finally:
            result = server.close()
        if not result["graceful_shutdown"]:
            raise RuntimeError(f"Unclean shutdown during {label}")
        print(f"{label}: v{version} on BDS build {build}, world properties {verb}, clean stop", flush=True)


if __name__ == "__main__":
    main()
