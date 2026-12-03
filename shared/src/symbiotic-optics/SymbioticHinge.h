#pragma once
// Reflection Hinge: the video folded along one or two moving straight lines.
//
// Math (aspect-correct "height units", y down): hinge = point c on the line + unit normal n, d = dot(p-c, n);
//   fold(p) = p - 2*max(d,0)*n.   d < 0 is the RETAINED side; d >= 0 samples its reflection.
// A fold is piecewise affine (identity | reflection), so the canvas is split along the hinge into at most two
// convex regions (four for two folds: "fold A, then fold B", B's line is expressed in the A-folded space) and
// each region carries an exact destination->source Affine. The renderer's existing single draw interpolates it,
// so the result equals the per-pixel fold, and the hinge is continuous. No intersection denominator is used.
//
// EDGE BEHAVIOUR: the set of source points the folds reach can leave the canvas. A uniform "cover" zoom about the
// canvas centre, computed exactly each frame from the region vertices (z = max(1, extent / half-canvas)), keeps
// every sample inside the video: no clamped smear, no mirrored-repeat extra reflections. Targets are chosen so z
// stays modest; z is reported in the HUD.
// Motion: seeded targets, smoothstep easing over elapsed time, dwell between moves. Second hinge enters/leaves by
// sliding its line in from beyond the canvas (continuous, no flash).
#include "SymbioticModes.h"

#include <array>

namespace symbio {

struct HingeMode {
	static constexpr float kFar = 1.35f;     // offset that puts a line wholly outside the canvas
	static constexpr float kZoomCap = 1.35f; // soft cap used when choosing targets (two hinges: kZoomCap2)
	static constexpr float kZoomCap2 = 1.6f;
	static constexpr int kRates = 8;
	static float rateFor(int i) { return 0.25f * float(std::clamp(i, 0, kRates - 1) + 1); }
	static constexpr float kMaxAngularSpeed = 14.f * kPi / 180.f; // rad/s of average rotation at 1x

	struct Axis {
		float phi = 0.f, off = 0.f;           // normal angle (unwrapped, rad), signed offset of the line from the canvas centre along n
		float fromPhi = 0.f, toPhi = 0.f, fromOff = 0.f, toOff = 0.f;
		float t = 0.f, dur = 1.f, dwell = 3.f; // move progress, move length, dwell left (rate-scaled s)
		bool moving = false;
		Vec2 normal() const { return {std::cos(phi), std::sin(phi)}; }
	};

	struct Region {
		std::array<Vec2, 8> poly;
		int n = 0;
		Affine map; // destination -> source, before the cover zoom
	};

	int requestedAxes = 1;
	float rate = 1.f;
	float presenceB = 0.f; // 0 absent .. 1 fully active (eased by smooth())
	std::array<Axis, 2> axis;
	float clock = 0.f;
	Rng rng{1};
	int moves = 0;

	HingeMode() { seed(1); }

	void setRate(float r) { rate = std::clamp(r, 0.25f, 2.f); }
	void setAxes(int n) { requestedAxes = n >= 2 ? 2 : 1; }
	int activeAxes() const { return (requestedAxes >= 2 || presenceB > 0.001f) ? 2 : 1; }

	static float wrapPi(float a) {
		a = std::fmod(a + kPi, 2.f * kPi);
		if (a < 0.f) a += 2.f * kPi;
		return a - kPi;
	}

	// Effective offset of an axis (axis B slides in from beyond the canvas).
	float effOff(int i) const {
		const Axis& a = axis[size_t(i)];
		if (i == 0) return a.off;
		const float s = smooth(presenceB);
		return a.off + (1.f - s) * (kFar - a.off);
	}

	// ------------------------------------------------------------------------------------------ geometry
	static Vec2 centre() { return {kAspect * 0.5f, 0.5f}; }
	static Affine foldAffine(Vec2 c, Vec2 n) { // p - 2 (n.(p-c)) n
		const float k = n.x * c.x + n.y * c.y;
		return {1.f - 2.f * n.x * n.x, -2.f * n.x * n.y, -2.f * n.x * n.y, 1.f - 2.f * n.y * n.y, 2.f * k * n.x, 2.f * k * n.y};
	}
	// Keep the part of `in` with g.p + k >= 0 (keepPositive) or < 0. Intersections are computed from a canonical
	// endpoint order so two polygons sharing an edge get bit-identical vertices.
	static void clip(const Region& in, Vec2 g, float k, bool keepPositive, Region& out) {
		out.n = 0;
		out.map = in.map;
		auto val = [&](Vec2 p) { return (g.x * p.x + g.y * p.y + k) * (keepPositive ? 1.f : -1.f); };
		for (int i = 0; i < in.n; ++i) {
			const Vec2 a = in.poly[size_t(i)], b = in.poly[size_t((i + 1) % in.n)];
			const float va = val(a), vb = val(b);
			const bool ia = keepPositive ? va >= 0.f : va > 0.f, ib = keepPositive ? vb >= 0.f : vb > 0.f;
			if (ia && out.n < 8) out.poly[size_t(out.n++)] = a;
			if (ia != ib && out.n < 8) {
				const bool swap = (a.x > b.x) || (a.x == b.x && a.y > b.y);
				const Vec2 p = swap ? b : a, q = swap ? a : b;
				const float vp = swap ? vb : va, vq = swap ? va : vb;
				const float t = vp / (vp - vq);
				out.poly[size_t(out.n++)] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
			}
		}
	}
	// A normal and a point on the line for axis i (in its own space).
	void line(int i, Vec2& c, Vec2& n) const {
		n = axis[size_t(i)].normal();
		c = centre() + n * effOff(i);
	}

	// Builds the regions (with the uncovered zoom still to apply) and returns their count (0 never happens).
	int regions(std::array<Region, 4>& out) const { return build(axis, effOff(0), effOff(1), activeAxes(), out); }
	static int build(const std::array<Axis, 2>& ax, float off0, float off1, int count, std::array<Region, 4>& out) {
		Region canvas;
		canvas.poly = {{{0.f, 0.f}, {kAspect, 0.f}, {kAspect, 1.f}, {0.f, 1.f}}};
		canvas.n = 4;
		std::array<Region, 4> a;
		int na = 0;
		{
			const Vec2 n = ax[0].normal(), c = centre() + n * off0;
			Region keep, fold;
			clip(canvas, n, -(n.x * c.x + n.y * c.y), false, keep);
			clip(canvas, n, -(n.x * c.x + n.y * c.y), true, fold);
			if (keep.n >= 3) { keep.map = Affine{}; a[size_t(na++)] = keep; }
			if (fold.n >= 3) { fold.map = foldAffine(c, n); a[size_t(na++)] = fold; }
		}
		if (count < 2) {
			for (int i = 0; i < na; ++i) out[size_t(i)] = a[size_t(i)];
			return na;
		}
		const Vec2 nb = ax[1].normal(), cb = centre() + nb * off1;
		int no = 0;
		for (int i = 0; i < na; ++i) {
			const Affine& m = a[size_t(i)].map;
			// d_B(M p) = nb.(L p + t - cb), as an affine function g.p + k of the destination p.
			const Vec2 g{m.a * nb.x + m.c * nb.y, m.b * nb.x + m.d * nb.y};
			const float k = nb.x * (m.tx - cb.x) + nb.y * (m.ty - cb.y);
			Region keep, fold;
			clip(a[size_t(i)], g, k, false, keep);
			clip(a[size_t(i)], g, k, true, fold);
			if (keep.n >= 3 && no < 4) out[size_t(no++)] = keep;
			if (fold.n >= 3 && no < 4) { fold.map = foldAffine(cb, nb).after(m); out[size_t(no++)] = fold; }
		}
		return no;
	}
	// Exact cover zoom for a set of regions.
	static float coverZoom(const std::array<Region, 4>& r, int n) {
		const Vec2 c = centre();
		float z = 1.f;
		for (int i = 0; i < n; ++i)
			for (int j = 0; j < r[size_t(i)].n; ++j) {
				const Vec2 q = r[size_t(i)].map.apply(r[size_t(i)].poly[size_t(j)]);
				z = std::max(z, std::max(std::fabs(q.x - c.x) / (kAspect * 0.5f), std::fabs(q.y - c.y) / 0.5f));
			}
		return z * 1.0005f; // epsilon: stay strictly inside
	}
	float zoom() const {
		std::array<Region, 4> r;
		const int n = regions(r);
		return coverZoom(r, n);
	}
	static float zoomFor(const std::array<Axis, 2>& ax, float off0, float off1, int count) {
		std::array<Region, 4> r;
		const int n = build(ax, off0, off1, count, r);
		return coverZoom(r, n);
	}

	// ------------------------------------------------------------------------------------------ evolution
	void pickTarget(int i) {
		Axis& a = axis[size_t(i)];
		const int count = requestedAxes >= 2 ? 2 : 1;
		float bestZ = 1e9f, bestPhi = a.phi, bestOff = a.off;
		for (int tries = 0; tries < 40; ++tries) {
			float dphi = (rng.below(2) ? 1.f : -1.f) * rng.range(25.f, 110.f) * kPi / 180.f;
			const float u = rng.unit();
			if (u < 0.22f) { // occasional horizontal / vertical alignment
				const float snap = std::round((a.phi + dphi) / (kPi * 0.5f)) * (kPi * 0.5f);
				dphi = snap - a.phi;
				if (std::fabs(dphi) < 0.2f) dphi = (dphi >= 0.f ? 1.f : -1.f) * kPi * 0.5f;
			} else if (i == 1) { // axis B relative to A: near-parallel / acute / orthogonal / free
				const float v = rng.unit(), base = axis[0].toPhi;
				float want = a.phi + dphi;
				if (v < 0.2f) want = base + (rng.below(2) ? 1.f : -1.f) * rng.range(4.f, 14.f) * kPi / 180.f;
				else if (v < 0.4f) want = base + (rng.below(2) ? 1.f : -1.f) * kPi * 0.5f;
				else if (v < 0.7f) want = base + (rng.below(2) ? 1.f : -1.f) * rng.range(25.f, 55.f) * kPi / 180.f;
				dphi = wrapPi(want - a.phi);
			}
			// Positive offsets move the line toward the reflected (+n) side, so the folded part is the smaller one.
			const float off = rng.range(0.f, 0.3f) * (u < 0.22f ? 0.7f : 1.f) + (rng.below(8) == 0 ? -0.1f : 0.f);
			std::array<Axis, 2> probe = axis;
			probe[size_t(i)].phi = a.phi + dphi;
			probe[size_t(i)].off = off;
			if (i == 0) probe[0].phi = a.phi + dphi;
			const float z = zoomFor(probe, probe[0].off, count > 1 ? (i == 1 ? off : probe[1].off) : 0.f, count);
			if (z < bestZ) { bestZ = z; bestPhi = a.phi + dphi; bestOff = off; }
			if (z <= (count > 1 ? kZoomCap2 : kZoomCap)) break;
		}
		a.fromPhi = a.phi; a.toPhi = bestPhi;
		a.fromOff = a.off; a.toOff = bestOff;
		a.t = 0.f;
		const float turn = std::fabs(a.toPhi - a.fromPhi);
		a.dur = std::max(rng.range(5.f, 12.f), turn / kMaxAngularSpeed);
		a.moving = true;
		++moves;
	}

	void seed(uint32_t s) {
		rng = Rng(s ^ 0x4119Eu);
		clock = 0.f;
		moves = 0;
		presenceB = requestedAxes >= 2 ? 1.f : 0.f;
		float base = rng.range(0.f, 2.f * kPi), baseOff = 0.f, bestZ = 1e9f;
		for (int tries = 0; tries < 30 && bestZ > 1.25f; ++tries) { // start from a low-zoom pose
			const float cand = rng.range(0.f, 2.f * kPi), co = rng.range(0.05f, 0.28f);
			std::array<Axis, 2> probe{};
			probe[0].phi = cand; probe[0].off = co;
			const float z = zoomFor(probe, co, 0.f, 1);
			if (z < bestZ) { bestZ = z; base = cand; baseOff = co; }
		}
		for (int i = 0; i < 2; ++i) {
			Axis& a = axis[size_t(i)];
			a = Axis{};
			a.phi = a.fromPhi = a.toPhi = i == 0 ? base : base + (rng.below(2) ? 1.f : -1.f) * rng.range(30.f, 70.f) * kPi / 180.f;
			a.off = a.fromOff = a.toOff = i == 0 ? baseOff : rng.range(0.05f, 0.2f);
			a.dwell = rng.range(2.f, 4.f) + 1.5f * float(i);
		}
	}

	void update(float dt) {
		clock += dt;
		const float s = dt * rate;
		const float goal = requestedAxes >= 2 ? 1.f : 0.f;
		presenceB = approach(presenceB, goal, dt * rate / 2.5f);
		for (int i = 0; i < 2; ++i) {
			if (i == 1 && presenceB <= 0.f && goal == 0.f) continue; // B parked
			Axis& a = axis[size_t(i)];
			if (a.moving) {
				a.t += s;
				const float e = smooth(a.t / a.dur);
				a.phi = a.fromPhi + (a.toPhi - a.fromPhi) * e;
				a.off = a.fromOff + (a.toOff - a.fromOff) * e;
				if (a.t >= a.dur) {
					a.moving = false;
					a.phi = a.toPhi;
					a.off = a.toOff;
					a.dwell = rng.range(3.f, 8.f);
				}
			} else {
				a.dwell -= s;
				if (a.dwell <= 0.f) pickTarget(i);
			}
		}
	}

	bool anyMoving() const { return axis[0].moving || (activeAxes() > 1 && axis[1].moving); }

	void emit(Frame& f) const {
		std::array<Region, 4> r;
		const int n = regions(r);
		const float z = coverZoom(r, n), inv = 1.f / z;
		const Vec2 c = centre();
		const Affine zoomMap = Affine::about(c, inv, 0.f, 0.f, inv);
		for (int i = 0; i < n; ++i) f.polygon(r[size_t(i)].poly.data(), r[size_t(i)].n, zoomMap.after(r[size_t(i)].map), {1.f});
	}

	// Line angle in degrees 0..179 (the direction of the line, not its normal).
	static int lineDegrees(const Axis& a) {
		float d = std::fmod((a.phi + kPi * 0.5f) * 180.f / kPi, 180.f);
		if (d < 0.f) d += 180.f;
		return int(std::lround(d)) % 180;
	}
	// Clip the infinite line (c, direction t) to the canvas; false when it misses.
	static bool clipLine(Vec2 c, Vec2 t, Vec2& a, Vec2& b) {
		float t0 = -1e9f, t1 = 1e9f;
		auto slab = [&](float p, float d, float lo, float hi) {
			if (std::fabs(d) < 1e-9f) return p >= lo && p <= hi;
			float u = (lo - p) / d, v = (hi - p) / d;
			if (u > v) std::swap(u, v);
			t0 = std::max(t0, u);
			t1 = std::min(t1, v);
			return true;
		};
		if (!slab(c.x, t.x, 0.f, kAspect) || !slab(c.y, t.y, 0.f, 1.f) || t0 >= t1) return false;
		a = c + t * t0;
		b = c + t * t1;
		return true;
	}

	void describe(Schematic& s) const {
		const int count = activeAxes();
		const bool entering = requestedAxes >= 2 && presenceB < 0.999f, leaving = requestedAxes < 2 && presenceB > 0.001f;
		std::string l1 = count == 1 ? fmt("HINGE 1  A %d DEG", lineDegrees(axis[0])) : fmt("HINGES 2  A %d  B %d", lineDegrees(axis[0]), lineDegrees(axis[1]));
		std::string l2 = std::string(entering ? "B IN" : leaving ? "B OUT" : anyMoving() ? "DRIFT" : "DWELL") + (count == 2 ? " A>B" : "") + fmt("  ZOOM %d.%02d", int(zoom()), int(std::lround(std::fmod(zoom(), 1.f) * 100.f)) % 100);
		s.begin(l1, l2);
		s.box('O', Schematic::Muted, 0.6f, 0.01f, 0.01f, kAspect - 0.01f, 0.99f);
		Vec2 firstA, firstB;
		bool haveLines[2] = {false, false};
		Vec2 cs[2], ns[2];
		for (int i = 0; i < count; ++i) {
			Vec2 c, n;
			line(i, c, n);
			cs[i] = c; ns[i] = n;
			const Vec2 t{-n.y, n.x};
			Vec2 a, b;
			if (!clipLine(c, t, a, b)) continue;
			haveLines[i] = true;
			const Schematic::Role role = i == 0 ? Schematic::Primary : Schematic::Accent;
			if (i == 0) {
				// the reflected (non-retained) side of A
				Region canvas;
				canvas.poly = {{{0.f, 0.f}, {kAspect, 0.f}, {kAspect, 1.f}, {0.f, 1.f}}};
				canvas.n = 4;
				Region fold;
				clip(canvas, n, -(n.x * c.x + n.y * c.y), true, fold);
				if (fold.n >= 3) s.add('F', Schematic::Muted, 0.35f, fold.poly.data(), fold.n);
			}
			s.segment('L', role, i == 0 ? 1.f : 0.85f, a, b);
			if (i == 1) { // second line style: dashes via short ticks beside the line
				const Vec2 m = (a + b) * 0.5f;
				s.segment('L', role, 0.85f, m + n * 0.03f + t * 0.06f, m + n * 0.03f - t * 0.06f);
			}
			const Vec2 m = (a + b) * 0.5f; // retained-side arrow: from the line toward -n
			s.segment('A', role, 1.f, m, m - n * 0.16f);
		}
		if (haveLines[0] && haveLines[1]) { // configured lines' intersection, only when it exists inside the viewport
			const Vec2 ta{-ns[0].y, ns[0].x}, tb{-ns[1].y, ns[1].x};
			const float det = ta.x * (-tb.y) - ta.y * (-tb.x);
			if (std::fabs(det) > 1e-3f) {
				const Vec2 dlt = cs[1] - cs[0];
				const float u = (dlt.x * (-tb.y) - dlt.y * (-tb.x)) / det;
				const Vec2 p = cs[0] + ta * u;
				if (p.x > 0.f && p.x < kAspect && p.y > 0.f && p.y < 1.f) {
					const Vec2 d[4] = {{p.x, p.y - 0.04f}, {p.x + 0.04f, p.y}, {p.x, p.y + 0.04f}, {p.x - 0.04f, p.y}};
					s.add('O', Schematic::Accent, 1.f, d, 4);
				}
			}
		}
		(void)firstA; (void)firstB;
	}
};

} // namespace symbio
