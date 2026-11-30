#include "EffectRandomizer.h"
#include "EffectSettingsSelector.h"

namespace videoeffects {

	VideoEffectParameters EffectRandomizer::generate(
		const RandomizeRequest & request, const VideoEffectDefinition & definition, const EffectKnowledgeBase * knowledgeBase) const {
		SettingsRequest settings;
		settings.seed = request.seed;
		settings.whitelistProbability = request.whitelistBiasProbability;
		settings.maxRetries = request.maxRetries;
		settings.overrideRanges = request.overrideRanges;

		std::vector<KnowledgeEntry> whitelist, blacklist;
		std::optional<EffectLevelKnowledge> effectDefault;
		if (knowledgeBase != nullptr) {
			whitelist = knowledgeBase->loadWhitelist(request.effectId);
			blacklist = knowledgeBase->loadBlacklist(request.effectId);
			effectDefault = knowledgeBase->loadEffectLevelKnowledge(request.effectId);
		}
		const SettingsSelection selection = selectEffectSettings(
			definition, whitelist, blacklist, effectDefault ? &*effectDefault : nullptr, settings);

		// Callers of generate() expect a complete parameter set.
		VideoEffectParameters result;
		for (const auto & param : definition.params) result.set(param.id, param.defaultValue);
		for (const auto & kv : selection.params.all()) result.set(kv.first, kv.second);
		return result;
	}

} // namespace videoeffects
