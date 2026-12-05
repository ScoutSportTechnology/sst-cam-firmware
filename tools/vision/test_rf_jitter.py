"""Detector jitter measurement mirrors the firmware's clip-aware split residual."""

import json
from pathlib import Path
import tempfile
import unittest

import rf_jitter


def det(camera, x, y, w, h):
    return {"camera": camera, "class": "person", "role": "unknown", "confidence": 0.9,
            "box": {"x": x, "y": y, "w": w, "h": h}}


class ResidualTests(unittest.TestCase):
    def test_full_views_use_worst_edge(self):
        self.assertEqual(rf_jitter.residual(det(0, 3700, 900, 40, 100),
                                            det(1, 43, 902, 40, 100)), 3)

    def test_clipped_edge_only_bounds_from_one_side(self):
        # Camera 0 clipped at 3840; camera 1's true right edge 3860 lies beyond it: agreement.
        self.assertEqual(rf_jitter.residual(det(0, 3820, 900, 20, 100),
                                            det(1, 160, 900, 40, 100)), 0)
        # A camera-1 right edge at 3830 cannot be the same person as a box cut off at 3840.
        self.assertEqual(rf_jitter.residual(det(0, 3800, 900, 40, 100),
                                            det(1, 130, 900, 40, 100)), 10)

    def test_declared_jitter_covers_p95_with_three_sigma(self):
        self.assertEqual(rf_jitter.declared_jitter([0.0] * 19 + [10.0]), 0.0)
        self.assertEqual(rf_jitter.declared_jitter([7.0] * 20), 2.0)


class MeasureTests(unittest.TestCase):
    def test_measures_gt_confirmed_duplicate_and_stamps_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            replay, truth, out = root / "r.jsonl", root / "t.jsonl", root / "o.jsonl"
            # GT person at panorama x 3700..3740 (source 1974.5.. scaled), y 900..1000.
            source_x = 3700 * 4096 / 7500
            replay.write_text("\n".join(map(json.dumps, [
                {"schema_version": 2, "source": "rf", "params": {}},
                {"pair_id": 0, "detections": [det(0, 3700, 900, 40, 100),
                                              det(1, 44, 901, 40, 100)]}])) + "\n")
            truth.write_text("\n".join(map(json.dumps, [
                {"schema_version": 1},
                {"pair_id": 0, "persons": [{"id": 1, "box": {
                    "x": source_x, "y": 450, "w": 40 * 4096 / 7500, "h": 50}}]}])) + "\n")
            residuals = rf_jitter.duplicate_residuals(replay, truth)
            self.assertEqual(len(residuals), 1)
            self.assertAlmostEqual(residuals[0], 4)
            rf_jitter.stamp(replay, out, 1.0, "test")
            header, row = out.read_text().splitlines()
            self.assertEqual(json.loads(header)["params"]["jitter_px"], 1.0)
            self.assertEqual(json.loads(row)["pair_id"], 0)
            with self.assertRaises(ValueError):
                rf_jitter.stamp(replay, out, 51, "too big")


if __name__ == "__main__":
    unittest.main()
