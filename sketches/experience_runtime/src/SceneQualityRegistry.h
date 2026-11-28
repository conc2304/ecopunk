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
};

// One scene's profiles, most expensive first. Never empty when obtained from the registry.
struct SceneProfiles {
	std::string sceneId;
	std::vector<QualityProfile> ordered;

	const QualityProfile* find(const std::string& id) const {
		for (const auto& p : ordered) if (p.id == id) return &p;
		return nullptr;
	}
};

// Implemented by a concrete scene that can change profile while live. Internal to
// the runtime; every call is made on the GL/runtime thread between frames.
class QualityTarget {
public:
	virtual ~QualityTarget() = default;
	// False (with a reason) while the scene cannot change profile at all.
	virtual bool qualityTiersAvailable(std::string& whyNot) const = 0;
	// The profile whose resources are actually in place now.
	virtual std::string effectiveQualityProfile() const = 0;
	// True only when the profile's resources are allocated, valid and effective. On
	// false the previous profile must still be effective, or be reported as it is.
	virtual bool applyQualityProfile(const std::string& profileId) = 0;
};

class SceneQualityRegistry {
public:
	// False (registry unchanged) for: empty scene ID, scene already registered, no
	// profiles, an empty/duplicate profile ID, or a non-positive/duplicate cost.
	bool registerScene(const std::string& sceneId, std::vector<QualityProfile> profiles) {
		if (sceneId.empty() || profiles.empty() || scenes_.count(sceneId) != 0) return false;
		std::sort(profiles.begin(), profiles.end(),
			[](const QualityProfile& a, const QualityProfile& b) { return a.relativeCost > b.relativeCost; });
		for (size_t i = 0; i < profiles.size(); ++i) {
			if (profiles[i].id.empty() || profiles[i].relativeCost <= 0) return false;
			if (i > 0 && profiles[i].relativeCost == profiles[i - 1].relativeCost) return false;
			for (size_t j = 0; j < i; ++j) if (profiles[j].id == profiles[i].id) return false;
		}
		scenes_[sceneId] = std::move(profiles);
		return true;
	}

	bool hasAdaptiveProfiles(const std::string& sceneId) const {
		const auto it = scenes_.find(sceneId);
		return it != scenes_.end() && it->second.size() > 1;
	}

	SceneProfiles profilesFor(const std::string& sceneId) const {
		const auto it = scenes_.find(sceneId);
		if (it != scenes_.end()) return SceneProfiles{sceneId, it->second};
		return SceneProfiles{sceneId, {QualityProfile{kDefaultProfileId, 1, false}}};
	}

private:
	std::map<std::string, std::vector<QualityProfile>> scenes_;
};

} // namespace adaptive
