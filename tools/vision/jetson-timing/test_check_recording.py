#!/usr/bin/env python3
"""Fast fail-closed checks with a fake ffprobe/ffmpeg boundary, no Jetson."""
import importlib.util
import io
import json
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location('check_recording', Path(__file__).with_name('check-recording.py'))
checker = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(checker)


class CheckRecordingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.mp4 = self.root / 'run.mp4'
        self.mp4.write_bytes(b'x' * 65536)
        self.log = self.root / 'run.log'
        self.probe = json.dumps({'streams': [{'codec_name': 'h264', 'width': 1920,
                                              'height': 1080, 'nb_frames': '14000'}],
                                 'format': {'duration': '600'}}).encode()
        self.fields = {'elapsed_s': '600', 'paired': '18000', 'results': '8700', 'detections': '100',
                       'hz': '14.5', 'latency_p99_ms': '40', 'capture_ring_dropped': '0',
                       'capture_pair_dropped': '1', 'recorded': '14000',
                       'recording_ok': '1', 'recording_file': str(self.mp4)}

    def run_check(self):
        self.log.write_text('detector_final ' + ' '.join(f'{k}={v}' for k, v in self.fields.items()))
        with patch.object(checker.subprocess, 'check_output', return_value=self.probe), \
             patch.object(checker.subprocess, 'run'):
            checker.check(self.log, self.mp4, 600)

    def test_accepts_valid_recording_and_detector_measurement(self):
        self.run_check()

    def test_reports_both_drop_counts_and_encoded_fps(self):
        output = io.StringIO()
        with redirect_stdout(output):
            self.run_check()
        self.assertIn('ring_dropped=0', output.getvalue())
        self.assertIn('pair_dropped=1', output.getvalue())
        self.assertIn('fps=23.33', output.getvalue())

    def test_rejects_missing_detector_results(self):
        self.fields['results'] = '0'
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            self.run_check()

    def test_rejects_zero_live_detections(self):
        self.fields['detections'] = '0'
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            self.run_check()

    def test_rejects_slow_pair_rate(self):
        self.fields['hz'] = '13'
        with self.assertRaisesRegex(ValueError, 'below'):
            self.run_check()

    def test_rejects_corrupt_mp4_even_with_good_detector_rate(self):
        self.probe = json.dumps({'streams': [], 'format': {'duration': '0'}}).encode()
        with self.assertRaisesRegex(ValueError, 'H.264'):
            self.run_check()

    def test_rejects_capture_pair_drops(self):
        self.fields['capture_pair_dropped'] = '2'
        with self.assertRaisesRegex(ValueError, 'drops'):
            self.run_check()


if __name__ == '__main__':
    unittest.main()
