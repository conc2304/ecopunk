#pragma once

#include "EffectKnowledgeBase.h"
#include "VideoEffectDefinition.h"
#include "VideoEffectParameters.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

// The ONE implementation of the whitelist/blacklist rules (DEC-021). Every
// sketch that chooses effect settings goes through selectEffectSettings();
// no scene keeps its own selector. OF-free, unit-tested in ../test/.
//
//   1. Whitelist entries that match the blacklist are dropped (blacklist wins).
//   2. With entries left: one WHOLE entry with probability whitelistProbability,
//      continuous randomizable settings varied by at most `tolerance` of range.
//   3. Otherwise random settings; a blacklist match is drawn again.
//   4. Every draw rejected: a whitelist entry if one is left, else nothing
//      (the effect keeps its defaults).
//
// A whitelist entry applies to every scene that uses the effect;
// compatibleSceneIds is not consulted.
namespace videoeffects {

	enum class SettingsSource {
		SceneDefault, // nothing chosen: the caller keeps its current look
		Whitelist,
		Random,
		Fallback // every random draw was blacklisted and no whitelist entry exists
	};

	struct SettingsRequest {
		float whitelistProbability = 0.7f;
		float tolerance = 0.05f; // fraction of a setting's range: whitelist variation and blacklist match
		int maxRetries = 20;
		// false: a scene with a fixed look keeps it while an effect has no usable whitelist entry.
		bool randomWithoutWhitelist = true;
		bool piTarget = false; // excludes entries resolved as piSafe == false
		std::optional<uint32_t> seed;
		std::map<std::string, std::pair<float, float>> overrideRanges;
		// A scene that already randomizes supplies its own generator (canonical
		// parameter ids), so its random look is unchanged apart from the blacklist.
		std::function<VideoEffectParameters(std::mt19937 &)> randomGenerator;
	};

	struct SettingsSelection {
		SettingsSource source = SettingsSource::SceneDefault;
		VideoEffectParameters params; // only the chosen settings; absent ids stay with the caller
		std::optional<std::string> presetId;
	};

	// The scalar form a KnowledgeEntry snapshot stores (vector settings are skipped).
	std::map<std::string, float> toSnapshot(const VideoEffectParameters & params);

	// True if `candidate` falls in a blacklist entry's forbidden range, or every
	// setting the entry states is within tolerance (whole-number and on/off
	// settings: equal), taking the effect's default for any the candidate leaves
	// out. A candidate sharing no randomizable setting with an entry never matches.
	bool matchesBlacklist(
		const VideoEffectDefinition & definition, const std::map<std::string, float> & candidate,
		const std::vector<KnowledgeEntry> & blacklist, float tolerance = 0.05f);

	SettingsSelection selectEffectSettings(
		const VideoEffectDefinition & definition, const std::vector<KnowledgeEntry> & whitelist,
		const std::vector<KnowledgeEntry> & blacklist, const EffectLevelKnowledge * effectDefault,
		const SettingsRequest & request);

} // namespace videoeffects
