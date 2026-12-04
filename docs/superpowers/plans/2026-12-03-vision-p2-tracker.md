# Vision P2 Tracker and Director Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn paired detections into panorama tracks and smooth 1080p30 virtual-camera poses, evaluated offline without Jetson.

**Architecture:** A camera geometry port maps boxes to panorama coordinates; a nonproduction rig-estimate implementation supports overlap dedupe. Independent person/ball motion trackers feed a rule-based director. A standalone replay evaluation tool consumes Job B's JSON Lines contract without touching the default pipeline.

**Tech Stack:** C++20, existing fmt/nlohmann_json/GTest, Python stdlib and optional RF-DETR CPU, FFmpeg for sample PNGs.

**Spec:** `docs/brainstorms/2026-11-16-vision-p2-design.md` § Timing, synchronization and continuity, and user job brief (2026-12-03).

## Global Constraints
- No Jetson, production calibration claim, pipeline wiring, renderer/encoder or proto/app/BLE changes.
- Camera pixels 3840×2160; classes person/ball, roles unknown/player/goalkeeper/referee; pose at 1920×1080@30 with max 1.5 s observation look-ahead.
- Dataset/replay generation awaits Q1 dataset decision; licensed media and output PNGs stay outside Git.
- Port belongs to Job B; reconcile its actual types before finishing and do not edit its branch.
- Commit and push each self-contained milestone; run `just ci changed` before completion; PR only after capture and detector branches merge.

## Review Focus
- Duplicate boxes in overlap produce one player track, but nearby distinct players remain separate: geometry/tracker test.
- A missed ball or low-confidence false positive cannot create unbounded motion: ball tracker test.
- Non-monotonic or repeated pair timestamps cannot corrupt velocities: tracker test.
- Empty/stale detection batch returns safe, smoothly approached central pose: director test.
- A detection later than the allowed 1.5 s look-ahead must not influence an earlier output: director test.

---

### Task 1: Geometry and overlapping detections
**Files:** Create `src/vision/ports/camera-geometry.hpp`, `src/adapters/vision/rig-estimate-geometry.hpp`, `src/domain/vision/models/vision-types.hpp` and formatter siblings, `src/domain/vision/services/dedupe.hpp`, `tests/vision/geometry.test.cpp`.
**Interfaces:** `ICameraGeometry::ToPanorama(Detection)` maps source boxes; rig-estimate maps a split-wide panorama with 180 px overlap, estimates 72° yaw (not calibrated). `Dedupe(vector<Detection>)` retains highest confidence in overlapping class/position pairs.
- [ ] Write failing split/overlap and distinct-person tests; run focused test (expected fail).
- [ ] Implement geometry and dedupe, run focused test (expected pass); commit and push.

### Task 2: Person/ball tracker and virtual director
**Files:** Create `src/domain/vision/services/tracker.{hpp,cpp}`, `director.{hpp,cpp}`, `tests/vision/tracker.test.cpp`, `tests/vision/director.test.cpp`.
**Interfaces:** `Tracker::Update(DetectionSet)` returns `TrackSet` with persistent IDs and extrapolated ball; `Director::Pose(TrackSet, output_timestamp_ns)` returns panorama center and zoom/crop equivalent, clamped and rate-limited, guided by ball then player density and capped at 1.5 s look-ahead.
- [ ] Write failing tests for identity continuity under misses, ball motion, seam dedupe and crossings, stale/empty safe pose and jerk bound; run focused tests (expected fail).
- [ ] Implement minimal tracker/director; run tests (expected pass); commit and push.

### Task 3: Replay tools and dataset acquisition (blocked on Q1)
**Files:** Create `tools/vision/replay.py`, `tools/vision/test_replay.py`, `tools/vision/README.md`; use external dataset/weights/cache paths only.
**Interfaces:** Convert licensed dataset ground truth to per-pair JSONL with optional seeded misses/jitter/false positives and dual overlapping camera windows. CPU RF-DETR inference on a few licensed clips emits the same schema; document licenses and attribution.
- [ ] Verify access/terms and inspect annotated frames and RF-DETR CPU API; write failing parser/split/noise tests.
- [ ] Implement and test oracle/noise/RF-DETR replay, commit and push tools but never media.

### Task 4: Offline metrics and review artifacts
**Files:** Create `tools/vision/evaluate.cpp` or a small Python runner around the C++ service, update CMake test linkage, `docs/vision/tracker-evaluation.md`, `/root/setup/vision-p2-tracker-report.md`.
**Interfaces:** Compare annotated IDs with track IDs for ID switches/continuity; ground-truth ball-in-frame % where ball labels exist; compute normalized pose jerk for oracle/noise/RF-DETR at output cadence. Render a few virtual-crop PNGs from the licensed footage outside Git.
- [ ] Write failing golden metric test; implement evaluator; run oracle/noisy/RF-DETR clips, record sample count, absent-label caveats and evidence.
- [ ] Integrate Job B's landed port/replay contract; run `just ci changed`, independent review, commit and push, retain outcome in Hindsight sst-cam; stop NEEDS_REVIEW until upstream merges.
