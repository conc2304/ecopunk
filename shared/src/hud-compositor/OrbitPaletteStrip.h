#pragma once

// ============================================================================
// OrbitPaletteStrip.h - OF-free binning of the RAW palette history onto the Orbit time axis.
// The horizontal geometry is the RAW AVG row's SegmentedHistoryGeometry, so every row shares one axis.
//   binning        samples sharing a bin: colour = linear-light mean over the samples using the slot,
//                  coverage = mean over the bin's valid samples
//   interpolation  (display only) a column with no valid sample, bounded by valid columns on both sides,
//                  is interpolated; a dominant slot fades from / to zero coverage when only one side uses it.
//                  A vibrant slot's unused run bounded by used columns on both sides is also filled.
//                  Nothing is extended before the first or after the last measurement.
// ============================================================================

#include "../hud-runtime/PaletteHistorySnapshot.h"
#include "SegmentedHistory.h"

#include <algorithm>
#include <array>

namespace hudpresent {

struct OrbitPaletteColumn {
	bool valid = false;        // measured or interpolated
	bool interpolated = false;
	scenepalette::Slots dominant {}; // linear light
	scenepalette::Slots vibrant {};
};

// The "Now" breakdown: the palette of the newest sample, and only while that sample is the frame in the
// thumbnail (same timestamp). Never interpolated or held: invalid after a gap or at a new generation.
struct OrbitNow {
	bool valid = false;
	scenepalette::Slots dominant {}; // slot order, as stacked in the history
	scenepalette::Slots vibrant {};
	float other = 0.0f; // 1 - sum(dominant coverage)
};

inline OrbitNow orbitNow(const scenepalette::PaletteHistorySnapshot& snap, double frameTime) {
	OrbitNow now;
	const size_t n = std::min<size_t>(snap.count, scenepalette::kCapacity);
	if (n == 0 || !snap.history[n - 1].valid || snap.history[n - 1].t != frameTime) return now;
	now.valid = true;
	now.dominant = snap.history[n - 1].dominant;
	now.vibrant = snap.history[n - 1].vibrant;
	float covered = 0.0f;
	for (const scenepalette::Entry& e : now.dominant) covered += e.used ? e.coverage : 0.0f;
	now.other = std::max(0.0f, 1.0f - covered);
	return now;
}

class OrbitPaletteStrip {
public:
	void clear() { count_ = 0; }
	size_t count() const { return count_; }
	const OrbitPaletteColumn& column(size_t i) const { return col_[i]; }

	void build(const scenepalette::PaletteHistorySnapshot& snap, const SegmentedHistoryGeometry& axis) {
		count_ = axis.count();
		std::array<int, kHistoryMaxSegments> n {};
		std::array<std::array<int, scenepalette::kSlots>, kHistoryMaxSegments> nDom {}, nVib {};
		for (size_t i = 0; i < count_; ++i) col_[i] = OrbitPaletteColumn {};
		const size_t samples = std::min<size_t>(snap.count, scenepalette::kCapacity);
		for (size_t k = 0; k < samples; ++k) {
			const scenepalette::Sample& s = snap.history[k];
			if (!s.valid) continue;
			const long long sl = axis.slotOf(s.t);
			if (sl < 0) continue;
			const size_t i = size_t(sl);
			n[i]++;
			for (size_t j = 0; j < scenepalette::kSlots; ++j) {
				add(col_[i].dominant[j], s.dominant[j], nDom[i][j]);
				add(col_[i].vibrant[j], s.vibrant[j], nVib[i][j]);
			}
		}
		for (size_t i = 0; i < count_; ++i) {
			if (n[i] == 0) continue;
			col_[i].valid = true;
			for (size_t j = 0; j < scenepalette::kSlots; ++j) {
				finish(col_[i].dominant[j], nDom[i][j], n[i]);
				finish(col_[i].vibrant[j], nVib[i][j], n[i]);
			}
		}
		// whole columns
		size_t prev = count_;
		for (size_t i = 0; i < count_; ++i) {
			if (!col_[i].valid) continue;
			if (prev < count_) {
				for (size_t k = prev + 1; k < i; ++k) {
					const float u = float(k - prev) / float(i - prev);
					col_[k].valid = col_[k].interpolated = true;
					for (size_t j = 0; j < scenepalette::kSlots; ++j) {
						col_[k].dominant[j] = mix(col_[prev].dominant[j], col_[i].dominant[j], u);
						col_[k].vibrant[j] = mix(col_[prev].vibrant[j], col_[i].vibrant[j], u);
					}
				}
			}
			prev = i;
		}
		// vibrant slot dropouts (equal-height display: an empty cell between two accents reads as a gap)
		for (size_t j = 0; j < scenepalette::kSlots; ++j) {
			size_t last = count_;
			for (size_t i = 0; i < count_; ++i) {
				if (!col_[i].valid || col_[i].interpolated || !col_[i].vibrant[j].used) continue; // measured anchors only
				if (last < count_)
					for (size_t k = last + 1; k < i; ++k)
						col_[k].vibrant[j] = mix(col_[last].vibrant[j], col_[i].vibrant[j], float(k - last) / float(i - last));
				last = i;
			}
		}
	}

private:
	static void add(scenepalette::Entry& acc, const scenepalette::Entry& e, int& used) {
		if (!e.used) return;
		acc.r += e.r; acc.g += e.g; acc.b += e.b; acc.coverage += e.coverage;
		++used;
	}
	static void finish(scenepalette::Entry& e, int used, int samples) {
		if (used == 0) return;
		e.used = true;
		e.r /= float(used); e.g /= float(used); e.b /= float(used);
		e.coverage /= float(samples);
	}
	static scenepalette::Entry mix(const scenepalette::Entry& a, const scenepalette::Entry& b, float u) {
		if (!a.used && !b.used) return {};
		const scenepalette::Entry& ca = a.used ? a : b;
		const scenepalette::Entry& cb = b.used ? b : a;
		auto f = [u](float x, float y) { return x + (y - x) * u; };
		return { true, f(ca.r, cb.r), f(ca.g, cb.g), f(ca.b, cb.b), f(a.used ? a.coverage : 0.0f, b.used ? b.coverage : 0.0f) };
	}
	std::array<OrbitPaletteColumn, kHistoryMaxSegments> col_ {};
	size_t count_ = 0;
};

} // namespace hudpresent
