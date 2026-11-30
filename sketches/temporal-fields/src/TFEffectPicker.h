#pragma once

#include <map>
#include <optional>
#include <string>
#include "ofFbo.h"
#include "ofRectangle.h"
#include "ofShader.h"
#include "ofTexture.h"
#include "ShaderLibrary.h"
#include "EffectActivityStatus.h"
#include "EffectKnowledgeBase.h"
#include "VideoEffectParameters.h"

// Weighted-random cycling among ShaderLibrary's 16 registered effects plus
// a "Raw / No Effect" option (17 weighted choices total), on its own timer
// — generalizes TFFragmentTransition's tfPickTransitionStyle from 3 fixed
// options to a named list via tfWeightedPick. Also owns the per-effect
// uniform dispatch and randomized per-instance params (dither's pixelation
// amount, recolor's tint, etc.) — copy-adapted from the real, working block
// at sketches/blueprint_emergence/src/BEFragment.cpp:149-263, including its
// two-stage FBO render (crop into a clean same-size FBO first, then run the
// shader against that): several effects assume texcoords spanning [0,1]
// over the destination's own pixel size (Bayer dithering, ASCII's cell
// grid, pixel snapping), which a direct drawSubsection() of an arbitrary
// crop sub-rect doesn't give them — see BEFragment.cpp:330-347's identical
// reasoning.
class TFEffectPicker {
	public:
		struct Weights {
			float cycleInterval = 8.0f;
			float rawWeight = 20.0f;
			std::map<std::string, float> effectWeights; // name -> weight, keyed by ShaderLibrary names
		};

		void setup(ShaderLibrary* shaderLib);
		void setWeights(const Weights& w) { weights = w; }
		void update(float dt);

		// Crops sourceTex to fill destRect (no distortion — see
		// TFTextureCropFill.h) and applies whichever effect is currently
		// selected, or draws it raw if "Raw" is selected.
		void drawCurrent(const ofTexture& sourceTex, const ofRectangle& destRect, float alpha = 1.0f);

		std::string getCurrentEffectName() const { return currentEffect; } // "" = raw

		// Shared Effect Knowledge integration (Engineering Session 2's first
		// real proof target -- see docs/shared-effect-knowledge-scoped-extension.md
		// and docs/temporal-fields-knowledge-pack-integration.md). Empty
		// (zero slots) when currentEffect == "" (Raw / No Effect selected) --
		// there is no active effect to report in that case, not an effect with
		// an empty id. phase is always EvolutionPhase::Holding: this picker
		// hard-cuts between effects on its own timer, it does not blend/
		// transition the way EffectEvolutionController does, so there is no
		// genuine "Transitioning" state to report.
		videoeffects::EffectActivityStatus activityStatus() const;

	// Test-support surface, NOT part of this class's real production
	// role -- lets a self-test seed knowledge into this instance's own
	// EffectKnowledgeBase, fix the whitelist probability, and force which
	// effect is picked while exercising the real selection path. See
	// TFEligibilitySelfTest.h.
	videoeffects::EffectKnowledgeBase& knowledgeBaseForTest() { return knowledgeBase; }
	void setWhitelistProbabilityForTest(float probability) { whitelistProbability = probability; }
	void forceEffectForTest(const std::string& effectName) {
		Weights w;
		w.rawWeight = effectName.empty() ? 1000.0f : 0.0f;
		w.cycleInterval = 999999.0f;
		if (!effectName.empty()) w.effectWeights = { { effectName, 1000.0f } };
		setWeights(w);
		pickNext();
	}
	// Whether the most recent pick used a whitelist entry, and which.
	bool lastPickUsedCanonicalPreset() const { return lastPickUsedCanonicalPreset_; }
	std::optional<std::string> lastAppliedPresetId() const { return lastAppliedPresetId_; }
	// The currently-selected effect's randomized settings, by canonical id.
	std::map<std::string, float> currentParamSnapshotForTest() const { return currentParamSnapshot(currentEffect); }

	private:
		void pickNext();
		void randomizeEffectParams(const std::string& name);
		void applyEffectUniforms(ofShader& sh, const std::string& name, float w, float h) const;

		// The randomized settings of `name` (the 7 effects this class
		// randomizes itself), keyed by canonical parameter id.
		std::map<std::string, float> currentParamSnapshot(const std::string& name) const;

		// Applies the shared whitelist/blacklist rules (DEC-021,
		// EffectSettingsSelector.h) to the effect just picked. WHICH effect is
		// picked stays this class's own weights.effectWeights policy.
		void chooseSettings(const std::string& effectName);
		void applyParamsFromSnapshot(const std::string& name, const std::map<std::string, float>& snapshot);

		ShaderLibrary* shaderLib = nullptr;
		Weights weights;
		float timer = 0.0f;
		std::string currentEffect; // "" = raw

		// Read-only view of the synced knowledge pack, opened in setup(). Empty
		// if the pack is absent or rejected: random settings only.
		videoeffects::EffectKnowledgeBase knowledgeBase;

		float whitelistProbability = 0.7f;
		// Settings chosen for the current effect, bound over the defaults.
		videoeffects::VideoEffectParameters chosenSettings;

		// Diagnostic only (not consumed by drawCurrent()/activityStatus()) --
		// updated at the top of pickNext() each time, so it always
		// reflects the most recent pick, never stale.
		bool lastPickUsedCanonicalPreset_ = false;
		std::optional<std::string> lastAppliedPresetId_;

		// Mirrors BEFragment's per-instance randomized params (effectSlot.params),
		// picked once when an effect is selected, not regenerated every frame.
		float paramX = 0.0f;
		float paramY = 0.0f;
		float paramZ = 0.0f;
		float paramW = 0.0f;

		ofFbo sourceFbo; // clean [0,1] crop of the source, re-rendered each draw call
		ofFbo resultFbo; // shader-processed result, composited at destRect
};
