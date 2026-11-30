#pragma once

// ============================================================================
// PaletteHistory.h - ExperienceRuntime's palette measurement for the Orbit palette stacks.
// OF-free, header-only. Works from the predominant::Histogram already built for each CPU RAW sample.
//
//   Dominant  up to four buckets: take the most populated unclaimed colour bin, absorb every unclaimed
//             bin within kRadius2 (squared distance in 8-level encoded RGB steps), repeat. What is
//             left is "Other". A bucket under kMinCoverage is not reported.
//   Vibrant   same grouping over the saturated pixels only, ranked by summed vibrant weight; a seed bin
//             must pass the existing vibrant qualification (>= 1% of the frame).
//   Slots     each new bucket takes the slot whose previous colour is closest (within kMatchDistance,
//             encoded RGB); otherwise a free slot. A slot stays reserved for kHoldSamples samples after
//             its colour disappears. Matched colours are smoothed in linear light; coverage is not.
//             A gap or a new generation drops all slot memory.
// ============================================================================

#include "PredominantColor.h"
#include "../../../shared/src/hud-runtime/PaletteHistorySnapshot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace palette {

constexpr int kRadius2 = 3;            // up to one step in every channel
constexpr float kMinCoverage = 0.01f;
constexpr float kMatchDistance = 0.25f;
constexpr int kHoldSamples = 4;        // 2 s at 2 Hz
constexpr float kSmoothing = 0.4f;     // same as predominant::Tuning::emaAlpha

inline int binDistance2(int a, int b) {
	const int dr = a / 64 - b / 64, dg = (a / 8) % 8 - (b / 8) % 8, db = a % 8 - b % 8;
	return dr * dr + dg * dg + db * db;
}

// Rank-ordered buckets (index 0 = strongest). `vibrant` selects the saturated-pixel accumulators.
inline scenepalette::Slots extract(const predominant::Histogram& h, bool vibrant, int radius2 = kRadius2) {
	scenepalette::Slots out {};
	if (h.n == 0) return out;
	const uint32_t minSeed = vibrant ? predominant::vibrantMinPopulation(h.n, predominant::Tuning {}) : 1u;
	std::array<bool, predominant::kBins> claimed {};
	size_t found = 0;
	while (found < scenepalette::kSlots) {
		int seed = -1;
		double best = 0.0;
		for (int b = 0; b < predominant::kBins; ++b) {
			if (claimed[b]) continue;
			if (vibrant && h.vcount[b] < minSeed) continue;
			const double score = vibrant ? h.vw[b] : double(h.count[b]);
			if (score > best) { best = score; seed = b; }
		}
		if (seed < 0) break;
		double r = 0, g = 0, b = 0, weight = 0;
		uint32_t pixels = 0;
		for (int k = 0; k < predominant::kBins; ++k) {
			if (claimed[k] || binDistance2(seed, k) > radius2) continue;
			const uint32_t n = vibrant ? h.vcount[k] : h.count[k];
			if (n == 0) continue;
			claimed[k] = true;
			pixels += n;
			r += vibrant ? h.vr[k] : h.sr[k];
			g += vibrant ? h.vg[k] : h.sg[k];
			b += vibrant ? h.vb[k] : h.sb[k];
			weight += vibrant ? h.vw[k] : double(n);
		}
		const float coverage = float(pixels) / float(h.n);
		if (coverage < kMinCoverage || weight <= 0.0) continue; // its bins stay claimed (they count as Other)
		out[found++] = { true, float(r / weight), float(g / weight), float(b / weight), coverage };
	}
	return out;
}

// Turns rank-ordered buckets into stable vertical slots.
class SlotTracker {
public:
	void reset() { *this = SlotTracker {}; }
	scenepalette::Slots step(const scenepalette::Slots& ranked) {
		scenepalette::Slots out {};
		std::array<bool, scenepalette::kSlots> placed {}, taken {};
		// 1. closest (previous colour, new bucket) pairs first
		for (;;) {
			size_t bi = 0, bs = 0;
			float best = kMatchDistance;
			bool any = false;
			for (size_t i = 0; i < scenepalette::kSlots; ++i) {
				if (!ranked[i].used || placed[i]) continue;
				for (size_t s = 0; s < scenepalette::kSlots; ++s) {
					if (!held_[s] || taken[s]) continue;
					const float d = distance(ranked[i], memory_[s]);
					if (d < best) { best = d; bi = i; bs = s; any = true; }
				}
			}
			if (!any) break;
			scenepalette::Entry e = ranked[bi];
			const scenepalette::Entry& p = memory_[bs];
			e.r = p.r + kSmoothing * (e.r - p.r);
			e.g = p.g + kSmoothing * (e.g - p.g);
			e.b = p.b + kSmoothing * (e.b - p.b);
			out[bs] = e;
			placed[bi] = taken[bs] = true;
		}
		// 2. new colours: a free slot, else the reserved slot that has been missing longest
		for (size_t i = 0; i < scenepalette::kSlots; ++i) {
			if (!ranked[i].used || placed[i]) continue;
			int slot = -1;
			for (size_t s = 0; s < scenepalette::kSlots && slot < 0; ++s)
				if (!held_[s] && !taken[s]) slot = int(s);
			if (slot < 0)
				for (size_t s = 0; s < scenepalette::kSlots; ++s)
					if (!taken[s] && (slot < 0 || missing_[s] > missing_[size_t(slot)])) slot = int(s);
			if (slot < 0) break;
			out[size_t(slot)] = ranked[i];
			placed[i] = taken[size_t(slot)] = true;
		}
		// 3. remember / age
		for (size_t s = 0; s < scenepalette::kSlots; ++s) {
			if (taken[s]) { memory_[s] = out[s]; held_[s] = true; missing_[s] = 0; }
			else if (held_[s] && ++missing_[s] > kHoldSamples) held_[s] = false;
		}
		return out;
	}

private:
	static float distance(const scenepalette::Entry& a, const scenepalette::Entry& b) {
		const float dr = predominant::encode(a.r) - predominant::encode(b.r);
		const float dg = predominant::encode(a.g) - predominant::encode(b.g);
		const float db = predominant::encode(a.b) - predominant::encode(b.b);
		return std::sqrt(dr * dr + dg * dg + db * db);
	}
	scenepalette::Slots memory_ {};
	std::array<bool, scenepalette::kSlots> held_ {};
	std::array<int, scenepalette::kSlots> missing_ {};
};

// The bounded history plus its immutable-snapshot publisher.
class History {
public:
	// A new generation keeps the history (like the colour series) and forgets the slot memory.
	void beginGeneration() { dom_.reset(); vib_.reset(); }
	void push(double t, uint64_t generation, const predominant::Histogram& h) {
		scenepalette::Sample s;
		s.t = t;
		s.valid = true;
		s.dominant = dom_.step(extract(h, false));
		s.vibrant = vib_.step(extract(h, true));
		store(s, generation);
	}
	void pushGap(double t, uint64_t generation) {
		dom_.reset();
		vib_.reset();
		scenepalette::Sample s;
		s.t = t;
		store(s, generation);
	}
	// Null until the first sample; rebuilt only when the history changed.
	std::shared_ptr<const scenepalette::PaletteHistorySnapshot> publish() {
		if (count_ == 0) return nullptr;
		if (current_ && current_->revision == revision_) return current_;
		auto snap = std::make_shared<scenepalette::PaletteHistorySnapshot>();
		snap->revision = revision_;
		snap->generation = generation_;
		snap->count = static_cast<uint32_t>(count_);
		const size_t start = (head_ + scenepalette::kCapacity - count_) % scenepalette::kCapacity;
		for (size_t i = 0; i < count_; ++i) snap->history[i] = ring_[(start + i) % scenepalette::kCapacity];
		current_ = std::move(snap);
		return current_;
	}

private:
	void store(const scenepalette::Sample& s, uint64_t generation) {
		ring_[head_] = s;
		head_ = (head_ + 1) % scenepalette::kCapacity;
		if (count_ < scenepalette::kCapacity) ++count_;
		generation_ = generation;
		++revision_;
	}
	SlotTracker dom_, vib_;
	std::array<scenepalette::Sample, scenepalette::kCapacity> ring_ {};
	size_t head_ = 0, count_ = 0;
	uint64_t revision_ = 0, generation_ = 0;
	std::shared_ptr<const scenepalette::PaletteHistorySnapshot> current_;
};

} // namespace palette
