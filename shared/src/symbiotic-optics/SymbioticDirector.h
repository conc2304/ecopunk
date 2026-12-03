#pragma once
// SymbioticDirector - the scene-owned state of Symbiotic Optics: which of the two compositions is active, the
// visitor's two controls per mode, the quality tier, and the composition built from them. Quality never
// overwrites a control. No GL, no HUD types.
#include "SymbioticModes.h"
#include "SymbioticLattice.h"
#include "SymbioticHinge.h"
#include "SymbioticStrata.h"

namespace symbio {

constexpr int kModes = 5;
constexpr int kDials = 2;
constexpr int kTiers = 3; // 0 original, 1 balanced, 2 aggressive
enum Mode : int { BasicMirror = 0, MechanicalIris = 1, SymmetryLattice = 2, ReflectionHinge = 3, ReflectionStrata = 4 };

struct DialSpec {
	const char* label;
	int detents;
};

class Director {
public:
	static constexpr uint32_t kDefaultSeed = 20261130u;

	static int wrap(int m) { return ((m % kModes) + kModes) % kModes; }
	static const char* modeId(int m) {
		static const char* k[kModes] = {"basic_mirror", "mechanical_iris", "symmetry_lattice", "reflection_hinge", "reflection_strata"};
		return k[wrap(m)];
	}
	static const char* modeTitle(int m) {
		static const char* k[kModes] = {"BASIC MIRROR", "MECHANICAL IRIS", "SYMMETRY LATTICE", "REFLECTION HINGE", "REFLECTION STRATA"};
		return k[wrap(m)];
	}
	static DialSpec dialSpec(int m, int d) {
		static const DialSpec k[kModes][kDials] = {
			{{"LAYOUT", kMirrorLayouts}, {"OVERLAY OPACITY", 11}},
			{{"SYMMETRY", 4}, {"APERTURE TRAVEL", 11}},
			{{"DENSITY", LatticeMode::kDensities}, {"EVOLVE", LatticeMode::kRates}},
			{{"AXES", 2}, {"DRIFT", HingeMode::kRates}},
			{{"ORIENT", 3}, {"BANDS", StrataMode::kCaps}}};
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
		if (wrap(m) == MechanicalIris) return d == 0 ? fmt("%d", kIrisOrders[size_t(i)]) : fmt("%d %%", i * 10);
		auto rateText = [](int idx) { const int h = (idx + 1) * 25; return fmt("%d.%02dX", h / 100, h % 100); };
		switch (wrap(m)) {
			case SymmetryLattice: {
				static const char* n[LatticeMode::kDensities] = {"SPARSE 4X3", "MEDIUM 6X4", "DENSE 8X6"};
				return d == 0 ? std::string(n[i]) : rateText(i);
			}
			case ReflectionHinge: return d == 0 ? std::string(i ? "TWO" : "ONE") : rateText(i);
			default: {
				static const char* n[3] = {"HORIZONTAL", "VERTICAL", "ALTERNATING"};
				return d == 0 ? std::string(n[i]) : fmt("MAX %d", StrataMode::kMinCap + i);
			}
		}
	}

	void setMode(int m) { mode_ = wrap(m); } // each composition keeps its own state and controls
	void setTier(int t) { tier_ = std::clamp(t, 0, kTiers - 1); apply(); }

	// Curated reseed: a new deterministic iris layout. The mirror has no layout of its own; see curatedMirrorStep().
	void reseed(uint32_t seed) {
		seed_ = seed;
		apply();
		iris.seed(seed);
		lattice.seed(seed);
		hinge.seed(seed);
		strata.seed(seed);
	}
	void curatedMirrorStep() {
		static const int presets[5][2] = {{0, 5}, {2, 5}, {1, 5}, {3, 5}, {3, 3}};
		curated_ = (curated_ + 1) % 5;
		dials_[BasicMirror] = {{presets[curated_][0], presets[curated_][1]}};
		apply();
	}
	void resetDials() {
		// Mirror X / 50 %; order 6 / 70 %; lattice medium / 1.0x; hinge one / 1.0x; strata horizontal / 8 bands
		dials_ = {{{{0, 5}}, {{2, 7}}, {{1, 3}}, {{0, 3}}, {{0, 5}}}};
		curated_ = 0;
		apply();
	}

	void update(float dt) {
		switch (mode_) { // the mirror is static geometry over live video
			case MechanicalIris: iris.update(dt); break;
			case SymmetryLattice: lattice.update(dt); break;
			case ReflectionHinge: hinge.update(dt); break;
			case ReflectionStrata: strata.update(dt); break;
			default: break;
		}
	}

	void emit(Frame& f) const {
		f.clear();
		switch (mode_) {
			case BasicMirror: mirror.emit(f); break;
			case MechanicalIris: iris.emit(f); break;
			case SymmetryLattice: lattice.emit(f); break;
			case ReflectionHinge: hinge.emit(f); break;
			default: strata.emit(f); break;
		}
	}

	void describe(Schematic& s) const {
		switch (mode_) {
			case BasicMirror: mirror.describe(s); break;
			case MechanicalIris: iris.describe(s); break;
			case SymmetryLattice: lattice.describe(s); break;
			case ReflectionHinge: hinge.describe(s); break;
			default: strata.describe(s); break;
		}
	}

	// Things currently composited in the active mode (mirror copies, apertures).
	int itemCount() const {
		switch (mode_) {
			case BasicMirror: return mirror.copyCount();
			case MechanicalIris: return iris.visibleApertures();
			case SymmetryLattice: return lattice.cells();
			case ReflectionHinge: return hinge.activeAxes();
			default: return strata.n;
		}
	}

	MirrorMode mirror;
	IrisMode iris;
	LatticeMode lattice;
	HingeMode hinge;
	StrataMode strata;

private:
	void apply() {
		mirror.layout = MirrorLayout(dial(BasicMirror, 0));
		mirror.overlayOpacity = float(dial(BasicMirror, 1)) / 10.f;
		iris.requestedOrder = kIrisOrders[size_t(dial(MechanicalIris, 0))];
		iris.travel = float(dial(MechanicalIris, 1)) / 10.f;
		iris.satellites = satellitesFor(tier_);
		lattice.setDensity(dial(SymmetryLattice, 0));
		lattice.setRate(LatticeMode::rateFor(dial(SymmetryLattice, 1)));
		hinge.setAxes(dial(ReflectionHinge, 0) + 1);
		hinge.setRate(HingeMode::rateFor(dial(ReflectionHinge, 1)));
		strata.setOrientation(dial(ReflectionStrata, 0));
		strata.setCap(StrataMode::kMinCap + dial(ReflectionStrata, 1));
	}

	std::array<std::array<int, kDials>, kModes> dials_{};
	int mode_ = BasicMirror, tier_ = 0, curated_ = 0;
	uint32_t seed_ = kDefaultSeed;
};

} // namespace symbio
