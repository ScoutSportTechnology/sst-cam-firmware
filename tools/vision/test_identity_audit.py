"""Identity audit tests with hand-counted match timelines."""

import json
from pathlib import Path
import tempfile
import unittest

from identity_audit import analyze, summarize_matches, _max_identity_assignment, _frame_matches, _replay_evidence, box_continuity


class IdentityAuditTests(unittest.TestCase):
    def test_box_continuity_flags_track_jumps_between_distinct_people(self):
        truth = {1: {"x": 0, "y": 0, "w": 20, "h": 20},
                 2: {"x": 30, "y": 0, "w": 20, "h": 20}}
        old = {10: {"x": 0, "y": 0, "w": 20, "h": 20},
               11: {"x": 30, "y": 0, "w": 20, "h": 20}}
        stayed = {10: {"x": 2, "y": 0, "w": 20, "h": 20},
                  11: {"x": 32, "y": 0, "w": 20, "h": 20}}
        jumped = {10: stayed[11], 11: stayed[10]}
        self.assertFalse(box_continuity(truth, old, stayed, 10))
        self.assertTrue(box_continuity(truth, old, jumped, 10))

    def test_identity_assignment_needs_global_maximum_not_greedy(self):
        weights = {(1, 10): 10, (1, 11): 9, (2, 10): 9, (2, 11): 0}
        self.assertEqual(_max_identity_assignment([1, 2], [10, 11], weights), 18)

    def test_per_frame_assignment_preserves_max_cardinality(self):
        gt = {1: {"x": 0, "y": 0, "w": 20, "h": 20},
              2: {"x": 10, "y": 0, "w": 20, "h": 20}}
        tracks = [{"id": 10, "box": {"x": 5, "y": 0, "w": 20, "h": 20}},
                  {"id": 11, "box": {"x": 12, "y": 0, "w": 20, "h": 20}}]
        self.assertEqual(_frame_matches(gt, tracks), {1: 10, 2: 11})

    def test_counts_short_flip_back_without_erasing_raw_switches(self):
        rows = [{"pair_id": i, "matches": {1: track}} for i, track in enumerate(
            (10, 10, 11, 10, 10, 12, 12, 12, 10))]
        result = summarize_matches(rows)
        self.assertEqual(result["switches"], 4)
        self.assertEqual(result["reverted_duration_frames"],
                         {"1": 1, "2": 0, "3-7": 1, ">=8": 0})
        self.assertEqual(result["unresolved"], 2)
        self.assertEqual(result["persistent_switches_8_frames"], 2)
        self.assertEqual(result["idf1"], 2 * 5 / (9 + 9))

    def test_source_pair_stride_does_not_change_sample_duration(self):
        rows = [{"pair_id": i * 5, "matches": {1: track}} for i, track in enumerate(
            (10, 11, 11, 10))]
        result = summarize_matches(rows)
        self.assertEqual(result["reverted_duration_frames"]["2"], 1)

    def test_gaps_keep_previous_identity_and_count_elapsed_sample_frames(self):
        rows = [{"pair_id": i, "matches": {1: track}} for i, track in enumerate(
            (10, None, 11, None, 11, 11, 10))]
        result = summarize_matches(rows)
        self.assertEqual(result["switches"], 2)
        self.assertEqual(result["reverted_duration_frames"]["3-7"], 1)
        self.assertEqual(result["idf1"], 2 * 3 / (6 + 6))

    def audit_timeline(self, tracks, detections, neighbor=(), visible=(), stride=5):
        """Real JSONL inputs with deliberately independent expected results."""
        box = {"x": 0, "y": 0, "w": 20, "h": 20}
        other = {"x": 10, "y": 0, "w": 20, "h": 20}
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            replay = Path(directory) / "replay.jsonl"
            header = {"schema_version": 2, "geometry": {"cameras": [
                {"id": 0, "width": 3840, "height": 2160, "offset_x": 0, "offset_y": 0},
                {"id": 1, "width": 3840, "height": 2160, "offset_x": 3660, "offset_y": 0}]}}
            audit = {"trace": [], "events": [], "full": {"id_switches": 0}}
            with truth.open("w") as gt_file, replay.open("w") as rf_file:
                gt_file.write(json.dumps({"schema_version": 1}) + "\n")
                rf_file.write(json.dumps(header) + "\n")
                previous = None
                for i, track in enumerate(tracks):
                    pair = i * stride
                    present = not visible or i in visible
                    persons = ([{"id": 1, "box": {"x": 0, "y": 0, "w": 20 / (7500 / 4096), "h": 10}}]
                               if present else [])
                    if i in neighbor:
                        persons.append({"id": 2, "box": {"x": 10 / (7500 / 4096), "y": 0,
                                                         "w": 20 / (7500 / 4096), "h": 10}})
                    gt_file.write(json.dumps({"pair_id": pair, "sensor_timestamp_ns": i * 100,
                                              "persons": persons}) + "\n")
                    rf_file.write(json.dumps({"pair_id": pair, "sensor_timestamp_ns": i * 100,
                                              "detections": [{"camera": 0, "class": "person", "box": box}
                                                             for _ in range(detections[i])]}) + "\n")
                    audit["trace"].append({"pair_id": pair, "sensor_timestamp_ns": i * 100,
                                           "tracks": [{"id": track, "box": box}] if track else []})
                    if track is not None and present:
                        if previous is not None and previous != track:
                            audit["full"]["id_switches"] += 1
                        previous = track
            return analyze(audit, truth, replay)

    def test_overlap_only_adjacent_switch_counts_crowded_transition(self):
        result = self.audit_timeline([10, 11], [1, 1], neighbor=(0, 1))
        self.assertEqual((result["crowded_gap_switches"], result["crowded_gap_transitions"],
                          result["crowded_gap_switches_per_1000"]), (1, 1, 1000))
        self.assertEqual(result["overlap_transitions"], 1)
        self.assertEqual(result["miss_transitions"], 0)
        self.assertEqual(result["episodes"]["1"], [
            {"state": "matched", "track_id": 10, "start_sample": 0, "end_sample": 0,
             "start_pair_id": 0, "end_pair_id": 0},
            {"state": "matched", "track_id": 11, "start_sample": 1, "end_sample": 1,
             "start_pair_id": 5, "end_pair_id": 5}])

    def test_two_misses_and_overlap_are_one_opportunity(self):
        result = self.audit_timeline([10, None, None, 11, 11], [1, 0, 0, 1, 1], neighbor=(2,))
        self.assertEqual((result["crowded_gap_switches"], result["crowded_gap_transitions"],
                          result["crowded_gap_switches_per_1000"]), (1, 1, 1000))
        self.assertEqual((result["overlap_transitions"], result["miss_transitions"]), (1, 1))
        self.assertEqual(result["episodes"]["1"][1],
                         {"state": "absent_output_match", "track_id": None,
                          "start_sample": 1, "end_sample": 2,
                          "start_pair_id": 5, "end_pair_id": 10})

    def test_one_miss_or_output_only_gap_does_not_qualify(self):
        for detections in ([1, 0, 1], [1, 1, 1]):
            with self.subTest(detections=detections):
                result = self.audit_timeline([10, None, 11], detections)
                self.assertEqual(result["crowded_gap_transitions"], 0)
                self.assertIsNone(result["crowded_gap_switches_per_1000"])
                self.assertEqual(result["switches"], 1)

    def test_miss_opportunity_without_switch_and_half_rate(self):
        result = self.audit_timeline([10, None, None, 11, None, None, 11],
                                     [1, 0, 0, 1, 0, 0, 1])
        self.assertEqual((result["crowded_gap_switches"], result["crowded_gap_transitions"],
                          result["crowded_gap_switches_per_1000"]), (1, 2, 500))

    def test_missing_gt_breaks_episode_and_cannot_prove_miss(self):
        result = self.audit_timeline([10, None, None, 11], [1, 0, 0, 1], visible=(0, 3))
        self.assertEqual(result["crowded_gap_transitions"], 0)
        self.assertEqual(result["episodes"]["1"][1]["state"], "gt_not_visible")

    def test_replay_misalignment_fails_instead_of_using_stale_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            replay = Path(directory) / "replay.jsonl"
            truth.write_text('{"schema_version":1}\n{"pair_id":0,"sensor_timestamp_ns":0,"persons":[]}\n')
            replay.write_text('{"geometry":{"cameras":[]}}\n{"pair_id":1,"sensor_timestamp_ns":0,"detections":[]}\n')
            with self.assertRaises(ValueError):
                analyze({"trace": [{"pair_id": 0, "sensor_timestamp_ns": 0, "tracks": []}],
                         "events": [], "full": {"id_switches": 0}}, truth, replay)

    def test_replay_rejects_same_pair_with_different_audit_timestamp(self):
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            replay = Path(directory) / "replay.jsonl"
            truth.write_text('{"schema_version":1}\n{"pair_id":7,"sensor_timestamp_ns":100,"persons":[]}\n')
            replay.write_text('{"geometry":{"cameras":[]}}\n'
                              '{"pair_id":7,"sensor_timestamp_ns":100,"detections":[]}\n')
            audit = {"trace": [{"pair_id": 7, "sensor_timestamp_ns": 101, "tracks": []}],
                     "events": [], "full": {"id_switches": 0}}
            with self.assertRaisesRegex(ValueError, "GT/audit timestamp differs"):
                analyze(audit, truth, replay)

    def test_replay_rejects_audit_without_verified_timestamp(self):
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            replay = Path(directory) / "replay.jsonl"
            truth.write_text('{"schema_version":1}\n{"pair_id":7,"sensor_timestamp_ns":100,"persons":[]}\n')
            replay.write_text('{"geometry":{"cameras":[]}}\n'
                              '{"pair_id":7,"sensor_timestamp_ns":100,"detections":[]}\n')
            audit = {"trace": [{"pair_id": 7, "tracks": []}],
                     "events": [], "full": {"id_switches": 0}}
            with self.assertRaisesRegex(ValueError, "audit timestamp missing"):
                analyze(audit, truth, replay)

    def test_one_detection_cannot_cover_two_gt_players(self):
        with tempfile.TemporaryDirectory() as directory:
            replay = Path(directory) / "replay.jsonl"
            replay.write_text(json.dumps({"geometry": {"cameras": [{"id": 0, "width": 100,
                "height": 100, "offset_x": 0, "offset_y": 0}]}}) + "\n" +
                json.dumps({"pair_id": 0, "sensor_timestamp_ns": 0, "detections": [
                    {"camera": 0, "class": "person", "box": {"x": 5, "y": 0, "w": 20, "h": 20}}]}) + "\n")
            frames = [{"pair_id": 0, "timestamp": 0, "gt": {
                1: {"x": 0, "y": 0, "w": 20, "h": 20},
                2: {"x": 10, "y": 0, "w": 20, "h": 20}}}]
            _replay_evidence(frames, replay)
            self.assertEqual(sum(frames[0]["rf_miss"].values()), 1)

    def test_all_visible_cameras_must_miss_and_offsets_are_projected(self):
        with tempfile.TemporaryDirectory() as directory:
            replay = Path(directory) / "replay.jsonl"
            replay.write_text(json.dumps({"geometry": {"cameras": [
                {"id": 0, "width": 3840, "height": 2160, "offset_x": 0, "offset_y": 0},
                {"id": 1, "width": 3840, "height": 2160, "offset_x": 3660, "offset_y": 0}]}}) + "\n" +
                json.dumps({"pair_id": 0, "sensor_timestamp_ns": 0, "detections": [
                    {"camera": 1, "class": "person", "box": {"x": 50, "y": 10, "w": 20, "h": 40}},
                    {"camera": 0, "class": "ball", "box": {"x": 3710, "y": 10, "w": 20, "h": 40}}]}) + "\n")
            frames = [{"pair_id": 0, "timestamp": 0, "gt": {
                1: {"x": 3710, "y": 10, "w": 20, "h": 40}}}]
            _replay_evidence(frames, replay)
            self.assertIs(frames[0]["rf_miss"][1], False)

    def test_legacy_two_argument_analysis_marks_crowded_rate_unavailable(self):
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            truth.write_text('{"schema_version":1}\n{"pair_id":0,"sensor_timestamp_ns":0,"persons":[]}\n')
            result = analyze({"trace": [{"pair_id": 0, "tracks": []}],
                              "events": [], "full": {"id_switches": 0}}, truth)
            self.assertIsNone(result["crowded_gap_switches_per_1000"])
            self.assertEqual(result["crowded_gap_unavailable"], "RF replay not supplied")

    def test_replay_count_mismatch_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            truth = Path(directory) / "truth.jsonl"
            replay = Path(directory) / "replay.jsonl"
            truth.write_text('{"schema_version":1}\n{"pair_id":0,"sensor_timestamp_ns":0,"persons":[]}\n')
            replay.write_text('{"geometry":{"cameras":[]}}\n')
            with self.assertRaises(ValueError):
                analyze({"trace": [{"pair_id": 0, "tracks": []}],
                         "events": [], "full": {"id_switches": 0}}, truth, replay)

    def test_long_and_unresolved_wrong_assignments_remain_visible(self):
        rows = [{"pair_id": i, "matches": {1: track}} for i, track in enumerate(
            (10,) * 2 + (11,) * 8 + (10,) + (12,) * 8)]
        result = summarize_matches(rows)
        self.assertEqual(result["switches"], 3)
        self.assertEqual(result["reverted_duration_frames"][">=8"], 1)
        self.assertEqual(result["unresolved"], 2)
        self.assertEqual(result["persistent_switches_8_frames"], 3)


if __name__ == "__main__":
    unittest.main()
