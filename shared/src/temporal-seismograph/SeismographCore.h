#pragma once
// SeismographCore - pure, OpenFrameworks-free logic of the Temporal Seismograph scene.
// Shared by the standalone sketch, the production scene adapter (via SeismographEngine.h) and the bare-compiler
// unit tests (sketches/experience_runtime/test/temporal_seismograph_tests.cpp).
//
// CLOCK DEFINITION (one clock for everything, incl. labels): "active time" = the sum of the per-update dt
// (each capped at kMaxStepSeconds) over updates in which valid media was FLOWING (fresh decoded frames arriving).
// It stops while media is unavailable/stalled, and a long stall advances it by at most kMaxStepSeconds. Every
// history column, analysis sample and event carries an active-time timestamp; every displayed age is
// (clock - timestamp). Nothing is invented for stalled periods: bounded policy = AT MOST ONE column per update,
// no catch-up, the column is stamped with the real clock, so ages stay truthful when cadence slips.
//
// History: fixed circular column buffer of `columns` slots (GPU texture holds the pixels; this class holds
// bookkeeping + timestamps). Never a ring of video frames.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace tseis {

constexpr int kMaxColumns = 512;
constexpr int kRegions = 4;
constexpr int kAnW = 96, kAnH = 54;
constexpr int kTraceCap = 384;   // timestamped samples per region (>= 12 s at 10 Hz plus headroom for 24 s at 8 Hz)
constexpr int kEventCap = 48;
constexpr float kMaxStepSeconds = 0.25f;

// ---- modes and the two HUD parameters ------------------------------------------------------------------------
// MODE changes the sampling path + curtain layout; SAMPLE (position of the gate in the source) and TIME (history
// window) are the two selector rows. None of them resets history: the record is continuous across mode, parameter,
// media change and loop (only the analysis baseline is re-taken, see Core::markDiscontinuity).
enum class Mode { Line = 0, Zigzag, Horizontal, Dual, Radial };
constexpr int kModeCount = 5;
inline const char* modeId(int m) {
	static const char* v[kModeCount] = {"line", "zigzag", "horizontal", "dual-fall", "radial"};
	return v[((m % kModeCount) + kModeCount) % kModeCount];
}
inline const char* modeLabel(int m) {
	static const char* v[kModeCount] = {"LINE", "ZIGZAG", "HORIZONTAL", "DUAL FALL", "RADIAL"};
	return v[((m % kModeCount) + kModeCount) % kModeCount];
}
constexpr int kAxisSteps = 3;
constexpr float kSampleFrac[kAxisSteps] = {0.50f, 0.68f, 0.32f}; // index 0 = shipped default
constexpr float kWindowSeconds[kAxisSteps] = {12.f, 24.f, 6.f};
inline const char* sampleLabel(Mode m, int i) {
	static const char* v[kAxisSteps] = {"CENTER", "RIGHT", "LEFT"};
	static const char* h[kAxisSteps] = {"MIDDLE", "BOTTOM", "TOP"}; // Horizontal: gate row at 50% / 68% / 32% of the source height
	return (m == Mode::Horizontal ? h : v)[((i % kAxisSteps) + kAxisSteps) % kAxisSteps];
}
inline const char* timeLabel(int i) {
	static const char* v[kAxisSteps] = {"12S", "24S", "6S"};
	return v[((i % kAxisSteps) + kAxisSteps) % kAxisSteps];
}
inline int wrapStep(int v, int delta) { return ((v + delta) % kAxisSteps + kAxisSteps) % kAxisSteps; }

// ---- activity mapping (documented, fixed, bounded) ----------------------------------------------------------
// raw = mean |luma_t - luma_{t-1}| over the region, luma in 0..1. Compression noise floor is subtracted, and
// kFullScale (a 8% mean luma change per analysis step) maps to 1.0. Linear and clamped; NOT per-window
// normalised, so still footage stays near 0. Measures visual change, not physical speed or optical flow.
constexpr float kNoiseFloor = 0.004f;
constexpr float kFullScale = 0.08f;
constexpr float kAttackTau = 0.12f;   // seconds (time-based smoothing)
constexpr float kReleaseTau = 0.50f;
constexpr float kEventHigh = 0.55f;   // smoothed region activity that fires an event
constexpr float kEventLow = 0.30f;    // must fall below this to re-arm (hysteresis)
constexpr float kEventCooldown = 1.5f;
constexpr int kEventWarmupDiffs = 3;  // diffs needed after a reset before events can fire (baseline rejected)
constexpr float kStaleAnalysisSeconds = 1.0f; // gap between analysis images beyond which the diff is not trusted

inline float mapActivity(float meanAbsLumaDiff) {
	return std::min(1.f, std::max(0.f, (meanAbsLumaDiff - kNoiseFloor) / (kFullScale - kNoiseFloor)));
}

// Downsample an interleaved 8-bit image (channels 1, 3 or 4) to kAnW x kAnH luma using a 2x2 tap per cell.
inline void downsampleLuma(const uint8_t* px, int w, int h, int channels, uint8_t* out) {
	for (int y = 0; y < kAnH; y++) {
		for (int x = 0; x < kAnW; x++) {
			int acc = 0;
			for (int ty = 0; ty < 2; ty++) {
				for (int tx = 0; tx < 2; tx++) {
					int sx = std::min(w - 1, int((x + 0.25f + 0.5f * tx) * w / kAnW));
					int sy = std::min(h - 1, int((y + 0.25f + 0.5f * ty) * h / kAnH));
					const uint8_t* p = px + (size_t(sy) * w + sx) * channels;
					acc += channels >= 3 ? (77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8 : p[0];
				}
			}
			out[y * kAnW + x] = uint8_t(acc >> 2);
		}
	}
}

// Playback-position discontinuity (loop wrap or seek). elapsed = wall/active time since prevPos was read.
inline bool isPositionDiscontinuity(float prevPos, float pos, float elapsed) {
	if (pos < prevPos - 0.25f) return true;                 // wrapped / seeked back
	if (pos > prevPos + elapsed * 2.f + 1.0f) return true;  // seeked forward
	return false;
}

// Source crop for the undistorted source view (cover fit, aspect preserved) and the recorded slit.
// Source pixel units, top-left origin. The gate path is expressed in CROP-NORMALISED (u, v) coordinates, so the
// drawn gate and the sampled source path are the same polyline by construction (u,v) -> (x0+u*vw, y0+v*vh).
struct Crop { float x0 = 0, y0 = 0, vw = 1, vh = 1, slitW = 1; };
inline Crop computeCrop(Mode mode, float srcW, float srcH, float regionW, float regionH, float frac) {
	Crop c;
	const float s = std::max(regionW / srcW, regionH / srcH);
	c.vw = std::min(srcW, regionW / s);
	c.vh = std::min(srcH, regionH / s);
	// X anchor: Line/Zigzag put the strip's RIGHT edge (the gate side) at frac*srcW; the others centre on it.
	float xr = (mode == Mode::Line || mode == Mode::Zigzag || mode == Mode::Dual) ? frac * srcW : frac * srcW + c.vw * 0.5f;
	xr = std::min(srcW, std::max(c.vw, xr));
	c.x0 = xr - c.vw;
	// Y anchor: Horizontal puts the band's BOTTOM edge (its gate) at frac*srcH; the others are vertically centred.
	if (mode == Mode::Horizontal) {
		const float yb = std::min(srcH, std::max(c.vh, frac * srcH));
		c.y0 = yb - c.vh;
	} else {
		c.y0 = (srcH - c.vh) * 0.5f;
	}
	c.slitW = std::max(2.f, std::floor(srcW / 640.f + 0.5f));
	return c;
}

// Dual fall, right-hand strip: the mirror of Line. The gate is the strip's LEFT edge, which maps to source column
// frac*srcW; the strip shows the source to the right of that column.
inline Crop computeCropMirror(float srcW, float srcH, float regionW, float regionH, float frac) {
	Crop c = computeCrop(Mode::Line, srcW, srcH, regionW, regionH, frac);
	c.x0 = std::min(srcW - c.vw, std::max(0.f, frac * srcW));
	return c;
}

struct Pt { float u, v; };
constexpr int kMaxPath = 64;
// Sampling path for strip `which` (0 = A, 1 = B, B is only used by Dual). Point i of n maps to strip row i/(n-1).
inline int samplePath(Mode mode, int which, Pt* out) {
	switch (mode) {
		case Mode::Line: out[0] = {1.f, 0.f}; out[1] = {1.f, 1.f}; return 2;
		case Mode::Zigzag:
			for (int i = 0; i <= 8; i++) out[i] = {(i % 2 == 0) ? 1.f : 0.62f, float(i) / 8.f};
			return 9;
		case Mode::Horizontal: out[0] = {0.f, 1.f}; out[1] = {1.f, 1.f}; return 2;
		case Mode::Dual: { const float u = which == 0 ? 1.f : 0.f; out[0] = {u, 0.f}; out[1] = {u, 1.f}; return 2; } // A = right edge of the left strip, B = left edge of the right strip
		case Mode::Radial: {
			const int n = 48; // closed: first and last point coincide, row t=0 and t=1 are the same source point
			for (int i = 0; i <= n; i++) {
				const float th = -3.14159265f + 6.2831853f * float(i) / float(n);
				out[i] = {0.5f + 0.5f * std::cos(th), 0.5f + 0.5f * std::sin(th)};
			}
			return n + 1;
		}
	}
	return 0;
}

struct TraceSample { float t = 0.f; std::array<float, kRegions> v{}; };
struct Event { float t = 0.f; int region = 0; };

class Core {
public:
	Core() { configure(256, 12.f); }

	// Changes the meaning of the history (column count / window): resets everything coherently.
	void configure(int columns, float windowSeconds) {
		columns_ = std::max(8, std::min(kMaxColumns, columns));
		window_ = std::max(1.f, windowSeconds);
		interval_ = window_ / float(columns_);
		resetAll();
		clock_ = 0.f;
	}
	// Discontinuity / media switch / seek / scene (re)activation: history, analysis baseline, traces, events.
	// The clock keeps its value (timestamps stay monotonic); only content is dropped.
	void resetAll() {
		w_ = 0; valid_ = 0; acc_ = 0.f; due_ = false;
		anAcc_ = 0.f; havePrev_ = false; lastAnClock_ = 0.f; diffs_ = 0;
		traceHead_ = 0; traceCount_ = 0;
		eventCount_ = 0; eventHead_ = 0; eventTotal_ = 0; armed_.fill(true); lastEventT_ = -1e9f;
		smooth_.fill(0.f); lastRaw_.fill(0.f);
		resets_++;
	}

	// TIME parameter: changes the capture cadence only. Existing columns keep their real timestamps, so history and
	// age labels stay truthful; nothing is reset.
	void setWindow(float windowSeconds) { window_ = std::max(1.f, windowSeconds); interval_ = window_ / float(columns_); }
	// Media change / loop / seek: the history is CONTINUOUS and kept; only the frame-difference baseline is
	// re-taken so the cut itself is never read as activity.
	void markDiscontinuity() { havePrev_ = false; diffs_ = 0; armed_.fill(true); }

	int columns() const { return columns_; }
	float windowSeconds() const { return window_; }
	float columnInterval() const { return interval_; }
	float clock() const { return clock_; }
	uint32_t resets() const { return resets_; }

	// ---- timeline ----------------------------------------------------------------------------------------
	// Advance by one update. flowing=false holds the clock (no capture, no analysis).
	void advance(float dt, bool flowing) {
		due_ = false; anDue_ = false;
		if (!flowing || dt <= 0.f) return;
		const float d = std::min(dt, kMaxStepSeconds);
		clock_ += d; acc_ += d; anAcc_ += d;
		if (acc_ >= interval_) {
			acc_ = acc_ >= 2.f * interval_ ? std::fmod(acc_, interval_) : acc_ - interval_; // never catch up
			due_ = true;
		}
		if (anAcc_ >= 1.f / analysisHz_) { anAcc_ = 0.f; anDue_ = true; }
	}
	bool captureDue() const { return due_; }
	int writeIndex() const { return w_; }
	// Call after the GPU column was actually written. skipColumn() when no valid imagery was available.
	void commitColumn() {
		ts_[w_] = clock_;
		w_ = (w_ + 1) % columns_;
		valid_ = std::min(columns_, valid_ + 1);
		due_ = false;
	}
	void skipColumn() { due_ = false; }

	int validColumns() const { return valid_; }
	bool full() const { return valid_ >= columns_; }
	float fill() const { return float(valid_) / float(columns_); }
	// rank 0 = newest; rank k maps to ring index (w-1-k) mod N.
	int rankToIndex(int rank) const { return ((w_ - 1 - rank) % columns_ + columns_) % columns_; }
	float ageOfRank(int rank) const { return clock_ - ts_[rankToIndex(rank)]; }
	float newestAge() const { return valid_ ? ageOfRank(0) : 0.f; }
	float oldestAge() const { return valid_ ? ageOfRank(valid_ - 1) : 0.f; }
	// Real seconds of recorded history currently displayed.
	float validSeconds() const { return valid_ ? oldestAge() + interval_ : 0.f; }
	// Fractional rank at which a timestamp sits in the displayed history; <0 when outside (older than oldest / newer than newest).
	float rankForTime(float t) const {
		if (valid_ == 0) return -1.f;
		if (t > ts_[rankToIndex(0)]) return t - ts_[rankToIndex(0)] < interval_ ? 0.f : -1.f;
		if (t < ts_[rankToIndex(valid_ - 1)]) return -1.f;
		int lo = 0, hi = valid_ - 1; // timestamps decrease with rank; find first rank whose ts <= t
		while (lo < hi) {
			int mid = (lo + hi) / 2;
			if (ts_[rankToIndex(mid)] <= t) hi = mid; else lo = mid + 1;
		}
		if (lo == 0) return 0.f;
		const float t0 = ts_[rankToIndex(lo - 1)], t1 = ts_[rankToIndex(lo)];
		const float f = t0 > t1 ? (t0 - t) / (t0 - t1) : 0.f;
		return float(lo - 1) + f;
	}

	// ---- analysis ----------------------------------------------------------------------------------------
	void setAnalysisHz(float hz) { analysisHz_ = std::max(1.f, std::min(30.f, hz)); }
	float analysisHz() const { return analysisHz_; }
	bool analysisDue() const { return anDue_; }
	// luma: kAnW*kAnH. Four fixed vertical bands (left to right). Call only with a NEW decoded frame.
	void submitAnalysis(const uint8_t* luma) {
		anDue_ = false;
		const float gap = clock_ - lastAnClock_;
		if (!havePrev_ || gap > kStaleAnalysisSeconds) { // baseline: measure nothing, fire nothing
			std::copy(luma, luma + kAnW * kAnH, prev_.begin());
			havePrev_ = true; lastAnClock_ = clock_; diffs_ = 0;
			return;
		}
		const int bandW = kAnW / kRegions;
		TraceSample s; s.t = clock_;
		for (int r = 0; r < kRegions; r++) {
			long sum = 0;
			for (int y = 0; y < kAnH; y++)
				for (int x = r * bandW; x < (r + 1) * bandW; x++)
					sum += std::abs(int(luma[y * kAnW + x]) - int(prev_[y * kAnW + x]));
			const float raw = float(sum) / float(bandW * kAnH) / 255.f;
			lastRaw_[r] = raw;
			const float a = mapActivity(raw);
			const float tau = a > smooth_[r] ? kAttackTau : kReleaseTau;
			smooth_[r] += (a - smooth_[r]) * (1.f - std::exp(-gap / tau));
			s.v[r] = smooth_[r];
		}
		std::copy(luma, luma + kAnW * kAnH, prev_.begin());
		lastAnClock_ = clock_;
		diffs_++;
		trace_[traceHead_] = s; traceHead_ = (traceHead_ + 1) % kTraceCap; traceCount_ = std::min(kTraceCap, traceCount_ + 1);
		// events: thresholds + hysteresis + cooldown, never during baseline warm-up
		for (int r = 0; r < kRegions; r++) {
			if (smooth_[r] < kEventLow) armed_[r] = true;
			if (diffs_ >= kEventWarmupDiffs && armed_[r] && smooth_[r] >= kEventHigh && clock_ - lastEventT_ >= kEventCooldown) {
				armed_[r] = false; lastEventT_ = clock_;
				events_[eventHead_] = {clock_, r}; eventHead_ = (eventHead_ + 1) % kEventCap;
				eventCount_ = std::min(kEventCap, eventCount_ + 1); eventTotal_++;
			}
		}
	}
	float regionActivity(int r) const { return smooth_[r]; }
	float regionRawDiff(int r) const { return lastRaw_[r]; }
	float overallActivity() const { float m = 0; for (float v : smooth_) m += v; return m / kRegions; }
	bool haveActivity() const { return diffs_ > 0; }
	int traceCount() const { return traceCount_; }
	// i = 0 oldest .. traceCount-1 newest
	const TraceSample& trace(int i) const { return trace_[(traceHead_ - traceCount_ + i + 2 * kTraceCap) % kTraceCap]; }
	int eventsVisible() const { return eventCount_; }
	uint32_t eventsTotal() const { return eventTotal_; }
	const Event& event(int i) const { return events_[(eventHead_ - eventCount_ + i + 2 * kEventCap) % kEventCap]; }

private:
	int columns_ = 256; float window_ = 12.f, interval_ = 12.f / 256.f;
	float clock_ = 0.f, acc_ = 0.f; bool due_ = false;
	int w_ = 0, valid_ = 0;
	std::array<float, kMaxColumns> ts_{};
	float analysisHz_ = 8.f, anAcc_ = 0.f; bool anDue_ = false, havePrev_ = false; float lastAnClock_ = 0.f; int diffs_ = 0;
	std::array<uint8_t, kAnW * kAnH> prev_{};
	std::array<float, kRegions> smooth_{}, lastRaw_{};
	std::array<TraceSample, kTraceCap> trace_{}; int traceHead_ = 0, traceCount_ = 0;
	std::array<Event, kEventCap> events_{}; int eventHead_ = 0, eventCount_ = 0; uint32_t eventTotal_ = 0;
	std::array<bool, kRegions> armed_{}; float lastEventT_ = -1e9f;
	uint32_t resets_ = 0;
};

} // namespace tseis
