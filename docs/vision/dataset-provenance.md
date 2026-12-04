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
