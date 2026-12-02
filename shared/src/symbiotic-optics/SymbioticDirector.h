#pragma once
// SymbioticDirector - the scene-owned state of Symbiotic Optics: which of the two compositions is active, the
// visitor's two controls per mode, the quality tier, and the composition built from them. Quality never
// overwrites a control. No GL, no HUD types.
#include "SymbioticModes.h"

namespace symbio {

constexpr int kModes = 2;
constexpr int kDials = 2;
constexpr int kTiers = 3; // 0 original, 1 balanced, 2 aggressive
enum Mode : int { BasicMirror = 0, MechanicalIris = 1 };

struct DialSpec {
	const char* label;
	int detents;
};

class Director {
public:
	static constexpr uint32_t kDefaultSeed = 20261130u;

	static int wrap(int m) { return ((m % kModes) + kModes) % kModes; }
	static const char* modeId(int m) { return wrap(m) == BasicMirror ? "basic_mirror" : "mechanical_iris"; }
	static const char* modeTitle(int m) { return wrap(m) == BasicMirror ? "BASIC MIRROR" : "MECHANICAL IRIS"; }
	static DialSpec dialSpec(int m, int d) {
		static const DialSpec k[kModes][kDials] = {
			{{"LAYOUT", kMirrorLayouts}, {"OVERLAY OPACITY", 11}},
			{{"SYMMETRY", 4}, {"APERTURE TRAVEL", 11}}};
		return k[wrap(m)][d ? 1 : 0];
	}

	Director() { resetDials(); reseed(kDefaultSeed); }

	int mode() const { return mode_; }
	int tier() const { return tier_; }
	uint32_t seed() const { return seed_; }
	static bool modeHasQualityPaths(int m) { return wrap(m) == MechanicalIris; } // the mirror's work is already minimal
	static int satellitesFor(int tier) { return tier == 0 ? 2 : tier == 1 ? 1 : 0; }

	// Only the mirror's opacity can be inapplicable (it needs the overlay layout).
	bool dialApplicable(int m, int d) const { return !(wrap(m) == BasicMirror && d == 1 && dial(BasicMirror, 0) != int(MirrorLayout::FlipXOverlay)); }
	int dial(int m, int d) const { return dials_[size_t(wrap(m))][size_t(d ? 1 : 0)]; }
	// Clamped to the control's range. Live.
	void setDial(int m, int d, int index) {
		m = wrap(m);
		d = d ? 1 : 0;
		dials_[size_t(m)][size_t(d)] = std::clamp(index, 0, dialSpec(m, d).detents - 1);
		apply();
	}

	// The control's value as the HUD shows it.
	std::string valueText(int m, int d) const {
		const int i = dial(m, d);
		if (wrap(m) == BasicMirror) {
			static const char* n[kMirrorLayouts] = {"X", "Y", "XY", "FLIP X OVERLAY"};
			return d == 0 ? std::string(n[i]) : fmt("%d %%", i * 10);
		}
		return d == 0 ? fmt("%d", kIrisOrders[size_t(i)]) : fmt("%d %%", i * 10);
	}

	void setMode(int m) { mode_ = wrap(m); } // each composition keeps its own state and controls
	void setTier(int t) { tier_ = std::clamp(t, 0, kTiers - 1); apply(); }

	// Curated reseed: a new deterministic iris layout. The mirror has no layout of its own; see curatedMirrorStep().
	void reseed(uint32_t seed) {
		seed_ = seed;
		apply();
		iris.seed(seed);
	}
	void curatedMirrorStep() {
		static const int presets[5][2] = {{0, 5}, {2, 5}, {1, 5}, {3, 5}, {3, 3}};
		curated_ = (curated_ + 1) % 5;
		dials_[BasicMirror] = {{presets[curated_][0], presets[curated_][1]}};
		apply();
	}
	void resetDials() {
		dials_ = {{{{0, 5}}, {{2, 7}}}}; // Mirror X / 50 %; order 6 / 70 %
		curated_ = 0;
		apply();
	}

	void update(float dt) {
		if (mode_ == MechanicalIris) iris.update(dt); // the mirror is static geometry over live video
	}

	void emit(Frame& f) const {
		f.clear();
		if (mode_ == BasicMirror) mirror.emit(f);
		else iris.emit(f);
	}

	void describe(Schematic& s) const {
		if (mode_ == BasicMirror) mirror.describe(s);
		else iris.describe(s);
	}

	// Things currently composited in the active mode (mirror copies, apertures).
	int itemCount() const { return mode_ == BasicMirror ? mirror.copyCount() : iris.visibleApertures(); }

	MirrorMode mirror;
	IrisMode iris;

private:
	void apply() {
		mirror.layout = MirrorLayout(dial(BasicMirror, 0));
		mirror.overlayOpacity = float(dial(BasicMirror, 1)) / 10.f;
		iris.requestedOrder = kIrisOrders[size_t(dial(MechanicalIris, 0))];
		iris.travel = float(dial(MechanicalIris, 1)) / 10.f;
		iris.satellites = satellitesFor(tier_);
	}

	std::array<std::array<int, kDials>, kModes> dials_{};
	int mode_ = BasicMirror, tier_ = 0, curated_ = 0;
	uint32_t seed_ = kDefaultSeed;
};

} // namespace symbio
