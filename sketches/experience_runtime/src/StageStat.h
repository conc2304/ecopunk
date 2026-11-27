#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace scenecolorsampling {

// Bounded per-stage timing (ms) with p50/p95 over the most recent kRing samples. Diagnostic only.
struct StageStat {
	static constexpr uint32_t kRing = 256;
	double total = 0.0, max = 0.0;
	uint64_t n = 0;
	std::array<float, kRing> ring{};
	void add(double ms) { total += ms; max = std::max(max, ms); ring[n % kRing] = static_cast<float>(ms); ++n; }
	double mean() const { return n ? total / double(n) : 0.0; }
	double pct(double p) const {
		const uint32_t m = static_cast<uint32_t>(std::min<uint64_t>(n, kRing));
		if (m == 0) return 0.0;
		std::array<float, kRing> tmp = ring;
		std::sort(tmp.begin(), tmp.begin() + m);
		return tmp[std::min<uint32_t>(m - 1, static_cast<uint32_t>(p * m))];
	}
};

} // namespace scenecolorsampling
