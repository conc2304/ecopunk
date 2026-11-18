#!/usr/bin/env python3
"""Auto-calibrate the five Blob detector fields for ONE clip against the reference corpus.

    python3 tools/blob-calibration/calibrate_clip.py assets/shared/media/Fern_Foliage.mp4
    python3 tools/blob-calibration/calibrate_clip.py clip.mp4 --seed 7 --coarse 60 --report /tmp/r.json

Nothing is written to assets/. The report (JSON) holds the chosen settings, its measured
metrics, how far each metric sits outside the reference envelope, the production-default
candidate for comparison and, when the clip already has a stored preset, that preset's metrics.
Unusual clips are never rejected: a poor fit is reported as low confidence with the reasons.
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blobcal as bc  # noqa: E402


def calibrate_to_report(video, seed=1, coarse=40, refine_rounds=2, jobs=4, log=print, activity_raw=None):
    ref = bc.load_reference()
    env = ref["envelope"]
    video = Path(video)
    if activity_raw is None:
        activity_raw = bc.activity_raw_for(video)
    res = bc.calibrate(video, env, activity_raw, seed=seed, coarse=coarse, refine_rounds=refine_rounds, jobs=jobs, log=log)
    best = res["best"]
    report = {
        "calibrationVersion": bc.CALIBRATION_VERSION,
        "referenceRevision": ref["revision"],
        "seed": seed,
        "search": {"coarse": coarse, "refineRounds": refine_rounds, "evaluated": res["evaluated"]},
        "sourceSha256": bc.sha256_file(video),
        "videoInfo": res["videoInfo"],
        "replay": res["replay"],
        "trackerConfig": res["trackerConfig"],
        "chosen": {
            "detector": best["candidate"],
            "score": round(best["score"], 4),
            "confidence": bc.confidence(best["excess"]),
            "outsideReference": {k: round(v, 3) for k, v in best["excess"].items() if v > 0},
            "summary": best["summary"],
        },
        "runnersUp": [{"detector": t["candidate"], "score": round(t["score"], 4)} for t in res["ranked_top"][1:]],
    }
    d = res["defaultCandidate"]
    if d:
        report["productionDefaults"] = {"detector": d["candidate"], "score": round(d["score"], 4), "summary": d["summary"]}
    return report, best


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("video")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--coarse", type=int, default=40)
    ap.add_argument("--refine-rounds", type=int, default=2)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--report", help="write the JSON report here")
    args = ap.parse_args()
    if not bc.runner_available():
        print(f"runner not built: {bc.RUNNER}", file=sys.stderr)
        return 2
    try:
        report, best = calibrate_to_report(args.video, args.seed, args.coarse, args.refine_rounds, args.jobs)
    except RuntimeError as e:
        print(f"technical failure: {e}", file=sys.stderr)
        return 3
    ref = bc.load_reference()
    stored = ref["clips"].get(Path(args.video).name)
    if stored:
        s = stored["summary"]
        total, parts = bc.score(s, ref["envelope"])
        report["storedPreset"] = {"detector": {k: stored["detectorConfig"][k] for k in bc.SPACE}, "score": round(total, 4),
                                  "summary": s}
    c = report["chosen"]
    print(json.dumps({k: report[k] for k in ("chosen", "productionDefaults", "storedPreset") if k in report}, indent=1))
    print(f"\nconfidence: {c['confidence']}  (score {c['score']}, {report['search']['evaluated']} candidates evaluated)")
    if args.report:
        bc.atomic_write_json(args.report, report, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
