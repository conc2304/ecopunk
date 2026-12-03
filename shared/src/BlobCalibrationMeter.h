#pragma once

// BlobCalibrationMeter — the per-clip behaviour metrics of Blob detector calibration.
//
// One implementation serves both users, so they cannot drift apart:
//   * sketches/blob-calibration-runner (offline replay, fixed 60 Hz ticks) feeds it tick by tick;
//   * the runtime's on-device calibration (BlobCalibrator) feeds it live frames through advance(), which holds the
//     latest state across a fixed 1/renderFps tick clock, so a Pi that renders at 30 fps measures the same way as
//     the 60 fps replay the scoring thresholds were built from.
//
// OpenFrameworks-free and header-only. Scoring lives in BlobCalibrationScore.h.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace blobcal {

struct Rect {
	// float, like ofRectangle: the cell boundaries are computed in float so a replay and a live run agree exactly.
	float x = 0, y = 0, w = 0, h = 0;
};

struct Quantiles {
	double p05 = 0, p25 = 0, p50 = 0, p75 = 0, p95 = 0, mean = 0;
};

inline double quantile(std::vector<double> v, double q) {
	if (v.empty()) return 0.0;
	std::sort(v.begin(), v.end());
	double pos = q * (v.size() - 1);
	size_t lo = static_cast<size_t>(std::floor(pos));
	size_t hi = std::min(v.size() - 1, lo + 1);
	return v[lo] + (v[hi] - v[lo]) * (pos - lo);
}

inline Quantiles quantiles(const std::vector<double> & v) {
	Quantiles q;
	q.p05 = quantile(v, 0.05);
	q.p25 = quantile(v, 0.25);
	q.p50 = quantile(v, 0.50);
	q.p75 = quantile(v, 0.75);
	q.p95 = quantile(v, 0.95);
	double sum = 0;
	for (double x : v) sum += x;
	q.mean = v.empty() ? 0.0 : sum / v.size();
	return q;
}

struct Metrics {
	long long ticks = 0;
	long long analyzedFrames = 0;
	Quantiles detectionsPerAnalyzedFrame, activeTracksPerTick, unionOccupancyFraction, centroidSpread, trackLifetimeSeconds, detectorMs;
	double quadrantOccupancyMean[4] = { 0, 0, 0, 0 };
	long long tracksCompleted = 0;
	double birthsPerMinute = 0, deathsPerMinute = 0, zeroTrackTickFraction = 0, longestZeroTrackRunSeconds = 0;
	double meanAbsTrackCountDeltaPerTick = 0, fractionAnalyzedAtMaxBlobs = 0;
	// Per-0.1 s series, aligned with the clip-activity sidecar's raw[] bins (bin k spans [k*0.1,(k+1)*0.1) of clip time).
	double seriesStepSeconds = 0.1;
	std::vector<double> seriesTracks, seriesOccupancy, seriesDetections;
};

class Meter {
public:
	static constexpr int kGridW = 32, kGridH = 18;

	// durationSeconds: the stretch of clip time being measured (sizes the series); renderFps: the tick clock.
	void begin(double durationSeconds, double renderFps) {
		*this = Meter();
		renderFps_ = renderFps;
		nBins_ = static_cast<int>(std::ceil(durationSeconds * 10.0)) + 1;
		binTracks_.assign(nBins_, 0.0);
		binOcc_.assign(nBins_, 0.0);
		binDet_.assign(nBins_, 0.0);
		binN_.assign(nBins_, 0);
		binDetN_.assign(nBins_, 0);
	}

	int binFor(double binTimeSeconds) const {
		return std::max(0, std::min(nBins_ - 1, static_cast<int>(std::floor(binTimeSeconds * 10.0))));
	}

	// The detector ran its pipeline this update (call before tick for the same update).
	void analyzed(double binTimeSeconds, size_t detectionCount, int maxBlobs, double processingMs) {
		const int bin = binFor(binTimeSeconds);
		binDet_[bin] += static_cast<double>(detectionCount);
		binDetN_[bin]++;
		analyzed_++;
		detCounts_.push_back(static_cast<double>(detectionCount));
		detMs_.push_back(processingMs);
		if (static_cast<int>(detectionCount) >= maxBlobs) atMax_++;
	}

	// One tick of the fixed-rate model. ids/bounds: the tracker's active regions, bounds normalised [0,1].
	void tick(double binTimeSeconds, const std::vector<int> & regionIds, const std::vector<Rect> & bounds) {
		const int bin = binFor(binTimeSeconds);
		const long long gTick = ticks_;
		std::set<int> ids(regionIds.begin(), regionIds.end());
		bool cells[kGridH][kGridW] = {};
		std::vector<std::pair<double, double>> centers;
		for (const Rect & b : bounds) {
			centers.emplace_back(b.x + b.w * 0.5, b.y + b.h * 0.5);
			int x0 = std::max(0, static_cast<int>(std::floor(b.x * kGridW)));
			int x1 = std::min(kGridW - 1, static_cast<int>(std::ceil((b.x + b.w) * kGridW)) - 1);
			int y0 = std::max(0, static_cast<int>(std::floor(b.y * kGridH)));
			int y1 = std::min(kGridH - 1, static_cast<int>(std::ceil((b.y + b.h) * kGridH)) - 1);
			for (int y = y0; y <= y1; y++)
				for (int x = x0; x <= x1; x++) cells[y][x] = true;
		}
		int covered = 0, q[4] = { 0, 0, 0, 0 };
		for (int y = 0; y < kGridH; y++)
			for (int x = 0; x < kGridW; x++)
				if (cells[y][x]) { covered++; q[(y >= kGridH / 2) * 2 + (x >= kGridW / 2)]++; }
		const double occ = static_cast<double>(covered) / (kGridW * kGridH);
		occupancy_.push_back(occ);
		for (int k = 0; k < 4; k++) quadOcc_[k].push_back(static_cast<double>(q[k]) / (kGridW * kGridH / 4));
		trackCounts_.push_back(static_cast<double>(bounds.size()));
		binTracks_[bin] += static_cast<double>(bounds.size());
		binOcc_[bin] += occ;
		binN_[bin]++;

		if (centers.size() >= 2) {
			double mx = 0, my = 0;
			for (auto & c : centers) { mx += c.first; my += c.second; }
			mx /= centers.size(); my /= centers.size();
			double var = 0;
			for (auto & c : centers) var += (c.first - mx) * (c.first - mx) + (c.second - my) * (c.second - my);
			centroidSpread_.push_back(std::sqrt(var / centers.size()));
		}
		if (bounds.empty()) { zeroTicks_++; curZeroRun_++; longestZeroRun_ = std::max(longestZeroRun_, curZeroRun_); }
		else curZeroRun_ = 0;
		if (prevCount_ >= 0) absDeltaSum_ += std::abs(static_cast<int>(bounds.size()) - prevCount_);
		prevCount_ = static_cast<int>(bounds.size());

		for (int id : ids) {
			auto it = live_.find(id);
			if (it == live_.end()) { live_[id] = { gTick, gTick }; births_++; }
			else it->second.second = gTick;
		}
		for (int id : prevIds_) {
			if (!ids.count(id)) {
				lifetimes_.push_back((live_[id].second - live_[id].first + 1) / renderFps_);
				live_.erase(id);
				deaths_++;
			}
		}
		prevIds_ = ids;
		ticks_++;
	}

	// Live feeding: advance the fixed tick clock by the real frame time, holding this state across the ticks that
	// elapsed (a hitch holds for at most kMaxTicksPerAdvance ticks, so one long frame cannot dominate the window).
	void advance(double realDt, double binTimeSeconds, const std::vector<int> & regionIds, const std::vector<Rect> & bounds) {
		const double tickDt = 1.0 / renderFps_;
		acc_ += realDt;
		int n = 0;
		while (acc_ >= tickDt - 1e-9 && n < kMaxTicksPerAdvance) {
			acc_ -= tickDt;
			tick(binTimeSeconds, regionIds, bounds);
			n++;
		}
		if (acc_ > tickDt) acc_ = 0.0;
	}

	long long ticks() const { return ticks_; }
	double lastOccupancy() const { return occupancy_.empty() ? 0.0 : occupancy_.back(); }

	Metrics finish() const {
		std::map<int, std::pair<long long, long long>> live = live_;
		std::vector<double> lifetimes = lifetimes_;
		for (auto & kv : live) lifetimes.push_back((kv.second.second - kv.second.first + 1) / renderFps_);
		const double minutes = ticks_ / renderFps_ / 60.0;
		Metrics m;
		m.ticks = ticks_;
		m.analyzedFrames = analyzed_;
		m.detectionsPerAnalyzedFrame = quantiles(detCounts_);
		m.activeTracksPerTick = quantiles(trackCounts_);
		m.unionOccupancyFraction = quantiles(occupancy_);
		for (int k = 0; k < 4; k++) {
			double sum = 0;
			for (double x : quadOcc_[k]) sum += x;
			m.quadrantOccupancyMean[k] = quadOcc_[k].empty() ? 0.0 : sum / quadOcc_[k].size();
		}
		m.centroidSpread = quantiles(centroidSpread_);
		m.trackLifetimeSeconds = quantiles(lifetimes);
		m.tracksCompleted = static_cast<long long>(lifetimes.size());
		m.birthsPerMinute = minutes > 0 ? births_ / minutes : 0.0;
		m.deathsPerMinute = minutes > 0 ? deaths_ / minutes : 0.0;
		m.zeroTrackTickFraction = ticks_ ? static_cast<double>(zeroTicks_) / ticks_ : 0.0;
		m.longestZeroTrackRunSeconds = longestZeroRun_ / renderFps_;
		m.meanAbsTrackCountDeltaPerTick = ticks_ > 1 ? absDeltaSum_ / (ticks_ - 1) : 0.0;
		m.fractionAnalyzedAtMaxBlobs = analyzed_ ? static_cast<double>(atMax_) / analyzed_ : 0.0;
		m.detectorMs = quantiles(detMs_);
		for (int k = 0; k < nBins_; k++) {
			m.seriesTracks.push_back(binN_[k] ? std::round(binTracks_[k] / binN_[k] * 1000.0) / 1000.0 : 0.0);
			m.seriesOccupancy.push_back(binN_[k] ? std::round(binOcc_[k] / binN_[k] * 1000.0) / 1000.0 : 0.0);
			m.seriesDetections.push_back(binDetN_[k] ? std::round(binDet_[k] / binDetN_[k] * 1000.0) / 1000.0 : 0.0);
		}
		return m;
	}

private:
	static constexpr int kMaxTicksPerAdvance = 6;

	double renderFps_ = 60.0;
	int nBins_ = 1;
	double acc_ = 0.0;
	std::vector<double> detCounts_, trackCounts_, occupancy_, quadOcc_[4], centroidSpread_, detMs_, lifetimes_;
	std::map<int, std::pair<long long, long long>> live_; // id -> first, last tick
	long long births_ = 0, deaths_ = 0, zeroTicks_ = 0, atMax_ = 0, analyzed_ = 0, ticks_ = 0;
	long long curZeroRun_ = 0, longestZeroRun_ = 0;
	double absDeltaSum_ = 0;
	int prevCount_ = -1;
	std::set<int> prevIds_;
	std::vector<double> binTracks_, binOcc_, binDet_;
	std::vector<int> binN_, binDetN_;
};

} // namespace blobcal
