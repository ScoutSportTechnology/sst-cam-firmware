"""Diagnostic-only RF switch buckets from preserved audit traces; not causal labels."""

import collections
import json
import pathlib

from identity_audit import _frame_matches
from seam_cause import overlap

ROOT = pathlib.Path('/root/setup/vision-p2-tracker/replays-v2')
OUT = pathlib.Path('/root/setup/vision-p2-tracker/rf-noise')
SCALE = 7500/4096

def read(tag):
    audit = json.loads((OUT/f'{tag}-rf-jitter-t04.audit.json').read_text())
    gt, detections = {}, {}
    with (ROOT/f'{tag}-gt-f0-n900-r15hz.jsonl').open() as stream:
        next(stream)
        for line in stream:
            row = json.loads(line)
            gt[row['pair_id']] = {p['id']: {k:v*(SCALE if k in ('x','w') else 2) for k,v in p['box'].items()} for p in row['persons']}
    with (ROOT/f'{tag}-rf-jitter-f0-n900-r15hz-schema-v2.jsonl').open() as stream:
        next(stream)
        for line in stream:
            row = json.loads(line)
            detections[row['pair_id']] = [{'id':i,'camera':d['camera'],'box':{**d['box'],'x':d['box']['x']+(3660 if d['camera']==1 else 0)}} for i,d in enumerate(row['detections']) if d['class']=='person']
    return audit, gt, detections

for tag in ('117093','118575'):
    audit, gt, det = read(tag)
    by_pair = collections.defaultdict(list)
    for event in audit['events']: by_pair[event['pair_id']].append(event)
    trace = {row['pair_id']:{track['id']:track['box'] for track in row['tracks']} for row in audit['trace']}
    ids = {pair:_frame_matches(gt[pair],det[pair]) for pair in gt}
    all_pairs=list(gt)
    assert len(all_pairs)==900
    categories = collections.Counter()
    samples = collections.defaultdict(list)
    stats = collections.defaultdict(list)
    for event in audit['events']:
        pair=event['pair_id']; pid=event['gt_id']; previous=event['previous_pair_id']; old=event['previous_track_id']; new=event['track_id']
        box=gt[pair][pid]; old_live=old in trace[pair]
        # Fully missing RF observation over consecutive sampled frames immediately preceding switch;
        # the GT remains present, and there are no other IoU>0.5 detections for it.
        missing=0
        for tick in reversed([p for p in all_pairs if p<pair]):
            if pid in gt[tick] and ids[tick][pid] is None:
                missing+=1
            else: break
        # Distinct GT occupants at current time, not itself a proof of tracker error.
        competing=[identity for identity,other in gt[pair].items() if identity!=pid and overlap(box,other)>0.1]
        reciprocal=any(o['gt_id']!=pid and o['previous_track_id']==new and o['track_id']==old and overlap(box,gt[pair][o['gt_id']])>0 for o in by_pair[pair])
        # Track was earlier placed on a GT-free detection; nearby in time before switch.
        # Purely geometric provenance; track may have been prediction at that tick.
        fp_origin=False
        for tick in reversed([p for p in all_pairs if pair-20 <= p < pair]):
            other=trace[tick].get(new)
            if other is not None and all(overlap(other,g)<0.1 for g in gt[tick].values()):
                fp_origin=True
                break
        cameras={d['camera'] for d in det[pair] if overlap(box,d['box'])>.5}
        seam=eve_seam=event['location']=='seam'
        if reciprocal: category='reciprocal overlapping GT swap'
        elif seam: category='seam-zone switch (cause unresolved)'
        elif missing>=2: category='detector miss streak immediately preceding'
        elif fp_origin: category='GT-free recent track location (FP-like)'
        elif competing: category='nonreciprocal close-player ambiguity'
        elif event['new_id_first_output_pair']==pair:category='newly output track, origin unknown'
        elif not old_live:category='old output track absent, provenance unknown'
        else:category='unresolved/mixed'
        categories[category]+=1
        if len(samples[category])<12:samples[category].append((pair,pid,old,new,'miss='+str(missing),'gap='+str(pair-previous),'cameras='+str(sorted(cameras))))
        stats[category].append((pair-previous,missing,len(competing),len(cameras)))
    print('\n',tag,'total',sum(categories.values()),'vs',audit['full']['id_switches'])
    for c,n in categories.items():print(c,n,'examples',samples[c][:8])
    print('detector total matched',sum(v is not None for row in ids.values() for v in row.values()),'GT instances',sum(map(len,gt.values())),'RF det count',sum(map(len,det.values())))
