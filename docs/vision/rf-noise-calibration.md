# RF detector noise calibration (two SoccerTrack v2 clips)

## Reproduce and consume

```bash
python3 tools/vision/test_rf_noise.py -v
python3 tools/vision/rf_noise.py --gt /root/setup/vision-p2-tracker/replays-v2/117093-gt-f0-n900-r15hz.jsonl --rf /root/setup/vision-p2-tracker/replays-v2/117093-rf-jitter-f0-n900-r15hz-schema-v2.jsonl --clip 117093 --output /root/setup/vision-p2-tracker/replays-v2/117093-rf-noise-profile.json --evidence-root /root/setup/vision-p2-tracker/replays-v2/rf-noise-evidence
python3 tools/vision/rf_noise.py --gt /root/setup/vision-p2-tracker/replays-v2/118575-gt-f0-n900-r15hz.jsonl --rf /root/setup/vision-p2-tracker/replays-v2/118575-rf-jitter-f0-n900-r15hz-schema-v2.jsonl --clip 118575 --output /root/setup/vision-p2-tracker/replays-v2/118575-rf-noise-profile.json --evidence-root /root/setup/vision-p2-tracker/replays-v2/rf-noise-evidence
```

Each clip supplies **900 aligned paired samples** (frame IDs 0–1498, sampled at 15 Hz from 25 Hz). GT coordinates are 4096×1080; convert each annotated box to each visible 3840×2160 camera using x×(7500/4096) minus camera offset (0 or 3660), y×2, then clip to camera bounds. Per frame **and camera**, match GT persons to RF `class=person` detections one-to-one with maximum-cardinality, then maximum-IoU Hungarian assignment; valid matches have **IoU strictly >0.5**. Thus one RF box cannot explain two crowded GT boxes. GT IDs are used for *offline temporal measurement only*, never entered into replay or unmatched-box evidence. RF input is `rf-jitter`, containing detector outputs and its declared jitter (117093 **9.3 px**, 118575 **8.2 px**); residuals therefore measure **the jittered replay**, not a pristine detector or independent additive jitter.

Camera-local GT height defines bins **<60, 60–<120, ≥120 px**; `crowded` means another *camera-visible GT center* is within **1.5× the larger GT box height** (Euclidean distance). Counts below are box-time opportunities, not unique players. For Markov transitions, observations must belong to the same GT ID and camera in **adjacent sampled frames**; stratum transitions count only when the stratum is unchanged, while camera-pooled transitions include cross-stratum changes. Missing denominator yields JSON `null`, not zero. Miss bursts are consecutive *sampled* visible GT frames without an assigned RF detection, terminated when an identity disappears; their duration must not be interpreted as continuous source-video frames.

## Miss measurement and usable two-state parameters

| Clip | Cam | GT | Hits | Miss | P(miss\|hit) pooled | P(miss\|miss) pooled | Miss bursts (median / p95 / max sampled frames) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 117093 | 0 | 6,633 | 5,948 | 10.33% | .0345 | .7085 | 2 / 7.25 / 77 |
| 117093 | 1 | 14,097 | 8,313 | 41.03% | .0688 | .9016 | 3 / 44 / 355 |
| 118575 | 0 | 4,911 | 3,177 | 35.31% | .0683 | .8752 | 2 / 28.8 / 114 |
| 118575 | 1 | 16,687 | 8,772 | 47.43% | .0478 | .9470 | 2 / 83 / 877 |

| Clip | Cam | GT size (px) | Crowding | GT | Hits | Miss | P(miss\|hit) | P(miss\|miss) |
|---|---:|---|---|---:|---:|---:|---:|
| 117093 | 0 | <60 | crowded | 4 | 1 | 75.00% | null | 1.0000 |
| 117093 | 0 | <60 | isolated | 3 | 1 | 66.67% | null | 1.0000 |
| 117093 | 0 | 60–<120 | crowded | 1,801 | 1,507 | 16.32% | .0454 | .7726 |
| 117093 | 0 | 60–<120 | isolated | 1,947 | 1,663 | 14.59% | .0574 | .6716 |
| 117093 | 0 | ≥120 | crowded | 1,910 | 1,825 | 4.45% | .0210 | .5753 |
| 117093 | 0 | ≥120 | isolated | 968 | 951 | 1.76% | .0068 | .7778 |
| 117093 | 1 | <60 | crowded | 422 | 29 | 93.13% | .1304 | .9915 |
| 117093 | 1 | <60 | isolated | 104 | 23 | 77.88% | .3500 | .9315 |
| 117093 | 1 | 60–<120 | crowded | 10,070 | 4,923 | 51.11% | .1047 | .9024 |
| 117093 | 1 | 60–<120 | isolated | 2,073 | 1,980 | 4.49% | .0093 | .7349 |
| 117093 | 1 | ≥120 | crowded | 668 | 611 | 8.53% | .0339 | .6000 |
| 117093 | 1 | ≥120 | isolated | 760 | 747 | 1.71% | .0070 | .2857 |
| 118575 | 0 | <60 | crowded | 28 | 0 | 100.00% | null | 1.0000 |
| 118575 | 0 | <60 | isolated | 1 | 0 | 100.00% | null | null |
| 118575 | 0 | 60–<120 | crowded | 2,562 | 1,267 | 50.55% | .1324 | .8699 |
| 118575 | 0 | 60–<120 | isolated | 1,998 | 1,621 | 18.87% | .0234 | .8902 |
| 118575 | 0 | ≥120 | crowded | 242 | 217 | 10.33% | .0299 | .8095 |
| 118575 | 0 | ≥120 | isolated | 80 | 72 | 10.00% | .0377 | .4286 |
| 118575 | 1 | <60 | crowded | 1,306 | 31 | 97.63% | .5000 | .9879 |
| 118575 | 1 | <60 | isolated | 82 | 7 | 91.46% | .4286 | .9508 |
| 118575 | 1 | 60–<120 | crowded | 12,072 | 6,056 | 49.83% | .0568 | .9417 |
| 118575 | 1 | 60–<120 | isolated | 2,602 | 2,060 | 20.83% | .0243 | .9008 |
| 118575 | 1 | ≥120 | crowded | 302 | 300 | 0.66% | .0000 | .0000 |
| 118575 | 1 | ≥120 | isolated | 323 | 318 | 1.55% | .0036 | 1.0000 |

**Generator recommendation:** use per-camera/size/crowd two-state transitions, falling back to the camera-pooled transitions where a conditional denominator is absent. For a newly visible GT identity, initialize using the stratum's empirical `1-hit/gt` (or camera `1-matched/gt` if that stratum is absent). Do not treat the highly correlated misses as independent Bernoulli trials. Tiny strata, especially the last two ≥120 bins in 118575 cam 1 (0% and 100% miss persistence with very few miss transitions), should be shrunk toward pooled camera behavior if a generator needs stable estimates; the raw profile intentionally retains counts and does not silently smooth them.

## Matched-box error and confidence

Residuals are RF minus GT for **camera-local center x/y in pixels**, and `log(RF_width/GT_width)`, `log(RF_height/GT_height)` for size. Table entries are **mean / population std / median / p95 absolute / lag-1 AR slope**. The lag-1 estimate regresses the current residual on the previous residual for consecutive *matched* GT observations of the same ID and camera; correlations are also in JSON. Cross-camera matches are never paired. The `lag1_ar` measures persistence, not a claim of stationarity.

| Clip | Cam | center x (px) | center y (px) | log width | log height | Matched confidence median / p95 |
|---|---:|---|---|---|---|---|
| 117093 | 0 | −1.780 / 4.442 / −1.608 / 9.683 / .545 | −.736 / 4.094 / −.683 / 7.979 / .592 | −.008 / .170 / .002 / .347 / .665 | −.006 / .064 / −.002 / .131 / .666 | .689 / .840 |
| 117093 | 1 | .400 / 3.939 / .392 / 8.268 / .671 | .645 / 4.748 / .604 / 9.917 / .759 | .076 / .185 / .075 / .397 / .794 | .026 / .084 / .016 / .184 / .802 | .625 / .823 |
| 118575 | 0 | −.161 / 3.503 / −.251 / 7.329 / .703 | 1.001 / 5.093 / 1.046 / 10.830 / .650 | .002 / .236 / −.007 / .431 / .820 | −.072 / .098 / −.058 / .250 / .775 | .631 / .724 |
| 118575 | 1 | 1.019 / 3.413 / 1.007 / 7.111 / .728 | 1.265 / 4.644 / 1.475 / 9.959 / .743 | .037 / .187 / .044 / .372 / .780 | −.004 / .080 / −.005 / .161 / .793 | .610 / .783 |

Matched sample counts are 5,948 / 8,313 / 3,177 / 8,772; consecutive matched pair counts are 5,743 / 7,736 / 2,958 / 8,345. For an AR(1) synthetic residual of target stationary std σ and slope φ, use innovation std `σ×sqrt(1−φ²)` if |φ|<1, then bias by the empirical mean; log-size perturbations exponentiate to preserve positive dimensions. The replay header's `declared_jitter_px` is separate metadata, **not** another term to add blindly to the measured total residual.

## Unmatched person detections, not verified false positives

| Clip | Cam | Unmatched boxes | Per frame mean / median / p95 | Median height px / p95 | Median confidence / p95 | Edge x<180 / x>3660 / interior | y<540 / 540–<1350 / ≥1350 | Persist ≥8 / total runs / max |
|---|---:|---:|---|---|---|---|---|---|
| 117093 | 0 | 3,458 | 3.842 / 4 / 6 | 77.9 / 142.9 | .480 / .775 | 416 / 104 / 2,938 | 94 / 3,364 / 0 | 67 / 297 / 354 |
| 117093 | 1 | 2,604 | 2.893 / 3 / 5 | 93.5 / 276.8 | .481 / .864 | 94 / 0 / 2,510 | 748 / 1,626 / 230 | 45 / 451 / 569 |
| 118575 | 0 | 1,527 | 1.697 / 2 / 3 | 127.5 / 131.0 | .524 / .592 | 185 / 255 / 1,087 | 439 / 188 / 900 | 13 / 237 / 900 |
| 118575 | 1 | 2,423 | 2.692 / 3 / 5 | 97.6 / 165.4 | .491 / .827 | 75 / 521 / 1,827 | 933 / 1,490 / 0 | 35 / 385 / 900 |

Candidate persistence links unmatched boxes frame-to-frame by one-to-one IoU **≥0.3**; these are association runs, not confirmed objects. There are 3,306 / 1,734 / 1,249 / 1,721 unmatched boxes with **zero** IoU to any camera-visible GT box, respectively. There are 14 / 26 / 17 / 15 with IoU >0.5 to a GT box but left unmatched after one-to-one assignment (e.g. duplicates). The remaining nonzero-overlap cases have IoU ≤0.5. **Do not call these false positives**: GT annotations may omit people, some boxes are duplicates, and annotations/detector alignment may differ. Notably 118575 has a persistent unmatched low-frame object lasting all 900 samples; an iid uniform-position FP generator would be materially wrong. The evidence JSONL files store every unmatched detector `{pair_id,box,confidence}` (no GT identity), with path resolved as `profile_dir / evidence_dir / unmatched.samples_path`; `evidence_dir` is the relative path from the CLI output JSON directory to `--evidence-root`. Use empirical boxes to retain spatial/size/confidence coupling. They remain **outside the repository** under `/root/setup/vision-p2-tracker/replays-v2/rf-noise-evidence/` and are not tracked in this document.

## Profile contract and limitations

`<clip>-rf-noise-profile.json` has `schema_version`, `clip`, `declared_jitter_px`, relative `evidence_dir`, `sampling` (including all source pair IDs, even those without unmatched boxes), `matching`, and `cameras.{"0","1"}`. Each camera has `gt`, `matched`, `strata.<size>.<crowding>.{gt,hit,miss_markov}`, camera-level `miss_markov`, `miss_bursts`, `residuals.{center_x_px,center_y_px,log_width,log_height}`, `matched_confidence`, and `unmatched`. Every `miss_markov` includes four **transition counts** (`hit_hit`, `hit_miss`, `miss_hit`, `miss_miss`) and conditional miss probabilities. Scalar residuals have `n`, `mean`, `std`, `median`, `p95`, `p95_abs`, `lag1_ar`, `lag1_correlation`, `lag1_pairs`; confidence and box-height summaries have `n`, `mean`, `std`, `median`, `p95`. `unmatched` has `count`, `mean_per_frame`, `count_per_frame`, spatial `regions`, `nearest_gt_iou`, `height_px`, `confidence`, candidate `persistence`, `samples_path`, and `sample_format`. Missing empirical conditional rates are JSON null. The raw GT annotations and RF jitter evidence are not tracked by this code.

This estimates the *observed* RF-vs-GT gap under two clips, a 0.35 detector confidence threshold, single-tile inference, GT quality, and 15 Hz sampling. Size and crowding interact strongly and correlate with identity, occlusion, and viewpoint. The calibration is not a general detector guarantee; changing camera geometry, threshold, FPS, RF model, or annotation rules requires fresh measurement. Use held-out clips for acceptance rather than fitting and scoring on the same two clips.
