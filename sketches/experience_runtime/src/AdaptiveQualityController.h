#pragma once

// AdaptiveQualityController — deterministic adaptive-quality decisions for the
// ONE active scene. Consumes timestamped metrics, emits intents, and learns the
// outcome only through acknowledge(). OF-free, standard library only, no clock
// of its own: every `now` and sample time is caller-supplied MONOTONIC seconds
// (the RuntimeTelemetryCollector::monotonicSeconds() clock in the runtime).
//
// It does NOT own or call scenes, SceneManager, media, HUD, GL, sysfs, or any
// hardware protection. It is not a safety mechanism.
//
// Use, per activation:
//   beginActivation(profiles, ceilingId, effectiveId, now) -> epoch
//   every frame: sample(metrics, now); if (auto i = evaluate(now)) ... apply ...
//   acknowledge(ack, now) for every StepDown/StepUp (synchronously is fine)
//   endActivation() when the scene stops being the live owner
//
// ALL THRESHOLDS BELOW ARE PROVISIONAL AND UNCALIBRATED. None was derived from a
// ROCK Pi measurement; see Config.

#include "SceneQualityRegistry.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>

namespace adaptive {

struct Config {
	// -- Frame time. A frame is "slow" at >= degradeFrameMs and "not recovered"
	// above recoverFrameMs; the gap between them is the hysteresis band.
	double degradeFrameMs = 45.0;
	double recoverFrameMs = 36.0;
	double bucketSeconds = 0.5;
	double degradeWindowSeconds = 10.0;
	double degradeSlowFraction = 0.8;      // share of frames in the window that must be slow
	double recoverWindowSeconds = 30.0;
	double recoverMaxSlowFraction = 0.05;  // share allowed above recoverFrameMs
	double windowCoverage = 0.8;           // share of the window's buckets that must hold frames
	uint32_t minWindowFrames = 20;
	double frameStaleSeconds = 2.0;

	// -- Temperature (whatever single sensor the caller feeds; never inferred).
	double thermalEnterC = 72.0;
	double thermalExitC = 66.0;
	double thermalSustainSeconds = 10.0;
	double thermalRecoverSeconds = 60.0;
	double thermalStaleSeconds = 6.0;
	// false: without a fresh, cool thermal reading quality never steps back up.
	bool allowRecoveryWithoutThermal = false;

	// -- Pacing of changes.
	double activationWarmupSeconds = 5.0;  // frames and decisions ignored after activation
	double stepDownDwellSeconds = 15.0;    // since activation or the last change
	double stepUpDwellSeconds = 60.0;
	double rateWindowSeconds = 600.0;
	int maxTransitionsPerWindow = 4;       // step-ups stop one short, keeping one for a step-down

	// -- Application failures.
	double ackTimeoutSeconds = 2.0;
	double retryDelaySeconds = 20.0;       // first retry; doubles per consecutive failure
	int maxApplyFailures = 2;              // consecutive, per activation; then suspended
};

struct Reading {
	double value = 0.0;
	double sampleTime = 0.0;
};

// An absent optional means "nothing was read". The same sample may be offered
// again (a 0.5 Hz sensor polled every frame): only a newer sampleTime counts.
struct Metrics {
	std::optional<Reading> frameTimeMs; // ONE frame's duration, not an average or a max
	std::optional<Reading> tempC;
};

enum class IntentKind {
	StepDown,
	StepUp,
	// Advisory, no acknowledgement, at most once between successful changes:
	// pressure persists and this controller cannot ask for anything cheaper (floor
	// reached, failure budget spent, or transition rate limit hit).
	Exhausted
};

// Ceiling: the effective profile is more expensive than the configured ceiling.
enum class Reason { FrameTime, Thermal, Recovery, Ceiling };

struct Intent {
	IntentKind kind = IntentKind::StepDown;
	Reason reason = Reason::FrameTime;
	uint64_t epoch = 0;
	uint64_t requestId = 0; // 0 for Exhausted
	std::string sceneId;
	std::string fromProfileId;
	std::string toProfileId; // == fromProfileId for Exhausted
	bool requiresResourceRebuild = false;
};

struct Ack {
	uint64_t epoch = 0;
	uint64_t requestId = 0;
	bool applied = false;
	std::string effectiveProfileId; // what the scene is ACTUALLY running now
};

enum class ThermalState { Unknown, Cool, Band, Hot };

struct Status {
	bool active = false;
	uint64_t epoch = 0;
	std::string sceneId;
	std::string desiredProfileId;   // differs from effective only while a request is pending
	std::string effectiveProfileId; // last acknowledged
	std::string ceilingProfileId;
	bool pending = false;
	bool suspended = false;         // failure budget spent for this activation
	int consecutiveFailures = 0;
	bool hotLatched = false;
};

class AdaptiveQualityController {
public:
	static constexpr size_t kBuckets = 128;

	explicit AdaptiveQualityController(Config config = Config()) : cfg_(config) {}

	const Config& config() const { return cfg_; }

	// Starts a new epoch and discards all per-activation evidence. `ceilingId` is
	// the most expensive profile allowed; `effectiveId` is what the scene reports
	// running now. An effective profile above the ceiling is accepted, and the
	// first evaluate() asks for the ceiling without waiting for warm-up or dwell. The rate-limit history and the latest thermal
	// reading survive: switching scenes neither refunds budget nor cools the board.
	// nullopt (inactive) for unknown IDs, a non-finite or backwards time, or a
	// window that does not fit the bucket ring.
	std::optional<uint64_t> beginActivation(const SceneProfiles& profiles, const std::string& ceilingId,
											const std::string& effectiveId, double now) {
		endActivation();
		if (!profiles.find(ceilingId) || !profiles.find(effectiveId)) return std::nullopt;
		if (!windowsFit() || !advance(now)) return std::nullopt;
		profiles_ = profiles;
		active_ = true;
		++epoch_;
		ceiling_ = ceilingId;
		effective_ = desired_ = effectiveId;
		activatedAt_ = lastChangeAt_ = ceilingRaisedAt_ = now;
		lastFrameAt_ = -1.0;
		clearFrames(now + cfg_.activationWarmupSeconds);
		return epoch_;
	}

	void endActivation() {
		active_ = false;
		pending_.reset();
		latestRequest_.reset();
		suspended_ = false;
		exhaustedSent_ = false;
		failures_ = 0;
		retryNotBefore_ = 0.0;
	}

	// The same scene instance now supports a different profile list (a mode change).
	// Cancels the pending request under a new epoch and restarts frame evidence and
	// warm-up. Thermal history, the time of the last real change, the rate limit and
	// the failure budget are KEPT: switching modes is not a way out of pressure.
	std::optional<uint64_t> changeCapability(const SceneProfiles& profiles, const std::string& ceilingId,
											 const std::string& effectiveId, double now) {
		if (!active_) return beginActivation(profiles, ceilingId, effectiveId, now);
		if (!profiles.find(ceilingId) || !profiles.find(effectiveId) || !advance(now)) return std::nullopt;
		profiles_ = profiles;
		++epoch_;
		pending_.reset();
		latestRequest_.reset();
		exhaustedSent_ = false;
		ceiling_ = ceilingId;
		effective_ = desired_ = effectiveId;
		activatedAt_ = ceilingRaisedAt_ = now;
		lastFrameAt_ = -1.0;
		clearFrames(now + cfg_.activationWarmupSeconds);
		return epoch_;
	}

	// Changes the ceiling of the current activation. Lowering takes effect at the
	// next evaluate(); raising only permits a step up after a fresh step-up dwell.
	// A pending request for a profile above the new ceiling is cancelled (a later
	// acknowledgement for it is rejected). False: inactive, unknown ID, bad time.
	bool setCeiling(const std::string& ceilingId, double now) {
		const QualityProfile* next = profiles_.find(ceilingId);
		if (!active_ || !next || !advance(now)) return false;
		if (ceilingId == ceiling_) return true;
		if (cost(ceilingId) > cost(ceiling_)) ceilingRaisedAt_ = now;
		ceiling_ = ceilingId;
		exhaustedSent_ = false;
		if (pending_ && cost(pending_->target) > next->relativeCost) {
			pending_.reset();
			latestRequest_.reset();
			desired_ = effective_;
		}
		return true;
	}

	// True while exactly this request awaits its acknowledgement.
	bool isPending(uint64_t epoch, uint64_t requestId) const {
		return active_ && epoch == epoch_ && pending_ && pending_->id == requestId;
	}

	void sample(const Metrics& m, double now) {
		if (!advance(now)) return;
		if (m.tempC) sampleThermal(*m.tempC, now);
		if (m.frameTimeMs) sampleFrame(*m.frameTimeMs, now);
	}

	std::optional<Intent> evaluate(double now) {
		if (!advance(now) || !active_) return std::nullopt;
		if (pending_) {
			if (now - pending_->issuedAt < cfg_.ackTimeoutSeconds) return std::nullopt;
			noteFailure(now);
		}
		if (cost(effective_) > cost(ceiling_)) { // configured limit: no performance trigger needed
			if (suspended_) return exhausted(Reason::Ceiling);
			if (now < retryNotBefore_) return std::nullopt;
			return issue(IntentKind::StepDown, Reason::Ceiling, *profiles_.find(ceiling_), now);
		}
		if (now - activatedAt_ < cfg_.activationWarmupSeconds) return std::nullopt;

		const bool thermalPressure = thermalSustainedHot(now);
		const bool framePressure = frameDegraded(now);
		const double sinceChange = now - lastChangeAt_;

		if (thermalPressure || framePressure) {
			if (sinceChange < cfg_.stepDownDwellSeconds) return std::nullopt;
			const Reason why = thermalPressure ? Reason::Thermal : Reason::FrameTime;
			const QualityProfile* cheaper = neighbour(false);
			if (suspended_ || !cheaper) return exhausted(why);
			if (transitionsInWindow(now) >= cfg_.maxTransitionsPerWindow) return exhausted(why);
			if (now < retryNotBefore_) return std::nullopt;
			return issue(IntentKind::StepDown, why, *cheaper, now);
		}

		if (suspended_ || sinceChange < cfg_.stepUpDwellSeconds || now < retryNotBefore_) return std::nullopt;
		if (now - ceilingRaisedAt_ < cfg_.stepUpDwellSeconds) return std::nullopt;
		const QualityProfile* costlier = neighbour(true);
		if (!costlier || !frameRecovered(now) || !thermalAllowsRecovery(now)) return std::nullopt;
		if (transitionsInWindow(now) >= cfg_.maxTransitionsPerWindow - 1) return std::nullopt;
		return issue(IntentKind::StepUp, Reason::Recovery, *costlier, now);
	}

	// True when the acknowledgement was accepted. Rejected: another epoch, another
	// or already-acknowledged request, or an inactive controller. An ack arriving
	// after its timeout only corrects the effective profile (the failure stands).
	bool acknowledge(const Ack& ack, double now) {
		if (!advance(now) || !active_ || ack.epoch != epoch_) return false;
		if (!latestRequest_ || ack.requestId != latestRequest_->id) return false;
		const Request request = *latestRequest_;
		const bool onTime = pending_ && now - pending_->issuedAt < cfg_.ackTimeoutSeconds;
		if (pending_ && !onTime) noteFailure(now);
		latestRequest_.reset();

		const bool known = profiles_.find(ack.effectiveProfileId) != nullptr;
		const bool changed = known && ack.effectiveProfileId != effective_;
		if (changed) {
			effective_ = ack.effectiveProfileId;
			noteChange(now, request.reason != Reason::Ceiling);
		}
		if (onTime) {
			pending_.reset();
			if (ack.applied && ack.effectiveProfileId == request.target) {
				failures_ = 0;
				retryNotBefore_ = 0.0;
			} else {
				noteFailure(now);
			}
		}
		desired_ = effective_;
		return true;
	}

	Status status() const {
		Status s;
		s.active = active_;
		s.epoch = epoch_;
		s.hotLatched = hotLatched_;
		if (!active_) return s;
		s.sceneId = profiles_.sceneId;
		s.desiredProfileId = desired_;
		s.effectiveProfileId = effective_;
		s.ceilingProfileId = ceiling_;
		s.pending = pending_.has_value();
		s.suspended = suspended_;
		s.consecutiveFailures = failures_;
		return s;
	}

	ThermalState thermalState(double now) const {
		if (!thermalFresh(now)) return ThermalState::Unknown;
		if (hotLatched_) return ThermalState::Hot;
		return lastTemp_->value <= cfg_.thermalExitC ? ThermalState::Cool : ThermalState::Band;
	}

private:
	struct Bucket {
		int64_t index = -1;
		uint32_t frames = 0;
		uint32_t slow = 0;         // >= degradeFrameMs
		uint32_t notRecovered = 0; // > recoverFrameMs
	};
	struct Request {
		uint64_t id = 0;
		std::string target;
		double issuedAt = 0.0;
		Reason reason = Reason::FrameTime;
	};
	struct Window {
		uint32_t frames = 0, slow = 0, notRecovered = 0;
		bool covered = false;
	};

	// Rejects a non-finite or backwards `now` (the call then does nothing).
	bool advance(double now) {
		if (!std::isfinite(now) || now < lastNow_) return false;
		lastNow_ = now;
		return true;
	}

	bool windowsFit() const {
		return cfg_.bucketSeconds > 0.0 && bucketsIn(cfg_.degradeWindowSeconds) >= 1 && bucketsIn(cfg_.recoverWindowSeconds) >= 1
			&& bucketsIn(cfg_.degradeWindowSeconds) < static_cast<int64_t>(kBuckets)
			&& bucketsIn(cfg_.recoverWindowSeconds) < static_cast<int64_t>(kBuckets);
	}
	int64_t bucketsIn(double seconds) const { return static_cast<int64_t>(std::llround(seconds / cfg_.bucketSeconds)); }

	void clearFrames(double evidenceStart) {
		buckets_.fill(Bucket{});
		evidenceStart_ = evidenceStart;
	}

	void sampleFrame(const Reading& r, double now) {
		if (!active_ || !std::isfinite(r.value) || !std::isfinite(r.sampleTime) || r.value <= 0.0) return;
		if (r.sampleTime > now || now - r.sampleTime > cfg_.frameStaleSeconds) return;
		if (r.sampleTime <= lastFrameAt_ || r.sampleTime < evidenceStart_) return;
		lastFrameAt_ = r.sampleTime;
		const int64_t index = static_cast<int64_t>((r.sampleTime - evidenceStart_) / cfg_.bucketSeconds);
		Bucket& b = buckets_[static_cast<size_t>(index) % kBuckets];
		if (b.index != index) b = Bucket{index, 0, 0, 0};
		b.frames++;
		if (r.value >= cfg_.degradeFrameMs) b.slow++;
		if (r.value > cfg_.recoverFrameMs) b.notRecovered++;
	}

	// The last `seconds` of COMPLETE buckets before `now` (the open bucket is excluded).
	Window window(double now, double seconds) const {
		Window w;
		if (now < evidenceStart_ || lastFrameAt_ < 0.0 || now - lastFrameAt_ > cfg_.frameStaleSeconds) return w;
		const int64_t current = static_cast<int64_t>((now - evidenceStart_) / cfg_.bucketSeconds);
		const int64_t n = bucketsIn(seconds);
		if (current < n) return w; // not a full window of evidence yet
		int64_t filled = 0;
		for (const Bucket& b : buckets_) {
			if (b.index < current - n || b.index >= current) continue;
			filled++;
			w.frames += b.frames;
			w.slow += b.slow;
			w.notRecovered += b.notRecovered;
		}
		w.covered = w.frames >= cfg_.minWindowFrames
			&& static_cast<double>(filled) >= cfg_.windowCoverage * static_cast<double>(n);
		return w;
	}

	bool frameDegraded(double now) const {
		const Window w = window(now, cfg_.degradeWindowSeconds);
		return w.covered && static_cast<double>(w.slow) >= cfg_.degradeSlowFraction * static_cast<double>(w.frames);
	}

	bool frameRecovered(double now) const {
		const Window w = window(now, cfg_.recoverWindowSeconds);
		return w.covered && static_cast<double>(w.notRecovered) <= cfg_.recoverMaxSlowFraction * static_cast<double>(w.frames);
	}

	void sampleThermal(const Reading& r, double now) {
		if (!std::isfinite(r.value) || !std::isfinite(r.sampleTime)) return;
		if (r.sampleTime > now || now - r.sampleTime > cfg_.thermalStaleSeconds) return;
		if (lastTemp_ && r.sampleTime <= lastTemp_->sampleTime) return;
		// A gap breaks continuity: sustained durations restart from this sample.
		if (lastTemp_ && r.sampleTime - lastTemp_->sampleTime > cfg_.thermalStaleSeconds) {
			hotSince_.reset();
			coolSince_.reset();
			hotLatched_ = false;
		}
		lastTemp_ = r;
		if (r.value >= cfg_.thermalEnterC) {
			if (!hotSince_) hotSince_ = r.sampleTime;
		} else {
			hotSince_.reset();
		}
		if (r.value <= cfg_.thermalExitC) {
			if (!coolSince_) coolSince_ = r.sampleTime;
			hotLatched_ = false;
		} else {
			coolSince_.reset();
			if (r.value >= cfg_.thermalEnterC) hotLatched_ = true;
		}
	}

	bool thermalFresh(double now) const { return lastTemp_ && now - lastTemp_->sampleTime <= cfg_.thermalStaleSeconds; }

	// Durations are measured between SAMPLE times, and only since the last change,
	// so one reading can never satisfy a sustain rule by ageing.
	bool thermalSustainedHot(double now) const {
		if (!thermalFresh(now) || !hotSince_) return false;
		return lastTemp_->sampleTime - std::fmax(*hotSince_, lastChangeAt_) >= cfg_.thermalSustainSeconds;
	}

	bool thermalAllowsRecovery(double now) const {
		if (!thermalFresh(now)) return cfg_.allowRecoveryWithoutThermal && !hotLatched_;
		if (!coolSince_) return false;
		return lastTemp_->sampleTime - std::fmax(*coolSince_, lastChangeAt_) >= cfg_.thermalRecoverSeconds;
	}

	// Next profile in the wanted direction; stepping up never passes the ceiling.
	const QualityProfile* neighbour(bool costlier) const {
		const auto& list = profiles_.ordered;
		for (size_t i = 0; i < list.size(); ++i) {
			if (list[i].id != effective_) continue;
			if (!costlier) return i + 1 < list.size() ? &list[i + 1] : nullptr;
			if (i == 0 || effective_ == ceiling_) return nullptr;
			return &list[i - 1];
		}
		return nullptr;
	}

	std::optional<Intent> exhausted(Reason why) {
		if (exhaustedSent_) return std::nullopt;
		exhaustedSent_ = true;
		return Intent{IntentKind::Exhausted, why, epoch_, 0, profiles_.sceneId, effective_, effective_, false};
	}

	Intent issue(IntentKind kind, Reason why, const QualityProfile& target, double now) {
		const QualityProfile* from = profiles_.find(effective_);
		const bool rebuild = target.requiresResourceRebuild || (from && from->requiresResourceRebuild);
		pending_ = Request{++nextRequestId_, target.id, now, why};
		latestRequest_ = pending_;
		desired_ = target.id;
		return Intent{kind, why, epoch_, pending_->id, profiles_.sceneId, effective_, target.id, rebuild};
	}

	void noteFailure(double now) {
		pending_.reset();
		desired_ = effective_;
		retryNotBefore_ = now + cfg_.retryDelaySeconds * std::ldexp(1.0, failures_); // doubles per consecutive failure
		if (++failures_ >= cfg_.maxApplyFailures) suspended_ = true;
	}

	int cost(const std::string& id) const {
		const QualityProfile* p = profiles_.find(id);
		return p ? p->relativeCost : 0;
	}

	// The effective profile really changed: restart dwell and evidence. Changes the
	// ceiling forced do not spend the rate-limit budget.
	void noteChange(double now, bool spendsBudget) {
		lastChangeAt_ = now;
		exhaustedSent_ = false;
		clearFrames(now);
		if (!spendsBudget) return;
		transitions_.push_back(now);
		while (transitions_.size() > static_cast<size_t>(cfg_.maxTransitionsPerWindow > 0 ? cfg_.maxTransitionsPerWindow : 1)) {
			transitions_.pop_front();
		}
	}

	int transitionsInWindow(double now) const {
		int n = 0;
		for (double t : transitions_) if (now - t < cfg_.rateWindowSeconds) n++;
		return n;
	}

	Config cfg_;

	bool active_ = false;
	uint64_t epoch_ = 0;
	SceneProfiles profiles_;
	std::string ceiling_, effective_, desired_;
	double activatedAt_ = 0.0, lastChangeAt_ = 0.0, lastNow_ = 0.0, ceilingRaisedAt_ = 0.0;

	std::array<Bucket, kBuckets> buckets_{};
	double evidenceStart_ = 0.0;
	double lastFrameAt_ = -1.0;

	std::optional<Reading> lastTemp_;
	std::optional<double> hotSince_, coolSince_;
	bool hotLatched_ = false;

	std::optional<Request> pending_, latestRequest_;
	uint64_t nextRequestId_ = 0;
	int failures_ = 0;
	double retryNotBefore_ = 0.0;
	bool suspended_ = false;
	bool exhaustedSent_ = false;
	std::deque<double> transitions_; // bounded to maxTransitionsPerWindow
};

} // namespace adaptive
