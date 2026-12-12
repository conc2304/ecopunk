#pragma once

// MorphogenicTypes — OF-free primitives shared by the Morphogenic Atlas engine and its deformation mesh.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace morpho {

constexpr int kMaxLeaves = 32;
constexpr int kMaxNodes = 2 * kMaxLeaves - 1;
constexpr int kMaxInternal = kMaxLeaves - 1;
constexpr float kMinCell = 48.f;     // developer-only: minimum leaf edge, px (canvas space)
constexpr int kHistory = 48;         // strain history samples (ring)

// Mirrors the three runtime quality settings (original / balanced / performance).
enum class Tier { Normal = 0, Balanced = 1, Aggressive = 2 };
inline int leafCap(Tier t) { return t == Tier::Normal ? 32 : t == Tier::Balanced ? 20 : 12; }

struct Rng {
	uint64_t s = 0x9E3779B97F4A7C15ULL;
	explicit Rng(uint64_t seed = 1) : s(seed * 0x9E3779B97F4A7C15ULL + 0x1234567ULL) {}
	uint64_t next() { uint64_t z = (s += 0x9E3779B97F4A7C15ULL); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31); }
	float uniform() { return float(next() >> 40) / float(1ULL << 24); }
	float range(float a, float b) { return a + (b - a) * uniform(); }
	int below(int n) { return n <= 1 ? 0 : int(next() % uint64_t(n)); }
};

struct Rect {
	float x = 0, y = 0, w = 0, h = 0;
	float area() const { return w * h; }
	float right() const { return x + w; }
	float bottom() const { return y + h; }
};
struct UV { float u0 = 0, v0 = 0, u1 = 1, v1 = 1; };

inline float smoother(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }
inline float smooth(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3.f - 2.f * t); }

// Common source framing: the canvas is a cover-fit window onto the video (centred crop of the excess axis), the same
// policy the runtime's other scenes use. Normalised texture space, v = 0 at the top (canvas y down = v down); the
// scene converts to the texture's own coordinates (pixel vs normalised) at draw time.
struct Framing {
	float cw = 1280, ch = 720;
	float vw = 0, vh = 0; // video size; 0 = unknown (full frame)
	float x0 = 0, y0 = 0, x1 = 1, y1 = 1;
	void set(float canvasW, float canvasH, float videoW, float videoH) {
		cw = canvasW; ch = canvasH; vw = videoW; vh = videoH;
		x0 = 0; y0 = 0; x1 = 1; y1 = 1;
		if (vw > 0 && vh > 0 && cw > 0 && ch > 0) {
			const float scale = std::max(cw / vw, ch / vh);
			const float fw = std::min(1.f, (cw / scale) / vw), fh = std::min(1.f, (ch / scale) / vh);
			x0 = (1.f - fw) * 0.5f; x1 = x0 + fw; y0 = (1.f - fh) * 0.5f; y1 = y0 + fh;
		}
	}
	UV map(const Rect& r) const {
		UV o;
		o.u0 = x0 + (r.x / cw) * (x1 - x0); o.u1 = x0 + (r.right() / cw) * (x1 - x0);
		o.v0 = y0 + (r.y / ch) * (y1 - y0); o.v1 = y0 + (r.bottom() / ch) * (y1 - y0);
		return o;
	}
};

} // namespace morpho
