"""Identity audit tests with hand-counted match timelines."""

import unittest

from identity_audit import summarize_matches, _max_identity_assignment, _frame_matches, box_continuity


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
