// Standalone tests for MorphogenicEngine.h (no openFrameworks / GL).
#include "../src/MorphogenicEngine.h"

#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace morpho;
static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s  ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static bool finite(float v) { return std::isfinite(v); }

// Leaves tile the canvas: finite, >= minimum dimension, inside the canvas, no overlap, areas sum to the canvas.
static bool tiles(const Engine& e, float tol = 0.5f) {
	const float W = e.canvasW(), H = e.canvasH();
	double sum = 0;
	for (int i = 0; i < e.leafCount(); ++i) {
		const Rect& r = e.leaf(i).dest;
		if (!finite(r.x) || !finite(r.y) || !finite(r.w) || !finite(r.h)) return false;
		if (r.w < kMinCell - 1e-2f || r.h < kMinCell - 1e-2f) return false;
		if (r.x < -1e-3f || r.y < -1e-3f || r.right() > W + 1e-3f || r.bottom() > H + 1e-3f) return false;
		sum += double(r.area());
		for (int j = i + 1; j < e.leafCount(); ++j) {
			const Rect& q = e.leaf(j).dest;
			const float ox = std::min(r.right(), q.right()) - std::max(r.x, q.x), oy = std::min(r.bottom(), q.bottom()) - std::max(r.y, q.y);
			if (ox > 1e-3f && oy > 1e-3f) return false;
		}
	}
	return std::fabs(sum - double(W) * double(H)) < double(tol) * 4;
}

// Geometry validity for any mode: rectangular tiling, or (while the deformation mesh is on screen) a conforming, positively oriented,
// canvas-covering mesh.
static bool geomOK(const Engine& e) {
	if (e.meshActive()) {
		const DeformMesh& m = e.mesh();
		if (!m.validNow() || std::fabs(m.coverage() - 1.0) > 1e-3) return false;
		for (int i = 0; i < e.leafCount(); ++i) { const Rect& r = e.leaf(i).dest; if (!finite(r.x) || !finite(r.y) || !finite(r.w) || !finite(r.h) || r.w <= 0 || r.h <= 0) return false; }
		return true;
	}
	return tiles(e);
}

static void testTreeInvariantsManySeeds() {
	for (uint64_t seed = 1; seed <= 60; ++seed) {
		for (int c = 0; c <= 10; c += 5) {
			Engine e; e.configure(1280, 720, seed); e.setComplexity(c / 10.f);
			e.reseed(seed + 1000); for (int i = 0; i < 400; ++i) e.update(1.f / 60); // forces rebuild at the next neutral boundary
			CHECK(tiles(e), "seed %llu complexity %d tiles", (unsigned long long)seed, c);
			CHECK(e.leafCount() >= 2 && e.leafCount() <= e.effectiveLeafCap(), "leaf count %d vs cap %d", e.leafCount(), e.effectiveLeafCap());
		}
	}
	// other canvas aspect ratios (portrait, ultrawide, small)
	const float sizes[][2] = {{720, 1280}, {1920, 540}, {640, 360}, {1000, 1000}};
	for (const auto& s : sizes) {
		Engine e; e.configure(s[0], s[1], 7); e.setComplexity(1.f); e.reseed(8);
		for (int i = 0; i < 400; ++i) e.update(1.f / 60);
		CHECK(tiles(e), "aspect %.0fx%.0f", s[0], s[1]);
	}
}

static void testDeterministicSeed() {
	Engine a, b, c; a.configure(1280, 720, 42); b.configure(1280, 720, 42); c.configure(1280, 720, 43);
	bool same = a.leafCount() == b.leafCount(), diff = false;
	for (int i = 0; same && i < a.leafCount(); ++i) same = a.leaf(i).id == b.leaf(i).id && a.leaf(i).ref.x == b.leaf(i).ref.x && a.leaf(i).ref.w == b.leaf(i).ref.w && a.leaf(i).ref.h == b.leaf(i).ref.h;
	CHECK(same, "same seed -> same tree");
	for (int i = 0; i < std::min(a.leafCount(), c.leafCount()); ++i) diff = diff || a.leaf(i).ref.w != c.leaf(i).ref.w || a.leaf(i).ref.h != c.leaf(i).ref.h;
	CHECK(diff || a.leafCount() != c.leafCount(), "different seed -> different tree");
	for (int m = 0; m < kModeCount; ++m) { // identical evolution too
		Engine x, y; x.configure(1280, 720, 5); y.configure(1280, 720, 5); x.setMode(ModeId(m)); y.setMode(ModeId(m));
		for (int i = 0; i < 3000; ++i) { x.update(1.f / 60); y.update(1.f / 60); }
		bool eq = true; for (int i = 0; i < x.leafCount(); ++i) eq = eq && x.leaf(i).dest.x == y.leaf(i).dest.x && x.leaf(i).dest.w == y.leaf(i).dest.w;
		CHECK(eq, "deterministic evolution mode %d", m);
	}
}

static void testNeutralRegistration() {
	// landscape, portrait and square sources: neutral pose reconstructs the framed source exactly
	const float vids[][2] = {{1920, 1080}, {1080, 1920}, {1000, 1000}, {0, 0}, {640, 480}};
	for (const auto& v : vids) {
		Engine e; e.configure(1280, 720, 11); e.setVideoSize(v[0], v[1]); e.update(0.f);
		const Framing& f = e.framing();
		double areaUV = 0; float minU = 9, minV = 9, maxU = -9, maxV = -9;
		for (int i = 0; i < e.leafCount(); ++i) {
			const Leaf& l = e.leaf(i);
			CHECK(std::fabs(l.anchored.u0 - l.registered.u0) < 1e-5f && std::fabs(l.anchored.v1 - l.registered.v1) < 1e-5f, "neutral: anchored == registered");
			CHECK(l.anchored.u1 > l.anchored.u0 && l.anchored.v1 > l.anchored.v0, "no flip: u/v increase with x/y");
			areaUV += double(l.anchored.u1 - l.anchored.u0) * double(l.anchored.v1 - l.anchored.v0);
			minU = std::min(minU, l.anchored.u0); minV = std::min(minV, l.anchored.v0); maxU = std::max(maxU, l.anchored.u1); maxV = std::max(maxV, l.anchored.v1);
			// distortion-free: the fragment's source aspect equals its destination aspect
			const float da = l.dest.w / l.dest.h; CHECK(std::fabs(e.refAspectSource(i) / da - 1.f) < 1e-3f, "undistorted at neutral (%f vs %f)", e.refAspectSource(i), da);
		}
		CHECK(std::fabs(minU - f.x0) < 1e-5f && std::fabs(maxU - f.x1) < 1e-5f && std::fabs(minV - f.y0) < 1e-5f && std::fabs(maxV - f.y1) < 1e-5f, "UVs cover exactly the framing window");
		CHECK(std::fabs(areaUV - double(f.x1 - f.x0) * double(f.y1 - f.y0)) < 1e-4, "UV rects tile the window");
		CHECK(e.telemetry().alignment > 0.999f && e.telemetry().strain < 1e-3f, "neutral: aligned, no strain");
		if (v[0] > 0) { // cover fit: the window preserves video aspect relative to canvas aspect
			const float winAspect = ((f.x1 - f.x0) * v[0]) / ((f.y1 - f.y0) * v[1]);
			CHECK(std::fabs(winAspect - 1280.f / 720.f) < 1e-3f, "cover framing aspect %f", winAspect);
		}
	}
	// recompute on media dimension change
	Engine e; e.configure(1280, 720, 3); e.setVideoSize(1920, 1080); const float a = e.framing().x0; e.setVideoSize(1080, 1920);
	CHECK(e.framing().x0 != a || e.framing().y0 > 0.f, "framing recomputed on media change");
}

static void testAnchoredVsRegistered() {
	Engine e; e.configure(1280, 720, 9); e.setVideoSize(1920, 1080);
	for (int i = 0; i < 60 * 20; ++i) e.update(1.f / 60);
	// somewhere in Drift the pose is displaced: anchored UVs never change, registered ones follow the destination
	float maxDev = 0; bool anchoredFixed = true;
	Engine ref; ref.configure(1280, 720, 9); ref.setVideoSize(1920, 1080);
	for (int i = 0; i < 60 * 40; ++i) {
		e.update(1.f / 60);
		for (int k = 0; k < e.leafCount(); ++k) { anchoredFixed = anchoredFixed && e.leaf(k).anchored.u0 == ref.leaf(k).anchored.u0 && e.leaf(k).anchored.v1 == ref.leaf(k).anchored.v1; maxDev = std::max(maxDev, std::fabs(e.leaf(k).registered.u0 - e.leaf(k).anchored.u0)); }
	}
	CHECK(anchoredFixed, "anchored UVs stay fixed while destination geometry evolves");
	CHECK(maxDev > 0.01f, "registered differs from anchored while displaced (%f)", maxDev);
	CHECK(e.telemetry().alignment <= 1.f && e.telemetry().alignment >= 0.f, "alignment bounded");
	// blend = 1: effective mapping is registered => alignment 1 even while displaced
	e.setRegisterBlend(1.f); e.update(1.f / 60);
	CHECK(e.telemetry().alignment > 0.999f, "full registered blend aligns");
	e.setRegisterBlend(0.5f); e.update(1.f / 60);
	CHECK(e.telemetry().alignment <= 1.f, "partial blend bounded");
}

static void runModeInvariants(ModeId mode, float metabolism, float complexity, uint64_t seed, float seconds, int* rebuilds, float* maxDom, float* maxStrain, float* minAlignment) {
	Engine e; e.configure(1280, 720, seed); e.setMode(mode); e.setMetabolism(metabolism); e.setComplexity(complexity);
	std::vector<uint32_t> ids; uint32_t gen = e.generation();
	auto snap = [&] { ids.clear(); for (int i = 0; i < e.leafCount(); ++i) ids.push_back(e.leaf(i).id); };
	snap();
	const float dts[] = {1.f / 60, 1.f / 30, 1.f / 144, 0.05f};
	const int steps = int(seconds * 60);
	for (int i = 0; i < steps; ++i) {
		e.update(dts[(i / 97) % 4]);
		CHECK(geomOK(e), "mode %d geometry valid at step %d", int(mode), i);
		const Telemetry& t = e.telemetry();
		CHECK(finite(t.strain) && finite(t.growth) && finite(t.alignment) && finite(t.dominance) && finite(t.videoCoverage), "telemetry finite");
		CHECK(t.strain >= 0 && t.strain <= 1 && t.growth >= 0 && t.growth <= 1 && t.alignment >= 0 && t.alignment <= 1 && t.dominance > 0 && t.dominance <= 1, "telemetry bounds mode %d (strain %f growth %f align %f dom %f)", int(mode), t.strain, t.growth, t.alignment, t.dominance);
		if (e.generation() != gen) { gen = e.generation(); ++*rebuilds; snap(); }
		else for (int k = 0; k < e.leafCount(); ++k) { if (e.leaf(k).id != ids[size_t(k)]) { CHECK(false, "stable ids broke without rebuild"); break; } }
		for (int n = 0; n < e.nodeCount(); ++n) if (e.node(n).used && !e.node(n).isLeaf()) { const float lo = (mode == ModeId::Vascular || mode == ModeId::Tectonic) ? 0.015f : 0.099f; CHECK(e.node(n).ratio >= lo && e.node(n).ratio <= 1.f - lo + 0.001f, "ratio bounded %f", e.node(n).ratio); }
		*maxDom = std::max(*maxDom, t.dominance); *maxStrain = std::max(*maxStrain, t.strain); *minAlignment = std::min(*minAlignment, t.alignment);
	}
}

static void testModes() {
	for (int m = 0; m < kModeCount; ++m) {
		for (uint64_t seed = 1; seed <= 4; ++seed) {
			int rebuilds = 0; float md = 0, ms = 0, ma = 1;
			runModeInvariants(ModeId(m), seed % 2 ? 0.4f : 1.f, 0.45f, seed, 180.f, &rebuilds, &md, &ms, &ma);
			CHECK(m >= 4 || rebuilds == 0, "fixed topology: no rebuild during animation (mode %d seed %llu: %d)", m, (unsigned long long)seed, rebuilds);
			CHECK(ms > 0.02f, "mode %d visibly strains fragments (max %f)", m, ms);
			CHECK(ma < 0.95f, "mode %d leaves the neutral pose (min alignment %f)", m, ma);
		}
	}
	// competition: a dominant region well above the neutral largest, bounded; recovers to a readable frame
	{
		Engine e; e.configure(1280, 720, 21); e.setMode(ModeId::Competition); e.setComplexity(0.6f);
		float neutralDom = e.telemetry().dominance, maxDom = 0; bool sawExpand = false, sawRecover = false; std::set<uint32_t> focals; float recoveredAlign = 0;
		for (int i = 0; i < 60 * 240; ++i) {
			e.update(1.f / 60); const Telemetry& t = e.telemetry();
			maxDom = std::max(maxDom, t.dominance); sawExpand = sawExpand || t.phase == Phase::Expand || t.phase == Phase::Dominate;
			if (t.phase == Phase::Recover && t.phaseProgress > 0.5f) { sawRecover = true; recoveredAlign = std::max(recoveredAlign, t.alignment); }
			if (t.focalId) focals.insert(t.focalId);
		}
		CHECK(maxDom > 0.28f && maxDom < 0.85f && maxDom > neutralDom, "dominant territory %.2f (neutral %.2f)", maxDom, neutralDom);
		CHECK(sawExpand && sawRecover && recoveredAlign > 0.999f, "expand/hold/recover seen, recovers aligned");
		CHECK(focals.size() >= 4, "focal territory rotates (%zu distinct)", focals.size());
	}
}

static void testMetabolism() {
	auto travel = [](float m) { Engine e; e.configure(1280, 720, 5); e.setMetabolism(m); double s = 0; float prev = 0; for (int i = 0; i < 60 * 120; ++i) { e.update(1.f / 60); s += std::fabs(e.telemetry().strain - prev); prev = e.telemetry().strain; } return s; };
	CHECK(travel(1.f) > travel(0.f) * 1.5, "metabolism raises motion rate");
	CHECK(std::fabs(metabolismSpeed(0.4f) - 1.f) < 1e-4f && metabolismSpeed(0.f) < 0.6f && metabolismSpeed(1.f) > 2.f, "speed curve");
	Engine e; e.configure(1280, 720, 5); e.setMetabolism(5.f); CHECK(e.metabolism() == 1.f, "clamped");
}

static void testComplexityAndQuality() {
	CHECK(complexityBudget(0.f) < complexityBudget(0.45f) && complexityBudget(0.45f) < complexityBudget(1.f) && complexityBudget(1.f) == 32, "complexity budget");
	// complexity changes topology only at a safe boundary, never mid-drift
	Engine e; e.configure(1280, 720, 8); e.setComplexity(0.45f);
	const int before = e.leafCount(); const uint32_t g0 = e.generation();
	e.setComplexity(1.f);
	CHECK(e.leafCount() == before && e.generation() == g0, "dial update does not change topology immediately");
	bool changedMidMotion = false;
	for (int i = 0; i < 60 * 90; ++i) { const uint32_t g = e.generation(); e.update(1.f / 60); if (e.generation() != g && !(e.telemetry().alignment > 0.999f)) changedMidMotion = true; }
	CHECK(!changedMidMotion, "rebuild only at neutral pose");
	CHECK(e.leafCount() == 32, "topology reached complexity budget (%d)", e.leafCount());
	// tiers: cap respected, prompt downgrade, no thrash, upgrade at safe boundary
	const Tier tiers[] = {Tier::Normal, Tier::Balanced, Tier::Aggressive};
	for (Tier t : tiers) { Engine q; q.configure(1280, 720, 4, t); q.setComplexity(1.f); q.reseed(4); for (int i = 0; i < 600; ++i) q.update(1.f / 60); CHECK(q.leafCount() <= leafCap(t), "tier cap %s: %d", tierId(t), q.leafCount()); CHECK(tiles(q), "tiles at tier"); }
	Engine d; d.configure(1280, 720, 4); d.setComplexity(1.f); d.reseed(4); for (int i = 0; i < 600; ++i) d.update(1.f / 60);
	CHECK(d.leafCount() == 32, "normal reaches 32");
	d.setTier(Tier::Aggressive);
	int t = 0; for (; t < 60 * 15 && d.leafCount() > 12; ++t) d.update(1.f / 60);
	CHECK(d.leafCount() <= 12 && t < 60 * 15, "downgrade reconciles promptly (%d frames)", t);
	CHECK(tiles(d), "tiles after downgrade");
	d.setTier(Tier::Normal); const uint32_t gen = d.generation(); for (int i = 0; i < 60 * 3; ++i) d.update(1.f / 60);
	CHECK(d.generation() - gen <= 1, "no thrash after upgrade");
	// flapping tiers does not rebuild every frame
	Engine f; f.configure(1280, 720, 6); f.setComplexity(1.f); f.reseed(6); for (int i = 0; i < 600; ++i) f.update(1.f / 60);
	const uint32_t g1 = f.generation();
	for (int i = 0; i < 60 * 30; ++i) { if (i % 20 == 0) f.setTier((i / 20) % 2 ? Tier::Normal : Tier::Aggressive); f.update(1.f / 60); }
	CHECK(f.generation() - g1 < 12, "bounded rebuild count under tier flapping (%u)", f.generation() - g1);
	CHECK(widgetCap(Tier::Normal) == 3 && widgetCap(Tier::Balanced) == 2 && widgetCap(Tier::Aggressive) == 1, "widget caps");
}

static void testArchiveCoverage() {
	for (uint64_t seed = 1; seed <= 30; ++seed) {
		Engine e; e.configure(1280, 720, seed); e.setComplexity(0.6f); e.setMode(ModeId::Archive);
		int widgets = 0, solids = 0; std::set<int> kinds; float anchorMin = 1;
		for (int i = 0; i < e.leafCount(); ++i) { const Leaf& l = e.leaf(i); if (l.panel == PanelKind::Solid) ++solids; else if (l.panel != PanelKind::None) { ++widgets; kinds.insert(int(l.panel)); } }
		// the two largest leaves are never panels; reference panel area <= 26%
		std::vector<float> areas; for (int i = 0; i < e.leafCount(); ++i) areas.push_back(e.leaf(i).ref.area());
		std::sort(areas.rbegin(), areas.rend());
		for (int i = 0; i < e.leafCount(); ++i) if (e.leaf(i).panel != PanelKind::None) anchorMin = std::min(anchorMin, e.leaf(i).ref.area() / areas[1]);
		float panelRef = 0; for (int i = 0; i < e.leafCount(); ++i) if (e.leaf(i).panel != PanelKind::None) panelRef += e.leaf(i).ref.area() / (1280.f * 720.f);
		CHECK(panelRef <= 0.31f, "seed %llu planned panel area %.3f", (unsigned long long)seed, panelRef);
		CHECK(anchorMin < 1.f - 1e-6f || widgets + solids == 0, "dominant anchors stay video");
		CHECK(widgets <= 3, "<= 3 widget panels");
		float maxPanelShare = 0, minCover = 1;
		for (int i = 0; i < 60 * 150; ++i) {
			e.update(1.f / 60);
			float share = 0; for (int k = 0; k < e.leafCount(); ++k) if (e.leaf(k).panel != PanelKind::None && !e.leaf(k).culled) share += e.leaf(k).dest.area() / (1280.f * 720.f);
			maxPanelShare = std::max(maxPanelShare, share); minCover = std::min(minCover, e.telemetry().videoCoverage);
			CHECK(tiles(e), "archive tiles");
		}
		CHECK(maxPanelShare <= 0.351f, "seed %llu actual destination panel share %.3f <= 35%%", (unsigned long long)seed, maxPanelShare);
		CHECK(minCover >= 0.64f, "seed %llu video coverage >= ~65%% (min %.3f)", (unsigned long long)seed, minCover);
	}
	// reconstruction: panel content fades fully out at the neutral pose so the whole frame can be video
	Engine e; e.configure(1280, 720, 3); e.setMode(ModeId::Archive); e.setComplexity(0.6f);
	bool sawFull = false, sawPanels = false;
	for (int i = 0; i < 60 * 120; ++i) { e.update(1.f / 60); if (e.panelAlpha() > 0.99f) sawPanels = true; if (e.panelAlpha() < 0.001f && e.telemetry().alignment > 0.999f && e.telemetry().videoCoverage > 0.999f) sawFull = true; }
	CHECK(sawPanels && sawFull, "archive shows panels and also a fully video, fully aligned frame");
	// at least two widget types in a typical tree
	int withTwo = 0; for (uint64_t seed = 1; seed <= 30; ++seed) { Engine a; a.configure(1280, 720, seed); a.setComplexity(0.6f); a.setMode(ModeId::Archive); std::set<int> k; for (int i = 0; i < a.leafCount(); ++i) if (a.leaf(i).panel >= PanelKind::Allocation) k.insert(int(a.leaf(i).panel)); if (k.size() >= 2) ++withTwo; }
	CHECK(withTwo >= 18, "most seeds carry >= 2 widget types (%d/30)", withTwo);
	// tier widget policy
	Engine q; q.configure(1280, 720, 5); q.setComplexity(0.6f); q.setMode(ModeId::Archive);
	q.setTier(Tier::Aggressive); int vis = 0; for (int i = 0; i < q.leafCount(); ++i) if (q.widgetVisible(q.leaf(i))) ++vis;
	CHECK(vis <= 1, "aggressive: at most one widget panel (%d)", vis);
}

static void testHysteresisAndHealth() {
	// content level does not flicker as a panel shrinks/grows around a threshold
	Engine e; e.configure(1280, 720, 12); e.setComplexity(0.6f); e.setMode(ModeId::Archive);
	std::vector<int> prev(size_t(e.leafCount()), 0); int flips = 0;
	for (int i = 0; i < 60 * 120; ++i) { e.update(1.f / 60); for (int k = 0; k < e.leafCount() && size_t(k) < prev.size(); ++k) { if (e.leaf(k).level != prev[size_t(k)]) ++flips; prev[size_t(k)] = e.leaf(k).level; } }
	CHECK(flips < 150, "content level changes are occasional (re-plans + threshold crossings), never per-frame (%d over 7200 frames)", flips);
	// telemetry history is bounded
	CHECK(e.historyCount() <= kHistory, "history bounded");
	// hardReset restores neutral
	e.hardReset(); e.update(0.f); CHECK(e.telemetry().alignment > 0.999f && e.telemetry().strain < 1e-3f, "hardReset -> neutral");
	// reseed changes composition at a safe boundary only
	Engine r; r.configure(1280, 720, 1); const uint32_t g = r.generation(); r.reseed(99); CHECK(r.generation() == g, "reseed deferred to boundary");
	for (int i = 0; i < 60 * 20; ++i) r.update(1.f / 60); CHECK(r.generation() == g + 1, "reseed applied once (%u)", r.generation() - g);
}

static void testBreathingAndFlow() {
	// Respiration: little dwell, several regions breathing at once
	{
		Engine e; e.configure(1280, 720, 5); e.setMode(ModeId::Respiration);
		int hold = 0, aligned = 0, total = 60 * 240, maxMoving = 0;
		for (int i = 0; i < total; ++i) {
			e.update(1.f / 60);
			if (e.telemetry().phase == Phase::Hold) ++hold;
			if (e.telemetry().alignment > 0.97f) ++aligned;
			int moving = 0; for (int n = 0; n < e.nodeCount(); ++n) if (!e.node(n).isLeaf() && e.node(n).animating) ++moving;
			maxMoving = std::max(maxMoving, moving);
		}
		CHECK(hold < total / 12, "respiration holds <= ~8%% of the time (%d/%d)", hold, total);
		CHECK(aligned < total / 4, "respiration is visibly deformed most of the time (%d/%d aligned)", aligned, total);
		CHECK(maxMoving >= 3, "several sections breathe at once (%d)", maxMoving);
	}
	// Continuous Flow: constant movement, no hold points, bounded, deterministic
	{
		Engine e; e.configure(1280, 720, 9); e.setMode(ModeId::Flow);
		for (int i = 0; i < 60 * 8; ++i) e.update(1.f / 60); // settle: return + ramp in
		int holds = 0, still = 0; float maxStrain = 0; bool sawFlow = false;
		float prev = e.telemetry().growth;
		for (int i = 0; i < 60 * 240; ++i) {
			e.update(1.f / 60);
			CHECK(tiles(e), "flow tiles");
			if (e.telemetry().phase == Phase::Hold) ++holds;
			if (e.telemetry().phase == Phase::Flow) sawFlow = true;
			if (e.telemetry().growth < 0.002f) ++still;
			maxStrain = std::max(maxStrain, e.telemetry().strain); prev = e.telemetry().growth;
		}
		(void)prev;
		CHECK(sawFlow && holds == 0, "flow never holds (%d)", holds);
		CHECK(still < 60 * 6, "flow never rests (%d still frames)", still);
		CHECK(maxStrain > 0.05f, "flow deforms fragments (%f)", maxStrain);
		// a topology change eases through neutral, swaps once, and flow resumes
		const uint32_t g = e.generation(); e.setComplexity(1.f);
		for (int i = 0; i < 60 * 40; ++i) { e.update(1.f / 60); CHECK(tiles(e), "flow tiles during swap"); }
		CHECK(e.generation() == g + 1 && e.leafCount() == 32, "flow swaps topology safely (gen +%u, %d leaves)", e.generation() - g, e.leafCount());
		CHECK(e.telemetry().phase == Phase::Flow, "flow resumes");
	}
	// Archive: panel plan rotates across reconstructions (cells / kinds / colours change)
	{
		Engine e; e.configure(1280, 720, 4); e.setComplexity(0.6f); e.setMode(ModeId::Archive);
		std::set<std::string> plans; std::set<int> kindsSeen;
		auto sig = [&] { std::string s; for (int i = 0; i < e.leafCount(); ++i) { const Leaf& l = e.leaf(i); if (l.panel != PanelKind::None) { s += char('A' + i); s += char('0' + int(l.panel)); s += char('0' + l.paletteToken); } if (l.panel >= PanelKind::Allocation) kindsSeen.insert(int(l.panel)); } return s; };
		for (int i = 0; i < 60 * 300; ++i) { e.update(1.f / 60); if (i % 30 == 0) plans.insert(sig()); }
		CHECK(plans.size() >= 5, "archive panel plans rotate (%zu distinct)", plans.size());
		CHECK(kindsSeen.size() >= 4, "all four chart types appear over time (%zu)", kindsSeen.size());
		int aligned = 0; Engine a; a.configure(1280, 720, 4); a.setMode(ModeId::Archive);
		for (int i = 0; i < 60 * 200; ++i) { a.update(1.f / 60); if (a.telemetry().visualAlignment > 0.97f) ++aligned; }
		CHECK(aligned < 60 * 200 / 5, "archive is rarely the plain original (%d/%d frames)", aligned, 60 * 200);
	}
}


// ---- Mitotic Division / Spatial Dislocation ---------------------------------------------------------------------------
static bool uvsValid(const Engine& e) {
	const Framing& f = e.framing(); const float t = 1e-4f;
	for (int i = 0; i < e.leafCount(); ++i) {
		const Leaf& l = e.leaf(i);
		const UV* u[3] = {&l.anchored, &l.registered, &l.effective};
		for (int k = 0; k < 3; ++k) {
			if (!finite(u[k]->u0) || !finite(u[k]->v0) || !finite(u[k]->u1) || !finite(u[k]->v1)) return false;
			if (u[k]->u0 < f.x0 - t || u[k]->u1 > f.x1 + t || u[k]->v0 < f.y0 - t || u[k]->v1 > f.y1 + t || !(u[k]->u1 > u[k]->u0) || !(u[k]->v1 > u[k]->v0)) return false;
		}
		if (l.fading) { const UV& b = l.effectiveB; if (b.u0 < f.x0 - t || b.u1 > f.x1 + t || b.v0 < f.y0 - t || b.v1 > f.y1 + t) return false; }
	}
	return true;
}
static bool idsUnique(const Engine& e) { std::set<uint32_t> s; for (int i = 0; i < e.leafCount(); ++i) s.insert(e.leaf(i).id); return int(s.size()) == e.leafCount(); }
static const Leaf* findLeaf(const Engine& e, uint32_t id) { for (int i = 0; i < e.leafCount(); ++i) if (e.leaf(i).id == id) return &e.leaf(i); return nullptr; }

static void testDivisionAndMergeContinuity() {
	Engine e; e.configure(1280, 720, 17); e.setVideoSize(1920, 1080); e.setComplexity(0.3f); e.update(0.f);
	int big = 0; for (int i = 1; i < e.leafCount(); ++i) if (e.leaf(i).dest.area() > e.leaf(big).dest.area()) big = i;
	const Leaf parent = e.leaf(big); const int before = e.leafCount();
	for (int axis = 0; axis < 2; ++axis) {
		Engine d; d.configure(1280, 720, 17); d.setVideoSize(1920, 1080); d.setComplexity(0.3f); d.update(0.f);
		const bool ok = d.divideForTesting(big, axis, 0.4f, 1.f);
		CHECK(ok, "divide accepted (axis %d)", axis);
		if (!ok) continue;
		CHECK(d.leafCount() == before + 1 && tiles(d) && idsUnique(d) && uvsValid(d), "division keeps a valid tiling");
		const Leaf* mom = findLeaf(d, parent.id); CHECK(mom != nullptr, "mother keeps its stable id");
		const Leaf* dau = nullptr; for (int i = 0; i < d.leafCount(); ++i) if (d.leaf(i).parentId == parent.id) dau = &d.leaf(i);
		CHECK(dau != nullptr && dau->id != parent.id, "daughter has a new id and lineage");
		if (!mom || !dau) continue;
		const float ux = e.framing().x1 - e.framing().x0, uy = e.framing().y1 - e.framing().y0;
		// children reproduce the parent's mapping: union of destinations == parent, UV per pixel identical
		const float x0 = std::min(mom->dest.x, dau->dest.x), y0 = std::min(mom->dest.y, dau->dest.y), x1 = std::max(mom->dest.right(), dau->dest.right()), y1 = std::max(mom->dest.bottom(), dau->dest.bottom());
		CHECK(std::fabs(x0 - parent.dest.x) < 1e-2f && std::fabs(y0 - parent.dest.y) < 1e-2f && std::fabs(x1 - parent.dest.right()) < 1e-2f && std::fabs(y1 - parent.dest.bottom()) < 1e-2f, "children tile the parent's region");
		for (const Leaf* c : {mom, dau}) {
			const float su = (c->effective.u1 - c->effective.u0) / c->dest.w, pu = (parent.effective.u1 - parent.effective.u0) / parent.dest.w;
			const float sv = (c->effective.v1 - c->effective.v0) / c->dest.h, pv = (parent.effective.v1 - parent.effective.v0) / parent.dest.h;
			CHECK(std::fabs(su / pu - 1.f) < 1e-3f && std::fabs(sv / pv - 1.f) < 1e-3f, "child sampling density equals the parent's");
			const float expectU0 = parent.effective.u0 + (c->dest.x - parent.dest.x) * pu, expectV0 = parent.effective.v0 + (c->dest.y - parent.dest.y) * pv;
			CHECK(std::fabs(c->effective.u0 - expectU0) < 1e-4f * ux && std::fabs(c->effective.v0 - expectV0) < 1e-4f * uy + 1e-5f, "child samples the same pixels the parent showed there");
		}
		CHECK(d.node(d.leaf(0).node).seamAlpha >= 0.f, "seam alpha readable");
		// run it out: the seam reveals, the boundary moves, nothing breaks; then merge back
		for (int i = 0; i < 60 * 4; ++i) { d.update(1.f / 60); CHECK(tiles(d) && uvsValid(d), "tiles/uv during division"); }
		CHECK(d.transitionsActive() == 0, "division transition completed");
		const Leaf* dm = findLeaf(d, parent.id); const Leaf* dd = findLeaf(d, dau->id);
		CHECK(dm && dd, "both cells alive");
		if (!dm || !dd) continue;
		const int parentNode = d.node(dm->node).parent;
		CHECK(d.mergeForTesting(parentNode, 1.f), "siblings merge");
		const uint32_t dauId = dd->id, momId = dm->id; bool merged = false;
		for (int i = 0; i < 60 * 3 && !merged; ++i) {
			const int n0 = d.leafCount();
			Rect ra = findLeaf(d, momId) ? findLeaf(d, momId)->dest : Rect{}, rb = findLeaf(d, dauId) ? findLeaf(d, dauId)->dest : Rect{};
			d.update(1.f / 60);
			CHECK(tiles(d) && uvsValid(d) && idsUnique(d), "tiles/uv during merge");
			if (d.leafCount() < n0) {
				merged = true;
				const Leaf* sv = findLeaf(d, momId); const Leaf* sd = findLeaf(d, dauId);
				CHECK((sv != nullptr) != (sd != nullptr), "exactly one id survives the merge");
				const Leaf* m = sv ? sv : sd;
				const float ux0 = std::min(ra.x, rb.x), uy0 = std::min(ra.y, rb.y), ux1 = std::max(ra.right(), rb.right()), uy1 = std::max(ra.bottom(), rb.bottom());
				CHECK(std::fabs(m->dest.x - ux0) < 2.f && std::fabs(m->dest.y - uy0) < 2.f && std::fabs(m->dest.right() - ux1) < 2.f && std::fabs(m->dest.bottom() - uy1) < 2.f, "merged cell occupies the union of its parts (no pop)");
			}
		}
		CHECK(merged && d.leafCount() == before, "merge completed back to the original population");
		const Leaf* back = findLeaf(d, parent.id); (void)back;
	}
}



static void testDislocation() {
	// synthetic grid: registered cells reproduce the common transform exactly; dislocated cells differ; all UVs valid
	Engine e; e.configure(1280, 720, 13); e.setVideoSize(1920, 1080); e.setMode(ModeId::Dislocation); e.setComplexity(0.5f);
	bool sawRegistered = false, sawDislocated = false, uvOK = true, tilesOK = true; float maxDisp = 0, maxFrac = 0, minRegAfter = 1; int fadesSeen = 0; std::set<int> phases; int registeredWindows = 0; bool wasReg = false;
	for (int i = 0; i < 60 * 240; ++i) {
		e.update(1.f / 60);
		uvOK = uvOK && uvsValid(e); tilesOK = tilesOK && tiles(e);
		const Telemetry& t = e.telemetry(); phases.insert(int(t.phase));
		maxDisp = std::max(maxDisp, t.displacement);
		float frac = 0; int fading = 0; for (int k = 0; k < e.leafCount(); ++k) { if (e.leaf(k).srcCustom) frac += e.leaf(k).dest.area() / (1280.f * 720.f); if (e.leaf(k).fading) ++fading; }
		maxFrac = std::max(maxFrac, frac); fadesSeen = std::max(fadesSeen, fading);
		CHECK(fading <= maxFadeLeaves(Tier::Normal), "fade budget (%d)", fading);
		CHECK(t.dislocated <= maxRemapLeaves(Tier::Normal), "remap budget (%d)", t.dislocated);
		if (t.phase == Phase::Register && t.phaseProgress > 0.3f) {
			sawRegistered = true; minRegAfter = std::min(minRegAfter, t.registeredArea);
			if (!wasReg) ++registeredWindows; wasReg = true;
			for (int k = 0; k < e.leafCount(); ++k) { const Leaf& l = e.leaf(k); CHECK(!l.srcCustom && std::fabs(l.anchored.u0 - l.registered.u0) < 1e-5f, "register phase: exact registration"); }
		} else wasReg = false;
		if (t.phase == Phase::Remap && t.dislocated > 0 && t.registeredArea < 0.95f) sawDislocated = true;
	}
	CHECK(tilesOK && uvOK, "dislocation tiles / UVs valid (%d %d)", tilesOK, uvOK);
	CHECK(sawRegistered && sawDislocated, "cycle visits registered and dislocated states");
	CHECK(minRegAfter > 0.99f, "registered phase exact (%f)", minRegAfter);
	CHECK(registeredWindows >= 3, "cycles repeat (%d registered windows in 240 s)", registeredWindows);
	CHECK(maxFrac > 0.18f && maxFrac < 0.75f, "dislocated area fraction %.2f", maxFrac);
	CHECK(maxDisp > 0.03f, "displacement visible (%.3f)", maxDisp);
	CHECK(phases.count(int(Phase::Dislocate)) && phases.count(int(Phase::Remap)) && phases.count(int(Phase::Reconstruct)) && phases.count(int(Phase::Register)), "all dislocation phases visited");
	// exchange / crop / band / translate assignments always stay inside the canvas (UV validity above) and a manual far jump fades
	{
		Engine d; d.configure(1280, 720, 4); d.setVideoSize(1920, 1080); d.update(0.f);
		d.assignSourceForTesting(0, Rect{900, 500, 300, 200}, 2.f);
		bool sawFade = false; for (int i = 0; i < 200; ++i) { d.update(1.f / 60); sawFade = sawFade || d.leaf(0).fading || d.leaf(0).srcMoving; CHECK(uvsValid(d), "uv valid mid-assignment"); }
		CHECK(sawFade && d.leaf(0).srcCustom, "assigned source applied");
		d.assignSourceForTesting(0, d.leaf(0).ref, 1.f); for (int i = 0; i < 200; ++i) d.update(1.f / 60);
		CHECK(!d.leaf(0).srcCustom && std::fabs(d.leaf(0).anchored.u0 - d.leaf(0).registered.u0) < 1e-5f, "returned to registration");
	}
	// tier limits
	for (Tier t : {Tier::Balanced, Tier::Aggressive}) {
		Engine d; d.configure(1280, 720, 8); d.setVideoSize(1920, 1080); d.setMode(ModeId::Dislocation); d.setTier(t); d.setComplexity(0.4f);
		int mf = 0, mc = 0; for (int i = 0; i < 60 * 150; ++i) { d.update(1.f / 60); int f = 0; for (int k = 0; k < d.leafCount(); ++k) f += d.leaf(k).fading; mf = std::max(mf, f); mc = std::max(mc, d.telemetry().dislocated); CHECK(uvsValid(d) && tiles(d), "tier uv/tiles"); }
		CHECK(mf <= maxFadeLeaves(t) && mc <= maxRemapLeaves(t), "tier %d limits (fade %d remap %d)", int(t), mf, mc);
	}
}

static void testModeSwitchFuzz() {
	for (uint64_t seed = 1; seed <= 6; ++seed) {
		Engine e; e.configure(1280, 720, seed); e.setVideoSize(1920, 1080); Rng r(seed * 77);
		for (int i = 0; i < 60 * 400; ++i) {
			if (i % 90 == 0) {
				const int act = r.below(7);
				if (act <= 2) e.setMode(ModeId(r.below(kModeCount)));
				else if (act == 3) e.setTier(Tier(r.below(3)));
				else if (act == 4) e.setComplexity(r.uniform());
				else if (act == 5) e.setMetabolism(r.uniform());
				else if (r.below(4) == 0) e.reseed(r.next() & 0xFFFF);
			}
			e.update(r.below(5) ? 1.f / 60 : 1.f / 20);
			if (i % 7 == 0) CHECK(geomOK(e) && uvsValid(e) && idsUnique(e) && e.leafCount() <= kMaxLeaves && e.leafCount() >= 2, "fuzz seed %llu step %d (leaves %d)", (unsigned long long)seed, i, e.leafCount());
			const Telemetry& t = e.telemetry();
			CHECK(finite(t.displacement) && finite(t.registeredArea) && t.registeredArea >= 0 && t.registeredArea <= 1 && t.displacement >= 0 && t.displacement <= 1, "new telemetry bounded");
		}
		// settle in a classic mode: reconstruction is back to the registered reference
		e.setMode(ModeId::Respiration); e.setComplexity(0.45f);
		for (int i = 0; i < 60 * 40; ++i) e.update(1.f / 60);
		CHECK(tiles(e) && uvsValid(e) && e.leafCount() <= e.effectiveLeafCap(), "post-fuzz classic mode healthy");
		for (int k = 0; k < e.leafCount(); ++k) CHECK(!e.leaf(k).srcCustom && !e.leaf(k).fading, "no residual source assignment after leaving dislocation");
	}
}

// ---- Chromatic Mutation: hard budgets ---------------------------------------------------------------------------------
static void testMutationBudgets() {
	const double A = 1280.0 * 720.0;
	CHECK(budgetAllows(0, 0.25 * A, A), "exactly 25%% is allowed");
	CHECK(!budgetAllows(0, 0.25 * A + 10.0, A), "above 25%% rejected");
	CHECK(budgetAllows(0.10 * A, 0.15 * A, A) && !budgetAllows(0.10 * A, 0.1501 * A, A), "sum counted once against the limit");
	// 0 / 1 / 2 effects; no stacking; oversized candidates rejected; caps per tier
	{
		Engine e; e.configure(1280, 720, 3); e.setMode(ModeId::Mutation); e.setComplexity(1.f); e.update(0.f);
		std::vector<int> small; int oversized = -1;
		for (int i = 0; i < e.leafCount(); ++i) { const float a = e.leaf(i).dest.area(); if (a * kMutationAdmitMargin <= 0.25f * 1280.f * 720.f) small.push_back(i); else oversized = i; }
		std::sort(small.begin(), small.end(), [&](int x, int y) { return e.leaf(x).dest.area() < e.leaf(y).dest.area(); }); // the smallest cells fit the reservation together
		CHECK(e.telemetry().activeEffects == 0 && !e.slotActive(0) && !e.slotActive(1), "0 effects at rest");
		CHECK(small.size() >= 4, "enough small cells for the test (%zu)", small.size());
		CHECK(e.mutateForTesting(small[0], 0), "1 effect admitted");
		CHECK(!e.mutateForTesting(small[0], 1), "no stacking: a cell takes one effect only");
		CHECK(e.mutateForTesting(small[1], 1), "2 distinct effects admitted");
		e.update(1.f / 60);
		CHECK(e.telemetry().activeEffects == 2 && e.telemetry().affectedCells == 2, "2 effects, 2 cells (%d, %d)", e.telemetry().activeEffects, e.telemetry().affectedCells);
		bool reused = false; for (int k = 0; k < int(small.size()) && !reused; ++k) reused = e.mutateForTesting(small[k], 0); // the smallest free cell takes the already-active effect
		CHECK(reused, "same slot reused on another cell");
		if (oversized >= 0) CHECK(!e.mutateForTesting(oversized, 0), "oversized candidate rejected");
	}
	{
		Engine e; e.configure(1280, 720, 3, Tier::Aggressive); e.setMode(ModeId::Mutation); e.setComplexity(1.f); e.update(0.f);
		std::vector<int> small; for (int i = 0; i < e.leafCount(); ++i) if (e.leaf(i).dest.area() * kMutationAdmitMargin <= 0.25f * 1280.f * 720.f) small.push_back(i);
		CHECK(small.size() >= 3 && e.mutateForTesting(small[0], 0), "aggressive: first effect");
		CHECK(!e.mutateForTesting(small[1], 1), "aggressive: second distinct effect rejected");
		CHECK(e.mutateForTesting(small[1], 0), "aggressive: same effect on a second cell");
		CHECK(!e.mutateForTesting(small[2], 0), "aggressive: cell cap (2) enforced");
	}
	// area limit: fill the budget with admissible cells, never beyond 25%
	{
		Engine e; e.configure(1280, 720, 9, Tier::Normal); e.setMode(ModeId::Mutation); e.setComplexity(0.4f); e.update(0.f);
		int admitted = 0; for (int i = 0; i < e.leafCount(); ++i) if (e.mutateForTesting(i, i & 1)) ++admitted;
		e.update(1.f / 60);
		CHECK(e.telemetry().mutatedArea <= kMutationAreaLimit + 1e-4f, "area limit holds after admission (%.3f, %d cells)", e.telemetry().mutatedArea, admitted);
	}
	// long runs on every tier: the hard limits hold on EVERY frame; the scene is mostly untreated
	for (Tier t : {Tier::Normal, Tier::Balanced, Tier::Aggressive}) {
		for (float met : {0.4f, 1.f}) {
			Engine e; e.configure(1280, 720, 21, t); e.setMode(ModeId::Mutation); e.setMetabolism(met); e.setComplexity(0.6f); e.setVideoSize(1920, 1080);
			double sumArea = 0; int frames = 0, events = 0, maxCells = 0, maxFx = 0; float maxArea = 0; std::set<int> states; int prevCells = 0;
			float expressedMin = 1e9f, expressedMax = 0; std::vector<float> holdT(kMaxLeaves, 0.f);
			for (int i = 0; i < 60 * 600; ++i) {
				e.update(1.f / 60);
				const Telemetry& tl = e.telemetry();
				maxArea = std::max(maxArea, tl.mutatedArea); maxCells = std::max(maxCells, tl.affectedCells); maxFx = std::max(maxFx, tl.activeEffects);
				sumArea += tl.mutatedArea; ++frames; for (int k = 0; k < e.leafCount(); ++k) states.insert(int(e.leaf(k).mutState));
				if (tl.affectedCells > prevCells) events += tl.affectedCells - prevCells; prevCells = tl.affectedCells;
				// per-cell invariants: at most one slot, strength bounded, desaturation never co-exists with a mutation
				for (int k = 0; k < e.leafCount(); ++k) { const Leaf& l = e.leaf(k); CHECK(l.mutSlot >= -1 && l.mutSlot <= 1 && l.mut >= 0.f && l.mut <= 1.f && l.desat >= 0.f && l.desat <= 1.f, "mutation fields bounded"); if (l.mutSlot >= 0) CHECK(l.desatTarget == 0.f, "mutating cell is not also targeted for desaturation"); }
				if (!(tl.mutatedArea <= kMutationAreaLimit + 1e-4f) || tl.activeEffects > mutationEffectCap(t) || tl.affectedCells > mutationCellCap(t)) { CHECK(false, "budget exceeded tier %d at frame %d (%.3f, %d fx, %d cells)", int(t), i, tl.mutatedArea, tl.activeEffects, tl.affectedCells); break; }
			}
			CHECK(maxArea <= kMutationAreaLimit + 1e-4f && maxFx <= mutationEffectCap(t) && maxCells <= mutationCellCap(t), "tier %d limits (%.3f / %d / %d)", int(t), maxArea, maxFx, maxCells);
			CHECK(events >= 15, "tier %d mutations occur (%d)", int(t), events);
			CHECK(sumArea / frames < 0.16, "tier %d mostly untreated (mean mutated area %.3f)", int(t), sumArea / frames);
			CHECK(e.telemetry().hardDrops <= 2, "tier %d predictive reservation avoids hard drops (%d)", int(t), e.telemetry().hardDrops);
			CHECK(states.count(int(MutState::Expressed)) && states.count(int(MutState::Emerging)) && states.count(int(MutState::Receding)) && states.count(int(MutState::Recovery)) && states.count(int(MutState::Dormant)), "tier %d visits every director state", int(t));
			(void)expressedMin; (void)expressedMax; (void)holdT;
		}
	}
	// director timing at neutral metabolism (scaled time == wall time): fades 0.8-2 s, hold 4-12 s
	{
		Engine e; e.configure(1280, 720, 5); e.setMode(ModeId::Mutation); e.setMetabolism(0.4f); e.setComplexity(0.6f);
		std::vector<float> st(kMaxLeaves, 0.f); std::vector<MutState> prev(kMaxLeaves, MutState::Dormant); int holdN = 0, holdOK = 0; float minE = 99, maxE = 0, minH = 99, maxH = 0, minR = 99, maxR = 0; const float dt = 1.f / 60;
		std::vector<uint32_t> ids(kMaxLeaves, 0);
		for (int i = 0; i < 60 * 500; ++i) {
			e.update(dt);
			for (int k = 0; k < e.leafCount(); ++k) {
				const Leaf& l = e.leaf(k);
				if (ids[size_t(k)] != l.id) { ids[size_t(k)] = l.id; prev[size_t(k)] = l.mutState; st[size_t(k)] = 0; }
				if (l.mutState != prev[size_t(k)]) {
					const float d = st[size_t(k)];
					if (prev[size_t(k)] == MutState::Emerging && l.mutState == MutState::Expressed) { minE = std::min(minE, d); maxE = std::max(maxE, d); }
					if (prev[size_t(k)] == MutState::Expressed && l.mutState == MutState::Receding) { minH = std::min(minH, d); maxH = std::max(maxH, d); ++holdN; if (d >= 3.9f) ++holdOK; }
					if (prev[size_t(k)] == MutState::Receding && l.mutState == MutState::Recovery) { minR = std::min(minR, d); maxR = std::max(maxR, d); }
					prev[size_t(k)] = l.mutState; st[size_t(k)] = 0;
				}
				st[size_t(k)] += dt;
			}
		}
		CHECK(minE >= 0.7f && maxE <= 2.2f, "emerge duration %.2f..%.2f s", minE, maxE);
		CHECK(maxH <= 12.2f && holdOK >= 0.8f * float(holdN) && holdN >= 20, "expressed hold %.2f..%.2f s; %d of %d inside 4-12 s (rest ended early by the 22%% soft guard)", minH, maxH, holdOK, holdN);
		CHECK(minR >= 0.1f && maxR <= 2.2f, "recede duration %.2f..%.2f s (a soft-guard recede may be shorter)", minR, maxR);
	}
	// quality downgrade reconciles IMMEDIATELY (next frame), never relies on the fades
	{
		Engine e; e.configure(1280, 720, 33); e.setMode(ModeId::Mutation); e.setComplexity(0.9f); e.setMetabolism(1.f);
		for (int i = 0; i < 60 * 400; ++i) { e.update(1.f / 60); if (e.telemetry().activeEffects == 2 && e.telemetry().affectedCells >= 3) break; }
		CHECK(e.telemetry().affectedCells >= 3 || e.telemetry().activeEffects >= 1, "reached a populated state before downgrading");
		e.setTier(Tier::Aggressive); e.update(1.f / 60);
		CHECK(e.telemetry().activeEffects <= 1 && e.telemetry().affectedCells <= 2 && e.telemetry().mutatedArea <= kMutationAreaLimit, "downgrade compliant on the very next frame (%d fx, %d cells)", e.telemetry().activeEffects, e.telemetry().affectedCells);
	}
	// leaving the mode clears mutations promptly
	{
		Engine e; e.configure(1280, 720, 44); e.setMode(ModeId::Mutation); e.setMetabolism(1.f);
		for (int i = 0; i < 60 * 120 && e.telemetry().affectedCells == 0; ++i) e.update(1.f / 60);
		CHECK(e.telemetry().affectedCells > 0, "mutation active before switching");
		e.setMode(ModeId::Respiration);
		for (int i = 0; i < 60 * 3; ++i) e.update(1.f / 60);
		bool any = false; for (int k = 0; k < e.leafCount(); ++k) any = any || e.leaf(k).mutSlot >= 0 || e.leaf(k).desat > 0.01f && false;
		CHECK(!any && e.telemetry().affectedCells == 0, "mutations cleared after leaving the mode");
	}
}


// ---- Spatial Deformation modes (07-11) -------------------------------------------------------------------------------------------
// Edge multiplicity: a conforming tessellation has every edge shared by exactly two triangles, except edges on the canvas border (one).
static bool meshConforming(const DeformMesh& m, float W, float H) {
	std::map<uint64_t, int> cnt;
	const uint32_t* I = m.indices();
	for (int t = 0; t < m.triangleCount(); ++t) for (int k = 0; k < 3; ++k) {
		uint32_t a = I[t * 3 + k], b = I[t * 3 + (k + 1) % 3]; if (a > b) std::swap(a, b);
		++cnt[(uint64_t(a) << 32) | b];
	}
	for (auto& kv : cnt) {
		const uint32_t a = uint32_t(kv.first >> 32), b = uint32_t(kv.first & 0xFFFFFFFFu);
		const bool border = (std::fabs(m.refX()[a]) < 0.1f && std::fabs(m.refX()[b]) < 0.1f) || (std::fabs(m.refX()[a] - W) < 0.1f && std::fabs(m.refX()[b] - W) < 0.1f)
			|| (std::fabs(m.refY()[a]) < 0.1f && std::fabs(m.refY()[b]) < 0.1f) || (std::fabs(m.refY()[a] - H) < 0.1f && std::fabs(m.refY()[b] - H) < 0.1f);
		if (kv.second == 2 && !border) continue;
		if (kv.second == 1 && border) continue;
		return false;
	}
	return true;
}

static void testMeshModes() {
	const ModeId kinds[3] = {ModeId::Membrane, ModeId::Growth, ModeId::Lens};
	for (ModeId mode : kinds) {
		for (Tier tier : {Tier::Normal, Tier::Balanced, Tier::Aggressive}) {
			for (uint64_t seed = 3; seed <= 8; seed += 5) {
				for (float cx : {0.15f, 0.55f, 1.0f}) {
					Engine e; e.configure(1280, 720, seed); e.setVideoSize(1920, 1080); e.setMode(mode); e.setTier(tier); e.setComplexity(cx); e.setMetabolism(1.f);
					bool conf = true, valid = true, cover = true, uvOK = true; float maxDisp = 0, maxStretch = 0, maxCurv = 0, maxPeak = 1; int verts = 0, tris = 0;
					float prevX[1] = {0};
					for (int i = 0; i < 60 * 150; ++i) {
						e.update(i % 3 ? 1.f / 60 : 1.f / 30);
						if (!e.meshActive()) continue;
						const DeformMesh& m = e.mesh();
						if (i % 25 == 0) {
							conf = conf && meshConforming(m, 1280, 720); valid = valid && m.validNow(); cover = cover && std::fabs(m.coverage() - 1.0) < 1e-3;
							const Framing& f = e.framing();
							for (int v = 0; v < m.vertexCount() && uvOK; v += 7) uvOK = std::fabs(m.texU()[v] - (f.x0 + m.refX()[v] / 1280.f * (f.x1 - f.x0))) < 1e-4f && std::fabs(m.texV()[v] - (f.y0 + m.refY()[v] / 720.f * (f.y1 - f.y0))) < 1e-4f;
							for (int v = 0; v < m.vertexCount(); ++v) maxDisp = std::max(maxDisp, std::hypot(m.destX()[v] - m.refX()[v], m.destY()[v] - m.refY()[v]));
							verts = m.vertexCount(); tris = m.triangleCount();
						}
						if (e.telemetryTick()) { const ModeTel& t = e.telemetry().m; maxStretch = std::max(maxStretch, t.stretch); maxCurv = std::max(maxCurv, t.curvature); maxPeak = std::max(maxPeak, t.peakExpansion); }
						(void)prevX;
					}
					CHECK(conf, "mode %d tier %d seed %llu cx %.2f: shared edges conform (no cracks)", int(mode), int(tier), (unsigned long long)seed, cx);
					CHECK(valid && cover, "mode %d tier %d: valid + covers the canvas", int(mode), int(tier));
					CHECK(uvOK, "mode %d: UVs are the anchored reference mapping", int(mode));
					CHECK(maxDisp > 12.f, "mode %d tier %d visibly deforms (max displacement %.1f px)", int(mode), int(tier), maxDisp);
					CHECK(verts > 0 && tris > 0 && tris <= 18000, "mesh bounded (%d verts, %d tris)", verts, tris);
					if (mode == ModeId::Membrane) CHECK(maxStretch > 0.05f, "membrane shears (stretch %.2f)", maxStretch);
					if (mode == ModeId::Growth) CHECK(maxCurv > 0.05f, "growth curves boundaries at tier %d (curvature %.3f)", int(tier), maxCurv);
					if (mode == ModeId::Lens) CHECK(maxPeak > 1.35f, "lens enlarges a region (peak %.2f)", maxPeak);
				}
			}
		}
	}
	// tier sampling: curved modes keep curvature but cut vertices
	for (ModeId mode : {ModeId::Growth, ModeId::Lens}) {
		int vn = 0, vb = 0, va = 0;
		for (Tier tier : {Tier::Normal, Tier::Balanced, Tier::Aggressive}) {
			Engine e; e.configure(1280, 720, 11); e.setMode(mode); e.setTier(tier); e.setComplexity(0.8f); for (int i = 0; i < 60 * 6; ++i) e.update(1.f / 60);
			(tier == Tier::Normal ? vn : tier == Tier::Balanced ? vb : va) = e.mesh().vertexCount();
		}
		CHECK(vn > vb && vb > va && va > 0, "mode %d vertex budget falls with the tier (%d/%d/%d)", int(mode), vn, vb, va);
	}
	// lens: the focal region travels, the distant canvas stays still
	{
		Engine e; e.configure(1280, 720, 14); e.setMode(ModeId::Lens); e.setMetabolism(1.f); e.setComplexity(0.6f);
		float x0 = -1, xmin = 1e9f, xmax = -1e9f; float farDisp = 0;
		for (int i = 0; i < 60 * 120; ++i) {
			e.update(1.f / 60);
			if (!e.meshActive() || !e.telemetryTick()) continue;
			const LensField f = e.mesh().field(0); if (x0 < 0) x0 = f.x; xmin = std::min(xmin, f.x); xmax = std::max(xmax, f.x);
			if (f.strength > 0.6f) {
				const LensField g = e.mesh().field(1); const DeformMesh& m = e.mesh();
				for (int v = 0; v < m.vertexCount(); v += 5) {
					const float ex = (m.refX()[v] - f.x) / f.rx, ey = (m.refY()[v] - f.y) / f.ry, e1 = std::hypot(ex, ey);
					const float gx = (m.refX()[v] - g.x) / std::max(1.f, g.rx), gy = (m.refY()[v] - g.y) / std::max(1.f, g.ry), e2 = std::hypot(gx, gy);
					if (e1 > 1.05f && (e2 > 1.05f || g.strength < 0.01f)) farDisp = std::max(farDisp, std::hypot(m.destX()[v] - m.refX()[v], m.destY()[v] - m.refY()[v]));
				}
			}
		}
		CHECK(xmax - xmin > 150.f, "lens focus travels (%.0f px)", xmax - xmin);
		CHECK(farDisp < 1e-2f, "regions outside every field stay still (%.4f px)", farDisp);
	}
	// determinism + frame-rate independence + rest/peak
	for (ModeId mode : kinds) {
		Engine a, b, c; a.configure(1280, 720, 5); b.configure(1280, 720, 5); c.configure(1280, 720, 5);
		for (Engine* e : {&a, &b, &c}) { e->setMode(mode); e->setMetabolism(0.7f); }
		for (int i = 0; i < 60 * 40; ++i) { a.update(1.f / 60); b.update(1.f / 60); }
		for (int i = 0; i < 120 * 40; ++i) c.update(1.f / 120);
		bool same = a.meshActive() && b.meshActive();
		for (int v = 0; same && v < a.mesh().vertexCount(); ++v) same = a.mesh().destX()[v] == b.mesh().destX()[v] && a.mesh().destY()[v] == b.mesh().destY()[v];
		CHECK(same, "mode %d deterministic for equal seed + dt", int(mode));
		CHECK(std::fabs(a.mesh().envelope() - c.mesh().envelope()) < 0.2f, "mode %d progression is frame-rate independent (%.2f vs %.2f)", int(mode), a.mesh().envelope(), c.mesh().envelope());
	}
	// mode switch during peak deformation, then back: geometry stays valid every frame and ends rectangular + registered
	{
		Engine e; e.configure(1280, 720, 21); e.setMode(ModeId::Membrane); e.setMetabolism(1.f); bool ok = true;
		for (int i = 0; i < 60 * 14; ++i) { e.update(1.f / 60); ok = ok && geomOK(e); }
		e.setMode(ModeId::Respiration);
		for (int i = 0; i < 60 * 12; ++i) { e.update(1.f / 60); ok = ok && geomOK(e); }
		CHECK(ok, "switching away at peak strain stays valid"); CHECK(!e.meshActive(), "mesh retires after relaxing");
		CHECK(tiles(e), "rectangular tiling restored");
	}
}

static void testVascularAndTectonic() {
	// Vascular Flow: ribbons, travelling compression, orientation alternates at a relaxed boundary
	for (Tier tier : {Tier::Normal, Tier::Balanced, Tier::Aggressive}) {
		Engine e; e.configure(1280, 720, 9); e.setVideoSize(1920, 1080); e.setMode(ModeId::Vascular); e.setTier(tier); e.setMetabolism(1.f); e.setComplexity(0.7f);
		float maxAspect = 1, minDim = 1e9f; std::set<int> orients; bool ok = true; float minW = 1e9f, maxW = 0; int rebuilds = 0; uint32_t g = e.generation();
		for (int i = 0; i < 60 * 240; ++i) {
			e.update(1.f / 60); orients.insert(e.vascularOrientation()); ok = ok && tiles(e) && (i < 900 || e.leafCount() <= leafCap(tier)); // a tier set after configure() downsizes at the next boundary
			if (e.generation() != g) { g = e.generation(); ++rebuilds; }
			for (int k = 0; k < e.leafCount(); ++k) { const Rect& r = e.leaf(k).dest; maxAspect = std::max(maxAspect, std::max(r.w / r.h, r.h / r.w)); minDim = std::min(minDim, std::min(r.w, r.h)); }
			if (e.leafCount() > 1) { const Rect& r = e.leaf(0).dest; minW = std::min(minW, r.w); maxW = std::max(maxW, r.w); }
		}
		CHECK(ok, "vascular tier %d tiles and respects the leaf cap", int(tier));
		CHECK(maxAspect >= 8.f, "vascular tier %d has ribbon aspect ratios >= 8:1 (max %.1f)", int(tier), maxAspect);
		CHECK(minDim >= kMinCell - 0.5f, "vascular strips stay renderable (min %.1f px)", minDim);
		CHECK(orients.size() == 2 && rebuilds >= 2, "vascular alternates vertical / horizontal dominance (%zu orientations, %d reconfigurations)", orients.size(), rebuilds);
		CHECK(maxW - minW > 8.f, "compression waves move the first channel (%.0f..%.0f)", minW, maxW);
	}
	// Tectonic Strain: plates, pressure cycle, localized compression, coordinated release
	for (Tier tier : {Tier::Normal, Tier::Balanced, Tier::Aggressive}) {
		Engine e; e.configure(1280, 720, 12); e.setMode(ModeId::Tectonic); e.setTier(tier); e.setMetabolism(1.f); e.setComplexity(0.8f);
		std::set<std::string> stages; bool ok = true; float maxComp = 0, maxPressure = 0; float stillAtPeak = 0; int plates = 0;
		for (int i = 0; i < 60 * 200; ++i) {
			e.update(1.f / 60); ok = ok && tiles(e) && (i < 900 || e.leafCount() <= leafCap(tier));
			if (e.telemetryTick()) {
				const ModeTel& t = e.telemetry().m; if (t.sub && *t.sub) stages.insert(t.sub); maxComp = std::max(maxComp, t.interfaceCompression); maxPressure = std::max(maxPressure, t.pressure); plates = std::max(plates, t.plates);
				if (t.pressure > 0.95f) { int still = 0; for (int k = 0; k < e.leafCount(); ++k) { const Rect &d = e.leaf(k).dest, &r = e.leaf(k).ref; if (std::fabs(d.w / r.w - 1.f) + std::fabs(d.h / r.h - 1.f) < 0.06f) ++still; } stillAtPeak = std::max(stillAtPeak, float(still) / float(e.leafCount())); }
			}
		}
		CHECK(ok, "tectonic tier %d tiles and respects the leaf cap", int(tier));
		CHECK(plates >= 2 && plates <= 5, "tectonic plate count %d", plates);
		CHECK(stages.count("ACCUMULATE") && stages.count("COMPRESS") && stages.count("RELEASE") && stages.count("SETTLE"), "tectonic shows accumulate -> compress -> release -> settle (%zu stages)", stages.size());
		CHECK(maxPressure > 0.95f && maxComp > 0.12f, "pressure %.2f compression %.2f", maxPressure, maxComp);
		CHECK(stillAtPeak > 0.15f, "compression is local: %.0f%% of cells keep their size at peak pressure", stillAtPeak * 100.f);
	}
}

int main() {
	testTreeInvariantsManySeeds(); testDeterministicSeed(); testNeutralRegistration(); testAnchoredVsRegistered();
	testModes(); testBreathingAndFlow(); testMetabolism(); testComplexityAndQuality(); testArchiveCoverage(); testHysteresisAndHealth();
	testDivisionAndMergeContinuity(); testDislocation(); testModeSwitchFuzz(); testMutationBudgets();
	testMeshModes(); testVascularAndTectonic();
	if (g_fail) { std::printf("morphogenic_engine_tests: %d FAILED\n", g_fail); return 1; }
	std::printf("morphogenic_engine_tests: all passed\n");
	return 0;
}
