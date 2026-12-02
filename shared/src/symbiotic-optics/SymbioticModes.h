#pragma once
// The two Symbiotic Optics compositions. Each owns its descriptors (geometry, source mapping, orientation,
// opacity, transition phase), advances them with update(), writes the frame with emit() and describes the SAME
// state to the HUD with describe(). Parameters arrive already clamped to the effective quality tier.
// Tier: 0 original, 1 balanced, 2 aggressive.
#include "SymbioticFrame.h"

#include <array>

namespace symbio {

inline std::string fmt(const char* f, int a = 0, int b = 0) {
	char buf[64];
	std::snprintf(buf, sizeof(buf), f, a, b);
	return buf;
}
inline int percent(float v) { return int(std::lround(clamp01(v) * 100.f)); }

// A repeating cycle of four named phases.
struct Cycle {
	std::array<float, 4> seconds{{1, 1, 1, 1}};
	float period() const { return seconds[0] + seconds[1] + seconds[2] + seconds[3]; }
	// Phase index and the fraction of it elapsed at time t (any sign).
	void at(float t, int& phase, float& fraction) const {
		t = std::fmod(t, period());
		if (t < 0.f) t += period();
		for (phase = 0; phase < 3 && t >= seconds[size_t(phase)]; ++phase) t -= seconds[size_t(phase)];
		fraction = clamp01(t / seconds[size_t(phase)]);
	}
};

// =========================================================================================================
// 1. Basic Mirror
enum class MirrorLayout : int { X = 0, Y = 1, XY = 2, FlipXOverlay = 3 };
constexpr int kMirrorLayouts = 4;

struct MirrorMode {
	MirrorLayout layout = MirrorLayout::X;
	float overlayOpacity = 0.5f;

	struct Region {
		float x0, y0, x1, y1; // destination
		Affine source;
		float alpha;
		bool reflected;
	};
	// The composition, bottom to top. Returns the count (2..4).
	int regions(std::array<Region, 4>& out) const {
		const float w = kAspect, mx = w * 0.5f, my = 0.5f;
		const Affine id, fx = Affine::flipX(mx), fy = Affine::flipY(my);
		switch (layout) {
			case MirrorLayout::X:
				out[0] = {0, 0, mx, 1, id, 1.f, false};
				out[1] = {mx, 0, w, 1, fx, 1.f, true};
				return 2;
			case MirrorLayout::Y:
				out[0] = {0, 0, w, my, id, 1.f, false};
				out[1] = {0, my, w, 1, fy, 1.f, true};
				return 2;
			case MirrorLayout::XY:
				out[0] = {0, 0, mx, my, id, 1.f, false};
				out[1] = {mx, 0, w, my, fx, 1.f, true};
				out[2] = {0, my, mx, 1, fy, 1.f, true};
				out[3] = {mx, my, w, 1, fx.after(fy), 1.f, true};
				return 4;
			case MirrorLayout::FlipXOverlay: break;
		}
		// Straight interpolation mix(source, flipped, opacity): opaque source, then the full flip "over" it.
		out[0] = {0, 0, w, 1, id, 1.f, false};
		out[1] = {0, 0, w, 1, fx, clamp01(overlayOpacity), true};
		return 2;
	}
	int copyCount() const { std::array<Region, 4> r; return regions(r); }

	void emit(Frame& f) const {
		std::array<Region, 4> r;
		const int n = regions(r);
		for (int i = 0; i < n; ++i) f.rect(r[size_t(i)].x0, r[size_t(i)].y0, r[size_t(i)].x1, r[size_t(i)].y1, r[size_t(i)].source, {r[size_t(i)].alpha});
	}

	void describe(Schematic& s) const {
		static const char* names[kMirrorLayouts] = {"MIRROR X", "MIRROR Y", "MIRROR XY", "FLIP X OVERLAY"};
		const bool overlay = layout == MirrorLayout::FlipXOverlay;
		std::array<Region, 4> r;
		const int n = regions(r);
		s.begin(std::string(names[int(layout)]) + (overlay ? fmt("  %d LAYERS", n) : fmt("  %d COPIES", n)),
			overlay ? fmt("BLEND %d%% FLIPPED", percent(overlayOpacity))
				: std::string(layout == MirrorLayout::X ? "VERTICAL SEAM" : layout == MirrorLayout::Y ? "HORIZONTAL SEAM" : "TWO SEAMS"));
		const float w = kAspect, mx = w * 0.5f;
		if (overlay) {
			// Two offset sheets: the source and the flipped layer at its real opacity.
			s.box('F', Schematic::Muted, 0.6f, 0.04f, 0.18f, w * 0.72f, 0.98f);
			s.box('O', Schematic::Primary, 1.f, 0.04f, 0.18f, w * 0.72f, 0.98f);
			if (overlayOpacity > 0.f) s.box('F', Schematic::Accent, overlayOpacity, w * 0.28f, 0.02f, w - 0.04f, 0.82f);
			s.box('O', Schematic::Accent, 0.35f + 0.65f * overlayOpacity, w * 0.28f, 0.02f, w - 0.04f, 0.82f);
			s.segment('A', Schematic::Primary, 1.f, {w * 0.72f, 0.5f}, {w * 0.32f, 0.5f});
			return;
		}
		for (int i = 0; i < n; ++i) {
			const Region& q = r[size_t(i)];
			s.box('F', q.reflected ? Schematic::Muted : Schematic::Primary, q.reflected ? 0.55f : 0.8f, q.x0 + 0.02f, q.y0 + 0.02f, q.x1 - 0.02f, q.y1 - 0.02f);
		}
		if (layout != MirrorLayout::Y) { // vertical seam, arrow source -> reflection
			s.segment('L', Schematic::Accent, 1.f, {mx, 0.f}, {mx, 1.f});
			s.segment('A', Schematic::Accent, 1.f, {mx - 0.45f, 0.25f}, {mx + 0.45f, 0.25f});
		}
		if (layout != MirrorLayout::X) {
			s.segment('L', Schematic::Accent, 1.f, {0.f, 0.5f}, {w, 0.5f});
			s.segment('A', Schematic::Accent, 1.f, {w * 0.2f, 0.24f}, {w * 0.2f, 0.78f});
		}
	}
};

// =========================================================================================================
// 2. Mechanical Iris - mirrored angular wedges around ratcheting apertures.
constexpr std::array<int, 4> kIrisOrders{{3, 4, 6, 8}};

struct IrisMode {
	static constexpr int kMaxApertures = 3, kArcSteps = 4;
	int requestedOrder = 6;
	float travel = 0.7f;
	int satellites = 2;

	struct Aperture {
		Vec2 centre;
		float radius = 0.f, timeOffset = 0.f, direction = 1.f, sourceAngle = 0.f, presence = 1.f;
	};
	std::array<Aperture, kMaxApertures> apertures; // [0] principal
	int order = 6;
	float clock = 0.f, fade = 1.f;
	bool revealSource = true; // curated preset: open aperture shows the source, else dark
	int topologyBuilds = 0;
	Cycle cycle{{{2.2f, 3.0f, 3.4f, 3.0f}}}; // closed, opening, open, closing

	void seed(uint32_t s) {
		Rng rng(s ^ 0x1215u);
		revealSource = (rng.next() & 1u) != 0u;
		const float base = rng.range(-kPi, kPi), dir = (rng.next() & 1u) ? 1.f : -1.f;
		apertures[0] = {{kAspect * 0.5f, 0.5f}, 0.46f, 0.f, dir, base, 1.f};
		const bool high = (rng.next() & 1u) != 0u;
		apertures[1] = {{kAspect * 0.135f, high ? 0.30f : 0.70f}, 0.19f, 3.1f, -dir, base + 1.9f, 1.f};
		apertures[2] = {{kAspect * 0.865f, high ? 0.70f : 0.30f}, 0.19f, 6.4f, -dir, base - 1.9f, 1.f};
		clock = 4.f; order = requestedOrder; fade = 1.f; ++topologyBuilds;
		for (int i = 1; i < kMaxApertures; ++i) apertures[size_t(i)].presence = i <= satellites ? 1.f : 0.f;
	}

	void update(float dt) {
		clock += dt;
		if (requestedOrder != order) { // wedge topology changes only while the blades are faded out
			fade = approach(fade, 0.f, dt / 0.25f);
			if (fade <= 0.f) { order = requestedOrder; ++topologyBuilds; }
		} else {
			fade = approach(fade, 1.f, dt / 0.35f);
		}
		for (int i = 1; i < kMaxApertures; ++i)
			apertures[size_t(i)].presence = approach(apertures[size_t(i)].presence, i <= satellites ? 1.f : 0.f, dt * 2.f);
	}

	float wedgeAngle() const { return kPi / float(order); } // 2 x order mirrored wedges
	float opening(const Aperture& a) const {
		int phase;
		float k;
		cycle.at(clock + a.timeOffset, phase, k);
		return phase == 0 ? 0.f : phase == 1 ? smooth(k) : phase == 2 ? 1.f : 1.f - smooth(k);
	}
	// Angular phase: ratchets forward while opening, half back while closing, still during both dwells.
	float angle(const Aperture& a) const {
		const float t = clock + a.timeOffset, step = 2.f * wedgeAngle();
		int phase;
		float k;
		cycle.at(t, phase, k);
		const float turns = std::fmod(std::floor(t / cycle.period()), float(order * 2));
		float v = turns * 0.5f;
		if (phase == 1) v += smooth(k);
		else if (phase == 2) v += 1.f;
		else if (phase == 3) v += 1.f - 0.5f * smooth(k);
		return a.direction * v * step;
	}
	// Opening circumradius of the order-sided blade polygon.
	float innerRadius(const Aperture& a) const { return a.radius * (0.07f + 0.75f * clamp01(travel) * opening(a)); }
	// Distance from the centre to the blade polygon along `beta`.
	float bladeRadius(const Aperture& a, float beta) const {
		const float side = 2.f * kPi / float(order);
		float local = std::fmod(beta - angle(a), side);
		if (local < 0.f) local += side;
		return innerRadius(a) * std::cos(side * 0.5f) / std::cos(local - side * 0.5f);
	}
	// Area of the opening / area of the tessellated outer disc.
	float openFraction(const Aperture& a) const {
		const float inner = 0.5f * float(order) * std::sin(2.f * kPi / float(order)) * innerRadius(a) * innerRadius(a);
		const int segments = order * 2 * kArcSteps;
		const float outer = 0.5f * float(segments) * std::sin(2.f * kPi / float(segments)) * a.radius * a.radius;
		return outer > 0.f ? inner / outer : 0.f;
	}
	// Destination->source map of wedge k: odd wedges mirror, so shared edges sample identical source points.
	Affine wedgeMapping(const Aperture& a, int k) const {
		const float theta = wedgeAngle(), start = angle(a) + float(k) * theta;
		const Vec2 c = a.centre, sc{kAspect * 0.5f, 0.5f};
		const Affine toCentre = Affine::translate(sc - c);
		if ((k & 1) == 0) return toCentre.after(Affine::rotate(c, a.sourceAngle - start));
		return toCentre.after(Affine::reflect(c, (a.sourceAngle + theta + start) * 0.5f));
	}
	const char* phaseName() const {
		int phase;
		float k;
		cycle.at(clock + apertures[0].timeOffset, phase, k);
		static const char* names[4] = {"CLOSED", "OPENING", "OPEN", "CLOSING"};
		return requestedOrder != order ? "REFITTING" : names[phase];
	}
	int visibleApertures() const { int n = 1; for (int i = 1; i < kMaxApertures; ++i) n += apertures[size_t(i)].presence > 0.01f; return n; }

	// Corner points of wedge k's annular sector.
	void wedgePoints(const Aperture& a, int k, Vec2 (&inner)[kArcSteps + 1], Vec2 (&outer)[kArcSteps + 1]) const {
		const float theta = wedgeAngle(), start = angle(a) + float(k) * theta;
		for (int i = 0; i <= kArcSteps; ++i) {
			const float beta = start + theta * float(i) / float(kArcSteps);
			inner[i] = a.centre + polar(beta, bladeRadius(a, beta));
			outer[i] = a.centre + polar(beta, a.radius);
		}
	}

	void emit(Frame& f) const {
		f.rect(0, 0, kAspect, 1, Affine{}, {1.f, 0.26f}); // dark negative space around the apertures
		const Rgb metal{0.78f, 0.84f, 0.80f}, black{0.015f, 0.02f, 0.02f};
		for (int n = 0; n < kMaxApertures; ++n) {
			const Aperture& a = apertures[size_t(n)];
			if (a.presence <= 0.01f) continue;
			const float alpha = smooth(a.presence);
			// What shows through the opening.
			Vec2 hole[8];
			const float side = 2.f * kPi / float(order);
			for (int i = 0; i < order; ++i) hole[i] = a.centre + polar(angle(a) + side * float(i), innerRadius(a));
			if (revealSource) f.polygon(hole, order, Affine{}, {alpha});
			else f.polygon(hole, order, Affine{}, {alpha, 1.f, 1.f, black});
			for (int k = 0; k < order * 2; ++k) {
				Vec2 in[kArcSteps + 1], out[kArcSteps + 1];
				wedgePoints(a, k, in, out);
				const Affine map = wedgeMapping(a, k);
				for (int i = 0; i < kArcSteps; ++i) { // one convex quad per arc step
					const Vec2 q[4] = {in[i], out[i], out[i + 1], in[i + 1]};
					f.polygon(q, 4, map, {alpha * fade, 1.f});
				}
				f.line(in[0], out[0], 0.0022f, metal, 0.30f * alpha * fade);
				for (int i = 0; i < kArcSteps; ++i) {
					f.line(in[i], in[i + 1], 0.005f, metal, 0.85f * alpha * fade);
					f.line(out[i], out[i + 1], 0.006f, metal, 0.55f * alpha);
				}
			}
		}
	}

	void describe(Schematic& s) const {
		const int sats = visibleApertures() - 1;
		std::string line2 = std::string(phaseName()) + fmt("  PHASE %d DEG", int(std::lround(std::fmod(angle(apertures[0]) * 180.f / kPi + 3600.f, 360.f))));
		if (sats) line2 += fmt("  +%d", sats);
		s.begin(fmt("ORDER %d  OPEN %d%%", order, percent(openFraction(apertures[0]))), line2);
		// The principal aperture, scaled to fill the diagram's height, from its real wedge angles and opening.
		const Aperture& a = apertures[0];
		const float k = 0.49f / a.radius;
		auto place = [&](Vec2 p) { return Vec2{kAspect * 0.5f, 0.5f} + (p - a.centre) * k; };
		for (int w = 0; w < order * 2; ++w) {
			Vec2 in[kArcSteps + 1], out[kArcSteps + 1], poly[2 * (kArcSteps + 1)];
			wedgePoints(a, w, in, out);
			int n = 0;
			for (int i = 0; i <= kArcSteps; i += 2) poly[n++] = place(out[i]);
			for (int i = kArcSteps; i >= 0; i -= 2) poly[n++] = place(in[i]);
			s.add('F', (w & 1) ? Schematic::Muted : Schematic::Primary, (w & 1) ? 0.7f : 0.45f, poly, n);
		}
		Vec2 hole[9];
		for (int i = 0; i <= order; ++i) hole[i] = place(a.centre + polar(angle(a) + 2.f * kPi / float(order) * float(i), innerRadius(a)));
		s.add('L', Schematic::Accent, 1.f, hole, order + 1);
	}
};

} // namespace symbio
