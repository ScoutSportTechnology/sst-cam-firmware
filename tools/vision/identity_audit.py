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
    for row in rows:
        pair = row["pair_id"]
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
    reverted_lengths = []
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
                reverted_lengths.append(elapsed)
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
            "reverted_lengths": reverted_lengths,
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


def analyze(audit, truth):
    frames = {}
    for row in audit["trace"]:
        frames[row["pair_id"]] = {"pair_id": row["pair_id"],
                                  "tracks": row["tracks"]}
    with Path(truth).open() as source:
        next(source)
        for line in source:
            row = json.loads(line)
            frame = frames[row["pair_id"]]
            frame["gt"] = {p["id"]: {"x": p["box"]["x"] * SCALE,
                                      "y": p["box"]["y"] * 2,
                                      "w": p["box"]["w"] * SCALE,
                                      "h": p["box"]["h"] * 2} for p in row["persons"]}
    rows = []
    previous_tracks = None
    discontinuities = 0
    switch_events = {(e["pair_id"], e["track_id"]) for e in audit["events"]}
    switch_discontinuities = 0
    for frame in frames.values():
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
    if result["switches"] != audit["full"]["id_switches"]:
        raise ValueError("independent match timeline disagrees with evaluator")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audit", type=Path)
    parser.add_argument("truth", type=Path)
    args = parser.parse_args()
    if any(not path.resolve().is_relative_to(DATA_ROOT) for path in (args.audit, args.truth)):
        parser.error(f"paths must be under {DATA_ROOT}")
    print(json.dumps(analyze(json.loads(args.audit.read_text()), args.truth), indent=2))


if __name__ == "__main__":
    main()
