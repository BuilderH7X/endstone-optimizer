import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks/tools"))
from analyze import attribution, compare, compare_profiles, html, inventory
from profiles import graph, parse


def field(n, item):
    assert 0 < n < 16 and len(item) < 128
    return bytes([(n << 3) | 2, len(item)]) + item


class Analysis(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def script(self, bad=False, recursive=False):
        file = self.root / "fixture.cpuprofile"
        nodes = [{"id": 0, "children": [4], "callFrame": {"functionName": "</script>",
                                                          "url": "file:///behavior_packs/demo/script.js"}},
                 {"id": 4, "callFrame": {"functionName": "World::getDimension", "url": "main.js"}}]
        if recursive:
            nodes[1]["children"] = [0]
        file.write_text(json.dumps({"nodes": nodes, "samples": [0, 4, 7], "timeDeltas": [1, 3, -2 if bad else 2],
                                    "startTime": 1_798_459_090_000_000, "endTime": 1_798_459_091_000_000}))
        return file

    def test_script_inclusive_self_references_and_epoch(self):
        profile = parse(self.script())
        nodes = profile["threads"][0]["nodes"]
        self.assertEqual([n["self"] for n in nodes], [1, 3])
        self.assertEqual([n["inclusive"] for n in nodes], [4, 3])
        self.assertEqual(profile["invalid_references"], 1)
        self.assertEqual(profile["duration_s"], 1)
        self.assertEqual(profile["sample_count"], 2)
        self.assertEqual(nodes[1]["module"], "Native Script API")
        with self.assertRaises(ValueError):
            parse(self.script(bad=True))
        with self.assertRaises(ValueError):
            parse(self.script(recursive=True))

    def test_native_wire_parser(self):
        child = field(3, b"bedrock_server.exe") + field(4, b"0x123") + field(8, struct.pack("<d", 2))
        thread = field(1, b"Server thread") + field(3, child) + field(4, struct.pack("<d", 2)) + field(5, b"\0")
        profile_path = self.root / "test.sparkprofile"
        profile_path.write_bytes(field(1, b"") + field(2, thread))
        product = parse(profile_path)
        self.assertEqual(product["unit"], "weighted_ms")
        row = product["threads"][0]["hotspots"][0]
        self.assertEqual((row["self"], row["confidence"], row["samples"]), (2, "unresolved", None))
        with self.assertRaises(ValueError):
            compare_profiles(product, parse(self.script()))
        profile_path.write_bytes(profile_path.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            parse(profile_path)

    def test_inventory_and_attribution(self):
        pack = self.root / "behavior_packs/demo"
        world = self.root / "worlds/test"
        pack.mkdir(parents=True)
        world.mkdir(parents=True)
        manifest = {"header": {"uuid": "pack-id", "name": "Demo", "version": [0, 1, 0]},
                    "modules": [{"type": "script", "entry": "script.js"}]}
        (pack / "manifest.json").write_text(json.dumps(manifest))
        (pack / "script.js").write_text('obj.getDimension(); "obj.getEntities()";')
        (world / "world_behavior_packs.json").write_text(json.dumps([{"pack_id": "pack-id", "version": [0, 1, 0]}]))
        inventory_rows = inventory(self.root, world, True)
        self.assertTrue(inventory_rows[0]["active"])
        self.assertEqual(inventory_rows[0]["static_advice"][0]["operation"], "getDimension")
        profiles = [parse(self.script())]
        self.assertEqual({entry["confidence"] for entry in attribution(profiles, inventory_rows)}, {"probable", "unknown"})
        ambiguous = inventory_rows + [dict(inventory_rows[0], uuid="other")]
        self.assertIn("ambiguous", {row["confidence"] for row in attribution(profiles, ambiguous)})
        rendered = html({"profiles": profiles, "packs": inventory_rows, "attribution": [], "telemetry": None})
        self.assertIn("&lt;/script&gt;", rendered)
        self.assertIn(r"\u003c/script>", rendered)

    def test_bad_graph_and_report_comparison(self):
        with self.assertRaises(ValueError):
            graph([{"children": [1]}, {"children": [0]}], [])
        metrics = compare({"scenario": "demo", "sampled_mspt_mean": 2}, {"scenario": "demo", "sampled_mspt_mean": 3})
        self.assertEqual(metrics["metrics"]["sampled_mspt_mean"]["percent"], 50)
        with self.assertRaises(ValueError):
            compare({"scenario": "demo"}, {"scenario": "different"})


if __name__ == "__main__":
    unittest.main()
