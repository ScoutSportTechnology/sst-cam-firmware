"""Evidence-only switch classification; reject ambiguous causal labels."""

import json
from pathlib import Path
import tempfile
import unittest

import seam_cause


class CauseTests(unittest.TestCase):
    def test_reciprocal_distinct_gt_swap_is_close_player_swap(self):
        first = {"pair_id": 5, "gt_id": 1, "previous_track_id": 11, "track_id": 12,
                 "location": "elsewhere", "old_id_present": True}
        second = {"pair_id": 5, "gt_id": 2, "previous_track_id": 12, "track_id": 11,
                  "location": "elsewhere", "old_id_present": True}
        boxes = {1: {"x": 100, "y": 100, "w": 30, "h": 70},
                 2: {"x": 112, "y": 100, "w": 30, "h": 70}}
        self.assertEqual(seam_cause.classify(first, [first, second], boxes, [], []),
                         "close-player swap")
        boxes[2]["x"] = 1000
        self.assertEqual(seam_cause.classify(first, [first, second], boxes, [], []),
                         "unknown/mixed")

    def test_two_seam_view_duplicates_compete_but_are_not_called_handoff(self):
        event = {"pair_id": 6, "gt_id": 1, "previous_track_id": 11, "track_id": 12,
                 "location": "seam", "old_id_present": True}
        gt = {1: {"x": 3700, "y": 100, "w": 40, "h": 90}}
        tracks = [{"id": 11, "box": {"x": 3700, "y": 100, "w": 40, "h": 90}},
                  {"id": 12, "box": {"x": 3701, "y": 100, "w": 40, "h": 90}}]
        self.assertEqual(seam_cause.classify(event, [event], gt, tracks, [0, 1]),
                         "seam duplicate competition")
        self.assertEqual(seam_cause.classify(event, [event], gt, tracks, [1]),
                         "unknown/mixed")
        tracks[1]["box"]["x"] = 3750
        self.assertEqual(seam_cause.classify(event, [event], gt, tracks, [0, 1]),
                         "unknown/mixed")

    def test_nearby_second_gt_blocks_unique_seam_duplicate_label(self):
        event = {"pair_id": 6, "gt_id": 1, "previous_track_id": 11, "track_id": 12,
                 "location": "seam", "old_id_present": True}
        gt = {1: {"x": 3700, "y": 100, "w": 40, "h": 90},
              2: {"x": 3702, "y": 100, "w": 40, "h": 90}}
        tracks = [{"id": 11, "box": {"x": 3700, "y": 100, "w": 40, "h": 90}},
                  {"id": 12, "box": {"x": 3701, "y": 100, "w": 40, "h": 90}}]
        self.assertEqual(seam_cause.classify(event, [event], gt, tracks, [0, 1]),
                         "unknown/mixed")

    def test_no_internal_provenance_does_not_prove_birth_or_expiry(self):
        event = {"pair_id": 6, "gt_id": 1, "previous_track_id": 11, "track_id": 12,
                 "location": "elsewhere", "old_id_present": False,
                 "new_id_first_output_pair": 6}
        self.assertEqual(seam_cause.classify(event, [event], {1: {"x": 100, "y": 100,
                         "w": 30, "h": 70}}, [], []), "unknown/mixed")

    def test_classify_file_rejects_wrong_switch_count(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            gt = path / "gt.jsonl"
            audit = path / "audit.json"
            replay = path / "replay.jsonl"
            gt.write_text(json.dumps({"schema_version": 1}) + "\n")
            replay.write_text(json.dumps({"schema_version": 1}) + "\n")
            audit.write_text(json.dumps({"full": {"id_switches": 2}, "events": [],
                                         "trace": []}))
            with self.assertRaisesRegex(ValueError, "switch audit mismatch"):
                seam_cause.classify_file(audit, gt, replay)


if __name__ == "__main__":
    unittest.main()
