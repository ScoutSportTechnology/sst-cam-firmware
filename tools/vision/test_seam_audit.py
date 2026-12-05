"""End-to-end scorer/audit reconciliation with an oracle-only synthetic replay."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


@unittest.skipUnless(os.environ.get("SST_VISION_AUDIT_BIN") and
                     os.environ.get("SST_VISION_EVALUATE_BIN"),
                     "set SST_VISION_AUDIT_BIN and SST_VISION_EVALUATE_BIN in container")
class AuditTests(unittest.TestCase):
    def test_rejects_missing_replay_pair_before_producing_metrics(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            replay, truth, out = (root / name for name in ("replay.jsonl", "truth.jsonl", "out.json"))
            replay.write_text(json.dumps({"schema_version": 1, "source": "oracle",
                "params": {}, "cameras": [{"id": i, "width": 3840, "height": 2160}
                for i in range(2)]}) + "\n")
            truth.write_text(json.dumps({"schema_version": 1, "frame_width": 4096,
                                         "frame_height": 1080}) + "\n" +
                             json.dumps({"pair_id": 0, "sensor_timestamp_ns": 0,
                                         "persons": []}) + "\n")
            failed = subprocess.run(["qemu-aarch64-static", "-L", "/l4t/targetfs",
                os.environ["SST_VISION_AUDIT_BIN"], str(replay), str(truth), "split", str(out)],
                capture_output=True, text=True)
            self.assertNotEqual(failed.returncode, 0)
            self.assertFalse(out.exists())

    def test_reconciles_switches_and_visibility(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            replay, truth = root / "replay.jsonl", root / "truth.jsonl"
            header = {"schema_version": 1, "cameras": [
                {"id": i, "width": 3840, "height": 2160} for i in range(2)],
                "source": "oracle", "params": {}}
            rows = [
                {"pair_id": i, "sensor_timestamp_ns": i * 40_000_000, "source_id": "oracle",
                   "inference_latency_ns": 0, "detections": [
                       {"camera": 0, "class": "person", "role": "unknown", "confidence": 1,
                        "box": {"x": 100, "y": 200, "w": 50, "h": 100}},
                       {"camera": 0, "class": "person", "role": "unknown", "confidence": 1,
                        "box": {"x": 300, "y": 200, "w": 50, "h": 100}}]}
                  for i in range(3)]
            replay.write_text("\n".join(map(json.dumps, [header, *rows])) + "\n")
            truth.write_text("\n".join(map(json.dumps, [
                {"schema_version": 1, "frame_width": 4096, "frame_height": 1080},
                *[{"pair_id": i, "sensor_timestamp_ns": i * 40_000_000, "persons": [
                    {"id": 7, "box": {"x": 100 * 4096 / 7500, "y": 100,
                                      "w": 50 * 4096 / 7500, "h": 50}},
                    {"id": 8, "box": {"x": 300 * 4096 / 7500, "y": 100,
                                      "w": 50 * 4096 / 7500, "h": 50}}]}
                  for i in range(3)],
            ])) + "\n")
            out = root / "audit.json"
            subprocess.run(["qemu-aarch64-static", "-L", "/l4t/targetfs",
                            os.environ["SST_VISION_AUDIT_BIN"], str(replay), str(truth),
                            "left", str(out)], check=True)
            result = json.loads(out.read_text())
            self.assertEqual(result["frames"], 3)
            self.assertEqual(result["full"]["gt_instances"], 6)
            self.assertEqual(result["visible"]["gt_instances"], 6)
            self.assertEqual(sum(result["cause_counts"].values()), result["full"]["id_switches"])
            self.assertEqual(len(result["events"]), result["full"]["id_switches"])
            self.assertEqual(result["full"]["matched_instances"], 6)
            header["schema_version"] = 2
            header["geometry"] = {"width": 7500, "height": 2160,
                                  "max_reprojection_error_px": 0,
                                  "cameras": [{"id": i, "width": 3840, "height": 2160,
                                               "offset_x": i * 3660, "offset_y": 0}
                                              for i in range(2)]}
            replay.write_text("\n".join(map(json.dumps, [header, *rows])) + "\n")
            canonical = subprocess.run(["qemu-aarch64-static", "-L", "/l4t/targetfs",
                os.environ["SST_VISION_EVALUATE_BIN"], str(replay), str(truth)],
                check=True, capture_output=True, text=True)
            metrics = json.loads(canonical.stdout)
            self.assertEqual(result["full"]["id_switches"], metrics["id_switches"])
            self.assertEqual(result["full"]["matched_instances"], metrics["matched_instances"])


if __name__ == "__main__":
    unittest.main()
