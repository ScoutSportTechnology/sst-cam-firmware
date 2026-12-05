# Vision P2 ByteTrack Person Replacement Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace hand-rolled person association with a pure-C++ ByteTrack-style tracker and identity-aware seam fusion; keep ball/director unchanged, test at 15 Hz, report targets honestly.

**Architecture:** `Tracker::Update` projects once, fuses cross-camera persons conservatively, runs person Kalman/association, and runs the existing ball tracker unchanged. A reusable rectangular assignment helper supports person association; confirmed/lost/tentative person states are independent of ball `State`. Preserve `TrackSet` public shape and IDs.

**Tech Stack:** C++20 standard library, existing CTest/GTest and pinned aarch64 compiler image; no new dependency.

**Spec:** `docs/superpowers/specs/2026-12-04-vision-bytetrack-design.md`

## Global Constraints

- No Jetson, PR, GPL, OpenCV/GStreamer in domain, new system/Conan dependency, prototype stub, or data/media inside Git.
- Two 900-frame 15 Hz windows, oracle/noisy 5/15/30/RF untiled; near-zero oracle and <50 noisy5 switches per 60 s clip without lower matched coverage are targets, not promises.
- Keep ball and director behavior intact, with a common ID namespace. Push the working branch after each milestone; keep it NEEDS_REVIEW until B's PR merges.

## Review Focus

- Cross-camera close players with indistinguishable boxes: abstain from merging rather than dropping a person (Task 2 regression).
- Jittered seam pair after a miss: fuse once, same ID after recovery (Task 2 regression).
- Out-of-order/variable timestamps: do not advance Kalman state or blow up covariance (Task 1 regression).
- Low-confidence false positives: match an established track but never birth an ID (Task 1 regression).
- Lost/expired tracks: recover ID inside ~1 s; produce a new ID after expiry without predicted boxes running off panorama (Task 1 regression).

---

### Task 1: ByteTrack-style person tracking behind existing port

**Files:** Modify `src/domain/vision/services/tracker.{hpp,cpp}`, `tests/vision/tracker.test.cpp`; create `src/domain/vision/services/person-kalman.{hpp,cpp}` and `src/domain/vision/services/assignment.hpp` if separation keeps responsibilities clear. CMake's recursive `src/*.cpp` glob picks up new file; verify.

**Interfaces:** Consume `DetectionSet`, `ProjectedDetection`, `TrackSet`, geometry. Preserve `Tracker::Update(const DetectionSet&) -> TrackSet`, and existing ball path. Produce person tracks with stable IDs, estimated velocity, confirmation and finite boxes. Use the existing rectangular Hungarian logic from `evaluation.cpp` as reference for maximizing valid edges before minimizing cost; do not copy a third-party port.

- [ ] Add tests for three players/one miss (outside seam), low-score recovery, false-positive tentative birth, confirmed ID reuse after misses and expiry after >1 s, crossing/order reversal and variable timestamp/bounded prediction. Run `just test VisionTracker` and record expected RED assertions.
- [ ] Implement a constant-velocity Kalman measurement/prediction for person center/size (bounded covariance and velocity), Hungarian IoU + normalized center tie-break two-stage high/low association, tentative confirmation after repeated hits and ~1 s lost retention. Ball remains on existing matcher. Run `just test VisionTracker` until GREEN; run `just test VisionDirector` and `just test VisionReplayEvaluation` to check callers.
- [ ] Run `just ci changed`, commit and push the feature branch. Note any baseline test semantic changes in the docs.

### Task 2: One-to-one, ambiguity-aware seam fusion

**Files:** Modify `src/domain/vision/services/dedupe.hpp` or create `src/domain/vision/services/seam-fusion.{hpp,cpp}`; wire `tracker.cpp`; test `tests/vision/{geometry,tracker}.test.cpp`.

**Interfaces:** Input per-timestamp projected detections and predicted person tracks from Task 1; output all unmatched observations plus one representative for each unambiguous cross-camera one-to-one person pair. Ball uses prior dedupe. Only pair same class/compatible roles, time and normalized size/position. Prefer full rather than clipped view, then confidence. If no unambiguous match, keep both.

- [ ] Write regressions for jittered seam same-person/one-miss with stable single ID, close distinct people preserved, crossed two-by-two ambiguous candidates, confidence/order invariance, clipped full-view preference and ball unchanged. Run `just test VisionGeometry` and `just test VisionTracker` to watch RED.
- [ ] Implement minimal one-to-one pairing with rejectable costs and predicted-track agreement for ambiguous cases; never rely on GT IDs. Run focused tests GREEN. If indistinguishable inputs defeat a proposed assertion, adjust the spec with an explicit ruling that abstains, never hide player loss.
- [ ] Run `just ci changed`, commit and push.

### Task 3: Full-rate score, inspect and document

**Files:** Modify `docs/vision/tracker-evaluation.md`, `docs/vision/dataset-provenance.md` only for changed provenance, `/root/setup/vision-p2-tracker-report.md`, and `/root/setup/vision-p2-tracker/crops-v2/README.md` and crops if final pose samples differ. Keep `tools/vision/replays.py` and historical sparse metrics unchanged.

- [ ] Rescore both 900-frame clips for oracle, noisy 5/15/30 and untiled RF with the pinned aarch64 evaluator. Save distinct metrics under `/root/setup/vision-p2-tracker/replays-v2/`; compare exact matched instances, switches, jerk, horizontal edge and ball observations to safe-final baseline.
- [ ] If targets fail, diagnose first before any further production adjustment; never trade continuity or valid close-player detections for a lower switch count. Record genuine limitations, citation and final trace filenames. Refresh 20 pose crops if their source poses changed materially.
- [ ] Run Python `unittest` replay suite and `just ci changed`; commit and push docs.

### Task 4: Independent review and NEEDS_REVIEW handoff

**Files:** Update final docs/report only if reviewer finds a concrete defect; use Hindsight bank `sst-cam`.

- [ ] Dispatch independent reviewer of complete branch change: cross-camera false merges, numerical stability, track lifecycle/ball preservation, threshold and report provenance. RED→GREEN any actionable findings; rerun full evaluation if algorithm changes.
- [ ] Run `just ci changed` (all runnable tests), `git diff --check`, compare local/remote HEAD, retain Hindsight outcome and close dashboard as NEEDS_REVIEW. No PR and no Jetson.
