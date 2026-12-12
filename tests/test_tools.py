"""End-to-end smoke for the native toolkit's read-only paths."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()

with tempfile.TemporaryDirectory(prefix="optimizer tools ") as temporary:
    root = Path(temporary)
    pack = root / "pack"
    pack.mkdir()
    (pack / "manifest.json").write_text(json.dumps({
        "header": {"uuid": "test-pack", "version": [1, 0, 0]},
        "modules": [{"type": "script", "entry": "main.js"}],
    }))
    (pack / "main.js").write_text("""import { world as serverWorld } from '@minecraft/server';
// serverWorld.getDimension("ignore")
const text = 'serverWorld.getDimension("ignore")';
const pattern = /serverWorld.getDimension/;
serverWorld.getDimension("overworld");
serverWorld.getDimension("overworld");
""")
    profile = root / "profile.json"
    profile.write_text(json.dumps({"schema_version": 2, "attribution": [
        {"pack_uuid": "test-pack", "confidence": "probable", "samples": 5, "delta_us": 20, "hotspots": ["tick"]},
        {"pack_uuid": "unknown-pack", "confidence": "probable", "samples": 20, "delta_us": 20, "hotspots": []},
    ]}))
    result = json.loads(subprocess.check_output([exe, "inspect", pack, profile]))
    assert len(result["source_findings"]) == 1, result
    first = result["source_findings"][0]
    assert first["sites_in_file"] == 2 and first["line"] == 5
    assert len(result["profile_evidence"]) == 1 and result["profile_evidence"][0]["samples"] == 5

    properties = root / "server.properties"
    raw = b"# original\r\nmax-threads = 2\r\ntick-distance=8\nunknown=preserved\n"
    properties.write_bytes(raw)
    proposal = root / "proposal.json"
    proposal.write_bytes(subprocess.check_output([exe, "tune", "extreme", properties]))
    reviewed = root / "out"
    subprocess.run([exe, "review", properties, proposal, reviewed], check=True)
    actual = (reviewed / "server.properties.reviewed").read_bytes()
    assert b"tick-distance=4\nunknown=preserved\n" in actual
    assert properties.read_bytes() == raw
    refused = subprocess.run([exe, "review", properties, proposal, reviewed], capture_output=True)
    assert refused.returncode and (reviewed / "server.properties.reviewed").read_bytes() == actual
