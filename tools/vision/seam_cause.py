"""Conservative output-evidence classification; not tracker internal telemetry."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

from replays import VIRTUAL_WIDTH, PANORAMA_WIDTH

DATA_ROOT = Path("/root/setup/vision-p2-tracker").resolve()


def overlap(a, b):
    w = max(0, min(a["x"] + a["w"], b["x"] + b["w"]) - max(a["x"], b["x"]))
    h = max(0, min(a["y"] + a["h"], b["y"] + b["h"]) - max(a["y"], b["y"]))
    shared = w * h
    return shared / (a["w"] * a["h"] + b["w"] * b["h"] - shared) if shared else 0


def classify(event, same_frame, gt, tracks, views):
    person = gt[event["gt_id"]]
    for other in same_frame:
        if (other["gt_id"] != event["gt_id"] and
                other["previous_track_id"] == event["track_id"] and
                other["track_id"] == event["previous_track_id"] and
                overlap(person, gt[other["gt_id"]]) > 0):
            return "close-player swap"
    indexed = {track["id"]: track["box"] for track in tracks}
    old = indexed.get(event["previous_track_id"])
    new = indexed.get(event["track_id"])
    if (event["location"] == "seam" and old and new and set(views) == {0, 1} and
            overlap(person, old) > 0.5 and overlap(person, new) > 0.5 and
            overlap(old, new) >= 0.8 and
            not any(identity != event["gt_id"] and
                    (overlap(box, old) > 0.5 or overlap(box, new) > 0.5)
                    for identity, box in gt.items())):
        return "seam duplicate competition"
    return "unknown/mixed"


def classify_file(audit_path, gt_path, replay_path):
    audit = json.loads(Path(audit_path).read_text())
    if len(audit["events"]) != audit["full"]["id_switches"]:
        raise ValueError("switch audit mismatch")
    scale = VIRTUAL_WIDTH / PANORAMA_WIDTH
    gt = {}
    with Path(gt_path).open() as source:
        next(source)
        for row in map(json.loads, source):
            gt[row["pair_id"]] = {p["id"]: {"x": p["box"]["x"] * scale,
                "y": p["box"]["y"] * 2, "w": p["box"]["w"] * scale,
                "h": p["box"]["h"] * 2} for p in row["persons"]}
    views = {}
    with Path(replay_path).open() as source:
        next(source)
        for row in map(json.loads, source):
            views[row["pair_id"]] = [{"camera": d["camera"],
                "box": {"x": d["box"]["x"] + (3660 if d["camera"] == 1 else 0),
                        "y": d["box"]["y"], "w": d["box"]["w"], "h": d["box"]["h"]}}
                for d in row["detections"]]
    by_pair = defaultdict(list)
    for event in audit["events"]:
        by_pair[event["pair_id"]].append(event)
    tracks = {row["pair_id"]: row["tracks"] for row in audit["trace"]}
    for event in audit["events"]:
        pair = event["pair_id"]
        person = gt[pair][event["gt_id"]]
        cameras = {item["camera"] for item in views[pair]
                   if overlap(person, item["box"]) > 0.5}
        reason = classify(event, by_pair[pair], gt[pair], tracks[pair], cameras)
        event["cause"] = reason
        event["cause_evidence"] = ("reciprocal ID exchange of overlapping distinct GT boxes"
            if reason == "close-player swap" else
            "two live, strongly overlapping track boxes and two overlapping camera detections"
            if reason == "seam duplicate competition" else
            "no unique causal mechanism established by output and detection boxes")
    names = ("seam handoff", "close-player swap", "seam duplicate competition",
             "tentative birth", "lost-track expiry", "unknown/mixed")
    counts = Counter(event["cause"] for event in audit["events"])
    audit["cause_counts"] = {name: counts[name] for name in names}
    if sum(counts.values()) != audit["full"]["id_switches"]:
        raise ValueError("switch cause mismatch")
    Path(audit_path).write_text(json.dumps(audit, indent=2) + "\n")
    return audit["cause_counts"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audit", type=Path)
    parser.add_argument("gt", type=Path)
    parser.add_argument("replay", type=Path)
    args = parser.parse_args()
    if any(not path.resolve().is_relative_to(DATA_ROOT)
           for path in (args.audit, args.gt, args.replay)):
        parser.error(f"all paths must be under {DATA_ROOT}")
    print(classify_file(args.audit, args.gt, args.replay))


if __name__ == "__main__":
    main()
