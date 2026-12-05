# Vision P2 noisy identity churn debugging plan

**Goal:** Identify and fix the source of the 5%-miss replay's thousands of ID switches without Jetson use; correct horizontal edge reporting and re-evaluate both 60-second windows.

**Scope:** Existing tracker/evaluator/replay generation, their focused tests, `docs/vision/` and the report under `/root/setup/`. No detector adapter, model, calibrated geometry, proto/app, Jetson or PR. Preserve sparse results and all media outside Git. Commit and push the feature branch at each verified milestone; stop NEEDS_REVIEW until B merges.

- [ ] Diagnose separately: quantify noisy input's actual misses, jitter, duplicate and false-positive rates; trace 3-player/one-miss tracker IDs; compare scorer assignments to tracker history on a real switch frame. Record root cause and a falsifiable regression before production edits.
- [ ] Fix only proven root cause(s), RED→GREEN focused tests. Rerun oracle and 5% 900-frame replays after each meaningful fix. Target ~0 oracle and <50 switches per clip at 5%; if unmet, diagnose rather than declare success.
- [ ] RED→GREEN horizontal-only edge metric, retaining 30 Hz output denominator and zero-frame behavior. Change metric label/JSON only if needed for correct semantics.
- [ ] Rescore both clips for oracle, noisy 5/15/30%, RF untiled; compare tiled only if time permits. Refresh `docs/vision/tracker-evaluation.md`, `docs/vision/dataset-provenance.md` if inputs change, and `/root/setup/vision-p2-tracker-report.md`. Label residuals, matched coverage, unavailable ball GT and synthetic geometry honestly. Regenerate pose crops if pose traces change materially.
- [ ] Verify Python tests and `just ci changed`, independent review, commit/push, Hindsight `sst-cam`, and close NEEDS_REVIEW without PR.
