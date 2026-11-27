#pragma once
// AtlasColor - the COLOR TRAYS mode logic of Novelty Atlas. OpenFrameworks-free (unit-tested in
// sketches/experience_runtime/test/novelty_atlas_tests.cpp).
//
// MEANING: this mode inspects COLOR, not change. It never creates novelty events, candidates or specimens, and nothing
// here feeds natlas::Core. A tray is a FIXED image region (a 3 x 2 group of grid cells) with a representative local
// mean colour; it is not a tracked object and the swatch is NOT a global dominant colour (no coverage/percentages).
//
// INPUT: the same 96 x 56 RGB analysis image of the VISIBLE cover crop that the novelty detector uses (one reduced pass
// over the decoder's CPU pixels; no extra readback or decode). Analysed on new decoded frames at <= 8 Hz.
//
// COLOUR CONVENTION: pixels are display-encoded sRGB bytes. The representative colour of a region is the arithmetic mean
// taken in LINEAR light (exact sRGB EOTF via a 256-entry table), re-encoded with the sRGB OETF; it is shown as-is (no
// saturation/contrast boost). Colour DISTANCE uses OKLab (Euclidean, black<->white = 1.0). SPREAD = RMS over channels of the
// per-pixel standard deviation of the display-encoded values (0..1): low spread = a coherent colour region.
//
// SELECTION (deterministic, bounded): 32 candidates (3 x 2 cell groups inside the safe area; origins gx 1..8, gy 1..4). A candidate is ELIGIBLE
// while spread <= kMaxSpread and must stay eligible for kTrayPersist seconds (one missed sample tolerated). Up to
// kTrayMax trays: the first is the most coherent eligible candidate; each further one maximises
// 0.5*coherence + 0.5*min(1, nearest-colour-distance / 0.20) and must be >= kMinSepCells away and >= kTrayMinDE (OKLab)
// from every held tray, so near-duplicate colours never fill the slots and low-diversity footage yields fewer trays.
// Neutral and dark regions are valid. A held tray keeps its region for at least kTrayDwell seconds; afterwards it is only
// replaced by a persistent candidate that scores > kTrayMargin better (>= kTrayChallengePersist s, one replacement per
// kReplaceCooldown), or dropped when its region turned to mud (spread > kMudSpread for kMudHold s) or converged on another
// tray's colour. Stable footage therefore keeps stable trays and IDs. Swatch colours follow their fixed region with an
// elapsed-time coefficient (kSwatchTau).
//
// LIFECYCLE: every discontinuity (media change, seek/loop, stall, reactivation, mode switch, reconfigure) bumps a
// generation token and clears the selection; submit() rejects any sample tagged with an older generation.
#include "AtlasCore.h"

namespace natlas {

constexpr int kTrayMax = 3;
constexpr int kGroupCols = 3, kGroupRows = 2;
constexpr int kGroupsX = kCols - kGroupCols + 1, kGroupsY = kRows - kGroupRows + 1, kGroups = kGroupsX * kGroupsY;
// Candidate regions are limited to groups inside the media safe area (the runtime viewport cuts the outer columns and the
// bevel/corner area): group origin gx in [1, 8], gy in [1, 4]  ->  32 candidates.
constexpr int kGxMin = 1, kGxMax = 8, kGyMin = 1, kGyMax = 4;
inline bool groupAllowed(int g) { const int gx = g % kGroupsX, gy = g / kGroupsX; return gx >= kGxMin && gx <= kGxMax && gy >= kGyMin && gy <= kGyMax; }
constexpr float kMaxSpread = 0.22f, kSpreadFull = 0.30f, kMudSpread = 0.34f, kMudHold = 1.5f;
constexpr float kTrayDwell = 4.0f, kTrayPersist = 0.75f, kTrayChallengePersist = 1.0f, kTrayMargin = 0.15f;
constexpr float kReplaceCooldown = 1.5f, kTrayMinDE = 0.07f, kMinSepCells = 3.0f, kSwatchTau = 0.4f, kTrayFadeSeconds = 0.35f;
constexpr float kColorWarmSeconds = 0.75f;

struct Rgb { float r = 0, g = 0, b = 0; };   // display-encoded sRGB, 0..1
struct Lab { float L = 0, a = 0, b = 0; };   // OKLab

inline float srgbDecode(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
inline float srgbEncode(float l) { l = std::min(1.f, std::max(0.f, l)); return l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.f / 2.4f) - 0.055f; }
inline const float* linearLut() {
	static const std::array<float, 256> t = [] { std::array<float, 256> a{}; for (int i = 0; i < 256; i++) a[i] = srgbDecode(float(i) / 255.f); return a; }();
	return t.data();
}
inline Lab toLab(const Rgb& c) {
	const float r = srgbDecode(c.r), g = srgbDecode(c.g), b = srgbDecode(c.b);
	const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
	const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
	const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
	return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s, 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s, 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}
inline float deltaE(const Lab& a, const Lab& b) { const float x = a.L - b.L, y = a.a - b.a, z = a.b - b.b; return std::sqrt(x * x + y * y + z * z); }

struct GroupStat { Rgb rep; Lab lab; float spread = 0.f; };
struct Tray {
	bool valid = false;
	uint32_t number = 0;        // shown as Cnn; stable while the slot keeps its selection
	int g = 0;                  // candidate group index (fixed region)
	Rgb rep; Lab lab;           // smoothed representative colour
	float spread = 0.f, born = 0.f, alpha = 0.f, badSince = -1.f;
	int gx() const { return g % kGroupsX; }
	int gy() const { return g / kGroupsX; }
	// Fixed region in display-normalised coordinates (visible area), and in grid-cell units.
	Rect displayRect() const { return {float(gx()) / kCols, float(gy()) / kRows, float(gx() + kGroupCols) / kCols, float(gy() + kGroupRows) / kRows}; }
};

enum class ColorState { Unavailable, Warming, Active };

class ColorCore {
public:
	ColorCore() { clearSelection(); }
	// ---- lifecycle ----
	uint32_t generation() const { return gen_; }
	void markDiscontinuity() { gen_++; clearSelection(); }          // media change, seek/loop wrap, stall, reactivation, mode switch
	void reseed() { gen_++; clearSelection(); }                     // RECONFIGURE inside the colour mode
	void markUnavailable() { if (available_) { gen_++; clearSelection(); } available_ = false; }
	void markAvailable() { if (!available_) { available_ = true; gen_++; clearSelection(); } }
	void resetAll() { clock_ = 0.f; counter_ = 0; stale_ = 0; available_ = true; gen_++; clearSelection(); }

	// ---- timeline ----
	void advance(float dt, bool flowing) {
		dt = std::min(std::max(dt, 0.f), kMaxStepSeconds);
		for (auto& t : tray_) if (t.valid) t.alpha = std::min(1.f, t.alpha + dt / kTrayFadeSeconds);
		if (!flowing || !available_) return;
		clock_ += dt; sinceAnalysis_ += dt;
	}
	bool analysisDue() const { return available_ && sinceAnalysis_ >= kAnalysisInterval - 1e-4f; }

	// One new decoded image (kAnW x kAnH RGB) tagged with the generation it was prepared for. Stale samples are rejected.
	bool submit(const uint8_t* rgb, uint32_t gen) {
		if (gen != gen_) { stale_++; return false; }
		if (!available_) return false;
		const float dt = std::min(sinceAnalysis_, 0.5f);
		sinceAnalysis_ = 0.f;
		computeStats(rgb);
		if (!seeded_ || (clock_ - lastSubmit_) > kStaleAnalysisSeconds) { seeded_ = true; seedClock_ = clock_; lastSubmit_ = clock_; return true; }
		lastSubmit_ = clock_;
		update(dt);
		return true;
	}

	// ---- results ----
	ColorState state() const { return !available_ ? ColorState::Unavailable : (!seeded_ || clock_ - seedClock_ < kColorWarmSeconds) ? ColorState::Warming : ColorState::Active; }
	float clock() const { return clock_; }
	float warmFade() const { return seeded_ ? std::min(1.f, (clock_ - seedClock_) / kColorWarmSeconds) : 0.f; }
	int trayCount() const { int n = 0; for (auto& t : tray_) n += t.valid ? 1 : 0; return n; }
	const Tray& tray(int i) const { return tray_[i]; }
	const GroupStat& stat(int g) const { return stat_[g]; }
	uint32_t trayNumbersIssued() const { return counter_; }
	uint32_t staleRejected() const { return stale_; }
	float score(int slot) const { return scoreAgainst(tray_[slot].g, slot); }
	// Priority order (best score first) written into out[kTrayMax]; returns the count of valid trays.
	int byPriority(int* out) const {
		int n = 0;
		for (int i = 0; i < kTrayMax; i++) if (tray_[i].valid) out[n++] = i;
		std::sort(out, out + n, [this](int a, int b) { const float sa = score(a), sb = score(b); return sa != sb ? sa > sb : tray_[a].number < tray_[b].number; });
		return n;
	}

	// Pure helper exposed for tests: stats of one 3 x 2 group from a 96 x 56 image.
	static GroupStat groupStat(const uint8_t* rgb, int gx, int gy) {
		const float* lut = linearLut();
		double lin[3] = {0, 0, 0}, enc[3] = {0, 0, 0}, sq = 0; int n = 0;
		for (int y = gy * kBlock; y < (gy + kGroupRows) * kBlock; y++) for (int x = gx * kBlock; x < (gx + kGroupCols) * kBlock; x++) {
			const uint8_t* p = rgb + (size_t(y) * kAnW + x) * 3;
			for (int k = 0; k < 3; k++) { lin[k] += lut[p[k]]; enc[k] += p[k]; sq += double(p[k]) * p[k]; }
			n++;
		}
		GroupStat s; const double inv = 1.0 / n;
		s.rep = {srgbEncode(float(lin[0] * inv)), srgbEncode(float(lin[1] * inv)), srgbEncode(float(lin[2] * inv))};
		const double m0 = enc[0] * inv / 255.0, m1 = enc[1] * inv / 255.0, m2 = enc[2] * inv / 255.0;
		const double ex2 = sq * inv / (3.0 * 255.0 * 255.0), var = ex2 - (m0 * m0 + m1 * m1 + m2 * m2) / 3.0;
		s.spread = float(std::sqrt(std::max(0.0, var)));
		s.lab = toLab(s.rep);
		return s;
	}

private:
	static float coherence(float spread) { return std::max(0.f, 1.f - spread / kSpreadFull); }
	static float centerDist(int a, int b) {
		const float dx = float(a % kGroupsX - b % kGroupsX), dy = float(a / kGroupsX - b / kGroupsX);
		return std::sqrt(dx * dx + dy * dy);
	}
	void clearSelection() {
		for (auto& t : tray_) t = Tray();
		for (int g = 0; g < kGroups; g++) { run_[g] = 0.f; miss_[g] = 0; stat_[g] = GroupStat(); }
		seeded_ = false; sinceAnalysis_ = 0.f; lastSubmit_ = clock_; seedClock_ = clock_; lastReplace_ = -1e9f;
	}
	void computeStats(const uint8_t* rgb) { for (int g = 0; g < kGroups; g++) stat_[g] = groupStat(rgb, g % kGroupsX, g / kGroupsX); }

	// Score of group g against the held trays other than `skip` (-1 = all). Higher is better.
	float scoreAgainst(int g, int skip) const {
		float minDE = 1e9f; bool any = false;
		for (int i = 0; i < kTrayMax; i++) if (i != skip && tray_[i].valid) { minDE = std::min(minDE, deltaE(stat_[g].lab, tray_[i].lab)); any = true; }
		const float coh = coherence(stat_[g].spread);
		return any ? 0.5f * coh + 0.5f * std::min(1.f, minDE / 0.20f) : coh;
	}
	bool feasible(int g, int skip) const {
		for (int i = 0; i < kTrayMax; i++) {
			if (i == skip || !tray_[i].valid) continue;
			if (centerDist(g, tray_[i].g) < kMinSepCells || deltaE(stat_[g].lab, tray_[i].lab) < kTrayMinDE) return false;
		}
		return true;
	}
	// Best eligible, persistent, feasible candidate (deterministic: ties go to the lowest index). -1 if none.
	int bestCandidate(int skip, float persist, int notNear) const {
		int best = -1; float bs = -1.f;
		for (int g = 0; g < kGroups; g++) {
			if (run_[g] < persist || stat_[g].spread > kMaxSpread || !feasible(g, skip)) continue;
			if (notNear >= 0 && centerDist(g, notNear) < kMinSepCells) continue;
			const float s = scoreAgainst(g, skip);
			if (s > bs + 1e-6f) { bs = s; best = g; }
		}
		return best;
	}
	void place(int slot, int g) {
		Tray& t = tray_[slot];
		t = Tray(); t.valid = true; t.number = ++counter_; t.g = g; t.rep = stat_[g].rep; t.lab = stat_[g].lab; t.spread = stat_[g].spread; t.born = clock_; t.alpha = 0.f;
	}
	void update(float dt) {
		for (int g = 0; g < kGroups; g++) {
			if (groupAllowed(g) && stat_[g].spread <= kMaxSpread) { run_[g] += dt; miss_[g] = 0; } else if (++miss_[g] > 1) run_[g] = 0.f;
		}
		const float a = 1.f - std::exp(-dt / kSwatchTau);
		for (auto& t : tray_) {
			if (!t.valid) continue;
			const GroupStat& s = stat_[t.g];
			t.rep.r += (s.rep.r - t.rep.r) * a; t.rep.g += (s.rep.g - t.rep.g) * a; t.rep.b += (s.rep.b - t.rep.b) * a;
			t.lab = toLab(t.rep); t.spread = s.spread;
			if (s.spread > kMudSpread) { if (t.badSince < 0.f) t.badSince = clock_; } else t.badSince = -1.f;
		}
		// drops: mud region, or two trays that converged on the same colour (only after their dwell)
		for (int i = 0; i < kTrayMax; i++) {
			Tray& t = tray_[i];
			if (t.valid && clock_ - t.born >= kTrayDwell && t.badSince >= 0.f && clock_ - t.badSince >= kMudHold) t = Tray();
		}
		for (int i = 0; i < kTrayMax; i++) for (int j = i + 1; j < kTrayMax; j++) {
			if (!tray_[i].valid || !tray_[j].valid) continue;
			if (clock_ - tray_[i].born < kTrayDwell || clock_ - tray_[j].born < kTrayDwell) continue;
			if (deltaE(tray_[i].lab, tray_[j].lab) < kTrayMinDE * 0.6f) { const int drop = scoreAgainst(tray_[i].g, i) >= scoreAgainst(tray_[j].g, j) ? j : i; tray_[drop] = Tray(); }
		}
		// replacement: a persistent, clearly better candidate may replace the weakest held tray that has served its dwell
		if (clock_ - lastReplace_ >= kReplaceCooldown) {
			int order[kTrayMax], n = 0;
			for (int i = 0; i < kTrayMax; i++) if (tray_[i].valid && clock_ - tray_[i].born >= kTrayDwell) order[n++] = i;
			std::sort(order, order + n, [this](int x, int y) { const float sx = scoreAgainst(tray_[x].g, x), sy = scoreAgainst(tray_[y].g, y); return sx != sy ? sx < sy : x < y; });
			for (int k = 0; k < n; k++) {
				const int slot = order[k];
				const int c = bestCandidate(slot, kTrayChallengePersist, tray_[slot].g);
				if (c >= 0 && scoreAgainst(c, slot) > scoreAgainst(tray_[slot].g, slot) + kTrayMargin) { place(slot, c); lastReplace_ = clock_; break; }
			}
		}
		// fill an empty slot with the best candidate
		for (int i = 0; i < kTrayMax; i++) {
			if (tray_[i].valid) continue;
			const int c = bestCandidate(-1, kTrayPersist, -1);
			if (c >= 0) place(i, c);
			break;
		}
	}

	Tray tray_[kTrayMax];
	GroupStat stat_[kGroups];
	float run_[kGroups]; int miss_[kGroups];
	uint32_t gen_ = 0, counter_ = 0, stale_ = 0;
	bool available_ = true, seeded_ = false;
	float clock_ = 0.f, sinceAnalysis_ = 0.f, lastSubmit_ = 0.f, seedClock_ = 0.f, lastReplace_ = -1e9f;
};

// ---- tray layout (pure) ----------------------------------------------------------------------------------------------
// A vertical stack of three equal cards at one of the four stable anchors, inside the safe area. A card = live crop (the
// same aspect as a 3 x 2 cell region, so the crop is never stretched) + an equal-size flat swatch + a caption line.
struct TrayCard { Rect panel, crop, swatch; float captionY = 0.f; };
struct TrayStack { TrayCard card[kTrayMax]; Rect panel; };
inline float trayCropAspect(float W, float H) { return (kGroupCols * W / kCols) / (kGroupRows * H / kRows); }
inline TrayStack trayStack(int anchor, float W, float H) {
	const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	const float cw = std::floor(W * 0.13f), ch = std::floor(cw / trayCropAspect(W, H)), sw = std::floor(cw * 0.22f), gap = 6.f, cap = 14.f, between = 12.f;
	const float cardW = cw + gap + sw, pitch = ch + cap + between, stackH = pitch * kTrayMax - between;
	const bool right = (anchor == TopRight || anchor == BottomRight), top = (anchor == TopRight || anchor == TopLeft);
	const float x = right ? W - mx - cardW : mx, y0 = top ? my + 6.f : H - my - stackH;
	TrayStack S;
	for (int k = 0; k < kTrayMax; k++) {
		const float y = y0 + k * pitch;
		TrayCard& c = S.card[k];
		c.crop = {x, y, x + cw, y + ch}; c.swatch = {x + cw + gap, y, x + cw + gap + sw, y + ch};
		c.captionY = y + ch + 11.f; c.panel = {x - 4.f, y - 4.f, x + cardW + 4.f, y + ch + cap + 2.f};
	}
	S.panel = {x - 4.f, y0 - 4.f, x + cardW + 4.f, y0 + stackH + 2.f};
	return S;
}
// Which cards would cover a source region of an equal or higher priority (index k = card position; prio[k] = priority rank,
// 0 = best). Hidden cards are hidden rather than shrunk. Returns the number hidden; hide[k] is filled.
inline int trayConflicts(int anchor, const Rect* regionPx, const int* prio, int n, float W, float H, bool* hide) {
	const TrayStack S = trayStack(anchor, W, H);
	int hidden = 0;
	for (int k = 0; k < n && k < kTrayMax; k++) {
		hide[k] = false;
		for (int j = 0; j < n; j++) if (prio[j] <= prio[k] && intersects(S.card[k].panel, padded(regionPx[j], 8.f))) { hide[k] = true; break; }
		hidden += hide[k] ? 1 : 0;
	}
	return hidden;
}
// Anchor with hysteresis: keep `prev` unless it hides a tray AND another anchor hides strictly fewer, and `canSwitch`.
inline int chooseTrayAnchor(int prev, const Rect* regionPx, const int* prio, int n, float W, float H, bool canSwitch) {
	bool hide[kTrayMax];
	const int cur = trayConflicts(prev, regionPx, prio, n, W, H, hide);
	if (cur == 0 || !canSwitch) return prev;
	static const int order[kAnchorCount] = {TopRight, TopLeft, BottomRight, BottomLeft};
	int best = prev, bestH = cur;
	for (int a : order) { if (a == prev) continue; const int h = trayConflicts(a, regionPx, prio, n, W, H, hide); if (h < bestH) { bestH = h; best = a; } }
	return best;
}

} // namespace natlas
