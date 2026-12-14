# Crowded-gap bridging experiments (2026-12-14)

No tracker change is retained. The #116 RF crowded-gap target requires <112.68 switches/1,000 on 117093 and <=28.125 on 118575, with RF coverage, continuity and IDF1 no lower than the baseline on either clip. Neither tested implementation qualifies. A birth-suppression proposal is unidentifiable from the permitted geometric inputs and was rejected on a contradictory safety fixture before a production implementation or replay score.

All measured rows used 900 paired samples, split schema-v2 geometry, the test preset and the original oracle, noisy-miss0.05 and measured-jitter RF replays and GT sidecars in `/root/setup/vision-p2-tracker/replays-v2/`. Baseline source: `e27ce4f00458553505b626055ab6d7a84f5929ed` (only the plan differs from #116's tracker); pinned compiler digest: `sha256:75b5b0b55e5b93c61281abe57f4d41c0e79a87fb214a0912b741e075b3f97ee8`. Each row independently reconciled `len(events)`, audit `full.id_switches`, Python identity switches and the canonical evaluator's matched/switch counts. Crowded-gap eligibility is evaluated **only for RF**, with replay-backed pair/timestamp validation, not inferred from oracle/noisy inputs. Continuity is matched/19,800; IDF1 is global one-to-one identity assignment.

| Candidate | Clip | Input | Matched / 19,800 | Continuity | All switches | IDF1 | RF crowded switches / transitions | RF switches / 1,000 |
|---|---|---|---:|---:|---:|---:|---:|---:|
| Baseline | 117093 | Oracle | 19,795 | 0.9997474747474747 | 14 | 0.9512626262626263 | — | — |
| Baseline | 117093 | Noisy 5% | 19,451 | 0.9823737373737373 | 410 | 0.6274138017065016 | — | — |
| Baseline | 117093 | RF | 13,070 | 0.6601010101010101 | 218 | 0.47490120687813736 | 199 / 1,766 | 112.68403171007928 |
| Baseline | 118575 | Oracle | 19,800 | 1.0 | 20 | 0.9193939393939394 | — | — |
| Baseline | 118575 | Noisy 5% | 19,450 | 0.9823232323232324 | 259 | 0.6814030769230769 | — | — |
| Baseline | 118575 | RF | 9,939 | 0.501969696969697 | 27 | 0.49681967726774245 | 18 / 640 | 28.125 |
| A: pre-birth lost recovery, 220 px | 117093 | Oracle | 19,795 | 0.9997474747474747 | 14 | 0.9512626262626263 | — | — |
| A | 117093 | Noisy 5% | 19,451 | 0.9823737373737373 | 410 | 0.6271321695760599 | — | — |
| A | 117093 | RF | 13,070 | 0.6601010101010101 | 218 | 0.47490120687813736 | 199 / 1,766 | 112.68403171007928 |
| A | 118575 | Oracle | 19,800 | 1.0 | 20 | 0.9193939393939394 | — | — |
| A | 118575 | Noisy 5% | 19,445 | 0.9820707070707071 | 270 | 0.6926824467299838 | — | — |
| A | 118575 | RF | 9,939 | 0.501969696969697 | 27 | 0.49681967726774245 | 18 / 640 | 28.125 |
| B: missed-interval velocity damping, exp(-seconds) | 117093 | Oracle | 19,795 | 0.9997474747474747 | 14 | 0.9512626262626263 | — | — |
| B | 117093 | Noisy 5% | 19,459 | 0.9827777777777778 | 412 | 0.6431887385813407 | — | — |
| B | 117093 | RF | 13,004 | 0.6567676767676768 | 202 | 0.45839025043524845 | 183 / 1,770 | 103.38983050847457 |
| B | 118575 | Oracle | 19,800 | 1.0 | 20 | 0.9193939393939394 | — | — |
| B | 118575 | Noisy 5% | 19,454 | 0.9825252525252526 | 276 | 0.6277016892473383 | — | — |
| B | 118575 | RF | 9,964 | 0.5032323232323233 | 30 | 0.4792029887920299 | 20 / 642 | 31.152647975077883 |

A used an additional one-to-one pre-birth high-confidence association of unmatched detections with unmatched, confirmed IDs lost for >500 ms and <=1 s. Ordinary association stayed at 140 px; the experimental lost gate was 220 px. A synthetic >500 ms return outside the normal gate was RED, then GREEN with the candidate; adjacent-player, one-detection/two-lost, expiry and seam-crossing cases passed. Yet both RF rows stayed exactly unchanged and noisy-5 117093 IDF1 and 118575 matched count regressed; A was restored.

B damped the filter's velocity and covariance only after a missed prediction by `exp(-elapsed seconds)`, leaving observed updates and the 500 ms output/1 s retention limits intact. A two-miss displacement/velocity test was RED then GREEN, and existing tracker tests including seam crossing passed. Although 117093's RF numerator fell 199→183, the matched count fell 13,070→13,004 and IDF1 0.47490120687813736→0.45839025043524845; 118575's RF numerator rose 18→20 and IDF1 fell. B was restored.

**C — pretrial feasibility rejection (not implemented or scored).** Per the human scope decision, “Keep feasibility rejection (Recommended),” C remains outside the replay-scored candidates A/B. A duplicate fixture placed a confirmed lost player at x=1,005, then detections at x=1,010 and 1,020 after 733 ms. The current tracker matches one to the lost ID and births a second ID that confirms next frame. A safety test with a real, distinct second same-role player at those **identical coordinates, confidence, camera, timestamps and roles** requires keeping both IDs, and passes at baseline. No permitted input distinguishes these cases: suppressing the second birth passes the duplicate fixture only by failing the real-player fixture. A proximity-only C would destroy matched GT coverage; it was not implemented or rescored. Expiry remains covered by the existing `RecoversLostPersonBeforeOneSecondButExpiresAfter` test.

Reproduction: from this worktree, build with `just _run 'cmake --preset test && cmake --build --preset test'`; for each clip/variant run `build/test/bin/sst_vision_seam_audit REPLAY GT split AUDIT` and `build/test/bin/sst_vision_evaluate REPLAY GT` inside the pinned image with the repository and `/root/setup/vision-p2-tracker` mounted at their absolute paths and `QEMU_LD_PREFIX=/l4t/targetfs`. Then run `python3 tools/vision/identity_audit.py AUDIT GT REPLAY` for RF, or without REPLAY for oracle/noisy. The temporary six-row runner and full audit artifacts are outside Git at `/root/setup/vision-p2-tracker/gap-rescore.py`, `gap-*-summary.json` and `*-gap-*.audit.json`. No raw replay, logs, media, new dataset or hardware run is part of this branch. These two excerpts are in-sample diagnostics, not generalization or hardware proof.
