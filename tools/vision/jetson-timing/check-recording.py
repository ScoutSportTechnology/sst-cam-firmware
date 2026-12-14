#!/usr/bin/env python3
"""Fail closed on missing detector metrics or unplayable/too-short HIL MP4."""
import json
import subprocess
import sys
from pathlib import Path


def check(log, mp4, seconds):
    text = Path(log).read_text()
    lines = [line for line in text.splitlines() if line.startswith('detector_final ')]
    if len(lines) != 1:
        raise ValueError('exactly one detector_final line required')
    fields = dict(part.split('=', 1) for part in lines[0].split()[1:])
    paired = int(fields['paired'])
    results = int(fields['results'])
    detections = int(fields['detections'])
    elapsed = float(fields['elapsed_s'])
    hz = float(fields['hz'])
    half_rate = paired / (2 * elapsed)
    if (elapsed < seconds or results == 0 or detections == 0 or paired == 0 or
            int(fields['recorded']) == 0 or fields['recording_ok'] != '1' or
            fields['recording_file'] != str(mp4)):
        raise ValueError('recording/detector run incomplete')
    if seconds >= 600 and hz < 14.5 and hz < .97 * half_rate:
        raise ValueError(f'detector rate {hz:.3f} below 14.5 Hz and 97% of half pair rate')
    if (float(fields['latency_p99_ms']) >= 66.7 or int(fields['capture_ring_dropped']) != 0 or
            (seconds >= 600 and int(fields['capture_pair_dropped']) > 1)):
        raise ValueError('latency or capture drops exceed approved detector gate')
    if not mp4.is_file() or mp4.stat().st_size < 65536:
        raise ValueError('recording missing or too small')
    data = json.loads(subprocess.check_output([
        'ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
        'stream=codec_name,width,height,nb_frames:format=duration', '-of', 'json', str(mp4)]))
    streams = data.get('streams', [])
    if len(streams) != 1 or streams[0].get('codec_name') != 'h264' or (
            streams[0].get('width'), streams[0].get('height')) != (1920, 1080):
        raise ValueError('recording lacks a 1080p H.264 video stream')
    duration = float(data['format']['duration'])
    if duration < seconds * .9 or int(streams[0].get('nb_frames', '0')) < seconds * 20:
        raise ValueError('recording duration or frame count too low')
    subprocess.run(['ffmpeg', '-v', 'error', '-xerror', '-i', str(mp4), '-f', 'null', '-'],
                   stdout=subprocess.DEVNULL, check=True)
    frames = int(streams[0]['nb_frames'])
    print(f'PASS elapsed={elapsed:.2f}s pairs={paired} results={results} hz={hz:.3f} '
          f'p99={fields["latency_p99_ms"]}ms '
          f'ring_dropped={fields["capture_ring_dropped"]} '
          f'pair_dropped={fields["capture_pair_dropped"]} '
          f'record={duration:.2f}s frames={frames} fps={frames / duration:.2f}')


if __name__ == '__main__':
    try:
        check(Path(sys.argv[1]), Path(sys.argv[2]), int(sys.argv[3]))
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f'FAIL: {error}')
