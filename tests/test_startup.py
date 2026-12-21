"""Checks for startup event provenance and deterministic mixed pack counts."""

import base64
import gzip
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
from startup import add_workload, aggregate, observation
from startup_io import summarize
from script_memory import read_capture


class StartupTests(unittest.TestCase):
    def test_file_trace_is_bounded_to_startup_and_exports_only_aggregates(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "trace"
            path.write_text('10.10 openat(AT_FDCWD</fixture>, "resource_packs/private/manifest.json", O_RDONLY) = 3 <0.000020>\n'
                            '10.60 openat(AT_FDCWD</fixture>, "resource_packs/private/manifest.json", O_RDONLY) = 3 <0.000040>\n'
                            '10.70 newfstatat(AT_FDCWD</fixture>, "worlds/missing", 0, 0) = -1 ENOENT <0.000003>\n'
                            '11.20 openat(AT_FDCWD, "/outside", O_RDONLY) = 3 <0.000050>\n')
            report = summarize([path], 10, 10.5, 11)
        self.assertEqual(report["repeated_successful_opens"], 1)
        self.assertEqual(sum(group["calls"] for group in report["groups"]), 3)
        self.assertEqual(sum(group["failed"] for group in report["groups"]), 1)
        self.assertNotIn("private", json.dumps(report))

    def test_only_observed_milestones_are_recorded(self):
        events = {}
        observation("EO_STARTUP v1 plugin_load_end 42", .5, events, True)
        observation("[INFO] Server started.", 1.25, events, True)
        observation("[INFO] Server started.", 1.75, events, True)
        self.assertEqual(events, {"plugin_load_end": {"elapsed_s": .5, "callback_elapsed_us": 42},
                                  "server_ready_reported": {"elapsed_s": 1.25}})
        events.clear()
        observation("EO_STARTUP v1 plugin_load_end 42", .5, events, False)
        self.assertEqual(events, {})

    def test_repeated_summary_separates_fresh_and_reopened_worlds(self):
        trials = [{"packs": 10, "variant": "light", "world": world,
                   "events": {"server_ready_reported": {"elapsed_s": seconds}}}
                  for world, seconds in [("fresh", 2), ("reopened", 1), ("fresh", 4)]]
        fresh, reopened = aggregate(trials)
        self.assertEqual((3, 4, 2), (fresh["median_s"], fresh["p95_s"], fresh["n"]))
        self.assertIsNone(reopened["stdev_s"])

    def test_cache_comparison_includes_prefetch_cost(self):
        common = {"packs": 0, "variant": "stock", "world": "fresh",
                  "events": {"server_ready_reported": {"elapsed_s": 1}}}
        cold, warm = aggregate([common | {"cache_mode": "cold"},
                                common | {"cache_mode": "warm", "prefetch_s": .2}])
        self.assertEqual((1, 1.2), (cold["median_s"], warm["median_s"]))

    def test_script_memory_capture_exports_only_allowed_stats(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "diagnostics_fixture.mcstats"
            stats = [
                {"name": "runtime_memory", "children": [
                    {"name": "used", "values": [12]},
                    {"name": "allocated", "values": [15]},
                ]},
                {"name": "scripting_engine", "children": [{"name": "Object Count", "values": [3]}]},
                {"name": "private_path", "children": [{"name": "/fixture/private", "values": [123]}]},
            ]
            encoded = base64.b64encode(gzip.compress(json.dumps({"stats": stats}).encode())).decode()
            path.write_text(json.dumps({"encoding": "base64-gzip"}) + "\n" + encoded + "\n" + encoded)
            report = read_capture(path)
            self.assertEqual({"runtime_memory.used", "runtime_memory.allocated", "scripting_engine.Object Count"},
                             report.keys())
            self.assertEqual(2, report["runtime_memory.used"]["samples"])
            self.assertEqual(12, report["runtime_memory.used"]["median"])

    def test_mixed_payloads_are_repeatable(self):
        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            left, right = Path(first), Path(second)
            for target in (left, right):
                (target / "worlds/eo-bench").mkdir(parents=True)
            packs = add_workload(left, 50)
            self.assertEqual(packs, add_workload(right, 50))
            self.assertEqual(50, len({pack["sha256"] for pack in packs}))
            self.assertEqual({"script", "behavior", "resource"}, {pack["kind"] for pack in packs})
            resources = json.loads((left / "worlds/eo-bench/world_resource_packs.json").read_text())
            self.assertEqual(16, len(resources))


if __name__ == "__main__":
    unittest.main()
