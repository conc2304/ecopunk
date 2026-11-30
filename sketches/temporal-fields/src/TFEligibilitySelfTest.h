#pragma once

class ShaderLibrary;

// Proves TFEffectPicker applies the shared whitelist/blacklist rules (DEC-021,
// shared/src/video-effects/knowledge/EffectSettingsSelector.h).
//
// Run at ofApp::setup() against scratch TFEffectPicker instances whose
// EffectKnowledgeBase is seeded directly (via knowledgeBaseForTest()), so it
// does not depend on whatever the synced knowledge pack contains.
namespace videoeffects {
	bool runEligibilitySelfTest(ShaderLibrary & sharedShaderLib);
}
