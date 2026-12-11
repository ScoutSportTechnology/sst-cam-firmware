# Crowded-Gap Person Identity Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking. This document is for approval; do not implement until approved.

**Goal:** Reduce person ID switches through crowded RF-DETR detection gaps on clip 117093 without worsening the same normalized metric or matched GT, continuity, or IDF1 on 118575.

**Architecture:** Extend the existing offline Python identity audit to join GT, replay person detections and the C++ audit trace; never feed GT to the tracker. Reuse its IoU>0.5 maximum-cardinality matching and the test-preset `sst_vision_seam_audit` for the tracker output. Establish a reproducible two-clip baseline before trying one small change to the domain person's association or survival logic; retain that change only if all specified floors hold.

**Tech Stack:** Python 3 `unittest`, C++20/GTest, pinned compiler-image test preset, QEMU, external SoccerTrack RF jitter replays.

**Spec:** Accepted playbook job in this run; existing bucket evidence in `docs/vision/rf-noise-results.md` (especially lines 35–53).

## Global constraints

- Work solely in this run's isolated worktree; commit milestones locally. No push, PR or implementation in the planning step.
- Test on exactly `117093` and `118575`, 900 paired 15 Hz samples each, original `*-rf-jitter-f0-n900-r15hz-schema-v2.jsonl` and aligned `*-gt-f0-n900-r15hz.jsonl` under `/root/setup/vision-p2-tracker/replays-v2/`, variant `split`, test preset. Preserve RF balls, declared jitter and geometry.
- No appearance/ReID, new dataset, detector/engine, geometry or seam fusion, director, hardware, or raw media/replays/logs in Git. Keep result summaries in `docs/vision/tracker-crowded-gaps.md`; preserve diagnostic JSON outside Git.
- For per-frame matching use one-to-one maximum-cardinality then IoU, strictly >0.5; switched ID means change between successive *matched* observations of the same GT identity, including across unmatched samples. Use sampled-frame indices for streaks, never `pair_id` arithmetic.
- **Operational crowded-gap transition:** between consecutive matched observations of one GT player, count one opportunity when (a) that player's GT box overlaps a distinct GT player at IoU strictly >0.1 on either matched endpoint or on any intervening sampled frame, **or** (b) that player has at least two consecutive intervening sampled frames with no matched RF person detection in every camera view where its GT box is visible. This union follows the overlap and ≥2-miss evidence buckets, is observational rather than causal, and deliberately includes crowded immediate swaps as well as isolated ≥2-miss returns; report overlap and miss eligibility separately, with a transition counted only once if both apply. Require GT visibility and explicitly say when an RF miss is not observable. Compute `1000 × qualifying changed-ID transitions / qualifying matched-GT transitions`, using `null` if denominator is zero (not zero or a passing score). Neither all switches nor the GT coverage denominator changes.
- Per-player ledger contains consecutive sampled-frame episodes of **matched** (include matched track ID) and **absent output match** (GT visible but no assigned output), with inclusive start/end sample indices and source pair IDs. Split a matched episode when the track ID changes; distinguish GT missing/not visible from tracker absence if encountered. Do not mistake predicted output tracks for detector hits. Print a compact summary plus ledger in the audit JSON; no raw traces committed.
- Keep `analyze(audit, truth)` usable for existing callers (`tools/vision/score_recall.py`) and existing IDF1/switch fields unchanged; add an optional RF replay argument for the new metric. If the new analysis requires a replay, make its absence explicit rather than silently emitting a fabricated rate. Change `seam-audit.cpp` only if its existing `trace`/`events` cannot supply a verified field.

## Review focus

1. The same player overlapping a neighbor *and* returning after two RF misses is one numerator/denominator opportunity, not two; test it in Task 1.
2. Overlapping GT with consecutive matched frames can switch without detector misses; test it in Task 1.
3. A two-frame output absence without RF detector misses must not be treated as detector-miss evidence; test it in Task 1.
4. Source `pair_id` strides differ from sampled indices; the ≥2 threshold and ledger boundaries use sample counts, tested in Task 1.
5. No qualifying transitions (or missing GT visibility) must not give an artificial zero/improvement; test it in Task 1 and report the denominator in Task 2.

---

### Task 1: Auditable metric and per-player episodes

**Files:** Modify `tools/vision/identity_audit.py`; test `tools/vision/test_identity_audit.py`. Prefer no C++ change; if trace information is inadequate, extend `tools/vision/seam-audit.cpp` and `tools/vision/test_seam_audit.py` with a narrowly tested field.

**Interfaces:** Preserve `analyze(audit, truth)` and `summarize_matches(rows)` old outputs. Add `analyze(audit, truth, replay=None)` and an audit summary with `crowded_gap_switches`, `crowded_gap_transitions`, `crowded_gap_switches_per_1000` plus overlap/miss eligibility counts and `episodes` keyed by GT ID. Replay reads schema-v2 person detections only, projects to panorama using the replay's declared split offsets, clips GT per camera, and uses the existing assignment solver to determine a per-visible-camera detector miss. Audit and GT/replay pair IDs and timestamps must align in strictly increasing sample order or fail; do not classify from stale or mismatched replay evidence. Define the ledger episode JSON fields precisely in the tests before implementing.

- [ ] **Step 1 (RED):** Add hand-counted `unittest` rows for: overlap-only adjacent switch, two consecutive RF misses then switch, both conditions on one transition, one miss, output-only absence, no denominator, changed ID after a gap, 25 fps pair-ID strides, and GT visibility/episode boundaries. Include a fixture where per-camera duplicated detections cannot satisfy two GT players and a replay/GT alignment failure. Specify exact switch/opportunity/rate and ledger assertions (e.g. one switch over two eligible transitions gives 500/1k; no eligible transition gives `None`).
- [ ] **Step 2:** Run `PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/vision -p 'test_identity_audit.py' -v`; confirm new tests fail for the absent metric, not fixtures/imports.
- [ ] **Step 3 (GREEN):** Add only the replay-to-GT detector-miss timeline, eligibility counting and episodes needed by those tests. Reuse `_frame_matches`, `overlap`, existing GT coordinate scaling and the existing trace; preserve old CLI's two-argument use and add optional `REPLAY.jsonl` for the new metric.
- [ ] **Step 4:** Run the focused command above and full `PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/vision -p 'test_*.py' -v`; pass, and reconcile new numerator plus nonqualifying switches to `audit.full.id_switches` on fixture data.
- [ ] **Step 5:** Commit only the metric and tests (explicit `git add` paths; check staged stat/summary; Conventional Commit).

### Task 2: Freeze and document the two RF baselines

**Files:** Create `docs/vision/tracker-crowded-gaps.md`; no replay or artifact under Git.

**Interfaces:** Consume Task 1's CLI/JSON plus `audit.full` and existing IDF1; baseline output is two rows with numerator, matched-transition denominator, switches/1k, all switches, matched GT/19,800, GT continuity and IDF1. Include baseline source commit, test-preset image digest, replay names and exact reproduction command. Historical audit values (218/13,070 and 27/9,939) are cross-checks, **not** substitutes for fresh baseline runs; calculate fresh IDF1.

- [ ] **Step 1:** Build the unchanged baseline in the pinned compiler image using `just _run 'cmake --preset test && cmake --build --preset test'`; run `build/test/bin/sst_vision_seam_audit REPLAY GT split AUDIT` inside that image, with the worktree and `/root/setup/vision-p2-tracker` mounted at their absolute paths (follow `tools/vision/score_recall.py`), separately for both clips. Keep outputs at distinct paths under `/root/setup/vision-p2-tracker/`, not in the repo.
- [ ] **Step 2:** Run `python3 tools/vision/identity_audit.py AUDIT GT REPLAY` for each; verify audit and Python raw switch counts agree, the audit's matched counts agree with the canonical test-preset evaluator, and `len(events)==full.id_switches`. Record numerator and denominator independently, not just the rounded rate. Ensure the baseline has a nonzero denominator on both clips; otherwise do not tune against an undefined metric.
- [ ] **Step 3:** Write the baseline table, metric/ledger definitions, reproduce commands (including image/worktree/external-data mounts) and caveats: two in-sample excerpts, RF false-positive provenance unproven, no calibrated rig or hardware, no claim of causal attribution. Commit the summary document only after checking the numbers against the fresh JSON.

### Task 3: One domain-tracker candidate, hard acceptance gate

**Files:** Modify only the person path in `src/domain/vision/services/tracker.cpp` (and `tracker.hpp` only if genuinely necessary); test `tests/vision/tracker.test.cpp`; update `docs/vision/tracker-crowded-gaps.md` with comparison and attempts. Do not alter seam fusion or `RigEstimateGeometry`.

**Interfaces:** Same Task 2 RF inputs, metric and baselines. Candidate is a single locally motivated association **or** gap-survival rule selected from the baseline episode ledger (not a presupposed threshold). Existing `Tracker::Update` and output models remain unchanged. No GT/replay-derived state enters production tracking. If no candidate passes, revert its source/test changes, retain metric, baseline and a concrete documented failed attempt; no empty skeleton.

- [ ] **Step 1 (RED):** Identify a specific high-contribution crowded-gap player episode from Task 2; make a minimal synthetic three-person RF-like gap/crossing regression through `Tracker::Update` and `PlayerMetrics` that currently fails on ID continuity while preserving all matched players. Check existing tests for same-camera close distinct players, split seam, lost-ID expiry, stale timestamps and ball behavior.
- [ ] **Step 2:** Run `just test VisionTracker` and confirm the new case fails for the intended ID switch, not unrelated setup.
- [ ] **Step 3 (GREEN):** Change only one association or survival rule, with no new dependency or detector/geometry behavior; run the focused tracker tests and Task 1 audit tests.
- [ ] **Step 4:** Rebuild the **test preset** and rescore both original RF jitter split replays with fresh, uniquely named external audit/summary files. For 117093 require a strictly lower crowded-gap switches/1k; for 118575 require no increase. On **each** clip require matched GT count, GT continuity and IDF1 each ≥ its Task 2 baseline; compare full-precision numbers, not rounded display. Also show all raw switches and transition denominators so suppression or a shrinking opportunity set is visible. Inspect per-player ledgers for disappeared identities and test the chosen regression. If any gate fails, revert only this task's candidate changes (not Tasks 1–2), document measured failure and ship no tracker change.
- [ ] **Step 5:** Run `.paseo/plugins/playbooks/scripts/checks.sh` with `PLAYBOOK_INPUT_AREA=all` (full `just ci`, vision Python tests and module-load checks) and record pass/fail honestly; finish results documentation, explicitly stage files, inspect staged stat/summary for submodule deletion, and commit the accepted candidate or metric-only outcome. No push or PR until a separately authorized playbook step.

## Self-review / handoff

The metric, ledger, baseline, both-clip acceptance gate, rejected-attempt path, reproduction, results file and checks are each owned above. Implementation must first inspect fresh baseline player episodes before deciding the single tracker rule; this is intentionally not a speculative preselected threshold. The smaller option is metric + baseline only if no safe tracker rule passes. Request human approval of this plan before any code change.
