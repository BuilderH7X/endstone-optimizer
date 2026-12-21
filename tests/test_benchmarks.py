import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
from packs import MAX_PACKS, MODES, ROOT, SCRIPT_API, SCRIPT_MODES, distribute, generate


class BenchmarkPacks(unittest.TestCase):
    def test_unique_and_reproducible(self):
        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            metadata = [generate(mode, i, Path(first)) for mode in MODES for i in range(1, 51)]
            self.assertEqual(len({pack["pack_id"] for pack in metadata}), len(MODES) * 50)
            self.assertEqual(metadata[0], generate(MODES[0], 1, Path(second)))
            self.assertEqual(SCRIPT_API, "2.11.0")
            for pack in metadata:
                folder = Path(first) / pack["channel"]
                manifest = json.loads((folder / "manifest.json").read_text())
                self.assertTrue((folder / manifest["modules"][1]["entry"]).exists())
            maximum = generate(MODES[0], MAX_PACKS, Path(first))
            self.assertNotIn(maximum["pack_id"], {pack["pack_id"] for pack in metadata})
            with self.assertRaises(ValueError):
                generate(MODES[0], MAX_PACKS + 1, Path(first))

    def test_phase4_packs_preserve_legacy_workload_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            legacy = generate("dimension-repeated", 1, target)
            self.assertEqual(legacy["sha256"], "e38c1702af8badd7b71c0a779e33a0d27f36db86f66a885438dec6d447a0f536")
            for mode in SCRIPT_MODES:
                pack = generate(mode, 1, target)
                script = target / pack["channel"] / "scripts/main.js"
                self.assertIn("EO_PERSIST", script.read_text(encoding="utf-8"))
                self.assertNotEqual(legacy["sha256"], pack["sha256"])

    def test_phase5_fresh_and_saved_world_request_the_same_regions(self):
        scenarios = json.loads((ROOT / "scenarios/phase5.json").read_text(encoding="utf-8"))
        fresh = scenarios["world-chunk-ramp"]
        saved = scenarios["world-chunk-reload"]
        self.assertEqual(fresh["prepare"], saved["prepare"])
        self.assertEqual(8, len(set(fresh["prepare"])))
        self.assertTrue(saved["clear_tick_areas"] and saved["template_required"])

    def test_behavior_only_fixture_has_entity_data_without_a_script_module(self):
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            pack = generate("custom-entity-ai", 1, target, with_script=False)
            source = target / pack["channel"]
            manifest = json.loads((source / "manifest.json").read_text())
            self.assertEqual(["data"], [module["type"] for module in manifest["modules"]])
            self.assertNotIn("dependencies", manifest)
            self.assertFalse((source / "scripts").exists())
            self.assertTrue((source / "entities/benchmark_mob.json").is_file())
            self.assertIsNone(pack["script_api"])

    def test_scaled_and_fixed_work(self):
        self.assertEqual(distribute(0, 8, False), [])
        self.assertEqual(distribute(3, 8, False), [8, 8, 8])
        self.assertEqual(distribute(3, 8, True), [3, 3, 2])
        self.assertEqual(distribute(50, 2, True), [1, 1])


if __name__ == "__main__":
    unittest.main()
