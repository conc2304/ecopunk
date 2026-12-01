#!/usr/bin/env python3
"""Generates docs/hud-art/blueprint-v5-reference/ (layout "hud-layout-balanced-observatory").

The geometry authority for v5 is the REGIONS / DECOR tables below. Kept regions inherit role, normalized
form and names from the v4 export; v4 itself is only read. Needs ImageMagick (`magick`) for the PNGs.
Usage:  python3 tools/hud-schematic/make_layout_reference.py
"""
import json
import math
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
V4 = ROOT / "docs/hud-art/blueprint-v4-reference/regions.json"
OUT = ROOT / "docs/hud-art/blueprint-v5-reference"
FONT = "/System/Library/Fonts/Menlo.ttc"
LAYOUT_ID = "hud-layout-balanced-observatory"
W, H = 1280, 720

# id, group, (x, y, w, h) px; None = exactly the v4 rectangle. Order = reading order (= "index").
REGIONS = [
    ("universal.scene_title",     "scene",     None),
    ("universal.media_title",     "scene",     None),
    ("universal.activity",        "scene",     (844.8, 115.2, 409.6, 43.2)),
    ("universal.effect_summary",  "scene",     (844.8, 165.6, 409.6, 43.2)),
    ("universal.primary_state",   "media",     (844.8, 230.4, 409.6, 43.2)),
    ("universal.timing",          "media",     (844.8, 280.8, 409.6, 36.0)),
    ("universal.activity_trace",  "media",     (844.8, 324.0, 409.6, 230.4)),
    ("flexible.primary",          "telemetry", (844.8, 561.6, 409.6, 57.6)),
    ("flexible.secondary_b",      "telemetry", (313.6, 648.0, 192.0, 43.2)),
    ("controls.fullscreen",       "utility",   (641.6, 633.6, 72.0, 72.0)),
    ("controls.menu",             "utility",   (721.6, 633.6, 72.0, 72.0)),
    ("overlay.health",            "top_bar",   None),
    ("overlay.transition",        "top_bar",   None),
    ("media_viewport",            "viewport",  None),
]
# Non-functional areas the shell art may decorate freely. Not runtime regions.
DECOR = [
    ("decor.name_plaque",      (294.4, 21.6, 537.6, 81.6),  "application / experience name plaque"),
    ("decor.vent_column",      (804.8, 115.2, 28.8, 504.0), "vent details between viewport and right rail"),
    ("decor.vent_foot",        (804.8, 633.6, 28.8, 72.0),  "small vent / corner accent"),
    ("decor.specimen_chamber", (844.8, 626.4, 409.6, 79.2), "specimen chamber / ornamental tray"),
]
REMOVED = {
    "universal.secondary_trace": "merged into universal.activity_trace (one frame metrics region)",
    "flexible.secondary_a": "Active Time removed from this layout",
    "controls.scene_previous": "replaced by the in-place scene selector",
    "controls.scene_next": "replaced by the in-place scene selector",
    "controls.mode": "replaced by the in-place mode selector",
    "controls.media_previous": "replaced by the in-place media selector",
    "controls.media_next": "replaced by the in-place media selector",
}
NOTES = {
    "universal.primary_state": "media title, sample counter, playback progress",
    "universal.timing": "visual activity bar, directly below the media title",
    "universal.activity_trace": "frame metrics: three stacked Color Observatory rows",
    "flexible.primary": "five quiet dials under the frame metrics: FPS, FRAME MAX, CPU, GPU TEMP, RSS",
    "flexible.secondary_b": "clock and date, centred under the media viewport",
}
COLORS = {"scene": "#2a9d8f", "media": "#c9893b", "telemetry": "#4c86c6", "utility": "#d6c34a",
          "top_bar": "#a85aa8", "viewport": "#6b7686"}
OVERLAP_ALLOWED = {frozenset(("overlay.transition", "media_viewport"))}  # canonical since v1


def overlap(a, b):
    w = min(a[0] + a[2], b[0] + b[2]) - max(a[0], b[0])
    h = min(a[1] + a[3], b[1] + b[3]) - max(a[1], b[1])
    return w * h if w > 1e-6 and h > 1e-6 else 0.0


def build():
    v4 = json.loads(V4.read_text())
    old = {r["id"]: r for r in v4["regions"]}
    regions = []
    for index, (rid, group, px) in enumerate(REGIONS, 1):
        r = dict(old[rid])
        r["index"] = index
        r["group"] = group
        if px is not None:
            r["px"] = list(px)
            r["normalized"] = [px[0] / W, px[1] / H, px[2] / W, px[3] / H]
        if rid == "universal.primary_state":
            r["alias"] = "media_title"
        if rid == "universal.activity_trace":
            r["alias"] = "frame_metrics"
        r["note"] = NOTES.get(rid, "")
        r["scope"] = "production (" + group + ")"
        regions.append(r)
    faces = {}
    for r in regions:
        if r["role"] == "Controls":
            x, y = r["px"][0], r["px"][1]
            faces[r["id"]] = [round(x - 4), round(y - 4), 80, 80]
    doc = {
        "layoutId": LAYOUT_ID,
        "status": "IMPLEMENTED as the runtime default (owner-authorized 2026-11-30); Architecture record pending",
        "blueprintId": v4["blueprintId"],
        "blueprintVersion": 3,
        "blueprintVersionStatus": "runtime default; supersedes 2",
        "source": "tools/hud-schematic/make_layout_reference.py, compared with blueprint-v4-reference",
        "canvas": v4["canvas"],
        "mediaViewportMesh": v4["mediaViewportMesh"],
        "buttonFace": dict(v4["buttonFace"], rectsPx=faces),
        "reactiveArtwork": {},
        "presentation": {"canonicalRegions": len(regions), "production": len(regions), "fullProfileOnly": 0},
        "regions": regions,
        "decorativeZones": [{"id": i, "px": list(p), "purpose": t} for i, p, t in DECOR],
        "removedRegions": [{"id": i, "v4px": old[i]["px"], "reason": t} for i, t in REMOVED.items()],
    }
    return v4, old, doc


def verify(v4, old, doc):
    results = []

    def check(name, ok, detail=""):
        results.append((bool(ok), name + (" - " + detail if detail else "")))

    new = {r["id"]: r for r in doc["regions"]}
    same = lambda i: all(math.isclose(a, b, abs_tol=0.01) for a, b in zip(new[i]["px"], old[i]["px"]))
    check("14 regions, each a v4 ID, none duplicated", len(new) == 14 == len(doc["regions"]) and set(new) <= set(old))
    check("kept + removed = every v4 region", set(new) | set(REMOVED) == set(old) and not set(new) & set(REMOVED))
    check("top bar identical to v4", same("overlay.health") and same("overlay.transition"))
    check("media viewport identical to v4 (rectangle and mesh)", same("media_viewport") and doc["mediaViewportMesh"] == v4["mediaViewportMesh"])
    check("scene title and mode identical to v4", same("universal.scene_title") and same("universal.media_title"))
    check("Active Time has no region", "flexible.secondary_a" not in new)
    rects = [(i, r["px"]) for i, r in new.items()]
    check("every region inside 1280x720", all(p[0] >= 0 and p[1] >= 0 and p[0] + p[2] <= W + 0.01 and p[1] + p[3] <= H + 0.01 for _, p in rects))
    bad = [(a, b) for n, (a, p) in enumerate(rects) for b, q in rects[n + 1:] if overlap(p, q) and frozenset((a, b)) not in OVERLAP_ALLOWED]
    check("no region overlap except the canonical log/viewport one", not bad, str(bad) if bad else "")
    bad = [(d, i) for d, p, _ in DECOR for i, q in rects if overlap(p, q)]
    check("decorative zones clear of every region", not bad, str(bad) if bad else "")
    rail = [r for r in doc["regions"] if r["group"] in ("scene", "media")]
    ys = [(r["px"][1], r["px"][1] + r["px"][3]) for r in rail]
    check("right rail reads top to bottom in index order", all(b[0] >= a[1] for a, b in zip(ys, ys[1:])))
    t, a = new["universal.primary_state"]["px"], new["universal.timing"]["px"]
    check("media title directly above activity", math.isclose(a[1] - (t[1] + t[3]), 7.2, abs_tol=0.01) and t[0] == a[0])
    sm = new["universal.effect_summary"]["px"]
    check("wider gap separates scene and media blocks", t[1] - (sm[1] + sm[3]) > 7.2 + 1)
    vp = new["media_viewport"]["px"]
    strip = [r["px"] for r in doc["regions"] if r["group"] == "utility" or r["id"] == "flexible.secondary_b"]
    fm, rm = new["universal.activity_trace"]["px"], new["flexible.primary"]["px"]
    check("runtime metrics directly under the frame metrics, ending level with the viewport", math.isclose(rm[1] - (fm[1] + fm[3]), 7.2, abs_tol=0.01) and rm[0] == fm[0] and math.isclose(rm[1] + rm[3], new["media_viewport"]["px"][1] + new["media_viewport"]["px"][3], abs_tol=0.01))
    d = new["flexible.secondary_b"]["px"]
    check("date/time centred under the media viewport", math.isclose(d[0] + d[2] / 2, new["media_viewport"]["px"][0] + new["media_viewport"]["px"][2] / 2, abs_tol=0.01))
    check("bottom strip is below and within the viewport width", all(p[1] >= vp[1] + vp[3] and p[0] >= vp[0] - 0.01 and p[0] + p[2] <= vp[0] + vp[2] + 0.01 for p in strip))
    check("telemetry keeps the v4 dial column width (81.92 px)", math.isclose(new["flexible.primary"]["px"][2] / 5, 81.92, abs_tol=0.01))
    f = list(doc["buttonFace"]["rectsPx"].values())
    check("only fullscreen and menu remain; faces do not overlap", len(f) == 2 and not overlap(f[0], f[1]))
    return results


def draw(doc, name, style):
    sheet = style in ("schematic", "production")
    cmd = ["magick", "-size", f"{W}x{H}", "xc:#121315" if sheet else "xc:none", "-font", FONT]
    rect = lambda p: f"rectangle {p[0]:.1f},{p[1]:.1f} {p[0] + p[2] - 1:.1f},{p[1] + p[3] - 1:.1f}"

    def shape(p, fill, stroke, dash=False):
        nonlocal cmd
        cmd += ["-fill", fill, "-stroke", stroke, "-strokewidth", "1"]
        cmd += ["-draw", ("stroke-dasharray 5 4 " if dash else "") + rect(p)]

    def text(x, y, s, color="#ffffff", size=11):
        nonlocal cmd
        cmd += ["-stroke", "none", "-fill", color, "-pointsize", str(size), "-annotate", f"+{x:.0f}+{y:.0f}", s]

    def viewport(p, fill, stroke):
        nonlocal cmd
        x, y, w, h = p
        R, B, r, bev = x + w - 1, y + h - 1, 18, 42
        path = (f"path 'M {x + r},{y} L {R - r},{y} A {r},{r} 0 0 1 {R},{y + r} L {R},{B - bev} L {R - bev},{B} "
                f"L {x + r},{B} A {r},{r} 0 0 1 {x},{B - r} L {x},{y + r} A {r},{r} 0 0 1 {x + r},{y} Z'")
        cmd += ["-fill", fill, "-stroke", stroke, "-strokewidth", "1", "-draw", path]

    for r in sorted(doc["regions"], key=lambda r: r["group"] != "viewport"):  # viewport first (drawn under)
        color = COLORS[r["group"]]
        fill = {"schematic": color + "99", "production": "#2a2d31", "wireframe": "none", "constraints": "#ff3b3b55"}[style]
        stroke = {"schematic": "#ffffff", "production": "#555a61", "wireframe": "#ffffff", "constraints": "#ff3b3b"}[style]
        if r["id"] == "media_viewport":
            viewport(r["px"], fill, stroke)
        else:
            shape(r["px"], fill, stroke)
    if style == "schematic":
        for d in doc["decorativeZones"]:
            p = d["px"]
            shape(p, "none", "#7fbf7f", dash=True)
            if p[2] > 100:
                text(p[0] + 8, p[1] + 18, d["id"], "#7fbf7f", 12)
                text(p[0] + 8, p[1] + 34, d["purpose"], "#7fbf7f", 10)
        for r in doc["regions"]:
            p = r["px"]
            if r["id"] == "media_viewport":
                text(40, 170, f"{doc['layoutId']}  (blueprint 3)", size=15)
                for n, q in enumerate(doc["regions"]):
                    b = q["px"]
                    text(40, 196 + 17 * n, f"{q['index']:<4}{q['id']:<27} {b[0]:6.1f},{b[1]:5.1f} {b[2]:5.1f}x{b[3]:5.1f}  {q.get('alias', q['displayName'])}")
                text(40, 470, "teal scene   amber media   blue telemetry   yellow utility   magenta top bar", "#c8ccd2")
                text(40, 488, "dashed green = decorative shell zone (not a runtime region)", "#7fbf7f")
            else:
                label = f"#{r['index']} {r.get('alias', r['displayName'])}" if p[2] > 100 else f"#{r['index']}"
                text(p[0] + 5, p[1] + 14, label)
                if r["role"] == "Controls":
                    text(p[0] + 5, p[1] + 44, r["id"].split(".")[1], size=10)
        text(844.8 + 330, 224, "media block", "#c9893b", 10)
    cmd.append(str(OUT / name))
    subprocess.run(cmd, check=True)


def main():
    v4, old, doc = build()
    results = verify(v4, old, doc)
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "regions.json").write_text(json.dumps(doc, indent=4) + "\n")
    crosswalk = []
    new = {r["id"]: r for r in doc["regions"]}
    for rid, o in old.items():
        n = new.get(rid)
        a = [round(v, 1) for v in o["px"]]
        b = [round(v, 1) for v in n["px"]] if n else None
        change = "removed" if n is None else "unchanged" if a == b else "moved" if a[2:] == b[2:] else "moved+resized"
        crosswalk.append({"id": rid, "name": o["displayName"], "v4px": a, "v5px": b, "change": change})
    (OUT / "crosswalk-v4-v5.json").write_text(json.dumps({"from": "blueprint-v4-reference", "to": LAYOUT_ID, "regions": crosswalk}, indent=2) + "\n")
    for style in ("schematic", "production", "wireframe", "constraints"):
        draw(doc, f"hud_reference_{style}_1280x720.png", style)
    passed = sum(ok for ok, _ in results)
    lines = [("PASS " if ok else "FAIL ") + s for ok, s in results]
    lines.append(f"RESULT: {passed} passed, {len(results) - passed} failed")
    (OUT / "verification.txt").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))
    for c in crosswalk:
        print(f"{c['id']:<27} {c['change']:<14} {c['v4px']} -> {c['v5px']}")
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
