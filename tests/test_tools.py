"""End-to-end smoke for the native toolkit's read-only paths."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()

def plan(x, z, mode, amount, shape):
    return json.loads(subprocess.check_output([exe, "plan-chunks", str(x), str(z), mode, str(amount), shape]))

assert plan(-1, -17, "radius", 0, "circle")["coordinates"] == [[-1, -2]]
assert plan(-16, 16, "radius", 1, "circle")["requested_count"] == 5
assert plan(0, 0, "radius", 1, "square")["requested_count"] == 9
for size in (100, 500, 1000, 5000):
    for shape in ("square", "circle"):
        chunk_plan = plan(-1, 31, "exact", size, shape)
        coordinates = chunk_plan["coordinates"]
        assert chunk_plan["center_chunk"] == coordinates[0] == [-1, 1]
        assert len(set(map(tuple, coordinates))) == size
        assert coordinates[:100] == plan(-1, 31, "exact", 100, shape)["coordinates"]
assert subprocess.run([exe, "plan-chunks", "16000015", "0", "radius", "1", "square"],
                      capture_output=True).returncode != 0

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

    def manifest(index, dependencies=(), version=(1, 0, 0)):
        folder = root / f"chain-{index}"
        folder.mkdir(exist_ok=True)
        (folder / "manifest.json").write_text(json.dumps({
            "format_version": 2,
            "header": {"uuid": pack_uuid(index), "version": version},
            "dependencies": [{"uuid": pack_uuid(parent), "version": [1, 0, 0]} for parent in dependencies],
        }))
        return folder

    def pack_uuid(index):
        return f"00000000-0000-4000-8000-{index:012x}"

    command = [exe, "inspect-dependencies", manifest(0)]
    for index in range(1, 50):
        command.append(manifest(index, [index - 1]))
    assert json.loads(subprocess.check_output(command))["findings"] == []
    manifest(0, version=(2, 0, 0))
    issue = json.loads(subprocess.check_output(command))["findings"]
    assert len(issue) == 1 and issue[0]["issue"] == "declared_version_differs"
    manifest(0, [49])
    assert len(json.loads(subprocess.check_output(command))["findings"]) == 50
    duplicate = json.loads(subprocess.check_output([*command, command[-1]]))["findings"]
    assert any(item["issue"] == "duplicate_uuid" for item in duplicate)
    missing = json.loads(subprocess.check_output([exe, "inspect-dependencies", command[-1]]))["findings"]
    assert missing[0]["issue"] == "missing_dependency"
    (command[-1] / "manifest.json").write_text("invalid")
    assert subprocess.run(command, capture_output=True).returncode != 0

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

    sample = {"endstone": "0.11.16", "bedrock": "26.65", "api": "0.11", "os": "fixture",
              "architecture": "x86-64", "interval_ticks": 20, "profile": "safe",
              "tuning": {"properties": {"max-threads": 8}},
              "advisor": {"state": "observed", "evidence": {
                  "online_players": 0, "topology": {"os_online_logical": 12},
                  "sampled_mspt_mean": 20, "private_commit_bytes": None,
                  "working_set_bytes": 1024, "optimizer_callback_mean_us": 10}}}
    baseline = root / "baseline.json"
    current = root / "current.json"
    baseline.write_text(json.dumps(sample))
    sample["advisor"]["evidence"]["sampled_mspt_mean"] = 25
    current.write_text(json.dumps(sample))
    result = json.loads(subprocess.check_output([exe, "compare", baseline, current]))
    assert result["metadata_match"] and result["metrics"]["sampled_mspt_mean"]["review"]
    sample["tuning"]["properties"]["max-threads"] = 4
    current.write_text(json.dumps(sample))
    result = json.loads(subprocess.check_output([exe, "compare", baseline, current]))
    assert not result["metadata_match"] and result["differences"] == ["performance_properties"]

    if sys.platform == "win32":
        refused = subprocess.run([exe, "optimize-packs", properties, root, root / "unexpected"], capture_output=True)
        assert refused.returncode and b"verified Windows BDS" in refused.stderr
        assert not (root / "unexpected").exists()
