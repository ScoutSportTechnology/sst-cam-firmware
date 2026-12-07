# Calibrated detector-noise replay and RF switch audit (2026-12-07)

**Scope:** 900 paired 15 Hz frames from each of SoccerTrack v2 117093 and 118575; see [calibration method and per-clip/per-camera statistics](rf-noise-calibration.md). These are two **in-sample** clips, with no held-out detector calibration and no Jetson run. The source replays, GT, generated profiles and score JSON remain outside Git under `/root/setup/vision-p2-tracker/replays-v2/`. No tracker, director, detector or rig geometry was changed.

## Synthetic model and fit

`replays.py --mode noisy-calibrated --match 117093 --rate 15 --seconds 60 --output-dir /root/setup/vision-p2-tracker/replays-v2` (repeat for 118575) loads `<clip>-rf-noise-profile.json` from the external `replays-v2/` profile directory. Seed 42 is fixed by default; source records contain no GT IDs. Each visible GT/player/camera uses a size/crowding-stratified hit/miss two-state transition, camera-pooled fallback for missing conditional rates, and empirical first-visibility miss probability. Matched boxes have per-camera AR(1) center and log-width/log-height residuals; the stated `jitter_px` is the separately measured fusion allowance, **not** an extra displacement. Unmatched person observations resample the external RF unmatched-box *frame groups* in source-frame order; this preserves observed persistence and spatial/size/confidence coupling instead of one independent uniform random false positive. The profile stores all source pair IDs, including zero-unmatched frames. Frame groups are deterministic and repeat on windows longer than their source; they are not fresh detector output. GT annotations may omit people, so these boxes are **unmatched proxies, not proven false positives**.

Refit each generated replay with `rf_noise.py` against its GT sidecar, writing `<clip>-generated-noise-profile.json` outside Git. The table compares measured RF → calibrated. One fixed seed is a diagnostic, not a statistical confidence interval. Bounds that are met: per-camera hits within **6.1%**, unmatched boxes within **17%**, all four center/log-size residual standard deviations within **10%**, and all four lag-1 slopes within **0.06**. Burst median/p95 **do not** meet a 20%-relative tolerance on every camera; the long, player-specific RF occlusions are not captured by a two-state model, so this is a known failed fit.

| Clip | Cam | Matched / visible GT, RF → calibrated | Unmatched boxes, RF → calibrated | Miss burst p95 frames, RF → calibrated | Center x std px, RF → calibrated | Center x lag-1 slope, RF → calibrated |
|---|---:|---:|---:|---:|---:|---:|
| 117093 | 0 | 5,948 → 5,805 / 6,633 | 3,458 → 3,572 | 7.3 → 8.0 | 4.44 → 4.27 | .545 → .507 |
| 117093 | 1 | 8,313 → 7,982 / 14,097 | 2,604 → 2,853 | 44 → 25.2 | 3.94 → 3.70 | .671 → .620 |
| 118575 | 0 | 3,177 → 2,984 / 4,911 | 1,527 → 1,712 | 28.8 → 20 | 3.50 → 3.32 | .703 → .683 |
| 118575 | 1 | 8,772 → 8,308 / 16,687 | 2,423 → 2,644 | 83 → 51 | 3.41 → 3.17 | .728 → .701 |

RF's maximum miss streaks are 77/355 and 114/877 samples across cameras 0/1, versus 19/209 and 33/173 synthetic. RF 118575 cam 1 is near-blind to a particular GT player for almost the entire window; stationary per-stratum Markov draws make many more brief interruptions of many players instead. Resampling RF unmatched boxes carries genuine visual content and GT-unmatched duplicates into the synthetic stream; **this model is not a detector-independent extrapolation**, and matching marginal counts does not imply matching identity outcomes. There is no safe reason to tune the tracker against a generated replay as though its switch count matched RF.

## Tracker scores: calibrated versus RF

All runs use the unchanged test-preset tracker/evaluator, IoU strictly >0.5 one-to-one GT scoring. Each clip has **19,800 GT instances**, 22 GT tracks, 900 input samples and 1,799 output ticks. Gaps retain the previous matched track ID. The RF split scores are independently reproduced from original jitter-stamped RF replays with ball detections intact. The calibrated split runs use generated schema-v2 replays; panorama is a **diagnostic counterfactual**, not the canonical evaluator: [`tools/vision/calibrated_panorama.py`](../../tools/vision/calibrated_panorama.py) projects camera-1 boxes by +3660 into a single camera-0 7500×2160 view, drops camera-1 observations with IoU >0.5 against previously retained observations, and scores with the panorama seam auditor. Run `python3 tools/vision/calibrated_panorama.py /root/setup/vision-p2-tracker/replays-v2/<clip>-noisy-calibrated-f0-n900-r15hz-schema-v2.jsonl /root/setup/vision-p2-tracker/rf-noise/<clip>-noisy-calibrated-panorama.jsonl`, then run the test-preset `sst_vision_seam_audit` with that panorama replay, the matching GT sidecar and `panorama` to regenerate `<clip>-noisy-calibrated-panorama.audit.json`. The preserved panorama inputs/audits and split score JSONs are under `/root/setup/vision-p2-tracker/rf-noise/`. The heuristic may delete distinct nearby people or keep duplicate views; do not compare its matched counts as an acceptance floor.

| Clip | Input/view | GT matched / 19,800 | ID switches | Gap versus RF split |
|---|---|---:|---:|---:|
| 117093 | RF, split | 13,070 | **218** | — |
| 117093 | Calibrated, split | 14,072 | **536** | +318 |
| 117093 | Calibrated, panorama diagnostic | 13,949 | **508** | +290 (different view) |
| 118575 | RF, split | 9,939 | **27** | — |
| 118575 | Calibrated, split | 11,063 | **372** | +345 |
| 118575 | Calibrated, panorama diagnostic | 11,011 | **388** | +361 (different view) |

**Result: NEEDS_REVIEW.** The requested close-to-RF switch counts were **not achieved** (536/372 vs 218/27). The split→panorama change is −28/+16 switches, much smaller than the calibration→RF gap. Better marginal miss/jitter/extra-box fits alone therefore cannot be substituted for realistic player-correlated occlusion and true/extra detection provenance. The old iid noisy-5% split scored 410/259, but had ~98% GT continuity against RF's 66%/50%, so its raw switch total was not a like-for-like quality comparison either. Do not treat fewer RF switches in the lower-coverage clip as proof of robust association.

## Why RF 117093 switches more

`tools/vision/seam-audit.cpp` now accepts RF person **and ball** observations, preserving the exact input instead of filtering or relabeling. Run `python3 tools/vision/classify_rf_switches.py` to reproduce the diagnostic buckets using preserved `/root/setup/vision-p2-tracker/rf-noise/{117093,118575}-rf-jitter-t04.audit.json` (the script and audit outputs are durable, not a product API). The test-preset audit itself is reproducible with `sst_vision_seam_audit /root/setup/vision-p2-tracker/replays-v2/<clip>-rf-jitter-f0-n900-r15hz-schema-v2.jsonl /root/setup/vision-p2-tracker/replays-v2/<clip>-gt-f0-n900-r15hz.jsonl split /root/setup/vision-p2-tracker/rf-noise/<clip>-rf-jitter-t04.audit.json` in the pinned compiler image. Test-preset audit and `identity_audit.py` independently agree with the canonical RF scores: **218 / 13,070 matched** for 117093 and **27 / 9,939 matched** for 118575. Per-frame assignments use maximum-cardinality then maximum-IoU at >0.5; the event is a changed ID across successive matched observations of the same GT player, even with unmatched samples between. A separate per-camera GT↔RF person assignment supplies intervening detection-miss evidence. Categories below are mutually exclusive **in this priority order**: reciprocal close-player exchange; other seam-location event; ≥2 immediately preceding RF misses for that identity; GT-free recent new-track location (FP-like, unproven); other GT player overlapping by IoU >0.1; newly output track; absent prior output track; unresolved. They are **observational labels**, not proven causation or internal tracker telemetry; an event can have multiple factors but is counted once.

| Evidence bucket | 117093 | 118575 |
|---|---:|---:|
| Reciprocal close-player ID exchange, overlapping GT boxes | 14 | 0 |
| Other seam-zone switch (mechanism unproven) | 5 | 1 |
| ≥2 immediately preceding detector misses for that GT identity | 101 | 6 |
| GT-free recent new-track location (FP-like, unproven) | 9 | 3 |
| Another GT player overlaps at switch, without above evidence | 60 | 4 |
| Newly output track ID, without above evidence | 6 | 9 |
| Prior output track absent, provenance unknown | 4 | 1 |
| Other/ambiguous | 19 | 3 |
| **All switches** | **218** | **27** |

At 117093 pair **390**, overlapping GT 5/19 exchange output track IDs 22↔6; at pair **473**, GT 8/19 exchange 35↔19. At pair **150**, GT 4 changes track 25→13 after four immediately preceding sampled detector misses (the source pair-ID gap is seven 25 fps frames). The 118575 seam-zone switch at pair **796** (GT 16, track 33→17) has no established seam cause. Across all classes, **153/218** 117093 switches have another GT box overlapping at IoU >0.1, versus **7/27** on 118575. Only **7/218 vs 1/27** occur in seam coordinates; seam location is not proof of seam mechanism. The dominant evidence is denser close-player ambiguity combined with interrupted detection coverage, **not a demonstrated false-positive or seam failure**. The nine/three FP-like events are based only on a track occupying a GT-free region within the preceding 20 source frames; they do not prove an unmatched RF detection birthed or stole that track. Because 118575 matches only 50% of GT, a lower raw switch count also reflects fewer opportunities to switch.

**Next tracker target (separate scope):** test identity preservation through *crowded detection gaps* on RF, with **raw switches per 1,000 matched GT transitions in crowded areas**, paired with GT continuity and IDF1 floors so suppressing output cannot fake improvement. Preserve a per-player matched/absent episode ledger, compare the same metric on both RF clips and an additional held-out clip if one becomes available, and require no loss of matches before proposing any tracker changes. A new appearance cue or dataset, tracker edits, and Jetson validation were expressly outside this job and were not attempted.
