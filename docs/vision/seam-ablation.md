# Oracle seam ablation (2026-12-04)

**Diagnostic only; tracker unchanged.** Two 900-pair, nominal 15 Hz oracle replays (SoccerTrack v2 `117093`, `118575`) were run against the tracker at branch `feat/vision-p2-tracker`, baseline `9ef4d5f`. Sample index `n=0..899` uses original 25 fps source frame `floor(n × 25/15)` (0..1498), with original timestamps rather than uniformly spaced timestamps. Each clip has 19,800 GT person instances from 22 GT identities. Dataset provenance, CC BY 4.0 credit and transformation terms: [dataset-provenance.md](dataset-provenance.md). Raw replays, audit traces, metrics and logs remain outside Git under `/root/setup/vision-p2-tracker/replays-v2/`.

## Controlled inputs and scoring

- **Panorama:** one 7500×2160 virtual view, camera 0 only. Build its oracle boxes directly from the *unclipped* GT panorama boxes scaled x by 7500/4096 and y by 2. No split, camera overlap, or cross-camera fusion is possible; detector inputs still contain no GT IDs. The standalone diagnostic geometry accepts this single camera's 7500-pixel width. This is a synthetic geometry control, not a production camera mode.
- **Left only / right only:** retain the *original* oracle camera-0 / camera-1 clipped boxes and original rig mapping (offsets 0/3660). The tracker receives no detections from the other camera. Both variants always score the **full** 19,800 GT instances; a second visible-subset score selects GT whose projected *box has positive horizontal intersection* with `[0,3840]` (left) or `[3660,7500]` (right). Partial/sliver boxes count in the visibility denominator even when IoU matching to a clipped output is impossible. Thus a half's low full-GT continuity is expected and **few switches cannot be read as robust identity**. Its visible-subset score uses its own last matched ID history and full projected GT boxes, not clipped GT boxes.
- **Split:** preserve the existing two-camera oracle replay and production rig geometry (0/3660) with normal tracker fusion. No tracker edits, threshold tuning, or GT identity input to the tracker.

The diagnostic feeds the same `Tracker::Update` and calls the existing `PlayerMetrics::Observe` for **both** full and visible GT. The event auditor independently mirrors the existing scorer's rectangular maximum-cardinality, maximum-IoU assignment (strict IoU >0.5), checks that the number of event rows equals `PlayerMetrics::id_switches()`, and retains the previous *matched* ID across unmatched gaps. A switch is a GT identity's matched tracker ID changing; switches are not counted when GT is unmatched. The table's event counts sum exactly to its switch counts. Visible-subset switches need not equal full-GT switches in general; here they happen to equal them because all matched GT persons in half-view runs are visible.

**Switch location is not switch cause.** The inclusive seam band is virtual x **`[3660,3840]`**. `seam` means the **current matched frame's GT box center** is inside that band (including both edges); `elsewhere` means it is outside. The previous matched frame's center and the ID's birth location do *not* relocate a later switch. A seam-born duplicate can therefore cause an `elsewhere` switch later; the location column does not rule this out. Raw traces contain each current pair ID, GT ID, old/new track ID, current GT x, first output pair for the new ID, old ID's presence, and all output track boxes per pair.

| Clip | Variant | Full GT matched / 19,800 | Full ID switches | Visible GT matched / visible instances | Switch location seam / elsewhere | Cause: handoff / close swap / tentative birth / lost expiry / unknown-mixed |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 117093 | Panorama | 19,795 | 14 | 19,795 / 19,800 | 0 / 14 | 0 / 0 / 0 / 0 / 14 |
| 117093 | Left only | 6,573 | 3 | 6,573 / 6,633 | 1 / 2 | 0 / 0 / 0 / 0 / 3 |
| 117093 | Right only | 13,978 | 25 | 13,978 / 14,097 | 13 / 12 | 0 / 0 / 0 / 0 / 25 |
| 117093 | Split | 19,795 | 125 | 19,795 / 19,800 | 110 / 15 | 0 / 0 / 0 / 0 / 125 |
| 118575 | Panorama | 19,800 | 20 | 19,800 / 19,800 | 0 / 20 | 0 / 0 / 0 / 0 / 20 |
| 118575 | Left only | 4,761 | 6 | 4,761 / 4,911 | 6 / 0 | 0 / 0 / 0 / 0 / 6 |
| 118575 | Right only | 16,588 | 34 | 16,588 / 16,687 | 14 / 20 | 0 / 0 / 0 / 0 / 34 |
| 118575 | Split | 19,800 | 348 | 19,800 / 19,800 | 328 / 20 | 0 / 0 / 0 / 0 / 348 |

## Cause audit and limits

The cause vocabulary is **seam handoff** (one GT passes between camera views and identity changes), **close-player swap** (two distinct nearby GT people exchange matched IDs), **tentative birth** (a newly created, subsequently confirmed second person state takes over), **lost-track expiry** (previous state expires before a replacement ID is matched), and **unknown/mixed** (ambiguous or multiple mechanisms). This audit assigns **every switch to unknown/mixed**: output `TrackSet` does not expose detection-to-track assignment, camera provenance after fusion, tentative states, or the last observation/expiry of each internal person state. Inferring a cause from *current GT x*, a new ID's first **output** pair or old ID's visibility would manufacture causal certainty. In particular, a tentative track may have been born earlier than its first output; an old ID's absence from output is not proof of state expiry. Output tracks and matches remain available in the external event-level JSON for manual, evidence-bound follow-up. A reciprocal GT/ID swap is a match pattern, not proof of the underlying association error. The zeroes in the first four cause columns mean **not proven**, not that these mechanisms did not occur.

Split vs unsplit is a strong **association/fusion hypothesis**, not a controlled causal proof: panorama uses full boxes while each split camera clips boxes, and the compared tracker states diverge over time. The split has 110/125 and 328/348 switches *located at the seam*, versus zero seam-located switches in the panorama controls; the panorama still switches 14/20 times elsewhere. Right-half runs also have 25/34 switches while losing 29.4%/16.2% of full GT coverage; left-half coverage is just 33.2%/24.0%. Do not claim that removing fusion alone would fix all switches or that a half with low switches is accurate. **Recommendation:** investigate the split-specific seam association and clipped-view duplicates first, using a diagnostic-only instrumentation of the internal birth/assignment/expiry decisions if a causal breakdown is required; separately investigate the 14/20 single-view elsewhere switches. Do not make a production tracker change from the location tally alone.

## Reproduce and reconcile

Inputs (SHA-256, in order `117093-oracle`, `117093-gt`, `118575-oracle`, `118575-gt` for `f0-n900-r15hz.jsonl`):

```text
9edd58d7b66f429078d0c6adfbef36dcd305afad90b9a1129ed2553e83bbf797
9c86d0025d57e782ec8fadc6b17d72326fb74d8718886ef5bf68c535b0e35d94
4f29c1affbbb9b8c8eb690aed45371caad4a118705bbd7d62e97c75f1a0bc5a0
cf97b742872ada9285e3c807b192f74f8c5dc12240599299ec9c1b3d8a0ee385
```

From this firmware checkout, regenerate replay inputs with `python3 tools/vision/replays.py --match <clip> --mode oracle --rate 15 --seconds 60 --output-dir /root/setup/vision-p2-tracker/replays-v2`. Then, for each clip and each of `panorama left right split`, run `python3 tools/vision/seam_ablation.py <clip>-oracle-f0-n900-r15hz.jsonl <clip>-gt-f0-n900-r15hz.jsonl <variant> <clip>-oracle-<variant>-ablation.jsonl`. All paths must be under `/root/setup/vision-p2-tracker/`. Build with `just compile` (pinned compiler image), then run its aarch64 diagnostic **inside that image**, mounting both this checkout and `/root/setup/vision-p2-tracker` at their original absolute paths:

```sh
qemu-aarch64-static -L /l4t/targetfs build/debug/bin/sst_vision_seam_audit \
  /root/setup/vision-p2-tracker/replays-v2/117093-oracle-split-ablation.jsonl \
  /root/setup/vision-p2-tracker/replays-v2/117093-gt-f0-n900-r15hz.jsonl \
  split /root/setup/vision-p2-tracker/replays-v2/117093-split-ablation.audit.json
```

Repeat for the other seven clip/variant combinations. Each `.audit.json` has per-event evidence and per-pair track boxes; inspect `events`, `trace`, `full`, `visible`, `location_counts`, `cause_counts`. A complete audit must satisfy `len(events) == full.id_switches == sum(location_counts.values()) == sum(cause_counts.values())`; the tool rejects mismatched event/scorer totals. The baseline production evaluator uses its own director and output poses; this ablation evaluates **tracking only**, not camera framing, detector performance, calibrated cameras, or Jetson operation.
