#!/usr/bin/env python3
"""Offline thumbnails for the HUD catalog (HUD-007 Stage 3). Development / ingest / deploy preparation
only: the runtime just loads the PNGs, and nothing here runs on the Pi during playback.

    thumbnails.py inventory                  refresh the scene/mode lists from the built runtime (macOS)
    thumbnails.py generate                   make what is missing or stale
    thumbnails.py generate --missing-only    only items with no image at all (what deploy.sh runs)
    thumbnails.py generate --media-only      media only (no runtime needed)
    thumbnails.py generate --only media:Snail.mp4 --only scene:optical-lens --only mode:optical-lens/bounce
    thumbnails.py generate --force [...]     regenerate even if current (never over a curated/manual image)
    thumbnails.py verify [--strict]          preflight report; warnings only unless --strict

Layout (assets/shared/thumbnails/), keyed by stable IDs, never titles:
    scenes/<sceneId>.png   modes/<sceneId>/<modeId>.png   media/<mediaId>.png   (320x180 PNG)
    curated/<same path>    hand-made images; they always win
    overrides.json         optional {"media": {"<file or mediaId>": {"timeSeconds": 12.5}}}
    inventory.json         what the runtime owners list (written by `inventory` / scene capture)
    manifest.json          per item: source, fingerprint, spec version, output hash, status, time
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPEC_VERSION = 1
WIDTH, HEIGHT = 320, 180
DEFAULT_POSITION = 0.30  # fraction of the clip
CAPTURE_MEDIA = "Neon_Drip.mp4"  # the clip playing in every scene and mode capture
CAPTURE_RECIPE = "clip=%s,settle=6s,seed=1234" % CAPTURE_MEDIA  # keep in step with hud_catalog_harness.cpp
SKETCH = ROOT / "sketches/experience_runtime"
HARNESS = SKETCH / "test/hud_catalog_desktop/run.sh"


def assets_dir():
    # THUMBNAIL_ASSETS_DIR redirects to another assets/shared tree (tests, ingest tests).
    d = os.environ.get("THUMBNAIL_ASSETS_DIR")
    return Path(d).resolve() if d else ROOT / "assets/shared"


class Paths:
    def __init__(self):
        a = assets_dir()
        self.media = a / "media"
        self.root = a / "thumbnails"
        self.manifest = self.root / "manifest.json"
        self.inventory = self.root / "inventory.json"
        self.overrides = self.root / "overrides.json"

    def output(self, key):
        return self.root / (key + ".png")

    def curated(self, key):
        return self.root / "curated" / (key + ".png")


# ---- identity (the same rules as the runtime) ------------------------------------------------

def safe_id(s):
    s = re.sub(r"[^A-Za-z0-9._-]", "_", s)  # hudpresent::thumbnailSafeId
    return "_" + s[1:] if s.startswith(".") else s


def media_id(rel):
    """MediaCatalog::synthesizeMediaId (fnv1a32 of the path under assets/shared/media)."""
    h = 2166136261
    for b in rel.encode():
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return "media.auto.%08x" % h


# ---- files -----------------------------------------------------------------------------------

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fingerprint(*parts):
    return hashlib.sha256(json.dumps(parts, sort_keys=True).encode()).hexdigest()[:20]


def png_size(path):
    try:
        with open(path, "rb") as f:
            head = f.read(24)
    except OSError:
        return None
    if len(head) != 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", head[16:24])


def read_json(path, default):
    if not path.exists():
        return default
    return json.loads(path.read_text())


def write_json(path, doc):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name("." + path.name + ".tmp")
    tmp.write_text(json.dumps(doc, indent=2, sort_keys=True) + "\n")
    os.replace(tmp, path)


def install(source, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_name("." + dest.name + ".part")
    shutil.copyfile(source, tmp)
    os.replace(tmp, dest)


# ---- inventory -------------------------------------------------------------------------------

def media_items(p, overrides):
    items = []
    if not p.media.is_dir():
        return items
    by_media = overrides.get("media", {})
    for f in sorted(p.media.iterdir()):
        if f.suffix.lower() != ".mp4" or f.name.startswith("."):
            continue
        mid = media_id(f.name)
        o = by_media.get(f.name) or by_media.get(mid) or {}
        items.append({"key": "media/" + safe_id(mid), "category": "media", "id": mid, "sceneId": None, "file": f,
                      "time": o.get("timeSeconds"), "position": o.get("position", DEFAULT_POSITION)})
    return items


def scene_items(p):
    items = []
    for s in read_json(p.inventory, {}).get("scenes", []):
        sid = s["sceneId"]
        items.append({"key": "scenes/" + safe_id(sid), "category": "scene", "id": sid, "sceneId": sid,
                      "fingerprint": fingerprint(SPEC_VERSION, CAPTURE_RECIPE, sid, s.get("title"))})
        for m in s.get("modes", []):
            items.append({"key": "modes/%s/%s" % (safe_id(sid), safe_id(m["modeId"])), "category": "mode",
                          "id": m["modeId"], "sceneId": sid, "available": m.get("available", True),
                          "fingerprint": fingerprint(SPEC_VERSION, CAPTURE_RECIPE, sid, m["modeId"], m.get("title"))})
    return items


def all_items(p):
    items = scene_items(p) + media_items(p, read_json(p.overrides, {}))
    for it in items:
        if it["category"] == "media":
            it["fingerprint"] = fingerprint(SPEC_VERSION, sha256_file(it["file"]), it["time"], it["position"])
    return items


def state_of(p, item, record):
    """current | curated | manual | missing | stale | invalid"""
    out, curated = p.output(item["key"]), p.curated(item["key"])
    if curated.exists():
        if png_size(curated) != (WIDTH, HEIGHT):
            return "invalid"
        return "curated" if out.exists() and sha256_file(out) == sha256_file(curated) else "stale"
    if not out.exists():
        return "missing"
    if png_size(out) != (WIDTH, HEIGHT):
        return "invalid"
    # An image this tool did not write (or that was edited since) is someone's work: keep it.
    if not record or record.get("outputSha256") != sha256_file(out):
        return "manual"
    if record.get("source") == "curated":
        return "stale"  # the curated source was removed
    return "current" if record.get("fingerprint") == item["fingerprint"] else "stale"


def record_for(p, item, source, status="ok", message=None, fp=None):
    out = p.output(item["key"])
    return {"category": item["category"], "id": item["id"], "sceneId": item["sceneId"], "output": item["key"] + ".png",
            "source": source, "fingerprint": fp or item["fingerprint"], "specVersion": SPEC_VERSION,
            "outputSha256": sha256_file(out) if status == "ok" and out.exists() else None,
            "status": status, "message": message, "generatedAt": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}


# ---- generators ------------------------------------------------------------------------------

def extract_frame(item, dest):
    src = item["file"]
    probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(src)],
                           capture_output=True, text=True, stdin=subprocess.DEVNULL)
    try:
        duration = float(probe.stdout.strip())
    except ValueError:
        raise RuntimeError("unreadable media: " + (probe.stderr.strip()[:200] or "no duration"))
    at = item["time"] if item["time"] is not None else duration * item["position"]
    if not 0 <= at < duration:
        raise RuntimeError("capture time %.2fs is outside the clip (%.2fs)" % (at, duration))
    vf = "scale=%d:%d:force_original_aspect_ratio=increase,crop=%d:%d" % (WIDTH, HEIGHT, WIDTH, HEIGHT)
    r = subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", "%.3f" % at, "-i", str(src), "-frames:v", "1", "-vf", vf,
                        "-pix_fmt", "rgb24", "-f", "image2", "-c:v", "png", str(dest)],
                       capture_output=True, text=True, stdin=subprocess.DEVNULL)
    if r.returncode != 0 or png_size(dest) != (WIDTH, HEIGHT):
        raise RuntimeError("ffmpeg failed: " + (r.stderr.strip()[:200] or "no frame decoded"))


def source_hash():
    """Fingerprint of the code a scene or mode can come from: when it changes, the inventory is re-read."""
    h = hashlib.sha256()
    roots = [ROOT / "shared/src"] + sorted(ROOT.glob("sketches/*/src"))
    for f in sorted(f for r in roots for f in r.rglob("*") if f.suffix in (".cpp", ".h", ".mm") and f.is_file()):
        rel = f.relative_to(ROOT)
        if "test" not in rel.parts:
            h.update(rel.as_posix().encode() + b"\0" + f.read_bytes() + b"\0")
    return h.hexdigest()[:20]


def inventory_outdated(p):
    # Only the real asset tree follows the real source code: a redirected tree (tests, staging) never
    # builds or runs the application unless asked with --refresh-inventory.
    if assets_dir() != ROOT / "assets/shared":
        return False
    return not p.inventory.exists() or read_json(p.inventory, {}).get("sourceHash") != source_hash()


_built = None


def capture_unavailable():
    """Why the runtime cannot be used, or None. Builds it first (incrementally), so it matches the source."""
    global _built
    if platform.system() != "Darwin":
        return "runtime capture runs on the macOS development machine only"
    if _built is None:
        # Building replaces the app bundle underneath a running application, which then crashes.
        if subprocess.run(["pgrep", "-x", "experience_runtime"], capture_output=True).returncode == 0:
            return "the application is running; close it and run this again"
        print("building the runtime (make Release) ...", flush=True)
        r = subprocess.run(["make", "-C", str(SKETCH), "Release"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
        _built = r.returncode == 0
        if not _built:
            print((r.stdout + r.stderr)[-1500:])
    return None if _built else "the runtime did not build"


def run_harness(work, mode, wanted=()):
    (work / "wanted.txt").write_text("".join(k + "\n" for k in sorted(wanted)))
    (work / "capture-media.txt").write_text(CAPTURE_MEDIA + "\n")
    r = subprocess.run([str(HARNESS), str(work), mode], capture_output=True, text=True, stdin=subprocess.DEVNULL)
    return r.returncode, (r.stdout + r.stderr)[-1500:]


def refresh_inventory(p):
    why = capture_unavailable()
    if why:
        print("inventory not refreshed: " + why)
        return False
    built_from = source_hash()
    with tempfile.TemporaryDirectory(prefix="thumb-inventory-") as td:
        rc, log = run_harness(Path(td), "inventory")
        produced = Path(td) / "inventory.json"
        if rc != 0 or not produced.exists():
            print("inventory run failed (rc=%d):\n%s" % (rc, log))
            return False
        doc = json.loads(produced.read_text())
        write_json(p.inventory, {"schemaVersion": 1, "sourceHash": built_from, "scenes": doc["scenes"]})
    n = sum(len(s["modes"]) for s in doc["scenes"])
    print("inventory: %d scenes, %d modes" % (len(doc["scenes"]), n))
    return True


# ---- commands --------------------------------------------------------------------------------

def selected(item, only, p):
    if not only:
        return True
    for sel in only:
        kind, _, rest = sel.partition(":")
        if kind != item["category"]:
            continue
        if not rest:
            return True
        if kind == "media" and rest in (item["id"], item["file"].name):
            return True
        if kind == "scene" and rest == item["id"]:
            return True
        if kind == "mode" and rest in ("%s/%s" % (item["sceneId"], item["id"]), item["sceneId"]):
            return True
    return False


def generate(args):
    p = Paths()
    t0 = time.time()
    inventory_failed = False
    scenes_wanted = not args.media_only and (not args.only or any(o.partition(":")[0] != "media" for o in args.only))
    if scenes_wanted and (args.refresh_inventory or inventory_outdated(p)):
        inventory_failed = not refresh_inventory(p)
    items = [i for i in all_items(p) if selected(i, args.only, p) and not (args.media_only and i["category"] != "media")]
    if args.only and not items:
        print("error: nothing matches " + ", ".join(args.only), file=sys.stderr)
        return 2
    manifest = read_json(p.manifest, {"schemaVersion": 1, "items": {}})
    records = manifest["items"]
    counts = {"generated": 0, "curated": 0, "unchanged": 0, "preserved": 0, "unsupported": 0, "failed": 0}
    failures, captures = [], []

    def fail(item, why):
        counts["failed"] += 1
        failures.append("%s: %s" % (item["key"], why))
        if not p.output(item["key"]).exists():  # an older good image keeps its record
            records[item["key"]] = record_for(p, item, "none", "failed", why)

    for item in items:
        key = item["key"]
        state = state_of(p, item, records.get(key))
        curated = p.curated(key)
        if args.missing_only and p.output(key).exists():
            counts["unchanged"] += 1
        elif curated.exists():
            if state == "invalid":
                fail(item, "curated image is not a %dx%d PNG" % (WIDTH, HEIGHT))
            elif state == "curated" and key in records:
                counts["unchanged"] += 1
            else:
                install(curated, p.output(key))
                records[key] = record_for(p, item, "curated", fp=sha256_file(curated)[:20])
                counts["curated"] += 1
        elif state == "manual":
            counts["preserved"] += 1
        elif state == "current" and not args.force:
            counts["unchanged"] += 1
        elif item["category"] == "media":
            with tempfile.TemporaryDirectory(prefix="thumb-") as td:
                tmp = Path(td) / "frame.png"
                try:
                    extract_frame(item, tmp)
                except (RuntimeError, OSError) as e:
                    fail(item, str(e))
                    continue
                install(tmp, p.output(key))
            records[key] = record_for(p, item, "ffmpeg")
            counts["generated"] += 1
        elif not item.get("available", True):
            counts["unsupported"] += 1
            records[key] = record_for(p, item, "none", "unsupported", "the scene reports this mode unavailable")
        else:
            captures.append(item)

    if captures:
        why = capture_unavailable()
        if why:
            for item in captures:
                fail(item, why)
        else:
            with tempfile.TemporaryDirectory(prefix="thumb-capture-") as td:
                td = Path(td)
                rc, log = run_harness(td, "capture", [i["key"] for i in captures])
                if rc != 0:
                    print("capture run reported failures (rc=%d):\n%s" % (rc, log))
                for item in captures:
                    shot = td / "captures" / (item["key"] + ".png")
                    if png_size(shot) == (WIDTH, HEIGHT):
                        install(shot, p.output(item["key"]))
                        records[item["key"]] = record_for(p, item, "runtime-capture:" + CAPTURE_RECIPE)
                        counts["generated"] += 1
                    else:
                        fail(item, "the runtime produced no image")

    new_manifest = {"schemaVersion": 1, "items": records}
    if not p.manifest.exists() or read_json(p.manifest, None) != new_manifest:
        write_json(p.manifest, new_manifest)
    print(", ".join("%s %d" % (k, v) for k, v in counts.items()) + "  (%.1fs)" % (time.time() - t0))
    for f in failures:
        print("  FAILED " + f)
    if inventory_failed:
        print("  FAILED inventory: new scenes or modes may be missing from this run")
    return 3 if failures or inventory_failed else 0


def verify(args):
    p = Paths()
    records = read_json(p.manifest, {"items": {}})["items"]
    problems = []
    inventory = p.inventory.exists()
    if not inventory:
        problems.append("no inventory.json: scene and mode thumbnails cannot be checked (run `inventory`)")
    elif inventory_outdated(p):
        print("note: source code changed since inventory.json was read; `generate` or `inventory` picks up new scenes or modes")
    items = all_items(p)
    totals = {}
    for item in items:
        state = state_of(p, item, records.get(item["key"]))
        if not item.get("available", True) and state == "missing":
            state = "unsupported"
        t = totals.setdefault(item["category"], {})
        t[state] = t.get(state, 0) + 1
        if state in ("missing", "stale", "invalid"):
            problems.append("%-7s %s%s" % (state, item["key"], " (%s)" % item["file"].name if item["category"] == "media" else ""))
    expected = {i["key"] + ".png" for i in items}
    for f in sorted(p.root.rglob("*.png")) if p.root.exists() else []:
        rel = f.relative_to(p.root).as_posix()
        if not rel.startswith("curated/") and rel not in expected and (inventory or rel.startswith("media/")):
            print("note: orphaned thumbnail " + rel)
    for category in ("scene", "mode", "media"):
        t = totals.get(category, {})
        print("%-6s %3d items: %s" % (category, sum(t.values()), ", ".join("%s %d" % kv for kv in sorted(t.items())) or "-"))
    if problems:
        print("WARNING: %d thumbnail problem(s); the catalog shows placeholders for missing images:" % len(problems))
        for line in problems[:40]:
            print("  " + line)
        if len(problems) > 40:
            print("  ... and %d more" % (len(problems) - 40))
    else:
        print("thumbnails: PASS (%s)" % p.root)
    return 1 if problems and args.strict else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command")
    sub.add_parser("inventory")
    g = sub.add_parser("generate")
    g.add_argument("--only", action="append", help="media[:file|id], scene[:id] or mode[:scene[/mode]]; repeatable")
    g.add_argument("--media-only", action="store_true")
    g.add_argument("--force", action="store_true")
    g.add_argument("--missing-only", action="store_true", help="leave every existing image alone, stale ones included")
    g.add_argument("--refresh-inventory", action="store_true")
    v = sub.add_parser("verify")
    v.add_argument("--strict", action="store_true", help="exit 1 on any problem (not used by deployment)")
    args = ap.parse_args()
    if args.command == "inventory":
        return 0 if refresh_inventory(Paths()) else 1
    if args.command == "generate":
        if platform.system() == "Linux" and platform.machine().startswith(("arm", "aarch")):
            print("error: thumbnails are generated on the development machine, not on the target board", file=sys.stderr)
            return 2
        return generate(args)
    if args.command == "verify":
        return verify(args)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
