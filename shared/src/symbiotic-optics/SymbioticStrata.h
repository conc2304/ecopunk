#pragma once
// Reflection Strata: the viewport partitioned into contiguous axis-aligned bands of unequal thickness. Each band
// samples the same globally positioned video through a GLOBAL reflection (Identity / FlipX / FlipY / FlipXY) -
// the source is never stretched into a strip. Boundaries are a normalised ordered list with exact endpoints 0 and
// 1; one coordinated operation (drift / split / merge / reorient / axis change) runs at a time, eased over elapsed
// time, with seeded selection. No offsets. No GL, no HUD types beyond Schematic.
#include "SymbioticModes.h"
#include "SymbioticReflect.h"

#include <array>

namespace symbio {

struct StrataMode {
	static constexpr int kMaxBands = 16, kMinCap = 3, kCaps = kMaxBands - kMinCap + 1;
	static constexpr float kMinThick = 0.045f; // normalised, except for an intentionally growing / vanishing band
	enum Orient { Horizontal = 0, Vertical = 1, Alternating = 2 };
	enum Phase { Dwell = 0, Drift, Split, Merge, Flip, AxisChange };
	static const char* phaseName(int p) {
		static const char* n[6] = {"DWELL", "DRIFT", "SPLIT", "MERGE", "FLIP", "AXIS"};
		return n[std::clamp(p, 0, 5)];
	}

	int orientSetting = Horizontal;
	int cap = 8;
	int axis = 0; // 0: bands stacked along y (horizontal strips); 1: side by side along x
	int n = 3;
	std::array<float, kMaxBands + 1> b{};
	std::array<uint8_t, kMaxBands> orient{};
	Rng rng{1};
	float clock = 0.f, dwellLeft = 5.f;

	struct Op {
		int kind = Dwell;
		float t = 0.f, dur = 1.f;
		std::array<float, kMaxBands + 1> from{}, to{};
		int band = -1, boundary = -1, stage = 0;
		bool removeBelowBoundary = false; // merge: which boundary is removed at the end
	} op;
	bool mood = false; // false sparse, true dense
	int moodTarget = 3, settled = 0, eventsSinceAxis = 0, rebuilds = 0, eventsDone = 0;

	StrataMode() { seed(1); }

	int phase() const { return op.kind; }
	float thickness(int i) const { return b[size_t(i + 1)] - b[size_t(i)]; }

	// ------------------------------------------------------------------------------------------ construction
	void randomPartition(int count, int firstOrient) {
		n = std::clamp(count, 2, std::min(cap, kMaxBands));
		std::array<float, kMaxBands> w{};
		float sum = 0.f;
		for (int i = 0; i < n; ++i) { w[size_t(i)] = rng.range(0.55f, 1.7f); sum += w[size_t(i)]; }
		// scale to leave every band >= kMinThick*1.5
		const float floorT = kMinThick * 1.5f, spare = 1.f - floorT * float(n);
		b[0] = 0.f;
		float acc = 0.f;
		for (int i = 0; i < n; ++i) {
			acc += floorT + spare * w[size_t(i)] / sum;
			b[size_t(i + 1)] = acc;
		}
		b[size_t(n)] = 1.f;
		orient[0] = uint8_t(firstOrient & 3);
		for (int i = 1; i < n; ++i) orient[size_t(i)] = rng.below(10) < 4 ? orient[size_t(i - 1)] : uint8_t((orient[size_t(i - 1)] + 1 + rng.below(3)) & 3);
		bool allSame = true;
		for (int i = 1; i < n; ++i) allSame = allSame && orient[size_t(i)] == orient[0];
		if (allSame && n >= 2) orient[size_t(n - 1)] = uint8_t((orient[0] + 1 + rng.below(3)) & 3);
	}
	void newMood(bool dense) {
		mood = dense;
		settled = 0;
		const int c = std::min(cap, kMaxBands);
		moodTarget = dense ? std::clamp(int(std::lround(rng.range(float(std::min(5, c)), float(c)))), 2, c) : std::clamp(2 + rng.below(3), 2, c);
	}
	void seed(uint32_t s) {
		rng = Rng(s ^ 0x57A7Au);
		clock = 0.f;
		axis = orientSetting == Vertical ? 1 : 0;
		rebuildFresh();
	}
	void rebuildFresh() {
		op = Op{};
		randomPartition(2 + rng.below(3), rng.below(4));
		newMood(false);
		moodTarget = std::min(n, cap);
		dwellLeft = rng.range(5.f, 8.f);
		eventsSinceAxis = 0;
		++rebuilds;
	}

	// ------------------------------------------------------------------------------------------ requested settings
	void setOrientation(int o) {
		o = std::clamp(o, 0, 2);
		if (o == orientSetting) return;
		orientSetting = o;
		const int want = o == Vertical ? 1 : o == Horizontal ? 0 : axis;
		if (want != axis) {
			finishOp();
			axis = want;
			rebuildFresh();
		}
	}
	void setCap(int c) {
		c = std::clamp(c, kMinCap, kMaxBands);
		if (c == cap) return;
		cap = c;
		if (n > cap) { finishOp(); enforceCap(); }
		if (moodTarget > cap) moodTarget = cap;
	}
	// Immediately drop the thinnest bands (into the thicker neighbour's orientation) until count <= cap.
	void enforceCap() {
		while (n > cap && n > 2) {
			int k = 0;
			for (int i = 1; i < n; ++i) if (thickness(i) < thickness(k)) k = i;
			removeBand(k, k > 0 && (k == n - 1 || thickness(k - 1) >= thickness(k + 1)) ? k - 1 : k + 1);
		}
		dwellLeft = std::max(dwellLeft, 1.f);
	}
	// Remove band k; `absorb` (a neighbour) takes its space and keeps its own orientation.
	void removeBand(int k, int absorb) {
		const int removeBoundary = absorb < k ? k : k + 1; // the shared boundary between k and absorb
		for (int i = removeBoundary; i < n; ++i) b[size_t(i)] = b[size_t(i + 1)];
		for (int i = k; i < n - 1; ++i) orient[size_t(i)] = orient[size_t(i + 1)];
		--n;
		b[0] = 0.f;
		b[size_t(n)] = 1.f;
		// boundaries around the removed band collapse onto its neighbour: re-establish exact endpoints
		for (int i = 1; i < n; ++i) b[size_t(i)] = std::clamp(b[size_t(i)], b[size_t(i - 1)], 1.f);
	}

	// ------------------------------------------------------------------------------------------ events
	bool splittable(int i) const { return thickness(i) >= kMinThick * 2.4f; }
	void startOp(int kind, float dur) { op.kind = kind; op.t = 0.f; op.dur = dur; op.from = b; op.to = b; }

	void beginEvent() {
		++eventsDone;
		const int c = std::min(cap, kMaxBands);
		if (n == moodTarget || (n < moodTarget && n >= c)) { if (++settled >= 2) newMood(!mood); }
		const bool wantMore = n < moodTarget && n < c, wantFewer = n > moodTarget && n > 2;
		int widest = 0;
		for (int i = 1; i < n; ++i) if (thickness(i) > thickness(widest)) widest = i;
		const bool canSplit = n < c && splittable(widest);
		struct W { int kind; int weight; } choices[6] = {
			{Split, wantMore && canSplit ? 6 : 0}, {Merge, wantFewer ? 6 : 0}, {Drift, 3}, {Flip, 2},
			{AxisChange, (orientSetting == Alternating && eventsSinceAxis >= 4) ? 5 : 0}, {Dwell, 0}};
		int total = 0;
		for (const W& w : choices) total += w.weight;
		int pick = rng.below(total), kind = Drift;
		for (const W& w : choices) { if (pick < w.weight) { kind = w.kind; break; } pick -= w.weight; }
		switch (kind) {
			case Split: beginSplit(widest); return;
			case Merge: beginMerge(); return;
			case Flip: beginFlip(); return;
			case AxisChange: beginAxis(); return;
			default: if (beginDrift()) return; beginFlip(); return;
		}
	}
	bool beginDrift() {
		for (int tries = 0; tries < 6; ++tries) {
			const int i = 1 + rng.below(n - 1 > 0 ? n - 1 : 1);
			if (i >= n) continue;
			const float lo = b[size_t(i - 1)] + kMinThick * 1.2f, hi = b[size_t(i + 1)] - kMinThick * 1.2f;
			if (hi - lo < 0.03f) continue;
			const float to = rng.range(lo, hi);
			if (std::fabs(to - b[size_t(i)]) < 0.03f) continue;
			startOp(Drift, rng.range(2.f, 5.f));
			op.boundary = i;
			op.to[size_t(i)] = to;
			return true;
		}
		return false;
	}
	void beginSplit(int k) {
		const bool fromTop = rng.below(2) == 0;
		const float th = thickness(k), lo = std::max(0.28f, kMinThick * 1.2f / th), hi = std::min(0.72f, 1.f - kMinThick * 1.2f / th);
		const float frac = rng.range(lo, std::max(lo, hi));
		// insert a zero-thickness band that inherits the parent's orientation
		const int newBand = fromTop ? k : k + 1;
		const float edge = fromTop ? b[size_t(k)] : b[size_t(k + 1)];
		for (int i = n; i > newBand; --i) orient[size_t(i)] = orient[size_t(i - 1)];
		orient[size_t(newBand)] = orient[size_t(k)]; // inherits the parent's orientation
		const int boundary = k + 1; // new boundary index
		for (int i = n + 1; i > boundary; --i) b[size_t(i)] = b[size_t(i - 1)];
		b[size_t(boundary)] = edge;
		++n;
		startOp(Split, rng.range(2.5f, 5.f));
		op.band = newBand;
		op.boundary = boundary;
		op.to[size_t(boundary)] = fromTop ? edge + th * frac : edge - th * frac;
	}
	void beginMerge() {
		// prefer a pair that already agrees; the removed band is the thinner of the pair
		int best = -1;
		for (int pass = 0; pass < 2 && best < 0; ++pass)
			for (int i = 0; i + 1 < n; ++i)
				if ((pass == 1 || orient[size_t(i)] == orient[size_t(i + 1)]) && (best < 0 || std::min(thickness(i), thickness(i + 1)) < std::min(thickness(best), thickness(best + 1)))) best = i;
		if (best < 0) { beginFlip(); return; }
		const int gone = thickness(best) <= thickness(best + 1) ? best : best + 1, keep = gone == best ? best + 1 : best;
		orient[size_t(gone)] = orient[size_t(keep)]; // resolve to a common orientation first
		startOp(Merge, rng.range(2.5f, 5.f));
		op.band = gone;
		if (keep > gone) { op.boundary = gone + 1; op.to[size_t(gone + 1)] = b[size_t(gone)]; op.removeBelowBoundary = true; }
		else { op.boundary = gone; op.to[size_t(gone)] = b[size_t(gone + 1)]; op.removeBelowBoundary = false; }
	}
	void beginFlip() {
		// A deliberate reflection change; prefer joining a neighbour (coherent group), else a fresh state.
		const int k = rng.below(n);
		int o = orient[size_t(k)];
		const int nb = k > 0 && (k == n - 1 || rng.below(2)) ? orient[size_t(k - 1)] : (k + 1 < n ? orient[size_t(k + 1)] : orient[size_t(k)]);
		o = (nb != o && rng.below(3) != 0) ? nb : (o + 1 + rng.below(3)) & 3;
		orient[size_t(k)] = uint8_t(o);
		startOp(Flip, 1.2f);
		op.band = k;
	}
	void beginAxis() {
		startOp(AxisChange, 2.0f);
		op.stage = 0;
		for (int i = 1; i < n; ++i) op.to[size_t(i)] = 1.f;
	}

	void finishOp() {
		if (op.kind == Dwell) return;
		const int kind = op.kind;
		if (kind == AxisChange && op.stage == 0) {
			beginAxisExpand();
			op.t = op.dur; // snap this stage to its end
		}
		b = op.to;
		b[0] = 0.f;
		b[size_t(n)] = 1.f;
		if (kind == Merge) {
			const int k = op.band, absorb = op.removeBelowBoundary ? k + 1 : k - 1;
			removeBand(k, absorb);
		}
		if (kind == AxisChange) eventsSinceAxis = 0; else ++eventsSinceAxis;
		op = Op{};
		dwellLeft = rng.range(5.f, 12.f);
	}
	void beginAxisExpand() {
		const int survivor = orient[size_t(n - 1)];
		axis ^= 1;
		const int count = std::clamp(2 + rng.below(3), 2, std::min(cap, kMaxBands));
		StrataMode scratch;
		scratch.cap = cap;
		scratch.rng = rng;
		scratch.randomPartition(count, survivor);
		rng = scratch.rng;
		n = scratch.n;
		orient = scratch.orient;
		orient[0] = uint8_t(survivor);
		startOp(AxisChange, 2.0f);
		op.stage = 1;
		op.to = scratch.b;
		b.fill(0.f);
		for (int i = 1; i <= n; ++i) b[size_t(i)] = 1.f; // everything zero-thickness at the far edge; band 0 fills
		op.from = b;
		b[size_t(n)] = 1.f;
	}

	void update(float dt) {
		clock += dt;
		if (op.kind == Dwell) {
			dwellLeft -= dt;
			if (dwellLeft <= 0.f) beginEvent();
			return;
		}
		op.t += dt;
		const float e = smooth(op.t / op.dur);
		for (int i = 1; i < n; ++i) b[size_t(i)] = op.from[size_t(i)] + (op.to[size_t(i)] - op.from[size_t(i)]) * e;
		b[0] = 0.f;
		b[size_t(n)] = 1.f;
		if (op.t < op.dur) return;
		if (op.kind == AxisChange && op.stage == 0) { beginAxisExpand(); return; }
		finishOp();
	}

	// ------------------------------------------------------------------------------------------ reporting
	// Fraction of adjacent pairs with identical orientation (committed state).
	float synchronisation() const {
		if (n < 2) return 1.f;
		int same = 0;
		for (int i = 0; i + 1 < n; ++i) same += orient[size_t(i)] == orient[size_t(i + 1)];
		return float(same) / float(n - 1);
	}

	void emit(Frame& f) const {
		for (int i = 0; i < n; ++i) {
			if (thickness(i) <= 1e-6f) continue;
			const Affine map = globalReflection(orient[size_t(i)]);
			if (axis == 0) f.rect(0.f, b[size_t(i)], kAspect, b[size_t(i + 1)], map, {1.f});
			else f.rect(b[size_t(i)] * kAspect, 0.f, b[size_t(i + 1)] * kAspect, 1.f, map, {1.f});
		}
	}

	void describe(Schematic& s) const {
		int count[kOrientations] = {};
		for (int i = 0; i < n; ++i) ++count[orient[size_t(i)] & 3];
		s.begin(fmt("STRATA %d  ", n) + (axis == 0 ? "HORIZONTAL" : "VERTICAL"),
			std::string(phaseName(op.kind)) + fmt("  SYNC %d%% ", int(std::lround(100.f * synchronisation()))) + fmt("I%d X%d", count[0], count[1]) + fmt(" Y%d XY%d", count[2], count[3]));
		for (int i = 0; i < n; ++i) {
			const float t = thickness(i);
			if (t <= 1e-4f) continue;
			const int o = orient[size_t(i)] & 3;
			const float x0 = axis == 0 ? 0.f : b[size_t(i)] * kAspect, x1 = axis == 0 ? kAspect : b[size_t(i + 1)] * kAspect;
			const float y0 = axis == 0 ? b[size_t(i)] : 0.f, y1 = axis == 0 ? b[size_t(i + 1)] : 1.f;
			s.box('F', o == 0 ? Schematic::Primary : Schematic::Muted, 0.25f + 0.12f * float(o), x0 + 0.004f, y0 + 0.004f, x1 - 0.004f, y1 - 0.004f);
			const float span = axis == 0 ? (y1 - y0) : (x1 - x0), size = std::min(span * 0.7f, 0.32f);
			if (size >= 0.07f) cornerGlyph(s, o, (x0 + x1) * 0.5f - size * 0.5f, (y0 + y1) * 0.5f - size * 0.5f, size, Schematic::Accent, 1.f);
		}
	}
};

} // namespace symbio
