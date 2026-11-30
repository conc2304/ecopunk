#pragma once

#include "EffectSettingsSelector.h"
#include "ofShader.h"
#include <set>
#include <string>

// openFrameworks-side access to the whitelist/blacklist rules for scenes that
// bind effect uniforms themselves (DEC-021). Scenes holding a
// VideoEffectService use its knowledgeBase() with chooseEffectSettings().
namespace videoeffects {

	// bin/data-relative path of the synced copy of the canonical pack.
	inline constexpr const char * kSyncedKnowledgePackPath = "shared-video-effects/knowledge/effect-knowledge-pack.json";

	// The synced pack, loaded once, read-only. Empty if the sketch has none.
	const EffectKnowledgeBase & sharedEffectKnowledge();

	// selectEffectSettings() over `knowledge`'s entries for this effect.
	SettingsSelection chooseEffectSettings(
		const VideoEffectDefinition & definition, const EffectKnowledgeBase & knowledge, const SettingsRequest & request = {});

	// The rules over the shared knowledge for a single-pass catalog effect.
	// Unknown ids yield SceneDefault.
	SettingsSelection chooseCatalogSettings(const std::string & effectId, const SettingsRequest & request);

	// For a scene with a fixed look: settings from the shared knowledge for a
	// single-pass catalog effect, empty while it has no usable whitelist entry.
	VideoEffectParameters chooseFixedLookSettings(const std::string & effectId);

	// Binds every chosen scalar/vector setting except ids the scene drives itself.
	void applySettingsUniforms(ofShader & shader, const VideoEffectParameters & settings, const std::set<std::string> & sceneDriven = {});

} // namespace videoeffects
