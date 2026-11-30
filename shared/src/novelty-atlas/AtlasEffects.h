#pragma once
// AtlasEffects - connects natlas::Engine's effect hook to the canonical shared VideoEffectService
// (shared/src/video-effects). Used by both the production scene and the standalone sketch so neither writes any
// per-effect uniform binding. Effects used: desaturate (Contact Sheet specimens), chromatic_aberration (Lens),
// heatmap_recolor (Differential). A missing effect only means that composition draws its content untreated.
#include "AtlasEngine.h"
#include "SharedEffectKnowledge.h"
#include "VideoEffectService.h"

#include <cstring>
#include <map>
#include <memory>
#include <string>

namespace natlas {

class EffectBridge {
public:
	void setup(Engine& engine) {
		if (!service_.setup()) ofLogError("NoveltyAtlas") << "VideoEffectService setup failed; compositions draw untreated";
		for (const char* id : {"desaturate", "chromatic_aberration", "heatmap_recolor"})
			if (auto inst = service_.createInstance(id)) inst_[id] = std::move(inst);
		engine.setFxHook([this](const char* id, const ofTexture& src, const ofRectangle& sr, const ofRectangle& dst, const Engine::FxArgs& a) {
			return apply(id, src, sr, dst, a);
		});
	}
	void tick(float dt) { time_ += dt; dt_ = dt; }
	void release() { inst_.clear(); }
	bool has(const std::string& id) const { return inst_.count(id) > 0; }

private:
	bool apply(const char* id, const ofTexture& src, const ofRectangle& sr, const ofRectangle& dst, const Engine::FxArgs& a) {
		auto it = inst_.find(id);
		if (it == inst_.end() || !src.isAllocated()) return false;
		videoeffects::VideoEffectContext ctx;
		ctx.sourceTexture = &src; ctx.sourceRect = sr; ctx.destinationRect = dst; ctx.time = time_; ctx.deltaTime = dt_; ctx.alpha = a.alpha;
		// Settings the engine drives come from it; the rest from the whitelist (DEC-021).
		videoeffects::VideoEffectParameters params = settingsFor(it->first);
		if (!std::strcmp(id, "chromatic_aberration")) params.set("amount", a.amount);
		else if (!std::strcmp(id, "heatmap_recolor")) { params.set("alpha", a.alpha); params.set("gamma", a.gamma); params.set("intensity", a.intensity); params.set("palette", a.palette); if (!params.has("minLuminance")) params.set("minLuminance", 0.06f); }
		else params.set("alpha", a.alpha);
		it->second->update(ctx, params); it->second->render(ctx, params);
		return true;
	}
	// Chosen when an effect comes into use, and again after a second unused.
	const videoeffects::VideoEffectParameters& settingsFor(const std::string& id) {
		Chosen& c = chosen_[id];
		if (c.lastUsed < 0.f || time_ - c.lastUsed > 1.f) {
			c.params = {};
			if (const auto* def = service_.getDefinition(id)) {
				videoeffects::SettingsRequest request;
				request.randomWithoutWhitelist = false;
				c.params = videoeffects::chooseEffectSettings(*def, service_.knowledgeBase(), request).params;
			}
		}
		c.lastUsed = time_;
		return c.params;
	}
	struct Chosen { videoeffects::VideoEffectParameters params; float lastUsed = -1.f; };
	std::map<std::string, Chosen> chosen_;
	videoeffects::VideoEffectService service_;
	std::map<std::string, std::unique_ptr<videoeffects::VideoEffectInstance>> inst_;
	float time_ = 0.f, dt_ = 0.f;
};

} // namespace natlas
