#pragma once

// AdaptiveQualityRuntime — EXPERIMENTAL, off by default
// (EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=1). Joins AdaptiveQualityController to the
// one live scene: tracks scene instances, maps the persisted performance profile
// to a scene-local ceiling, and applies intents through a QualityTarget.
// OF-free; ExperienceRuntime owns it and drives it from update().
//
// It NEVER switches scenes, writes settings or touches media. It is NOT thermal
// protection: an intent asking for more than a quality step is only logged.
//
// Per frame:
//   beginFrame()  between frames, before the scene updates: reconcile the live
//                 instance and ceiling, then apply the queued request, if still valid.
//   endFrame()    after telemetry was sampled: feed metrics, queue the next request.
// A request therefore executes one frame after it was decided, and is dropped if
// its scene instance stopped being live in between.

#include "AdaptiveQualityController.h"
#include "SceneQualityRegistry.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace adaptive {

class AdaptiveQualityRuntime {
public:
	enum class Mode {
		Idle,     // no live scene
		Disabled, // a live scene whose configuration does not allow adaptation (see reason)
		Active    // the controller is watching the live scene
	};

	struct Snapshot {
		Mode mode = Mode::Idle;
		std::string sceneId;
		std::string reason;           // why Disabled
		std::string setting;          // persisted performance profile
		std::string ceilingProfileId; // configured limit (Active only)
		std::string requestedProfileId; // differs from effective while a request is pending
		std::string effectiveProfileId; // last acknowledged
		bool pending = false;
		bool suspended = false;
	};

	struct Counters {
		int requests = 0;
		int applied = 0;
		int failed = 0;
		int invalidated = 0;          // queued requests dropped without being executed
		int suppressedCooldown = 0;   // pressure with no quality step left: logged only
		int ceilingUnreachable = 0;
	};

	using Log = std::function<void(bool warning, const std::string& message)>;

	static Config defaultRuntimeConfig() {
		Config c;
		// Requests run on the next frame; a long hitch must not read as a failed apply.
		c.ackTimeoutSeconds = 10.0;
		return c;
	}

	explicit AdaptiveQualityRuntime(Config config = defaultRuntimeConfig(), Log log = Log())
		: controller_(config), log_(std::move(log)) {}

	// `ceilingBySetting` maps each persisted performance-profile value this scene
	// supports to one of its profile IDs. A value that is absent disables
	// adaptation under that setting. Unregistered scenes have the default profile only.
	bool registerScene(const std::string& sceneId, std::vector<QualityProfile> profiles,
					   std::map<std::string, std::string> ceilingBySetting, QualityTarget* target) {
		if (!target || ceilingBySetting.empty() || !registry_.registerScene(sceneId, std::move(profiles))) return false;
		scenes_[sceneId] = Scene{std::move(ceilingBySetting), target};
		return true;
	}

	// `activationSerial` changes on every successful activation: together with the
	// scene ID it identifies one live instance.
	void beginFrame(const std::string& sceneId, bool live, uint64_t activationSerial, const std::string& setting, double now) {
		if (!live || sceneId.empty()) {
			stop("scene is not live");
			snapshot_ = Snapshot{};
			snapshot_.setting = setting;
			return;
		}
		if (sceneId != snapshot_.sceneId || activationSerial != serial_) {
			stop("scene instance changed");
			snapshot_ = Snapshot{};
			snapshot_.sceneId = sceneId;
			serial_ = activationSerial;
		}
		snapshot_.setting = setting;

		const auto found = scenes_.find(sceneId);
		QualityTarget* target = found == scenes_.end() ? nullptr : found->second.target;
		std::string ceiling = kDefaultProfileId;
		std::string effective = kDefaultProfileId;
		const SceneProfiles profiles = registry_.profilesFor(sceneId);
		if (target) {
			std::string why;
			if (!target->qualityTiersAvailable(why)) return disable(why);
			const auto mapped = found->second.ceilingBySetting.find(setting);
			if (mapped == found->second.ceilingBySetting.end()) {
				return disable("ceiling unavailable: no profile of this scene corresponds to \"" + setting + "\"; the scene is left as it is");
			}
			ceiling = mapped->second;
			effective = target->effectiveQualityProfile();
			if (!profiles.find(effective)) return disable("the scene runs an unregistered profile \"" + effective + "\"");
		}

		if (snapshot_.mode != Mode::Active) {
			if (!controller_.beginActivation(profiles, ceiling, effective, now)) return disable("controller rejected the activation");
			snapshot_.mode = Mode::Active;
			snapshot_.reason.clear();
			note(false, "watching \"" + sceneId + "\": setting " + setting + ", ceiling " + ceiling + ", effective " + effective);
		} else if (controller_.status().ceilingProfileId != ceiling) {
			controller_.setCeiling(ceiling, now);
			note(false, "\"" + sceneId + "\": ceiling -> " + ceiling + " (setting " + setting + ")");
		}

		if (queued_) execute(target, now);
		refresh();
	}

	void endFrame(const Metrics& metrics, double now) {
		controller_.sample(metrics, now); // temperature is retained even while inactive
		if (snapshot_.mode != Mode::Active || queued_) return;
		const auto intent = controller_.evaluate(now);
		if (intent) {
			if (intent->kind != IntentKind::Exhausted) {
				queued_ = *intent;
				counters_.requests++;
				note(false, "request #" + std::to_string(intent->requestId) + " \"" + intent->sceneId + "\" " + intent->fromProfileId
					+ " -> " + intent->toProfileId + " (" + name(intent->reason) + ")");
			} else if (intent->reason == Reason::Ceiling) {
				counters_.ceilingUnreachable++;
				note(true, "\"" + intent->sceneId + "\": cannot reach the configured ceiling; staying on " + intent->fromProfileId
					+ " until the next activation");
			} else {
				counters_.suppressedCooldown++;
				note(true, "cooldown SUPPRESSED for \"" + intent->sceneId + "\" (" + name(intent->reason) + " pressure, no quality step available on "
					+ intent->fromProfileId + "): no scene switch is performed; this is not thermal protection");
			}
		}
		refresh();
	}

	void shutdown() {
		stop("shutdown");
		snapshot_ = Snapshot{};
	}

	const Snapshot& snapshot() const { return snapshot_; }
	const Counters& counters() const { return counters_; }
	const AdaptiveQualityController& controller() const { return controller_; }

private:
	struct Scene {
		std::map<std::string, std::string> ceilingBySetting;
		QualityTarget* target = nullptr;
	};

	static const char* name(Reason r) {
		switch (r) {
			case Reason::FrameTime: return "frame time";
			case Reason::Thermal: return "temperature";
			case Reason::Recovery: return "recovery";
			case Reason::Ceiling: return "ceiling";
		}
		return "?";
	}

	void execute(QualityTarget* target, double now) {
		const Intent intent = *queued_;
		queued_.reset();
		if (!target || !controller_.isPending(intent.epoch, intent.requestId)) {
			counters_.invalidated++;
			note(false, "request #" + std::to_string(intent.requestId) + " invalidated before execution");
			return;
		}
		const bool ok = target->applyQualityProfile(intent.toProfileId);
		const std::string effective = target->effectiveQualityProfile();
		controller_.acknowledge(Ack{intent.epoch, intent.requestId, ok, effective}, now);
		const bool success = ok && effective == intent.toProfileId;
		(success ? counters_.applied : counters_.failed)++;
		const Status s = controller_.status();
		note(!success, "request #" + std::to_string(intent.requestId) + (success ? " applied" : " FAILED") + ": effective " + effective
			+ (success ? std::string() : " (consecutive failures " + std::to_string(s.consecutiveFailures)
				+ (s.suspended ? ", suspended for this activation)" : ", will retry after backoff)")));
	}

	void stop(const char* why) {
		if (queued_) {
			counters_.invalidated++;
			note(false, "request #" + std::to_string(queued_->requestId) + " invalidated: " + why);
			queued_.reset();
		}
		controller_.endActivation();
		if (snapshot_.mode == Mode::Active) snapshot_.mode = Mode::Idle;
	}

	void disable(const std::string& reason) {
		if (snapshot_.mode != Mode::Disabled || snapshot_.reason != reason) {
			stop("adaptation disabled");
			note(true, "disabled for \"" + snapshot_.sceneId + "\": " + reason);
		}
		snapshot_.mode = Mode::Disabled;
		snapshot_.reason = reason;
		snapshot_.ceilingProfileId.clear();
		snapshot_.requestedProfileId.clear();
		snapshot_.effectiveProfileId.clear();
		snapshot_.pending = snapshot_.suspended = false;
		const auto found = scenes_.find(snapshot_.sceneId);
		if (found != scenes_.end()) snapshot_.effectiveProfileId = found->second.target->effectiveQualityProfile();
	}

	void refresh() {
		if (snapshot_.mode != Mode::Active) return;
		const Status s = controller_.status();
		snapshot_.ceilingProfileId = s.ceilingProfileId;
		snapshot_.requestedProfileId = s.desiredProfileId;
		snapshot_.effectiveProfileId = s.effectiveProfileId;
		snapshot_.pending = s.pending;
		snapshot_.suspended = s.suspended;
	}

	void note(bool warning, const std::string& message) {
		if (log_) log_(warning, message);
	}

	AdaptiveQualityController controller_;
	SceneQualityRegistry registry_;
	std::map<std::string, Scene> scenes_;
	std::optional<Intent> queued_;
	uint64_t serial_ = 0;
	Snapshot snapshot_;
	Counters counters_;
	Log log_;
};

} // namespace adaptive
