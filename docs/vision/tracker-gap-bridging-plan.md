# Crowded-Gap Tracker Bridging Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking. This plan awaits human approval; do not implement it in the planning step.

**Goal:** Preserve person-track identity through crowded detector gaps, improving #116's RF crowded-gap rate without losing matched GT coverage, GT continuity, or IDF1.

**Architecture:** Leave the existing replay, geometry, fusion, ball, and evaluator paths alone. Run up to three isolated person-tracker hypotheses against the same baseline; each uses its own focused red/green tests and a complete six-input test-preset rescore. Keep only an independently qualifying candidate, or ship documentation of failed attempts with the tracker unchanged.

**Tech Stack:** C++20, existing GTest and `PersonKalman`, pinned compiler-image test preset/QEMU, `sst_vision_seam_audit`, Python `identity_audit.py`, external schema-v2 replays.

**Spec:** Accepted Feature playbook job; metric definition and #116 baseline in `docs/vision/tracker-crowded-gaps.md`; historical ruled-out experiments in `docs/vision/tracker-evaluation.md` (2026-12-07).

## Global Constraints

- Work only in this run's isolated worktree. This step writes and commits **only this plan**; no implementation, push, PR, merge, or hardware access before approval.
- Compare 117093 and 118575, each 900 paired 15 Hz samples and 19,800 GT instances, using their original oracle, noisy-miss0.05, and `rf-jitter` schema-v2 replays under `/root/setup/vision-p2-tracker/replays-v2/`, corresponding `<clip>-gt-f0-n900-r15hz.jsonl`, and `split` replay geometry. Preserve RF ball observations and declared jitter. Build and score in the **test preset**, not Debug.
- The Python audit's crowded-gap transition is consecutive matched observations of one GT ID, eligible if GT overlap IoU >0.1 at an endpoint or intervening sample, or at least two consecutive intervening *sampled* frames have no matched RF detection in every camera where that GT is visible. Rate = 1,000 × qualifying changed-ID transitions / qualifying transitions; never substitute all switches or treat an absent/zero denominator as improvement. Use replay-backed timestamp/pair-ID validation and one-to-one IoU >0.5 GT matching. GT is for offline scoring, never tracker input.
- #116 RF floors: 117093 199/1,766 = 112.68403171007928 switches/1k, matched 13,070/19,800, continuity 0.6601010101010101, IDF1 0.47490120687813736; 118575 18/640 = 28.125, matched 9,939/19,800, continuity 0.501969696969697, IDF1 0.49681967726774245. **Acceptance uses 117093 rate <112.68** (the specified strict rounded target, not merely <112.68403171007928), 118575 rate <=28.125; on *both*, RF matched/continuity/IDF1 >= the unrounded #116 values. Oracle matched >=19,795/19,800 respectively and switches <=14/20. Compare full-precision values, and publish numerator/denominator so a denominator-only rate change is visible.
- Do not retry the rejected Mahalanobis/heading/hysteresis, wider seam or clipped-view gates, center-cost tie-break, or uncontrolled velocity experiments. No appearance/ReID, new datasets, detector/engine/dedupe/seam fusion, `RigEstimateGeometry`, director, Jetson/hardware, dependencies, or raw replays/logs/media in Git. Change only `tracker.*` and, for candidate B if needed, `person-kalman.*`, plus tracker tests and the results document.
- Preserve `Tracker::Update(const DetectionSet&) -> TrackSet`, role compatibility, one-to-one assignment, confirmation, ball path, stale timestamp handling, and the distinction between 500 ms visible-output lifetime (`kTrackLifetimeNs`) and 1 s confirmed-ID retention (`kPersonLifetimeNs`). Existing lost tracks already participate in ordinary association; candidate A must introduce a genuinely separate *pre-birth* stage rather than rename the existing pass.

## Review Focus

1. Two nearby distinct same-role players versus a reappearing lost player: tests must keep both matches; no proximity-only blanket suppression (the earlier safety ruling applies especially to C).
2. One unmatched detection eligible for two lost IDs: a deterministic one-to-one assignment must never resurrect both (A test).
3. A track beyond 500 ms but within 1 s can reclaim its ID; after 1 s it cannot, and predicted-only boxes do not fake observed coverage (A/B tests).
4. Stale/repeated timestamp, first frame and irregular interval: no double predict, negative elapsed time or unbounded/NaN box (B tests).
5. Suppressing a newborn next to a lost track can hide a real close player: C test must reject that behavior, even when the tempting synthetic duplicate case improves.

---

### Task 1: Freeze baseline and reproducible comparison

**Files:** Read `docs/vision/tracker-crowded-gaps.md`, `tools/vision/identity_audit.py`, `tools/vision/seam-audit.cpp`; create `docs/vision/tracker-gap-bridging.md` when results are available. No production change.

**Interfaces:** Input `sst_vision_seam_audit REPLAY GT split AUDIT.json`; `python3 tools/vision/identity_audit.py AUDIT.json GT REPLAY` yields `crowded_gap_switches`, `crowded_gap_transitions`, `crowded_gap_switches_per_1000`, `idf1`, and per-player `episodes`. Audit `full` yields `matched_instances`, `continuity`, `id_switches`; `events` reconciles switches. The canonical evaluator `sst_vision_evaluate REPLAY GT` independently verifies match/switch totals.

- [ ] **Step 1:** Check all six replay/GT paths exist and inspect `git status`/current baseline commit. Build unchanged source via `just _run 'cmake --preset test && cmake --build --preset test'` from this worktree. Mount both the worktree and `/root/setup/vision-p2-tracker` at their absolute paths into the image named by `compiler-image/DIGEST`, with `QEMU_LD_PREFIX=/l4t/targetfs` (reuse the Docker invocation in `docs/vision/tracker-crowded-gaps.md`).
- [ ] **Step 2:** For each clip and each variant `oracle`, `noisy-miss0.05`, `rf-jitter`, run `build/test/bin/sst_vision_seam_audit` in that image with `split`, writing uniquely named `*.audit.json` under `/root/setup/vision-p2-tracker/`; run `sst_vision_evaluate` on the same input and GT and reconcile matched/switch counts. Run `identity_audit.py AUDIT GT REPLAY` for the RF rows; for oracle/noisy-5 collect its existing matched/switch outputs and IDF1 using `analyze` with **no replay**, because RF-miss eligibility belongs only to RF. Verify `len(events) == full.id_switches == identity.switches` for each row. If #116 baseline values do not reproduce, stop and diagnose before tuning.
- [ ] **Step 3:** Record source SHA, image digest, six baseline rows, and RF crowded-gap numerator/denominator plus matched, continuity and IDF1 in the results document. Retain machine-readable audits and per-player ledgers outside Git. Inspect the RF episodes (e.g. 117093 GT 5/19 near pair 390 and GT 4 near pair 150) to choose a concrete gap fixture rather than assume the causal assignment.

### Task 2: Candidate A — lost-track recovery before birth

**Files:** Modify `src/domain/vision/services/tracker.cpp` and, only for a small private helper declaration, `tracker.hpp`; test `tests/vision/tracker.test.cpp`.

**Interfaces:** Preserve `Tracker::Update`; introduce a private pre-birth association step in `UpdatePersons` after the existing high/low passes and before `BirthPersons`. It considers only unmatched, high-confidence person detections and unmatched *confirmed lost* states (`timestamp_ns - observed_ns > kTrackLifetimeNs && <= kPersonLifetimeNs`); uses each state's already-predicted `filter.box()`/`track.box`, role compatibility and existing `BestAssignment`. Relax the existing 140 px person-distance gate **for this stage only**, with one deliberately bounded threshold chosen from the baseline fixture; no duplicate birth for a matched recovery, no resurrection past expiry.

- [ ] **Step 1 (RED):** Add a tracker test with a confirmed moving person, >500 ms missed output, and reappearance just outside 140 px from its coasted box but within the proposed bounded lost gate; assert same ID, its matched box, and no duplicate birth. Add adjacent distinct-player and two-lost/one-detection cases asserting no ID theft/double recovery. Run `just test VisionTracker`; confirm the intended new test fails before implementation.
- [ ] **Step 2 (GREEN):** Make the smallest tracker-only pre-birth stage; do not widen active-track association or change fusion. Run `just test VisionTracker`, explicitly including `SplitPlayerCrossingSeamBothWaysKeepsOneId`, expiry, close-player and stale-timestamp tests.
- [ ] **Step 3:** Run the **complete Task 1 six-input rescore from a clean test-preset rebuild** and apply the global gates. Write all six rows (RF numerator/denominator/rate, matched, continuity, IDF1, all switches; oracle/noisy matched and switches), reasons for keep/reject and any failed test to `docs/vision/tracker-gap-bridging.md`. If it fails, restore only A's source/test edits to baseline before trying B; keep its external evidence and written result. Do not stack A with B or C.

### Task 3: Candidate B — damp missed Kalman velocity

**Files:** Modify `src/domain/vision/services/tracker.cpp` and, only if needed for velocity-state consistency, `person-kalman.hpp/.cpp`; test `tests/vision/tracker.test.cpp`.

**Interfaces:** Starting from Task 1 baseline, preserve `PersonKalman::Predict(float)` and `Correct(const DetectionBox&)` for observed updates. During *unmatched* person steps, coast by prediction without correction and damp velocity once per missed interval in the filter so public `track.vx/vy` and the next predicted box agree; do not double-predict before `FusePersons` and `UpdatePersons`. Keep separate 500 ms output and 1 s ID retention limits, never turn predicted output into detector observations.

- [ ] **Step 1 (RED):** Add tests for two missed samples showing decreasing coast displacement/velocity and a same-ID return, no damping during continuously matched motion, 500 ms/1 s boundary behavior, bounded boxes with irregular timestamps and unchanged stale-timestamp output. Run `just test VisionTracker`; see the miss-damping assertion fail before changing code.
- [ ] **Step 2 (GREEN):** Implement one bounded damping rule on unmatched confirmed person state; retain Kalman covariance/velocity consistency if the filter changes. Run `just test VisionTracker` including the seam-crossing and close-player tests.
- [ ] **Step 3:** Independently rebuild/rescore the complete six-input matrix as in Task 2, append all values and gate decision. Reject and restore B source/tests if any gate fails; do not retain A unless A independently passed and is ultimately selected. No parameter sweeps or earlier ruled-out no-extrapolation experiment.

### Task 4: Candidate C — narrowly scoped birth suppression

**Files:** Modify `src/domain/vision/services/tracker.cpp` (and `tracker.hpp` only if necessary); test `tests/vision/tracker.test.cpp`.

**Interfaces:** Starting from baseline, consider only an unmatched high-confidence *newborn candidate* next to a confirmed track that became lost within the existing 1 s retention, inside `BirthPersons`. This is an experiment, **not authorization to discard an ambiguous distinct player**: require an unambiguous relation to the lost state and keep the ordinary birth when multiple plausible identities or independently visible distinct same-role detections exist. If the evidence cannot separate a new player from a duplicate, record C as unsafe rather than ship proximity-only suppression.

- [ ] **Step 1 (RED):** Add a synthetic lost-person/extra-detection case that births a duplicate at baseline, and a nearby two-player reappearance case that must retain both output matches; assert no suppressed GT-equivalent person, no duplicate and expiry behavior. Run `just test VisionTracker` and verify the targeted duplicate test fails while the distinct-person safety case passes.
- [ ] **Step 2 (GREEN):** Try only a local, bounded suppression condition that passes both tests without changing active association/fusion; run `just test VisionTracker` including seam crossing. If no geometrically justified condition can satisfy the safety test, keep the current tracker and document that C is unsafe; do not invent ReID evidence.
- [ ] **Step 3:** For any implemented C, rebuild/rescore **all six inputs independently** as in Task 2, document full results and gate outcome, then restore source/tests if rejected. Do not combine candidates to manufacture a pass. Stop after at most these three candidates (earlier if one accepted and further attempts are unnecessary).

### Task 5: Select and verify delivery

**Files:** Keep only a passing candidate's minimal `tracker.*`/optional `person-kalman.*` and its new tests, plus `docs/vision/tracker-gap-bridging.md`. If none passes, keep tracker and tracker tests byte-identical to baseline; ship only the results document.

**Interfaces:** Compare each candidate independently against Task 1 baseline and the global floors. If several pass, keep the smallest passing single candidate; never layer them without a fresh separately scoped approval and rescore.

- [ ] **Step 1:** Finish the results table with baseline and every attempted candidate on both clips and all three input variants; state exact RF numerator/denominator/rate, all switches, matched, continuity, IDF1, oracle coverage/switches, seam test result and why each was accepted/rejected. Note that the two clips are in-sample, not proof of hardware or generalization; never commit large/raw artifacts.
- [ ] **Step 2:** Rebuild and rerun the full six-input matrix on the exact final source (baseline if none qualified); rerun `just test VisionTracker` and `PLAYBOOK_INPUT_AREA=all PLAYBOOK_INPUT_BASE=development bash .paseo/plugins/playbooks/scripts/checks.sh` from the worktree. The check runs `just ci`, vision Python tests and module-load checks when source/tests changed; for documentation-only outcomes its path filter can skip the build, so report that and cite the independent tracker tests/rescores instead of implying `just ci` ran.
- [ ] **Step 3:** Explicitly stage only intended source/tests/results files, inspect `git diff --cached --stat` and `git diff --cached --summary` for submodule deletions, then make a Conventional Commit. Report any unmet gate honestly; leave push/PR/merge to the separately authorized playbook steps.

## Handoff

Review this plan before implementation. The smaller acceptable outcome is a measured results-only PR if all safe candidates fail; no unsupported tracker change or hardware claim is justified by the existing two excerpts.
