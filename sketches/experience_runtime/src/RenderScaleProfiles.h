#pragma once

// Internal render-scale quality profiles for scenes that draw video through their own offscreen targets (Mosaic
// Assembly, Shred Reconstruction). A profile changes ONLY the size of those targets: output size, composition,
// timers and media are the scene's business and do not change. OF-free (unit tested); see RenderScaleTargets.h.
//
// CANDIDATES, not qualified: no hardware measurement stands behind the reduced sizes. They are registered only when
// the scene's own EXPERIENCE_RUNTIME_<SCENE>_TIERS=1 is set (ExperienceRuntime::setupAdaptiveQuality).

#include "SceneQualityRegistry.h"

#include <map>
#include <string>
#include <vector>

namespace renderscale {

constexpr const char* kOriginal = "original";
constexpr const char* kBalanced = "balanced";
constexpr const char* kPerformance = "performance";

struct Size {
	int width = 0, height = 0;
	bool operator==(const Size& o) const { return width == o.width && height == o.height; }
};

// Linear scale in quarters (4/4, 3/4, 2/4), so 1280x720 -> 1280x720, 960x540, 640x360 exactly. 0 = unknown profile.
inline int quartersFor(const std::string& profileId) {
	return profileId == kOriginal ? 4 : profileId == kBalanced ? 3 : profileId == kPerformance ? 2 : 0;
}

// {0, 0} = unknown profile.
inline Size sizeFor(const std::string& profileId, Size native) {
	const int q = quartersFor(profileId);
	return {native.width * q / 4, native.height * q / 4};
}

// The profile whose target size is `size`; "" if none.
inline std::string profileFor(Size size, Size native) {
	for (const char* id : {kOriginal, kBalanced, kPerformance})
		if (sizeFor(id, native) == size) return id;
	return std::string();
}

// Costs are the pixel ratios (ordering only, not a measurement). Reallocating; experimental = no hardware qualification.
inline std::vector<adaptive::QualityProfile> profiles() {
	return {{kOriginal, 100, true, true, true}, {kBalanced, 56, true, true, true}, {kPerformance, 25, true, true, true}};
}

inline std::map<std::string, std::string> profileBySetting() {
	return {{"original", kOriginal}, {"balanced", kBalanced}, {"performance", kPerformance}};
}

} // namespace renderscale
