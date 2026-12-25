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

    # Stage 1: plan-chunks CLI checks
    plan = json.loads(subprocess.check_output([exe, "plan-chunks", "-1", "0", "exact", "5", "circle"]))
    assert plan["center_chunk"] == [-1, 0] and plan["requested_count"] == 5 and len(plan["coordinates"]) == 5
    bad_plan = subprocess.run([exe, "plan-chunks", "0", "0", "radius", "99", "square"], capture_output=True)
    assert bad_plan.returncode != 0

    # Stage 1: inspect-dependencies CLI checks (duplicate UUID, missing dep, version mismatch, cycle)
    deps_root = root / "deps"
    p_a = deps_root / "a"
    p_b = deps_root / "b"
    p_dup = deps_root / "dup"
    p_miss = deps_root / "miss"
    for d in (p_a, p_b, p_dup, p_miss):
        d.mkdir(parents=True)
    (p_a / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"uuid": "11111111-1111-1111-1111-111111111111", "version": [1, 0, 0]},
        "dependencies": [{"uuid": "22222222-2222-2222-2222-222222222222", "version": [2, 0, 0]}],
    }))
    (p_b / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"uuid": "22222222-2222-2222-2222-222222222222", "version": [1, 0, 0]},
        "dependencies": [{"uuid": "11111111-1111-1111-1111-111111111111", "version": [1, 0, 0]}],
    }))
    (p_dup / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"uuid": "11111111-1111-1111-1111-111111111111", "version": [1, 0, 0]},
    }))
    (p_miss / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"uuid": "33333333-3333-3333-3333-333333333333", "version": [1, 0, 0]},
        "dependencies": [{"uuid": "99999999-9999-9999-9999-999999999999", "version": [1, 0, 0]}],
    }))
    dep_report = json.loads(subprocess.check_output([exe, "inspect-dependencies", p_a, p_b, p_dup, p_miss]))
    assert dep_report["packs"] == 4, dep_report
    issues = {item["issue"] for item in dep_report["findings"]}
    assert "duplicate_uuid" in issues, dep_report
    assert "missing_dependency" in issues, dep_report
    assert "ambiguous_dependency" in issues, dep_report
    # Run clean pair without duplicate to check version mismatch + cycle detection directly
    pair_report = json.loads(subprocess.check_output([exe, "inspect-dependencies", p_a, p_b]))
    pair_issues = {item["issue"] for item in pair_report["findings"]}
    assert "declared_version_differs" in pair_issues, pair_report
    # Fix version on p_a so dependency graph forms a cycle
    (p_a / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"uuid": "11111111-1111-1111-1111-111111111111", "version": [1, 0, 0]},
        "dependencies": [{"uuid": "22222222-2222-2222-2222-222222222222", "version": [1, 0, 0]}],
    }))
    cycle_report = json.loads(subprocess.check_output([exe, "inspect-dependencies", p_a, p_b]))
    cycle_issues = {item["issue"] for item in cycle_report["findings"]}
    assert "cycle_or_depends_on_cycle" in cycle_issues, cycle_report

    # Stage 2: audit-addons CLI check (valid pack, active world pack, missing dep, invalid manifest)
    srv = root / "audit-srv"
    bp = srv / "behavior_packs"
    world = srv / "worlds" / "w1"
    (bp / "ok").mkdir(parents=True)
    (bp / "missing_dep").mkdir(parents=True)
    (bp / "bad").mkdir(parents=True)
    world.mkdir(parents=True)
    (bp / "ok" / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"name": "OK Pack", "uuid": "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa", "version": [1, 0, 0]},
    }))
    (bp / "missing_dep" / "manifest.json").write_text(json.dumps({
        "format_version": 2,
        "header": {"name": "Missing Dep", "uuid": "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb", "version": [1, 0, 0]},
        "dependencies": [{"uuid": "cccccccc-cccc-cccc-cccc-cccccccccccc", "version": [1, 0, 0]}],
    }))
    (bp / "bad" / "manifest.json").write_text("{invalid")
    (world / "world_behavior_packs.json").write_text(json.dumps([
        {"pack_id": "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa", "version": [1, 0, 0]},
    ]))
    audit = json.loads(subprocess.check_output([exe, "audit-addons", srv, world]))
    assert audit["compatibility_assessment"] == "inconclusive", audit
    assert len(audit["packs"]) == 3, audit
    audit_issues = {f["issue"] for f in audit["findings"]}
    assert "invalid_manifest" in audit_issues and "missing_dependency" in audit_issues, audit
