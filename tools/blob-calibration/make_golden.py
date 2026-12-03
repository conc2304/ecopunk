#!/usr/bin/env python3
"""Regenerate the golden file that pins the C++ scoring port to Python.

    python3 tools/blob-calibration/make_golden.py

Runs the replay runner on two clips (the default preset, plus three explicit candidates on one clip), scores each run
with blobcal.summarise/score/confidence, and writes sketches/experience_runtime/test/fixtures/blob_calibration_golden.json.
sketches/experience_runtime/test/blob_calibration_tests.cpp recomputes the same numbers with shared/src/BlobCalibrationScore.h
and fails on any difference. Rerun this (and review the diff) whenever CALIBRATION_VERSION or the scoring changes.
Needs the built runner (sketches/blob-calibration-runner) and the repo's media.
"""
import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blobcal as bc  # noqa: E402

OUT = bc.ROOT / "sketches/experience_runtime/test/fixtures/blob_calibration_golden.json"
KEEP = ("activeTracksPerTick", "unionOccupancyFraction", "trackLifetimeSeconds", "birthsPerMinute", "longestZeroTrackRunSeconds",
        "meanAbsTrackCountDeltaPerTick", "zeroTrackTickFraction", "fractionAnalyzedAtMaxBlobs")
CANDIDATES = [
    {"threshold": 40, "dilateIterations": 2, "erodeIterations": 1, "minBlobAreaNormalized": 0.0008, "maxBlobAreaNormalized": 0.35},
    {"threshold": 12, "dilateIterations": 1, "erodeIterations": 0, "minBlobAreaNormalized": 0.004, "maxBlobAreaNormalized": 0.5},
    {"threshold": 94, "dilateIterations": 0, "erodeIterations": 1, "minBlobAreaNormalized": 0.0001, "maxBlobAreaNormalized": 0.2},
]


def main():
    if not bc.runner_available():
        sys.exit("error: build sketches/blob-calibration-runner first")
    env = json.loads(bc.REFERENCE.read_text())["envelope"]
    activity = json.loads((bc.ROOT / "assets/shared/clip-activity/clip-activity.json").read_text())["clips"]
    cases = []

    def add(name, clip, metrics):
        raw = activity[clip]["raw"]
        s = bc.summarise(metrics, raw)
        total, excess = bc.score(s, env)
        trimmed = {k: metrics[k] for k in KEEP}
        trimmed["series"] = {"tracks": metrics["series"]["tracks"], "occupancy": metrics["series"]["occupancy"]}
        cases.append({"name": name, "activityRaw": raw, "metrics": trimmed,
                      "expected": {"summary": s, "total": total, "excess": excess, "confidence": bc.confidence(excess)}})
        print("%-40s score %.4f  %s" % (name, total, bc.confidence(excess)))

    m = bc.run_runner(bc.MEDIA / "Bamboo_Grove.mp4")["metrics"]
    add("Bamboo_Grove defaults", "Bamboo_Grove.mp4", m)
    res = bc.run_runner(bc.MEDIA / "Autumn_Leaves.mp4", candidates=[dict(c, id=i) for i, c in enumerate(CANDIDATES)])
    for r in res["results"]:
        add("Autumn_Leaves candidate %d" % r["id"], "Autumn_Leaves.mp4", r["metrics"])
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps({"comment": __doc__.strip().splitlines()[0], "cases": cases}, separators=(",", ":")))
    print("wrote", OUT.relative_to(bc.ROOT))


if __name__ == "__main__":
    main()
