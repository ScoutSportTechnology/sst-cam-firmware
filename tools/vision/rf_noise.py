"""Offline GT/RF detector calibration; GT identities never enter detector replays."""
import argparse
from collections import Counter, defaultdict
import json
import math
import os
from pathlib import Path
import statistics

from identity_audit import _max_score_assignment
from replays import camera_detections
from seam_cause import overlap


def percentile(values, fraction):
    if not values:
        return None
    ordered = sorted(values)
    position = fraction * (len(ordered) - 1)
    low = int(position)
    return ordered[low] * (1 - position + low) + ordered[min(low + 1, len(ordered) - 1)] * (position - low)


def summary(values):
    return {'n': len(values), 'mean': statistics.mean(values) if values else None,
            'std': statistics.pstdev(values) if values else None,
            'median': percentile(values, .5), 'p95': percentile(values, .95)}


def center(box):
    return box['x'] + box['w'] / 2, box['y'] + box['h'] / 2


def size(box):
    return '<60' if box['h'] < 60 else '60-120' if box['h'] < 120 else '>=120'


def residual_summary(values, pairs):
    result = summary(values)
    result['p95_abs'] = percentile([abs(value) for value in values], .95)
    if len(pairs) < 2:
        result['lag1_ar'] = result['lag1_correlation'] = None
    else:
        xs, ys = zip(*pairs)
        mx, my = statistics.mean(xs), statistics.mean(ys)
        xx = sum((x - mx) ** 2 for x in xs)
        yy = sum((y - my) ** 2 for y in ys)
        xy = sum((x - mx) * (y - my) for x, y in pairs)
        result['lag1_ar'] = xy / xx if xx else None
        result['lag1_correlation'] = xy / math.sqrt(xx * yy) if xx and yy else None
    result['lag1_pairs'] = len(pairs)
    return result


def match_frame(gt, detections):
    n = len(gt)
    # Cardinality dominates IoU; one dummy per GT makes missed detections explicit.
    scores = [[n + 1 + iou if (iou := overlap(g['box'], d['box'])) > .5 else 0
               for d in detections] + [0] * n for g in gt]
    assigned = _max_score_assignment(scores) if n else []
    return {i: j for i, j in enumerate(assigned)
            if j < len(detections) and scores[i][j] > 0}


def measure(gt_rows, rf_rows, gt_header, rf_header, clip, evidence_root):
    """Return serializable per-camera calibration; write unmatched samples outside repo."""
    if not clip or any(char not in 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-' for char in clip):
        raise ValueError('clip must be a filename-safe token')
    if len(gt_rows) != len(rf_rows):
        raise ValueError('GT/RF frame counts differ')
    if gt_header['frame_width'] != 4096 or gt_header['frame_height'] != 1080:
        raise ValueError('unexpected GT panorama geometry')
    expected_cameras = [{'id': camera, 'width': 3840, 'height': 2160}
                        for camera in (0, 1)]
    geometry = rf_header.get('geometry', {})
    if (not isinstance(geometry, dict) or
            any(any(actual.get(key) != value for key, value in expected.items())
                for actual, expected in zip(rf_header['cameras'], expected_cameras, strict=True)) or
            geometry.get('width') != 7500 or geometry.get('height') != 2160 or
            any(any(actual.get(key) != value for key, value in expected.items())
                for actual, expected in zip(geometry.get('cameras', []),
                    [{**camera, 'offset_x': offset, 'offset_y': 0}
                     for camera, offset in zip(expected_cameras, (0, 3660))], strict=True))):
        raise ValueError('RF geometry differs from GT camera projection')
    evidence_root = Path(evidence_root)
    evidence_root.mkdir(parents=True, exist_ok=True)
    result = {'schema_version': 1, 'clip': clip,
              'declared_jitter_px': rf_header.get('params', {}).get('jitter_px'),
              'sampling': {'frames': len(gt_rows), 'pair_ids': [row['pair_id'] for row in gt_rows],
              'source_fps': gt_header['fps'], 'sampled_fps': 15},
              'matching': {'iou_gt': .5, 'assignment': 'maximum-cardinality then maximum-IoU per frame/camera',
                           'size': 'clipped GT box height in camera pixels: <60, 60-120, >=120',
                           'crowded': 'another visible GT center within 1.5 * max(GT heights)'},
              'cameras': {}}
    for camera in (0, 1):
        strata = defaultdict(lambda: defaultdict(lambda: {'gt': 0, 'hit': 0, 'transitions': Counter()}))
        pooled = Counter()
        residuals = defaultdict(list)
        pairs = defaultdict(list)
        confidence = []
        history = {}
        miss_active = {}
        bursts = []
        extra_counts = []
        extra_regions = Counter()
        extra_gt_iou = Counter()
        extra_h = []
        extra_confidence = []
        previous_extra = []
        persistence = []
        sample_path = f'{clip}-cam{camera}-unmatched-persons.jsonl'
        with (evidence_root / sample_path).open('w') as stream:
            for index, (ground, rf) in enumerate(zip(gt_rows, rf_rows)):
                if (ground['pair_id'] != rf['pair_id'] or
                        ground.get('sensor_timestamp_ns') != rf.get('sensor_timestamp_ns')):
                    raise ValueError(f'GT/RF pair ID or timestamp differs at sample {index}')
                gt = [{'id': g['id'], 'box': local['box']}
                      for g in ground['persons']
                      if (local := camera_detections(g['box'], camera)) is not None]
                detections = [d for d in rf['detections']
                              if d['camera'] == camera and d['class'] == 'person']
                matched = match_frame(gt, detections)
                visible = set()
                for i, g in enumerate(gt):
                    identity = g['id']
                    visible.add(identity)
                    box = g['box']
                    cx, cy = center(box)
                    crowded = any(other is not g and math.dist((cx, cy), center(other['box']))
                                  < 1.5 * max(box['h'], other['box']['h']) for other in gt)
                    size_key, crowd_key = size(box), 'crowded' if crowded else 'isolated'
                    group = strata[size_key][crowd_key]
                    hit = i in matched
                    group['gt'] += 1
                    group['hit'] += hit
                    if identity in history and history[identity][0] == index - 1:
                        _, old_size, old_crowd, old_hit, old_vals = history[identity]
                        transition = ('hit_' if old_hit else 'miss_') + ('hit' if hit else 'miss')
                        pooled[transition] += 1
                        if old_size == size_key and old_crowd == crowd_key:
                            group['transitions'][transition] += 1
                        if old_hit and hit:
                            for axis, value in old_vals.items():
                                pairs[axis].append((value, None))  # fill from current value below
                    if hit:
                        detected = detections[matched[i]]
                        db = detected['box']
                        dcx, dcy = center(db)
                        vals = {'center_x_px': dcx - cx, 'center_y_px': dcy - cy,
                                'log_width': math.log(db['w'] / box['w']),
                                'log_height': math.log(db['h'] / box['h'])}
                        for axis, value in vals.items():
                            residuals[axis].append(value)
                            if identity in history and history[identity][0] == index - 1 and history[identity][3]:
                                pairs[axis][-1] = (pairs[axis][-1][0], value)
                        confidence.append(detected['confidence'])
                        if identity in miss_active:
                            bursts.append(miss_active.pop(identity)[1])
                    else:
                        vals = {}
                        last, length = miss_active.get(identity, (index - 1, 0))
                        if last != index - 1:
                            bursts.append(length)
                            length = 0
                        miss_active[identity] = (index, length + 1)
                    history[identity] = (index, size_key, crowd_key, hit, vals)
                for identity in set(history) - visible:
                    history.pop(identity)
                    if identity in miss_active:
                        bursts.append(miss_active.pop(identity)[1])
                extra = [d for j, d in enumerate(detections) if j not in matched.values()]
                extra_counts.append(len(extra))
                for detected in extra:
                    box = detected['box']
                    x, y = center(box)
                    extra_regions['left_<180' if x < 180 else 'right_<180' if x > 3660 else 'interior'] += 1
                    extra_regions['top_<540' if y < 540 else 'middle_540-1350' if y < 1350 else 'bottom_>=1350'] += 1
                    extra_h.append(box['h'])
                    extra_confidence.append(detected['confidence'])
                    best = max((overlap(box, g['box']) for g in gt), default=0)
                    extra_gt_iou['zero' if best == 0 else '0-.1' if best < .1 else '.1-.5' if best <= .5 else '>.5'] += 1
                    stream.write(json.dumps({'pair_id': ground['pair_id'], 'box': box,
                                             'confidence': detected['confidence']}) + '\n')
                scores = [[1 + v if (v := overlap(old['box'], new['box'])) >= .3 else 0
                           for new in extra] + [0] * len(previous_extra)
                          for old, _ in previous_extra]
                assignment = _max_score_assignment(scores) if scores else []
                used = set()
                following = []
                for j, chosen in enumerate(assignment):
                    if chosen < len(extra) and scores[j][chosen]:
                        used.add(chosen)
                        following.append((extra[chosen], previous_extra[j][1] + 1))
                    else:
                        persistence.append(previous_extra[j][1])
                following.extend((d, 1) for j, d in enumerate(extra) if j not in used)
                previous_extra = following
        bursts.extend(length for _, length in miss_active.values())
        persistence.extend(length for _, length in previous_extra)
        def burst_summary(lengths):
            return {'runs': len(lengths), 'median': percentile(lengths, .5),
                    'p95': percentile(lengths, .95), 'max': max(lengths, default=0),
                    'lengths': dict(sorted(Counter(str(n) if n < 8 else '>=8' for n in lengths).items()))}
        formatted = {}
        for size_key, crowds in strata.items():
            formatted[size_key] = {}
            for crowd_key, entry in crowds.items():
                transitions = entry['transitions']
                hit_prev = transitions['hit_hit'] + transitions['hit_miss']
                miss_prev = transitions['miss_hit'] + transitions['miss_miss']
                formatted[size_key][crowd_key] = {
                    'gt': entry['gt'], 'hit': entry['hit'],
                    'miss_markov': {'transitions': {key: transitions[key] for key in
                                     ('hit_hit', 'hit_miss', 'miss_hit', 'miss_miss')},
                                    'p_miss_given_hit': transitions['hit_miss'] / hit_prev if hit_prev else None,
                                    'p_miss_given_miss': transitions['miss_miss'] / miss_prev if miss_prev else None}}
        hits = len(confidence)
        pooled_hit = pooled['hit_hit'] + pooled['hit_miss']
        pooled_miss = pooled['miss_hit'] + pooled['miss_miss']
        result['cameras'][str(camera)] = {
            'miss_markov': {'transitions': {key: pooled[key] for key in
                            ('hit_hit', 'hit_miss', 'miss_hit', 'miss_miss')},
                            'p_miss_given_hit': pooled['hit_miss'] / pooled_hit if pooled_hit else None,
                            'p_miss_given_miss': pooled['miss_miss'] / pooled_miss if pooled_miss else None},
            'gt': sum(e['gt'] for crowds in formatted.values() for e in crowds.values()),
            'matched': hits, 'strata': formatted, 'miss_bursts': burst_summary(bursts),
            'residuals': {axis: residual_summary(residuals[axis], pairs[axis])
                          for axis in ('center_x_px', 'center_y_px', 'log_width', 'log_height')},
            'matched_confidence': summary(confidence),
            'unmatched': {'count': sum(extra_counts), 'mean_per_frame': statistics.mean(extra_counts) if extra_counts else None,
                          'count_per_frame': summary(extra_counts), 'regions': dict(extra_regions),
                          'nearest_gt_iou': dict(extra_gt_iou), 'height_px': summary(extra_h),
                          'confidence': summary(extra_confidence), 'persistence': burst_summary(persistence),
                          'samples_path': sample_path,
                          'sample_format': 'JSONL {pair_id,box:{x,y,w,h},confidence} in camera coordinates'}}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gt', type=Path, required=True)
    parser.add_argument('--rf', type=Path, required=True)
    parser.add_argument('--clip', required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--evidence-root', type=Path, required=True)
    args = parser.parse_args()
    def read(path):
        with path.open() as stream:
            return json.loads(next(stream)), [json.loads(line) for line in stream]
    gt_header, gt = read(args.gt)
    rf_header, rf = read(args.rf)
    profile = measure(gt, rf, gt_header, rf_header, args.clip, args.evidence_root)
    profile['evidence_dir'] = os.path.relpath(args.evidence_root.resolve(), args.output.parent.resolve())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(profile, indent=2, sort_keys=True) + '\n')


if __name__ == '__main__':
    main()
