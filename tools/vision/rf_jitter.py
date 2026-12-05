#!/usr/bin/env python3
"""Measure detector box jitter from GT-confirmed cross-camera duplicates and stamp a replay.

A duplicate is one GT person whose clipped expected view on *each* camera is matched (IoU > 0.5)
by a person detection on that camera. Its residual is the edge disagreement the firmware's
FuseSplitViews computes (panorama coordinates, clipped edges one-sided). The declared 1-sigma
jitter is chosen so the fusion tolerance (reprojection error + 1 px + 3 sigma) covers the p95
residual: jitter = max(0, (p95 - error - 1) / 3).
"""
import argparse
import json
import math
from pathlib import Path

PANORAMA_WIDTH, VIRTUAL_WIDTH, CAMERA_WIDTH, CAMERA_HEIGHT = 4096, 7500, 3840, 2160
OFFSETS = (0.0, 3660.0)
EDGE_EPSILON = 0.5  # matches detail::ToSplitView
ROUNDING_PX, JITTER_SIGMAS, MAX_JITTER_PX = 1.0, 3.0, 50.0


def iou(a, b):
    w = min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"])
    h = min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"])
    inter = max(0.0, w) * max(0.0, h)
    union = a["w"] * a["h"] + b["w"] * b["h"] - inter
    return inter / union if union > 0 else 0.0


def expected_view(person_box, camera):
    x = person_box["x"] * VIRTUAL_WIDTH / PANORAMA_WIDTH - OFFSETS[camera]
    y, w = person_box["y"] * 2, person_box["w"] * VIRTUAL_WIDTH / PANORAMA_WIDTH
    h = person_box["h"] * 2
    left, top = max(0.0, x), max(0.0, y)
    right, bottom = min(CAMERA_WIDTH, x + w), min(CAMERA_HEIGHT, y + h)
    if right <= left or bottom <= top:
        return None
    return {"x": left, "y": top, "w": right - left, "h": bottom - top}


def split_view(detection):
    box, offset = detection["box"], OFFSETS[detection["camera"]]
    edges = (box["x"] + offset, box["y"], box["x"] + offset + box["w"], box["y"] + box["h"])
    clipped = (box["x"] <= EDGE_EPSILON, box["y"] <= EDGE_EPSILON,
               box["x"] + box["w"] >= CAMERA_WIDTH - EDGE_EPSILON,
               box["y"] + box["h"] >= CAMERA_HEIGHT - EDGE_EPSILON)
    return edges, clipped


def residual(first, second):
    """Port of detail::SplitResidual; None without a shared horizontal and vertical edge."""
    (ea, ca), (eb, cb) = split_view(first), split_view(second)
    worst, compared = 0.0, [False, False]
    for side in range(4):
        sign = 1.0 if side < 2 else -1.0
        delta = ea[side] - eb[side]
        if not ca[side] and not cb[side]:
            worst = max(worst, abs(delta))
            compared[side % 2] = True
        elif ca[side] != cb[side]:
            worst = max(worst, (-delta if ca[side] else delta) * sign)
    return worst if all(compared) else None


def duplicate_residuals(replay, truth):
    residuals = []
    with Path(replay).open() as source, Path(truth).open() as gt:
        next(source)
        next(gt)
        for line, gt_line in zip(source, gt, strict=True):
            row, annotation = json.loads(line), json.loads(gt_line)
            if row["pair_id"] != annotation["pair_id"]:
                raise ValueError("replay / truth mismatch")
            persons = [d for d in row["detections"] if d["class"] == "person"]
            for person in annotation["persons"]:
                views = []
                for camera in (0, 1):
                    expected = expected_view(person["box"], camera)
                    candidates = [d for d in persons if d["camera"] == camera and expected
                                  and iou(d["box"], expected) > 0.5]
                    if len(candidates) != 1:
                        break
                    views.append(candidates[0])
                if len(views) == 2 and (value := residual(*views)) is not None:
                    residuals.append(value)
    return residuals


def percentile(values, fraction):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, math.ceil(fraction * len(ordered)) - 1)]


def declared_jitter(residuals, reprojection_error=0.0):
    p95 = percentile(residuals, 0.95)
    jitter = max(0.0, (p95 - reprojection_error - ROUNDING_PX) / JITTER_SIGMAS)
    return math.ceil(jitter * 10) / 10


def stamp(replay, output, jitter, summary):
    if not 0 <= jitter <= MAX_JITTER_PX:
        raise ValueError(f"jitter {jitter} outside 0..{MAX_JITTER_PX} px")
    with Path(replay).open() as source, Path(output).open("w") as target:
        header = json.loads(next(source))
        header["params"]["jitter_px"] = jitter
        header["params"]["jitter_method"] = summary
        target.write(json.dumps(header, separators=(",", ":")) + "\n")
        for line in source:
            target.write(line)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay")
    parser.add_argument("truth")
    parser.add_argument("output")
    args = parser.parse_args()
    residuals = duplicate_residuals(args.replay, args.truth)
    if not residuals:
        raise SystemExit("no GT-confirmed cross-camera duplicates")
    jitter = declared_jitter(residuals)
    summary = (f"GT-confirmed duplicates n={len(residuals)}, residual p50="
               f"{percentile(residuals, 0.5):.2f} p95={percentile(residuals, 0.95):.2f} px; "
               "jitter=(p95-1)/3")
    stamp(args.replay, args.output, jitter, summary)
    print(json.dumps({"jitter_px": jitter, "method": summary}))


if __name__ == "__main__":
    main()
