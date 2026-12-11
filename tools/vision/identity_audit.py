"""Offline GT identity persistence analysis; never feeds GT to the tracker."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

from seam_cause import overlap

DATA_ROOT = Path("/root/setup/vision-p2-tracker").resolve()
SCALE = 7500 / 4096


def summarize_matches(rows):
    """Count raw changes, reverted runs, and globally assigned identity F1."""
    history = defaultdict(list)
    gt_instances = 0
    predicted_instances = 0
    for sample_index, row in enumerate(rows):
        pair = sample_index
        for identity, track in row["matches"].items():
            gt_instances += 1
            if track is not None:
                history[identity].append((pair, track))
        predicted_instances += row.get("predicted_count", sum(
            track is not None for track in row["matches"].values()))
    switches = 0
    durations = Counter()
    unresolved = 0
    persistent = 0
    weights = Counter()
    for identity, observations in history.items():
        counts = Counter(track for _, track in observations)
        weights.update({(identity, track): count for track, count in counts.items()})
        runs = []
        for pair, track in observations:
            if runs and runs[-1][1] == track:
                continue
            runs.append((pair, track))
        switches += max(0, len(runs) - 1)
        for index, (start, track) in enumerate(runs[1:], 1):
            following = runs[index + 1] if index + 1 < len(runs) else None
            if following and following[1] == runs[index - 1][1]:
                elapsed = following[0] - start
                durations["1" if elapsed == 1 else "2" if elapsed == 2 else
                          "3-7" if elapsed < 8 else ">=8"] += 1
                persistent += elapsed >= 8
            else:
                unresolved += 1
                persistent += 1
    # Maximum-weight one-to-one GT/track assignment: IDTP across all frames.
    identities = sorted(history)
    track_ids = sorted({track for _, track in weights})
    true_positives = _max_identity_assignment(identities, track_ids, weights)
    return {"switches": switches,
            "reverted_duration_frames": {key: durations[key] for key in ("1", "2", "3-7", ">=8")},
            "unresolved": unresolved, "persistent_switches_8_frames": persistent,
            "idtp": true_positives,
            "idf1": 2 * true_positives / (gt_instances + predicted_instances)
            if gt_instances + predicted_instances else None}


def _max_identity_assignment(identities, track_ids, weights):
    """Rectangular Hungarian, GT rows and track/dummy columns, max weight."""
    if not identities:
        return 0
    scores = [[weights[identity, track] for track in track_ids] + [0] * len(identities)
              for identity in identities]
    assigned = _max_score_assignment(scores)
    return sum(scores[row][col] for row, col in enumerate(assigned))


def _frame_matches(persons, tracks):
    if not persons:
        return {}
    identities = list(persons)
    n = len(identities)
    scores = [[n + 1 + iou if (iou := overlap(persons[identity], track["box"])) > 0.5
               else 0 for track in tracks] + [0] * n for identity in identities]
    # Reuse the rectangular Hungarian solver, including dummy columns for misses.
    assigned = _max_score_assignment(scores)
    return {identity: tracks[assigned[index]]["id"] if assigned[index] < len(tracks)
            and scores[index][assigned[index]] > 0 else None
            for index, identity in enumerate(identities)}


def _max_score_assignment(scores):
    n = len(scores)
    columns = len(scores[0])
    row_potential = [0.0] * (n + 1)
    col_potential = [0.0] * (columns + 1)
    matched = [0] * (columns + 1)
    previous = [0] * (columns + 1)
    for row in range(1, n + 1):
        matched[0] = row
        col = 0
        best = [float("inf")] * (columns + 1)
        visited = [False] * (columns + 1)
        while True:
            visited[col] = True
            active = matched[col]
            delta, next_col = float("inf"), 0
            for candidate in range(1, columns + 1):
                if visited[candidate]:
                    continue
                reduced = -scores[active - 1][candidate - 1] - row_potential[active] - col_potential[candidate]
                if reduced < best[candidate]:
                    best[candidate] = reduced
                    previous[candidate] = col
                if best[candidate] < delta:
                    delta, next_col = best[candidate], candidate
            for candidate in range(columns + 1):
                if visited[candidate]:
                    row_potential[matched[candidate]] += delta
                    col_potential[candidate] -= delta
                else:
                    best[candidate] -= delta
            col = next_col
            if matched[col] == 0:
                break
        while col:
            next_col = previous[col]
            matched[col] = matched[next_col]
            col = next_col
    assigned = [columns] * n
    for col, row in enumerate(matched):
        if row:
            assigned[row - 1] = col - 1
    return assigned


def box_continuity(truth, previous, current, track_id):
    """Evidence of a track box jumping toward a distinct GT center, not proof of identity."""
    old, new = previous.get(track_id), current.get(track_id)
    if not old or not new:
        return False
    def center(box):
        return box["x"] + box["w"] / 2, box["y"] + box["h"] / 2
    from math import hypot
    old_center, new_center = center(old), center(new)
    displacement = hypot(new_center[0] - old_center[0], new_center[1] - old_center[1])
    if displacement <= 0:
        return False
    distinct = [box for box in truth.values() if overlap(box, old) < 0.5 and
                overlap(box, new) > 0.5]
    return bool(distinct) and displacement >= max(old["w"], new["w"]) / 2


def _clip(box, camera):
    left = max(box["x"], camera["offset_x"])
    top = max(box["y"], camera["offset_y"])
    right = min(box["x"] + box["w"], camera["offset_x"] + camera["width"])
    bottom = min(box["y"] + box["h"], camera["offset_y"] + camera["height"])
    if right <= left or bottom <= top:
        return None
    return {"x": left, "y": top, "w": right - left, "h": bottom - top}


def _replay_evidence(frames, replay):
    with Path(replay).open() as source:
        header = json.loads(next(source))
        cameras = header["geometry"]["cameras"]
        for frame, line in zip(frames, source, strict=True):
            row = json.loads(line)
            if (row["pair_id"], row["sensor_timestamp_ns"]) != (frame["pair_id"], frame["timestamp"]):
                raise ValueError("GT/replay pair ID or timestamp differs")
            misses = {}
            for camera in cameras:
                offset_x, offset_y = camera["offset_x"], camera["offset_y"]
                visible = {identity: clipped for identity, box in frame["gt"].items()
                           if (clipped := _clip(box, camera)) is not None}
                detections = [{"id": index, "box": {**detection["box"],
                               "x": detection["box"]["x"] + offset_x,
                               "y": detection["box"]["y"] + offset_y}}
                              for index, detection in enumerate(row["detections"])
                              if detection["class"] == "person" and detection["camera"] == camera["id"]]
                matches = _frame_matches(visible, detections)
                for identity in visible:
                    misses.setdefault(identity, []).append(matches[identity] is None)
            frame["rf_miss"] = {identity: all(views) for identity, views in misses.items()}


def _crowded_episodes(frames, rows):
    identities = sorted({identity for frame in frames for identity in frame["gt"]})
    episodes = {str(identity): [] for identity in identities}
    counts = Counter()
    for identity in identities:
        previous = None
        for index, (frame, row) in enumerate(zip(frames, rows)):
            track = row["matches"].get(identity)
            state = ("gt_not_visible" if identity not in frame["gt"] else
                     "matched" if track is not None else "absent_output_match")
            entries = episodes[str(identity)]
            if entries and entries[-1]["state"] == state and entries[-1]["track_id"] == track:
                entries[-1]["end_sample"] = index
                entries[-1]["end_pair_id"] = frame["pair_id"]
            else:
                entries.append({"state": state, "track_id": track, "start_sample": index,
                                "end_sample": index, "start_pair_id": frame["pair_id"],
                                "end_pair_id": frame["pair_id"]})
            if track is None:
                continue
            if previous is not None:
                start, old_track = previous
                span = frames[start:index + 1]
                crowded = any(identity in item["gt"] and any(
                    other != identity and overlap(item["gt"][identity], box) > 0.1
                    for other, box in item["gt"].items()) for item in span)
                streak = 0
                missing = False
                for item in frames[start + 1:index]:
                    streak = streak + 1 if item.get("rf_miss", {}).get(identity) is True else 0
                    missing |= streak >= 2
                if crowded:
                    counts["overlap_transitions"] += 1
                if missing:
                    counts["miss_transitions"] += 1
                if crowded or missing:
                    counts["crowded_gap_transitions"] += 1
                    counts["crowded_gap_switches"] += track != old_track
            previous = (index, track)
    denominator = counts["crowded_gap_transitions"]
    return {"episodes": episodes,
            "crowded_gap_switches": counts["crowded_gap_switches"],
            "crowded_gap_transitions": denominator,
            "crowded_gap_switches_per_1000": 1000 * counts["crowded_gap_switches"] / denominator
            if denominator else None,
            "overlap_transitions": counts["overlap_transitions"],
            "miss_transitions": counts["miss_transitions"]}


def analyze(audit, truth, replay=None):
    trace = audit["trace"]
    frames = [{"pair_id": row["pair_id"], "tracks": row["tracks"]} for row in trace]
    with Path(truth).open() as source:
        next(source)
        ground = [json.loads(line) for line in source]
    if len(ground) != len(frames):
        raise ValueError("GT/audit sample count differs")
    for index, (frame, row) in enumerate(zip(frames, ground)):
        if (row["pair_id"] != frame["pair_id"] or
                (index and row["pair_id"] <= frames[index - 1]["pair_id"])):
            raise ValueError("GT/audit pair ID differs or is not increasing")
        frame["timestamp"] = row["sensor_timestamp_ns"]
        frame["gt"] = {p["id"]: {"x": p["box"]["x"] * SCALE,
                                  "y": p["box"]["y"] * 2,
                                  "w": p["box"]["w"] * SCALE,
                                  "h": p["box"]["h"] * 2} for p in row["persons"]}
        if index and frame["timestamp"] <= frames[index - 1]["timestamp"]:
            raise ValueError("GT timestamps are not increasing")
        if replay is not None and "sensor_timestamp_ns" not in trace[index]:
            raise ValueError("audit timestamp missing for replay-backed metric")
        if "sensor_timestamp_ns" in trace[index] and trace[index]["sensor_timestamp_ns"] != frame["timestamp"]:
            raise ValueError("GT/audit timestamp differs")
    if replay is not None:
        _replay_evidence(frames, replay)
    rows = []
    previous_tracks = None
    discontinuities = 0
    switch_events = {(e["pair_id"], e["track_id"]) for e in audit["events"]}
    switch_discontinuities = 0
    for frame in frames:
        persons, tracks = frame["gt"], frame["tracks"]
        matches = _frame_matches(persons, tracks)
        indexed_tracks = {track["id"]: track["box"] for track in tracks}
        if previous_tracks is not None:
            for identity in indexed_tracks:
                if box_continuity(persons, previous_tracks, indexed_tracks, identity):
                    discontinuities += 1
                    switch_discontinuities += (frame["pair_id"], identity) in switch_events
        previous_tracks = indexed_tracks
        rows.append({"pair_id": frame["pair_id"], "matches": matches,
                     "predicted_count": len(tracks)})
    result = summarize_matches(rows)
    result["track_box_discontinuities"] = discontinuities
    result["switches_with_new_track_box_discontinuity"] = switch_discontinuities
    if replay is not None:
        result.update(_crowded_episodes(frames, rows))
    else:
        result.update({"crowded_gap_switches_per_1000": None,
                       "crowded_gap_unavailable": "RF replay not supplied"})
    if result["switches"] != audit["full"]["id_switches"]:
        raise ValueError("independent match timeline disagrees with evaluator")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audit", type=Path)
    parser.add_argument("truth", type=Path)
    parser.add_argument("replay", type=Path, nargs="?")
    args = parser.parse_args()
    if any(not path.resolve().is_relative_to(DATA_ROOT) for path in (args.audit, args.truth, args.replay)
           if path is not None):
        parser.error(f"paths must be under {DATA_ROOT}")
    print(json.dumps(analyze(json.loads(args.audit.read_text()), args.truth, args.replay), indent=2))


if __name__ == "__main__":
    main()
