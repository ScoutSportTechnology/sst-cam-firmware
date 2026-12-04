"""Produce oracle-only ablation inputs without changing tracker behavior."""

import argparse
import json
from pathlib import Path

from replays import CAMERA_OFFSETS, CAMERA_WIDTH, VIRTUAL_WIDTH, PANORAMA_WIDTH

DATA_ROOT = Path("/root/setup/vision-p2-tracker").resolve()


def visible(box, variant):
    left = box["x"] * VIRTUAL_WIDTH / PANORAMA_WIDTH
    right = (box["x"] + box["w"]) * VIRTUAL_WIDTH / PANORAMA_WIDTH
    if variant == "left":
        return left < CAMERA_WIDTH and right > 0
    if variant == "right":
        return left < CAMERA_OFFSETS[1] + CAMERA_WIDTH and right > CAMERA_OFFSETS[1]
    return True


def transform(replay, truth, variant, output):
    if variant not in ("panorama", "left", "right", "split"):
        raise ValueError("unknown variant")
    with Path(replay).open() as source, Path(truth).open() as gt, Path(output).open("w") as target:
        source_header = json.loads(next(source))
        next(gt)
        if source_header["source"] != "oracle":
            raise ValueError("ablation requires oracle input")
        source_header["params"]["ablation"] = variant
        if variant == "panorama":
            source_header["cameras"] = [{"id": 0, "width": VIRTUAL_WIDTH, "height": 2160},
                                        {"id": 1, "width": CAMERA_WIDTH, "height": 2160}]
        target.write(json.dumps(source_header) + "\n")
        for line, gt_line in zip(source, gt, strict=True):
            row, annotation = json.loads(line), json.loads(gt_line)
            if row["pair_id"] != annotation["pair_id"] or row["sensor_timestamp_ns"] != annotation["sensor_timestamp_ns"]:
                raise ValueError("replay / truth mismatch")
            if variant == "panorama":
                row["detections"] = [{"camera": 0, "class": "person", "role": "unknown",
                    "confidence": 1.0, "box": {"x": p["box"]["x"] * VIRTUAL_WIDTH / PANORAMA_WIDTH,
                    "y": p["box"]["y"] * 2, "w": p["box"]["w"] * VIRTUAL_WIDTH / PANORAMA_WIDTH,
                    "h": p["box"]["h"] * 2}} for p in annotation["persons"]]
            elif variant != "split":
                row["detections"] = [d for d in row["detections"]
                                     if d["camera"] == (0 if variant == "left" else 1)]
            target.write(json.dumps(row, separators=(",", ":")) + "\n")


def location(event):
    return "seam" if 3660 <= event["current_gt_x"] <= 3840 else "elsewhere"


def cause(event, history):
    # Box-level observations cannot prove which internal association decision made an ID switch.
    return "unknown/mixed"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay", type=Path)
    parser.add_argument("truth", type=Path)
    parser.add_argument("variant", choices=("panorama", "left", "right", "split"))
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    for path in (args.replay, args.truth, args.output):
        if not path.resolve().is_relative_to(DATA_ROOT):
            parser.error(f"inputs and output must be under {DATA_ROOT}")
    transform(args.replay, args.truth, args.variant, args.output)


if __name__ == "__main__":
    main()
