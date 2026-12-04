# Exact Split Geometry and Seam Association Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Supply exact replay split metadata and a geometry-gated, ambiguity-safe one-to-one fusion before tracking, then measure all ten original windows honestly.

**Architecture:** Preserve `Tracker::Update` and hardware `RigEstimateGeometry`; the evaluator constructs a replay-only `ICameraGeometry` from a v2 replay header. Project all camera detections once, associate uniquely eligible opposite-camera observations on projected boxes, and retain both on exact coincidence or ambiguity. Ball/director paths stay unchanged.

**Tech Stack:** C++20, existing nlohmann_json, Hungarian `BestAssignment`, Python replay generator, GTest and pinned aarch64 test-preset container.

**Spec:** `docs/superpowers/specs/2026-12-04-vision-exact-split-geometry-design.md`

## Global Constraints

- No new dependency, GT identity in tracker, Jetson, PR, raw media/metrics in Git or production rig calibration claim.
- Source 4096×1080, synthetic panorama 7500×2160, camera windows 3840×2160 at offsets (0,0)/(3660,0) in generated v2 metadata; reject invalid/missing metadata when the replay-specific geometry is requested.
- Preserve existing v1 tests/callers and hardware adapter; v2 evaluation reads declared geometry, never hard-codes the offset.
- Exact projected coincidence and competing eligible partners must keep both observations; do not silently delete genuinely distinct close people.
- Commit and push after metadata adapter, fusion, and final score milestones; stop NEEDS_REVIEW even if metrics pass.

## Review Focus

- Missing/malformed v2 split metadata fails explicitly rather than falling back to 3660 (Task 1).
- Reverse camera order and overlapping candidates cannot choose a different fused identity (Task 2).
- A full view and tiny edge sliver map correctly, but an unrelated close person is never suppressed (Task 2).
- Two exactly coincident projected views remain distinct even after repeated frames (Task 2).
- Ball ID and director framing behavior remain unchanged (Task 2 and Task 3).

---

### Task 1: Replay split provenance and geometry adapter

**Files:** Modify `tools/vision/replays.py`, `tools/vision/test_replays.py`, `src/adapters/vision/replay-detector.{hpp,cpp}`, `src/adapters/vision/replay-evaluation.cpp`, `tools/vision/evaluate.cpp`, `src/vision/ports/camera-geometry.hpp`; create `src/adapters/vision/replay-split-geometry.hpp`; test `tests/vision/{geometry,evaluator-cli}.test.cpp` and `tools/vision/test_replays.py`. Keep the existing `RigEstimateGeometry` and legacy evaluator signature for existing tests.

**Interfaces:** `ReplayDetector` parses v2 header geometry (two camera sizes/offsets, panorama size, nonnegative finite error); `ReplaySplitGeometry` implements `ToPanorama(Detection)` and declares reprojection tolerance and camera bounds via `ICameraGeometry`; offline evaluator obtains this adapter from the replay metadata, not an assumed rig constant. Input record rows remain identical except regenerated v2 header.

- [ ] Add Python header assertions for exact offset/dimensions and C++ adapter tests for two-camera mapping and rejected missing/invalid/mismatched metadata; run targeted tests RED.
- [ ] Extend generator to emit v2 geometry and replay parser to validate it; use the new adapter in the CLI evaluator while retaining legacy v1 fixture path. Run focused tests GREEN.
- [ ] Regenerate all ten inputs into distinct v2 filenames outside Git, preserving v1 bytes/hashes, and verify per-frame detections and timestamps equal v1; run `just ci changed`, commit and push metadata/adapter milestone.

### Task 2: Unique geometry-gated person fusion

**Files:** Modify `src/domain/vision/services/dedupe.hpp`, `src/domain/vision/services/tracker.cpp` and geometry port as necessary; test `tests/vision/{geometry,tracker}.test.cpp`.

**Interfaces:** `Tracker` supplies the selected `ICameraGeometry`'s declared error and camera boundaries to `FusePersons`. Enumerate compatible cross-camera pairs after projection; gate by IoU and center distance bounded by declared reprojection error, compatible roles and clipping-aware box geometry; use `BestAssignment` for one-to-one candidate ranking but fuse only if partner unique in both directions and projected boxes nonidentical. Select the less-clipped observation, then confidence; leave other observations and existing tracks intact. Hardware rig retains conservative behavior.

- [ ] Add RED cases: three players with seam one-miss, close distinct players, both-direction seam crossing with stable ID, reprojection error inside/outside boundary, clipped sliver/full preference, exact-coincident abstention and order reversal.
- [ ] Implement the smallest matching rule that turns RED to GREEN; if geometry cannot disambiguate a case, retain both and document the failure instead of relaxing safety.
- [ ] Run focused tracker/geometry/ball/director suites and `just ci changed`; commit and push algorithm milestone only if green and no continuity regression in two oracle + noisy-5 smoke replays.

### Task 3: All ten evaluations and final report

**Files:** Modify `docs/vision/tracker-evaluation.md`, `docs/vision/dataset-provenance.md` where replay provenance changed, `/root/setup/vision-p2-tracker-report.md`, and `/root/setup/vision-p2-tracker/crops-v2/` only if oracle/RF poses differ.

- [ ] Score both 900-pair windows for oracle, noisy 5/15/30% and untiled RF with the same `build/test` evaluator and validated v2 replay geometry; preserve old metrics separately. Verify GT matched, ID switches, jerk, edges and ball counts, and compare v1/e035803 baselines.
- [ ] Investigate oracle residual close swaps independently; only ship a RED→GREEN association change if it preserves close distinct players and improves measured continuity. Otherwise report the residual truthfully.
- [ ] Update documentation/external report and pose crops if traces changed; run Python replay tests, full `just ci changed`, `git diff --check` and verify local/remote SHA after committing/pushing.
- [ ] Record outcomes in Hindsight `sst-cam` and stop NEEDS_REVIEW without tracker PR or Jetson. Do not remove unmerged worktree/branch or detector evidence.
