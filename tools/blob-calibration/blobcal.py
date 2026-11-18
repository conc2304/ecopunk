"""Shared helpers for Blob auto-calibration: running the production-equivalent replay
runner, summarising clips, the reference envelope, scoring and the seeded search.

Everything measured here comes from sketches/blob-calibration-runner, which compiles the
production BlobDetector/BlobTracker. Nothing in this module re-implements detection.

Design notes (see tools/blob-calibration/README.md):
  * There is no universal blob count. Selection is driven by CONTENT TRACKING: do the blobs follow
    the clip's own motion over time (the clip-activity series), so quiet stretches stay quiet and busy
    stretches get blobs? The 25 hand-tuned reference clips show this (median rank correlation of blob
    occupancy with motion: +0.46); the reward is capped at the corpus median so the search does not
    chase correlation beyond what good presets have.
  * Magnitude and churn metrics only have a WIDE band (corpus min..max, widened 10%): it stops
    extremes and never pulls toward a typical value. That is what keeps a sparse clip sparse and a
    dense clip dense.
  * A poor fit is reported (confidence + reasons), never used to reject a clip.
"""
import hashlib
import json
import os
import random
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNNER = ROOT / "sketches/blob-calibration-runner/bin/blob-calibration-runner.app/Contents/MacOS/blob-calibration-runner"
REFERENCE = ROOT / "tools/blob-calibration/reference/corpus-reference.json"
PROFILES = ROOT / "assets/shared/blob/blob-detection-profiles.json"
MEDIA = ROOT / "assets/shared/media"

# Bump when scoring, the search space, the metric set or the replay model changes: it is part of
# every profile's cache fingerprint.
CALIBRATION_VERSION = 2
RENDER_FPS = 60.0
RUNNER_TIMEOUT_S = 600

# Scoring v2 (see README "How calibration works").
#
# Magnitude/churn metrics get a WIDE band (corpus min..max, widened 10%): it only stops extremes and
# never pulls toward a typical value. What drives selection is CONTENT TRACKING: do the blobs follow
# the clip's own motion over time (quiet stretches quiet, busy stretches busy)?
BAND_METRICS = {  # name -> weight
    "tracksP50": 1.0, "tracksP95": 0.7, "occupancyP50": 1.0, "lifetimeP50": 1.0,
    "birthsPerMinute": 1.0, "longestZeroRunS": 0.7, "trackCountFlicker": 0.7,
}
BAND_WIDEN = 0.10
W_CONTENT = 3.0      # per unit of tracking-correlation deficit below the corpus median
W_MISSED_BUSY = 2.0  # per unit of fraction of busy bins with no tracks
W_SATURATION = 0.3   # per unit of fraction of analysed frames at the maxBlobs cap (mild nudge, never a ban)
W_DEAD = 5.0         # essentially no tracks at all
RHO_CAP_QUANTILE = 0.5  # reward tracking only up to the corpus median: do not chase correlation


def _ranks(v):
    idx = sorted(range(len(v)), key=lambda i: v[i])
    r = [0.0] * len(v)
    i = 0
    while i < len(v):
        j = i
        while j + 1 < len(v) and v[idx[j + 1]] == v[idx[i]]:
            j += 1
        for k in range(i, j + 1):
            r[idx[k]] = (i + j) / 2.0
        i = j + 1
    return r


def spearman(x, y):
    """Rank correlation; 0.0 when either series is constant (no information)."""
    n = min(len(x), len(y))
    if n < 3:
        return 0.0
    rx, ry = _ranks(list(x[:n])), _ranks(list(y[:n]))
    mx, my = sum(rx) / n, sum(ry) / n
    sx = sum((a - mx) ** 2 for a in rx) ** 0.5
    sy = sum((b - my) ** 2 for b in ry) ** 0.5
    if sx == 0 or sy == 0:
        return 0.0
    return sum((a - mx) * (b - my) for a, b in zip(rx, ry)) / (sx * sy)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def runner_available():
    return RUNNER.exists()


def run_runner(video, candidates=None, rel=None, profiles=None, extra=()):
    """Run the replay runner once. Returns parsed JSON. Raises RuntimeError on technical failure."""
    cmd = [str(RUNNER), "--video", str(video), "--render-fps", str(RENDER_FPS)]
    cand_file = None
    if rel:
        cmd += ["--rel", rel]
    if profiles:
        cmd += ["--profiles", str(profiles)]
    if candidates is not None:
        fd, cand_file = tempfile.mkstemp(suffix=".json", prefix="blobcal-cand-")
        with os.fdopen(fd, "w") as f:
            json.dump(candidates, f)
        cmd += ["--candidates", cand_file]
    cmd += list(extra)
    try:
        # stdin=DEVNULL + a hard timeout: a hung child must surface as a technical error.
        r = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=RUNNER_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        raise RuntimeError(f"replay runner timed out after {RUNNER_TIMEOUT_S}s on {video}")
    finally:
        if cand_file:
            os.unlink(cand_file)
    if r.returncode != 0 or not r.stdout.strip():
        raise RuntimeError(f"replay runner failed (rc={r.returncode}) on {video}: {r.stderr.strip()[:300]}")
    return json.loads(r.stdout)


def summarise(metrics, activity_raw):
    """Clip-level scalars for one replay. activity_raw = the clip-activity sidecar's raw[] (0.1 s bins)."""
    s = {
        "tracksP50": metrics["activeTracksPerTick"]["p50"],
        "tracksP95": metrics["activeTracksPerTick"]["p95"],
        "occupancyP50": metrics["unionOccupancyFraction"]["p50"],
        "lifetimeP50": metrics["trackLifetimeSeconds"]["p50"],
        "birthsPerMinute": metrics["birthsPerMinute"],
        "longestZeroRunS": metrics["longestZeroTrackRunSeconds"],
        "trackCountFlicker": metrics["meanAbsTrackCountDeltaPerTick"],
        "zeroTrackFraction": metrics["zeroTrackTickFraction"],
        "atMaxBlobsFraction": metrics["fractionAnalyzedAtMaxBlobs"],
    }
    ser = metrics["series"]
    n = min(len(activity_raw), len(ser["tracks"]))
    a = activity_raw[:n]
    s["rhoTracks"] = spearman(a, ser["tracks"][:n])
    s["rhoOccupancy"] = spearman(a, ser["occupancy"][:n])
    s["trackingRho"] = (s["rhoTracks"] + s["rhoOccupancy"]) / 2.0
    # Of the bins where the clip is busier than its own median, how many have no tracks at all?
    med = quantile(a, 0.5)
    busy = [i for i in range(n) if a[i] > med]
    s["missedBusy"] = (sum(1 for i in busy if ser["tracks"][i] <= 0.0) / len(busy)) if busy else 0.0
    return s


def quantile(vals, q):
    v = sorted(vals)
    pos = q * (len(v) - 1)
    lo = int(pos)
    hi = min(len(v) - 1, lo + 1)
    return v[lo] + (v[hi] - v[lo]) * (pos - lo)


def build_envelope(per_clip_summaries):
    """{clip: summary} -> envelope. Wide band per magnitude metric, plus the content-tracking targets."""
    env = {"band": {}}
    for name in BAND_METRICS:
        vals = [s[name] for s in per_clip_summaries.values()]
        lo, hi = min(vals), max(vals)
        pad = (hi - lo) * BAND_WIDEN
        env["band"][name] = {"lo": max(0.0, lo - pad), "hi": hi + pad, "median": quantile(vals, 0.5)}
    rho = [s["trackingRho"] for s in per_clip_summaries.values()]
    env["trackingRho"] = {"cap": quantile(rho, RHO_CAP_QUANTILE), "p25": quantile(rho, 0.25)}
    env["missedBusy"] = {"p90": quantile([s["missedBusy"] for s in per_clip_summaries.values()], 0.90)}
    return env


def score(summary, env):
    """Lower is better. Returns (total, excess): excess[name] > 0 means that aspect is outside what the
    reference corpus shows (informational; it never rejects a clip)."""
    total = 0.0
    excess = {}
    for name, w in BAND_METRICS.items():
        e = env["band"][name]
        width = max(e["hi"] - e["lo"], 1e-9)
        x = summary[name]
        ex = max(0.0, e["lo"] - x, x - e["hi"]) / width
        excess[name] = ex
        total += w * min(ex, 5.0)
    rho = summary["trackingRho"]
    total += W_CONTENT * max(0.0, env["trackingRho"]["cap"] - rho)
    excess["trackingRho"] = max(0.0, env["trackingRho"]["p25"] - rho)
    total += W_MISSED_BUSY * summary["missedBusy"]
    excess["missedBusy"] = max(0.0, summary["missedBusy"] - env["missedBusy"]["p90"])
    total += W_SATURATION * summary["atMaxBlobsFraction"]
    dead = 1.0 if summary["tracksP95"] <= 0.0 else 0.0
    total += W_DEAD * dead
    excess["dead"] = dead
    return total, excess


# ---- search space (detector fields only; tracker settings are production defaults) --------------

SPACE = {
    "threshold": [1, 2, 4, 7, 12, 16, 21, 30, 40, 50, 70, 94],
    "dilateIterations": [0, 1, 2],
    "erodeIterations": [0, 1],
    "minBlobAreaNormalized": [0.0001, 0.0008, 0.002, 0.004, 0.008, 0.014],
    "maxBlobAreaNormalized": [0.05, 0.2, 0.35, 0.5, 0.7],
}
PRODUCTION_DEFAULT = {"threshold": 40, "dilateIterations": 2, "erodeIterations": 1,
                      "minBlobAreaNormalized": 0.0008, "maxBlobAreaNormalized": 0.35}


def _key(c):
    return tuple(c[k] for k in SPACE)


def coarse_candidates(n, seed):
    rng = random.Random(seed)
    seen = {_key(PRODUCTION_DEFAULT)}
    out = [dict(PRODUCTION_DEFAULT)]
    while len(out) < n:
        c = {k: rng.choice(v) for k, v in SPACE.items()}
        if _key(c) not in seen:
            seen.add(_key(c))
            out.append(c)
    return out


def neighbours(c):
    """Candidates one step away along a single dimension of SPACE."""
    out = []
    for k, vals in SPACE.items():
        i = vals.index(c[k])
        for j in (i - 1, i + 1):
            if 0 <= j < len(vals):
                n = dict(c)
                n[k] = vals[j]
                out.append(n)
    return out


def valid(c):
    return c["minBlobAreaNormalized"] < c["maxBlobAreaNormalized"]


def evaluate(video, cands, jobs=4):
    """Evaluate candidate list on a clip (sharded across `jobs` runner processes)."""
    cands = [dict(c, id=i) for i, c in enumerate(cands)]
    shards = [cands[i::jobs] for i in range(jobs) if cands[i::jobs]]
    with ThreadPoolExecutor(max_workers=len(shards)) as ex:
        results = list(ex.map(lambda s: run_runner(video, candidates=s), shards))
    by_id = {}
    for res in results:
        for r in res["results"]:
            by_id[r["id"]] = r
    return [by_id[i] for i in range(len(cands))], results[0]


def calibrate(video, envelope, activity_raw, seed=1, coarse=40, refine_rounds=2, refine_top=3, jobs=4, log=print):
    """Seeded two-stage search over the detector fields. Every candidate is evaluated over the
    WHOLE clip through the production detector+tracker (about 1 s each after a one-off decode),
    so no sampled-frame proxy is needed. Returns a result dict (never raises on 'bad' content)."""
    tried = {}
    run_info = None

    def run(cs):
        nonlocal run_info
        cs = [c for c in cs if valid(c) and _key(c) not in tried]
        if not cs:
            return
        res, info = evaluate(video, cs, jobs=jobs)
        run_info = run_info or info
        for c, r in zip(cs, res):
            s = summarise(r["metrics"], activity_raw)
            total, parts = score(s, envelope)
            tried[_key(c)] = {"candidate": {k: c[k] for k in SPACE}, "score": total, "excess": parts,
                              "summary": s, "metrics": r["metrics"]}

    log(f"  coarse: {coarse} seeded candidates (seed={seed})")
    run(coarse_candidates(coarse, seed))
    for rnd in range(refine_rounds):
        top = sorted(tried.values(), key=lambda t: t["score"])[:refine_top]
        nxt = [n for t in top for n in neighbours(t["candidate"])]
        log(f"  refine round {rnd + 1}: {len([n for n in nxt if valid(n) and _key(n) not in tried])} new neighbours of the best {refine_top}")
        run(nxt)
    ranked = sorted(tried.values(), key=lambda t: t["score"])
    best = ranked[0]
    default = tried.get(_key(PRODUCTION_DEFAULT))
    return {"best": best, "ranked_top": ranked[:5], "evaluated": len(tried), "defaultCandidate": default,
            "videoInfo": run_info["videoInfo"], "trackerConfig": run_info["trackerConfig"], "replay": run_info["replay"]}


def confidence(excess):
    """Informational only. 'high' = nothing outside what the reference corpus shows."""
    if excess.get("dead"):
        return "low"
    out = [v for v in excess.values() if v > 0]
    if not out:
        return "high"
    return "medium" if len(out) <= 2 and max(out) <= 0.25 else "low"


def activity_raw_for(video):
    """The clip's motion series (0.1 s bins): from the sidecar if it matches this file, else measured."""
    import importlib.util
    video = Path(video)
    spec = importlib.util.spec_from_file_location("clip_activity", ROOT / "tools/clip-activity/generate-clip-activity.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    sidecar = ROOT / "assets/shared/clip-activity/clip-activity.json"
    if sidecar.exists():
        e = json.loads(sidecar.read_text()).get("clips", {}).get(video.name)
        if e and e.get("bytes") == video.stat().st_size:
            return e["raw"]
    return mod.measure(video, 0.1)


def load_reference():
    if not REFERENCE.exists():
        raise RuntimeError(f"reference corpus missing: {REFERENCE} (run tools/blob-calibration/build_reference.py)")
    return json.loads(REFERENCE.read_text())


def open_file(path):
    """Open a file in the user's default app (macOS `open`, Linux `xdg-open`). Best effort: never raises."""
    tool = "open" if sys.platform == "darwin" else "xdg-open" if sys.platform.startswith("linux") else None
    if not tool:
        return False
    try:
        subprocess.Popen([tool, str(path)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return True
    except OSError:
        return False


def atomic_write_json(path, doc, **kw):
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(doc, **kw) + "\n")
    os.replace(tmp, path)
