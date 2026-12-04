"""Diagnostic contract: per-view replay transforms, visibility and switch audit."""

import json
from pathlib import Path
import tempfile
import unittest

import seam_ablation


class AblationTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.replay = root / "replay.jsonl"
        self.truth = root / "truth.jsonl"
        self.replay.write_text("\n".join(map(json.dumps, [
            {"schema_version": 1, "cameras": [{"id": i, "width": 3840, "height": 2160}
                for i in range(2)], "source": "oracle", "params": {}},
            {"pair_id": 0, "sensor_timestamp_ns": 0, "source_id": "oracle",
             "inference_latency_ns": 0, "detections": [
                {"camera": 0, "class": "person", "role": "unknown", "confidence": 1,
                 "box": {"x": 3650, "y": 20, "w": 50, "h": 80}},
                {"camera": 1, "class": "person", "role": "unknown", "confidence": 1,
                 "box": {"x": 0, "y": 20, "w": 40, "h": 80}}]},
        ])) + "\n")
        self.truth.write_text("\n".join(map(json.dumps, [
            {"schema_version": 1, "frame_width": 4096, "frame_height": 1080},
            {"pair_id": 0, "sensor_timestamp_ns": 0, "persons": [
                {"id": 1, "box": {"x": 1990, "y": 10, "w": 30, "h": 40}},
                {"id": 2, "box": {"x": 3000, "y": 10, "w": 30, "h": 40}}]},
        ])) + "\n")

    def test_panorama_uses_unclipped_truth_and_one_view(self):
        out = self.replay.parent / "panorama.jsonl"
        seam_ablation.transform(self.replay, self.truth, "panorama", out)
        header, row = map(json.loads, out.read_text().splitlines())
        self.assertEqual(header["cameras"][0]["width"], 7500)
        self.assertEqual(len(row["detections"]), 2)
        self.assertTrue(all(det["camera"] == 0 for det in row["detections"]))
        self.assertAlmostEqual(row["detections"][0]["box"]["x"], 1990 * 7500 / 4096)
        self.assertNotIn("id", row["detections"][0])

    def test_half_only_preserves_original_clipped_detection_and_full_gt(self):
        out = self.replay.parent / "right.jsonl"
        seam_ablation.transform(self.replay, self.truth, "right", out)
        _, row = map(json.loads, out.read_text().splitlines())
        self.assertEqual(len(row["detections"]), 1)
        self.assertEqual(row["detections"][0]["camera"], 1)
        self.assertEqual(row["detections"][0]["box"]["w"], 40)
        self.assertTrue(seam_ablation.visible({"x": 3000, "w": 30}, "right"))
        self.assertFalse(seam_ablation.visible({"x": 3000, "w": 30}, "left"))
        self.assertTrue(seam_ablation.visible({"x": 1990, "w": 30}, "left"))
        self.assertTrue(seam_ablation.visible({"x": 1990, "w": 30}, "right"))

    def test_location_is_current_center_only_not_cause_or_previous_center(self):
        event = {"current_gt_x": 3850, "previous_gt_x": 3750,
                 "previous_track_id": 1, "track_id": 2, "pair_id": 3,
                 "gt_id": 7, "previous_pair_id": 2}
        self.assertEqual(seam_ablation.location(event), "elsewhere")
        event["current_gt_x"] = 3660
        self.assertEqual(seam_ablation.location(event), "seam")
        event["current_gt_x"] = 3840
        self.assertEqual(seam_ablation.location(event), "seam")
        self.assertEqual(seam_ablation.cause(event, []), "unknown/mixed")

    def test_birth_history_does_not_infer_seam_location_of_later_switch(self):
        event = {"current_gt_x": 4100, "previous_gt_x": 4000,
                 "previous_track_id": 1, "track_id": 2, "pair_id": 7,
                 "gt_id": 7, "previous_pair_id": 6}
        history = [{"pair_id": 5, "tracks": [{"id": 2, "box": {"x": 3700, "w": 30}}]}]
        self.assertEqual(seam_ablation.location(event), "elsewhere")
        self.assertEqual(seam_ablation.cause(event, history), "unknown/mixed")


if __name__ == "__main__":
    unittest.main()
