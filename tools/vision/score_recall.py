"""Score complete 60-second RF CPU replays; keep large evidence outside Git."""

import argparse
import json
from pathlib import Path
import subprocess
import sys

from identity_audit import analyze
from replays import filter_rf_threshold

REPO = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="external replay root containing replays-v2/ and detector-recall/")
    parser.add_argument("clip", choices=("117093", "118575"))
    parser.add_argument("tiles", type=int, choices=(1, 2, 3))
    parser.add_argument("resolution", type=int, choices=(512, 640, 768))
    args = parser.parse_args()
    root = args.root.resolve()
    evidence = root / "detector-recall"
    variant = f"rf-tiled{args.tiles}" if args.tiles > 1 else "rf"
    stem = f"{args.clip}-{variant}"
    window = "f0-n900-r15hz"
    base = evidence / f"{stem}-th0.20-res{args.resolution}-{window}-schema-v2.jsonl"
    with base.open() as source:
        if sum(1 for _ in source) != 901:
            parser.error(f"incomplete replay: {base}")
    truth = root / "replays-v2" / f"{args.clip}-gt-{window}.jsonl"
    image = ("ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler@" +
             (REPO / "compiler-image/DIGEST").read_text().strip())
    results = []
    for threshold in (0.20, 0.25, 0.35):
        prefix = f"{stem}-th{threshold:.2f}-res{args.resolution}-{window}"
        replay = evidence / f"{prefix}-schema-v2.jsonl"
        if threshold != 0.20:
            filter_rf_threshold(base, replay, threshold)
        noise = evidence / f"{prefix}.noise.json"
        subprocess.run([sys.executable, str(REPO / "tools/vision/rf_noise.py"), "--gt", str(truth),
                        "--rf", str(replay), "--clip", args.clip, "--output", str(noise),
                        "--evidence-root", str(evidence / f"{prefix}-unmatched")], check=True)
        stamped = evidence / f"{prefix}-jitter.jsonl"
        subprocess.run([sys.executable, str(REPO / "tools/vision/rf_jitter.py"), str(replay),
                        str(truth), str(stamped)], check=True)
        audit = evidence / f"{prefix}.audit.json"
        subprocess.run(["docker", "run", "--rm", "--user", "root", "-v", f"{REPO}:{REPO}",
                        "-v", f"{root}:{root}", "-w", str(REPO), "-e", "QEMU_LD_PREFIX=/l4t/targetfs",
                        image, str(REPO / "build/test/bin/sst_vision_seam_audit"), str(stamped),
                        str(truth), "split", str(audit)], check=True)
        profile = json.loads(noise.read_text())
        score = json.loads(audit.read_text())
        identity = analyze(score, truth)
        with stamped.open() as source:
            jitter = json.loads(next(source))["params"]["jitter_px"]
        results.append({"clip": args.clip, "tiles": args.tiles, "threshold": threshold,
                        "resolution": args.resolution, "jitter_px": jitter,
                        "cameras": {camera: {"matched": data["matched"], "gt": data["gt"],
                                             "recall": data["matched"] / data["gt"],
                                             "unmatched": data["unmatched"]["count"],
                                             "miss_burst_p95": data["miss_bursts"]["p95"]}
                                    for camera, data in profile["cameras"].items()},
                        "tracker": {**score["full"], "idf1": identity["idf1"]}})
    output = evidence / f"{stem}-res{args.resolution}.summary.json"
    output.write_text(json.dumps(results, indent=2) + "\n")
    print(output)


if __name__ == "__main__":
    main()
