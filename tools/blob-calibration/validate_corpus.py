#!/usr/bin/env python3
"""Validation: calibrate every reference clip and compare with its hand-tuned preset.

    python3 tools/blob-calibration/validate_corpus.py --report /path/validation.json [--clips A.mp4,B.mp4]

For each clip the envelope is rebuilt WITHOUT that clip (leave-one-out), so a clip's own preset
never shapes the target it is judged against. Reported per clip: score and out-of-envelope
metrics for the hand-tuned preset, the auto-calibrated settings, and the production defaults.
This is the first half of the validation plan; the second half (looking at the output) is a
human step - see README "Validation".
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blobcal as bc  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--report", required=True)
    ap.add_argument("--clips", help="comma separated subset of file names")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args()
    ref = bc.load_reference()
    names = args.clips.split(",") if args.clips else sorted(ref["clips"])
    all_sums = {n: c["summary"] for n, c in ref["clips"].items()}
    out = {"referenceRevision": ref["revision"], "calibrationVersion": bc.CALIBRATION_VERSION, "seed": args.seed, "clips": {}}
    for n in names:
        env = bc.build_envelope({k: v for k, v in all_sums.items() if k != n})
        res = bc.calibrate(bc.MEDIA / n, env, bc.activity_raw_for(bc.MEDIA / n), seed=args.seed, jobs=args.jobs, log=lambda *_: None)
        best = res["best"]
        hs, hparts = bc.score(all_sums[n], env)
        row = {
            "hand": {"score": round(hs, 4), "outside": {k: round(v, 2) for k, v in hparts.items() if v > 0},
                     "detector": {k: ref["clips"][n]["detectorConfig"][k] for k in bc.SPACE}, "summary": all_sums[n]},
            "auto": {"score": round(best["score"], 4), "confidence": bc.confidence(best["excess"]),
                     "outside": {k: round(v, 2) for k, v in best["excess"].items() if v > 0},
                     "detector": best["candidate"], "summary": best["summary"]},
            "defaults": {"score": round(res["defaultCandidate"]["score"], 4)} if res["defaultCandidate"] else None,
        }
        out["clips"][n] = row
        print(f"{n:26} hand {row['hand']['score']:6.3f}  auto {row['auto']['score']:6.3f} [{row['auto']['confidence']:6}]  "
              f"defaults {row['defaults']['score']:6.3f}", flush=True)
        bc.atomic_write_json(args.report, out, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
