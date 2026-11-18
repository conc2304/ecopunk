"""The real processors behind the registry. Each is a small adapter over tools the repo already owns:
source-verify -> ingest (tools/ingest/ingest_media.py: normalize, timing sidecar, adaptive Blob
calibration with the production detector, package validation, publish; its first step is the ffprobe check that a
file is a real video). Nothing is re-implemented here."""
import json
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from import_core import Processor, _sha256_file  # noqa: E402

INGEST_SCRIPT = HERE.parent / "ingest" / "ingest_media.py"
# ingest_media.py step -> (job state shown, label)
INGEST_STAGES = {
    "source-probe": ("Preparing", "Reading the video"),
    "video-normalize": ("Preparing", "Converting for playback"),
    "source-hash": ("Preparing", "Fingerprinting"),
    "activity-sidecar": ("Processing", "Measuring motion timing"),
    "blob-calibrate": ("Processing", "Tuning blob detection"),
    "package-integrity-check": ("Validating", "Verifying the package"),
    "atomic-publish": ("Publishing", "Installing into the library"),
}
INGEST_STEPS = len(INGEST_STAGES)


def p_source_verify(ctx):
    if _sha256_file(ctx.artifacts["source"]) != ctx.job["sha256"]:
        raise RuntimeError("the staged copy no longer matches what was copied (disk problem?)")


def p_ingest(ctx):
    cmd = [sys.executable, str(INGEST_SCRIPT), str(ctx.artifacts["source"]), "--name", ctx.job["mediaName"], "--machine"]
    if ctx.library:
        cmd += ["--stage-dir", str(ctx.library)]
    if any(h[0] == "Publishing" for h in ctx.job.get("history", [])):
        cmd.append("--replace")             # we reserved this name; a previous attempt may have got as far as publishing
    result = {}

    def on_line(line):
        m = re.match(r"@@STAGE (\d+) (\d+) (\S+)", line)
        if m:
            idx, n, sid = int(m.group(1)), int(m.group(2)), m.group(3)
            state, label = INGEST_STAGES.get(sid, ("Processing", sid))
            if sid == "atomic-publish":
                ctx.cancel_allowed = False   # from here the install finishes; cancel never deletes published files
            ctx.report(state=state, stage=sid, label=label, index=idx, count=n)
        elif line.startswith("@@RESULT "):
            try:
                result.update(json.loads(line[9:]))
            except ValueError:
                pass

    rc, tail = ctx.run_stream(cmd, on_line)
    if rc != 0:
        reason = [l.strip() for l in tail if l.strip() and not l.startswith("@@") and not l.startswith("[")]
        raise RuntimeError(reason[-1][:240] if reason else "processing failed (exit %d)" % rc)
    if not result:
        raise RuntimeError("processing ended without a result")
    ctx.artifacts["result"] = {"name": result["name"], "mediaId": result.get("mediaId"), "confidence": result.get("confidence"),
                               "published": bool(result.get("published"))}


def default_processors():
    return [
        Processor("source-verify", 1, [], p_source_verify, "Checking the copy", state="Preparing"),
        Processor("ingest", 1, ["source-verify"], p_ingest, "Processing", state="Processing"),
    ]
