#pragma once

// CrtLeanGeometry.h - OpenFrameworks-FREE helpers for the CRT LEAN profile (unit-tested without GL).
//   * coverFit():        output-frame image coords -> source-image coords (same cover-fit the reference
//                        scene draws into its source FBO).
//   * leanSignalSize():  bounded, aspect-aware size of the reduced-resolution picture-signal pass.
//                        Derived from the output frame and the ACTIVE source's visible pixel count, never a
//                        fixed constant: a 960x540 clip on a 1280x720 frame gives 960x540, a 1080p clip is
//                        capped at the bound, a tiny clip at the floor, and the aspect is always the output's.
//   * glslHash()/leanFrame(): the per-frame, uniform-only terms the reference shaders recompute per pixel,
//                        evaluated once on the CPU with the same float algebra.

#include <algorithm>
#include <cmath>

namespace crt {

struct CoverFit {
	float kx = 1.f, bx = 0.f, ky = 1.f, by = 0.f; // src = img * k + b   (both y-down, 0..1)
	float drawW = 0.f, drawH = 0.f;               // size of the cover-fit rect in OUTPUT pixels
};

// Cover-fit of a srcW x srcH picture onto an outW x outH frame: the picture is scaled by max(outW/srcW,
// outH/srcH) and centred, so it always covers the frame. Returns the affine map from OUTPUT image coords
// (0..1, y down) to SOURCE image coords (0..1, y down).
inline CoverFit coverFit(float srcW, float srcH, float outW, float outH) {
	CoverFit c;
	if (srcW <= 0.f || srcH <= 0.f || outW <= 0.f || outH <= 0.f) return c;
	const float s = std::max(outW / srcW, outH / srcH);
	c.drawW = srcW * s;
	c.drawH = srcH * s;
	c.kx = outW / c.drawW;
	c.ky = outH / c.drawH;
	c.bx = 0.5f - 0.5f * c.kx;
	c.by = 0.5f - 0.5f * c.ky;
	return c;
}

struct SignalSize { int w = 0, h = 0; };

inline float clampSignalScale(float s) { return std::min(1.f, std::max(0.25f, s)); }

// Allocation bound for the signal target (fixed at allocate time, so a media change never reallocates).
inline SignalSize leanSignalMax(int outW, int outH, float maxScale) {
	SignalSize m;
	m.w = std::max(2, int(std::floor(float(outW) * clampSignalScale(maxScale))));
	m.h = std::max(2, int(std::lround(double(m.w) * double(outH) / double(std::max(1, outW)))));
	m.h = std::min(m.h, std::max(2, outH));
	return m;
}

// Per-source active size inside the allocation bound. visible source pixels = srcW * kx (the part of the
// source that survives cover-fit cropping), so signal detail never exceeds what the source holds, never
// exceeds the bound, and never drops below 25 % of the frame.
inline SignalSize leanSignalSize(int outW, int outH, int srcW, int srcH, float maxScale) {
	const SignalSize mx = leanSignalMax(outW, outH, maxScale);
	const int minW = std::max(2, int(std::ceil(float(outW) * 0.25f)));
	if (srcW <= 0 || srcH <= 0) return mx;
	const CoverFit c = coverFit(float(srcW), float(srcH), float(outW), float(outH));
	const int visW = int(std::lround(float(srcW) * c.kx));
	SignalSize s;
	s.w = std::min(mx.w, std::max(std::min(minW, mx.w), visW));
	s.h = std::max(2, int(std::lround(double(s.w) * double(outH) / double(std::max(1, outW)))));
	s.h = std::min(s.h, mx.h);
	return s;
}

// ---- float32 mirror of the shaders' hash(): same operation order as the GLSL
inline float glslFract(float x) { return x - std::floor(x); }
inline float glslHash(float x, float y) {
	float px = glslFract(x * 0.1031f), py = glslFract(y * 0.1030f);
	const float d = px * (py + 33.33f) + py * (px + 33.33f); // dot(p, p.yx + 33.33)
	px += d; py += d;
	return glslFract((px + py) * px);
}

struct LeanFrame {
	float driftT = 0.f;       // floor(t*24)
	float bandY = 0.f;        // 1 - fract(t*0.11)
	float bandPh = 0.f;       // t*9
	float tearActive = 0.f, tearY0 = 0.f, tearY1 = 0.f, tearDx = 0.f;
	float t6 = 0.f;           // floor(t*6)
	float noiseOff = 0.f;     // fract(t)*311
	float flickerGain = 1.f;  // 1 + flicker * (sin(t*47)*0.5 + hash(floor(t*60),3) - 0.5)
};

// Everything below depends only on (time, tear, flicker): constant across the frame, so it is computed
// once here instead of once per fragment.
inline LeanFrame leanFrame(float t, float tear, float flicker) {
	LeanFrame f;
	f.driftT = std::floor(t * 24.0f);
	f.bandY = 1.0f - glslFract(t * 0.11f);
	f.bandPh = t * 9.0f;
	const float slot = std::floor(t * 3.0f);
	if (glslHash(slot, 7.0f) < tear) {
		const float y0 = glslHash(slot, 11.0f);
		const float hgt = 0.02f + 0.08f * glslHash(slot, 13.0f);
		f.tearActive = 1.f;
		f.tearY0 = y0;
		f.tearY1 = y0 + hgt;
		f.tearDx = (glslHash(slot, 17.0f) - 0.5f) * 0.18f;
	}
	f.t6 = std::floor(t * 6.0f);
	f.noiseOff = glslFract(t) * 311.0f;
	f.flickerGain = 1.0f + flicker * (std::sin(t * 47.0f) * 0.5f + glslHash(std::floor(t * 60.0f), 3.0f) - 0.5f);
	return f;
}

} // namespace crt
