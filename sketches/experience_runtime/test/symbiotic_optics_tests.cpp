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

int main() {
	testMirror();
	testIris();
	testQualityAndParameters();
	testBoundsAndSchematic();
	std::printf("symbiotic_optics_tests: %d checks, %d failed\n", g_total, g_failed);
	return g_failed ? 1 : 0;
}
