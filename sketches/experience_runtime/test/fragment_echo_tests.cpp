// Fragment Echo engine tests (bare compiler, no OF/GL).
#include "FragmentEcho.h"
#include <cstdio>
#include <cstring>
using namespace fragecho;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static bool same(const Layout& a, const Layout& b) { return a.n == b.n && std::memcmp(a.c.data(), b.c.data(), sizeof(Cell) * size_t(a.n)) == 0; }

static void checkPartition(const Layout& L, int maxW, int maxH, bool bounded) {
	int cover[6][6] = {};
	for (int i = 0; i < L.n; ++i) {
		const Cell& c = L.c[size_t(i)];
		CHECK(c.w >= 1 && c.h >= 1 && c.x + c.w <= L.cols && c.y + c.h <= L.rows);
		if (bounded) CHECK(c.w <= maxW && c.h <= maxH);
		for (int y = c.y; y < c.y + c.h; ++y) for (int x = c.x; x < c.x + c.w; ++x) ++cover[y][x];
	}
	for (int y = 0; y < L.rows; ++y) for (int x = 0; x < L.cols; ++x) CHECK(cover[y][x] == 1); // no gaps, no overlap
}

struct Snap { float x, y, w, h, sx, sy, op; int gen; };
static std::vector<Snap> snapshot(const Engine& e, float t) {
	std::vector<RenderRegion> r; e.build(t, r);
	std::vector<Snap> s; for (auto& q : r) s.push_back({q.dst.x, q.dst.y, q.dst.w, q.dst.h, q.src.x, q.src.y, q.opacity, q.layer});
	return s;
}

int main() {
	// ---- subdivisions: partition, bounds, determinism, variety
	for (uint32_t seed = 1; seed <= 200; ++seed) for (int g : {1, 2, 3, 4, 6}) {
		Layout a = mergedGrid(g, g, 0.45f, 3, 3, seed), b = mergedGrid(g, g, 0.45f, 3, 3, seed);
		checkPartition(a, 3, 3, true); CHECK(same(a, b));
		Layout h = mergedGrid(g, g, 1.0f, 6, 6, seed); checkPartition(h, 6, 6, true);
		Layout z = mergedGrid(g, g, 0.0f, 3, 3, seed); CHECK(z.n == g * g);
		Layout bs = binarySplit(g, g, 3, seed), bs2 = binarySplit(g, g, 3, seed);
		checkPartition(bs, 6, 6, false); CHECK(same(bs, bs2));
	}
	{ bool wide = false, tall = false, big = false;
	  for (uint32_t s = 1; s < 50; ++s) { Layout L = mergedGrid(6, 6, 0.45f, 3, 3, s); for (int i = 0; i < L.n; ++i) { auto c = L.c[size_t(i)]; wide |= c.w > c.h; tall |= c.h > c.w; big |= c.w >= 2 && c.h >= 2; } }
	  CHECK(wide && tall && big); }

	// ---- lifecycle envelope
	CHECK(evaluateLifecycleEnvelope(-0.1f, .35f, .9f, .8f) == 0.f);
	CHECK(evaluateLifecycleEnvelope(0.f, 0.f, .6f, .9f) == 1.f);                 // hard: immediate
	CHECK(evaluateLifecycleEnvelope(0.175f, .35f, .9f, .8f) > 0.4f && evaluateLifecycleEnvelope(0.175f, .35f, .9f, .8f) < 0.6f);
	CHECK(evaluateLifecycleEnvelope(0.8f, .35f, .9f, .8f) == 1.f);
	CHECK(evaluateLifecycleEnvelope(2.05f, .35f, .9f, .8f) == 0.f);

	// ---- zero activity + zero inversion == the original image (partition of the frame, src == dst, opaque)
	{ Config c; c.invEnabled = false; Engine e; e.setConfig(c); std::vector<RenderRegion> r; e.build(0.f, r);
	  float area = 0.f; for (auto& q : r) { CHECK(q.layer == 0 && q.opacity == 1.f && q.inversionStrength == 0.f); CHECK(q.src.x == q.dst.x && q.src.y == q.dst.y && q.src.w == q.dst.w && q.src.h == q.dst.h); area += q.dst.w * q.dst.h; }
	  CHECK(std::fabs(area - 1.f) < 1e-4f); }
	{ Config c; c.invDensity = 0.f; Engine e; e.setConfig(c); e.update(0.f); std::vector<RenderRegion> r; e.build(0.1f, r); for (auto& q : r) CHECK(q.inversionStrength == 0.f); }
	{ Config c; c.invStrength = 0.f; Engine e; e.setConfig(c); e.update(20.f); std::vector<RenderRegion> r; e.build(20.f, r); for (auto& q : r) CHECK(q.inversionStrength == 0.f); }

	// ---- frame-rate independence + determinism, every preset and pattern
	for (int preset = 0; preset <= kFxPreset; ++preset) for (int pat = -1; pat < kWavePatterns; ++pat) {
		Config c = applyPreset(preset, 777u); if (pat >= 0) c.pattern = WavePattern(pat);
		Engine a, b, d; a.setConfig(c); a.reset(c.seed); b.setConfig(c); b.reset(c.seed); d.setConfig(c); d.reset(c.seed);
		float t = 0.f; for (int i = 0; i < 900; ++i) { t += 1.f / 30.f; a.update(t); }                       // 30 fps for 30 s
		float u = 0.f; uint32_t j = 1; while (u < 30.f - 1e-3f) { j = mix32(j); u = std::min(30.f, u + (0.002f + float(j >> 20) / 4096.f * 0.09f)); b.update(u); } // irregular 2..92 ms steps
		d.update(30.f);                                                                                       // one giant step
		const auto A = snapshot(a, 30.f), B = snapshot(b, 30.f), D = snapshot(d, 30.f);
		CHECK(A.size() == B.size() && A.size() == D.size());
		for (size_t i = 0; i < A.size() && i < B.size() && i < D.size(); ++i) CHECK(std::memcmp(&A[i], &B[i], sizeof(Snap)) == 0 && std::memcmp(&A[i], &D[i], sizeof(Snap)) == 0);
	}

	// ---- bounds over a long run: pool caps, regions cap, children never outlive parents, child source inside parent source
	for (int preset = 0; preset <= kFxPreset; ++preset) {
		Config c = applyPreset(preset, 31u + uint32_t(preset)); c.maxPrimary = 12; c.maxSecondary = 8; c.secondaryProbability = 1.f; c.overlap = true; c.fragmentsPerWave = 12;
		Engine e; e.setConfig(c); e.reset(c.seed);
		int maxP = 0, maxS = 0, maxR = 0; std::vector<RenderRegion> r;
		for (float t = 0.f; t < 60.f; t += 0.05f) {
			e.update(t); e.build(t, r);
			maxP = std::max(maxP, e.countGen(1)); maxS = std::max(maxS, e.countGen(2)); maxR = std::max<int>(maxR, int(r.size()));
			for (int s = 0; s < kPoolSize; ++s) {
				const Fragment& f = e.fragment(s); if (!f.active) continue;
				CHECK(f.src.x >= -1e-5f && f.src.y >= -1e-5f && f.src.x + f.src.w <= 1.0001f && f.src.y + f.src.h <= 1.0001f);
				CHECK(f.dst.x >= -1e-5f && f.dst.y >= -1e-5f && f.dst.x + f.dst.w <= 1.0001f && f.dst.y + f.dst.h <= 1.0001f);
				if (f.generation == 2) {
					const Fragment& p = e.fragment(f.parentSlot);
					CHECK(p.active && p.id == f.parentId);                                   // parent still alive
					CHECK(f.birth + f.life <= p.birth + p.life + 1e-4f);                     // never outlives the parent
					CHECK(f.src.x >= p.src.x - 1e-5f && f.src.y >= p.src.y - 1e-5f && f.src.x + f.src.w <= p.src.x + p.src.w + 1e-5f && f.src.y + f.src.h <= p.src.y + p.src.h + 1e-5f); // composed into the original frame
				}
			}
		}
		CHECK(maxP <= c.maxPrimary && maxS <= c.maxSecondary && maxP + maxS <= kPoolSize && maxR <= kMaxRegions);
		CHECK(maxP > 0);
		if (c.maxGeneration >= 2 && c.maxSecondary > 0 && preset != 4) CHECK(maxS > 0);
		// everything expires: stop emission by jumping far with a zero-fragment config
	}
	{ Config c = applyPreset(0, 5u); Engine e; e.setConfig(c); e.reset(5u); for (float t = 0; t < 20.f; t += 0.1f) e.update(t);
	  Config off = c; off.maxPrimary = 0; e.setConfig(off); for (float t = 20.f; t < 30.f; t += 0.1f) e.update(t);
	  CHECK(e.countGen(1) == 0 && e.countGen(2) == 0); } // expired fragments return to the pool

	// ---- seed determinism / difference
	{ Config c = applyPreset(0, 1u); Engine a, b, d; a.setConfig(c); a.reset(1u); b.setConfig(c); b.reset(1u); Config c2 = c; c2.seed = 2u; d.setConfig(c2); d.reset(2u);
	  for (float t = 0; t < 8.f; t += 0.1f) { a.update(t); b.update(t); d.update(t); }
	  const auto A = snapshot(a, 8.f), B = snapshot(b, 8.f), D = snapshot(d, 8.f);
	  CHECK(A.size() == B.size() && std::memcmp(A.data(), B.data(), A.size() * sizeof(Snap)) == 0);
	  CHECK(A.size() != D.size() || std::memcmp(A.data(), D.data(), A.size() * sizeof(Snap)) != 0); }

	// ---- no stretching with scale variation off: every clone region keeps its source aspect
	{ Config c = applyPreset(0, 9u); c.scaleVariation = 0.f; Engine e; e.setConfig(c); e.reset(9u); for (float t = 0; t < 10.f; t += 0.1f) e.update(t);
	  for (int s = 0; s < kPoolSize; ++s) { const Fragment& f = e.fragment(s); if (f.active) CHECK(std::fabs(f.src.w - f.dst.w) < 1e-6f && std::fabs(f.src.h - f.dst.h) < 1e-6f); } }

	// ---- inversion scope
	{ Config c = applyPreset(0, 3u); c.invPattern = InvPattern::Random; c.invDensity = 1.f; c.invAnim = InvAnim::Static; c.invScope = InvScope::Base;
	  Engine e; e.setConfig(c); e.reset(3u); for (float t = 0; t < 4.f; t += 0.1f) e.update(t); std::vector<RenderRegion> r; e.build(4.f, r);
	  bool baseInv = false, cloneInv = false; for (auto& q : r) { if (q.layer == 0 && q.inversionStrength > 0) baseInv = true; if (q.layer > 0 && q.inversionStrength > 0) cloneInv = true; }
	  CHECK(baseInv && !cloneInv);
	  c.invScope = InvScope::Clones; e.setConfig(c); e.build(4.f, r); baseInv = cloneInv = false;
	  for (auto& q : r) { if (q.layer == 0 && q.inversionStrength > 0) baseInv = true; if (q.layer > 0 && q.inversionStrength > 0) cloneInv = true; }
	  CHECK(!baseInv && cloneInv); }


	// ---- soft inversion: step mode has equal corners; soft mode varies inside a region and stays in [0,1]; mono scopes behave
	{ for (int pat : {int(InvPattern::Random), int(InvPattern::Coherent), int(InvPattern::Wave), int(InvPattern::Alternating)}) {
		Config c = applyPreset(0, 12u); c.invPattern = InvPattern(pat); c.invDensity = 0.6f; c.invAnim = InvAnim::Static; c.invSync = false; c.invSoftness = 0.f;
		if (pat == int(InvPattern::Wave)) c.invAnim = InvAnim::Wave;
		Engine e; e.setConfig(c); e.reset(12u); std::vector<RenderRegion> r; bool anyVary = false, anyOn = false;
		for (float t : {0.5f, 1.3f, 2.1f, 3.7f}) {
			e.build(t, r); for (auto& q : r) { CHECK(q.inv[0] == q.inv[1] && q.inv[1] == q.inv[2] && q.inv[2] == q.inv[3] && q.inv[0] == q.inversionStrength); }
			c.invSoftness = 1.f; e.setConfig(c); e.build(t, r);
			for (auto& q : r) { for (int k = 0; k < 4; ++k) { CHECK(q.inv[k] >= -1e-5f && q.inv[k] <= 1.0001f); if (q.inv[k] > 0.01f) anyOn = true; if (std::fabs(q.inv[k] - q.inv[0]) > 0.02f) anyVary = true; } }
			c.invSoftness = 0.f; e.setConfig(c);
		}
		CHECK(anyOn); CHECK(anyVary);
	} }
	{ Config c = applyPreset(0, 4u); c.invEnabled = false; Engine e; e.setConfig(c); e.reset(4u); for (float t = 0; t < 4.f; t += 0.1f) e.update(t);
	  std::vector<RenderRegion> r;
	  for (int sc = 0; sc < kMonoScopes; ++sc) { c.monoScope = MonoScope(sc); e.setConfig(c); e.build(4.f, r); bool b = false, k = false;
	    for (auto& q : r) { if (q.layer == 0 && q.mono > 0) b = true; if (q.layer > 0 && q.mono > 0) k = true; }
	    CHECK(b == (sc == 1 || sc == 3)); CHECK(k == (sc == 2 || sc == 3)); } }

	std::printf(fails ? "FAILED (%d)\n" : "fragment_echo_tests: all passed\n", fails);
	return fails ? 1 : 0;
}
