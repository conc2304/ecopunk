#pragma once

// AdaptiveQualityRuntime — applies the render-quality setting to the one live
// scene. "dynamic" runs AdaptiveQualityController (down when slow or hot, back up
// when healthy and cool); any other value pins that profile. OF-free;
// ExperienceRuntime owns it and drives it from update().
//
// It NEVER switches scenes, writes settings or touches media. It is NOT thermal
// protection: an intent asking for more than a quality step is only logged.
//
// Per frame:
//   beginFrame()  between frames, before the scene updates: reconcile the live
//                 instance and setting, then apply a pinned profile or the queued
//                 request, if still valid.
//   endFrame()    after telemetry was sampled: feed metrics, queue the next request.
// A dynamic request therefore executes one frame after it was decided, and is
// dropped if its scene instance stopped being live in between.

#include "AdaptiveQualityController.h"
#include "SceneQualityRegistry.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace adaptive {

constexpr const char* kDynamicSetting = "dynamic";

class AdaptiveQualityRuntime {
public:
	enum class Mode {
		Idle,     // no live scene
		Disabled, // a live scene whose configuration does not allow adaptation (see reason)
		Active,   // dynamic: the controller is watching the live scene
		Fixed     // a pinned profile
	};

	struct Snapshot {
		Mode mode = Mode::Idle;
		std::string sceneId;
		std::string reason;           // why Disabled
		std::string setting;          // persisted render quality
		std::string ceilingProfileId; // Active: most expensive allowed. Fixed: the pinned profile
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

	// `dynamicAllowed` false: "dynamic" changes nothing; fixed settings still apply.
	explicit AdaptiveQualityRuntime(Config config = defaultRuntimeConfig(), Log log = Log(), bool dynamicAllowed = true)
		: controller_(config), dynamicAllowed_(dynamicAllowed), log_(std::move(log)) {}

	// `profileBySetting` maps each fixed render-quality value this scene supports
	// to one of its profile IDs; an absent value leaves the scene as it is.
	// "dynamic" ranges over all registered profiles. Unregistered scenes have the
	// default profile only.
	bool registerScene(const std::string& sceneId, std::vector<QualityProfile> profiles,
					   std::map<std::string, std::string> profileBySetting, QualityTarget* target) {
		if (!target || profileBySetting.empty() || !registry_.registerScene(sceneId, std::move(profiles))) return false;
		scenes_[sceneId] = Scene{std::move(profileBySetting), target};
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
		const SceneProfiles profiles = registry_.profilesFor(sceneId);
		if (target) {
			std::string why;
			if (!target->qualityTiersAvailable(why)) return disable(why);
		}
		if (setting != kDynamicSetting) return fix(found == scenes_.end() ? nullptr : &found->second, setting);
		if (!dynamicAllowed_) return disable("dynamic quality is disabled by the environment");

		const std::string ceiling = profiles.ordered.front().id;
		std::string effective = target ? target->effectiveQualityProfile() : std::string(kDefaultProfileId);
		// A level left behind by a fixed setting is not a thermal or load decision:
		// dynamic starts again from the top.
		if (target && pinned_.erase(sceneId) && effective != ceiling) {
			apply(target, ceiling, "dynamic starts at the top");
			effective = target->effectiveQualityProfile();
		}
		if (!profiles.find(effective)) return disable("the scene runs an unregistered profile \"" + effective + "\"");

		if (snapshot_.mode != Mode::Active) {
			if (!controller_.beginActivation(profiles, ceiling, effective, now)) return disable("controller rejected the activation");
			snapshot_.mode = Mode::Active;
			snapshot_.reason.clear();
			note(false, "watching \"" + sceneId + "\": effective " + effective);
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
		std::map<std::string, std::string> profileBySetting;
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

	bool apply(QualityTarget* target, const std::string& profileId, const char* why) {
		counters_.requests++;
		const bool ok = target->applyQualityProfile(profileId) && target->effectiveQualityProfile() == profileId;
		(ok ? counters_.applied : counters_.failed)++;
		note(!ok, "\"" + snapshot_.sceneId + "\" -> " + profileId + " (" + why + ")" + (ok ? "" : " FAILED: effective " + target->effectiveQualityProfile()));
		return ok;
	}

	// A fixed setting: apply once per instance and setting; a failure is not retried
	// until either changes.
	void fix(const Scene* scene, const std::string& setting) {
		const auto mapped = scene ? scene->profileBySetting.find(setting) : decltype(scene->profileBySetting.end())();
		if (!scene || mapped == scene->profileBySetting.end()) {
			return disable(scene ? "no profile of this scene corresponds to \"" + setting + "\"" : "the scene has no quality profiles");
		}
		if (snapshot_.mode != Mode::Fixed || snapshot_.ceilingProfileId != mapped->second) {
			stop("fixed quality selected");
			snapshot_.mode = Mode::Fixed;
			snapshot_.reason.clear();
			pinned_.insert(snapshot_.sceneId);
			if (scene->target->effectiveQualityProfile() != mapped->second) apply(scene->target, mapped->second, "fixed setting");
		}
		snapshot_.ceilingProfileId = snapshot_.requestedProfileId = mapped->second;
		snapshot_.effectiveProfileId = scene->target->effectiveQualityProfile();
		snapshot_.pending = snapshot_.suspended = false;
	}

	void stop(const char* why) {
		if (queued_) {
			counters_.invalidated++;
			note(false, "request #" + std::to_string(queued_->requestId) + " invalidated: " + why);
			queued_.reset();
		}
		controller_.endActivation();
		if (snapshot_.mode == Mode::Active || snapshot_.mode == Mode::Fixed) snapshot_.mode = Mode::Idle;
	}

	void disable(const std::string& reason) {
		if (snapshot_.mode != Mode::Disabled || snapshot_.reason != reason) {
			stop("adaptation disabled");
			note(false, "inactive for \"" + snapshot_.sceneId + "\": " + reason);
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
	std::set<std::string> pinned_; // scenes whose current level came from a fixed setting
	bool dynamicAllowed_ = true;
	std::optional<Intent> queued_;
	uint64_t serial_ = 0;
	Snapshot snapshot_;
	Counters counters_;
	Log log_;
};

} // namespace adaptive
