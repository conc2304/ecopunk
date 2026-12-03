#pragma once

// BlobCalibrationScore — the scoring half of Blob detector calibration, a C++ port of tools/blob-calibration/blobcal.py
// (summarise, score, confidence). Python stays the authority for the offline ingest; shared/src/test/
// blob_calibration_score_tests.cpp compares this port with Python's numbers on recorded runner output, and
// BlobCalibrationScore.h must change together with CALIBRATION_VERSION there.
//
// OpenFrameworks-free; uses nlohmann::json only to read the corpus reference (tools/blob-calibration/reference).

#include "BlobCalibrationMeter.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace blobcal {

namespace detail {
inline std::vector<double> ranks(const std::vector<double> & v) {
	std::vector<size_t> idx(v.size());
	for (size_t i = 0; i < idx.size(); i++) idx[i] = i;
	std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return v[a] < v[b]; });
	std::vector<double> r(v.size(), 0.0);
	size_t i = 0;
	while (i < v.size()) {
		size_t j = i;
		while (j + 1 < v.size() && v[idx[j + 1]] == v[idx[i]]) j++;
		for (size_t k = i; k <= j; k++) r[idx[k]] = (i + j) / 2.0;
		i = j + 1;
	}
	return r;
}
} // namespace detail

// Rank correlation; 0 when either series is constant (no information).
inline double spearman(const std::vector<double> & x, const std::vector<double> & y) {
	const size_t n = std::min(x.size(), y.size());
	if (n < 3) return 0.0;
	std::vector<double> rx = detail::ranks(std::vector<double>(x.begin(), x.begin() + n));
	std::vector<double> ry = detail::ranks(std::vector<double>(y.begin(), y.begin() + n));
	double mx = 0, my = 0;
	for (size_t i = 0; i < n; i++) { mx += rx[i]; my += ry[i]; }
	mx /= n; my /= n;
	double sx = 0, sy = 0, sxy = 0;
	for (size_t i = 0; i < n; i++) {
		sx += (rx[i] - mx) * (rx[i] - mx);
		sy += (ry[i] - my) * (ry[i] - my);
		sxy += (rx[i] - mx) * (ry[i] - my);
	}
	sx = std::sqrt(sx);
	sy = std::sqrt(sy);
	if (sx == 0 || sy == 0) return 0.0;
	return sxy / (sx * sy);
}

struct Summary {
	double tracksP50 = 0, tracksP95 = 0, occupancyP50 = 0, lifetimeP50 = 0, birthsPerMinute = 0, longestZeroRunS = 0;
	double trackCountFlicker = 0, zeroTrackFraction = 0, atMaxBlobsFraction = 0;
	double rhoTracks = 0, rhoOccupancy = 0, trackingRho = 0, missedBusy = 0;
};

// maxBins: use only the first maxBins series bins (a windowed live run has one unfinished bin at the end); -1 = all.
inline Summary summarise(const Metrics & m, const std::vector<double> & activityRaw, int maxBins = -1) {
	Summary s;
	s.tracksP50 = m.activeTracksPerTick.p50;
	s.tracksP95 = m.activeTracksPerTick.p95;
	s.occupancyP50 = m.unionOccupancyFraction.p50;
	s.lifetimeP50 = m.trackLifetimeSeconds.p50;
	s.birthsPerMinute = m.birthsPerMinute;
	s.longestZeroRunS = m.longestZeroTrackRunSeconds;
	s.trackCountFlicker = m.meanAbsTrackCountDeltaPerTick;
	s.zeroTrackFraction = m.zeroTrackTickFraction;
	s.atMaxBlobsFraction = m.fractionAnalyzedAtMaxBlobs;
	size_t n = std::min(activityRaw.size(), m.seriesTracks.size());
	if (maxBins >= 0) n = std::min(n, static_cast<size_t>(maxBins));
	const std::vector<double> a(activityRaw.begin(), activityRaw.begin() + n);
	const std::vector<double> tr(m.seriesTracks.begin(), m.seriesTracks.begin() + n);
	const std::vector<double> oc(m.seriesOccupancy.begin(), m.seriesOccupancy.begin() + n);
	s.rhoTracks = spearman(a, tr);
	s.rhoOccupancy = spearman(a, oc);
	s.trackingRho = (s.rhoTracks + s.rhoOccupancy) / 2.0;
	// Of the bins where the clip is busier than its own median, how many have no tracks at all?
	if (n > 0) {
		const double med = quantile(a, 0.5);
		size_t busy = 0, missed = 0;
		for (size_t i = 0; i < n; i++) {
			if (a[i] > med) {
				busy++;
				if (tr[i] <= 0.0) missed++;
			}
		}
		s.missedBusy = busy ? static_cast<double>(missed) / busy : 0.0;
	}
	return s;
}

struct Envelope {
	struct Band { double lo = 0, hi = 0, median = 0; };
	std::map<std::string, Band> band;
	double rhoCap = 0, rhoP25 = 0, missedBusyP90 = 0;
	bool valid = false;

	// corpus-reference.json: { "envelope": { "band": {name: {lo,hi,median}}, "trackingRho": {cap,p25}, "missedBusy": {p90} } }
	bool load(const nlohmann::json & doc) {
		valid = false;
		if (!doc.is_object() || !doc.contains("envelope")) return false;
		const nlohmann::json & e = doc["envelope"];
		if (!e.contains("band") || !e.contains("trackingRho") || !e.contains("missedBusy")) return false;
		band.clear();
		for (auto it = e["band"].begin(); it != e["band"].end(); ++it) {
			Band b;
			b.lo = it.value().value("lo", 0.0);
			b.hi = it.value().value("hi", 0.0);
			b.median = it.value().value("median", 0.0);
			band[it.key()] = b;
		}
		rhoCap = e["trackingRho"].value("cap", 0.0);
		rhoP25 = e["trackingRho"].value("p25", 0.0);
		missedBusyP90 = e["missedBusy"].value("p90", 0.0);
		valid = !band.empty();
		return valid;
	}
};

struct Score {
	double total = 0;
	std::map<std::string, double> excess; // > 0: that aspect is outside what the reference corpus shows
	bool dead() const { auto it = excess.find("dead"); return it != excess.end() && it->second > 0; }
	// Nothing outside the corpus: "acceptable", the search stops here.
	bool inRange() const {
		for (const auto & kv : excess) if (kv.second > 0) return false;
		return true;
	}
};

inline Score score(const Summary & s, const Envelope & env) {
	struct B { const char * name; double w; double value; };
	const B bands[] = {
		{ "tracksP50", 1.0, s.tracksP50 }, { "tracksP95", 0.7, s.tracksP95 }, { "occupancyP50", 1.0, s.occupancyP50 },
		{ "lifetimeP50", 1.0, s.lifetimeP50 }, { "birthsPerMinute", 1.0, s.birthsPerMinute },
		{ "longestZeroRunS", 0.7, s.longestZeroRunS }, { "trackCountFlicker", 0.7, s.trackCountFlicker },
	};
	constexpr double kWContent = 3.0, kWMissedBusy = 2.0, kWSaturation = 0.3, kWDead = 5.0;
	Score out;
	for (const B & b : bands) {
		auto it = env.band.find(b.name);
		if (it == env.band.end()) continue;
		const double width = std::max(it->second.hi - it->second.lo, 1e-9);
		const double ex = std::max({ 0.0, it->second.lo - b.value, b.value - it->second.hi }) / width;
		out.excess[b.name] = ex;
		out.total += b.w * std::min(ex, 5.0);
	}
	out.total += kWContent * std::max(0.0, env.rhoCap - s.trackingRho);
	out.excess["trackingRho"] = std::max(0.0, env.rhoP25 - s.trackingRho);
	out.total += kWMissedBusy * s.missedBusy;
	out.excess["missedBusy"] = std::max(0.0, s.missedBusy - env.missedBusyP90);
	out.total += kWSaturation * s.atMaxBlobsFraction;
	const double dead = s.tracksP95 <= 0.0 ? 1.0 : 0.0;
	out.total += kWDead * dead;
	out.excess["dead"] = dead;
	return out;
}

// Informational, like Python's: "high" = nothing outside what the reference corpus shows.
inline const char * confidence(const Score & s) {
	if (s.dead()) return "low";
	int outside = 0;
	double worst = 0;
	for (const auto & kv : s.excess) {
		if (kv.second > 0) { outside++; worst = std::max(worst, kv.second); }
	}
	if (outside == 0) return "high";
	return (outside <= 2 && worst <= 0.25) ? "medium" : "low";
}

} // namespace blobcal
