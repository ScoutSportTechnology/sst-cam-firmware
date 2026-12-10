#!/usr/bin/env python3
"""Prepare one licensed virtual view and its matching 640 ONNX CPU reference outside Git."""
import json
import sys
from pathlib import Path

import cv2
import numpy as np
import onnxruntime as ort
from PIL import Image
from rfdetr.export._runtime.decode import decode_detections
from rfdetr.export._runtime.preprocess import preprocess_to_nchw


def main(media, onnx, output):
    output.mkdir(parents=True, exist_ok=False)
    cap = cv2.VideoCapture(str(media))
    try:
        if not cap.isOpened():
            raise ValueError('licensed video unavailable')
        ok, panorama = cap.read()
        if not ok:
            raise ValueError('cannot read first video frame')
    finally:
        cap.release()
    # Same virtual cam0 projection as the recall sweep; saved PNG is fed to still CLI.
    transform = np.array([[4096 / 7500, 0, 0], [0, .5, 0]], dtype=np.float32)
    view = cv2.warpAffine(panorama, transform, (3840, 2160),
                          flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
    still = output / 'cam0-640-reference.png'
    if not cv2.imwrite(str(still), view):
        raise ValueError('cannot write licensed still')
    rgb = cv2.cvtColor(view, cv2.COLOR_BGR2RGB)
    tensor = preprocess_to_nchw(Image.fromarray(rgb), 640, 640)[0]
    session = ort.InferenceSession(str(onnx), providers=['CPUExecutionProvider'])
    input_info, = session.get_inputs()
    if input_info.shape != [2, 3, 640, 640]:
        raise ValueError(f'wrong ONNX input {input_info.shape}')
    boxes, logits = session.run(None, {input_info.name: np.stack([tensor, tensor])})
    decoded = decode_detections(boxes[0], logits[0], (3840, 2160), threshold=.5)
    people = []
    for cls, conf, (x1, y1, x2, y2) in zip(decoded.class_id, decoded.confidence, decoded.xyxy):
        if cls == 1:
            people.append({'x': float(x1), 'y': float(y1), 'w': float(x2-x1),
                           'h': float(y2-y1), 'confidence': float(conf)})
    if not people:
        raise ValueError('640 ONNX positive reference has no people')
    (output / '640-onnx-reference.json').write_text(json.dumps(people))
    print(f'640 still reference: {len(people)} people; {still}')


if __name__ == '__main__':
    main(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]))
