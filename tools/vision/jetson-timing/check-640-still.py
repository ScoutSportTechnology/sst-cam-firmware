#!/usr/bin/env python3
"""Compare Jetson 640 still detections with the same-image ONNX CPU reference."""
import json
import math
import sys
from pathlib import Path


def check(reference, log):
    expected = json.loads(Path(reference).read_text())
    actual = []
    for line in Path(log).read_text().splitlines():
        if not line.startswith('person camera=0 '):
            continue
        fields = dict(part.split('=', 1) for part in line.split()[1:])
        actual.append({key: float(fields[key]) for key in ('x', 'y', 'w', 'h', 'confidence')})
    if not expected or len(actual) != len(expected):
        raise ValueError(f'640 ONNX/Jetson person count differs: {len(expected)} vs {len(actual)}')
    remaining = expected.copy()
    for got in actual:
        closest = min(remaining, key=lambda want: sum(abs(got[key] - want[key])
                                                     for key in ('x', 'y', 'w', 'h')))
        if any(not math.isfinite(got[key]) or abs(got[key] - closest[key]) > 8
               for key in ('x', 'y', 'w', 'h')) or abs(got['confidence'] - closest['confidence']) > .08:
            raise ValueError(f'640 Jetson/ONNX box mismatch: {got} vs {closest}')
        remaining.remove(closest)
    print(f'PASS 640 still ONNX comparison: {len(actual)} person boxes, ≤8px and ≤.08 confidence')


if __name__ == '__main__':
    try:
        check(sys.argv[1], sys.argv[2])
    except (OSError, KeyError, ValueError) as error:
        sys.exit(f'FAIL: {error}')
