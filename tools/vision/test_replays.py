"""Contract tests for offline SoccerTrack replay generation."""

import json
import statistics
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
        self.assertEqual(header["schema_version"], 2)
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

    def test_v2_header_declares_exact_split_and_preserves_record_rows(self):
        output = self.root / "oracle.jsonl"
        replays.generate_oracle(self.gt, "117093", [0, 1], output)
        header, *rows = self.read_jsonl(output)
        self.assertEqual(header["schema_version"], 2)
        self.assertEqual(header["geometry"], {
            "width": 7500, "height": 2160, "max_reprojection_error_px": 0,
            "cameras": [
                {"id": 0, "width": 3840, "height": 2160, "offset_x": 0, "offset_y": 0},
                {"id": 1, "width": 3840, "height": 2160, "offset_x": 3660, "offset_y": 0},
            ],
        })
        self.assertEqual(rows[0]["sensor_timestamp_ns"], 0)
        self.assertEqual(rows[1]["sensor_timestamp_ns"], 40_000_000)
        self.assertNotIn('"id":11', output.read_text())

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

    def test_calibrated_noise_has_bursts_correlated_errors_and_no_ids(self):
        # A stationary 120-frame GT track gives repeatable independent evidence for
        # miss persistence and adjacent residual correlation.
        gt = self.root / "constant.txt"
        gt.write_text("".join(f"{frame},42,100,50,40,80,-1,-1,-1,-1\n"
                              for frame in range(1200)))
        sample = self.root / "unmatched.jsonl"
        sample.write_text(json.dumps({"box": {"x": 1200, "y": 200, "w": 50, "h": 100},
                                      "confidence": 0.4}) + "\n")
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 9.3,
                   "cameras": {str(camera): {
                       "gt": 1200, "matched": 960,
                       "strata": {">=120": {"isolated": {"gt": 1200, "hit": 960,
                           "miss_markov": {"p_miss_given_hit": 0.05,
                                           "p_miss_given_miss": 0.8}}}},
                       "miss_markov": {"p_miss_given_hit": 0.05,
                                       "p_miss_given_miss": 0.8},
                       "residuals": {axis: {"mean": 0, "std": 8 if axis.startswith("center") else .06,
                                           "lag1_ar": .8} for axis in
                                     ("center_x_px", "center_y_px", "log_width", "log_height")},
                       "matched_confidence": {"mean": .8, "std": .05},
                       "unmatched": {"mean_per_frame": .3,
                                     "samples_path": sample.name}}
                       for camera in (0, 1)}}
        paths = [self.root / f"calibrated-{n}.jsonl" for n in range(3)]
        for path, seed in zip(paths, (7, 7, 8)):
            replays.generate_calibrated(gt, "117093", range(1200), path,
                                        seed=seed, profile=profile, profile_root=self.root)
        self.assertEqual(paths[0].read_bytes(), paths[1].read_bytes())
        self.assertNotEqual(paths[0].read_bytes(), paths[2].read_bytes())
        rows = self.read_jsonl(paths[0])
        self.assertEqual(rows[0]["source"], "noisy")
        self.assertEqual(rows[0]["params"]["jitter_px"], 9.3)
        self.assertEqual(len(rows), 1201)
        self.assertNotIn('"id":42', paths[0].read_text())
        misses, residual_pairs, previous = 0, [], None
        miss_after_miss = hit_after_miss = 0
        fp_count = 0
        for row in rows[1:]:
            camera = [d for d in row["detections"] if d["camera"] == 0]
            real = [d for d in camera if d["box"]["x"] < 1000]
            fp_count += len(camera) - len(real)
            miss = not real
            misses += miss
            if previous is not None:
                if previous[0] and miss:
                    miss_after_miss += 1
                elif previous[0]:
                    hit_after_miss += 1
                if not miss and previous[1] is not None:
                    residual_pairs.append((previous[1], real[0]["box"]["x"] - 100 * 7500 / 4096))
            previous = (miss, None if miss else real[0]["box"]["x"] - 100 * 7500 / 4096)
            for det in row["detections"]:
                self.assertEqual(set(det), {"camera", "class", "role", "box", "confidence"})
                self.assertGreater(det["box"]["w"], 0)
                self.assertGreater(det["box"]["h"], 0)
                self.assertTrue(0 <= det["box"]["x"] <= 3840 - det["box"]["w"])
        self.assertTrue(120 < misses < 360, misses)
        self.assertGreater(miss_after_miss / (miss_after_miss + hit_after_miss), .55)
        self.assertEqual(fp_count, 1200)  # one empirical unmatched box in every source frame
        xs, ys = zip(*residual_pairs)
        self.assertGreater(statistics.correlation(xs, ys), .5)

    def test_calibrated_preserves_empty_unmatched_source_frames(self):
        self.gt.write_text("".join(f"{frame},42,100,50,40,80,-1,-1,-1,-1\n"
                                   for frame in range(4)))
        (self.root / "cam0.jsonl").write_text("".join(json.dumps({
            "pair_id": frame, "box": {"x": 1000 + frame, "y": 200,
            "w": 50, "h": 100}, "confidence": .4}) + "\n" for frame in (0, 2)))
        (self.root / "cam1.jsonl").write_text("")
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 1,
                   "sampling": {"frames": 3, "pair_ids": [0, 1, 2]}, "cameras": {str(camera): {
                       "gt": 4, "matched": 4, "strata": {},
                       "miss_markov": {"p_miss_given_hit": 0, "p_miss_given_miss": 0},
                       "residuals": {axis: {"mean": 0, "std": 0, "lag1_ar": 0}
                           for axis in ("center_x_px", "center_y_px", "log_width", "log_height")},
                       "matched_confidence": {"mean": .8, "std": 0},
                       "unmatched": {"mean_per_frame": 1 if camera == 0 else 0,
                                     "samples_path": f"cam{camera}.jsonl"}}
                       for camera in (0, 1)}}
        output = self.root / "empty-frame.jsonl"
        replays.generate_calibrated(self.gt, "117093", range(4), output,
                                    seed=4, profile=profile, profile_root=self.root)
        self.assertEqual([[d["box"]["x"] for d in row["detections"] if
                           d["camera"] == 0 and d["box"]["x"] > 900]
                          for row in self.read_jsonl(output)[1:]],
                         [[1000], [], [1002], [1000]])

    def test_calibrated_newly_visible_players_start_at_empirical_miss_rate(self):
        gt = self.root / "newcomers.txt"
        gt.write_text("".join(f"{frame},{frame + 1},100,50,40,80,-1,-1,-1,-1\n"
                              for frame in range(1000)))
        for camera in (0, 1):
            (self.root / f"empty{camera}.jsonl").write_text("")
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 1,
            "cameras": {str(camera): {
                "gt": 1000, "matched": 500, "strata": {">=120": {"isolated": {
                    "gt": 1000, "hit": 500,
                    "miss_markov": {"p_miss_given_hit": 0,
                                    "p_miss_given_miss": 1}}}},
                "miss_markov": {"p_miss_given_hit": 0, "p_miss_given_miss": 1},
                "residuals": {axis: {"mean": 0, "std": 0, "lag1_ar": 0} for axis in
                              ("center_x_px", "center_y_px", "log_width", "log_height")},
                "matched_confidence": {"mean": .8, "std": 0},
                "unmatched": {"mean_per_frame": 0,
                              "samples_path": f"empty{camera}.jsonl"}}
                for camera in (0, 1)}}
        path = self.root / "newcomers.jsonl"
        replays.generate_calibrated(gt, "117093", range(1000), path,
                                    seed=12, profile=profile, profile_root=self.root)
        cam0_hits = sum(any(d["camera"] == 0 for d in row["detections"])
                        for row in self.read_jsonl(path)[1:])
        self.assertTrue(440 < cam0_hits < 560, cam0_hits)

    def test_calibrated_unmatched_samples_follow_their_source_frames(self):
        self.gt.write_text("".join(f"{frame},42,100,50,40,80,-1,-1,-1,-1\n"
                                   for frame in range(3)))
        sample = self.root / "cam0.jsonl"
        sample.write_text("".join(json.dumps({"pair_id": frame,
            "box": {"x": x, "y": 200, "w": 50, "h": 100}, "confidence": .4}) + "\n"
            for frame, x in [(0, 1000), (1, 1002), (2, 1004)]))
        (self.root / "cam1.jsonl").write_text("")
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 1,
            "cameras": {str(camera): {
                "gt": 3, "matched": 3, "strata": {}, "miss_markov": {"p_miss_given_hit": 0,
                                               "p_miss_given_miss": 0},
                "residuals": {axis: {"mean": 0, "std": 0, "lag1_ar": 0} for axis in
                              ("center_x_px", "center_y_px", "log_width", "log_height")},
                "matched_confidence": {"mean": .8, "std": 0},
                "unmatched": {"mean_per_frame": 1 if camera == 0 else 0,
                              "samples_path": f"cam{camera}.jsonl"}}
                for camera in (0, 1)}}
        output = self.root / "linked.jsonl"
        replays.generate_calibrated(self.gt, "117093", range(3), output,
                                    seed=4, profile=profile, profile_root=self.root)
        rows = self.read_jsonl(output)[1:]
        self.assertEqual([[d["box"]["x"] for d in row["detections"]
                           if d["camera"] == 0 and d["box"]["x"] > 900]
                          for row in rows], [[1000], [1002], [1004]])

    def test_calibrated_rejects_sample_path_outside_profile_directory(self):
        for camera in (0, 1):
            (self.root / f"empty{camera}.jsonl").write_text("")
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 1,
                   "evidence_dir": "../outside", "cameras": {str(camera): {
                       "unmatched": {"samples_path": f"empty{camera}.jsonl",
                                     "mean_per_frame": 0}} for camera in (0, 1)}}
        with self.assertRaises(ValueError):
            replays.generate_calibrated(self.gt, "117093", [0],
                self.root / "unsafe.jsonl", seed=1, profile=profile,
                profile_root=self.root)
        profile["evidence_dir"] = "."
        profile["cameras"]["0"]["unmatched"]["samples_path"] = "../empty0.jsonl"
        with self.assertRaises(ValueError):
            replays.generate_calibrated(self.gt, "117093", [0],
                self.root / "unsafe.jsonl", seed=1, profile=profile,
                profile_root=self.root)

    def test_calibrated_mode_rejects_missing_or_wrong_clip_profile(self):
        with self.assertRaises(ValueError):
            replays.generate_calibrated(self.gt, "118575", range(3),
                self.root / "wrong.jsonl", seed=1, profile={"clip": "117093"},
                profile_root=self.root)

    def test_cli_calibrated_uses_matching_external_profile_and_distinct_filename(self):
        media = self.root / "media"
        media.mkdir()
        (media / "117093.txt").write_bytes(self.gt.read_bytes())
        profile = {"schema_version": 1, "clip": "117093", "declared_jitter_px": 9.3,
                   "cameras": {str(camera): {"strata": {},
                       "gt": 1, "matched": 1,
                       "miss_markov": {"p_miss_given_hit": 0, "p_miss_given_miss": 0},
                       "residuals": {axis: {"mean": 0, "std": 0, "lag1_ar": 0}
                           for axis in ("center_x_px", "center_y_px", "log_width", "log_height")},
                       "matched_confidence": {"mean": .8, "std": 0},
                       "unmatched": {"samples_path": f"cam{camera}.jsonl",
                                     "mean_per_frame": 0}} for camera in (0, 1)}}
        evidence = self.root / "profiles"
        (evidence / "rf-noise-evidence").mkdir(parents=True)
        profile["evidence_dir"] = "rf-noise-evidence"
        for camera in (0, 1):
            (evidence / "rf-noise-evidence" / f"cam{camera}.jsonl").write_text("")
        (evidence / "117093-rf-noise-profile.json").write_text(json.dumps(profile))
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "noisy-calibrated",
                "--count", "3", "--stride", "1", "--profile-dir", str(evidence)]):
            replays.main()
        replay = self.root / "replays" / "117093-noisy-calibrated-f0-n3-s1-schema-v2.jsonl"
        self.assertTrue(replay.exists())
        self.assertEqual(self.read_jsonl(replay)[0]["params"]["jitter_px"], 9.3)
        self.assertEqual(len(self.read_jsonl(replay)), 4)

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
            "117093-noisy-miss0.05-f0-n3-s10-schema-v2.jsonl",
            "117093-noisy-miss0.3-f0-n3-s10-schema-v2.jsonl",
        ])
        for file, level in zip(files, (0.05, 0.3)):
            rows = self.read_jsonl(file)
            self.assertEqual(rows[0]["params"]["miss_rate"], level)
            self.assertEqual([row["pair_id"] for row in rows[1:]], [0, 10, 20])
        self.assertEqual([row["pair_id"] for row in self.read_jsonl(
            self.root / "replays" / "117093-gt-f0-n3-s10.jsonl")[1:]], [0, 10, 20])

    def test_rational_rate_selects_900_unique_source_frames_and_preserves_times(self):
        frames = replays.rational_frames(0, 60, 15)
        self.assertEqual(len(frames), 900)
        self.assertEqual(len(set(frames)), 900)
        self.assertEqual(frames[:7], [0, 1, 3, 5, 6, 8, 10])
        self.assertEqual(frames[-3:], [1495, 1496, 1498])
        self.assertEqual([replays.record(frame, "oracle", [])["sensor_timestamp_ns"]
                          for frame in frames[:4]], [0, 40_000_000, 120_000_000, 200_000_000])
        with self.assertRaises(ValueError):
            replays.rational_frames(0, 60, 0)
        with self.assertRaises(ValueError):
            replays.rational_frames(0, 1, 26)

    def test_cli_rate_files_do_not_replace_sparse_windows_and_pair_records(self):
        media = self.root / "media"
        media.mkdir()
        (media / "117093.txt").write_bytes(self.gt.read_bytes())
        (self.root / "replays").mkdir()
        sparse = self.root / "replays" / "117093-gt-f0-n3-s10.jsonl"
        sparse.write_text("historical")
        for mode in ("oracle", "noisy"):
            with patch.object(replays, "DATA_ROOT", self.root), patch.object(sys, "argv", [
                    "replays.py", "--match", "117093", "--mode", mode,
                    "--rate", "15", "--seconds", "60", "--output-dir", str(self.root / "replays")]):
                replays.main()
        self.assertEqual(sparse.read_text(), "historical")
        gt, oracle, noisy = [self.read_jsonl(self.root / "replays" /
            f"117093-{variant}-f0-n900-r15hz{'-schema-v2' if variant != 'gt' else ''}.jsonl") for variant in ("gt", "oracle", "noisy-miss0.15")]
        self.assertEqual(len(gt), 901)
        self.assertEqual([row["pair_id"] for row in gt[1:]],
                         [row["pair_id"] for row in oracle[1:]])
        self.assertEqual([row["pair_id"] for row in gt[1:]],
                         [row["pair_id"] for row in noisy[1:]])
        for replay in (oracle, noisy):
            self.assertTrue(all("id" not in row for row in replay[1:]))
            self.assertTrue(all("id" not in det for row in replay[1:] for det in row["detections"]))

    def test_overlapping_tiles_cover_camera_and_map_seam_predictions_once(self):
        self.assertEqual(replays.tile_ranges(2), [(0, 2176), (1664, 3840)])
        self.assertEqual(replays.tile_ranges(3), [(0, 1536), (1152, 2688), (2304, 3840)])
        class Predictions:
            class_id = [1, 37, 2]
            confidence = [0.9, 0.6, 1.0]
            xyxy = [[4, 20, 44, 90], [0, 1, 14, 15], [5, 5, 8, 8]]
        mapped = replays.tile_detections(Predictions(), camera=0, x_start=1664)
        self.assertEqual(mapped[0]["box"], {"x": 1668.0, "y": 20.0, "w": 40.0, "h": 70.0})
        self.assertEqual(mapped[1]["box"]["x"], 1664.0)
        self.assertEqual(replays.dedupe_detections(mapped + [
            {**mapped[0], "confidence": 0.7, "box": {"x": 1669, "y": 21, "w": 40, "h": 70}}]), mapped)
        self.assertEqual(len(replays.dedupe_detections(mapped + [{**mapped[0],
            "box": {"x": 1750, "y": 20, "w": 40, "h": 70}}])), 3)

    def test_tile_seam_merges_same_class_same_camera_only(self):
        def det(camera, category, x, confidence):
            return {"camera": camera, "class": category, "confidence": confidence,
                    "box": {"x": x, "y": 200, "w": 30, "h": 90}}
        persons = [det(0, "person", 1690, 0.8), det(0, "person", 1695, 0.9),
                   det(0, "person", 1696, 0.7), det(1, "person", 1695, 0.95),
                   det(0, "ball", 1695, 0.6)]
        result = replays.dedupe_detections(persons)
        self.assertEqual(len(result), 3)
        self.assertEqual([d["confidence"] for d in result], [0.95, 0.9, 0.6])

    def test_tile_mapping_clips_to_tile_before_camera_translation(self):
        class Predictions:
            class_id = [1, 1]
            confidence = [0.9, 0.8]
            xyxy = [[-20, -5, 20, 10], [510, 0, 530, 10]]
        result = replays.tile_detections(Predictions(), camera=1, x_start=1664, width=512)
        self.assertEqual([det["box"] for det in result], [
            {"x": 1664.0, "y": 0.0, "w": 20.0, "h": 10.0},
            {"x": 2174.0, "y": 0.0, "w": 2.0, "h": 10.0}])

    def test_rf_output_rejects_nonfinite_predictions(self):
        class Predictions:
            class_id = [1]
            confidence = [float("nan")]
            xyxy = [[10, 20, 30, 50]]
        with self.assertRaises(ValueError):
            replays.rf_detections(Predictions(), camera=0)

    def test_cli_rf_tiles_have_distinct_name_and_reject_sparse_rate_mix(self):
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "rf", "--rate", "15",
                "--seconds", "60", "--tiles", "2", "--stride", "5"]):
            with self.assertRaises(SystemExit):
                replays.main()
        media = self.root / "media"
        media.mkdir()
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(replays, "generate_rf") as generate, patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "rf", "--rate", "15",
                "--seconds", "60", "--tiles", "2"]):
            replays.main()
        self.assertEqual(generate.call_args.args[2].name, "117093-rf-tiled2-f0-n900-r15hz-schema-v2.jsonl")
        self.assertEqual(generate.call_args.kwargs["tiles"], 2)

    def test_rf_threshold_variant_keeps_ball_and_filters_confidence_without_mutating_source(self):
        source = self.root / "source.jsonl"
        target = self.root / "filtered.jsonl"
        source.write_text("\n".join(json.dumps(row) for row in [
            replays.header("rf-detr-small-cpu", {"threshold": 0.20, "tiles": 2, "resolution": 512}),
            replays.record(0, "rf-detr-small-cpu", [
                {"camera": 0, "class": "person", "confidence": 0.24, "box": {"x": 1, "y": 2, "w": 3, "h": 4}},
                {"camera": 1, "class": "ball", "confidence": 0.38, "box": {"x": 5, "y": 6, "w": 7, "h": 8}},
            ])]) + "\n")
        replays.filter_rf_threshold(source, target, 0.35)
        header, row = self.read_jsonl(target)
        self.assertEqual(header["params"], {"threshold": 0.35, "tiles": 2, "resolution": 512})
        self.assertEqual([d["class"] for d in row["detections"]], ["ball"])
        self.assertEqual(len(self.read_jsonl(source)[1]["detections"]), 2)

    def test_rf_threshold_variant_rejects_lower_cutoff(self):
        source = self.root / "source.jsonl"
        source.write_text(json.dumps(replays.header("rf-detr-small-cpu", {"threshold": 0.25})) + "\n")
        with self.assertRaises(ValueError):
            replays.filter_rf_threshold(source, self.root / "lower.jsonl", 0.20)

    def test_rf_cli_threshold_names_distinct_variants_and_passes_resolution(self):
        media = self.root / "media"
        media.mkdir()
        with patch.object(replays, "DATA_ROOT", self.root), patch.object(replays, "generate_rf") as generate, patch.object(sys, "argv", [
                "replays.py", "--match", "117093", "--mode", "rf", "--rate", "15",
                "--seconds", "60", "--tiles", "3", "--threshold", "0.20", "--resolution", "640"]):
            replays.main()
        self.assertEqual(generate.call_args.args[2].name,
                         "117093-rf-tiled3-th0.20-res640-f0-n900-r15hz-schema-v2.jsonl")
        self.assertEqual(generate.call_args.kwargs["threshold"], 0.20)
        self.assertEqual(generate.call_args.kwargs["resolution"], 640)

    def test_rf_cli_nearby_cutoffs_get_distinct_files(self):
        (self.root / "media").mkdir()
        outputs = []
        for threshold in ("0.201", "0.204"):
            with patch.object(replays, "DATA_ROOT", self.root), patch.object(replays, "generate_rf") as generate, patch.object(sys, "argv", [
                    "replays.py", "--match", "117093", "--mode", "rf", "--threshold", threshold]):
                replays.main()
                outputs.append(generate.call_args.args[2].name)
        self.assertEqual(outputs, [
            "117093-rf-th0.201-res512-f0-n2-s25-schema-v2.jsonl",
            "117093-rf-th0.204-res512-f0-n2-s25-schema-v2.jsonl",
        ])

    def test_score_recall_rejects_incomplete_replay_before_writing_evidence(self):
        import subprocess
        root = self.root / "evidence"
        output = root / "detector-recall"
        output.mkdir(parents=True)
        replay = output / "117093-rf-th0.20-res512-f0-n900-r15hz-schema-v2.jsonl"
        replay.write_text(json.dumps(replays.header("rf-detr-small-cpu", {"threshold": 0.2})) + "\n")
        result = subprocess.run([sys.executable, str(Path(__file__).with_name("score_recall.py")),
                                 str(root), "117093", "1", "512"], capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("incomplete replay", result.stderr)
        self.assertEqual(list(output.iterdir()), [replay])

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
