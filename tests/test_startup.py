"""Checks for startup event provenance and deterministic mixed pack counts."""

import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
from startup import add_workload, aggregate, observation


class StartupTests(unittest.TestCase):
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
