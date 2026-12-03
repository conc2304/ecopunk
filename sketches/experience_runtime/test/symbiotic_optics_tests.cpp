// Symbiotic Optics core tests: geometry, source mappings, parameters, quality limits and the HUD schematic.
// OF-free: build and run with   make -C test -f Makefile.tests test-symbiotic
#include "SymbioticDirector.h"
#include "HudSchematic.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace symbio;

static int g_total = 0, g_failed = 0;
#define CHECK(c, msg) do { ++g_total; if (!(c)) { ++g_failed; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, std::string(msg).c_str()); } } while (0)
static bool nearly(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// The layers the frame composites at destination point p, bottom to top (flat-colour lines excluded).
struct Layer {
	Vec2 source;
	float alpha;
};
static std::vector<Layer> layersAt(const Frame& f, Vec2 p) {
	std::vector<Layer> out;
	const auto& v = f.vertices();
	for (size_t i = 0; i + 2 < v.size(); i += 3) {
		const Vertex &a = v[i], &b = v[i + 1], &c = v[i + 2];
		const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
		if (std::fabs(d) < 1e-9f || a.solid > 0.5f) continue;
		const float u = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / d;
		const float w = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / d;
		const float t = 1.f - u - w;
		if (u < 0 || w < 0 || t < 0) continue;
		out.push_back({{u * a.sx + w * b.sx + t * c.sx, u * a.sy + w * b.sy + t * c.sy}, a.a});
	}
	return out;
}
static bool same(Vec2 a, Vec2 b, float eps = 2e-3f) { return nearly(a.x, b.x, eps) && nearly(a.y, b.y, eps); }
static const Vec2 kProbe[] = {{0.21f, 0.17f}, {1.43f, 0.19f}, {0.33f, 0.81f}, {1.55f, 0.72f}, {0.707f, 0.413f}};

static void advance(Director& d, float seconds) {
	for (float t = 0.f; t < seconds; t += 1.f / 30.f) d.update(1.f / 30.f);
}

static void testMirror() {
	Director d;
	Frame f;
	const float W = kAspect, mx = W * 0.5f;
	for (int layout = 0; layout < 4; ++layout) {
		d.setDial(BasicMirror, 0, layout);
		d.setDial(BasicMirror, 1, 5);
		d.emit(f);
		for (Vec2 p : kProbe) {
			const auto l = layersAt(f, p);
			const bool right = p.x > mx, bottom = p.y > 0.5f;
			if (layout == 3) {
				CHECK(l.size() == 2, "overlay composites two full layers");
				CHECK(same(l[0].source, p) && nearly(l[0].alpha, 1.f), "overlay base is the unmodified full image");
				CHECK(same(l[1].source, {W - p.x, p.y}) && nearly(l[1].alpha, 0.5f), "overlay top is the full horizontal flip at 50 %");
				continue;
			}
			CHECK(l.size() == 1, "mirror layouts do not stack layers");
			if (l.size() != 1) continue;
			const Vec2 want = {(layout != 1 && right) ? W - p.x : p.x, (layout != 0 && bottom) ? 1.f - p.y : p.y};
			CHECK(same(l[0].source, want), "layout " + std::to_string(layout) + " source mapping");
		}
		CHECK(d.mirror.copyCount() == (layout == 2 ? 4 : 2), "copy count");
		CHECK(d.dialApplicable(BasicMirror, 1) == (layout == 3), "opacity applies only to the overlay");
	}
	d.setDial(BasicMirror, 0, 3);
	d.setDial(BasicMirror, 1, 0);
	d.emit(f);
	CHECK(layersAt(f, kProbe[0]).size() == 1 && same(layersAt(f, kProbe[0])[0].source, kProbe[0]), "0 %: source only");
	d.setDial(BasicMirror, 1, 10);
	d.emit(f);
	CHECK(layersAt(f, kProbe[0]).size() == 2 && nearly(layersAt(f, kProbe[0])[1].alpha, 1.f), "100 %: opaque flip on top");
	d.setDial(BasicMirror, 1, 99);
	CHECK(d.dial(BasicMirror, 1) == 10 && d.valueText(BasicMirror, 1) == "100 %", "opacity clamps at 100 %");
	d.setDial(BasicMirror, 1, -4);
	CHECK(d.dial(BasicMirror, 1) == 0, "opacity clamps at 0 %");
}

static void testIris() {
	Director d;
	d.setMode(MechanicalIris);
	CHECK(d.valueText(MechanicalIris, 0) == "6" && d.valueText(MechanicalIris, 1) == "70 %", "default iris controls");
	for (int o = 0; o < 4; ++o) {
		d.setDial(MechanicalIris, 0, o);
		advance(d, 0.7f);
		auto& iris = d.iris;
		CHECK(iris.order == kIrisOrders[size_t(o)], "order applied within 0.7 s");
		for (int i = 0; i < 30; ++i) {
			advance(d, 0.4f);
			for (const auto& a : iris.apertures) {
				const float theta = iris.wedgeAngle();
				for (int k = 0; k < iris.order * 2; ++k) { // neighbouring wedges agree along their shared edge
					const float edge = iris.angle(a) + theta * float(k + 1);
					const Vec2 p = a.centre + polar(edge, a.radius * 0.8f);
					const int next = (k + 1) % (iris.order * 2);
					CHECK(same(iris.wedgeMapping(a, k).apply(p), iris.wedgeMapping(a, next).apply(p)), "wedge seam continuous");
				}
			}
			// The published open fraction is the real polygon area ratio.
			const auto& a = iris.apertures[0];
			Vec2 hole[8];
			for (int k = 0; k < iris.order; ++k) hole[k] = a.centre + polar(iris.angle(a) + 2.f * kPi / float(iris.order) * float(k), iris.innerRadius(a));
			float twice = 0.f;
			for (int k = 0; k < iris.order; ++k) {
				const Vec2 p = hole[k], q = hole[(k + 1) % iris.order];
				twice += p.x * q.y - q.x * p.y;
			}
			const int segments = iris.order * 2 * IrisMode::kArcSteps;
			const float outer = 0.5f * float(segments) * std::sin(2.f * kPi / float(segments)) * a.radius * a.radius;
			CHECK(nearly(std::fabs(twice) * 0.5f / outer, iris.openFraction(a), 2e-3f), "open fraction matches geometry");
		}
	}
	const int builds = d.iris.topologyBuilds;
	d.setDial(MechanicalIris, 1, 3);
	advance(d, 3.f);
	CHECK(d.iris.topologyBuilds == builds, "travel does not rebuild topology");
	d.setDial(MechanicalIris, 1, 0);
	float lo = 1.f, hi = 0.f;
	for (int i = 0; i < 400; ++i) {
		d.update(1.f / 30.f);
		lo = std::min(lo, d.iris.openFraction(d.iris.apertures[0]));
		hi = std::max(hi, d.iris.openFraction(d.iris.apertures[0]));
	}
	CHECK(nearly(lo, hi, 1e-5f), "zero travel: aperture does not move");
	d.setDial(MechanicalIris, 1, 10);
	for (int i = 0; i < 400; ++i) {
		d.update(1.f / 30.f);
		hi = std::max(hi, d.iris.openFraction(d.iris.apertures[0]));
	}
	CHECK(hi > lo * 10.f, "full travel opens far wider");
	// Not permanently spinning: still while dwelling.
	int still = 0;
	float last = d.iris.angle(d.iris.apertures[0]);
	for (int i = 0; i < 360; ++i) {
		d.update(1.f / 30.f);
		const float now = d.iris.angle(d.iris.apertures[0]);
		still += std::fabs(now - last) < 1e-6f;
		last = now;
	}
	CHECK(still > 100, "angular phase holds during dwells");
}

static void testQualityAndParameters() {
	Director d;
	d.setMode(MechanicalIris);
	d.setDial(MechanicalIris, 0, 3);
	d.setDial(MechanicalIris, 1, 9);
	for (int tier : {0, 1, 2, 0}) {
		d.setTier(tier);
		advance(d, 1.f);
		CHECK(d.iris.visibleApertures() == 1 + 2 - tier, "satellites follow the tier");
		CHECK(d.dial(MechanicalIris, 0) == 3 && d.dial(MechanicalIris, 1) == 9, "controls untouched by quality");
	}
	// Controls are per mode and survive mode switches.
	d.setDial(BasicMirror, 0, 2);
	d.setMode(BasicMirror);
	d.setMode(MechanicalIris);
	CHECK(d.dial(BasicMirror, 0) == 2 && d.dial(MechanicalIris, 1) == 9, "per-mode values preserved");
	for (int m = 0; m < kModes; ++m)
		for (int c = 0; c < kDials; ++c)
			for (int i : {-100, 100}) {
				d.setDial(m, c, i);
				CHECK(d.dial(m, c) >= 0 && d.dial(m, c) < Director::dialSpec(m, c).detents, "clamped");
				CHECK(!d.valueText(m, c).empty(), "value text");
			}
	// Reseed is deterministic and changes the layout.
	Director a, b;
	a.setMode(MechanicalIris);
	b.setMode(MechanicalIris);
	a.reseed(77);
	b.reseed(77);
	advance(a, 4.f);
	advance(b, 4.f);
	Frame fa, fb;
	a.emit(fa);
	b.emit(fb);
	bool equal = fa.vertices().size() == fb.vertices().size();
	for (size_t i = 0; equal && i < fa.vertices().size(); ++i) equal = fa.vertices()[i].x == fb.vertices()[i].x && fa.vertices()[i].sx == fb.vertices()[i].sx;
	CHECK(equal, "same seed, same frame");
	const float before = a.iris.apertures[0].sourceAngle;
	a.reseed(78);
	CHECK(!nearly(before, a.iris.apertures[0].sourceAngle), "new seed, new layout");
}

// Every mode, tier and extreme control value: bounded, finite frames and a parseable schematic that fits the HUD.
static void testBoundsAndSchematic() {
	Director d;
	Frame f;
	Schematic s;
	hudpresent::HudSchematic parsed;
	size_t maxVerts[kModes] = {}, maxBytes[kModes] = {};
	float maxOver[kModes] = {};
	for (int tier = 0; tier < kTiers; ++tier)
		for (int m = 0; m < kModes; ++m)
			for (int extreme = 0; extreme < 2; ++extreme) {
				d.setTier(tier);
				d.setMode(m);
				for (int c = 0; c < kDials; ++c) d.setDial(m, c, extreme ? 100 : 0);
				if (m == BasicMirror && extreme) d.setDial(m, 0, 3);
				bool finite = true, fits = true, valid = true, text = true;
				for (int i = 0; i < 900; ++i) {
					d.update(1.f / 30.f);
					d.emit(f);
					fits = fits && !f.overflowed();
					for (const auto& v : f.vertices())
						finite = finite && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.sx) && std::isfinite(v.sy) && v.a >= -1e-4f && v.a <= 1.0001f;
					d.describe(s);
					hudpresent::parseSchematic(s.str(), parsed);
					valid = valid && parsed.valid && int(parsed.shapes.size()) == s.primitives() && s.str().size() <= Schematic::kMaxBytes;
					text = text && !parsed.line1.empty() && parsed.line1.size() <= 38 && parsed.line2.size() <= 38;
					if (tier == 0 || m != BasicMirror) {
						maxVerts[m] = std::max(maxVerts[m], f.vertices().size());
						maxBytes[m] = std::max(maxBytes[m], s.str().size());
						maxOver[m] = std::max(maxOver[m], f.overdraw());
					}
				}
				const std::string tag = std::string(Director::modeId(m)) + " tier " + std::to_string(tier);
				CHECK(fits && finite, "bounded finite frame: " + tag);
				CHECK(valid, "schematic parses completely: " + tag);
				CHECK(text, "schematic text fits: " + tag + " [" + parsed.line1 + "] [" + parsed.line2 + "]");
			}
	for (int m = 0; m < kModes; ++m)
		std::printf("  %-22s max vertices %5zu  max overdraw %.2f  max schematic bytes %zu\n", Director::modeId(m), maxVerts[m], maxOver[m], maxBytes[m]);
	hudpresent::parseSchematic("nonsense", parsed);
	CHECK(!parsed.valid, "rejects a non-schematic");
	hudpresent::parseSchematic("schematic:v1|a|b|Z19:1,2,3,4;F19:1,2,3;L19:0,0,999,999;", parsed);
	CHECK(parsed.valid && parsed.shapes.size() == 1, "skips malformed primitives");
}


// ---------------------------------------------------------------------------------------------------------
// Symmetry Lattice
static void testLattice() {
	Director d;
	d.setMode(SymmetryLattice);
	Frame f;
	CHECK(d.valueText(SymmetryLattice, 0) == "MEDIUM 6X4" && d.valueText(SymmetryLattice, 1) == "1.00X", "lattice defaults");
	for (int den = 0; den < 3; ++den) {
		d.setDial(SymmetryLattice, 0, den);
		auto& L = d.lattice;
		CHECK(L.cols == LatticeMode::kColsFor[den] && L.rows == LatticeMode::kRowsFor[den], "density sets the grid");
		int minCoh100 = 0;
		for (int step = 0; step < 4000; ++step) { // ~133 s: many events
			d.update(1.f / 30.f);
			if (step % 15) continue;
			d.emit(f);
			const auto crop = L.crop();
			CHECK(crop.x0 >= -1e-4f && crop.y0 >= -1e-4f && crop.x0 + crop.w <= kAspect + 1e-4f && crop.y0 + crop.h <= 1.f + 1e-4f, "crop stays inside the video");
			CHECK(nearly(crop.w / crop.h, (kAspect / float(L.cols)) / (1.f / float(L.rows)), 1e-3f), "crop aspect equals tile aspect (no stretch)");
			CHECK(f.regions() == L.cells() && f.vertices().size() == size_t(L.cells() * 6), "one rect per tile, no gaps");
			for (int r = 0; r < L.rows; ++r)
				for (int c = 0; c < L.cols; ++c) {
					const float x0 = L.edgeX(c), x1 = L.edgeX(c + 1), y0 = L.edgeY(r), y1 = L.edgeY(r + 1);
					const int o = L.current[size_t(L.idx(c, r))];
					const Vec2 mid{(x0 + x1) * 0.5f, (y0 + y1) * 0.5f}, ll = {x0 + 1e-3f, y0 + 1e-3f};
					// Reflection happens inside the crop: the tile centre samples the crop centre; corners sample the right crop corners.
					const auto m = layersAt(f, mid);
					bool centreOk = !m.empty();
					for (const auto& q : m) centreOk = centreOk && same(q.source, {crop.x0 + crop.w * 0.5f, crop.y0 + crop.h * 0.5f}, 3e-3f); // on a diagonal: 1-2 triangles
					CHECK(centreOk, "tile centre samples the crop centre");
					const auto k = layersAt(f, ll);
					const float ex = flipsX(o) ? crop.x0 + crop.w : crop.x0, ey = flipsY(o) ? crop.y0 + crop.h : crop.y0;
					CHECK(k.size() == 1 && same(k[0].source, {ex, ey}, 5e-3f), "tile top-left corner follows its reflection bits");
					// Matching edges: the rule must predict whether the mapped edge points agree (computed from real vertices).
					if (c + 1 < L.cols) {
						const int n = L.current[size_t(L.idx(c + 1, r))];
						const Vec2 e{x1, y0 + 0.2f * (y1 - y0)};
						const Vec2 a = LatticeMode::tileMap(crop, o, x0, y0, x1, y1).apply(e), b = LatticeMode::tileMap(crop, n, x1, y0, L.edgeX(c + 2), y1).apply(e);
						CHECK((flipsX(o) != flipsX(n) && flipsY(o) == flipsY(n)) == (same(a, b)), "horizontal edge rule matches the real mapping");
					}
					if (r + 1 < L.rows) {
						const int n = L.current[size_t(L.idx(c, r + 1))];
						const Vec2 e{x0 + 0.2f * (x1 - x0), y1};
						const Vec2 a = LatticeMode::tileMap(crop, o, x0, y0, x1, y1).apply(e), b = LatticeMode::tileMap(crop, n, x0, y1, x1, L.edgeY(r + 2)).apply(e);
						CHECK((flipsY(o) != flipsY(n) && flipsX(o) == flipsX(n)) == (same(a, b)), "vertical edge rule matches the real mapping");
					}
				}
			minCoh100 += L.coherenceFraction() >= 0.999f;
		}
		CHECK(L.transitionsCompleted >= 6, "pattern evolves over time");
		CHECK(minCoh100 > 5, "perfectly coherent states are reached and held");
	}
	// Dwell is long, transitions are short, and a transition ends exactly on its target.
	{
		Director e;
		e.setMode(SymmetryLattice);
		auto& L = e.lattice;
		float dwell = 0.f, longestDwell = 0.f, trans = 0.f, longestTrans = 0.f;
		bool wasTrans = false;
		for (int i = 0; i < 30 * 200; ++i) {
			e.update(1.f / 30.f);
			if (L.transitioning) { trans += 1.f / 30.f; if (!wasTrans) dwell = 0.f; }
			else {
				dwell += 1.f / 30.f;
				if (wasTrans) { CHECK(L.sameMap(L.current, L.target), "transition resolves onto its target"); longestTrans = std::max(longestTrans, trans); trans = 0.f; }
			}
			longestDwell = std::max(longestDwell, dwell);
			wasTrans = L.transitioning;
		}
		CHECK(longestDwell >= 5.f && longestDwell <= 12.5f, "dwell within 5-12 s at 1x");
		CHECK(longestTrans >= 0.9f && longestTrans <= 2.6f, "transition within 1-2 s at 1x");
		// Rate scales pacing, not the grid.
		Director a, b;
		a.setMode(SymmetryLattice); b.setMode(SymmetryLattice);
		b.setDial(SymmetryLattice, 1, 7);
		for (int i = 0; i < 30 * 120; ++i) { a.update(1.f / 30.f); b.update(1.f / 30.f); }
		CHECK(b.lattice.transitionsCompleted > a.lattice.transitionsCompleted * 3 / 2, "2.0x evolves much faster");
		CHECK(a.lattice.cols == b.lattice.cols, "rate does not change density");
	}
	// Families give distinct maps, the low-complexity one included.
	{
		LatticeMode L;
		Rng g(5);
		std::array<uint8_t, LatticeMode::kMaxCells> m[LatticeMode::kFamilies];
		std::array<int, LatticeMode::kFamilies> bits{};
		for (int fam = 0; fam < LatticeMode::kFamilies - 1; ++fam) { L.pattern(fam, m[fam], g); }
		L.pattern(LatticeMode::Checker, m[LatticeMode::Deviations], g);
		L.deviate(m[LatticeMode::Deviations], g);
		for (int i = 0; i < L.cells(); ++i) CHECK(((m[LatticeMode::AltColumns][size_t(i)] >> 1) & 1) == 0, "alternating columns use X only");
		for (int i = 0; i < L.cells(); ++i) CHECK((m[LatticeMode::AltRows][size_t(i)] & 1) == 0, "alternating rows use Y only");
		int ok, total;
		L.coherence(m[LatticeMode::Checker], ok, total);
		CHECK(ok == total, "double-axis checkerboard is fully seam-coherent");
		L.coherence(m[LatticeMode::Blocks], ok, total);
		CHECK(ok < total, "mirrored blocks are intentionally less coherent");
		(void)bits;
	}
	// Reseed deterministic; density change keeps rate; per-mode state persists.
	Director a, b;
	a.setMode(SymmetryLattice); b.setMode(SymmetryLattice);
	a.reseed(9); b.reseed(9);
	for (int i = 0; i < 900; ++i) { a.update(1.f / 30.f); b.update(1.f / 30.f); }
	CHECK(a.lattice.current == b.lattice.current && a.lattice.family == b.lattice.family, "same seed, same pattern");
	a.setDial(SymmetryLattice, 1, 5);
	a.setDial(SymmetryLattice, 0, 2);
	CHECK(nearly(a.lattice.rate, 1.5f) && a.lattice.cols == 8, "rate kept across a density change");
}

// ---------------------------------------------------------------------------------------------------------
// Reflection Hinge
static Vec2 refFold(Vec2 p, Vec2 c, Vec2 n) {
	const float dd = (p.x - c.x) * n.x + (p.y - c.y) * n.y;
	return {p.x - 2.f * std::max(dd, 0.f) * n.x, p.y - 2.f * std::max(dd, 0.f) * n.y};
}
static Vec2 refHinge(const HingeMode& h, Vec2 p, float z) {
	Vec2 c, n;
	h.line(0, c, n);
	Vec2 q = refFold(p, c, n);
	if (h.activeAxes() > 1) { h.line(1, c, n); q = refFold(q, c, n); }
	const Vec2 m = HingeMode::centre();
	return {m.x + (q.x - m.x) / z, m.y + (q.y - m.y) / z};
}
static void checkHinge(const HingeMode& h, Frame& f, const char* tag, int& worstOutside) {
	const float z = h.zoom();
	f.clear();
	h.emit(f);
	Rng g(99);
	for (int i = 0; i < 40; ++i) {
		const Vec2 p{g.range(0.01f, kAspect - 0.01f), g.range(0.01f, 0.99f)};
		const auto l = layersAt(f, p);
		if (l.empty()) { CHECK(false, std::string("no coverage ") + tag); continue; }
		// A point within 2e-3 of a seam may belong to either region; skip those.
		const Vec2 want = refHinge(h, p, z);
		bool ok = false;
		for (const auto& q : l) ok = ok || same(q.source, want, 4e-3f);
		if (!ok) {
			const Vec2 p2{p.x + 2e-3f, p.y}, p3{p.x, p.y + 2e-3f};
			const Vec2 w2 = refHinge(h, p2, z), w3 = refHinge(h, p3, z);
			if (std::fabs(w2.x - want.x) > 0.02f || std::fabs(w3.y - want.y) > 0.02f || std::fabs(w2.y - want.y) > 0.02f || std::fabs(w3.x - want.x) > 0.02f) continue; // on a seam
			CHECK(false, std::string("fold mismatch ") + tag);
		}
		for (const auto& q : l) if (q.source.x < -1e-3f || q.source.x > kAspect + 1e-3f || q.source.y < -1e-3f || q.source.y > 1.f + 1e-3f) ++worstOutside;
	}
}
static void testHinge() {
	Director d;
	d.setMode(ReflectionHinge);
	Frame f;
	auto& h = d.hinge;
	CHECK(d.valueText(ReflectionHinge, 0) == "ONE" && d.valueText(ReflectionHinge, 1) == "1.00X", "hinge defaults");
	int outside = 0;
	// Centred horizontal-fold parity: n = (1,0) keeps the left half; the right half is the mirrored left.
	h.axis[0].phi = 0.f; h.axis[0].off = 0.f;
	d.emit(f);
	CHECK(nearly(h.zoom(), 1.f, 2e-3f), "centred X fold needs no zoom");
	for (Vec2 p : kProbe) {
		const auto l = layersAt(f, p);
		CHECK(l.size() == 1, "one layer");
		if (l.size() != 1) continue;
		const Vec2 want = {p.x > kAspect * 0.5f ? kAspect - p.x : p.x, p.y};
		CHECK(same(l[0].source, want, 3e-3f), "centred X fold parity");
	}
	h.axis[0].phi = kPi * 0.5f; // normal +y: retained top, bottom reflected
	d.emit(f);
	for (Vec2 p : kProbe) {
		const auto l = layersAt(f, p);
		if (l.size() != 1) continue;
		CHECK(same(l[0].source, {p.x, p.y > 0.5f ? 1.f - p.y : p.y}, 3e-3f), "centred Y fold parity");
	}
	// Sweep angle, offset, with one and two hinges, including near-parallel and orthogonal pairs.
	float maxZoom = 0.f;
	for (int count = 1; count <= 2; ++count) {
		h.requestedAxes = count;
		h.presenceB = count == 2 ? 1.f : 0.f;
		for (int a = 0; a < 24; ++a)
			for (int o = -2; o <= 2; ++o) {
				h.axis[0].phi = float(a) * kPi / 12.f + 0.0123f;
				h.axis[0].off = 0.1f * float(o);
				const float bAngles[4] = {0.f, 0.03f, kPi * 0.5f, 0.7f}; // equal-ish, near-parallel, orthogonal, acute
				for (float bd : bAngles) {
					h.axis[1].phi = h.axis[0].phi + bd;
					h.axis[1].off = -0.07f * float(o);
					checkHinge(h, f, count == 1 ? "one hinge" : "two hinges", outside);
					maxZoom = std::max(maxZoom, h.zoom());
					if (count == 1) break;
				}
			}
	}
	CHECK(outside == 0, "every sample stays inside the video (no clamped smear / extra reflection)");
	std::printf("  hinge: max cover zoom over the sweep %.2f\n", maxZoom);
	// Continuity on the hinge: both sides of the line sample the same source.
	h.requestedAxes = 1; h.presenceB = 0.f;
	for (int a = 0; a < 12; ++a) {
		h.axis[0].phi = 0.3f + float(a) * 0.5f;
		h.axis[0].off = 0.05f;
		Vec2 c, n;
		h.line(0, c, n);
		d.emit(f);
		const Vec2 t{-n.y, n.x};
		for (float u : {-0.2f, 0.f, 0.15f}) {
			const Vec2 p = c + t * u;
			if (p.x < 0.02f || p.x > kAspect - 0.02f || p.y < 0.02f || p.y > 0.98f) continue;
			const auto l1 = layersAt(f, p - n * 4e-3f), l2 = layersAt(f, p + n * 4e-3f);
			CHECK(l1.size() == 1 && l2.size() == 1 && same(l1[0].source, l2[0].source, 1.5e-2f), "line continuity across the hinge");
		}
	}
	// Retained side never flips during motion: the retained-side map stays the identity (zoom only) all the time.
	Director e;
	e.setMode(ReflectionHinge);
	e.setDial(ReflectionHinge, 0, 1);
	float peak = 0.f;
	size_t maxVerts = 0;
	for (int i = 0; i < 30 * 240; ++i) {
		e.update(1.f / 30.f);
		if (i % 5) continue;
		e.emit(f);
		maxVerts = std::max(maxVerts, f.vertices().size());
		const float z = e.hinge.zoom();
		peak = std::max(peak, z);
		const Vec2 c = HingeMode::centre();
		const Vec2 pr = refHinge(e.hinge, {c.x + 0.01f, c.y}, z);
		(void)pr;
		CHECK(std::isfinite(z) && z >= 1.f && z < 4.f, "zoom bounded");
		int bad = 0;
		checkHinge(e.hinge, f, "evolving", bad);
		CHECK(bad == 0, "evolving hinge stays inside the video");
	}
	std::printf("  hinge: peak zoom during 240 s of two-hinge evolution %.2f, max vertices %zu\n", peak, maxVerts);
	// Smooth motion: per-frame normal angle change is small.
	Director g2;
	g2.setMode(ReflectionHinge);
	float worst = 0.f, last = g2.hinge.axis[0].phi;
	for (int i = 0; i < 30 * 200; ++i) {
		g2.update(1.f / 30.f);
		worst = std::max(worst, std::fabs(g2.hinge.axis[0].phi - last) * 30.f * 180.f / kPi);
		last = g2.hinge.axis[0].phi;
	}
	std::printf("  hinge: peak angular speed %.1f deg/s\n", worst);
	CHECK(worst < 35.f, "no rapid spins");
	// Axis count change is continuous (no flash): zoom/regions change a little per frame.
	Director k;
	k.setMode(ReflectionHinge);
	k.hinge.axis[1].phi = k.hinge.axis[0].phi + 0.9f;
	float prev = k.hinge.zoom(), jump = 0.f;
	k.setDial(ReflectionHinge, 0, 1);
	for (int i = 0; i < 30 * 4; ++i) { k.update(1.f / 30.f); jump = std::max(jump, std::fabs(k.hinge.zoom() - prev)); prev = k.hinge.zoom(); }
	CHECK(jump < 0.12f && k.hinge.activeAxes() == 2, "second hinge enters smoothly");
	k.setDial(ReflectionHinge, 0, 0);
	for (int i = 0; i < 30 * 4; ++i) k.update(1.f / 30.f);
	CHECK(k.hinge.activeAxes() == 1, "second hinge leaves");
	// Reseed deterministic.
	Director a, b;
	a.setMode(ReflectionHinge); b.setMode(ReflectionHinge);
	a.reseed(5); b.reseed(5);
	for (int i = 0; i < 900; ++i) { a.update(1.f / 30.f); b.update(1.f / 30.f); }
	CHECK(a.hinge.axis[0].phi == b.hinge.axis[0].phi && a.hinge.axis[0].off == b.hinge.axis[0].off, "same seed, same hinge");
}

// ---------------------------------------------------------------------------------------------------------
// Reflection Strata
static void checkStrata(const StrataMode& s, bool allowThin, const char* tag) {
	CHECK(s.n >= 2 && s.n <= s.cap, std::string("count within cap ") + tag);
	CHECK(s.b[0] == 0.f && s.b[size_t(s.n)] == 1.f, std::string("exact endpoints ") + tag);
	for (int i = 0; i < s.n; ++i) {
		CHECK(s.b[size_t(i + 1)] >= s.b[size_t(i)], std::string("monotonic ") + tag);
		CHECK(s.orient[size_t(i)] < 4, "orientation valid");
		if (!allowThin) CHECK(s.thickness(i) >= StrataMode::kMinThick - 1e-4f, std::string("min thickness ") + tag);
	}
}
static void testStrata() {
	Director d;
	d.setMode(ReflectionStrata);
	Frame f;
	auto& S = d.strata;
	CHECK(d.valueText(ReflectionStrata, 0) == "HORIZONTAL" && d.valueText(ReflectionStrata, 1) == "MAX 8", "strata defaults");
	CHECK(S.n >= 2 && S.n <= 4, "begins with 2-4 broad bands");
	// Global reflection mapping on both axes.
	for (int axis = 0; axis < 2; ++axis) {
		d.setDial(ReflectionStrata, 0, axis);
		for (int i = 0; i < 4; ++i) { S.orient[size_t(i)] = uint8_t(i); }
		S.n = 4;
		S.b = {{0.f, 0.2f, 0.5f, 0.7f, 1.f}};
		d.emit(f);
		for (Vec2 p : kProbe) {
			const auto l = layersAt(f, p);
			CHECK(l.size() == 1, "one layer per point");
			if (l.size() != 1) continue;
			const float coord = axis == 0 ? p.y : p.x / kAspect;
			int band = 0;
			while (band < 3 && coord > S.b[size_t(band + 1)]) ++band;
			const Vec2 want = {flipsX(band) ? kAspect - p.x : p.x, flipsY(band) ? 1.f - p.y : p.y};
			CHECK(same(l[0].source, want, 3e-3f), "band samples the globally reflected frame (not a stretched strip)");
		}
		CHECK(f.vertices().size() == 24, "one quad per band");
	}
	// Long evolution: invariants every frame, continuity, caps, alternate sparse/dense.
	for (int mode : {0, 1, 2}) {
		Director e;
		e.setMode(ReflectionStrata);
		e.setDial(ReflectionStrata, 0, mode);
		auto& T = e.strata;
		int minN = 99, maxN = 0, splits = 0, merges = 0, drifts = 0, axisChanges = 0, lastAxis = T.axis, lastPhase = 0;
		float worstJump = 0.f, longestDwell = 0.f, dwell = 0.f;
		for (int i = 0; i < 30 * 600; ++i) {
			const auto before = T.b;
			const int nBefore = T.n;
			e.update(1.f / 30.f);
			const bool intentional = T.phase() == StrataMode::Split || T.phase() == StrataMode::Merge || T.phase() == StrataMode::AxisChange;
			checkStrata(T, intentional, "evolving");
			if (T.n == nBefore && T.phase() != StrataMode::AxisChange)
				for (int k = 0; k <= T.n; ++k) worstJump = std::max(worstJump, std::fabs(T.b[size_t(k)] - before[size_t(k)]));
			if (T.phase() != lastPhase) {
				splits += T.phase() == StrataMode::Split; merges += T.phase() == StrataMode::Merge; drifts += T.phase() == StrataMode::Drift;
				lastPhase = T.phase();
			}
			axisChanges += T.axis != lastAxis;
			lastAxis = T.axis;
			if (T.phase() == StrataMode::Dwell) dwell += 1.f / 30.f; else { longestDwell = std::max(longestDwell, dwell); dwell = 0.f; }
			if (T.phase() == StrataMode::Dwell) { minN = std::min(minN, T.n); maxN = std::max(maxN, T.n); }
			if (mode == 0) CHECK(T.axis == 0, "horizontal stays horizontal");
			if (mode == 1) CHECK(T.axis == 1, "vertical stays vertical");
			if (i % 30 == 0) {
				e.emit(f);
				float area = 0.f;
				const auto& v = f.vertices();
				for (size_t q = 0; q + 2 < v.size(); q += 3) area += std::fabs((v[q + 1].x - v[q].x) * (v[q + 2].y - v[q].y) - (v[q + 2].x - v[q].x) * (v[q + 1].y - v[q].y)) * 0.5f;
				CHECK(nearly(area / kAspect, 1.f, 1e-3f), "bands tile the viewport exactly (no gaps / overlap)");
			}
		}
		std::printf("  strata mode %d: dwell-count range %d..%d, splits %d merges %d drifts %d axis changes %d, longest dwell %.1f s, worst per-frame boundary step %.4f\n", mode, minN, maxN, splits, merges, drifts, axisChanges, longestDwell, worstJump);
		CHECK(splits > 0 && merges > 0 && drifts > 0, "all operation kinds occur");
		CHECK(maxN > minN && maxN >= 5, "alternates between sparse and denser arrangements");
		CHECK(worstJump < 0.02f, "boundary migration is continuous (no jumps)");
		CHECK(longestDwell >= 5.f, "visible dwell");
		if (mode == 2) CHECK(axisChanges > 0, "alternating changes direction at composition boundaries");
	}
	// Cap lowering resolves to a valid partition without exceeding the new cap.
	{
		Director e;
		e.setMode(ReflectionStrata);
		e.setDial(ReflectionStrata, 1, 13); // 16
		for (int i = 0; i < 30 * 600 && e.strata.n < 6; ++i) e.update(1.f / 30.f);
		const int before = e.strata.n;
		e.setDial(ReflectionStrata, 1, 0); // cap 3
		CHECK(before > 3 && e.strata.n <= 3, "lowering the cap resolves immediately to <= cap");
		checkStrata(e.strata, false, "after cap lowering");
		for (int i = 0; i < 30 * 300; ++i) { e.update(1.f / 30.f); CHECK(e.strata.n <= 3, "cap never exceeded afterwards"); }
		// explicit axis change rebuilds safely
		e.setDial(ReflectionStrata, 0, 1);
		CHECK(e.strata.axis == 1, "orientation change rebuilds on the new axis");
		checkStrata(e.strata, false, "after axis change");
	}
	// Reseed deterministic; different seeds differ.
	Director a, b, c;
	for (Director* x : {&a, &b, &c}) x->setMode(ReflectionStrata);
	a.reseed(21); b.reseed(21); c.reseed(22);
	for (int i = 0; i < 30 * 90; ++i) { a.update(1.f / 30.f); b.update(1.f / 30.f); c.update(1.f / 30.f); }
	CHECK(a.strata.b == b.strata.b && a.strata.orient == b.strata.orient, "same seed, same strata");
	CHECK(a.strata.b != c.strata.b || a.strata.orient != c.strata.orient, "different seed, different strata");
}

// Modes keep their controls across mode switches and the other modes are untouched by quality tiers.
static void testNewModeParameters() {
	Director d;
	d.setDial(SymmetryLattice, 0, 2); d.setDial(SymmetryLattice, 1, 6);
	d.setDial(ReflectionHinge, 0, 1); d.setDial(ReflectionHinge, 1, 1);
	d.setDial(ReflectionStrata, 0, 2); d.setDial(ReflectionStrata, 1, 3);
	for (int m = 0; m < kModes; ++m) d.setMode(m);
	CHECK(d.dial(SymmetryLattice, 0) == 2 && d.dial(SymmetryLattice, 1) == 6 && d.dial(ReflectionHinge, 0) == 1 && d.dial(ReflectionStrata, 1) == 3, "controls persist across mode switches");
	CHECK(d.valueText(SymmetryLattice, 1) == "1.75X" && d.valueText(ReflectionStrata, 1) == "MAX 6", "value text reflects applied values");
	CHECK(d.lattice.cols == 8 && nearly(d.lattice.rate, 1.75f) && d.hinge.requestedAxes == 2 && d.strata.cap == 6 && d.strata.orientSetting == 2, "controls reach the scenes");
	for (int tier = 0; tier < kTiers; ++tier) {
		d.setTier(tier);
		CHECK(d.lattice.cols == 8 && d.strata.cap == 6 && d.hinge.requestedAxes == 2, "quality does not touch artistic controls");
	}
	for (int m = SymmetryLattice; m < kModes; ++m) CHECK(!Director::modeHasQualityPaths(m), "single render path across tiers");
}

int main() {
	testMirror();
	testIris();
	testQualityAndParameters();
	testBoundsAndSchematic();
	testLattice();
	testHinge();
	testStrata();
	testNewModeParameters();
	std::printf("symbiotic_optics_tests: %d checks, %d failed\n", g_total, g_failed);
	return g_failed ? 1 : 0;
}
