#include "EffectKnowledgePrecedence.h"

namespace videoeffects {

std::optional<bool> resolvePiSafe(const KnowledgeEntry& preset, const EffectLevelKnowledge* effectDefault) {
	if (preset.piSafe.has_value()) return preset.piSafe;
	if (effectDefault != nullptr && effectDefault->piSafe.has_value()) return effectDefault->piSafe;
	return std::nullopt;
}

} // namespace videoeffects
