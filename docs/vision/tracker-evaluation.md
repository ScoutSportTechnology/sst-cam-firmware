# Offline tracker and director evaluation (2026-12-04)

The offline evaluation used the **SoccerTrack v2** 4096×1080 panoramic MOT clips `117093` and `118575`, licensed **CC BY 4.0** (credit, mirror, hashes, source and commands: [dataset-provenance.md](dataset-provenance.md)). For each clip the same 11 frames were sampled at indices 0, 10, …, 100, spanning **4 seconds** at 25 fps, with 22 person annotations per sample (242 ground-truth instances per clip). These are short, sparsely sampled excerpts of four-minute clips, **not** a full-match benchmark. The source is split into two overlapping synthetic 3840×2160 views in a 7500×2160 virtual panorama; this is **not calibrated hardware geometry**. Annotations are compared against tracks using a one-to-one intersection-over-union match >0.5. Continuity means matched GT person instances divided by all GT instances, not MOTA, IDF1, or accuracy. ID switches count changes in the matched tracker ID for the same GT identity at successive matched samples; gaps do not reset the identity. A low switch count alongside low continuity can therefore be misleading.

| Clip | Replay | GT matched / 242 | Continuity | ID switches | Mean normalized pose jerk | Ball observations / 11 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 242 | 100.0% | 9 | 44.41 | 0 |
| 117093 | Noisy 5% misses | 221 | 91.3% | 13 | 43.09 | 0 |
| 117093 | Noisy 15% misses | 209 | 86.4% | 48 | 69.86 | 0 |
| 117093 | Noisy 30% misses | 165 | 68.2% | 57 | 54.28 | 0 |
| 117093 | RF-DETR Small CPU | 172 | 71.1% | 2 | 7.50 | 11 |
| 118575 | Oracle | 242 | 100.0% | 18 | 30.82 | 0 |
| 118575 | Noisy 5% misses | 218 | 90.1% | 43 | 33.12 | 0 |
| 118575 | Noisy 15% misses | 195 | 80.6% | 45 | 65.50 | 0 |
| 118575 | Noisy 30% misses | 165 | 68.2% | 56 | 55.78 | 0 |
| 118575 | RF-DETR Small CPU | 109 | 45.0% | 0 | 48.79 | 8 |

Each run yielded 122 nominal 30 Hz output poses from timestamp 0 through the first eligible tick after 4 seconds (~4.033 s), using only the latest replay observation at each output tick. The final pose tick lies just beyond the 4-second sampled window to show the effect of the last observation; it is not an extra video frame. The jerk statistic is the mean norm of changes in **signed** normalized horizontal and vertical pan/zoom acceleration, divided by output time step (s⁻³, normalization 7500 panorama pixels); it is a diagnostic, not a perceptual pass/fail threshold. Initial/terminal samples and 400 ms gaps create artificial motion spikes; smaller jerk is not evidence of better framing when fewer persons are matched. Oracle has **9/18 identity switches despite 100% per-frame person coverage**, so the current association logic should not be treated as production-validated. Noise is seeded (`42`), with position jitter 5 pixels and one false person per camera per sampled frame. RF-DETR is an unmodified COCO model; its person/ball boxes are **not** GT, and overlapping camera-view detections can double-count. Its process used about 1 GiB peak RSS and ~1.15 seconds median CPU inference per selected frame (two views), **not** realtime or a Jetson performance measurement.

**Ball evidence:** the MOT subset contains only player boxes, no per-frame ball GT. Thus no ball-in-frame percentage, ball identity accuracy, or ball tracking accuracy is reported. RF produced `sports ball`-class candidates on both clips; the tracker retained a ball state on 11/11 and 8/11 sampled updates, respectively. These are *qualitative detections*, not proof that a real ball was visible or framed. The RF pose strongly favors the far-right boundary on clip `118575` by frame 100 (`center_x=6300`), suggesting that spurious ball-class candidates can control the director. No independent visual/ground-truth ball assessment has been established.

[Sample crops](/root/setup/vision-p2-tracker/crops/README.md) are 12 PNGs (frames 0, 50, 100 in both clips for oracle and RF), 1920×1080. They use actual Director poses at the first 30 Hz output tick **after** each sampled observation to crop the corresponding original panorama frame; the trace records both source-frame and pose timestamps. This pairs a source frame with a slightly later output tick for illustration, not a real frame-buffer render. The 7500×2160 virtual mapping yields a ~1.94:1 source crop stretched to 16:9, so they **do not demonstrate a calibrated seam or production render**. Source credit and transformation details travel with the files in their README. All videos, annotations, JSONL replays, metrics and PNGs remain under `/root/setup/vision-p2-tracker/`, outside Git.

To reproduce the evaluator in the pinned compiler container after `just compile` (host cannot execute the aarch64 binary directly), invoke `qemu-aarch64-static -L /l4t/targetfs build/debug/bin/sst_vision_evaluate REPLAY.jsonl GT.jsonl` with both inputs mounted read-only. The program emits JSON metrics and source-frame pose samples. The scripts and an exact replay-generation command are in [dataset-provenance.md](dataset-provenance.md). **Acceptance is limited to this offline smoke test**; calibrated geometry, full-clip continuity, unsampled ball trajectory, actual 30 Hz video output and thermal/GPU behavior require later integration/HIL work.

## Full-rate 60-second follow-up (15 Hz, 2026-12-04; historical nearest-center tracker)

The table above is **historical 2.5 Hz / 11-frame evidence**, not acceptance at detector cadence. This follow-up uses 900 paired frames per clip (`floor(n × 25/15)`, n=0..899, source indices 0..1498) and 19,800 GT player instances / 22 unique GT IDs per clip. The sources, seeded noise parameters, untiled CPU inference timings and per-camera person recall are in [dataset-provenance.md](dataset-provenance.md). The metric evaluator now uses a global maximum-cardinality, maximum-overlap one-to-one GT association at IoU >0.5 rather than truth-order greedy matching. These values therefore cannot be directly compared with the earlier sparse table. Continuity is matched GT boxes / 19,800; switches per 100 GT tracks is `100 × switches / 22`, **not** a percent or a per-frame rate. A missed GT box does not clear its last matched track ID.

| Clip | Input | Matched / 19,800 | Continuity | ID switches | Switches / 100 GT tracks | Mean normalized pose jerk | Horizontal edge ticks / 1,799 | Ball-track observations / 900 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 19,800 | 100.00% | 24 | 109.1 | 58.23 | 442 | 0 |
| 117093 | Noisy 5% misses | 18,007 | 90.94% | 3,660 | 16,636.4 | 109.14 | 404 | 0 |
| 117093 | Noisy 15% misses | 16,951 | 85.61% | 3,641 | 16,550.0 | 142.90 | 322 | 0 |
| 117093 | Noisy 30% misses | 15,301 | 77.28% | 3,576 | 16,254.5 | 166.90 | 351 | 0 |
| 117093 | RF-DETR Small CPU, untiled | 12,073 | 60.97% | 295 | 1,340.9 | 117.80 | 0 | 900 |
| 118575 | Oracle | 19,800 | 100.00% | 82 | 372.7 | 54.41 | 0 | 0 |
| 118575 | Noisy 5% misses | 17,661 | 89.20% | 2,412 | 10,963.6 | 129.22 | 0 | 0 |
| 118575 | Noisy 15% misses | 16,509 | 83.38% | 2,653 | 12,059.1 | 164.61 | 0 | 0 |
| 118575 | Noisy 30% misses | 14,654 | 74.01% | 3,064 | 13,927.3 | 194.73 | 0 | 0 |
| 118575 | RF-DETR Small CPU, untiled | 9,519 | 48.08% | 150 | 681.8 | 116.32 | 5 | 897 |

**Interpretation and limits:** The full-rate pre-fix oracle had 282 / 281 switches; prior association and seam fixes leave **24 / 82**, still above the approximately-zero oracle target. Independent reconstruction confirmed 4.9% / 5.1% actual per-player misses, 5-pixel Gaussian jitter and one false positive per camera per frame; the scorer does not switch on unmatched frames and preserves the last matched ID across gaps. A deterministic three-player/one-miss case exposed a *tracker* duplicate birth: independently jittered camera views of one seam player evade the 1-pixel edge-alignment deduper, creating two IDs before the miss. A wider geometric gate fixed that case but left 3,487 / 2,134 switches and could also **erase distinct nearby players**; independent review caught the latter risk, so the gate was reverted and the 5%-miss result remains **3,660 / 2,412**, far above <50 per clip. A trace of the temporary widened-gate run showed the old track ID still alive on every classified switch; in 3,172 / 3,487 switches for 117093 its box was no longer IoU-eligible for its previous GT. Wrong associations and unbounded velocity extrapolation amplify drift. On that *experimental* gate, disabling extrapolation still left 1,045 / 852 switches and an unvalidated 300 px/s velocity-reset threshold left 1,833 / 1,305; neither was shipped. Oracle matched coverage is 100%, but noisy identity is **not robust**. A safer identity-aware seam association and motion model need further work. RF's lower switches are not evidence of stability because continuity is only 60.97% / 48.08%.

The ball relevance gate requires a persistent *observed* confident track near moving players or a moving ball; predicted-only ball frames emit zero confidence. MOT has no ball GT: 900 / 897 RF ball-track observations do not establish ball-in-frame accuracy. **Horizontal edge ticks** count only output poses whose left or right crop boundary touches the 7,500-pixel synthetic panorama; top/bottom contact no longer counts. Jerk is normalized signed pan/zoom jerk on distinct 30 Hz ticks, not a perceptual rating. No Jetson, calibrated seam, hardware video, thermal or real-time validation was performed; CPU RF inference is much slower than 15 Hz.

The JSONL and `*-safe-final.metrics.json` files are in `/root/setup/vision-p2-tracker/replays-v2/` and are **not committed**. The `*-churn-v3.metrics.json` files retain results from the rejected wider gate; they are **not** the current table. The pre-churn `*-reviewed.metrics.json` files retain historical evidence (same identity scores, old edge metric). The matched 30-frame tiled-vs-untiled comparison is documented in the dataset provenance. Twenty new 1920×1080 pose-driven PNG crops (oracle and RF at frames 150/450/750/1050/1350 in both clips) and their source-to-pose timing/CC BY 4.0 attribution are in `/root/setup/vision-p2-tracker/crops-v2/README.md`; these are modified panoramic stills, not calibrated output. This historical branch snapshot was **NEEDS_REVIEW**. The detector branch was subsequently merged as `49e5ba3`; the ByteTrack follow-up below remains unmerged pending review.

## ByteTrack-style person-tracker follow-up (15 Hz, 2026-12-04)

The person path now uses a paper-inspired constant-velocity Kalman filter, rectangular Hungarian assignment, high-score then low-score association, tentative births and one-second lost-ID retention. Ball association and the director are unchanged. Cross-camera person detections are paired one-to-one before tracking when geometry and predicted-track support agree; ambiguous pairs are retained rather than silently deleting a nearby distinct player. This is **not** vendored upstream ByteTrack code: [Vertical-Beach/ByteTrack-cpp](https://github.com/Vertical-Beach/ByteTrack-cpp/commit/d43805d461a714f65da039981bd5f5d21cf5cf59) was considered (MIT, © 2022 Vertical Beach and © 2021 Yifu Zhang), but it requires Eigen, absent from the pinned target sysroot, and its source was last committed in 2022. The algorithm follows [ByteTrack, Zhang et al. (2022)](https://arxiv.org/abs/2110.06864) with local code and existing domain types; no third-party source or new dependency was imported.

The inputs, timestamps and GT scorer are unchanged from the preceding full-rate table; the 11-frame table and old nearest-center results remain historical. These numbers are from `/root/setup/vision-p2-tracker/replays-v2/<clip>-<variant>-bytetrack-e035803.metrics.json` using the pinned aarch64 evaluator. Continuity is GT matched / 19,800, and switches / 100 GT tracks equals `100 × switches / 22` (not a percentage).

| Clip | Input | Matched / 19,800 | Continuity | ID switches | Switches / 100 GT tracks | Mean normalized pose jerk | Horizontal edge ticks / 1,799 | Ball-track observations / 900 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 19,795 | 99.97% | 125 | 568.2 | 58.50 | 400 | 0 |
| 117093 | Noisy 5% misses | 19,459 | 98.28% | 593 | 2,695.5 | 63.74 | 403 | 0 |
| 117093 | Noisy 15% misses | 19,282 | 97.38% | 507 | 2,304.5 | 62.52 | 403 | 0 |
| 117093 | Noisy 30% misses | 18,624 | 94.06% | 622 | 2,827.3 | 67.10 | 403 | 0 |
| 117093 | RF-DETR Small CPU, untiled | 13,081 | 66.07% | 224 | 1,018.2 | 85.30 | 10 | 900 |
| 118575 | Oracle | 19,800 | 100.00% | 345 | 1,568.2 | 50.26 | 0 | 0 |
| 118575 | Noisy 5% misses | 19,453 | 98.25% | 609 | 2,768.2 | 62.30 | 0 | 0 |
| 118575 | Noisy 15% misses | 19,198 | 96.96% | 605 | 2,750.0 | 67.19 | 0 | 0 |
| 118575 | Noisy 30% misses | 18,686 | 94.37% | 617 | 2,804.5 | 72.70 | 0 | 0 |
| 118575 | RF-DETR Small CPU, untiled | 9,939 | 50.20% | 62 | 281.8 | 63.33 | 20 | 897 |

**Acceptance: NEEDS_REVIEW.** After independent review, five regressions now cover zero-overlap ID theft, ambiguous first-frame seam pairing, known-role crossings, post-inactivity one-frame false births and repeated timestamp zero. The final tracker improves 5%-miss coverage from 18,007/17,661 to 19,459/19,453 GT instances and reduces switches from 3,660/2,412 to **593/609**, but still misses **<50** in each clip. Oracle switches **worsen** from 24/82 to **125/345**; 117093 oracle continuity also falls by five GT instances, below the no-loss requirement. These review fixes increased switches relative to the provisional 694471f table (117/310 oracle and 578/605 noisy 5%) while increasing or preserving coverage. Most traced oracle switches involve two live tracker IDs both overlapping the same GT player. In one concrete sequence on 117093, pair 81 has a 2.20-pixel clipped camera-0 sliver and a 44.04-pixel full camera-1 view of the same player: width compatibility prevents fusion, the sliver births a tentative second ID, and by pair 83 it confirms. Before the five review fixes, a temporary clipped-view exception reduced the provisional oracle switches to 103/304 but lost one GT instance on 118575, so it was **not shipped**. Position/size/timestamp alone cannot distinguish all close distinct players from cross-camera duplicates in this uncalibrated synthetic panorama; no GT identities are supplied to the production fusion logic. Ball GT, calibrated camera output and Jetson validation remain unavailable. Twenty 1920×1080 pose-derived PNG crops and attribution were refreshed under `/root/setup/vision-p2-tracker/crops-v2/` for this result; they are illustrative, not calibrated output.

## Oracle seam ablation and safety ruling (2026-12-04)

[The separately committed oracle seam ablation](seam-ablation.md) ran both full-rate windows as an unsplit panorama, each camera half alone and the original split, with switch-level traces and visible-subset denominators. In the test preset, panorama oracle switches were **14/20**, versus **125/345** split. Of split switches, **110/325** were located in the synthetic 180-pixel seam band; **105/292** met a strict two-live-ID, two-camera **duplicate competition** pattern. The remaining events include reciprocal close-player swaps and unresolved causes. This is strong evidence of a split-specific duplicate-ID problem, not proof of each internal birth or association decision; the panorama baseline also fails near-zero switches. Do not compare the Debug-preset 118575 count of 348 to these test-preset results.

The first split pair already contains **29/24 output tracks for 22 GT people**, including **seven/two exactly coincident cross-camera box pairs**. The current fusion cannot use predicted identity on the first batch, so these copies can start separate tracks. However, one person viewed twice and two distinct, perfectly co-located same-role people can produce the **same boxes and timestamps**: an exact-box or repeated-proximity suppression rule cannot distinguish them, and a tested wider clipped-view gate had already lost a GT match. Therefore no proximity-only suppression of existing IDs or ambiguous newborn observations is accepted as a safe fix. Additional correspondence evidence (calibrated cross-camera geometry, appearance, or another independently validated identity cue) is needed before choosing which observation to discard. All ten original 900-pair inputs were rescored with the unchanged test-preset evaluator into `/root/setup/vision-p2-tracker/replays-v2/*-seam-ablation-final.metrics.json`; **every** frames, GT, matched, switch, jerk, edge-tick and ball count equals its `*-bytetrack-e035803.metrics.json` counterpart in the table above. No pose crop change is required because the pose traces are unchanged. Four additional test-only regressions (`915060e`) lock in abstention on exact, close and competing seam observations and preserve ball behavior; `just ci changed` passed 115/115 runnable suites after that commit. The tracker remains **NEEDS_REVIEW**; the oracle ~0, noisy 5% <50 and no-worse-continuity targets are not satisfied. No Jetson or tracker PR.

## Validated exact-split replay follow-up (2026-12-04; safe HEAD `e4bd4c7`)

The ten **new, separately named schema-v2** detector replays declare the exact synthetic split (7500×2160, camera offsets 0 and 3660, zero declared reprojection error); all 900 detector records in each corresponding v1 replay are byte-identical. The same GT sidecars, original 25 fps timestamps, 900-pair windows, test-preset evaluator and metric definitions apply; see [dataset provenance](dataset-provenance.md). This is replay-only geometry: `RigEstimateGeometry` on hardware was not changed. The `9bd3a35` geometry-gated fusion candidate was **rejected and reverted** in `e4bd4c7`: it lost one oracle GT match on 118575 (19,800→19,799), raised 117093 oracle switches 125→151 and both noisy-5% switches 593→625 and 609→635 (though 118575 oracle switches fell 345→331); independent review found it falsely merged distinct clipped people. Neither that candidate's four-input smoke scores nor the v1 historical metrics above are the following v2 scores. Production person association and ball/director behavior match the prior `e035803` tracker; **no Task 2 fusion was delivered**. Full ten-input results are from `/root/setup/vision-p2-tracker/replays-v2/*-exact-split-e4bd4c7.metrics.json`:

| Clip | Input | Matched / 19,800 | Continuity | ID switches | Switches / 100 GT tracks | Mean normalized pose jerk | Horizontal edge ticks / 1,799 | Ball-track observations / 900 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 19,795 | 99.97% | 125 | 568.2 | 58.50 | 400 | 0 |
| 117093 | Noisy 5% misses | 19,459 | 98.28% | 593 | 2,695.5 | 63.74 | 403 | 0 |
| 117093 | Noisy 15% misses | 19,282 | 97.38% | 507 | 2,304.5 | 62.52 | 403 | 0 |
| 117093 | Noisy 30% misses | 18,624 | 94.06% | 622 | 2,827.3 | 67.10 | 403 | 0 |
| 117093 | RF-DETR Small CPU, untiled | 13,081 | 66.07% | 224 | 1,018.2 | 85.30 | 10 | 900 |
| 118575 | Oracle | 19,800 | 100.00% | 345 | 1,568.2 | 50.26 | 0 | 0 |
| 118575 | Noisy 5% misses | 19,453 | 98.25% | 609 | 2,768.2 | 62.30 | 0 | 0 |
| 118575 | Noisy 15% misses | 19,198 | 96.96% | 605 | 2,750.0 | 67.19 | 0 | 0 |
| 118575 | Noisy 30% misses | 18,686 | 94.37% | 617 | 2,804.5 | 72.70 | 0 | 0 |
| 118575 | RF-DETR Small CPU, untiled | 9,939 | 50.20% | 62 | 281.8 | 63.33 | 20 | 897 |

All ten schema-v2 metric objects, including **every pose sample**, exactly equal their separately preserved `*-bytetrack-e035803.metrics.json` v1 results (not merely rounded table values). For the four oracle/RF crop traces, all 900 pose samples per trace are equal, including frame 150/450/750/1050/1350 source/pose timestamps and crop coordinates: existing `crops-v2/` PNGs and attribution remain valid and were **not** regenerated. Each run has 900 frames, 19,800 GT instances, 22 GT tracks and 1,799 output ticks. No score improvement is attributable to the explicit geometry metadata without shipped fusion.

**Residual single-view diagnosis (read-only):** In the existing unsplit-panorama oracle ablation, 117093 had 14 switches (10 reciprocal swaps across five sampled pairs of distinct overlapping GT people; four unknown/mixed switches for GT 22 at pairs 643/645/648/650), while 118575 had 20 (all 20 reciprocal swaps across ten sampled pairs). For example, at 118575 pair 38, GT IDs 13/14 have closely overlapping source boxes `(2539,152,19,27)` and `(2536,148,16,30)` and exchange tracker IDs 13/14; at 117093 pair 425, GT IDs 8/19 overlap and exchange IDs 8/19. These events happen **without** a synthetic split, so seam-only suppression cannot resolve them. The event auditor observes GT matches and output boxes, not internal assignment decisions; it cannot prove a particular Kalman prediction or Hungarian edge caused each swap. No speculative association change was made. The exact-split results remain **NEEDS_REVIEW**: ~zero oracle and <50 noisy-5%-switch targets are unmet, and no-worse continuity against the older nearest-center oracle baseline fails for 117093. This test does not establish real-rig calibration, ball correctness or 15 Hz device throughput; no Jetson test or tracker PR was performed.

## Edge-aware split fusion (2026-12-05; `43788f8`)

**Rule (Raul, 2026-12-04):** with declared split geometry, both camera views are projected into the panorama and a cross-camera person pair is a duplicate candidate only when the boxes agree within the declared reprojection error plus 1 px rounding plus 3× the replay's declared per-axis jitter (`params.jitter_px`, validated 0..50 px). Edges touching a camera frame edge are clipped: only unclipped edges are compared, and a clipped edge only bounds the other view's edge from one side; at least one horizontal and one vertical edge must be seen by both. Candidates are paired one-to-one (Hungarian); a pair merges only when every other candidate for either view is at least 4 px worse, else all views are kept. Same-camera observations, different known roles and balls are never merged. The kept view is the less clipped, then larger, then more confident one. This replaces the "exact coincidence keeps both" rule for `ReplaySplitGeometry` only; hardware `RigEstimateGeometry` declares no reprojection error and keeps the previous `FusePersons` path unchanged. Detector and director are unchanged.

Same ten schema-v2 inputs, GT and test-preset evaluator as the table above (`/root/setup/vision-p2-tracker/replays-v2/*-edge-43788f8.metrics.json`; `67fa188` gave identical values):

| Clip | Input | Matched / 19,800 | ID switches (before → now) | Mean normalized pose jerk | Horizontal edge ticks / 1,799 | Ball-track observations / 900 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 19,795 | 125 → **14** | 55.47 | 410 | 0 |
| 117093 | Noisy 5% misses | 19,455 | 593 → **408** | 70.17 | 403 | 0 |
| 117093 | Noisy 15% misses | 19,285 | 507 → 361 | 67.37 | 427 | 0 |
| 117093 | Noisy 30% misses | 18,619 | 622 → 471 | 75.01 | 414 | 0 |
| 117093 | RF-DETR Small CPU, untiled | 13,085 | 224 → **289** | 88.04 | 3 | 900 |
| 118575 | Oracle | 19,800 | 345 → **20** | 47.85 | 0 | 0 |
| 118575 | Noisy 5% misses | 19,427 | 609 → **231** | 69.92 | 0 | 0 |
| 118575 | Noisy 15% misses | 19,168 | 605 → 274 | 73.32 | 0 | 0 |
| 118575 | Noisy 30% misses | 18,613 | 617 → 297 | 76.04 | 0 | 0 |
| 118575 | RF-DETR Small CPU, untiled | 10,054 | 62 → **142** | 66.39 | 19 | 897 |

**Against the targets (NEEDS_REVIEW):**

- **Oracle ~0:** split oracle now equals the unsplit-panorama oracle baseline exactly, 14/20 switches and 19,795/19,800 matched. The seam no longer adds switches; the remaining 14/20 are the single-view close-player swaps diagnosed above, which fusion cannot fix.
- **Noisy 5% <50:** not met (408/231). A diagnostic noisy *unsplit* panorama control (same seed-42 noise model, 5% misses, 5 px jitter, two false positives per frame, no split; `*-noisy-miss0.05-panorama-control.audit.json`) scores 351/210 switches and 19,484/19,430 matched. So most remaining noisy switches come from the tracker's association under noise, not the seam; the split still adds ~57/21 switches and loses 29/3 matches versus that control. Noisy 5% matched also falls slightly versus the old split (19,459→19,455, 19,453→19,427).
- **No GT match lost vs the panorama baseline:** holds for oracle; does not hold for noisy 5% (see above).
- **RF regressed** (224/62 → 289/142 switches, matched slightly up). RF replays declare no jitter, so the tolerance is ~1 px and real detector duplicates rarely qualify; partial fusion changes which duplicates survive. Declaring a measured detector jitter is a decision for Raul.

**Known limits:** two close players both seen by both cameras (2×2) abstain within the 4 px margin, so both pairs stay duplicated (safe failure). In a frame where camera 0 misses a seam player, a camera-0-only neighbour whose unclipped edges fall within tolerance of that player's camera-1 sliver could absorb the sliver; this needs nonzero declared jitter and is not guarded. Regressions: `VisionSplitFusion.*` (exact duplicate, clipped duplicate, clipped distinct sliver, exact clipped sliver, jitter inside/outside tolerance, three-view a8556b0 case with and without margin, same-camera, roles and balls) and `VisionTracker.SplitPlayerCrossingSeamBothWaysKeepsOneId` / `SplitCloseSameCameraPlayersStaySeparate`. `just ci changed` passed 116/116 runnable suites (7 m 03 s). Pose crops in `crops-v2/` were not regenerated and no longer match these pose traces. No Jetson, no PR.

## Measured RF jitter and sliver guard (2026-12-05; `9bd282c`)

**RF jitter method** (`tools/vision/rf_jitter.py`, unit-tested in `test_rf_jitter.py`): for every replay pair and GT person, project the GT box into each camera's clipped expected view. A **GT-confirmed duplicate** is a person matched (IoU >0.5) by exactly one person detection on *each* camera. Its residual is the same clip-aware edge disagreement that `FuseSplitViews` computes. The declared 1σ jitter is chosen so the fusion tolerance (declared error + 1 px + 3σ) covers the p95 residual: `jitter = ceil10((p95 − 1) / 3)`. 117093: n=546, p50 8.07, p95 28.74 px → **9.3 px**; 118575: n=615, p50 9.45, p95 25.33 px → **8.2 px**. Both are inside the 0..50 px cap. The value and a method summary are written to `params.jitter_px` / `params.jitter_method` of new, separately named `<clip>-rf-jitter-f0-n900-r15hz-schema-v2.jsonl` files; detector rows are byte-identical and the original RF replays are kept. GT is used only to *measure* the declared noise offline, never by the tracker.

**Sliver guard:** `VisionSplitFusion.CameraZeroOnlyNeighbourDoesNotAbsorbMissedPlayersSliver` (5 px declared jitter; camera 0 misses player A, camera 1 sees only A's 10 px left-clipped sliver next to camera-0-only player C) was RED: the two views fused into one. Fix: a view clipped on an axis whose visible extent is not wider than the jitter allowance (3σ) is excluded from fusion and kept. An earlier variant compared against the full tolerance (including the 1 px rounding term); it blocked real sub-pixel oracle slivers and raised 118575 oracle switches 20→21, so it was not kept. With zero declared jitter the guard is inactive.

Test-preset, ten inputs (`replays-v2/*-edge-9bd282c.metrics.json`); "before" is the `0751f25` baseline:

| Clip | Input | Matched / 19,800 (before → now) | ID switches (before → now) | Jerk | Edge ticks | Ball obs |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 117093 | Oracle | 19,795 → 19,795 | 125 → **14** | 55.47 | 410 | 0 |
| 117093 | Noisy 5% | 19,459 → 19,451 | 593 → **410** | 68.42 | 403 | 0 |
| 117093 | Noisy 15% | 19,282 → 19,280 | 507 → 368 | 70.73 | 404 | 0 |
| 117093 | Noisy 30% | 18,624 → 18,619 | 622 → 476 | 74.94 | 403 | 0 |
| 117093 | RF, measured jitter 9.3 px | 13,081 → 13,070 | 224 → **218** | 83.06 | 10 | 900 |
| 118575 | Oracle | 19,800 → 19,800 | 345 → **20** | 47.85 | 0 | 0 |
| 118575 | Noisy 5% | 19,453 → 19,450 | 609 → **259** | 74.82 | 0 | 0 |
| 118575 | Noisy 15% | 19,198 → 19,171 | 605 → 287 | 69.62 | 0 | 0 |
| 118575 | Noisy 30% | 18,686 → 18,577 | 617 → 308 | 75.88 | 0 | 0 |
| 118575 | RF, measured jitter 8.2 px | 9,939 → 9,939 | 62 → **27** | 57.09 | 23 | 897 |

The unstamped RF replays (no declared jitter, ~1 px tolerance) still score 289/142 at `9bd282c` and are kept only for comparison. **Status NEEDS_REVIEW:** oracle equals the unsplit-panorama baseline (14/20, no GT loss); noisy 5% (410/259) misses <50, and the noisy unsplit control (351/210) puts most of the remainder in tracker association under noise, a separate job. Small matched losses remain on noisy inputs and 117093 RF (−11). Relative to `43788f8`, the guard costs 118575 noisy 5% 231→259 switches while restoring 23 matched GT. `RigEstimateGeometry` still uses the old `FusePersons` path; `crops-v2/` is stale. `just ci changed` 116/116 (7 m 06 s); Python tool tests 28 run, 2 optional skips.
