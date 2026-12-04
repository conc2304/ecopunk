#!/usr/bin/env python3
"""Measure the upper-vent brightness gauge slot interiors from the v5 skin shells.

No scaffold export (scaffold_config_v5.json is a Blender input and is not in this repo), so the
shells themselves are the geometry source: every v5 shell bakes the same seven flat-filled recesses
inside the panel (canvas 1280x720, top-left origin, panel x=624 y=68 w=124 h=20, from the product owner).

For each slot we find the half-intensity edge crossing (sub-pixel) between the flat slot fill and the
surrounding bezel, along several rows/columns, take the median, and report PANEL-RELATIVE fractions.
All skins must agree within --tolerance px or the script exits non-zero.

Requires Pillow + numpy:  python3 -m pip install pillow numpy
Usage: measure_brightness_gauge.py [--skins-dir assets/hud/skins] [--tolerance 0.75] [--json]
"""
import argparse, glob, json, os, statistics, sys
import numpy as np
from PIL import Image

PANEL = (624.0, 68.0, 124.0, 20.0)       # x, y, w, h (product owner, scaffold v5)
EST_X0, EST_PITCH, EST_Y, EST_W, EST_H = 631.0, 16.5, 71.0, 12.0, 13.0  # estimates only: used to seed the search
SLOTS = 7


def _edge(line, centre, step, bg_off):
    """Sub-pixel position of the half-way crossing walking from `centre` by `step` (+1/-1)."""
    fill = np.median(line[centre - 1:centre + 2], axis=0)
    bg = line[centre + step * bg_off]
    span = np.linalg.norm(bg - fill)
    if span < 12:
        return None
    i = centre
    while 0 < i < len(line) - 1:
        d = np.linalg.norm(line[i + step] - fill) / span  # 0 = fill, 1 = bezel
        if d >= 0.5:
            d0 = np.linalg.norm(line[i] - fill) / span
            frac = (0.5 - d0) / max(d - d0, 1e-6)
            return i + 0.5 + step * frac  # pixel-centre samples at i+0.5; canvas edge coordinates
        i += step
    return None


def measure(path):
    a = np.array(Image.open(path).convert("RGBA")).astype(float)
    if a[77, 637, 3] < 255:
        return None  # transparent proof shell: no baked recess
    rgb = a[:, :, :3]
    slots = []
    for i in range(SLOTS):
        cx = int(round(EST_X0 + EST_PITCH * i + EST_W / 2))
        cy = int(round(EST_Y + EST_H / 2))
        xs_l, xs_r, ys_t, ys_b = [], [], [], []
        for dy in (-3, -1, 0, 1, 3):
            line = rgb[cy + dy, :, :]
            l, r = _edge(line, cx, -1, 9), _edge(line, cx, +1, 9)
            if l is not None and r is not None:
                xs_l.append(l); xs_r.append(r)
        for dx in (-3, -1, 0, 1, 3):
            line = rgb[:, cx + dx, :]
            t, b = _edge(line, cy, -1, 10), _edge(line, cy, +1, 10)
            if t is not None and b is not None:
                ys_t.append(t); ys_b.append(b)
        if not xs_l or not ys_t:
            raise SystemExit(f"{path}: slot {i} not found")
        slots.append((statistics.median(xs_l), statistics.median(ys_t), statistics.median(xs_r), statistics.median(ys_b)))
    return slots


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--skins-dir", default=os.path.join(os.path.dirname(__file__), "..", "..", "assets", "hud", "skins"))
    ap.add_argument("--tolerance", type=float, default=0.75)
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    results = {}
    for p in sorted(glob.glob(os.path.join(args.skins_dir, "*", "shell.png"))):
        m = measure(p)
        if m is not None:
            results[os.path.basename(os.path.dirname(p))] = m
    if not results:
        sys.exit("no opaque v5 shells found")
    arr = np.array(list(results.values()))              # skins x slots x (l,t,r,b)
    med = np.median(arr, axis=0)
    spread = float(np.abs(arr - med).max())
    px, py, pw, ph = PANEL
    rel = [[(l - px) / pw, (t - py) / ph, (r - l) / pw, (b - t) / ph] for l, t, r, b in med]
    if args.json:
        print(json.dumps({"panel": PANEL, "slotsPanelRelative_xywh": rel}, indent=1))
    else:
        print(f"skins: {', '.join(results)}   max cross-skin deviation: {spread:.2f} px")
        for i, (l, t, r, b) in enumerate(med):
            print(f"slot {i}: x {l:7.2f}..{r:7.2f}  y {t:6.2f}..{b:6.2f}   rel x={rel[i][0]:.5f} y={rel[i][1]:.5f} w={rel[i][2]:.5f} h={rel[i][3]:.5f}")
    if spread > args.tolerance:
        sys.exit(f"FAIL: skins disagree by {spread:.2f} px (> {args.tolerance})")


if __name__ == "__main__":
    main()
