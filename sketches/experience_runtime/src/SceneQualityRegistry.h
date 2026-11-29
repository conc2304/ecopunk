#pragma once

// SceneQualityRegistry — runtime-internal table of the quality profiles each
// scene can run. Static definitions only: which profile is desired/effective is
// AdaptiveQualityController state. OF-free, standard library only.
//
// NOT a shared contract: nothing here touches IEcopunkScene / SceneContract.h,
// and nothing here applies a profile. A scene that was never registered has
// exactly one "default" profile, so there is nothing to adapt.

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace adaptive {

constexpr const char* kDefaultProfileId = "default";

struct QualityProfile {
	std::string id;        // stable, scene-local
	int relativeCost = 1;  // ordering only (higher = more expensive); not a measurement
	// Applying (entering or leaving) this profile reallocates GPU resources and may
	// reset scene history: expect a visible discontinuity and a frame-time spike.
	bool requiresResourceRebuild = false;
	// May this profile be requested at all? false: listed as a candidate, never applied.
	bool eligible = true;
	// Testing eligibility only: no hardware qualification stands behind it.
	bool experimental = false;
};

// One capability's profiles, most expensive first. Never empty when obtained from the
// registry; eligibleOnly() can be.
struct SceneProfiles {
	std::string sceneId;
	std::vector<QualityProfile> ordered;

	const QualityProfile* find(const std::string& id) const {
		for (const auto& p : ordered) if (p.id == id) return &p;
		return nullptr;
	}

	SceneProfiles eligibleOnly() const {
		SceneProfiles out{sceneId, {}};
		for (const auto& p : ordered) if (p.eligible) out.ordered.push_back(p);
		return out;
	}
};

// The fixed render-quality settings, best quality first.
inline const std::vector<std::string>& qualityTierOrder() {
	static const std::vector<std::string> order{"original", "balanced", "performance"};
	return order;
}

struct Resolution {
	bool available = false; // false: nothing eligible, or `requested` is not a tier
	std::string profileId;
	bool fallback = false;  // the profile is not the one the requested tier names
};

// The best eligible profile at or below the requested tier; if there is none, the
// cheapest eligible profile. `profileByTier` maps tiers to scene-local IDs.
inline Resolution resolveTier(const SceneProfiles& eligible, const std::map<std::string, std::string>& profileByTier,
							  const std::string& requested) {
	const auto& order = qualityTierOrder();
	const auto at = std::find(order.begin(), order.end(), requested);
	if (at == order.end() || eligible.ordered.empty()) return {};
	for (auto tier = at; tier != order.end(); ++tier) {
		const auto mapped = profileByTier.find(*tier);
		if (mapped != profileByTier.end() && eligible.find(mapped->second)) return {true, mapped->second, tier != at};
	}
	return {true, eligible.ordered.back().id, true};
}

// Implemented by a concrete scene that can change profile while live. Internal to
// the runtime; every call is made on the GL/runtime thread between frames.
class QualityTarget {
public:
	virtual ~QualityTarget() = default;
	// False (with a reason) while the scene cannot change profile at all.
	virtual bool qualityTiersAvailable(std::string& whyNot) const = 0;
	// Scene-local key for what the current rendering path supports: normally the
	// catalog mode ID, plus selector state where that changes the path. "" = the
	// scene's default list. It may change between any two calls.
	virtual std::string qualityCapabilityKey() const { return std::string(); }
	// The profile whose resources or limits are actually in force now.
	virtual std::string effectiveQualityProfile() const = 0;
	// True only when the profile's resources are allocated, valid and effective. On
	// false the previous profile must still be effective, or be reported as it is.
	virtual bool applyQualityProfile(const std::string& profileId) = 0;
};

class SceneQualityRegistry {
public:
	// The scene's default list. False (registry unchanged) for: empty scene ID,
	// scene already registered, no profiles, an empty/duplicate profile ID, or a
	// non-positive/duplicate cost.
	bool registerScene(const std::string& sceneId, std::vector<QualityProfile> profiles) {
		if (sceneId.empty() || scenes_.count(sceneId) != 0 || !validate(profiles)) return false;
		scenes_[sceneId].byDefault = std::move(profiles);
		return true;
	}

	// A list replacing the default under one capability key of a registered scene.
	bool registerCapability(const std::string& sceneId, const std::string& key, std::vector<QualityProfile> profiles) {
		const auto it = scenes_.find(sceneId);
		if (it == scenes_.end() || key.empty() || it->second.byKey.count(key) != 0 || !validate(profiles)) return false;
		it->second.byKey[key] = std::move(profiles);
		return true;
	}

	bool hasAdaptiveProfiles(const std::string& sceneId, const std::string& key = std::string()) const {
		return profilesFor(sceneId, key).eligibleOnly().ordered.size() > 1;
	}

	SceneProfiles profilesFor(const std::string& sceneId, const std::string& key = std::string()) const {
		const auto it = scenes_.find(sceneId);
		if (it == scenes_.end()) return SceneProfiles{sceneId, {QualityProfile{kDefaultProfileId, 1, false}}};
		const auto own = it->second.byKey.find(key);
		return SceneProfiles{sceneId, own != it->second.byKey.end() ? own->second : it->second.byDefault};
	}

private:
	struct Entry {
		std::vector<QualityProfile> byDefault;
		std::map<std::string, std::vector<QualityProfile>> byKey;
	};

	// Sorts most expensive first.
	static bool validate(std::vector<QualityProfile>& profiles) {
		if (profiles.empty()) return false;
		std::sort(profiles.begin(), profiles.end(),
			[](const QualityProfile& a, const QualityProfile& b) { return a.relativeCost > b.relativeCost; });
		for (size_t i = 0; i < profiles.size(); ++i) {
			if (profiles[i].id.empty() || profiles[i].relativeCost <= 0) return false;
			if (i > 0 && profiles[i].relativeCost == profiles[i - 1].relativeCost) return false;
			for (size_t j = 0; j < i; ++j) if (profiles[j].id == profiles[i].id) return false;
		}
		return true;
	}

	std::map<std::string, Entry> scenes_;
};

} // namespace adaptive
