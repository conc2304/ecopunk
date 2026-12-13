#pragma once
// Fragment Echo - OF-free engine (bare-compiler unit-testable). Header-only.
//
// Everything is expressed in NORMALISED FRAME coordinates: (0,0) = top-left of the visible (cover-fit) video frame, (1,1) =
// bottom-right, y down. A fragment is an independent SOURCE rect and DESTINATION rect on that frame; the renderer maps source
// rects into the live video texture's UVs, so every fragment (any generation) samples the CURRENT frame - nothing is stored.
//
//   Config              all creative parameters (defaults = the brief's tables; presets in applyPreset()).
//   Layout / mergedGrid / binarySplit   deterministic rectangular subdivisions (partition of a cols x rows grid).
//   Engine              bounded fragment pool + wave emitter + lifecycle + secondary generation + region builder.
//
// Time: Engine::update(t) takes ABSOLUTE scene time. Events (wave start, fragment emission, child spawn, expiry) are processed in
// event-time order with birth = the SCHEDULED time, so the result is independent of how t is stepped (frame-rate independent).
// Randomness: stateless hashes of (seed, salt) only, so seeds reproduce exactly and nothing flickers frame to frame.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fragecho {

struct Vec2 { float x = 0.f, y = 0.f; };
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }
struct Rect {
	float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
	Vec2 center() const { return {x + 0.5f * w, y + 0.5f * h}; }
};

// ---------------------------------------------------------------- enums / config
enum class Lifecycle { Soft = 0, Hard, Pulse, Sustained };
enum class WavePattern { Linear = 0, Diagonal, Radial, Alternating, Fault, Branching };
enum class SourceSelect { CenterBiased = 0, Uniform, Coherent };
enum class SubdivStrategy { MergedGrid = 0, Binary };
enum class InvPattern { Random = 0, Alternating, Coherent, Wave };
enum class InvAnim { Static = 0, Pulse, Wave };
enum class InvScope { Base = 0, Clones, Both };
enum class Inherit { Inherited = 0, Repartitioned, Mixed };
enum class MonoScope { Off = 0, Base, Clones, Both };
constexpr int kLifecycles = 4, kWavePatterns = 6, kPresets = 9, kMonoScopes = 4;
constexpr int kFxPreset = 9; // internal base composition for the FX modes (not a listed Echo mode)

inline const char* lifecycleTitle(int i) { static const char* k[] = {"SOFT ECHO", "HARD ECHO", "PULSE ECHO", "SUSTAINED ECHO"}; return k[std::clamp(i, 0, 3)]; }
inline const char* wavePatternTitle(int i) { static const char* k[] = {"LINEAR WAVE", "DIAGONAL CASCADE", "RADIAL BLOOM", "ALTERNATING SWEEP", "FAULT PROPAGATION", "ORGANIC BRANCHING"}; return k[std::clamp(i, 0, 5)]; }
inline const char* wavePatternId(int i) { static const char* k[] = {"linear", "diagonal", "radial", "alternating", "fault", "branching"}; return k[std::clamp(i, 0, 5)]; }
inline const char* presetTitle(int i) { static const char* k[] = {"SPECIMEN ECHO", "CHROMATIC FAULT", "ORGANIC CASCADE", "DIGITAL BLOOM", "QUIET REPLICATION", "RECURSIVE SPECIMEN", "MONO SPECIMEN", "NEGATIVE FADE", "INK TRACE"}; return k[std::clamp(i, 0, 8)]; }
inline const char* presetId(int i) { static const char* k[] = {"specimen_echo", "chromatic_fault", "organic_cascade", "digital_bloom", "quiet_replication", "recursive_specimen", "mono_specimen", "negative_fade", "ink_trace"}; return k[std::clamp(i, 0, 8)]; }
inline const char* monoScopeTitle(int i) { static const char* k[] = {"COLOUR", "MONO BASE", "MONO CLONES", "MONO ALL"}; return k[std::clamp(i, 0, 3)]; }

constexpr int kMaxCells = 36;     // base grid 6x6 is the largest layout
constexpr int kPoolSize = 20;     // hard storage cap (primary + secondary)
constexpr int kMaxWaves = 3;
constexpr int kMaxRegions = kMaxCells * (kPoolSize + 1);

struct Config {
	// composition
	float baseOpacity = 1.0f, fragmentOpacity = 0.95f;
	SourceSelect sourceSelect = SourceSelect::CenterBiased;
	bool gridAligned = true;       // destinations snap to half a base cell
	float scaleVariation = 0.f;    // uniform scale only (never stretches a crop)
	// subdivision
	SubdivStrategy subdiv = SubdivStrategy::MergedGrid;
	int baseGrid = 6;              // base image grid (cols = rows)
	int cloneGrid = 3;             // each clone's grid
	float mergeProbability = 0.45f;
	int maxMergeW = 3, maxMergeH = 3;
	int binaryDepth = 3;
	// cloning
	float srcW = 0.35f, srcH = 0.30f, sizeVariation = 0.20f;
	float displacement = 0.20f, lateral = 0.15f;
	int maxPrimary = 8;
	float secondaryProbability = 0.25f;
	int maxSecondary = 4, maxGeneration = 2;
	Inherit inherit = Inherit::Mixed;
	// propagation
	WavePattern pattern = WavePattern::Linear;
	bool vertical = true, reverse = false;
	int fragmentsPerWave = 5;
	float waveDuration = 3.f, wavePause = 1.f;
	bool overlap = false;
	float spacing = 0.15f;
	// lifecycle (seconds); set from a style by setLifecycle()
	Lifecycle lifecycle = Lifecycle::Soft;
	float fadeIn = 0.35f, hold = 0.9f, fadeOut = 0.8f;
	// inversion
	bool invEnabled = true;
	InvScope invScope = InvScope::Both;
	InvPattern invPattern = InvPattern::Coherent;
	float invDensity = 0.30f, invStrength = 1.0f;
	InvAnim invAnim = InvAnim::Wave;
	bool invSync = true;
	float invWaveSpeed = 0.35f;    // sweeps per second when not synchronised
	// 0 = inversion changes as a hard step at every region edge; 1 = it fades continuously across regions (corner-interpolated field /
	// per-region gradient), so the negative melts into the positive instead of switching.
	float invSoftness = 0.f;
	// Black and white (regional, user-requested; independent of inversion). Mono is applied before inversion, so mono + invert = negative.
	MonoScope monoScope = MonoScope::Off;
	float monoStrength = 1.f;      // mix toward luma
	float monoContrast = 0.3f;     // 0 = plain luma, 1 = hard black/white threshold
	float monoDensity = 1.f;       // share of regions of the scoped layers that go mono
	uint32_t seed = 20261212u;

	void setLifecycle(Lifecycle l) {
		lifecycle = l;
		switch (l) {
			case Lifecycle::Soft: fadeIn = 0.35f; hold = 0.9f; fadeOut = 0.8f; break;
			case Lifecycle::Hard: fadeIn = 0.f; hold = 0.6f; fadeOut = 0.9f; break;
			case Lifecycle::Pulse: fadeIn = 0.1f; hold = 0.18f; fadeOut = 0.22f; break;
			case Lifecycle::Sustained: fadeIn = 1.0f; hold = 3.5f; fadeOut = 1.6f; break;
		}
	}
	float totalLife() const { return fadeIn + hold + fadeOut; }
};

// Presets = whole-Config assignments (no scene preset infrastructure exists in the runtime; the scene's PRESET axis applies these).
inline Config applyPreset(int index, uint32_t seed) {
	Config c; // Specimen Echo == the brief's defaults
	c.seed = seed;
	switch (std::clamp(index, 0, kFxPreset)) {
		case 0: break; // SPECIMEN ECHO: vertical linear wave, 5 clones, merged grid, coherent wave inversion, soft, limited children
		case 1: // CHROMATIC FAULT
			c.pattern = WavePattern::Fault; c.vertical = true; c.setLifecycle(Lifecycle::Hard);
			c.mergeProbability = 0.75f; c.maxMergeW = 4; c.maxMergeH = 4; c.cloneGrid = 4;
			c.srcW = 0.40f; c.srcH = 0.34f; c.sizeVariation = 0.1f; c.lateral = 0.f; c.scaleVariation = 0.f; c.spacing = 0.2f;
			c.fragmentsPerWave = 6; c.waveDuration = 2.4f; c.wavePause = 0.8f;
			c.invPattern = InvPattern::Random; c.invDensity = 0.55f; c.invStrength = 1.f; c.invAnim = InvAnim::Pulse;
			c.secondaryProbability = 0.1f; c.maxSecondary = 2;
			break;
		case 2: // ORGANIC CASCADE
			c.pattern = WavePattern::Diagonal; c.srcW = 0.26f; c.srcH = 0.22f; c.sizeVariation = 0.3f; c.scaleVariation = 0.1f;
			c.setLifecycle(Lifecycle::Soft); c.fadeIn = 0.7f; c.hold = 1.4f; c.fadeOut = 1.2f;
			c.overlap = true; c.waveDuration = 4.f; c.fragmentsPerWave = 6; c.spacing = 0.13f; c.maxPrimary = 10;
			c.secondaryProbability = 0.5f; c.maxSecondary = 6;
			c.invPattern = InvPattern::Coherent; c.invDensity = 0.35f; c.invAnim = InvAnim::Wave;
			break;
		case 3: // DIGITAL BLOOM
			c.pattern = WavePattern::Radial; c.sourceSelect = SourceSelect::CenterBiased; c.spacing = 0.085f; c.fragmentsPerWave = 7;
			c.srcW = 0.24f; c.srcH = 0.21f; c.waveDuration = 3.2f; c.wavePause = 1.2f;
			c.secondaryProbability = 0.65f; c.maxSecondary = 6; c.maxPrimary = 8;
			c.invPattern = InvPattern::Coherent; c.invDensity = 0.25f; c.invAnim = InvAnim::Wave;
			break;
		case 4: // QUIET REPLICATION
			c.pattern = WavePattern::Linear; c.vertical = false; c.setLifecycle(Lifecycle::Sustained);
			c.fragmentsPerWave = 2; c.srcW = 0.5f; c.srcH = 0.45f; c.spacing = 0.28f; c.waveDuration = 9.f; c.wavePause = 3.f;
			c.secondaryProbability = 0.f; c.maxSecondary = 0; c.maxGeneration = 1;
			c.invDensity = 0.15f; c.invStrength = 0.6f; c.invAnim = InvAnim::Static; c.invPattern = InvPattern::Coherent;
			break;
		case 5: // RECURSIVE SPECIMEN
			c.pattern = WavePattern::Branching; c.secondaryProbability = 0.85f; c.maxSecondary = 8; c.maxPrimary = 6;
			c.inherit = Inherit::Mixed; c.overlap = true; c.waveDuration = 3.6f; c.fragmentsPerWave = 4; c.srcW = 0.3f; c.srcH = 0.26f;
			c.invPattern = InvPattern::Random; c.invDensity = 0.25f; c.invAnim = InvAnim::Pulse; c.invStrength = 0.9f;
			break;
		case 6: // MONO SPECIMEN: black-and-white base, colour clones, inversion on the clones fading across each region
			c.monoScope = MonoScope::Base; c.monoStrength = 1.f; c.monoContrast = 0.3f; c.monoDensity = 1.f;
			c.invScope = InvScope::Clones; c.invPattern = InvPattern::Coherent; c.invDensity = 0.4f; c.invAnim = InvAnim::Wave; c.invSoftness = 0.8f;
			c.fadeIn = 0.5f; c.hold = 1.2f; c.fadeOut = 1.0f; c.srcW = 0.38f; c.srcH = 0.33f;
			break;
		case 7: // NEGATIVE FADE: colour throughout; a slow overlapping wave of negative that fades in and out smoothly
			c.pattern = WavePattern::Alternating; c.overlap = true; c.waveDuration = 5.f; c.fragmentsPerWave = 5; c.spacing = 0.16f;
			c.setLifecycle(Lifecycle::Sustained); c.fadeIn = 1.2f; c.hold = 2.5f; c.fadeOut = 1.8f; c.maxPrimary = 10;
			c.invPattern = InvPattern::Coherent; c.invDensity = 0.5f; c.invAnim = InvAnim::Wave; c.invSoftness = 1.f; c.invWaveSpeed = 0.2f;
			c.secondaryProbability = 0.3f;
			break;
		case 9: // FX ECHO: the base for the shared-effect modes. Larger crops, soft long lifecycle, inversion off (the effect is the star;
		        // INVERT / FADE dials bring it back), a few children.
			c.srcW = 0.42f; c.srcH = 0.36f; c.spacing = 0.17f; c.fragmentsPerWave = 5; c.waveDuration = 3.4f; c.wavePause = 0.6f;
			c.fadeIn = 0.6f; c.hold = 1.6f; c.fadeOut = 1.1f; c.secondaryProbability = 0.35f; c.maxSecondary = 4;
			c.invDensity = 0.f; c.invEnabled = false; c.invSoftness = 0.5f; c.invPattern = InvPattern::Coherent; c.invAnim = InvAnim::Wave;
			break;
		case 8: // INK TRACE: hard black/white everywhere, clones in negative, gradient pulses
			c.pattern = WavePattern::Diagonal; c.setLifecycle(Lifecycle::Hard); c.fadeOut = 1.2f; c.fragmentsPerWave = 6; c.spacing = 0.12f;
			c.srcW = 0.3f; c.srcH = 0.26f; c.mergeProbability = 0.6f; c.cloneGrid = 4;
			c.monoScope = MonoScope::Both; c.monoStrength = 1.f; c.monoContrast = 0.75f; c.monoDensity = 1.f;
			c.invScope = InvScope::Both; c.invPattern = InvPattern::Random; c.invDensity = 0.4f; c.invAnim = InvAnim::Pulse; c.invSoftness = 0.6f;
			c.secondaryProbability = 0.35f; c.maxSecondary = 5;
			break;
	}
	return c;
}

// ---------------------------------------------------------------- hashing / noise (stateless)
inline uint32_t mix32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
inline float rnd(uint32_t seed, uint32_t salt) { return float(mix32(seed * 0x9E3779B1u + salt * 0x85EBCA6Bu + 0x1234567u) >> 8) * (1.0f / 16777216.0f); }
inline float smooth01(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3.f - 2.f * t); }
inline float vnoise2(float x, float y, uint32_t seed) {
	const float fx = std::floor(x), fy = std::floor(y);
	const int ix = int(fx), iy = int(fy);
	const float tx = smooth01(x - fx), ty = smooth01(y - fy);
	auto h = [&](int i, int j) { return rnd(seed, uint32_t(i) * 73856093u ^ uint32_t(j) * 19349663u); };
	const float a = h(ix, iy), b = h(ix + 1, iy), c = h(ix, iy + 1), d = h(ix + 1, iy + 1);
	return (a + (b - a) * tx) * (1.f - ty) + (c + (d - c) * tx) * ty;
}

// ---------------------------------------------------------------- subdivision
struct Cell { uint8_t x = 0, y = 0, w = 1, h = 1; }; // in grid units
struct Layout {
	std::array<Cell, kMaxCells> c{};
	int n = 0, cols = 0, rows = 0;
};

// Merged grid: raster scan; each still-free cell may grow into a w x h rectangle (w <= maxW, h <= maxH) that fits entirely on
// free cells. Always at least 1x1, so it terminates after <= cols*rows steps and covers every cell exactly once.
inline Layout mergedGrid(int cols, int rows, float mergeP, int maxW, int maxH, uint32_t seed) {
	Layout L; cols = std::clamp(cols, 1, 6); rows = std::clamp(rows, 1, 6); L.cols = cols; L.rows = rows;
	maxW = std::max(1, maxW); maxH = std::max(1, maxH);
	bool occ[6][6] = {};
	for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
		if (occ[y][x]) continue;
		const uint32_t k = uint32_t(y * 8 + x);
		int tw = 1, th = 1;
		if (rnd(seed, k * 3u + 0u) < mergeP) { tw = 1 + int(rnd(seed, k * 3u + 1u) * float(maxW)); th = 1 + int(rnd(seed, k * 3u + 2u) * float(maxH)); }
		int w = 1;
		while (w < tw && x + w < cols && !occ[y][x + w]) ++w;
		int h = 1;
		for (;;) {
			if (h >= th || y + h >= rows) break;
			bool free = true;
			for (int i = 0; i < w; ++i) if (occ[y + h][x + i]) free = false;
			if (!free) break;
			++h;
		}
		for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) occ[y + j][x + i] = true;
		L.c[size_t(L.n++)] = Cell{uint8_t(x), uint8_t(y), uint8_t(w), uint8_t(h)};
	}
	return L;
}

// Binary subdivision: split a rectangle along its longer axis at a seeded position, no part smaller than 1 cell, depth-limited.
inline Layout binarySplit(int cols, int rows, int maxDepth, uint32_t seed) {
	Layout L; cols = std::clamp(cols, 1, 6); rows = std::clamp(rows, 1, 6); L.cols = cols; L.rows = rows;
	struct Item { int x, y, w, h, d; };
	std::array<Item, 2 * kMaxCells + 2> stack{}; int sp = 0;
	stack[size_t(sp++)] = {0, 0, cols, rows, 0};
	uint32_t salt = 0;
	while (sp > 0 && L.n < kMaxCells) {
		const Item it = stack[size_t(--sp)];
		const bool canW = it.w >= 2, canH = it.h >= 2;
		if (it.d >= maxDepth || (!canW && !canH)) { L.c[size_t(L.n++)] = Cell{uint8_t(it.x), uint8_t(it.y), uint8_t(it.w), uint8_t(it.h)}; continue; }
		const bool splitW = canW && (!canH || it.w > it.h || (it.w == it.h && rnd(seed, salt++) < 0.5f));
		if (splitW) {
			const int s = 1 + int(rnd(seed, salt++) * float(it.w - 1));
			stack[size_t(sp++)] = {it.x + s, it.y, it.w - s, it.h, it.d + 1};
			stack[size_t(sp++)] = {it.x, it.y, s, it.h, it.d + 1};
		} else {
			const int s = 1 + int(rnd(seed, salt++) * float(it.h - 1));
			stack[size_t(sp++)] = {it.x, it.y + s, it.w, it.h - s, it.d + 1};
			stack[size_t(sp++)] = {it.x, it.y, it.w, s, it.d + 1};
		}
	}
	return L;
}

inline Layout makeLayout(const Config& cfg, int grid, uint32_t seed) {
	return cfg.subdiv == SubdivStrategy::Binary ? binarySplit(grid, grid, cfg.binaryDepth, seed)
	                                            : mergedGrid(grid, grid, cfg.mergeProbability, cfg.maxMergeW, cfg.maxMergeH, seed);
}

// ---------------------------------------------------------------- lifecycle
inline float evaluateLifecycleEnvelope(float age, float fadeIn, float hold, float fadeOut) {
	if (age < 0.f) return 0.f;
	if (age < fadeIn) return smooth01(age / fadeIn);
	if (age < fadeIn + hold) return 1.f;
	if (fadeOut > 0.f && age < fadeIn + hold + fadeOut) return 1.f - smooth01((age - fadeIn - hold) / fadeOut);
	return 0.f;
}

// ---------------------------------------------------------------- fragments / waves / regions
struct Fragment {
	bool active = false;
	uint32_t id = 0;
	int generation = 1;               // 1 primary, 2 secondary
	int parentSlot = -1; uint32_t parentId = 0;
	Rect src, dst;                    // normalised frame coordinates
	Vec2 dir{0.f, 1.f};               // propagation direction at birth (children inherit it)
	float birth = 0.f, life = 0.f, fadeIn = 0.f, hold = 0.f, fadeOut = 0.f;
	uint32_t seed = 0, layoutSeed = 0, invSeed = 0;
	Layout layout;
	bool childPending = false; float childAt = 0.f;
};

struct FragmentWave {
	float startTime = 0.f, duration = 0.f;
	Vec2 origin{0.5f, 0.5f}, direction{0.f, 1.f};
	uint32_t seed = 0;
	int emittedCount = 0, targetCount = 0;
	int index = 0;
};

struct RenderRegion {
	Rect src, dst;
	float opacity = 1.f;
	float inversionStrength = 0.f;      // the region's own (stepped) value
	float inv[4] = {0.f, 0.f, 0.f, 0.f}; // per-corner values (tl, tr, br, bl): equal to inversionStrength when invSoftness == 0
	float mono = 0.f;                   // black-and-white mix for the whole region
	int layer = 0; // 0 base, 1 primary, 2 secondary
};

struct Stats { int primaries = 0, secondaries = 0, regions = 0, emitted = 0, skippedByBudget = 0, childrenSpawned = 0; };

class Engine {
public:
	Engine() { reset(cfg_.seed); }

	const Config& config() const { return cfg_; }
	// Applies parameters. Existing fragments keep their own geometry/timing and expire naturally; only the base layout and future
	// emissions use the new values (no abrupt resets).
	void setConfig(const Config& c) {
		cfg_ = c;
		cfg_.baseGrid = std::clamp(cfg_.baseGrid, 1, 6); cfg_.cloneGrid = std::clamp(cfg_.cloneGrid, 1, 6);
		cfg_.maxPrimary = std::clamp(cfg_.maxPrimary, 0, 12); cfg_.maxSecondary = std::clamp(cfg_.maxSecondary, 0, 8);
		if (cfg_.maxPrimary + cfg_.maxSecondary > kPoolSize) cfg_.maxSecondary = kPoolSize - cfg_.maxPrimary;
		cfg_.fragmentsPerWave = std::clamp(cfg_.fragmentsPerWave, 1, 12);
		cfg_.waveDuration = std::max(0.2f, cfg_.waveDuration);
		baseLayout_ = makeLayout(cfg_, cfg_.baseGrid, mix32(cfg_.seed ^ 0xB45Eu));
	}
	// New deterministic run: empties the pool and restarts the wave clock at time 0.
	void reset(uint32_t seed) {
		Config c = cfg_; c.seed = seed; setConfig(c);
		for (auto& f : pool_) f = Fragment();
		waveCount_ = 0; nextWaveIndex_ = 0; nextWaveStart_ = 0.3f; nextId_ = 1; now_ = 0.f; stats_ = Stats();
	}
	// Reseeds FUTURE waves and the base layout without touching live fragments.
	void reseed(uint32_t seed) { Config c = cfg_; c.seed = seed; setConfig(c); }

	void update(float t) {
		if (t < now_) return;
		for (;;) {
			float best = 1e30f; int type = -1, ref = -1;
			if (waveCount_ < kMaxWaves && nextWaveStart_ <= t) { best = nextWaveStart_; type = 0; }
			for (int i = 0; i < waveCount_; ++i) {
				const float e = emissionTime(waves_[size_t(i)], waves_[size_t(i)].emittedCount);
				if (e <= t && e < best) { best = e; type = 1; ref = i; }
			}
			for (int s = 0; s < kPoolSize; ++s) {
				const Fragment& f = pool_[size_t(s)];
				if (f.active && f.childPending && f.childAt <= t && f.childAt < best) { best = f.childAt; type = 2; ref = s; }
			}
			if (type < 0) break;
			expireUpTo(best);
			if (type == 0) startWave();
			else if (type == 1) emit(ref);
			else spawnChild(ref);
		}
		expireUpTo(t);
		now_ = t;
	}

	// Rebuilds `out` (cleared first; capacity reused). Deterministic order: base, primaries by birth, secondaries by birth.
	void build(float t, std::vector<RenderRegion>& out) const {
		out.clear();
		const bool invBase = cfg_.invScope != InvScope::Clones, invClone = cfg_.invScope != InvScope::Base;
		const bool monoBase = cfg_.monoScope == MonoScope::Base || cfg_.monoScope == MonoScope::Both;
		const bool monoClone = cfg_.monoScope == MonoScope::Clones || cfg_.monoScope == MonoScope::Both;
		appendLayout(out, baseLayout_, Rect{0.f, 0.f, 1.f, 1.f}, Rect{0.f, 0.f, 1.f, 1.f}, cfg_.baseOpacity, 0, invBase, monoBase, mix32(cfg_.seed ^ 0x1AEu), t);
		for (int gen = 1; gen <= 2; ++gen) {
			std::array<int, kPoolSize> order{}; int n = 0;
			for (int s = 0; s < kPoolSize; ++s) if (pool_[size_t(s)].active && pool_[size_t(s)].generation == gen) order[size_t(n++)] = s;
			std::sort(order.begin(), order.begin() + n, [&](int a, int b) { const Fragment& A = pool_[size_t(a)]; const Fragment& B = pool_[size_t(b)]; return A.birth != B.birth ? A.birth < B.birth : A.id < B.id; });
			for (int i = 0; i < n; ++i) {
				const Fragment& f = pool_[size_t(order[size_t(i)])];
				const float op = evaluateLifecycleEnvelope(t - f.birth, f.fadeIn, f.hold, f.fadeOut) * cfg_.fragmentOpacity;
				if (op <= 0.001f) continue;
				appendLayout(out, f.layout, f.src, f.dst, op, gen, invClone, monoClone, f.invSeed, t);
			}
		}
	}

	Stats stats() const { Stats s = stats_; s.primaries = countGen(1); s.secondaries = countGen(2); return s; }
	const Fragment& fragment(int slot) const { return pool_[size_t(slot)]; }
	const Layout& baseLayout() const { return baseLayout_; }
	int countGen(int gen) const { int n = 0; for (const auto& f : pool_) if (f.active && f.generation == gen) ++n; return n; }
	// Latest wave info (for synchronised inversion).
	float lastWaveStart() const { return syncStart_; }

private:
	// ---- emission schedule
	float period() const { return cfg_.overlap ? cfg_.waveDuration * 0.5f : cfg_.waveDuration + cfg_.wavePause; }
	bool faultGroups() const { return cfg_.pattern == WavePattern::Fault; }
	float cadence(const FragmentWave& w) const { const int slots = faultGroups() ? (w.targetCount + 1) / 2 : w.targetCount; return w.duration / float(std::max(1, slots)); }
	float emissionTime(const FragmentWave& w, int k) const { return w.startTime + float(faultGroups() ? k / 2 : k) * cadence(w); }

	void startWave() {
		FragmentWave w;
		w.index = nextWaveIndex_++; w.startTime = nextWaveStart_; w.duration = cfg_.waveDuration;
		w.seed = mix32(cfg_.seed + uint32_t(w.index) * 0x9E3779B1u);
		w.targetCount = cfg_.fragmentsPerWave; w.emittedCount = 0;
		const bool flip = cfg_.pattern == WavePattern::Alternating && (w.index & 1);
		const float sign = (cfg_.reverse != flip) ? -1.f : 1.f;
		if (cfg_.pattern == WavePattern::Diagonal) w.direction = Vec2{0.70710678f, 0.70710678f} * sign;
		else if (cfg_.pattern == WavePattern::Radial) w.direction = Vec2{0.f, 0.f};
		else w.direction = (cfg_.vertical ? Vec2{0.f, 1.f} : Vec2{1.f, 0.f}) * sign;
		w.origin = Vec2{0.5f + (rnd(w.seed, 1) - 0.5f) * 0.1f, 0.5f + (rnd(w.seed, 2) - 0.5f) * 0.1f};
		waves_[size_t(waveCount_++)] = w;
		nextWaveStart_ += period();
		syncStart_ = w.startTime; syncDuration_ = w.duration; syncDir_ = w.direction;
	}

	int freeSlot() const { for (int s = 0; s < kPoolSize; ++s) if (!pool_[size_t(s)].active) return s; return -1; }

	void emit(int wi) {
		FragmentWave& w = waves_[size_t(wi)];
		const int k = w.emittedCount++;
		const float birth = emissionTime(w, k);
		const bool done = w.emittedCount >= w.targetCount;
		if (countGen(1) < cfg_.maxPrimary && freeSlot() >= 0) spawnPrimary(w, k, birth); else ++stats_.skippedByBudget;
		if (done) { waves_[size_t(wi)] = waves_[size_t(waveCount_ - 1)]; --waveCount_; }
	}

	static Vec2 snapTo(Vec2 p, float step) { return {std::round(p.x / step) * step, std::round(p.y / step) * step}; }

	void spawnPrimary(const FragmentWave& w, int k, float birth) {
		const int slot = freeSlot();
		Fragment f;
		f.active = true; f.id = nextId_++; f.generation = 1; f.birth = birth;
		f.seed = mix32(w.seed + uint32_t(k) * 0x85EBCA6Bu + 7u);
		f.layoutSeed = mix32(f.seed ^ 0x51u); f.invSeed = mix32(f.seed ^ 0x1B7u);
		f.fadeIn = cfg_.fadeIn; f.hold = cfg_.hold; f.fadeOut = cfg_.fadeOut; f.life = cfg_.totalLife();
		// ---- source crop
		const float sizeF = 1.f + cfg_.sizeVariation * (rnd(f.seed, 10) * 2.f - 1.f);
		const float sw = std::clamp(cfg_.srcW * sizeF, 0.05f, 1.f), sh = std::clamp(cfg_.srcH * sizeF, 0.05f, 1.f);
		Vec2 sc{0.5f, 0.5f};
		const float rx = 0.5f - sw * 0.5f, ry = 0.5f - sh * 0.5f; // max centre travel from the middle
		switch (cfg_.sourceSelect) {
			case SourceSelect::CenterBiased: sc = {0.5f + (rnd(f.seed, 11) + rnd(f.seed, 12) - 1.f) * rx * 0.7f, 0.5f + (rnd(f.seed, 13) + rnd(f.seed, 14) - 1.f) * ry * 0.7f}; break;
			case SourceSelect::Uniform: sc = {0.5f + (rnd(f.seed, 11) * 2.f - 1.f) * rx, 0.5f + (rnd(f.seed, 13) * 2.f - 1.f) * ry}; break;
			case SourceSelect::Coherent: sc = {0.5f + (vnoise2(float(k) * 0.55f, float(w.index) * 0.37f, cfg_.seed) * 2.f - 1.f) * rx,
			                                     0.5f + (vnoise2(float(k) * 0.55f + 31.f, float(w.index) * 0.37f + 17.f, cfg_.seed) * 2.f - 1.f) * ry}; break;
		}
		f.src = Rect{std::clamp(sc.x - sw * 0.5f, 0.f, 1.f - sw), std::clamp(sc.y - sh * 0.5f, 0.f, 1.f - sh), sw, sh};
		// ---- destination
		const float scale = 1.f + cfg_.scaleVariation * (rnd(f.seed, 15) * 2.f - 1.f);
		const float dw = std::clamp(sw * scale, 0.05f, 1.f), dh = std::clamp(sh * scale, 0.05f, 1.f);
		Vec2 dir; const Vec2 c = pathPoint(w, k, f.seed, dir);
		f.dir = dir;
		Vec2 tl{c.x - dw * 0.5f, c.y - dh * 0.5f};
		if (cfg_.gridAligned) tl = snapTo(tl, 0.5f / float(cfg_.baseGrid));
		f.dst = Rect{std::clamp(tl.x, 0.f, 1.f - dw), std::clamp(tl.y, 0.f, 1.f - dh), dw, dh};
		f.layout = makeLayout(cfg_, cfg_.cloneGrid, f.layoutSeed);
		// ---- secondary plan, decided at birth (deterministic)
		if (cfg_.maxGeneration >= 2 && cfg_.maxSecondary > 0 && rnd(f.seed, 20) < cfg_.secondaryProbability) {
			f.childPending = true; f.childAt = birth + f.fadeIn + f.hold * (0.15f + 0.5f * rnd(f.seed, 21));
		}
		pool_[size_t(slot)] = f;
		++stats_.emitted;
	}

	// Destination centre for fragment k of the wave, plus its propagation direction.
	Vec2 pathPoint(const FragmentWave& w, int k, uint32_t seed, Vec2& dirOut) const {
		const int N = w.targetCount;
		const float lat = (rnd(seed, 30) * 2.f - 1.f) * cfg_.lateral;
		const float side = (w.index & 1) ? -1.f : 1.f;
		const float centered = float(k) - float(N - 1) * 0.5f;
		switch (cfg_.pattern) {
			case WavePattern::Diagonal: {
				const Vec2 d = w.direction, perp{-d.y, d.x};
				const float step = cfg_.spacing * 1.2f;
				dirOut = d;
				return Vec2{0.5f, 0.5f} + d * (centered * step * 1.41421356f) + perp * (lat * 0.7071f);
			}
			case WavePattern::Radial: {
				const float a = rnd(w.seed, 3) * 6.2831853f + float(k) * 2.3999632f; // golden-angle spread, seeded start
				const float r = (float(k) + 0.6f) * cfg_.spacing * (1.f + 0.12f * float(k)) + 0.05f;
				dirOut = {std::cos(a), std::sin(a)};
				return w.origin + Vec2{std::cos(a) * r * 0.5625f, std::sin(a) * r} * (1.f + lat * 0.5f); // 0.5625 = 9/16: radius measured in frame heights
			}
			case WavePattern::Fault: {
				const int g = k / 2, j = k & 1, G = (N + 1) / 2;
				const float axis = (float(g) - float(G - 1) * 0.5f) * cfg_.spacing * 1.3f;
				const float cross = (j ? 0.5f : -0.5f) * 0.34f + ((g & 1) ? 0.06f : -0.06f);
				const Vec2 d = w.direction, perp{-d.y, d.x};
				dirOut = d;
				return Vec2{0.5f, 0.5f} + d * axis + perp * cross;
			}
			default: { // Linear, Alternating, Branching
				const Vec2 d = w.direction, perp{-d.y, d.x};
				const float crossBase = cfg_.pattern == WavePattern::Branching ? 0.f : side * cfg_.displacement;
				dirOut = d;
				return Vec2{0.5f, 0.5f} + d * (centered * cfg_.spacing) + perp * (crossBase + lat);
			}
		}
	}

	void spawnChild(int ps) {
		Fragment& p = pool_[size_t(ps)];
		p.childPending = false;
		const int slot = freeSlot();
		if (slot < 0 || countGen(2) >= cfg_.maxSecondary) { ++stats_.skippedByBudget; return; }
		Fragment c;
		c.active = true; c.id = nextId_++; c.generation = 2; c.parentSlot = ps; c.parentId = p.id; c.birth = p.childAt;
		c.seed = mix32(p.seed ^ 0xC41Du);
		// Source: a sub-crop of the PARENT's crop, composed into ORIGINAL frame coordinates (no texture of the parent exists).
		const float f = 0.45f + 0.15f * rnd(c.seed, 1);
		const float u = rnd(c.seed, 2) * (1.f - f), v = rnd(c.seed, 3) * (1.f - f);
		c.src = Rect{p.src.x + u * p.src.w, p.src.y + v * p.src.h, p.src.w * f, p.src.h * f};
		// Destination: parent-relative. Branching diverges +-35 degrees from the parent's direction; others continue along it.
		Vec2 d = p.dir; if (d.x == 0.f && d.y == 0.f) d = {1.f, 0.f};
		if (cfg_.pattern == WavePattern::Branching) {
			const float a = (rnd(c.seed, 4) < 0.5f ? -1.f : 1.f) * 0.61f;
			d = {d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a)};
		}
		const float dw = c.src.w, dh = c.src.h;
		const Vec2 pc = p.dst.center();
		Vec2 cc{pc.x + d.x * (p.dst.w * 0.5f + dw * 0.5f) * 1.04f, pc.y + d.y * (p.dst.h * 0.5f + dh * 0.5f) * 1.04f};
		Vec2 tl{cc.x - dw * 0.5f, cc.y - dh * 0.5f};
		if (cfg_.gridAligned) tl = snapTo(tl, 0.5f / float(cfg_.baseGrid));
		c.dst = Rect{std::clamp(tl.x, 0.f, 1.f - dw), std::clamp(tl.y, 0.f, 1.f - dh), dw, dh};
		c.dir = d;
		// A child never outlives its parent.
		const float parentEnd = p.birth + p.life;
		c.life = std::max(0.05f, parentEnd - c.birth);
		c.fadeIn = std::min(p.fadeIn, c.life * 0.35f); c.fadeOut = std::min(p.fadeOut, c.life * 0.4f); c.hold = std::max(0.f, c.life - c.fadeIn - c.fadeOut);
		switch (cfg_.inherit) {
			case Inherit::Inherited: c.layout = p.layout; c.layoutSeed = p.layoutSeed; c.invSeed = p.invSeed; break;
			case Inherit::Repartitioned: c.layoutSeed = mix32(c.seed ^ 0x77u); c.invSeed = mix32(c.seed ^ 0x99u); c.layout = makeLayout(cfg_, cfg_.cloneGrid, c.layoutSeed); break;
			case Inherit::Mixed: c.layout = p.layout; c.layoutSeed = p.layoutSeed; c.invSeed = mix32(c.seed ^ 0x99u); break;
		}
		pool_[size_t(slot)] = c;
		++stats_.childrenSpawned;
	}

	void expireUpTo(float t) {
		for (auto& f : pool_) if (f.active && t >= f.birth + f.life) f.active = false; // returns the slot to the pool
	}

	// ---- inversion
	float band(float pos, float s, float density, float soft) const {
		const float hw = 0.08f + 0.25f * density;
		const float edge = hw * (0.3f + 0.7f * soft); // soft = 1: the whole band is a ramp
		return 1.f - smooth01((std::fabs(pos - s) - (hw - edge)) / edge);
	}
	static float project(Vec2 p, Vec2 d) {
		if (d.x == 0.f && d.y == 0.f) return std::min(1.f, std::sqrt((p.x - 0.5f) * (p.x - 0.5f) + (p.y - 0.5f) * (p.y - 0.5f)) / 0.6f);
		return 0.5f + ((p.x - 0.5f) * d.x + (p.y - 0.5f) * d.y) / (std::fabs(d.x) + std::fabs(d.y));
	}
	// Inversion strength at point p of a region (local = 0..1 position inside it). soft = 0 gives the stepped value; soft > 0 turns the
	// selection into a smooth field (coherent / wave) or a per-region gradient (random / alternating).
	float inversionAt(Vec2 p, Vec2 local, const Cell& cell, int cellIndex, uint32_t invSeed, float t, float soft) const {
		if (!cfg_.invEnabled || cfg_.invDensity <= 0.f || cfg_.invStrength <= 0.f) return 0.f;
		float sel = 1.f;
		switch (cfg_.invPattern) {
			case InvPattern::Random: sel = rnd(invSeed, uint32_t(cellIndex)) < cfg_.invDensity ? 1.f : 0.f; break;
			case InvPattern::Alternating: { const int q = std::clamp(int(std::lround(1.f / cfg_.invDensity)), 2, 6); sel = ((cell.x + cell.y) % q) == 0 ? 1.f : 0.f; break; }
			case InvPattern::Coherent: {
				const float n = vnoise2(p.x * 3.2f, p.y * 3.2f, invSeed), thr = 0.5f + (0.5f - cfg_.invDensity) * 0.6f;
				if (soft <= 0.f) sel = n > thr ? 1.f : 0.f;
				else { const float w = 0.004f + 0.18f * soft; sel = smooth01((n - thr + w) / (2.f * w)); }
				break;
			}
			case InvPattern::Wave: break;
		}
		if (sel > 0.f && soft > 0.f && (cfg_.invPattern == InvPattern::Random || cfg_.invPattern == InvPattern::Alternating)) {
			const float ang = rnd(invSeed, uint32_t(cellIndex) + 500u) * 6.2831853f;
			const float ramp = std::clamp(0.5f + (local.x - 0.5f) * std::cos(ang) + (local.y - 0.5f) * std::sin(ang), 0.f, 1.f);
			sel *= 1.f - soft * ramp; // fades across the rectangle instead of switching at its edge
		}
		if (sel <= 0.f) return 0.f;
		float a = 1.f;
		const InvAnim anim = cfg_.invPattern == InvPattern::Wave ? InvAnim::Wave : cfg_.invAnim; // a wave pattern is its own animation
		if (anim == InvAnim::Pulse) a = 0.5f + 0.5f * std::sin(6.2831853f * (0.4f * t + rnd(invSeed, uint32_t(cellIndex) + 99u)));
		else if (anim == InvAnim::Wave) {
			float pos, s;
			if (cfg_.invSync) { pos = project(p, syncDir_); s = (t - syncStart_) / std::max(0.01f, syncDuration_) * 1.2f - 0.1f; }
			else { pos = p.y; s = std::fmod(t * cfg_.invWaveSpeed, 1.2f) - 0.1f; }
			a = band(pos, s, cfg_.invDensity, soft);
		}
		return sel * a * cfg_.invStrength;
	}

	float monoFor(int cellIndex, uint32_t seed) const {
		if (cfg_.monoStrength <= 0.f || cfg_.monoDensity <= 0.f) return 0.f;
		const bool on = cfg_.monoDensity >= 0.999f || rnd(seed ^ 0x30Cu, uint32_t(cellIndex)) < cfg_.monoDensity;
		return on ? cfg_.monoStrength : 0.f;
	}

	void appendLayout(std::vector<RenderRegion>& out, const Layout& L, const Rect& src, const Rect& dst, float opacity, int layer, bool invert, bool mono, uint32_t invSeed, float t) const {
		for (int i = 0; i < L.n; ++i) {
			const Cell& c = L.c[size_t(i)];
			const float u0 = float(c.x) / float(L.cols), u1 = float(c.x + c.w) / float(L.cols); // edges from integer grid lines: neighbours share exact values
			const float v0 = float(c.y) / float(L.rows), v1 = float(c.y + c.h) / float(L.rows);
			RenderRegion r;
			r.src = Rect{src.x + u0 * src.w, src.y + v0 * src.h, (u1 - u0) * src.w, (v1 - v0) * src.h};
			r.dst = Rect{dst.x + u0 * dst.w, dst.y + v0 * dst.h, (u1 - u0) * dst.w, (v1 - v0) * dst.h};
			r.opacity = opacity; r.layer = layer;
			if (invert) {
				r.inversionStrength = inversionAt(r.dst.center(), Vec2{0.5f, 0.5f}, c, i, invSeed, t, 0.f);
				const float soft = std::clamp(cfg_.invSoftness, 0.f, 1.f);
				const float lu[4] = {0.f, 1.f, 1.f, 0.f}, lv[4] = {0.f, 0.f, 1.f, 1.f};
				for (int k = 0; k < 4; ++k) {
					if (soft <= 0.f) { r.inv[k] = r.inversionStrength; continue; }
					const Vec2 cp{r.dst.x + lu[k] * r.dst.w, r.dst.y + lv[k] * r.dst.h};
					r.inv[k] = r.inversionStrength + (inversionAt(cp, Vec2{lu[k], lv[k]}, c, i, invSeed, t, soft) - r.inversionStrength) * soft;
				}
			}
			r.mono = mono ? monoFor(i, invSeed) : 0.f;
			if (int(out.size()) < kMaxRegions) out.push_back(r);
		}
	}

	Config cfg_;
	std::array<Fragment, kPoolSize> pool_{};
	std::array<FragmentWave, kMaxWaves> waves_{};
	int waveCount_ = 0, nextWaveIndex_ = 0;
	float nextWaveStart_ = 0.3f, now_ = 0.f;
	uint32_t nextId_ = 1;
	Layout baseLayout_;
	Stats stats_;
	float syncStart_ = -100.f, syncDuration_ = 3.f; Vec2 syncDir_{0.f, 1.f};
};

} // namespace fragecho
