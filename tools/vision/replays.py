"""Offline SoccerTrack v2 MOT-to-detector replays; no GT identities enter replay files."""

import argparse
import csv
import json
import math
from pathlib import Path
import random
import sys
import time

PANORAMA_WIDTH = 4096
PANORAMA_HEIGHT = 1080
VIRTUAL_WIDTH = 7500
CAMERA_WIDTH = 3840
CAMERA_HEIGHT = 2160
CAMERA_OFFSETS = (0, 3660)
FRAME_NS = 40_000_000
DATA_ROOT = Path("/root/setup/vision-p2-tracker").resolve()


def write_line(stream, value):
    stream.write(json.dumps(value, separators=(",", ":"), allow_nan=False) + "\n")


def read_mot(path, frames):
    """Read only selected 0-index MOT frames, retaining identities only in memory."""
    selected = set(frames)
    result = {frame: [] for frame in selected}
    with Path(path).open(newline="") as stream:
        for row in csv.reader(stream):
            if not row:
                continue
            if len(row) < 6:
                raise ValueError(f"invalid MOT row: {row}")
            frame = int(row[0])
            if frame not in selected:
                continue
            track_id = int(row[1])
            x, y, w, h = map(float, row[2:6])
            if not all(map(math.isfinite, (x, y, w, h))) or w <= 0 or h <= 0:
                raise ValueError(f"invalid MOT box: {row}")
            result[frame].append({"id": track_id, "box": {"x": x, "y": y, "w": w, "h": h}})
    return result


def clip_box(x, y, w, h, width=CAMERA_WIDTH, height=CAMERA_HEIGHT):
    left, top = max(0.0, x), max(0.0, y)
    right, bottom = min(float(width), x + w), min(float(height), y + h)
    if right <= left or bottom <= top:
        return None
    return {"x": left, "y": top, "w": right - left, "h": bottom - top}


def camera_detections(box, camera, confidence=1.0, category="person"):
    offset = CAMERA_OFFSETS[camera]
    scale = VIRTUAL_WIDTH / PANORAMA_WIDTH
    clipped = clip_box(box["x"] * scale - offset, box["y"] * 2,
                       box["w"] * scale, box["h"] * 2)
    if clipped is None:
        return None
    return {"camera": camera, "class": category, "role": "unknown",
            "box": clipped, "confidence": confidence}


def header(source, params):
    return {"schema_version": 2, "cameras": [{"id": i, "width": CAMERA_WIDTH,
            "height": CAMERA_HEIGHT} for i in range(2)], "source": source, "params": params,
            "geometry": {"width": VIRTUAL_WIDTH, "height": CAMERA_HEIGHT,
                         "max_reprojection_error_px": 0,
                         "cameras": [{"id": i, "width": CAMERA_WIDTH,
                                      "height": CAMERA_HEIGHT, "offset_x": offset,
                                      "offset_y": 0}
                                     for i, offset in enumerate(CAMERA_OFFSETS)]}}


def record(frame, source, detections, latency_ns=0):
    return {"pair_id": frame, "sensor_timestamp_ns": frame * FRAME_NS,
            "source_id": source, "inference_latency_ns": latency_ns,
            "detections": detections}


def generate_gt(mot_path, match, frames, output):
    selected = sorted(set(frames))
    annotations = read_mot(mot_path, selected)
    with Path(output).open("w") as stream:
        write_line(stream, {"schema_version": 1, "frame_width": PANORAMA_WIDTH,
                            "frame_height": PANORAMA_HEIGHT, "fps": 25,
                            "source": f"SoccerTrack v2/{match}"})
        for frame in selected:
            write_line(stream, {"pair_id": frame, "sensor_timestamp_ns": frame * FRAME_NS,
                                "persons": annotations[frame]})


def generate_oracle(mot_path, match, frames, output):
    selected = sorted(set(frames))
    annotations = read_mot(mot_path, selected)
    with Path(output).open("w") as stream:
        write_line(stream, header("oracle", {"dataset": f"SoccerTrack v2/{match}"}))
        for frame in selected:
            detections = [det for person in annotations[frame] for camera in range(2)
                          if (det := camera_detections(person["box"], camera)) is not None]
            write_line(stream, record(frame, "oracle", detections))


def generate_noisy(mot_path, match, frames, output, *, seed, miss_rate=0.15,
                   jitter_px=5.0, false_positives=1):
    if not (0 <= miss_rate <= 1 and math.isfinite(jitter_px) and jitter_px >= 0
            and isinstance(false_positives, int) and false_positives >= 0):
        raise ValueError("invalid noise parameters")
    rng = random.Random(seed)
    selected = sorted(set(frames))
    annotations = read_mot(mot_path, selected)
    params = {"dataset": f"SoccerTrack v2/{match}", "seed": seed,
              "miss_rate": miss_rate, "jitter_px": jitter_px,
              "false_positives_per_camera": false_positives}
    with Path(output).open("w") as stream:
        write_line(stream, header("noisy", params))
        for frame in selected:
            detections = []
            for person in annotations[frame]:
                if rng.random() < miss_rate:
                    continue
                for camera in range(2):
                    det = camera_detections(person["box"], camera)
                    if det is None:
                        continue
                    box = det["box"]
                    jittered = clip_box(box["x"] + rng.gauss(0, jitter_px),
                                       box["y"] + rng.gauss(0, jitter_px),
                                       box["w"], box["h"])
                    if jittered:
                        det["box"] = jittered
                        det["confidence"] = round(rng.uniform(0.55, 0.95), 3)
                        detections.append(det)
            for camera in range(2):
                for _ in range(false_positives):
                    w, h = rng.uniform(12, 60), rng.uniform(30, 140)
                    detections.append({"camera": camera, "class": "person", "role": "unknown",
                                       "box": {"x": rng.uniform(0, CAMERA_WIDTH - w),
                                               "y": rng.uniform(0, CAMERA_HEIGHT - h),
                                               "w": w, "h": h},
                                       "confidence": round(rng.uniform(0.25, 0.55), 3)})
            write_line(stream, record(frame, "noisy", detections))


def rational_frames(start, seconds, rate):
    if start < 0 or seconds < 1 or rate < 1 or rate > 25:
        raise ValueError("start must be nonnegative; seconds and rate must be positive, rate <= 25")
    return [start + n * 25 // rate for n in range(seconds * rate)]


def tile_ranges(tiles):
    if tiles == 2:
        return [(0, 2176), (1664, CAMERA_WIDTH)]
    if tiles == 3:
        return [(0, 1536), (1152, 2688), (2304, CAMERA_WIDTH)]
    raise ValueError("tiles must be 2 or 3")


def tile_detections(predictions, camera, x_start, width=CAMERA_WIDTH):
    detections = []
    for class_id, confidence, (x1, y1, x2, y2) in zip(
            predictions.class_id, predictions.confidence, predictions.xyxy):
        if int(class_id) not in (1, 37):
            continue
        if not all(math.isfinite(float(value)) for value in (confidence, x1, y1, x2, y2)):
            raise ValueError("nonfinite RF prediction")
        box = clip_box(float(x1), float(y1), float(x2 - x1), float(y2 - y1), width=width)
        if box:
            box["x"] += x_start
            detections.append({"camera": camera, "class": "person" if int(class_id) == 1 else "ball",
                               "role": "unknown", "box": box, "confidence": float(confidence)})
    return detections


def dedupe_detections(detections):
    def overlap(a, b):
        x = max(0, min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"]))
        y = max(0, min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"]))
        shared = x * y
        return shared / (a["w"] * a["h"] + b["w"] * b["h"] - shared)

    kept = []
    for detection in sorted(detections, key=lambda det: det["confidence"], reverse=True):
        if not any(detection["camera"] == other["camera"] and detection["class"] == other["class"]
                   and overlap(detection["box"], other["box"]) >= 0.7 for other in kept):
            kept.append(detection)
    return kept


def rf_detections(predictions, camera):
    """Adapt Supervision Detections: pretrained COCO uses sparse 1/37 IDs."""
    return tile_detections(predictions, camera, 0)


def generate_rf(video_path, frames, output, weights, threshold=0.35, tiles=1):
    """Run the existing RF-DETR Small COCO checkpoint on CPU frame samples."""
    import cv2
    import torch
    from rfdetr import RFDETRSmall

    torch.set_num_threads(4)
    model = RFDETRSmall(pretrain_weights=str(weights))
    model.model.device = torch.device("cpu")  # RF-DETR moves its inner module on first predict.
    capture = cv2.VideoCapture(str(video_path))
    if not capture.isOpened():
        raise ValueError(f"cannot open video: {video_path}")
    if (int(capture.get(cv2.CAP_PROP_FRAME_WIDTH)), int(capture.get(cv2.CAP_PROP_FRAME_HEIGHT))) != (4096, 1080):
        capture.release()
        raise ValueError("expected 4096x1080 panorama")
    try:
        with Path(output).open("w") as stream:
            write_line(stream, header("rf-detr-small-cpu", {"model": "RF-DETR Small COCO",
                            "threshold": threshold, "video": Path(video_path).name, "tiles": tiles}))
            for frame in sorted(set(frames)):
                capture.set(cv2.CAP_PROP_POS_FRAMES, frame)
                ok, panorama = capture.read()
                if not ok:
                    raise ValueError(f"cannot decode frame {frame} from {video_path}")
                start = time.perf_counter_ns()
                detections = []
                for camera, offset in enumerate(CAMERA_OFFSETS):
                    # Affine mapping directly samples the panoramic source into virtual sensor pixels.
                    transform = [[PANORAMA_WIDTH / VIRTUAL_WIDTH, 0,
                                  offset * PANORAMA_WIDTH / VIRTUAL_WIDTH], [0, 0.5, 0]]
                    import numpy as np
                    view = cv2.warpAffine(panorama, np.array(transform, dtype=np.float32),
                                          (CAMERA_WIDTH, CAMERA_HEIGHT),
                                          flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
                    rgb = cv2.cvtColor(view, cv2.COLOR_BGR2RGB)
                    if tiles == 1:
                        detections.extend(rf_detections(model.predict(rgb, threshold=threshold,
                                             include_source_image=False), camera))
                    else:
                        for left, right in tile_ranges(tiles):
                            detections.extend(tile_detections(model.predict(rgb[:, left:right],
                                threshold=threshold, include_source_image=False), camera, left,
                                width=right - left))
                if tiles > 1:
                    detections = dedupe_detections(detections)
                write_line(stream, record(frame, "rf-detr-small-cpu", detections,
                                          time.perf_counter_ns() - start))
    finally:
        capture.release()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--match", required=True, choices=("117093", "118575"))
    parser.add_argument("--mode", required=True, choices=("oracle", "noisy", "rf"))
    parser.add_argument("--start", type=int, default=0, help="0-index source frame")
    parser.add_argument("--count", type=int, default=2, help="sample frames (CPU RF-DETR is slow)")
    parser.add_argument("--stride", type=int, default=25, help="source frames between samples")
    parser.add_argument("--rate", type=int, help="sample Hz from 25 fps source (instead of stride)")
    parser.add_argument("--seconds", type=int, default=60, help="duration for --rate")
    parser.add_argument("--tiles", type=int, choices=(1, 2, 3), default=1,
                        help="number of overlapping horizontal RF inputs per camera")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--miss-rate", type=float, default=0.15)
    parser.add_argument("--jitter-px", type=float, default=5.0)
    parser.add_argument("--false-positives", type=int, default=1)
    parser.add_argument("--weights", type=Path, default=Path("/root/setup/vision/rfdetr-models/rf-detr-small.pth"))
    parser.add_argument("--output-dir", type=Path, default=DATA_ROOT / "replays")
    args = parser.parse_args()
    if args.start < 0 or args.count < 1 or args.stride < 1:
        parser.error("start must be nonnegative; count and stride must be positive")
    if args.rate is not None and ("--stride" in sys.argv or "--count" in sys.argv):
        parser.error("--rate cannot be combined with --stride/--count")
    if args.tiles > 1 and args.mode != "rf":
        parser.error("--tiles requires --mode rf")
    if args.rate is not None:
        try:
            frames = rational_frames(args.start, args.seconds, args.rate)
        except ValueError as exc:
            parser.error(str(exc))
        window = f"f{args.start}-n{len(frames)}-r{args.rate}hz"
    else:
        frames = range(args.start, args.start + args.count * args.stride, args.stride)
        window = f"f{args.start}-n{args.count}-s{args.stride}"
    output_dir = args.output_dir.resolve()
    if not output_dir.is_relative_to(DATA_ROOT):
        parser.error(f"output must remain under {DATA_ROOT}")
    if args.mode == "noisy" and (not 0 <= args.miss_rate <= 1 or not math.isfinite(args.jitter_px)
                                  or args.jitter_px < 0 or args.false_positives < 0):
        parser.error("invalid noise parameters")
    output_dir.mkdir(parents=True, exist_ok=True)
    media = DATA_ROOT / "media"
    variant = f"noisy-miss{args.miss_rate:g}" if args.mode == "noisy" else args.mode
    if args.mode == "rf" and args.tiles > 1:
        variant = f"rf-tiled{args.tiles}"
    output = output_dir / f"{args.match}-{variant}-{window}-schema-v2.jsonl"
    if args.mode == "rf":
        generate_rf(media / f"{args.match}.mp4", frames, output, args.weights, tiles=args.tiles)
    else:
        mot = media / f"{args.match}.txt"
        generate_gt(mot, args.match, frames, output_dir / f"{args.match}-gt-{window}.jsonl")
        if args.mode == "oracle":
            generate_oracle(mot, args.match, frames, output)
        else:
            generate_noisy(mot, args.match, frames, output, seed=args.seed,
                           miss_rate=args.miss_rate, jitter_px=args.jitter_px,
                           false_positives=args.false_positives)
    print(output)


if __name__ == "__main__":
    main()
