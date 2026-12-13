#pragma once
// Spatial Fragmentation / Grid Displacement - OF-free parameters and grid geometry (unit-testable with a bare compiler).
//
// Contract: the grid is stationary and made of SQUARE cells in render pixels. Each cell samples the video at its own animated
// 2D offset (one vector per cell, constant across the cell). Cells never move, rotate or scale; the sampled content moves.
#include <algorithm>
#include <cmath>

namespace spatfrag {

enum class Pattern { UnstructuredNoise = 0, CoherentNoise, TravelingWave, CrossWaves, Radial, RowSlip, ColumnSlip, Spiral, Checker, Stepped };
// Tone: how a cell is coloured relative to its displacement. Mono / negative are per cell (cells stay undistorted crops).
enum class Tone { Colour = 0, Mono, MonoByDisplacement, NegativeByDisplacement };
enum class Boundary { Black = 0, Clamp, Wrap, Mirror };
constexpr int kPatterns = 10, kBoundaries = 4, kTones = 4, kDetents = 11;

inline const char* patternId(int p) {
	static const char* k[kPatterns] = {"unstructured_noise", "coherent_noise", "traveling_wave", "cross_waves", "radial", "row_slip", "column_slip", "spiral", "checker", "stepped"};
	return k[std::clamp(p, 0, kPatterns - 1)];
}
inline const char* patternTitle(int p) {
	static const char* k[kPatterns] = {"UNSTRUCTURED NOISE", "COHERENT NOISE", "TRAVELING WAVE", "CROSS WAVES", "RADIAL", "ROW SLIP", "COLUMN SLIP", "SPIRAL", "CHECKER", "STEPPED"};
	return k[std::clamp(p, 0, kPatterns - 1)];
}
inline const char* boundaryTitle(int b) {
	static const char* k[kBoundaries] = {"BLACK", "CLAMP", "WRAP", "MIRROR"};
	return k[std::clamp(b, 0, kBoundaries - 1)];
}

inline const char* toneTitle(int t) {
	static const char* k[kTones] = {"COLOUR", "MONO", "MONO BY DISP", "NEGATIVE BY DISP"};
	return k[std::clamp(t, 0, kTones - 1)];
}

// Normalised dials (0..1, stepped in kDetents detents). Defaults: Coherent Noise, Black boundary (per brief).
struct Dials {
	int pattern = int(Pattern::CoherentNoise);
	int boundary = int(Boundary::Black);
	int tone = int(Tone::Colour);
	float strength = 0.5f;  // displacement magnitude
	float tile = 0.4f;      // cell size
	float coherence = 0.4f; // spatial frequency of the pattern
	float speed = 0.4f;     // temporal rate
};

// Displacement amplitude in CELLS (0 = identity). Quadratic so the low end stays subtle and the top reaches disintegration.
inline float strengthCells(float d) { d = std::clamp(d, 0.f, 1.f); return 8.f * d * d; }
// Cell edge as a fraction of the SHORTER render side (so landscape and portrait get the same cell for the same dial).
inline float tileFraction(float d) { d = std::clamp(d, 0.f, 1.f); return 1.f / 40.f + d * (1.f / 5.f - 1.f / 40.f); }
// Spatial frequency in pattern cycles (waves) / noise lattice steps (noise) per grid cell.
inline float frequency(float d) { d = std::clamp(d, 0.f, 1.f); return 0.03f + 0.72f * d * d; }
// Temporal rate in cycles (waves) / lattice steps (noise) per second.
inline float rate(float d) { d = std::clamp(d, 0.f, 1.f); return 0.05f + 0.75f * d * d; }

struct GridGeometry {
	int cellPx = 0;      // square edge, whole render pixels
	int cols = 0, rows = 0; // cells including partial ones at the right / bottom edge
	int partialW = 0, partialH = 0; // width/height in px of the last column / row (== cellPx when it is whole)
};

// Square cells in screen space from the ACTUAL render size. The grid is anchored top-left; the remainder becomes partial cells
// on the right/bottom edge (they sample with the same rule, just cropped by the viewport).
inline GridGeometry computeGrid(int width, int height, float tileFrac) {
	GridGeometry g;
	if (width <= 0 || height <= 0) return g;
	g.cellPx = std::max(4, int(std::lround(tileFrac * float(std::min(width, height)))));
	g.cols = (width + g.cellPx - 1) / g.cellPx;
	g.rows = (height + g.cellPx - 1) / g.cellPx;
	g.partialW = width - (g.cols - 1) * g.cellPx;
	g.partialH = height - (g.rows - 1) * g.cellPx;
	return g;
}

// ---------------------------------------------------------------------------------------------------------------------------
// CPU mirror of the shader's per-cell displacement (cells), used ONLY for the HUD schematic (what the field is doing right now).
// Same maths as SpatialFragmentationShaders.h / phc::kNoise; the GPU result is what is rendered. Kept in step by hand.
namespace cpu {
inline float fract(float x) { return x - std::floor(x); }
inline float hash21(float px, float py) {
	px = fract(px * 123.34f); py = fract(py * 456.21f);
	const float d = px * (px + 45.32f) + py * (py + 45.32f);
	px += d; py += d;
	return fract(px * py);
}
inline float vnoise(float x, float y) {
	const float fx = std::floor(x), fy = std::floor(y);
	float u = x - fx, v = y - fy;
	u = u * u * (3.f - 2.f * u); v = v * v * (3.f - 2.f * v);
	const float a = hash21(fx, fy), b = hash21(fx + 1.f, fy), c = hash21(fx, fy + 1.f), d = hash21(fx + 1.f, fy + 1.f);
	return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}
inline float tnoise(float kx, float ky, float t) {
	const float i = std::floor(t); float f = t - i; f = f * f * (3.f - 2.f * f);
	const float a = hash21(kx + i, ky), b = hash21(kx + i + 1.f, ky);
	return a + (b - a) * f;
}
struct Field { float gridX = 1.f, gridY = 1.f, freq = 0.2f, rate = 0.2f, seedA = 0.f, seedB = 0.f, dirX = 1.f, dirY = 0.f; };
inline void displacement(int pattern, float cx, float cy, float t, const Field& F, float& ox, float& oy) {
	const float TAU = 6.2831853f, ccx = cx + 0.5f, ccy = cy + 0.5f;
	ox = oy = 0.f;
	switch (pattern) {
		case 0: { const float kx = cx * 0.731f + F.seedA, ky = cy * 0.731f + F.seedB, tt = t * F.rate * 2.f;
			ox = tnoise(kx, ky, tt) * 2.f - 1.f; oy = tnoise(kx + 17.3f, ky + 91.7f, tt) * 2.f - 1.f; return; }
		case 1: { const float qx = ccx * F.freq + F.seedA, qy = ccy * F.freq + F.seedB, tt = t * F.rate * 2.f, drx = 0.37f * tt, dry = 0.23f * tt;
			const float ax = 0.65f * vnoise(qx + drx, qy + dry) + 0.35f * vnoise(qx * 1.9f + 31.4f - dry, qy * 1.9f + 31.4f - drx);
			const float ay = 0.65f * vnoise(qx + 57.2f - dry, qy + 57.2f - drx) + 0.35f * vnoise(qx * 1.9f + 8.9f + drx, qy * 1.9f + 8.9f + dry);
			ox = (ax - 0.5f) * 3.f; oy = (ay - 0.5f) * 3.f; return; }
		case 2: { const float s = std::sin(TAU * (F.freq * (ccx * F.dirX + ccy * F.dirY) - F.rate * t)); ox = F.dirX * s; oy = F.dirY * s; return; }
		case 3: { const float a = TAU * (F.freq * ccy - F.rate * t), b = TAU * (F.freq * 1.31f * ccx - F.rate * 0.77f * t) + F.seedA;
			ox = std::sin(a + 1.2f * std::sin(b)); oy = std::sin(b + 1.2f * std::sin(a)); return; }
		default: break;
	}
	const float dx = ccx - F.gridX * 0.5f, dy = ccy - F.gridY * 0.5f, r = std::sqrt(dx * dx + dy * dy);
	const float ux = r > 1e-4f ? dx / r : 0.f, uy = r > 1e-4f ? dy / r : 0.f;
	if (pattern == 4) { const float s = std::sin(TAU * (F.freq * r - F.rate * t)); ox = ux * s; oy = uy * s; return; }
	if (pattern == 5) { ox = (vnoise(cy * F.freq * 2.5f + F.seedA, t * F.rate * 2.f) * 2.f - 1.f) * 1.7f; return; }
	if (pattern == 6) { oy = (vnoise(cx * F.freq * 2.5f + F.seedB, t * F.rate * 2.f + 41.f) * 2.f - 1.f) * 1.7f; return; }
	if (pattern == 7) { const float s = std::sin(TAU * (F.freq * r - F.rate * t)); ox = -uy * s; oy = ux * s; return; }
	if (pattern == 8) { const float par = std::fmod(cx + cy, 2.f) * 2.f - 1.f, a = TAU * F.rate * t * 0.5f + F.seedA, k = 0.6f + 0.4f * std::sin(TAU * F.freq * 0.5f * (ccx + ccy));
		ox = par * std::cos(a) * k; oy = par * std::sin(a) * k; return; }
	const float ts = t * F.rate * 1.5f, ti = std::floor(ts), snap = [&] { float x = std::clamp((fract(ts) - 0.82f) / 0.18f, 0.f, 1.f); return x * x * (3.f - 2.f * x); }();
	const float qx = ccx * F.freq + F.seedA, qy = ccy * F.freq + F.seedB;
	const float a0x = vnoise(qx + ti * 3.1f, qy + ti * 1.7f), a0y = vnoise(qx + 57.2f + ti * 2.3f, qy + 57.2f + ti * 4.1f);
	const float a1x = vnoise(qx + (ti + 1.f) * 3.1f, qy + (ti + 1.f) * 1.7f), a1y = vnoise(qx + 57.2f + (ti + 1.f) * 2.3f, qy + 57.2f + (ti + 1.f) * 4.1f);
	const float fx = ((a0x + (a1x - a0x) * snap) - 0.5f) * 3.f, fy = ((a0y + (a1y - a0y) * snap) - 0.5f) * 3.f;
	ox = std::floor(fx * 2.f + 0.5f) * 0.5f; oy = std::floor(fy * 2.f + 0.5f) * 0.5f;
}
} // namespace cpu

} // namespace spatfrag
