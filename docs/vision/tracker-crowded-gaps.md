# RF crowded-gap person identity audit (2026-12-11)

Baseline tracker: `d3dbdcdd41c5b809baf1d1a0c84dcab6b30c4833`, test preset, split geometry, compiler image `ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler@sha256:75b5b0b55e5b93c61281abe57f4d41c0e79a87fb214a0912b741e075b3f97ee8`. Both original RF jitter replays have 900 paired samples at 15 Hz, including RF ball observations and declared jitter, and their own GT sidecars in `/root/setup/vision-p2-tracker/replays-v2/`. Audits and full per-player ledgers remain outside Git at `/root/setup/vision-p2-tracker/<clip>-crowded-baseline.{audit,identity}.json`.

## Definition

Per sampled frame, match output tracks to visible GT one-to-one by maximum cardinality then IoU, strictly >0.5. Consecutive **matched observations** of the same GT player give one transition, even when intervening samples have no output match. A transition qualifies when the player's GT box overlaps another GT player's box at IoU >0.1 at either endpoint or in between, **or** at least two consecutive intervening *sampled* frames have no matched RF person detection in every camera where the GT player is visible. RF misses are computed separately per camera with one-to-one matching of clipped GT and projected schema-v2 person boxes; output predictions are not detector observations. Missing GT visibility cannot establish an RF miss. The numerator counts qualifying changed-ID transitions once, including when both overlap and misses apply; denominator counts all qualifying matched transitions. The rate is 1,000 × numerator / denominator (`null` for zero denominator). Overlap and miss counts may sum to more than the union. Neither all raw switches nor GT coverage is redefined.

Replay-backed metrics require `sensor_timestamp_ns` in every audit trace row and verify both pair ID and timestamp against GT and RF replay; old traces without timestamps remain usable only with the legacy two-argument audit (no crowded-gap rate). Regenerate pre-change audit JSON with the updated `sst_vision_seam_audit` before using the three-argument command below. The baseline figures were measured on those same aligned replays; the timestamp field makes their alignment independently checkable by the Python audit.

The audit JSON `episodes` map uses GT IDs as keys. Each entry is a maximal consecutive **sample-index** interval with `state` (`matched`, `absent_output_match`, or `gt_not_visible`), `track_id` (only for matched), and inclusive `start_sample`, `end_sample`, `start_pair_id`, `end_pair_id`. A matched ID change splits an episode. Pair-ID strides do not count as missed sampled frames. With no replay the legacy two-argument audit returns `crowded_gap_switches_per_1000: null` and `crowded_gap_unavailable: "RF replay not supplied"`, never an invented rate.

## Fresh baseline

| Clip | Crowded-gap switches / transitions | Switches / 1,000 | All switches | Matched GT / 19,800 | GT continuity | IDF1 |
|---|---:|---:|---:|---:|---:|---:|
| 117093 | 199 / 1,766 | 112.68403171007928 | 218 | 13,070 | 0.6601010101010101 | 0.47490120687813736 |
| 118575 | 18 / 640 | 28.125 | 27 | 9,939 | 0.501969696969697 | 0.49681967726774245 |

117093 has 1,711 overlap-eligible and 242 miss-eligible transitions; 118575 has 607 and 81, respectively. The overlap/miss union has a positive denominator for both clips. Raw switches independently match `full.id_switches` and `len(events)`; the matched counts agree with the canonical test-preset evaluator.

## Candidate and decision

The baseline ledger identifies 117093 GT 5/19 at pair 390: tracks 22↔6 exchange after GT 5 has an absent-output interval at pair 388. RF observations have only one close person detection in the preceding samples, then two at pair 390; this is an ambiguous crowded reappearance, not established tracker provenance. A three-player synthetic crossing with one missed observation reproduced two changed GT identities through `Tracker::Update`/`PlayerMetrics` (12/12 matched, 2 switches). One candidate increased the existing person-association center-distance tie-break weight from `0.01` to `0.2` without changing gating or other classes; the synthetic test still reported 2 switches, so it did not resolve the motivating case. Full RF split replays under the same test preset produced:

| Candidate clip | Crowded-gap switches / transitions | Switches / 1,000 | All switches | Matched GT / 19,800 | GT continuity | IDF1 |
|---|---:|---:|---:|---:|---:|---:|
| 117093 | 199 / 1,767 | 112.62026032823995 | 218 | 13,071 | 0.6601515151515152 | 0.47490120687813736 |
| 118575 | 18 / 640 | 28.125 | 27 | 9,941 | 0.5020707070707071 | 0.4967254723780278 |

Although the 117093 normalized rate falls slightly because the denominator gains one transition (the numerator remains 199), **118575 IDF1 drops** from 0.49681967726774245 to 0.4967254723780278. Thus the candidate fails the required floor; the production tracker and synthetic candidate test were reverted. The branch ships only the audit, baseline and this measured failed attempt; neither lost output identities nor a shrinking denominator is counted as improvement. Candidate raw audits remain outside Git at `/root/setup/vision-p2-tracker/<clip>-crowded-center02.audit.json`.

## Reproduce

Run from this repository worktree, with the pinned image available and `/root/setup/vision-p2-tracker` mounted at the same absolute path. The output directory must be writable. The build does not run on the Jetson.

```bash
just _run 'cmake --preset test && cmake --build --preset test'
ROOT=/root/setup/vision-p2-tracker
REPO="$PWD"
IMAGE="ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler@$(cat compiler-image/DIGEST)"
for clip in 117093 118575; do
  replay="$ROOT/replays-v2/$clip-rf-jitter-f0-n900-r15hz-schema-v2.jsonl"
  truth="$ROOT/replays-v2/$clip-gt-f0-n900-r15hz.jsonl"
  audit="$ROOT/$clip-crowded-baseline.audit.json"
  docker run --rm --user root -v "$REPO:$REPO" -v "$ROOT:$ROOT" -w "$REPO" \
    -e QEMU_LD_PREFIX=/l4t/targetfs "$IMAGE" build/test/bin/sst_vision_seam_audit \
    "$replay" "$truth" split "$audit"
  python3 tools/vision/identity_audit.py "$audit" "$truth" "$replay" \
    > "$ROOT/$clip-crowded-baseline.identity.json"
done
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/vision -p 'test_identity_audit.py' -v
```

This is a diagnostic comparison on **two in-sample excerpts**, not held-out validation. RF-unmatched boxes are not proven false positives; the eligibility is observational, not causal attribution. No calibrated rig, hardware/Jetson, appearance cue, new detector or new dataset was tested.
