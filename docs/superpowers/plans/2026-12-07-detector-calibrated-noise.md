# Detector-Calibrated Noise Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace unrealistic synthetic assumptions with reproducible RF-DETR-calibrated replays, and diagnose the RF switch gap without changing production tracking.

**Architecture:** Match RF person boxes to per-camera clipped GT via one-to-one IoU >0.5, preserving ambiguous/unmatched counts as proxies, not proven detector mistakes. Estimate per-clip size/crowd miss transitions, paired temporal center/size errors, and unmatched-box placement; generate deterministic synthetic replays using those measurements, and compare split/panorama tracker output with the original RF evidence. Keep all large datasets/replays outside Git.

**Tech Stack:** Python standard library, existing tools/vision scripts, current C++ evaluator in pinned cross-compiler container.

**Spec:** User request in conversation, 2026-12-07.

## Global Constraints

- No tracker.cpp, dedupe.hpp, detector, director, or RigEstimateGeometry changes.
- Keep old noisy modes; only format/lint modified files; no Jetson, no new datasets, no data deletion, no PR.
- Commit and push job branch after each milestone; final `just ci changed` plus tools/vision Python suite.
- Report measured and synthetic switch counts honestly, including any target gap and matching ambiguity.

## Review Focus

- A near-border player clipped in one camera must be measured against the clipped expected box and remain in valid camera coordinates.
- GT players with no assigned detection must not receive a matched box from a neighbor.
- Consecutive misses must remain temporally clustered, not sampled independently each frame.
- Repeated seeds must produce identical replays without leaking GT identity fields.
- Unmatched detections are annotation/IoU-unmatched proxies, not certified false positives; report this caveat.

---

### Task 1: Measure RF error profile
**Files:** Create `tools/vision/rf_noise.py` and `tools/vision/test_rf_noise.py`; create `docs/vision/rf-noise-calibration.md`.
**Interfaces:** `measure(replay_path, truth_path) -> dict` returns serializable per-clip calibration and summary; consume existing `replays.camera_detections` and `rf_jitter.iou` if suitable.
- [ ] Test hand-built misses, contiguous bursts, one-to-one assignments, clipping and residual correlation; run test RED.
- [ ] Implement offline matching and profile estimation; run test GREEN and tools/vision suite.
- [ ] Run both provided 900-pair RF inputs, record profile and counts in docs; commit and push.

### Task 2: Generate calibrated noise
**Files:** Modify `tools/vision/replays.py`, `tools/vision/test_replays.py`; use Task 1 profile.
**Interfaces:** `generate_calibrated(mot_path, match, frames, output, *, seed, profile)` emits schema-v2 records, source `noisy`, params with calibrated jitter allowance and profile provenance. CLI `--mode noisy-calibrated` chooses a profile under evidence root for the clip.
- [ ] Add test for burst continuity, correlated center/size noise, realistic unmatched detections, reproducibility, schema and invalid profile; run RED.
- [ ] Implement minimum generator using profile and existing projection/clipping; run GREEN.
- [ ] Generate both full 900-pair replays, compare measured vs generated rates/bursts/autocorrelation with stated tolerances; commit and push.

### Task 3: Score and explain
**Files:** Update `docs/vision/rf-noise-calibration.md`; optionally modify `tools/vision/identity_audit.py` and its tests only for reusable audit classification.
- [ ] Score calibrated and RF split replays with evaluator; create panorama controls with the same detections projected/deduped and compare.
- [ ] Audit RF 117093/118575 switch events against GT/detection evidence, assign exclusive observational classes (close-player exchange, miss-linked, unmatched-detection-linked, seam-linked, unresolved) and show counts and examples; do not infer unseen tracker internals.
- [ ] Record limitations and recommend next tracker target/metric; commit and push.

### Task 4: Verify and finish
**Files:** Only change touched Python and docs if review requires.
- [ ] Run all tools/vision Python tests, inspect failures and optional skips.
- [ ] Run `just ci changed` to completion and inspect output; verify branch is pushed and clean.
- [ ] Record Hindsight outcome in `sst-cam`; finish Paseo dashboard and report <=10 lines with no PR.
