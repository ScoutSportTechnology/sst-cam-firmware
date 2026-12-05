# Offline vision dataset provenance

This offline evaluation uses **SoccerTrack v2** by AtomScott and collaborators, specifically the paired 4-minute MOT clips and 0-index person bounding-box annotations for matches `117093` (validation/M2) and `118575` (train/M3). Official project: [SoccerTrack-v2](https://github.com/AtomScott/SoccerTrack-v2); canonical dataset: [Hugging Face, atomscott/soccertrack-v2](https://huggingface.co/datasets/atomscott/soccertrack-v2). The clips and GT were obtained from the **project-linked official Google Drive mirror**; their file sizes were checked against the corresponding canonical Hugging Face API entries. This is a mirror of the same dataset, not a separate vendor's footage.

**Licence:** the *videos and annotations* are [Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/), per the project's [LICENSE-DATA](https://github.com/AtomScott/SoccerTrack-v2/blob/main/LICENSE-DATA). The project's code is separately MIT licensed. Credit SoccerTrack v2, link this licence, and describe transformations when sharing derived data or example imagery; cite the SoccerTrack v2 paper when publishing academic results. Our modifications are selected-frame sampling, virtual-camera coordinate mapping, clipping, generated noise and machine-generated detections. Neither the MP4s, MOT files, generated GT sidecars, replay JSONL, nor frames are committed to Git. All stay in `/root/setup/vision-p2-tracker/`.

## Generate selected replays

The MP4s and matching `.txt` MOT files go in `/root/setup/vision-p2-tracker/media/<match>.{mp4,txt}`. The MOT files use **0-index video frame numbers**; frame `k` has timestamp `k × 40,000,000` ns at 25 fps. Use the same `--start`, `--count` and `--stride` for each replay source. Outputs default to `/root/setup/vision-p2-tracker/replays/`:

```sh
# Repeat for match 118575, with identical frame indices across all modes.
python3 tools/vision/replays.py --match 117093 --mode oracle --start 0 --count 11 --stride 10
for miss in 0.05 0.15 0.3; do
  python3 tools/vision/replays.py --match 117093 --mode noisy --start 0 --count 11 --stride 10 --seed 42 --miss-rate "$miss"
done
/usr/bin/time -v -o /root/setup/vision-p2-tracker/replays/117093-rf-f0-n11-s10.time \
  /root/setup/vision/.venv/bin/python tools/vision/replays.py --match 117093 --mode rf --start 0 --count 11 --stride 10
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/vision -p 'test_*.py' -v
```

Outputs include the sampled window (`f<start>-n<count>-s<stride>`) in the filename; noisy replay filenames also include `miss<rate>`, so levels 0.05/0.15/0.3 do not overwrite one another. Keep other noise settings (`--seed`, `--jitter-px`, `--false-positives`) identical when comparing those three rates; changing those settings with the same miss rate and window will replace the corresponding file. `oracle` and `noisy` also write the same `<match>-gt-<window>.jsonl` for the evaluator. The GT header is `{"schema_version":1,"frame_width":4096,"frame_height":1080,"fps":25,"source":"SoccerTrack v2/<match>"}`; each subsequent frame has `pair_id`, `sensor_timestamp_ns` and `persons` containing original panorama-coordinate `id` and `box`. GT IDs **never** enter detector replay records. The detector replay format follows [detection-contract.md](detection-contract.md): frames map from 4096×1080 panorama to 7500×2160 virtual pixels, then cam 0 spans x=0..3840 and cam 1 x=3660..7500; shared overlap is 180 virtual pixels. Boxes are clipped independently into both cameras. The MOT subset contains person GT only, **no ball GT**. All oracle persons have `role=unknown`; noise adds seeded misses, position jitter and false-positive persons; neither synthetic mode establishes detector accuracy.

`rf` requires the pre-existing RF-DETR Small COCO checkpoint at `/root/setup/vision/rfdetr-models/rf-detr-small.pth` and the existing `/root/setup/vision/.venv` (OpenCV, PyTorch, NumPy and RF-DETR). It runs on **CPU**, resamples each selected panorama into the same two virtual views, then accepts only sparse COCO category **1 person** and **37 sports ball**; ball role is `unknown`. GPU/TensorRT performance is not implied. CPU inference on two 3840×2160 views is slow; sample only a few frames rather than the whole 4-minute clip. RF-DETR output has no oracle IDs and is not GT. The installed RF-DETR library checks the local weights' MD5 during model creation; no dataset or weights are deliberately fetched by the generator.

### Sampled CPU replay (2026-12-03)

Frames **0, 10, …, 100** for each clip (11 samples spanning 4.0 s, 400 ms apart, below the 500 ms track expiry) were used identically in GT, oracle, three seeded-noise levels, and RF. Each GT sidecar has 242 person rows (22 per sampled frame). Camera overlap means oracle has more detections than unique persons. CPU measurements include virtual-view resampling and inference for **both** cameras per sampled frame, not MP4 decode or checkpoint load. `/usr/bin/time -v` peak RSS reflects the entire process. Model emits category `sports ball` on some frames but this MOT subset offers no ball GT to score it against.

| Match | RF persons | RF balls | Per-frame latency (s, frame order) | Median (s) | Peak RSS (KiB) |
| --- | ---: | ---: | --- | ---: | ---: |
| 117093 | 309 | 50 | 1.599, 1.099, 1.239, 1.203, 1.161, 1.116, 1.188, 1.105, 1.102, 1.151, 1.085 | 1.151 | 1,049,684 |
| 118575 | 215 | 45 | 1.532, 1.125, 1.286, 1.297, 1.146, 1.112, 1.141, 1.223, 1.139, 1.133, 1.187 | 1.146 | 1,051,744 |

These are **offline CPU replay measurements**, not real-time frame throughput or tracker accuracy. Per-frame `inference_latency_ns` is in each JSONL record; process timing files remain outside Git alongside replays.

### 60-second, 15 Hz replay and CPU tiling comparison (2026-12-04)

The new window uses all 900 unique indices `floor(n × 25 / 15)` for `n=0..899`, from frame 0 through 1498 (59.92 s at 25 fps); frame timestamps remain the **original** `frame × 40,000,000 ns`, not synthetic uniform 15 Hz timestamps. This makes the intervals alternate between 40 ms and 80 ms. Both matches use the identical indices for GT, oracle, seeded noise (5/15/30% misses, seed 42, 5-pixel jitter, one false positive per camera per frame), and untiled RF; the paired GT sidecars and replays are stored only in `/root/setup/vision-p2-tracker/replays-v2/` to preserve the older 11-frame sparse results. The media and any derived frames/replays are covered by the **CC BY 4.0 attribution and transformation notice above**; do not commit them.

**Exact-split replay follow-up (2026-12-04):** The historical ten `*-f0-n900-r15hz.jsonl` detector inputs remain intact. New `*-f0-n900-r15hz-schema-v2.jsonl` inputs add only a header declaring the 7500×2160 virtual panorama, two 3840×2160 cameras at offsets (0,0) and (3660,0), and zero maximum reprojection error. Every one of the 900 detector record lines per old/new pair is byte-identical; both variants retain the same schema-v1 GT sidecar (900 matching pair IDs/timestamps and 19,800 GT person rows per clip). SHA-256 values for both versions of all ten files are in the local Task 1 evidence at `.superpowers/sdd/2026-12-04-vision-exact-split-geometry/task-1-report.md` (not committed). To reproduce these new inputs, repeat the oracle/noisy/RF commands below with the current generator, which writes the separately named schema-v2 files; **do not overwrite or rename the historical v1 inputs**. For byte-for-byte reproducibility of RF record rows, preserve the original checkpoint and generated v1 RF replay; rerunning inference is not guaranteed to recreate identical detector bytes. The test-preset evaluator requires validated v2 metadata on its normal CLI path and applies only this synthetic replay geometry; physical camera calibration and detector observations are not inferred from the header. The new scores and the rejected experimental fusion are described in [tracker-evaluation.md](tracker-evaluation.md).

```sh
for match in 117093 118575; do
  python3 tools/vision/replays.py --match "$match" --mode oracle --rate 15 --seconds 60 --output-dir /root/setup/vision-p2-tracker/replays-v2
  for miss in 0.05 0.15 0.3; do
    python3 tools/vision/replays.py --match "$match" --mode noisy --rate 15 --seconds 60 --seed 42 --miss-rate "$miss" --output-dir /root/setup/vision-p2-tracker/replays-v2
  done
  /usr/bin/time -v -o "/root/setup/vision-p2-tracker/replays-v2/${match}-rf-f0-n900-r15hz.time" \
    /root/setup/vision/.venv/bin/python tools/vision/replays.py --match "$match" --mode rf --rate 15 --seconds 60 --output-dir /root/setup/vision-p2-tracker/replays-v2
  # Compare against the *same* first 30 of those frame indices (2 s at 15 Hz).
  /usr/bin/time -v -o "/root/setup/vision-p2-tracker/replays-v2/${match}-rf-tiled2-f0-n30-r15hz.time" \
    /root/setup/vision/.venv/bin/python tools/vision/replays.py --match "$match" --mode rf --rate 15 --seconds 2 --tiles 2 --output-dir /root/setup/vision-p2-tracker/replays-v2
done
```

`--rate` and `--seconds` select frames by integer arithmetic; legacy `--start/--count/--stride` still works, and `--rate` cannot mix with `--count` or `--stride`. Output names distinguish `r15hz` from historical `s10` and `rf-tiled2` from `rf`. CPU tiled input splits each 3840×2160 virtual camera into two overlapping horizontal strips, `[0,2176)` and `[1664,3840)`, with 512 pixels of overlap; each strip is inferred independently by the **same checkpoint and confidence threshold** as untiled. Tile-local boxes are clipped to their strip and translated to camera coordinates, then same-camera, same-class seam duplicates with intersection-over-union ≥0.7 are suppressed by descending confidence. The two camera views themselves overlap; detections across different cameras are **not** deduplicated. Tiling is only a CPU input comparison, not a change to the production detector or a claim of 15 Hz real-time throughput. Person recall comparisons must use identical selected frames, match each GT person at most once **per camera** at IoU ≥0.5, and report unmatched detections as false positives; ball GT does not exist here. The 30-frame tiled subset cannot establish 900-frame tiled performance or match-wide accuracy.

The full untiled CPU outputs have **900 paired frames each** and were validated against the matching GT indices/timestamps (`0..1498`) with no detector IDs. The external scorer `/root/setup/vision-p2-tracker/replays-v2/compare-person-recall.py` counts GT camera instances (including overlap in *both* views), greedily assigns highest IoU first to prevent multiple predictions claiming one GT in the same camera, and uses IoU ≥0.5. Its denominator is *camera-specific visible person boxes*, not unique MOT IDs; unmatched predictions include seam artifacts, duplicate persons and background false positives. This is an offline annotation match, not production precision/recall.

| Match | Untiled frames | GT camera-person instances | Matched (IoU ≥0.5) | Recall | Unmatched person predictions | Median per-frame inference (s) | End-to-end wall time | Peak RSS (KiB) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 117093 | 900 | 20,730 | 14,257 | 68.77% | 6,066 | 1.266 | 49:49 | 1,051,972 |
| 118575 | 900 | 21,598 | 11,949 | 55.32% | 3,950 | 2.981 | 1:07:55 | 1,053,696 |

On the **identical first 30 selected frames** of each clip (source indices `floor(n × 25/15)`, n=0..29, ending at source frame 48), the same offline scorer gives the following paired comparison. Counts include both camera views, and unmatched detections are only *unmatched against person annotations*, not proven non-person images.

| Match | Input | Frames | GT camera-person instances | Matched (IoU ≥0.5) | Recall | Unmatched person predictions | Median per-frame inference (s) | End-to-end wall time | Peak RSS (KiB) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 117093 | Untiled | 30 | 848 | 652 | 76.89% | 203 | 1.199 | — | — |
| 117093 | 2×1 tiled | 30 | 848 | 738 | 87.03% | 271 | 9.021 | 5:35 | 1,048,980 |
| 118575 | Untiled | 30 | 735 | 466 | 63.40% | 115 | 1.151 | — | — |
| 118575 | 2×1 tiled | 30 | 735 | 544 | 74.01% | 181 | 8.642 | 5:04 | 1,049,884 |

On this limited subset, tiling increases camera-person recall by **10.14 and 10.61 percentage points** respectively, while adding 68 and 66 unmatched person predictions. Untiled subset inference times are extracted from the full runs, so their **end-to-end subset wall time and RSS were not separately measured**. These 30-frame results do not justify a claim about full-window tiled recall or throughput.

Per-frame `inference_latency_ns` covers virtual-camera resampling and inference but excludes video seeking and model loading; `/usr/bin/time` measures the whole process. CPU execution is much slower than 15 Hz. GT provides no sports-ball labels, so sports-ball quality cannot be assessed.

The scorer is an **external analysis artifact**, not production tracking code; source and outputs are in `/root/setup/vision-p2-tracker/replays-v2/`. Per-camera recall counts a person in each visible camera, while the tracker table in [tracker-evaluation.md](tracker-evaluation.md) scores unique panorama GT persons. Source video/annotations are not committed.

## Jitter-stamped RF replays (2026-12-05)

`python3 tools/vision/rf_jitter.py <clip>-rf-f0-n900-r15hz-schema-v2.jsonl <clip>-gt-f0-n900-r15hz.jsonl <clip>-rf-jitter-f0-n900-r15hz-schema-v2.jsonl` (in `/root/setup/vision-p2-tracker/replays-v2/`) copies an RF replay and adds only `params.jitter_px` and `params.jitter_method` to its header; 117093 → 9.3 px, 118575 → 8.2 px. The method is described in [tracker-evaluation.md](tracker-evaluation.md#measured-rf-jitter-and-sliver-guard-2026-12-05-9bd282c). The original RF replays are unchanged.
