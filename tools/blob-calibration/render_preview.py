#!/usr/bin/env python3
"""Render a side-by-side preview of Blob tracking on one clip, to judge the result by eye.

    # auto-calibrate now and compare with production defaults (and the stored preset if the clip has one)
    python3 tools/blob-calibration/render_preview.py clip.mp4 --out preview.mp4

    # compare chosen presets explicitly
    python3 tools/blob-calibration/render_preview.py clip.mp4 --out p.mp4 \\
        --variant 'MINE={"threshold":12,"dilateIterations":2,"erodeIterations":0,"minBlobAreaNormalized":0.004,"maxBlobAreaNormalized":0.05}' \\
        --variant DEFAULTS

Each panel is the real clip with the production detector+tracker's output drawn on it:
  * thin white boxes   = raw detections from BlobDetector
  * thick coloured box = a tracked region from BlobTracker (one colour per track id; thin = held while missing)
  * yellow squares, top-left = one per live track (a count readout)
  * the text at the bottom-left names the preset.
Nothing is written to assets/.
"""
import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blobcal as bc  # noqa: E402


def render_one(video, out, label, detector=None, stored_rel=None, out_fps=30.0):
    """detector: dict of the five fields, or None for production defaults; stored_rel: media path to use the
    clip's stored profile (detector then ignored)."""
    cmd = [str(bc.RUNNER), "--video", str(video), "--render", str(out), "--label", label,
           "--render-fps", str(bc.RENDER_FPS), "--render-out-fps", str(out_fps)]
    if stored_rel:
        cmd += ["--rel", stored_rel, "--profiles", str(bc.PROFILES)]
    elif detector:
        cmd += ["--threshold", str(detector["threshold"]), "--erode", str(detector["erodeIterations"]),
                "--dilate", str(detector["dilateIterations"]), "--min-area", str(detector["minBlobAreaNormalized"]),
                "--max-area", str(detector["maxBlobAreaNormalized"])]
    r = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=bc.RUNNER_TIMEOUT_S)
    if r.returncode != 0:
        raise RuntimeError(f"preview render failed for '{label}' (rc={r.returncode}): {r.stderr.strip()[:300]}")


def stack(panels, out, panel_width=640):
    """Place the panels side by side. A single panel is just re-encoded at the same size."""
    cmd = ["ffmpeg", "-nostdin", "-y", "-v", "error"]
    for p in panels:
        cmd += ["-i", str(p)]
    scale = ";".join(f"[{i}:v]scale={panel_width}:-2[v{i}]" for i in range(len(panels)))
    joined = "".join(f"[v{i}]" for i in range(len(panels)))
    fc = f"{scale};{joined}hstack=inputs={len(panels)}[o]" if len(panels) > 1 else f"[0:v]scale={panel_width}:-2[o]"
    cmd += ["-filter_complex", fc, "-map", "[o]", "-an", "-c:v", "libx264", "-preset", "veryfast", "-crf", "20",
            "-pix_fmt", "yuv420p", "-movflags", "+faststart", str(out)]
    r = subprocess.run(cmd, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    if r.returncode != 0:
        raise RuntimeError("could not combine panels: " + r.stderr.strip()[:300])


def render_comparison(video, out, variants, out_fps=30.0, log=print):
    """variants: ordered list of (label, detector-dict | None | ('stored', rel))."""
    with tempfile.TemporaryDirectory(prefix="blob-preview-") as td:
        panels = []
        for i, (label, spec) in enumerate(variants):
            p = Path(td) / f"panel{i}.mp4"
            log(f"  rendering '{label}' ...")
            if isinstance(spec, tuple) and spec[0] == "stored":
                render_one(video, p, label, stored_rel=spec[1], out_fps=out_fps)
            else:
                render_one(video, p, label, detector=spec, out_fps=out_fps)
            panels.append(p)
        stack(panels, out)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("video")
    ap.add_argument("--out", required=True)
    ap.add_argument("--variant", action="append", default=[], metavar="LABEL[=JSON]",
                    help="LABEL=<detector json> | DEFAULTS | STORED (the clip's stored preset). Repeatable. "
                         "Default: AUTO (calibrated now) + DEFAULTS + STORED when the clip has one.")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--no-open", action="store_true", help="do not open the finished video (it opens automatically in an interactive terminal)")
    args = ap.parse_args()
    if not bc.runner_available():
        print(f"runner not built: {bc.RUNNER}", file=sys.stderr)
        return 2
    video = Path(args.video).resolve()
    variants = []
    if args.variant:
        for v in args.variant:
            label, _, spec = v.partition("=")
            if label.upper() == "DEFAULTS" and not spec:
                variants.append(("DEFAULTS", None))
            elif label.upper() == "STORED" and not spec:
                variants.append(("STORED", ("stored", video.name)))
            else:
                variants.append((label, json.loads(spec)))
    else:
        import calibrate_clip as cc
        print("calibrating ...")
        report, _ = cc.calibrate_to_report(video, seed=args.seed, log=lambda *_: None)
        variants.append(("AUTO " + report["chosen"]["confidence"].upper(), report["chosen"]["detector"]))
        variants.append(("DEFAULTS", None))
        if video.name in bc.load_reference()["clips"]:
            variants.insert(1, ("STORED", ("stored", video.name)))
    try:
        render_comparison(video, args.out, variants)
    except RuntimeError as e:
        print(f"technical failure: {e}", file=sys.stderr)
        return 3
    print(f"wrote {args.out}  (panels left to right: {', '.join(l for l, _ in variants)})")
    if not args.no_open and sys.stdout.isatty():
        bc.open_file(args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
