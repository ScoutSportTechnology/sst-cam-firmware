# Final-review fix wave — 2026-12-04

Status: **local-only; benchmark regression; needs scoped re-review. Do not push.** Base: clean pushed `0751f25`. Scope: exact projected cross-camera person abstention when one predicted identity supports both views, and reconciliation of the historical audit v1 / current evaluator v2 integration fixture. No Jetson, PR, new dependency, detector change, or replay input edit.

## Changes and root cause

- `FusePersons` previously treated an exact cross-camera box as compatible if both observations matched a single established person prediction. Its edge selection then discarded one view. Added only a four-field projected-box exact-equality abstention in person fusion; ball dedupe and `RigEstimateGeometry` unchanged. `tests/vision/geometry.test.cpp` exercises both camera orders with one predicted track and checks both views are retained. `tests/vision/tracker.test.cpp` starts with one visible person, then supplies repeated exact cross-camera pairs and checks the original ID and a second confirmed ID survive. Both were RED (one retained view / one person) before the change, and GREEN afterward.
- `tools/vision/test_seam_audit.py` fed a historical v1 replay to `sst_vision_evaluate`, which now requires v2 geometry. The audit itself requires v1. The integration test now runs the historical audit with its unchanged v1 header, then rewrites only its synthetic replay header to valid v2 geometry before running the normal evaluator against the same rows/truth. `docs/vision/seam-ablation.md` now distinguishes preserved v1 diagnostic/audit inputs from current v2 replay generation and evaluator. No historical replay was replaced.
- `docs/vision/tracker-evaluation.md` records the measured oracle regression and the resulting unaccepted status. No separate external report changed: historical files remain immutable, and the external v2 replays/baseline metrics remain untouched.

## Verification

- RED `just test VisionGeometry.ExactCrossCameraPersonsKeepBothWithOnePredictedIdentity`: expected 2, got 1 (`/tmp/opencode/vision-final-red-geometry.log`). RED `just test VisionTracker.ExactSeamPairAfterExistingTrackPreservesSecondPerson`: expected 2 confirmed persons, got 1 (`/tmp/opencode/vision-final-red-tracker.log`). First combined filter invocation was rejected by the recipe shell (`|` interpreted as a pipe); both individual re-runs reproduced the correct failures.
- GREEN `just test VisionGeometry` (1/1 suite), `just test VisionTracker` (1/1 suite); `/tmp/opencode/vision-final-green-geometry.log`, `/tmp/opencode/vision-final-green-tracker.log`.
- Binary integration RED with both env vars: historical v1 header causes `sst_vision_evaluate` to exit 1 (`/tmp/opencode/vision-final-red-audit.log`). First naive change to v2 failed because the historical auditor requires v1; corrected by keeping the audit v1 and supplying v2 only to evaluator. GREEN `just _run 'SST_VISION_AUDIT_BIN="$PWD/build/test/bin/sst_vision_seam_audit" SST_VISION_EVALUATE_BIN="$PWD/build/test/bin/sst_vision_evaluate" python3 -m unittest tools/vision/test_seam_audit.py -v'`: 2/2 cases pass (`/tmp/opencode/vision-final-green-audit.log`). Binaries from `build/test/bin` executed under qemu inside pinned compiler image.
- `just ci changed` final attempt: lint, debug compile, test preset and **115/115** runnable CTest suites passed (`/tmp/opencode/vision-final-ci4.log`); tidy selection 21/21, bt recovery 7/7, deploy install 84/84. Earlier CI iterations found unchecked-optional access, short identifiers and formatting in new code; these were corrected, not waived.
- Ten schema-v2 900-pair inputs evaluated with `build/test/bin/sst_vision_evaluate` under qemu in the pinned compiler image, input and reference data mounted read-only; comparison script `/tmp/opencode/vision-final-compare.py`, full console `/tmp/opencode/vision-final-replays.log`, changed oracle evaluator outputs `/tmp/opencode/vision-final-{117093,118575}-oracle.metrics.json`. Compared every top-level metric and **all pose samples** against preserved `*-exact-split-e4bd4c7.metrics.json` (0751f25) and `*-bytetrack-e035803.metrics.json` (e035803). Eight input results are identical to both baselines. Both oracle inputs differ from both baselines as below; comparison intentionally exits 1 on differences.

| Clip / input | Matched / 19,800 (current vs both baselines) | Switches (current vs both baselines) | Current edge ticks | Current ball observations | Current mean normalized jerk vs both baselines | Pose samples |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| 117093 oracle | 19,795 vs 19,795 | **149 vs 125** | 400 | 0 | 59.567751517336085 vs 58.50244468380387 | differ |
| 117093 noisy 5% | 19,459 vs 19,459 | 593 vs 593 | 403 | 0 | equal | equal |
| 117093 noisy 15% | 19,282 vs 19,282 | 507 vs 507 | 403 | 0 | equal | equal |
| 117093 noisy 30% | 18,624 vs 18,624 | 622 vs 622 | 403 | 0 | equal | equal |
| 117093 RF | 13,081 vs 13,081 | 224 vs 224 | 10 | 900 | equal | equal |
| 118575 oracle | **19,799 vs 19,800** | **350 vs 345** | 0 | 0 | 50.10709963360689 vs 50.263321798649905 | differ |
| 118575 noisy 5% | 19,453 vs 19,453 | 609 vs 609 | 0 | 0 | equal | equal |
| 118575 noisy 15% | 19,198 vs 19,198 | 605 vs 605 | 0 | 0 | equal | equal |
| 118575 noisy 30% | 18,686 vs 18,686 | 617 vs 617 | 0 | 0 | equal | equal |
| 118575 RF | 9,939 vs 9,939 | 62 vs 62 | 20 | 897 | equal | equal |

## Diagnosis and risks

First diverging output poses occur at pair 126 (117093) and pair 610 (118575); the respective oracle rows contain three and two exactly matching projected cross-camera pairs. Exact pair observations already occur at pair 0 (seven and two). Across the entire 900-pair windows, 117093 has 574 exact pairs on 319 distinct pairs of frames; 118575 has 1,223 exact pairs on 645. The exact projected-box guard therefore triggers on real synthetic oracle duplicate camera views, not just the synthetic safety regression. Keeping both views can create competing IDs for the same underlying player; this explains the *plausible mechanism* of extra switches, but no internal assignment/birth trace was collected to prove each switch's cause. Top-level coverage/switch differences are independently measured, so no pass or improvement is claimed. The 118575 one-match loss violates no-worse-coverage and both oracle switch counts worsen. Do not solve this by a broad proximity suppression: two distinct co-located people are indistinguishable with current box/timestamp information. No Jetson/hardware validation; no PR or push.
