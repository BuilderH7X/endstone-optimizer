import struct
import unittest

from pregeneration_disk_probe import chunk_record_key, classify_column, persistence_verdict, terrain_records


class ChunkDiskOracleTests(unittest.TestCase):
    def test_storage_evidence_without_origin_cannot_pass_unmodified_terrain(self):
        self.assertEqual(persistence_verdict(storage_verified=True, edited_control=False),
                         "reopening_origin_unverified")
        self.assertEqual(persistence_verdict(storage_verified=True, edited_control=True), "edited_control_verified")
        self.assertEqual(persistence_verdict(storage_verified=False, edited_control=True), "storage_evidence_failed")

    def test_implicit_and_explicit_dimension_with_negative_positions(self):
        origin = struct.pack("<ii", -128, -129)
        self.assertEqual(chunk_record_key(origin + b"\x2f\xfc"), (-128, -129, 0, "2f", -4))
        self.assertEqual(chunk_record_key(origin + struct.pack("<i", 1) + b"\x36"),
                         (-128, -129, 1, "36", None))
        self.assertEqual(chunk_record_key(origin + struct.pack("<i", 0) + b"\x2b"),
                         (-128, -129, 0, "2b", None))

    def test_chunk_key_rejects_actor_digest_global_and_wrong_tag_lengths(self):
        origin = struct.pack("<ii", -128, -129)
        for key in (b"LevelChunkMetaDataDictionary", b"digp" + origin, origin + b"\x2f", origin + b"\x36\x00"):
            with self.subTest(key=key):
                self.assertIsNone(chunk_record_key(key))

    def test_auxiliary_and_seed_records_do_not_imply_terrain(self):
        self.assertEqual(classify_column([]), "no_chunk_records")
        self.assertEqual(classify_column([{"tag": "31", "size": 500}]), "auxiliary_records_only")
        self.assertEqual(classify_column([{"tag": "36", "size": 4, "value": 2},
                                          {"tag": "3c", "size": 8}]), "metadata_without_terrain")
        self.assertEqual(classify_column([{"tag": "2f", "size": 0}]), "auxiliary_records_only")
        self.assertEqual(classify_column([{"tag": "2f", "size": 13}]), "terrain_payload")
        self.assertEqual(classify_column([{"tag": "30", "size": 13}]), "terrain_payload")
        self.assertEqual(terrain_records([{"tag": "31", "size": 500}, {"tag": "2f", "size": 13}]),
                         [{"tag": "2f", "size": 13}])


if __name__ == "__main__":
    unittest.main()
