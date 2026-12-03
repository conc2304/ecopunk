#pragma once
// Reflection helpers shared by Symmetry Lattice and Reflection Strata. No GL, no HUD types beyond Schematic.
//
// An orientation is two independent reflection bits: bit 0 = FlipX, bit 1 = FlipY.
//   0 Identity, 1 FlipX, 2 FlipY, 3 FlipXY.
#include "SymbioticFrame.h"

namespace symbio {

constexpr int kOrientations = 4;
inline bool flipsX(int o) { return (o & 1) != 0; }
inline bool flipsY(int o) { return (o & 2) != 0; }
inline const char* orientationName(int o) {
	static const char* n[kOrientations] = {"I", "X", "Y", "XY"};
	return n[o & 3];
}

// Global reflection of the full frame (canvas, height units): FlipX is x -> W - x, FlipY is y -> 1 - y.
inline Affine globalReflection(int o) {
	const Affine fx = Affine::flipX(kAspect * 0.5f), fy = Affine::flipY(0.5f);
	if (flipsX(o) && flipsY(o)) return fx.after(fy);
	if (flipsX(o)) return fx;
	if (flipsY(o)) return fy;
	return Affine{};
}

// An asymmetric corner glyph (a "Gamma") that reads as four distinct shapes without colour:
// Identity: top + left arms; FlipX: top + right; FlipY: bottom + left; FlipXY: bottom + right.
// Drawn inside the square [x, x+size] x [y, y+size] (canvas height units).
inline void cornerGlyph(Schematic& s, int orientation, float x, float y, float size, Schematic::Role role, float alpha) {
	const float x0 = flipsX(orientation) ? x + size : x, x1 = flipsX(orientation) ? x : x + size;
	const float y0 = flipsY(orientation) ? y + size : y, y1 = flipsY(orientation) ? y : y + size;
	// corner at (x0, y0); arms run to (x1, y0) and (x0, y1)
	const Vec2 p[3] = {{x1, y0}, {x0, y0}, {x0, y1}};
	s.add('L', role, alpha, p, 3);
}

} // namespace symbio
