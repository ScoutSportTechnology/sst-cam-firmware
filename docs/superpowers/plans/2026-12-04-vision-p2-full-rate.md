# Vision P2 Full-Rate Tracker Evaluation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Evaluate two licensed SoccerTrack v2 clips for 60 seconds each at 15 Hz, reduce oracle player ID switches, reject spare-ball framing, and compare tiled vs untiled CPU detections without using Jetson.

**Architecture:** Rebase only this branch's tracker commits on B's current detector head. Generate deterministic 900-frame rational-rate JSONL windows and run the existing C++ replay evaluator. Correct tracker/director failures with observed counterexamples and focused tests; compare RF-DETR CPU inputs on identical annotated frames. Keep media, replay files and crops under `/root/setup/vision-p2-tracker/` only.

**Tech Stack:** C++20, GTest, existing Python replay script, OpenCV/RF-DETR Small CPU in `/root/setup/vision/.venv`.

**Spec:** Raul's 2026-12-04 full-rate evaluation decision and crop review, building on `docs/brainstorms/2026-11-16-vision-p2-design.md`.

## Global Constraints

- No Jetson, renderer/encode, default pipeline, proto/app/BLE, detector adapter or fine-tuning changes. Do not open PR before B's PR merges; finish NEEDS_REVIEW.
- 60 s per clip (`117093`, `118575`), 900 timestamps per clip selected at 15 Hz from 25 fps (source frame `floor(n*25/15)`, n=0..899), identical for GT/oracle/noisy/RF. Preserve prior 2.5 Hz results as history, never overwrite.
- Noisy 5/15/30% misses with fixed seed, jitter and false positives. CPU RF untiled for both 60 s windows; compare tiled on a matched subset if full tiled run is too costly, report sample count and time honestly.
- Metrics: matched GT continuity, ID switches per 100 GT identities, normalized pose jerk and director time-at-edge with transparent denominators; ball GT remains unavailable. Crop new sample PNGs in `/root/setup/vision-p2-tracker/crops-v2/` with CC BY 4.0 attribution.
- Commit and push each milestone, after checks. Rebase tracker-only commits onto current detector branch with `--force-with-lease`; rebase again on B's announced new head.

## Review Focus

- Resampling nonuniform 25→15 Hz frame intervals: reject duplicate/missing pairs, use actual source timestamps and consistent ground truth; test selected frame indices.
- Crossings and duplicate seam detections: preserve two distinct person IDs through real oracle counterexamples; test both cameras and close players.
- False ball far from play and near static goalkeeper: player cluster should control pan/tilt until credible persistent or moving ball; test isolated and sustained cases.
- RF tiled boxes near tile seams: convert exactly to camera coordinates, clip/dedupe without double-counting GT; test with synthetic predictions.
- Edge metric and jerk at 30 Hz: output counts/denominators and sparse/full baselines must not be confused; test known pose trajectories.

---

### Task 1: Rebase and back up

**Files:** No product change. **Interfaces:** Keep the ten tracker-only commits after `90274e9`; B's branch owns detector base.
- [ ] Fetch refs and verify clean tree; rebase `--onto origin/feat/vision-p2-detector 90274e9` (or latest actual shared boundary) and inspect resulting diff and ancestry.
- [ ] Run `just ci changed`, then `git push --force-with-lease origin feat/vision-p2-tracker`. Confirm remote SHA equals local. Repeat when B announces a new head.

### Task 2: Rational-rate oracle/noisy replays

**Files:** `tools/vision/replays.py`, `tools/vision/test_replays.py`, `docs/vision/dataset-provenance.md`.
**Interfaces:** CLI frame selection by rational rate 15 Hz over 60 s while existing `--start/--count/--stride` continues to work; output names include sample cadence so sparse history survives.
- [ ] Test first/last 15 Hz source indices, 900 unique frames, 25 fps timestamps, deterministic noise and file separation; watch fail.
- [ ] Implement selection with integer arithmetic and generate two GT/oracle and six noisy files under `/root/setup/vision-p2-tracker/replays-v2/`; verify 900 paired records and no IDs in detector input. Commit and push.

### Task 3: Identify actual oracle switching and fix association

**Files:** `src/domain/vision/services/tracker.{hpp,cpp}`, `tests/vision/tracker.test.cpp`, optionally `src/domain/vision/services/evaluation.{hpp,cpp}` tests.
**Interfaces:** Keep `Tracker::Update(DetectionSet) -> TrackSet`; never pass oracle identities into production tracker.
- [ ] Run full-rate oracle evaluation before changes; collect per-GT switch frames and matched boxes in external diagnostic file to distinguish metric assignment ambiguity from tracker identity errors.
- [ ] Add focused counterexample tests from measured crossings/overlap and a birth/death regression; watch fail. Fix global association/gating/motion as minimally needed, preserving existing missed-ball and expiry tests. Re-evaluate both full-rate oracle clips toward ~0 switches without hard-coding GT IDs; report residuals. Commit and push.

### Task 4: Active-play director

**Files:** `src/domain/vision/services/director.{hpp,cpp}`, `tests/vision/director.test.cpp`.
**Interfaces:** `Director::Pose` remains unchanged; ball gating uses track persistence plus nearby player activity or demonstrated motion, otherwise use player cluster; target center_y should favor players while respecting crop bounds.
- [ ] Test first-frame/low-confidence spare ball, static persistent ball away from players, persistent relevant/moving ball and near-touchline vertical framing; watch fail.
- [ ] Implement bounded gating/vertical bias; run focused tests and oracle/RF edge diagnostics. Commit and push.

### Task 5: Full-rate CPU RF and matched tiling comparison

**Files:** `tools/vision/replays.py`, `tools/vision/test_replays.py`, `docs/vision/dataset-provenance.md`.
**Interfaces:** Optional tiled RF mode emits the same v1 JSONL detection schema; camera-local tile boxes are translated back to 3840×2160 camera coordinates.
- [ ] Test tile map, overlapping tile seam/clipping and deterministic output filenames; watch fail. Add minimal 2×1 or 3×1 tiling using existing `RFDETRSmall.predict` and a documented matched subset.
- [ ] Run untiled CPU RF for 900 frames per clip in persistent external files; evaluate person recall and CPU runtime. Run tiled on the identical documented subset for both clips; compare person recall against GT and false positives. Commit and push.

### Task 6: Report, images and final gate

**Files:** `src/domain/vision/services/evaluation.{hpp,cpp}`, `src/adapters/vision/replay-evaluation.{hpp,cpp}`, `tools/vision/evaluate.cpp`, associated tests, `docs/vision/tracker-evaluation.md`, `/root/setup/vision-p2-tracker-report.md`.
**Interfaces:** Add ID switches per 100 unique GT tracks and time-at-edge (% of 30 Hz output ticks at clamped crop boundary) to evaluator JSON. Keep historical 2.5 Hz numbers explicitly labeled.
- [ ] Test a known identity switch and edge trajectory (zero frames handled), watch fail; implement metrics and validate full-rate oracle/noisy/RF output.
- [ ] Create several 1920×1080 pose-driven crops in `/root/setup/vision-p2-tracker/crops-v2/` with attribution and source-to-virtual mapping caveats. Review/CI: Python tests, `just ci changed`, independent branch review; commit and push docs/reports and retain result in Hindsight bank `sst-cam`.
- [ ] Stop NEEDS_REVIEW; no PR until B merges. State any residual oracle ID switches, ball GT absence, sparse tiled comparison and no Jetson test.
