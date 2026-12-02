#pragma once
// SymbioticFrame - the shared optical compositor's data model. No GL, no HUD, no video selection, no OF.
//
// Every Symbiotic Optics mode describes one frame as a bounded list of textured triangles: a destination
// position plus the SOURCE position that destination samples. A mode's optical transform is a 2D affine map
// destination -> source, so per-vertex source coordinates interpolate exactly across a triangle.
//
// COORDINATES: "height units" on a 16:9 canvas - x in [0, kAspect], y in [0, 1], origin top-left, y down.
// Isotropic, so rotations and reflections are aspect-correct. A source position outside the canvas is folded
// back by the renderer (mirrored repeat), so nothing ever samples outside the video.
//
// Also here: the read-only HUD schematic builder, fed from the same descriptors that are drawn.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace symbio {

constexpr float kAspect = 16.f / 9.f;
constexpr float kPi = 3.14159265358979f;

struct Vec2 {
	float x = 0.f, y = 0.f;
};
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }
inline float length(Vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline Vec2 polar(float angle, float radius) { return {std::cos(angle) * radius, std::sin(angle) * radius}; }
inline float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
inline float smooth(float v) { v = clamp01(v); return v * v * (3.f - 2.f * v); }
// Moves `v` toward `target` by at most `step`.
inline float approach(float v, float target, float step) { return v < target ? std::min(target, v + step) : std::max(target, v - step); }

// p' = [a b; c d] p + (tx, ty)
struct Affine {
	float a = 1.f, b = 0.f, c = 0.f, d = 1.f, tx = 0.f, ty = 0.f;
	Vec2 apply(Vec2 p) const { return {a * p.x + b * p.y + tx, c * p.x + d * p.y + ty}; }
	// this(inner(p))
	Affine after(const Affine& inner) const {
		return {a * inner.a + b * inner.c, a * inner.b + b * inner.d, c * inner.a + d * inner.c, c * inner.b + d * inner.d,
			a * inner.tx + b * inner.ty + tx, c * inner.tx + d * inner.ty + ty};
	}
	float determinant() const { return a * d - b * c; }
	static Affine translate(Vec2 t) { return {1.f, 0.f, 0.f, 1.f, t.x, t.y}; }
	// A linear map that keeps `pivot` fixed.
	static Affine about(Vec2 pivot, float a, float b, float c, float d) {
		return {a, b, c, d, pivot.x - (a * pivot.x + b * pivot.y), pivot.y - (c * pivot.x + d * pivot.y)};
	}
	static Affine rotate(Vec2 pivot, float angle) {
		const float cs = std::cos(angle), sn = std::sin(angle);
		return about(pivot, cs, -sn, sn, cs);
	}
	static Affine scale(Vec2 pivot, float sx, float sy) { return about(pivot, sx, 0.f, 0.f, sy); }
	static Affine flipX(float seamX) { return {-1.f, 0.f, 0.f, 1.f, 2.f * seamX, 0.f}; } // reflect across the vertical line x = seamX
	static Affine flipY(float seamY) { return {1.f, 0.f, 0.f, -1.f, 0.f, 2.f * seamY}; }
	// Reflection across the line through `point` with direction `angle`.
	static Affine reflect(Vec2 point, float angle) {
		const float cs = std::cos(2.f * angle), sn = std::sin(2.f * angle);
		return about(point, cs, sn, sn, -cs);
	}
};

// Small deterministic generator (same sequence on every platform).
struct Rng {
	uint32_t state;
	explicit Rng(uint32_t seed) : state(seed ? seed : 0x9E3779B9u) {}
	uint32_t next() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
	float unit() { return float(next() >> 8) * (1.f / 16777216.f); }
	float range(float lo, float hi) { return lo + (hi - lo) * unit(); }
	int below(int n) { return n > 0 ? int(next() % uint32_t(n)) : 0; }
};

struct Rgb {
	float r = 1.f, g = 1.f, b = 1.f;
};

// How a primitive is shaded. The video sample is multiplied by `brightness`, then replaced by the flat `colour`
// by `solid`. Blending is ordinary "over" with `alpha`.
struct Style {
	float alpha, brightness, solid;
	Rgb colour;
	Style(float a = 1.f, float bright = 1.f, float solidAmount = 0.f, Rgb c = Rgb{}) : alpha(a), brightness(bright), solid(solidAmount), colour(c) {}
};

struct Vertex {
	float x, y;   // destination, height units
	float sx, sy; // source, height units (may lie outside the canvas)
	float r, g, b, a;
	float solid, brightness;
};

class Frame {
public:
	static constexpr size_t kMaxVertices = 8000; // hard bound; both modes stay below it
	Frame() { vertices_.reserve(kMaxVertices); }
	void clear() { vertices_.clear(); regions_ = 0; area_ = 0.f; overflowed_ = false; }

	const std::vector<Vertex>& vertices() const { return vertices_; }
	int regions() const { return regions_; }
	// Summed triangle area / canvas area: an overdraw figure (off-canvas parts included).
	float overdraw() const { return area_ / kAspect; }
	bool overflowed() const { return overflowed_; }

	void triangle(Vec2 a, Vec2 b, Vec2 c, const Affine& source, const Style& s) {
		if (vertices_.size() + 3 > kMaxVertices) { overflowed_ = true; return; }
		for (Vec2 p : {a, b, c}) {
			const Vec2 q = source.apply(p);
			vertices_.push_back({p.x, p.y, q.x, q.y, s.colour.r, s.colour.g, s.colour.b, s.alpha, s.solid, s.brightness});
		}
		area_ += std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5f;
	}
	// Convex polygon (fan). Counts as one composited region.
	void polygon(const Vec2* points, int count, const Affine& source, const Style& s) {
		if (count < 3 || s.alpha <= 0.002f) return;
		++regions_;
		for (int i = 1; i + 1 < count; ++i) triangle(points[0], points[i], points[i + 1], source, s);
	}
	void rect(float x0, float y0, float x1, float y1, const Affine& source, const Style& s) {
		const Vec2 p[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
		polygon(p, 4, source, s);
	}
	// A flat-coloured segment of the given width (not counted as a region).
	void line(Vec2 a, Vec2 b, float width, Rgb colour, float alpha) {
		const Vec2 d = b - a;
		const float len = length(d);
		if (len < 1e-5f || alpha <= 0.002f) return;
		const Vec2 n{-d.y / len * width * 0.5f, d.x / len * width * 0.5f};
		const Style s{alpha, 1.f, 1.f, colour};
		triangle(a + n, b + n, b - n, Affine{}, s);
		triangle(a + n, b - n, a - n, Affine{}, s);
	}

private:
	std::vector<Vertex> vertices_;
	int regions_ = 0;
	float area_ = 0.f;
	bool overflowed_ = false;
};

// ---------------------------------------------------------------------------------------------------------
// HUD schematic: a compact, read-only vector description of the composition actually being rendered, drawn by
// the HUD's generic "schematic.v1" scene-telemetry variant. Wire format (ASCII):
//   schematic:v1|<line 1>|<line 2>|<prim>;<prim>;...
//   prim = <kind><role><alpha 0-9>:<x>,<y>,<x>,<y>,...   x,y integers 0..999 across the diagram box
//   kind F filled polygon, O closed outline, L polyline, A arrow (line with a head at the last point)
//   role 0 muted, 1 primary, 2 accent
class Schematic {
public:
	enum Role { Muted = 0, Primary = 1, Accent = 2 };
	static constexpr size_t kMaxBytes = 8192;

	void begin(const std::string& line1, const std::string& line2) {
		text_.clear();
		text_.reserve(kMaxBytes);
		text_ += "schematic:v1|";
		text_ += line1;
		text_ += '|';
		text_ += line2;
		text_ += '|';
		primitives_ = 0;
	}
	// Points are canvas positions in height units.
	void add(char kind, Role role, float alpha, const Vec2* points, int count) {
		if (count < 2 || alpha <= 0.02f || text_.size() + size_t(count) * 8 + 8 > kMaxBytes) return;
		char buf[24];
		std::snprintf(buf, sizeof(buf), "%c%d%d:", kind, int(role), std::clamp(int(std::lround(alpha * 9.f)), 0, 9));
		text_ += buf;
		for (int i = 0; i < count; ++i) {
			std::snprintf(buf, sizeof(buf), i ? ",%d,%d" : "%d,%d", unit(points[i].x / kAspect), unit(points[i].y));
			text_ += buf;
		}
		text_ += ';';
		++primitives_;
	}
	// Points already normalised 0..1 across the diagram box (for wide strips whose aspect is not 16:9).
	void addNorm(char kind, Role role, float alpha, const Vec2* points, int count) {
		if (count < 2 || alpha <= 0.02f || text_.size() + size_t(count) * 8 + 8 > kMaxBytes) return;
		char buf[24];
		std::snprintf(buf, sizeof(buf), "%c%d%d:", kind, int(role), std::clamp(int(std::lround(alpha * 9.f)), 0, 9));
		text_ += buf;
		for (int i = 0; i < count; ++i) {
			std::snprintf(buf, sizeof(buf), i ? ",%d,%d" : "%d,%d", unit(points[i].x), unit(points[i].y));
			text_ += buf;
		}
		text_ += ';';
		++primitives_;
	}
	void boxNorm(char kind, Role role, float alpha, float x0, float y0, float x1, float y1) {
		const Vec2 p[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
		addNorm(kind, role, alpha, p, 4);
	}
	void segmentNorm(char kind, Role role, float alpha, Vec2 a, Vec2 b) {
		const Vec2 p[2] = {a, b};
		addNorm(kind, role, alpha, p, 2);
	}
	void segment(char kind, Role role, float alpha, Vec2 a, Vec2 b) {
		const Vec2 p[2] = {a, b};
		add(kind, role, alpha, p, 2);
	}
	void box(char kind, Role role, float alpha, float x0, float y0, float x1, float y1) {
		const Vec2 p[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
		add(kind, role, alpha, p, 4);
	}
	const std::string& str() const { return text_; }
	int primitives() const { return primitives_; }

private:
	static int unit(float v) { return std::clamp(int(std::lround(v * 999.f)), 0, 999); }
	std::string text_;
	int primitives_ = 0;
};

} // namespace symbio
