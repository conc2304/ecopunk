#!/usr/bin/env python3
"""How good is the on-device search? Replays it offline on the corpus and compares with the alternatives.

    python3 tools/blob-calibration/validate_online_search.py [--window 15] [--budget 12] [--clips A.mp4 B.mp4] [--jobs 3]

For every clip the runner's --search mode runs the same Search/score code the runtime uses, one trial per loop of the
first WINDOW seconds, then re-scores the winner over the whole clip. The table compares, over the whole clip:
  default  the production default preset (what an uncalibrated clip plays today)
  search   the preset the on-device search settled on
  stored   the hand-tuned/auto-calibrated preset the corpus reference holds for that clip
Scores are blobcal.score (lower is better; 'high' confidence = nothing outside the corpus). Needs the built runner.
"""
import argparse
import json
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blobcal as bc  # noqa: E402


def one(clip, window, budget):
    cmd = [str(bc.RUNNER), "--video", str(bc.MEDIA / clip), "--search", str(bc.REFERENCE), "--activity",
           str(bc.ROOT / "assets/shared/clip-activity/clip-activity.json"), "--window", str(window), "--budget", str(budget)]
    r = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=bc.RUNNER_TIMEOUT_S)
    if r.returncode != 0 or not r.stdout.strip():
        return clip, None, r.stderr.strip()[:200]
    return clip, json.loads(r.stdout)["search"], None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--window", type=float, default=15.0)
    ap.add_argument("--budget", type=int, default=12)
    ap.add_argument("--clips", nargs="*")
    ap.add_argument("--jobs", type=int, default=3)
    a = ap.parse_args()
    if not bc.runner_available():
        sys.exit("error: build sketches/blob-calibration-runner first")
    ref = json.loads(bc.REFERENCE.read_text())
    env = ref["envelope"]
    clips = a.clips or sorted(ref["clips"])
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        results = list(ex.map(lambda c: one(c, a.window, a.budget), clips))
    print("%-28s %6s %-8s | %8s %8s %8s | %s" % ("clip", "trials", "in range", "default", "search", "stored", "search preset"))
    n = better = worse = 0
    inrange = trials = 0
    for clip, s, err in results:
        if s is None:
            print("%-28s FAILED %s" % (clip, err))
            continue
        stored = bc.score(ref["clips"][clip]["summary"], env)[0]
        b = s["best"]
        n += 1
        trials += s["trialCount"]
        inrange += s["bestFullClip"]["inRange"]
        better += s["bestFullClip"]["score"] < s["defaultFullClip"]["score"] - 0.1
        worse += s["bestFullClip"]["score"] > s["defaultFullClip"]["score"] + 0.1
        print("%-28s %6d %-8s | %8.2f %8.2f %8.2f | thr %d dil %d ero %d min %.4f max %.2f  (%s)" % (
            clip, s["trialCount"], "yes" if s["settledInRange"] else "no", s["defaultFullClip"]["score"], s["bestFullClip"]["score"], stored,
            b["threshold"], b["dilateIterations"], b["erodeIterations"], b["minBlobAreaNormalized"], b["maxBlobAreaNormalized"],
            s["bestFullClip"]["confidence"]))
    print("\n%d clips: mean %.1f trials; winner in range over the whole clip: %d; better than default: %d; worse: %d" % (
        n, trials / max(n, 1), inrange, better, worse))


if __name__ == "__main__":
    main()
