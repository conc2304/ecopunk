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
//                 instance, capability and setting, then apply a pinned profile or
//                 the queued request, if still valid.
//   afterSceneUpdate()  before the draw: reconcile again if the scene's update
//                 changed its capability (mode).
//   endFrame()    after telemetry was sampled: feed metrics, queue the next request.
//
// Capabilities: a scene may offer different profiles per capability key (mode).
// A fixed setting resolves to the best eligible profile at or below it, else the
// cheapest eligible one, reported as a fallback. Only profiles marked eligible are
// ever requested.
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
		Disabled, // unavailable: nothing may be requested now (see reason); the scene is left as it is
		Active,   // dynamic: the controller is watching the live scene
		Fixed     // a pinned profile
	};

	struct Snapshot {
		Mode mode = Mode::Idle;
		std::string sceneId;
		std::string capability;       // scene-local key, "" = scene-wide
		std::string reason;           // why Disabled
		std::string setting;          // persisted render quality
		std::string ceilingProfileId; // Active: most expensive allowed. Fixed: the pinned profile
		std::string requestedProfileId; // differs from effective while a request is pending
		std::string effectiveProfileId; // last acknowledged
		bool pending = false;
		bool suspended = false;
		bool fallback = false;        // Fixed: the requested tier is unavailable here
		bool experimental = false;    // the effective profile has testing eligibility only
		int eligibleProfiles = 0;     // in this capability
	};

	struct Counters {
		int requests = 0;
		int applied = 0;
		int failed = 0;
		int invalidated = 0;          // queued requests dropped without being executed
		int suppressedCooldown = 0;   // pressure with no quality step left: logged only
		int ceilingUnreachable = 0;
		int fallbacks = 0;            // fixed requests resolved to another tier's profile
		int capabilityChanges = 0;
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

	// `profileBySetting` maps each fixed render-quality tier this scene supports to
	// one of its profile IDs. "dynamic" ranges over the eligible profiles of the
	// current capability. Unregistered scenes have the default profile only.
	bool registerScene(const std::string& sceneId, std::vector<QualityProfile> profiles,
					   std::map<std::string, std::string> profileBySetting, QualityTarget* target) {
		if (!target || profileBySetting.empty() || !registry_.registerScene(sceneId, std::move(profiles))) return false;
		scenes_[sceneId] = Scene{std::move(profileBySetting), target};
		return true;
	}

	// Replaces the default list while the scene reports capability `key`.
	bool registerCapability(const std::string& sceneId, const std::string& key, std::vector<QualityProfile> profiles) {
		return registry_.registerCapability(sceneId, key, std::move(profiles));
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
			unreconciled_.clear();
		}
		snapshot_.setting = setting;
		sync(now);
		if (snapshot_.mode == Mode::Active && queued_) execute(target(), now);
		refresh();
	}

	// Call after the live scene updated and before it draws. Never executes a queued
	// dynamic request; it only follows a capability change.
	void afterSceneUpdate(double now) {
		if (snapshot_.sceneId.empty() || !target() || target()->qualityCapabilityKey() == snapshot_.capability) return;
		sync(now);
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

	QualityTarget* target() const {
		const auto found = scenes_.find(snapshot_.sceneId);
		return found == scenes_.end() ? nullptr : found->second.target;
	}

	// Brings mode, capability and fixed profile in line with the live scene.
	void sync(double now) {
		const auto found = scenes_.find(snapshot_.sceneId);
		const Scene* scene = found == scenes_.end() ? nullptr : &found->second;
		QualityTarget* live = scene ? scene->target : nullptr;
		const std::string key = live ? live->qualityCapabilityKey() : std::string();
		const bool changedCapability = key != snapshot_.capability;
		if (changedCapability) {
			if (snapshot_.mode != Mode::Idle) counters_.capabilityChanges++;
			invalidate("capability changed");
			if (snapshot_.mode == Mode::Fixed) snapshot_.mode = Mode::Idle;
			snapshot_.capability = key;
		}
		const SceneProfiles all = registry_.profilesFor(snapshot_.sceneId, key);
		const SceneProfiles eligible = all.eligibleOnly();
		snapshot_.eligibleProfiles = static_cast<int>(eligible.ordered.size());
		std::string why;
		if (live && !live->qualityTiersAvailable(why)) return disable(why);
		if (eligible.ordered.empty()) return disable("no eligible profile");

		if (snapshot_.setting != kDynamicSetting) fix(scene, eligible);
		else if (!dynamicAllowed_) return disable("dynamic quality is disabled by the environment");
		else adapt(live, eligible, changedCapability, now);

		const QualityProfile* p = all.find(snapshot_.effectiveProfileId);
		snapshot_.experimental = p && p->experimental;
	}

	void adapt(QualityTarget* live, const SceneProfiles& eligible, bool changedCapability, double now) {
		const std::string ceiling = eligible.ordered.front().id;
		std::string effective = live ? live->effectiveQualityProfile() : std::string(kDefaultProfileId);
		const std::string where = snapshot_.sceneId + "|" + snapshot_.capability;
		// A level left behind by a fixed setting is not a thermal or load decision:
		// dynamic starts again from the top, once there is more than one level.
		// A level outside the eligible set is replaced by the top one, once.
		const bool pinned = live && eligible.ordered.size() > 1 && pinned_.erase(snapshot_.sceneId) != 0;
		const bool foreign = live && !eligible.find(effective);
		if (live && effective != ceiling && (pinned || foreign) && unreconciled_.count(where) == 0) {
			if (!apply(live, ceiling, pinned ? "dynamic starts at the top" : "effective profile is not eligible here")) unreconciled_.insert(where);
			effective = live->effectiveQualityProfile();
		}
		if (!eligible.find(effective)) return disable("the scene runs \"" + effective + "\", which is not eligible here");

		if (snapshot_.mode != Mode::Active) {
			if (!controller_.beginActivation(eligible, ceiling, effective, now)) return disable("controller rejected the activation");
			snapshot_.mode = Mode::Active;
			note(false, "watching \"" + snapshot_.sceneId + "\" [" + snapshot_.capability + "]: effective " + effective
				+ ", " + std::to_string(eligible.ordered.size()) + " eligible");
		} else if (changedCapability) {
			if (!controller_.changeCapability(eligible, ceiling, effective, now)) return disable("controller rejected the capability");
			note(false, "\"" + snapshot_.sceneId + "\" now [" + snapshot_.capability + "]: effective " + effective
				+ ", " + std::to_string(eligible.ordered.size()) + " eligible");
		}
		snapshot_.reason.clear();
		snapshot_.fallback = false;
		snapshot_.effectiveProfileId = effective;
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

	// A fixed setting: resolve, then apply once per instance, capability and setting;
	// a failure is not retried until one of them changes.
	void fix(const Scene* scene, const SceneProfiles& eligible) {
		static const std::map<std::string, std::string> unregistered{{"original", kDefaultProfileId}};
		const Resolution r = resolveTier(eligible, scene ? scene->profileBySetting : unregistered, snapshot_.setting);
		if (!r.available) return disable("unknown render quality \"" + snapshot_.setting + "\"");
		QualityTarget* live = scene ? scene->target : nullptr;
		if (snapshot_.mode != Mode::Fixed || fixedFor_ != snapshot_.setting) {
			stop("fixed quality selected");
			snapshot_.mode = Mode::Fixed;
			snapshot_.reason.clear();
			fixedFor_ = snapshot_.setting;
			snapshot_.fallback = r.fallback;
			if (r.fallback) {
				counters_.fallbacks++;
				note(false, "\"" + snapshot_.sceneId + "\" [" + snapshot_.capability + "]: \"" + snapshot_.setting
					+ "\" is unavailable; using \"" + r.profileId + "\" (fallback)");
			}
			if (live) {
				pinned_.insert(snapshot_.sceneId);
				if (live->effectiveQualityProfile() != r.profileId) apply(live, r.profileId, "fixed setting");
			}
		}
		snapshot_.ceilingProfileId = snapshot_.requestedProfileId = r.profileId;
		snapshot_.effectiveProfileId = live ? live->effectiveQualityProfile() : std::string(kDefaultProfileId);
		snapshot_.pending = snapshot_.suspended = false;
	}

	void invalidate(const char* why) {
		if (!queued_) return;
		counters_.invalidated++;
		note(false, "request #" + std::to_string(queued_->requestId) + " invalidated: " + why);
		queued_.reset();
	}

	void stop(const char* why) {
		invalidate(why);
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
		snapshot_.pending = snapshot_.suspended = snapshot_.fallback = false;
		if (target()) snapshot_.effectiveProfileId = target()->effectiveQualityProfile();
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
	std::set<std::string> unreconciled_; // "scene|capability" whose reconciliation failed in this instance
	std::string fixedFor_;               // setting the current Fixed state was resolved from
	bool dynamicAllowed_ = true;
	std::optional<Intent> queued_;
	uint64_t serial_ = 0;
	Snapshot snapshot_;
	Counters counters_;
	Log log_;
};

} // namespace adaptive
