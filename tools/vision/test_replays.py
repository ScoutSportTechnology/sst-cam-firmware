"""Contract tests for offline SoccerTrack replay generation."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import sys
import replays


class ReplayTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.gt = self.root / "117093.txt"
        self.gt.write_text(
            "0,11,1990,100,20,40,-1,-1,-1,-1\n"
            "0,12,100,50,10,10,-1,-1,-1,-1\n"
            "1,11,2000,100,20,40,-1,-1,-1,-1\n"
            "2,13,4090,100,20,40,-1,-1,-1,-1\n"
        )

    def read_jsonl(self, path):
        return [json.loads(line) for line in path.read_text().splitlines()]

    def test_oracle_clips_seam_and_edges_without_track_ids(self):
        output = self.root / "oracle.jsonl"
        sidecar = self.root / "gt.jsonl"
        replays.generate_gt(self.gt, "117093", [0, 1, 2], sidecar)
        replays.generate_oracle(self.gt, "117093", [0, 1, 2], output)
        header, first, second, third = self.read_jsonl(output)
        self.assertEqual(header["schema_version"], 1)
        self.assertEqual(header["cameras"], [{"id": 0, "width": 3840, "height": 2160}, {"id": 1, "width": 3840, "height": 2160}])
        self.assertEqual(first["pair_id"], 0)
        self.assertEqual(first["sensor_timestamp_ns"], 0)
        seam = [d for d in first["detections"] if d["box"]["y"] == 200]
        self.assertEqual([(d["camera"], d["box"]["x"], d["box"]["w"]) for d in seam],
                         [(0, 3643.798828125, 36.62109375), (1, 0.0, 20.419921875)])
        self.assertEqual(second["sensor_timestamp_ns"], 40_000_000)
        self.assertEqual(len(third["detections"]), 1)
        self.assertEqual(third["detections"][0]["camera"], 1)
        self.assertNotIn('"id":11', output.read_text())
        self.assertNotIn('"id":12', output.read_text())
        self.assertEqual(self.read_jsonl(sidecar), [
            {"schema_version": 1, "frame_width": 4096, "frame_height": 1080, "fps": 25, "source": "SoccerTrack v2/117093"},
            {"pair_id": 0, "sensor_timestamp_ns": 0, "persons": [
                {"id": 11, "box": {"x": 1990.0, "y": 100.0, "w": 20.0, "h": 40.0}},
                {"id": 12, "box": {"x": 100.0, "y": 50.0, "w": 10.0, "h": 10.0}}]},
            {"pair_id": 1, "sensor_timestamp_ns": 40_000_000, "persons": [
                {"id": 11, "box": {"x": 2000.0, "y": 100.0, "w": 20.0, "h": 40.0}}]},
            {"pair_id": 2, "sensor_timestamp_ns": 80_000_000, "persons": [
                {"id": 13, "box": {"x": 4090.0, "y": 100.0, "w": 20.0, "h": 40.0}}]},
        ])

    def test_noise_is_seeded_and_valid_without_ids(self):
        a, b, c = [self.root / f"noise-{i}.jsonl" for i in range(3)]
        opts = dict(miss_rate=0.3, jitter_px=7, false_positives=2)
        replays.generate_noisy(self.gt, "117093", range(3), a, seed=9, **opts)
        replays.generate_noisy(self.gt, "117093", range(3), b, seed=9, **opts)
        replays.generate_noisy(self.gt, "117093", range(3), c, seed=10, **opts)
        self.assertEqual(a.read_bytes(), b.read_bytes())
        self.assertNotEqual(a.read_bytes(), c.read_bytes())
        for frame in self.read_jsonl(a)[1:]:
            self.assertEqual(frame.keys(), {"pair_id", "sensor_timestamp_ns", "source_id", "inference_latency_ns", "detections"})
            for det in frame["detections"]:
                box = det["box"]
                self.assertEqual(det.keys(), {"camera", "class", "role", "box", "confidence"})
                self.assertGreater(box["w"], 0)
                self.assertGreater(box["h"], 0)
                self.assertGreaterEqual(box["x"], 0)
                self.assertLessEqual(box["x"] + box["w"], 3840)
                self.assertLessEqual(box["y"] + box["h"], 2160)
        for frame in self.read_jsonl(a)[1:]:
            self.assertNotIn("id", frame)
            self.assertTrue(all("id" not in det for det in frame["detections"]))

    def test_cli_keeps_distinct_noise_levels_and_sample_windows(self):
        media = self.root / "media"
        media.mkdir()
        (media / "117093.txt").write_bytes(self.gt.read_bytes())
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "noisy",
                "--start", "0", "--count", "3", "--stride", "10", "--miss-rate", "0.05"]):
            replays.main()
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "noisy",
                "--start", "0", "--count", "3", "--stride", "10", "--miss-rate", "0.30"]):
            replays.main()
        files = sorted((self.root / "replays").glob("*noisy*.jsonl"))
        self.assertEqual([f.name for f in files], [
            "117093-noisy-miss0.05-f0-n3-s10.jsonl",
            "117093-noisy-miss0.3-f0-n3-s10.jsonl",
        ])
        for file, level in zip(files, (0.05, 0.3)):
            rows = self.read_jsonl(file)
            self.assertEqual(rows[0]["params"]["miss_rate"], level)
            self.assertEqual([row["pair_id"] for row in rows[1:]], [0, 10, 20])
        self.assertEqual([row["pair_id"] for row in self.read_jsonl(
            self.root / "replays" / "117093-gt-f0-n3-s10.jsonl")[1:]], [0, 10, 20])

    def test_rf_adapter_filters_coco_classes_and_clips_boxes(self):
        class Predictions:
            class_id = [1, 37, 2, 1]
            confidence = [0.8, 0.65, 0.9, 0.8]
            xyxy = [[10, 20, 30, 50], [-1, 4, 8, 12], [0, 0, 20, 20], [4000, 0, 4010, 10]]

        result = replays.rf_detections(Predictions(), camera=1)
        self.assertEqual(result, [
            {"camera": 1, "class": "person", "role": "unknown", "box": {"x": 10.0, "y": 20.0, "w": 20.0, "h": 30.0}, "confidence": 0.8},
            {"camera": 1, "class": "ball", "role": "unknown", "box": {"x": 0.0, "y": 4.0, "w": 8.0, "h": 8.0}, "confidence": 0.65},
        ])

    def test_replay_records_have_no_ground_truth_ids_even_when_empty(self):
        self.gt.write_text("0,42,100,50,10,10,-1,-1,-1,-1\n")
        path = self.root / "replay.jsonl"
        replays.generate_oracle(self.gt, "117093", [0, 1], path)
        self.assertEqual(len(self.read_jsonl(path)[2]["detections"]), 0)
        self.assertNotIn('"id":42', path.read_text())


if __name__ == "__main__":
    unittest.main()
