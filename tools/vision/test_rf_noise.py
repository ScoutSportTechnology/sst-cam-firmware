"""Hand-built GT/RF calibration contracts, independent of source replays."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from rf_noise import measure


def person(identity, x, y=100, w=100, h=40):
    return {'id': identity, 'box': {'x': x, 'y': y, 'w': w, 'h': h}}


def detection(camera, x, y=200, w=183.10546875, h=80, confidence=.8):
    return {'camera': camera, 'class': 'person', 'box': {'x': x, 'y': y, 'w': w, 'h': h},
            'confidence': confidence}


def rf_header():
    return {'cameras': [{'id': c, 'width': 3840, 'height': 2160}
                        for c in (0, 1)],
            'geometry': {'width': 7500, 'height': 2160,
                         'cameras': [{'id': c, 'width': 3840, 'height': 2160,
                                      'offset_x': offset, 'offset_y': 0}
                                     for c, offset in ((0, 0), (1, 3660))]}}


class RfNoiseTest(unittest.TestCase):
    def test_one_to_one_and_conditional_miss_transitions(self):
        # 100 panorama px -> 183.105 camera px; A is present, absent twice, present.
        gt = [{'pair_id': i, 'persons': [person(1, 0)]} for i in range(4)]
        rf = [{'pair_id': i, 'detections': detections} for i, detections in enumerate([
            [detection(0, 0), detection(0, 0, confidence=.4), detection(0, 1000)],
            [detection(0, 1000)], [], [detection(0, 0, confidence=.6)]])]
        with tempfile.TemporaryDirectory() as directory:
            profile = measure(gt, rf, {'frame_width':4096,'frame_height':1080,'fps':25},
                              {**rf_header(), 'params': {'jitter_px': 9.3}},
                              'fixture', Path(directory))
            cam=profile['cameras']['0']
            stratum=cam['strata']['60-120']['isolated']
            self.assertEqual((stratum['gt'],stratum['hit']), (4,2))
            self.assertEqual(stratum['miss_markov']['transitions'], {'hit_hit':0,'hit_miss':1,'miss_hit':1,'miss_miss':1})
            self.assertEqual(stratum['miss_markov']['p_miss_given_hit'],1)
            self.assertEqual(stratum['miss_markov']['p_miss_given_miss'],.5)
            self.assertEqual(cam['miss_markov']['p_miss_given_hit'],1)
            self.assertEqual(cam['miss_markov']['p_miss_given_miss'],.5)
            self.assertEqual(profile['declared_jitter_px'],9.3)
            self.assertEqual(cam['unmatched']['count'],3)  # duplicate + two distant boxes
            self.assertEqual(cam['unmatched']['mean_per_frame'],.75)
            self.assertEqual(cam['miss_bursts']['lengths']['2'],1)
            self.assertEqual(cam['matched_confidence']['n'],2)
            self.assertEqual(cam['residuals']['center_x_px']['n'],2)
            self.assertEqual(profile['cameras']['1']['gt'],0)
            sample=Path(directory)/cam['unmatched']['samples_path']
            self.assertEqual(len(sample.read_text().splitlines()),3)
            self.assertTrue(all('id' not in item for item in map(json.loads,sample.read_text().splitlines())))

    def test_clip_cannot_escape_evidence_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / 'evidence'
            gt = [{'pair_id': 0, 'persons': []}]
            rf = [{'pair_id': 0, 'detections': []}]
            with self.assertRaises(ValueError):
                measure(gt, rf, {'frame_width': 4096, 'frame_height': 1080, 'fps': 25},
                        rf_header(), '../../outside', root)
            self.assertFalse((Path(directory) / 'outside-cam0-unmatched-persons.jsonl').exists())

    def test_rejects_misaligned_timestamps_and_camera_geometry(self):
        with tempfile.TemporaryDirectory() as directory:
            gt = [{'pair_id': 0, 'sensor_timestamp_ns': 0, 'persons': []}]
            header = {'frame_width': 4096, 'frame_height': 1080, 'fps': 25}
            valid_header = rf_header()
            with self.assertRaises(ValueError):
                measure(gt, [{'pair_id': 0, 'sensor_timestamp_ns': 40_000_000,
                              'detections': []}], header, valid_header, 'fixture',
                        Path(directory))
            bad = json.loads(json.dumps(valid_header))
            bad['geometry']['cameras'][1]['offset_x'] = 3600
            with self.assertRaises(ValueError):
                measure(gt, [{'pair_id': 0, 'sensor_timestamp_ns': 0,
                              'detections': []}], header, bad, 'fixture', Path(directory))

    def test_camera_pooled_transition_includes_size_change(self):
        gt=[{'pair_id':0,'persons':[person(1,0,h=40)]},
            {'pair_id':1,'persons':[person(1,0,h=80)]}]
        rf=[{'pair_id':0,'detections':[detection(0,0,h=80)]},
            {'pair_id':1,'detections':[]}]
        with tempfile.TemporaryDirectory() as directory:
            profile=measure(gt,rf,{'frame_width':4096,'frame_height':1080,'fps':25},
                            rf_header(),'fixture',Path(directory))
            cam=profile['cameras']['0']
            self.assertEqual(cam['miss_markov']['transitions']['hit_miss'],1)
            self.assertEqual(cam['strata']['60-120']['isolated']['miss_markov']['transitions']['hit_miss'],0)

    def test_lag_uses_only_consecutive_matched_samples(self):
        gt=[{'pair_id':i, 'persons':[person(1, 0)]} for i in range(5)]
        rf=[{'pair_id':i, 'detections':[detection(0, x)] if x is not None else []}
            for i,x in enumerate((0, 1, None, 2, 4))]
        with tempfile.TemporaryDirectory() as directory:
            profile=measure(gt,rf,{'frame_width':4096,'frame_height':1080,'fps':25},
                            rf_header(),'fixture',Path(directory))
            axis=profile['cameras']['0']['residuals']['center_x_px']
            self.assertEqual(axis['lag1_pairs'],2)
            self.assertEqual(axis['lag1_ar'],1.5)
            self.assertEqual(axis['lag1_correlation'],1)

    def test_cli_writes_json_profile_and_external_samples(self):
        with tempfile.TemporaryDirectory() as directory:
            directory=Path(directory)
            gt=directory/'gt.jsonl'; rf=directory/'rf.jsonl'; output=directory/'profile.json'
            gt.write_text('\n'.join(map(json.dumps,[
                {'schema_version':1,'frame_width':4096,'frame_height':1080,'fps':25},
                {'pair_id':0,'persons':[person(1, 0)]}])))
            rf.write_text('\n'.join(map(json.dumps,[
                {'schema_version':2, **rf_header()},
                {'pair_id':0,'detections':[detection(0, 0)]}])))
            result=subprocess.run([sys.executable,str(Path(__file__).with_name('rf_noise.py')),
                                   '--gt',str(gt),'--rf',str(rf),'--clip','fixture',
                                   '--output',str(output),'--evidence-root',str(directory/'evidence')],
                                  capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stderr)
            profile=json.loads(output.read_text())
            self.assertEqual(profile['cameras']['0']['matched'],1)
            self.assertEqual(profile['evidence_dir'],'evidence')
            self.assertEqual(profile['cameras']['0']['strata']['60-120']['isolated']['miss_markov']['p_miss_given_hit'],None)
            self.assertTrue((directory/'evidence'/profile['cameras']['0']['unmatched']['samples_path']).exists())


if __name__=='__main__': unittest.main()
