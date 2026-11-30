#include "SharedEffectKnowledge.h"
#include "DefaultVideoEffectCatalog.h"
#include "EffectKnowledgePack.h"
#include "VideoEffectRegistry.h"
#include "ofLog.h"

namespace videoeffects {

	const EffectKnowledgeBase & sharedEffectKnowledge() {
		static const EffectKnowledgeBase knowledge = [] {
			EffectKnowledgeBase kb;
			openEffectKnowledgePack(kSyncedKnowledgePackPath, kb);
			return kb;
		}();
		return knowledge;
	}

	SettingsSelection chooseEffectSettings(
		const VideoEffectDefinition & definition, const EffectKnowledgeBase & knowledge, const SettingsRequest & request) {
		const auto effectDefault = knowledge.loadEffectLevelKnowledge(definition.id);
		SettingsSelection selection = selectEffectSettings(definition, knowledge.loadWhitelist(definition.id),
			knowledge.loadBlacklist(definition.id), effectDefault ? &*effectDefault : nullptr, request);
		if (selection.source == SettingsSource::Whitelist) {
			ofLogVerbose("EffectSettings") << definition.id << ": whitelist " << selection.presetId.value_or("");
		} else if (selection.source == SettingsSource::Fallback) {
			ofLogWarning("EffectSettings") << definition.id << ": every random draw was blacklisted; keeping defaults";
		}
		return selection;
	}

	namespace {
		const VideoEffectRegistry & singlePassRegistry() {
			static const VideoEffectRegistry registry = [] {
				VideoEffectRegistry r;
				registerSinglePassEffects(r);
				return r;
			}();
			return registry;
		}
	}

	SettingsSelection chooseCatalogSettings(const std::string & effectId, const SettingsRequest & request) {
		const VideoEffectDefinition * definition = singlePassRegistry().getDefinition(effectId);
		if (definition == nullptr) return {};
		return chooseEffectSettings(*definition, sharedEffectKnowledge(), request);
	}

	VideoEffectParameters chooseFixedLookSettings(const std::string & effectId) {
		SettingsRequest request;
		request.randomWithoutWhitelist = false;
		return chooseCatalogSettings(effectId, request).params;
	}

	void applySettingsUniforms(ofShader & shader, const VideoEffectParameters & settings, const std::set<std::string> & sceneDriven) {
		for (const auto & kv : settings.all()) {
			if (sceneDriven.count(kv.first) > 0) continue;
			if (const float * f = std::get_if<float>(&kv.second)) shader.setUniform1f(kv.first, *f);
			else if (const int * i = std::get_if<int>(&kv.second)) shader.setUniform1i(kv.first, *i);
			else if (const bool * b = std::get_if<bool>(&kv.second)) shader.setUniform1i(kv.first, *b ? 1 : 0);
			else if (const glm::vec3 * v = std::get_if<glm::vec3>(&kv.second)) shader.setUniform3f(kv.first, v->x, v->y, v->z);
		}
	}

} // namespace videoeffects
