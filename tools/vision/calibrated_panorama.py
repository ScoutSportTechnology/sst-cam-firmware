#!/usr/bin/env python3
"""Diagnostic-only one-view projection of calibrated split replay; no GT in output."""
import json
import sys
from pathlib import Path

source, output = map(Path, sys.argv[1:3])
with source.open() as src, output.open('w') as dst:
    header = json.loads(next(src))
    header['params']['ablation'] = 'panorama-control'
    header['schema_version'] = 1
    header.pop('geometry', None)
    header['cameras'][0]['width'] = 7500
    dst.write(json.dumps(header) + '\n')
    for line in src:
        row = json.loads(line)
        # Camera zero first; camera one contributes only non-overlapping observations.
        detections = []
        for det in row['detections']:
            box = det['box'].copy()
            box['x'] += 3660 if det['camera'] == 1 else 0
            projected = {**det, 'camera': 0, 'box': box}
            intersection = lambda a,b: max(0,min(a['x']+a['w'],b['x']+b['w'])-max(a['x'],b['x']))*max(0,min(a['y']+a['h'],b['y']+b['h'])-max(a['y'],b['y']))
            def iou(a,b):
                i=intersection(a,b)
                return i/(a['w']*a['h']+b['w']*b['h']-i) if i else 0
            if det['camera']==1 and any(iou(box, old['box'])>.5 for old in detections):
                continue
            detections.append(projected)
        row['detections'] = detections
        dst.write(json.dumps(row,separators=(',',':')) + '\n')
