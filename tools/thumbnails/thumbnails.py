#!/usr/bin/env python3
"""Offline thumbnails for the HUD catalog (HUD-007 Stage 3). Development / ingest / deploy preparation
only: the runtime just loads the PNGs, and nothing here runs on the Pi during playback.

    thumbnails.py inventory                  refresh the scene/mode lists from the scene-capture host (macOS)
    thumbnails.py generate                   make what is missing or stale
    thumbnails.py generate --missing-only    only items with no image at all (what deploy.sh runs)
    thumbnails.py generate --media-only      media only (no scene host needed)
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
CAPTURE_RECIPE = "clip=%s,settle=6s,seed=1234" % CAPTURE_MEDIA  # keep in step with sketches/scene-capture/src/main.cpp
# Scenes and modes are captured by a small host that links only the production scene classes, never the whole
# application (sketches/scene-capture).
HOST = ROOT / "sketches/scene-capture"
HOST_BIN = HOST / "bin/scene-capture.app/Contents/MacOS/scene-capture"
HOST_RUN_TIMEOUT = 1800  # seconds


def local_assets_dir():
    # The device-local tree (assets/local): clips uploaded on the Pi. scripts/deploy.sh never touches it.
    d = os.environ.get("ECOPUNK_LOCAL_ASSETS")
    return Path(d).resolve() if d else ROOT / "assets/local"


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
    """MediaCatalog::synthesizeMediaId (fnv1a32 of the path under the media root; the runtime catalogues the
    device-local tree's clips as "local/<file>", so ids are computed from that path there)."""
    if assets_dir() == local_assets_dir():
        rel = "local/" + rel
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


def host_inputs():
    """Every file the scene-capture host was compiled from, as the compiler recorded it (the .d files next to the
    objects), plus the host's own sources and build config. None if the host has never been built. Files outside this
    repository (openFrameworks itself) are not tracked."""
    objdir = HOST / "obj"
    d_files = sorted(objdir.rglob("*.d")) if objdir.is_dir() else []
    if not d_files:
        return None
    files = set()
    for d in d_files:
        text = d.read_text(errors="replace").replace("\\\n", " ")
        for tok in text.partition(":")[2].split():
            if tok.endswith(":"):  # -MP adds an empty phony rule per header ("foo.h:")
                continue
            f = Path(os.path.normpath(HOST / tok))
            if ROOT in f.parents:
                files.add(f)
    files |= {f for f in (HOST / "src").glob("*") if f.is_file() and not f.is_symlink()}
    files |= {HOST / "config.make", HOST / "Makefile", HOST / "addons.make"}
    return sorted(files)


def source_hash():
    """Fingerprint of the code the scene host was built from (None if never built): when it changes, the scene and
    mode list is re-read. Unlike a hash of every source file, it ignores code no scene links (HUD, settings, other
    sketches)."""
    files = host_inputs()
    if files is None:
        return None
    h = hashlib.sha256()
    for f in files:
        h.update(f.relative_to(ROOT).as_posix().encode() + b"\0")
        try:
            h.update(f.read_bytes())
        except OSError:
            h.update(b"<missing>")
        h.update(b"\0")
    return h.hexdigest()[:20]


def host_current():
    """True when the host binary is newer than every input it was built from and its source links are up to date:
    nothing to build, so `make` (and its asset sync scripts) is not even started."""
    if not HOST_BIN.exists():
        return False
    files = host_inputs()
    if files is None:
        return False
    built = HOST_BIN.stat().st_mtime
    try:
        if any(f.stat().st_mtime > built for f in files):
            return False
    except OSError:  # an input was deleted
        return False
    return subprocess.run([sys.executable, str(HOST / "sync-sources.py"), "--check"],
                          capture_output=True, stdin=subprocess.DEVNULL).returncode == 0


def inventory_outdated(p, build=False):
    # Only the real asset tree follows the real source code: a redirected tree (tests, staging) never
    # builds or runs the scene host unless asked with --refresh-inventory.
    if assets_dir() != ROOT / "assets/shared":
        return False
    if not p.inventory.exists():
        return True
    if build and capture_unavailable() is not None:
        return False  # refresh_inventory reports why it cannot run
    current = source_hash()
    if current is None:
        return build  # never built: cannot tell without building
    return read_json(p.inventory, {}).get("sourceHash") != current


_built = None


def capture_unavailable(force_build=False):
    """Why the scene host cannot be used, or None. Builds it only when it is out of date."""
    global _built
    if platform.system() != "Darwin":
        return "scene capture runs on the macOS development machine only"
    if _built is None:
        if not force_build and host_current():
            _built = True
        else:
            # Building replaces the app bundle underneath a running copy, which then crashes.
            if subprocess.run(["pgrep", "-x", "scene-capture"], capture_output=True).returncode == 0:
                return "scene-capture is running; close it and run this again"
            print("building the scene-capture host (make Release) ...", flush=True)
            subprocess.run([sys.executable, str(HOST / "sync-sources.py")], capture_output=True, stdin=subprocess.DEVNULL)
            r = subprocess.run(["make", "-C", str(HOST), "Release"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            _built = r.returncode == 0 and HOST_BIN.exists()
            if not _built:
                print((r.stdout + r.stderr)[-1500:])
    return None if _built else "the scene-capture host did not build"


def run_host(work, mode, wanted=()):
    args = [str(HOST_BIN), mode, str(work)]
    if mode == "capture":
        (work / "wanted.txt").write_text("".join(k + "\n" for k in sorted(wanted)))
        args.append(CAPTURE_MEDIA)
    try:
        r = subprocess.run(args, capture_output=True, text=True, stdin=subprocess.DEVNULL, cwd=str(HOST),
                           timeout=HOST_RUN_TIMEOUT)
    except subprocess.TimeoutExpired:
        return 1, "scene-capture did not finish within %d s" % HOST_RUN_TIMEOUT
    lines = [l for l in (r.stdout + r.stderr).splitlines() if "[capture]" in l and ("FAIL" in l or "UNSUPPORTED" in l)]
    return r.returncode, "\n".join(lines)[-1500:] or (r.stdout + r.stderr)[-1500:]


def refresh_inventory(p):
    why = capture_unavailable()
    if why:
        print("inventory not refreshed: " + why)
        return False
    built_from = source_hash()
    with tempfile.TemporaryDirectory(prefix="thumb-inventory-") as td:
        rc, log = run_host(Path(td), "inventory")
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
    if scenes_wanted and (args.refresh_inventory or inventory_outdated(p, build=True)):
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
                rc, log = run_host(td, "capture", [i["key"] for i in captures])
                if rc != 0:
                    print("capture run reported failures (rc=%d):\n%s" % (rc, log))
                for item in captures:
                    shot = td / "captures" / (item["key"] + ".png")
                    if png_size(shot) == (WIDTH, HEIGHT):
                        install(shot, p.output(item["key"]))
                        records[item["key"]] = record_for(p, item, "runtime-capture:" + CAPTURE_RECIPE)
                        counts["generated"] += 1
                    else:
                        fail(item, "the scene host produced no image")

    new_manifest = {"schemaVersion": 1, "items": records}
    if not p.manifest.exists() or read_json(p.manifest, None) != new_manifest:
        write_json(p.manifest, new_manifest)
    print(", ".join("%s %d" % (k, v) for k, v in counts.items()) + "  (%.1fs)" % (time.time() - t0))
    for f in failures:
        print("  FAILED " + f)
    if inventory_failed:
        print("  FAILED inventory: new scenes or modes may be missing from this run")
    return 3 if failures or inventory_failed else 0


def roster_differences():
    """Scene classes ExperienceRuntime registers vs the ones the scene-capture host constructs (same order)."""
    try:
        src = ROOT / "sketches/experience_runtime/src"
        header = (src / "ExperienceRuntime.h").read_text()
        member_class = dict((m, c) for c, m in re.findall(r"^\s*(\w+Scene)\s+(\w+)_;", header, re.M))
        runtime = [member_class.get(m, m) for m in re.findall(r"registerProductionScene\(\s*&(\w+)_", (src / "ExperienceRuntime.cpp").read_text())]
        host = re.findall(r"std::make_unique<(\w+)>", (HOST / "src/SceneRoster.cpp").read_text())
    except OSError:
        return []
    if runtime == host:
        return []
    out = ["scene-capture's SceneRoster.cpp differs from ExperienceRuntime's registered scenes:"]
    out += ["  only in the runtime: " + c for c in runtime if c not in host]
    out += ["  only in the host: " + c for c in host if c not in runtime]
    if not set(runtime) ^ set(host):
        out.append("  same scenes, different order")
    return out


def verify(args):
    p = Paths()
    records = read_json(p.manifest, {"items": {}})["items"]
    problems = []
    inventory = p.inventory.exists()
    if not inventory:
        problems.append("no inventory.json: scene and mode thumbnails cannot be checked (run `inventory`)")
    elif inventory_outdated(p):
        print("note: source code changed since inventory.json was read; `generate` or `inventory` picks up new scenes or modes")
    problems.extend(roster_differences())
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
        # Scene and mode images come from the capture host, which is built on the development machine. A clip's
        # image is one ffmpeg frame, so the board can make those itself (uploads on the device).
        if platform.system() == "Linux" and platform.machine().startswith(("arm", "aarch")) and not args.media_only:
            print("error: scene and mode thumbnails are generated on the development machine, not on the target board "
                  "(use --media-only for clips)", file=sys.stderr)
            return 2
        return generate(args)
    if args.command == "verify":
        return verify(args)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
