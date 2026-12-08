# RF-DETR Small recall sweep (2026-12-07)

**Decision: keep the current single 512² input in production.** The best *offline identity/recall balance* to investigate is **untiled 640² at confidence 0.35**: both clips gain detector recall, tracker matches and IDF1 with modestly more switches. It requires a different TensorRT engine shape, adapter changes and an authorized Jetson check; it is **not deployable now**. A recall-first but impractical comparison is **three 512² horizontal tiles at 0.35**: it raises detector coverage and GT-matched tracker output on both clips, but 117093 IDF1 falls and estimated detector time alone exceeds the 15 Hz budget. No tracker, director, deduper, geometry, or TensorRT engine changed; no PR was opened.

## Method and limitations

Each clip (SoccerTrack v2 117093 and 118575) uses the same first **900 paired samples at 15 Hz over 60 s**, 25 fps source-frame IDs from `replays.rational_frames(0, 60, 15)`, the original RF-DETR Small COCO checkpoint, and 3840×2160 virtual camera views derived from the 4096×1080 video. `tools/vision/replays.py --match <clip> --mode rf --rate 15 --seconds 60 --tiles <1|2|3> --threshold 0.20 --resolution 512 --output-dir /root/setup/vision-p2-tracker/detector-recall` runs once per clip/tile count on CPU; the same command with `--tiles 1 --resolution 640` or `768` yields the additional untiled CPU runs. Tiles are overlapping horizontal camera slices (two: `[0,2176], [1664,3840]`; three: `[0,1536], [1152,2688], [2304,3840]`) with existing IoU≥0.7 same-camera/class overlap removal. `filter_rf_threshold` derives 0.25 and 0.35 by discarding predictions below each cutoff from the 0.20 run, retaining balls and timestamps. This is a post-inference threshold sweep, **not** three independent prediction runs. All ten raw CPU runs have exactly 901 JSONL lines (header + 900 pairs). Thresholding happens *after* tile deduplication at 0.20; higher-threshold standalone tiled inference could choose a different overlap winner, so rerun those variants directly before claiming exact higher-threshold tiled equivalence.

`tools/vision/rf_noise.py` assigns RF person boxes one-to-one to each camera's visible clipped GT at IoU>0.5 (maximum cardinality then IoU). Its unmatched boxes are **not proven false positives**: GT may omit people and tiling may leave duplicates. Miss-burst p95 counts consecutive missing sampled frames per GT identity. Each variant's `rf_jitter.py` recomputes a GT-confirmed cross-camera fusion allowance; the header carries that **measured** `jitter_px`, not an invented constant. Then the unchanged test-preset `sst_vision_seam_audit` scores `split` tracking against 19,800 GT instances per clip; `identity_audit.py` independently computes IDF1. The tracker receives detections only, never GT identities. Continuity is matched GT instances / 19,800. Switch counts must be interpreted together with matched coverage and IDF1. All clips are **in-sample**, only two clips, no confidence intervals, and the CPU RF preprocessing is not a bit-exact Jetson TensorRT/NV12 replica. Raw replays, profiles, unmatched samples, stamped jitter and audits remain under `/root/setup/vision-p2-tracker/detector-recall/`, not Git. The local `score.py` there regenerates the scores from complete replays, using the pinned compiler image for the AArch64 audit. Original 0.35 untiled RF results exactly reproduce the prior [calibration](rf-noise-results.md) on both clips.

## 512² sweep

`Recall` is cam0/cam1 matched/visible GT (percent); `Unmatched` and `burst p95` are cam0/cam1. `Tracker matched` is out of 19,800 GT; `continuity` is the matched percentage. `Jitter` is the per-variant measured fusion allowance, in pixels. Rounding is display-only.

| Clip | Input | Tiles | Cutoff | Recall cam0 / cam1 | Unmatched cam0 / cam1 | Burst p95 cam0 / cam1 (samples) | Jitter | Tracker matched | Switches | IDF1 | Continuity |
|---|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 117093 | 512 | 1 | .20 | 94.6% / 73.4% | 8,034 / 12,223 | 7.0 / 17.0 | 9.5 | 14,896 | 502 | .437 | 75.2% |
| 117093 | 512 | 1 | .25 | 93.3% / 67.6% | 5,477 / 7,731 | 6.0 / 26.0 | 9.4 | 14,371 | 466 | .432 | 72.6% |
| **117093** | **512** | **1** | **.35 baseline** | **89.7% / 59.0%** | **3,458 / 2,604** | **7.2 / 44.0** | **9.3** | **13,070** | **218** | **.475** | **66.0%** |
| 117093 | 512 | 2 | .20 | 97.7% / 90.9% | 19,801 / 11,307 | 4.0 / 8.9 | 9.1 | 18,028 | 780 | .441 | 91.1% |
| 117093 | 512 | 2 | .25 | 97.2% / 88.3% | 10,324 / 6,883 | 5.5 / 10.8 | 8.7 | 17,783 | 772 | .469 | 89.8% |
| 117093 | 512 | 2 | .35 | 95.7% / 81.1% | 5,250 / 3,885 | 6.0 / 16.6 | 8.7 | 17,075 | 570 | .478 | 86.2% |
| 117093 | 512 | 3 | .20 | 98.4% / 90.1% | 27,389 / 20,098 | 4.0 / 13.0 | 7.6 | 18,275 | 414 | .435 | 92.3% |
| 117093 | 512 | 3 | .25 | 98.2% / 88.7% | 18,564 / 11,684 | 4.0 / 13.8 | 7.4 | 18,189 | 296 | .413 | 91.9% |
| 117093 | 512 | 3 | .35 | 97.6% / 84.7% | 9,120 / 4,479 | 4.0 / 19.0 | 7.5 | 17,751 | 229 | .437 | 89.7% |
| 118575 | 512 | 1 | .20 | 74.3% / 63.9% | 5,377 / 11,272 | 14.0 / 33.0 | 8.0 | 10,951 | 87 | .450 | 55.3% |
| 118575 | 512 | 1 | .25 | 71.7% / 59.5% | 4,038 / 6,235 | 18.0 / 49.8 | 8.5 | 10,816 | 46 | .471 | 54.6% |
| **118575** | **512** | **1** | **.35 baseline** | **64.7% / 52.6%** | **1,527 / 2,423** | **28.8 / 83.0** | **8.2** | **9,939** | **27** | **.497** | **50.2%** |
| 118575 | 512 | 2 | .20 | 84.5% / 78.5% | 6,970 / 9,322 | 10.8 / 16.0 | 4.6 | 14,308 | 200 | .422 | 72.3% |
| 118575 | 512 | 2 | .25 | 83.4% / 74.6% | 3,742 / 6,768 | 11.0 / 24.0 | 4.5 | 14,281 | 216 | .427 | 72.1% |
| 118575 | 512 | 2 | .35 | 80.4% / 68.0% | 1,751 / 4,176 | 15.0 / 37.2 | 4.2 | 13,502 | 132 | .417 | 68.2% |
| 118575 | 512 | 3 | .20 | 88.9% / 84.4% | 10,039 / 10,937 | 9.0 / 12.0 | 4.1 | 16,201 | 224 | .485 | 81.8% |
| 118575 | 512 | 3 | .25 | 88.2% / 81.7% | 6,254 / 6,801 | 9.0 / 15.2 | 4.0 | 15,853 | 184 | .497 | 80.1% |
| 118575 | 512 | 3 | .35 | 86.4% / 75.3% | 2,452 / 4,296 | 11.5 / 31.0 | 3.8 | 15,188 | 141 | .507 | 76.7% |

## Optional untiled larger inputs (same checkpoint, CPU only)

The 640² and 768² rows use the same 900 frames, IoU matching, measured jitter and split tracker audit; `Unmatched` and `burst p95` are again cam0/cam1. These inputs **cannot** run in the existing 512² TensorRT adapter/engine and were not benchmarked on Jetson.

| Clip | Input | Cutoff | Recall cam0 / cam1 | Unmatched cam0 / cam1 | Burst p95 cam0 / cam1 (samples) | Jitter | Tracker matched | Switches | IDF1 | Continuity |
|---|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 117093 | 640 | .20 | 96.1% / 79.4% | 16,416 / 8,700 | 6.0 / 15.7 | 9.8 | 16,573 | 536 | .453 | 83.7% |
| 117093 | 640 | .25 | 94.8% / 76.3% | 9,147 / 5,040 | 7.0 / 20.4 | 9.6 | 16,015 | 465 | .468 | 80.9% |
| **117093** | **640** | **.35** | **91.1% / 68.5%** | **3,760 / 2,521** | **9.0 / 30.4** | **9.5** | **14,749** | **243** | **.493** | **74.5%** |
| 117093 | 768 | .20 | 96.3% / 83.7% | 18,007 / 8,560 | 4.0 / 15.0 | 10.5 | 16,774 | 549 | .423 | 84.7% |
| 117093 | 768 | .25 | 95.2% / 79.9% | 10,739 / 5,626 | 5.0 / 20.0 | 10.5 | 16,281 | 378 | .442 | 82.2% |
| 117093 | 768 | .35 | 92.3% / 71.9% | 4,531 / 2,553 | 6.0 / 28.0 | 10.3 | 15,538 | 267 | .476 | 78.5% |
| 118575 | 640 | .20 | 82.3% / 73.7% | 6,324 / 9,129 | 8.0 / 20.9 | 6.2 | 13,310 | 145 | .523 | 67.2% |
| 118575 | 640 | .25 | 79.6% / 68.7% | 3,234 / 5,518 | 9.4 / 37.0 | 6.1 | 12,864 | 82 | .541 | 65.0% |
| **118575** | **640** | **.35** | **73.7% / 59.8%** | **951 / 3,010** | **18.0 / 55.0** | **6.0** | **11,503** | **48** | **.526** | **58.1%** |
| 118575 | 768 | .20 | 85.8% / 78.7% | 7,107 / 8,279 | 7.5 / 18.0 | 5.1 | 14,391 | 124 | .557 | 72.7% |
| 118575 | 768 | .25 | 84.1% / 73.2% | 5,162 / 6,282 | 11.0 / 33.0 | 4.8 | 13,366 | 80 | .518 | 67.5% |
| 118575 | 768 | .35 | 79.2% / 64.3% | 2,206 / 4,161 | 14.5 / 56.0 | 4.0 | 12,573 | 75 | .471 | 63.5% |

**640²/.35 vs today:** cam0/cam1 recall improves by **+1.4/+9.5 pp** on 117093 and **+9.0/+7.3 pp** on 118575; tracker matches **+1,679/+1,564**, continuity **+8.5/+7.9 pp**, switches **+25/+21**, IDF1 **+.018/+.030**. This is the only tested setting that lifts recall, matches and IDF1 on both clips while keeping switches relatively close to baseline. 640²/.25 improves 118575 IDF1 further to .541 but loses 117093 IDF1 (.468 vs .475); 768²/.20 improves 118575 IDF1 to .557 but degrades 117093 to .423. There is no cross-clip identity winner at those cutoffs. The extra CPU inference and incompatible engine still preclude a rollout recommendation.

**Comparison to today.** Three tiles/.35 increases cam0/cam1 recall by **+7.9/+25.7 percentage points** on 117093 and **+21.7/+22.7 pp** on 118575. GT-matched tracker instances increase **+4,681/+5,249**, continuity **+23.6/+26.5 pp**. Switches change **218→229 / 27→141**; IDF1 changes **.475→.437 / .497→.507**. The extra 118575 switches partly reflect much more match opportunity, but the 117093 IDF1 regression is real, and 117093 unmatched boxes grow 6,062→13,599. Two tiles/.35 is less expensive but switches rise **218→570 / 27→132**, and IDF1 changes **.475→.478 / .497→.417**. At one tile, lowering cutoff to .20 increases recall but worsens IDF1 **on both clips** and produces many more unmatched boxes. These are detector/tracker tradeoffs, not a verified net identity gain for 512² variants.

## Jetson cost (estimates, **not measured** for tiled or resized inputs)

The *existing* engine/adapter requires one FP16 TensorRT engine with **FP32 I/O fixed at `[2,3,512,512]`**, one image per camera per invocation; the known session-5 detector-stage measurement is **23.6223 ms pair p50**, **26.9046 ms p99**, **14.8813 observed results/s** for 600 s with capture and the rest of the pipeline ([detector status](detector-status.md)). One 512² tile fits one batch-2 call/pair; two/three horizontal tiles would require **2/3 calls/pair** with the same engine and additional crop/preprocess/dedupe work. Assuming sequential calls scale perfectly and omitting that extra work gives a deliberately **optimistic inference-only** p50 of **23.6/47.2/70.9 ms** and compute-only ceilings of **42.3/21.2/14.1 pairs/s** for 1/2/3 tiles. Multiplying the historical p99 yields **26.9/53.8/80.7 ms**, *not* a statistically valid new p99. At 15 Hz the assumed detector compute takes **35/71/106%** of each pair interval; three tiles cannot make 15 Hz on this linear timing model, even before preprocessing. Two tiles have ~19.4 ms of the 66.7 ms interval left for all overhead and concurrent workloads; feasibility is **unknown**, not a promise of 15 Hz. The current production adapter does not support tiled scheduling, so **even two tiles need implementation and a new authorized Jetson validation**; this job makes neither change. Confidence-only postfiltering does not multiply inference calls, but the production decode currently accepts person logits≥0 (sigmoid≥.5); the offline 0.20/.25/.35 Python prediction cutoff is **not the production threshold** and cannot be deployed by simply changing a config. Cross-check CPU and TensorRT output preprocessing/decode before setting any production cutoff.

The installed Python checkpoint loads at 640 and 768 on CPU, but the fixed TensorRT engine and adapter explicitly reject those shapes. A larger-input result would require a separate compatible engine export/build and adapter/shape changes, plus fresh latency and integration checks; **no engine was rebuilt or run here**. Naively scaling the 512² 23.62 ms time by input area would give ~36.9 ms at 640 and ~53.2 ms at 768 for one batch pair (compute-only ~27.1/18.8 Hz), but RF-DETR transformer cost, I/O and preprocessing need not scale with pixels; treat these as **illustrative area proxies, not measurements or a deployable performance prediction**. A future Jetson check needs explicit authorization, an engine built for the chosen shape(s), identical crop/resize/color/threshold semantics to the replay, correct per-camera coordinate remapping and cross-tile dedupe, then a 600 s two-camera 15 Hz stress run recording pair/result rates, p50/p99 latency, skipped/dropped pairs, memory/thermal and replay-equivalent quality. Verify production behavior stays within the approved detector-stage gate before considering rollout.
