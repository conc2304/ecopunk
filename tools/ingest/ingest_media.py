#!/usr/bin/env python3
"""One command to add a video: normalize it, measure its activity, auto-calibrate its Blob
detector preset, verify the package and publish it - with progress.

    python3 tools/ingest/ingest_media.py path/to/clip.mov               # ingest
    python3 tools/ingest/ingest_media.py path/to/clip.mov --plan        # dependency plan + cache status, no work
    python3 tools/ingest/ingest_media.py clip.mp4 --name Forest_Fire.mp4 --replace
    python3 tools/ingest/ingest_media.py clip.mp4 --stage-dir ~/blob-trial --preview   # try it WITHOUT touching assets/
    python3 tools/ingest/ingest_media.py --backfill-source-hashes       # one-off: add sourceHash to existing profiles

Nothing here accepts or rejects a clip for how it looks. A clip fails only for a technical
reason (unreadable file, ffmpeg/runner failure, package integrity). Unusual footage still gets
the best-fitting preset plus an informational confidence and the reasons it fits poorly.

The running app is not touched. Restart it to load the new clip (the media catalog and the
profile file are read at startup). Publication writes, in this order: the Blob profile, the
clip-activity entry, and finally the media file itself, each via temp file + rename; if a step
fails the earlier ones are restored.

Processors form a small DAG (see PROCESSORS). Each declares id, version, dependencies and a
cache fingerprint. Expensive results (activity, calibration) are cached in tools/ingest/cache/
keyed by the fingerprint, so re-running an ingest after a failure resumes cheaply.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/blob-calibration"))
import blobcal as bc  # noqa: E402
import calibrate_clip as cc  # noqa: E402

# INGEST_ASSETS_DIR redirects publication to another assets tree (tests; the on-device portal/import services point
# it at assets/local). Unset = the deployed assets/shared tree, which only a developer's checkout publishes into.
_ASSETS = Path(os.environ["INGEST_ASSETS_DIR"]).resolve() if os.environ.get("INGEST_ASSETS_DIR") else ROOT / "assets/shared"
MEDIA = _ASSETS / "media"
PROFILES = _ASSETS / "blob/blob-detection-profiles.json"
ACTIVITY = _ASSETS / "clip-activity/clip-activity.json"
# INGEST_CACHE_DIR likewise redirects the result cache (tests use a fresh one so they do real work).
CACHE = Path(os.environ["INGEST_CACHE_DIR"]).resolve() if os.environ.get("INGEST_CACHE_DIR") else ROOT / "tools/ingest/cache"
COVERAGE_TOOL = ROOT / "tools/blob-preset-coverage/blob_preset_coverage"
PROFILE_SCHEMA = 2

# Production source that determines what a calibration means. Part of the cache fingerprint.
DETECTOR_SOURCES = [
    "shared/src/BlobDetector.cpp", "shared/src/BlobDetector.h", "shared/src/BlobTracker.cpp", "shared/src/BlobTracker.h",
    "shared/src/VideoRegionMath.cpp", "sketches/blob-calibration-runner/src/main.cpp",
]


class IngestError(Exception):
    """A technical failure. Never raised for how a clip looks."""


# ---- small utilities -------------------------------------------------------------------------

def fnv1a32_hex(s):
    h = 2166136261
    for b in s.encode():
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return "%08x" % h


# Clips published into the device-local tree (assets/local, see shared/src/video-playback/SharedMediaRoot.h) are
# catalogued by the runtime as "local/<file>"; the id must be computed from that same path.
LOCAL_ASSETS = Path(os.environ["ECOPUNK_LOCAL_ASSETS"]).resolve() if os.environ.get("ECOPUNK_LOCAL_ASSETS") else ROOT / "assets/local"
ID_PREFIX = "local/" if _ASSETS == LOCAL_ASSETS else ""


def media_id(rel):
    """Same scheme as MediaCatalog::synthesizeMediaId (fnv1a32 of the path under the media root; "local/" + file
    for the device-local tree)."""
    return "media.auto." + fnv1a32_hex(ID_PREFIX + rel)


def detector_source_hash():
    h = hashlib.sha256()
    for p in DETECTOR_SOURCES:
        h.update((ROOT / p).read_bytes())
    return h.hexdigest()[:16]


def fingerprint(*parts):
    return hashlib.sha256(json.dumps(parts, sort_keys=True, default=str).encode()).hexdigest()[:20]


def cache_get(proc, fp):
    f = CACHE / f"{proc}-{fp}.json"
    return json.loads(f.read_text()) if f.exists() else None


def cache_put(proc, fp, value):
    CACHE.mkdir(parents=True, exist_ok=True)
    bc.atomic_write_json(CACHE / f"{proc}-{fp}.json", value)


def sh(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    if r.returncode != 0:
        raise IngestError(f"{what} failed (rc={r.returncode}): {r.stderr.strip()[:400]}")
    return r.stdout


def load_activity_module():
    spec = importlib.util.spec_from_file_location("clip_activity", ROOT / "tools/clip-activity/generate-clip-activity.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# ---- processors ------------------------------------------------------------------------------
# Each processor: run(ctx) fills ctx[...] and returns a short status string. `inputs(ctx)` gives the
# values its cache fingerprint depends on (None = not cached; always cheap).

def p_source_probe(ctx):
    out = sh(["ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", str(ctx["source"])], "ffprobe")
    info = json.loads(out)
    vs = [s for s in info.get("streams", []) if s.get("codec_type") == "video"]
    if not vs:
        raise IngestError("no video stream in the source file")
    v = vs[0]
    num, _, den = v.get("r_frame_rate", "0/1").partition("/")
    ctx["probe"] = {
        "codec": v.get("codec_name"), "profile": (v.get("profile") or "").lower(), "pix_fmt": v.get("pix_fmt"),
        "width": int(v.get("width", 0)), "height": int(v.get("height", 0)),
        "fps": float(num) / float(den or 1) if float(den or 1) else 0.0,
        "color_transfer": v.get("color_transfer", ""), "audio": any(s.get("codec_type") == "audio" for s in info["streams"]),
        "container": info.get("format", {}).get("format_name", ""),
        "duration": float(info.get("format", {}).get("duration") or v.get("duration") or 0),
    }
    if ctx["probe"]["width"] <= 0 or ctx["probe"]["height"] <= 0 or ctx["probe"]["duration"] <= 0:
        raise IngestError("source video has no usable size or duration")
    p = ctx["probe"]
    return f"{p['codec']} {p['width']}x{p['height']} {p['fps']:.3f}fps {p['duration']:.1f}s"


def normalization_plan(p):
    """Same decision rules as tools/convert_media.sh (the documented Pi target spec)."""
    reasons = []
    if p["codec"] != "h264":
        reasons.append(f"codec={p['codec']}")
    if p["profile"] not in ("baseline", "main", "constrained baseline"):
        reasons.append(f"profile={p['profile']}")
    if p["pix_fmt"] != "yuv420p":
        reasons.append(f"pix_fmt={p['pix_fmt']}")
    if p["height"] > 720:
        reasons.append(f"height={p['height']}>720")
    if p["color_transfer"] in ("smpte2084", "arib-std-b67"):
        reasons.append("HDR")
    if not (23.5 <= p["fps"] <= 24.5 or 29.5 <= p["fps"] <= 30.5):
        reasons.append(f"fps={p['fps']:.2f}")
    if "mp4" not in p["container"]:
        reasons.append(f"container={p['container']}")
    return reasons


def p_video_normalize(ctx):
    p, src, out = ctx["probe"], ctx["source"], ctx["stage"] / ctx["name"]
    reasons = normalization_plan(p)
    if not reasons:
        if p["audio"]:
            sh(["ffmpeg", "-nostdin", "-v", "error", "-i", str(src), "-c:v", "copy", "-an", "-movflags", "+faststart", str(out)],
               "ffmpeg remux")
            how = "remux (audio stripped)"
        else:
            shutil.copyfile(src, out)
            how = "already conforms; copied"
    else:
        vf = []
        if p["height"] > 540:
            vf.append("scale=-2:540")
        if "HDR" in reasons:
            vf.append("format=gbrpf32le,tonemap=hable,format=yuv420p")
        cmd = ["ffmpeg", "-nostdin", "-v", "error", "-i", str(src), "-c:v", "libx264", "-profile:v", "main", "-level:v", "3.1",
               "-preset", "slow", "-crf", "20", "-g", "24", "-keyint_min", "24", "-pix_fmt", "yuv420p", "-an",
               "-movflags", "+faststart"]
        if not (23.5 <= p["fps"] <= 24.5 or 29.5 <= p["fps"] <= 30.5):
            cmd += ["-r", "30"]
        if vf:
            cmd += ["-vf", ",".join(vf)]
        sh(cmd + [str(out)], "ffmpeg re-encode")
        how = "re-encoded (" + ", ".join(reasons) + ")"
    ctx["normalized"] = out
    return how


def p_source_hash(ctx):
    ctx["sha256"] = bc.sha256_file(ctx["normalized"])
    return ctx["sha256"][:16]


def p_activity(ctx):
    fp = fingerprint("activity", ctx["sha256"], 0.1)
    cached = cache_get("activity", fp)
    if cached:
        ctx["activity"] = cached
        return "cache hit"
    mod = load_activity_module()
    raw = mod.measure(ctx["normalized"], 0.1)
    if not raw:
        raise IngestError("activity measurement decoded no frames")
    ctx["activity"] = {"bytes": ctx["normalized"].stat().st_size, "durationSeconds": round(mod.probe_duration(ctx["normalized"]), 3),
                       "raw": [float(f"{v:.5g}") for v in raw]}
    cache_put("activity", fp, ctx["activity"])
    return f"{len(raw)} samples"


def calibration_fingerprint(ctx):
    ref = bc.load_reference()
    return fingerprint("calibrate", ctx["sha256"], bc.CALIBRATION_VERSION, ref["revision"], ctx["seed"], detector_source_hash())


def p_calibrate(ctx):
    fp = calibration_fingerprint(ctx)
    cached = cache_get("calibrate", fp)
    if cached:
        ctx["calibration"] = cached
        return "cache hit"
    if not bc.runner_available():
        raise IngestError(f"replay runner not built: cd sketches/blob-calibration-runner && make Release")
    try:
        report, _ = cc.calibrate_to_report(ctx["normalized"], seed=ctx["seed"], log=lambda *_: None,
                                           activity_raw=ctx["activity"]["raw"])
    except RuntimeError as e:
        raise IngestError(str(e))
    ctx["calibration"] = report
    cache_put("calibrate", fp, report)
    c = report["chosen"]
    return f"confidence {c['confidence']} (score {c['score']}, {report['search']['evaluated']} candidates)"


def profile_entry(ctx):
    rep = ctx["calibration"]
    d = rep["chosen"]["detector"]
    entry = {k: d[k] for k in ("threshold", "minBlobAreaNormalized", "maxBlobAreaNormalized", "erodeIterations", "dilateIterations")}
    entry["sourceHash"] = ctx["sha256"]
    entry["calibration"] = {
        "algorithmVersion": rep["calibrationVersion"], "referenceRevision": rep["referenceRevision"], "seed": rep["seed"],
        "detectorSourceHash": detector_source_hash(), "confidence": rep["chosen"]["confidence"], "score": rep["chosen"]["score"],
        "outsideReference": rep["chosen"]["outsideReference"], "evaluated": rep["search"]["evaluated"],
        "metrics": rep["chosen"]["summary"], "method": "auto",
    }
    return entry


def p_preview(ctx):
    """Optional (--preview): a side-by-side video of the tracking, for judging the result by eye."""
    import render_preview as rp
    out_dir = ctx["preview_dir"]
    out_dir.mkdir(parents=True, exist_ok=True)
    out = out_dir / (Path(ctx["name"]).stem + "-compare.mp4")
    c = ctx["calibration"]["chosen"]
    variants = [("AUTO " + c["confidence"].upper(), c["detector"]), ("DEFAULTS", None)]
    if ctx["name"] in bc.load_reference()["clips"]:
        variants.insert(1, ("STORED", ("stored", ctx["name"])))
    try:
        rp.render_comparison(ctx["normalized"], out, variants, log=lambda *_: None)
    except RuntimeError as e:
        raise IngestError(str(e))
    ctx["preview"] = out
    return f"{out}  (panels: {', '.join(l for l, _ in variants)})"


def p_integrity(ctx):
    """Check the staged package with production code: ffprobe decode + the coverage tool, which builds
    the catalog with MediaCatalog and parses the profile file with BlobDetectionProfileStore."""
    n = ctx["name"]
    sh(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=codec_name", "-of", "csv=p=0",
        str(ctx["normalized"])], "ffprobe of normalized clip")
    if bc.sha256_file(ctx["normalized"]) != ctx["sha256"]:
        raise IngestError("normalized clip changed after hashing")
    if ctx.get("deferred"):
        return "decodes (no preset yet: the device calibrates it while it plays)"
    if not COVERAGE_TOOL.exists():
        raise IngestError(f"coverage tool not built: make -C tools/blob-preset-coverage")
    with tempfile.TemporaryDirectory(prefix="ingest-verify-") as td:
        td = Path(td)
        (td / "media").mkdir()
        shutil.copyfile(ctx["normalized"], td / "media" / n)
        # The coverage tool builds its catalog from this temp folder, where the clip sits under its plain name: key the
        # check by that id (the published id of a device-local clip carries a "local/" prefix the tool cannot know).
        doc = {"schemaVersion": PROFILE_SCHEMA, "profiles": {"media.auto." + fnv1a32_hex(n): profile_entry(ctx)}}
        (td / "profiles.json").write_text(json.dumps(doc, indent=2, sort_keys=True) + "\n")
        r = subprocess.run([str(COVERAGE_TOOL), "--media-root", str(td / "media"), "--profiles", str(td / "profiles.json")],
                           capture_output=True, text=True, stdin=subprocess.DEVNULL)
        if r.returncode != 0 or "Result: PASS" not in r.stdout:
            raise IngestError("package check failed:\n" + r.stdout[-600:] + r.stderr[-300:])
    return "decodes; catalog id + profile accepted by production code"


def read_text(path):
    return path.read_text() if path.exists() else None


def p_publish(ctx):
    dest = MEDIA / ctx["name"]
    backups = {PROFILES: read_text(PROFILES), ACTIVITY: read_text(ACTIVITY), dest: None}
    tmp_media = MEDIA / f".{ctx['name']}.part"
    done = []
    try:
        # 1. profile (deferred: none is written; the runtime calibrates the clip on the device while it plays)
        if not ctx.get("deferred"):
            prof = json.loads(backups[PROFILES]) if backups[PROFILES] else {"schemaVersion": PROFILE_SCHEMA, "profiles": {}}
            prof["schemaVersion"] = PROFILE_SCHEMA
            prof["profiles"][ctx["mediaId"]] = profile_entry(ctx)
            PROFILES.parent.mkdir(parents=True, exist_ok=True)
            bc.atomic_write_json(PROFILES, prof, indent=2, sort_keys=True)
            done.append(PROFILES)
        # 2. activity (same layout/format as generate-clip-activity.py)
        act = json.loads(backups[ACTIVITY]) if backups[ACTIVITY] else None
        if act is None:
            mod = load_activity_module()
            act = {"comment": "Generated by tools/clip-activity/generate-clip-activity.py - do not edit by hand.", "schemaVersion": 1,
                   "stepSeconds": 0.1, "grid": [mod.GRID_W, mod.GRID_H], "clips": {}}
        act["clips"][ctx["name"]] = ctx["activity"]
        act["clips"] = dict(sorted(act["clips"].items()))
        ACTIVITY.parent.mkdir(parents=True, exist_ok=True)
        tmp_act = ACTIVITY.with_name(ACTIVITY.name + ".tmp")
        tmp_act.write_text(json.dumps(act, separators=(",", ":")) + "\n")
        os.replace(tmp_act, ACTIVITY)
        done.append(ACTIVITY)
        # 3. the clip itself, last: it never appears in the catalog without its sidecars
        MEDIA.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ctx["normalized"], tmp_media)
        os.replace(tmp_media, dest)
        done.append(dest)
    except Exception as e:
        for p in reversed(done):
            if p == dest:
                if backups[dest] is None and dest.exists():
                    dest.unlink()
            elif backups[p] is not None:
                p.write_text(backups[p])
        if tmp_media.exists():
            tmp_media.unlink()
        raise IngestError(f"publish failed, earlier steps restored: {e}")
    return f"{ctx['name']} -> {ctx['mediaId']}"


# id, version, dependencies, function
PROCESSORS = [
    ("source-probe", 1, [], p_source_probe),
    ("video-normalize", 1, ["source-probe"], p_video_normalize),
    ("source-hash", 1, ["video-normalize"], p_source_hash),
    ("activity-sidecar", 1, ["source-hash"], p_activity),
    ("blob-calibrate", bc.CALIBRATION_VERSION, ["activity-sidecar"], p_calibrate),
    ("package-integrity-check", 1, ["activity-sidecar", "blob-calibrate"], p_integrity),
    ("atomic-publish", 1, ["package-integrity-check"], p_publish),
]


PREVIEW_PROCESSOR = ("preview-render", 1, ["blob-calibrate"], p_preview)


def topo(procs):
    done, order = set(), []
    byid = {p[0]: p for p in procs}

    def visit(pid):
        if pid in done:
            return
        for d in byid[pid][2]:
            visit(d)
        done.add(pid)
        order.append(byid[pid])

    for p in procs:
        visit(p[0])
    return order


def plan(ctx, procs):
    print("Dependency plan:")
    for i, (pid, ver, deps, _f) in enumerate(topo(procs), 1):
        note = ""
        if pid == "blob-calibrate" and "sha256" in ctx:
            note = "  [cached]" if cache_get("calibrate", calibration_fingerprint(ctx)) else "  [will compute]"
        print(f"  {i}. {pid} v{ver}" + (f"  <- {', '.join(deps)}" if deps else "") + note)


def backfill_source_hashes():
    """Add sourceHash to every stored profile whose clip exists. Profiles/values are otherwise untouched."""
    doc = json.loads(PROFILES.read_text())
    changed = 0
    for mp in sorted(MEDIA.glob("*.mp4")):
        mid = media_id(mp.name)
        e = doc["profiles"].get(mid)
        if e is None:
            continue
        h = bc.sha256_file(mp)
        if e.get("sourceHash") != h:
            e["sourceHash"] = h
            e.setdefault("calibration", {"method": "manual"})
            changed += 1
    doc["schemaVersion"] = PROFILE_SCHEMA
    bc.atomic_write_json(PROFILES, doc, indent=2, sort_keys=True)
    print(f"backfilled sourceHash on {changed} profile(s); schemaVersion {PROFILE_SCHEMA}")


def make_thumbnail(name):
    """HUD catalog thumbnail for a published clip. A failure is a warning: the clip is already published and
    the catalog shows a placeholder."""
    r = subprocess.run([sys.executable, str(ROOT / "tools/thumbnails/thumbnails.py"), "generate", "--media-only",
                        "--only", "media:" + name], capture_output=True, text=True, stdin=subprocess.DEVNULL,
                       env=dict(os.environ, THUMBNAIL_ASSETS_DIR=str(_ASSETS)))
    if r.returncode != 0:
        print("WARNING: no catalog thumbnail for %s: %s" % (name, (r.stdout + r.stderr).strip()[-300:]))
    else:
        print("Catalog thumbnail generated.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", nargs="?")
    ap.add_argument("--name", help="published file name (default: source stem + .mp4). This is the catalog key.")
    ap.add_argument("--plan", action="store_true", help="show the dependency plan and cache status; do no work")
    ap.add_argument("--replace", action="store_true", help="allow replacing an existing clip of the same name")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--stage-dir", help="publish into this folder (media/, blob/, clip-activity/) instead of assets/shared; "
                                        "the runtime never sees it. Use for trial runs.")
    ap.add_argument("--preview", action="store_true", help="also render a side-by-side tracking video (AUTO vs DEFAULTS, plus STORED if the clip has one)")
    ap.add_argument("--no-open", action="store_true", help="with --preview: do not open the video when done (it opens automatically in an interactive terminal)")
    ap.add_argument("--defer-calibration", action="store_true",
                    help="skip Blob calibration and publish no preset: the device calibrates the clip while it plays "
                         "(BlobCalibrator). The default when publishing into assets/local.")
    ap.add_argument("--calibrate-now", action="store_true", help="calibrate during ingest even when publishing into assets/local")
    ap.add_argument("--backfill-source-hashes", action="store_true")
    ap.add_argument("--machine", action="store_true",
                    help="also print '@@STAGE i n id' before each step and '@@RESULT {json}' at the end (used by the upload portal)")
    args = ap.parse_args()

    global MEDIA, PROFILES, ACTIVITY, ID_PREFIX
    if args.stage_dir:
        ID_PREFIX = ""  # a staged trial is a private library, not the device-local tree: ids as for a deployed clip
        sd = Path(args.stage_dir).expanduser().resolve()
        if sd == (ROOT / "assets/shared").resolve() or sd == ROOT.resolve():
            print("error: --stage-dir must not be the real assets/shared tree (omit the flag to publish for real)", file=sys.stderr)
            return 2
        MEDIA, PROFILES, ACTIVITY = sd / "media", sd / "blob/blob-detection-profiles.json", sd / "clip-activity/clip-activity.json"
    if args.backfill_source_hashes:
        if args.stage_dir:
            print("error: --backfill-source-hashes works on the real assets only", file=sys.stderr)
            return 2
        backfill_source_hashes()
        return 0
    if not args.source:
        ap.error("source file required")
    src = Path(args.source).resolve()
    if not src.is_file():
        print(f"error: {src} is not a file", file=sys.stderr)
        return 2
    name = args.name or (src.stem + ".mp4")
    if "/" in name or not name.lower().endswith(".mp4") or name.startswith("."):
        print("error: --name must be a plain file name ending in .mp4", file=sys.stderr)
        return 2
    if ID_PREFIX and (ROOT / "assets/shared/media" / name).exists():
        print(f"error: {name} is already a deployed clip; choose another --name (device-local clips never replace deployed ones)",
              file=sys.stderr)
        return 2
    if (MEDIA / name).exists() and not args.replace:
        print(f"error: {name} already exists in {MEDIA.parent.name}/media (use --replace to overwrite it; its profile is re-calibrated)",
              file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="ingest-") as td:
        ctx = {"source": src, "name": name, "mediaId": media_id(name), "seed": args.seed, "stage": Path(td),
               "preview_dir": (Path(args.stage_dir).expanduser().resolve() if args.stage_dir else ROOT / "tools/ingest") / "previews"}
        # Device-local publishing defers calibration (hours of Pi CPU) to the runtime, unless asked otherwise.
        deferred = args.defer_calibration or (bool(ID_PREFIX) and not args.calibrate_now and not args.stage_dir)
        ctx["deferred"] = deferred
        if deferred:
            procs = [(pid, v, [d for d in deps if d != "blob-calibrate"], fn) for pid, v, deps, fn in PROCESSORS if pid != "blob-calibrate"]
        else:
            procs = PROCESSORS + ([PREVIEW_PROCESSOR] if args.preview else [])
        order = topo(procs)
        if args.plan:
            try:
                p_source_probe(ctx)
                print(f"source: {src.name}  ->  {name}  ({ctx['mediaId']})")
                print("normalization:", "none needed" if not normalization_plan(ctx["probe"]) else ", ".join(normalization_plan(ctx["probe"])))
            except IngestError as e:
                print(f"source-probe failed: {e}")
            plan(ctx, procs)
            return 0
        print(f"Ingesting {src.name} as {name} ({ctx['mediaId']})")
        t0 = time.time()
        for i, (pid, _v, _d, fn) in enumerate(order, 1):
            t = time.time()
            if args.machine:
                print(f"@@STAGE {i} {len(order)} {pid}", flush=True)
            print(f"[{i}/{len(order)}] {pid} ...", end=" ", flush=True)
            try:
                status = fn(ctx)
            except IngestError as e:
                print(f"FAILED\n    {e}\n    Nothing was published." if pid != "atomic-publish" else f"FAILED\n    {e}")
                return 3
            print(f"{status}  ({time.time() - t:.1f}s)")
        c = ctx["calibration"]["chosen"] if not deferred else {"confidence": "pending", "detector": None, "outsideReference": []}
        if args.machine:
            print("\n@@RESULT " + json.dumps({"name": name, "mediaId": ctx["mediaId"], "confidence": c["confidence"],
                                              "sha256": ctx["sha256"], "published": not args.stage_dir}), flush=True)
        if deferred:
            print(f"\nDone in {time.time() - t0:.0f}s. No preset yet: the device calibrates it while it plays.")
        else:
            print(f"\nDone in {time.time() - t0:.0f}s. Preset: {c['detector']}")
            print(f"Calibration confidence: {c['confidence']}" + (f"; differs from the reference corpus on: {c['outsideReference']}" if c["outsideReference"] else ""))
        if args.preview and ctx.get("preview") and not args.no_open and sys.stdout.isatty():
            bc.open_file(ctx["preview"])
        if args.stage_dir:
            print(f"Staged in {args.stage_dir} - the runtime was not touched.")
        else:
            make_thumbnail(ctx["name"])
            print("Restart the runtime to load the new clip.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
