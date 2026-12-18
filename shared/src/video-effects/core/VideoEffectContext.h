#pragma once

#include "ofFbo.h"
#include "ofPixels.h"
#include "ofRectangle.h"
#include "ofTexture.h"
#include <glm/vec3.hpp>
#include <map>
#include <string>

// Everything a VideoEffectInstance::render() needs for one frame, per
// docs/shared-video-effect-architecture.md §5. Deliberately does not carry
// composition/layout/mask-ownership concerns — those stay sketch-owned
// (architecture doc §13); this struct is just the render inputs/outputs for
// a single effect application.
namespace videoeffects {

	struct VideoEffectContext {
		const ofTexture * sourceTexture = nullptr;
		const ofPixels * sourcePixels = nullptr; // for CpuRenderer effects (e.g. ridgeline)
		const ofTexture * maskTexture = nullptr; // optional

		ofRectangle sourceRect; // in source texture space; zero-size = full texture
		ofRectangle destinationRect; // where to draw

		float time = 0.0f;
		float deltaTime = 0.0f;
		float alpha = 1.0f;

		// Active HUD theme colours (0-1 RGB) for effects that recolour toward the
		// theme (e.g. threshold's "colorMode"). Callers with a theme should set
		// these; defaults match hud::WidgetColors so an unset context still works.
		glm::vec3 themePrimary = glm::vec3(124.f, 232.f, 230.f) / 255.f;
		glm::vec3 themeSecondary = glm::vec3(103.f, 255.f, 142.f) / 255.f;
		glm::vec3 themeAccent = glm::vec3(244.f, 255.f, 106.f) / 255.f;

		// Named auxiliary textures an effect may need beyond source/mask (e.g.
		// "motionTex"/"motionDelayedTex" for motion_composite). Non-owning —
		// the caller keeps these alive for the duration of the render() call.
		std::map<std::string, const ofTexture *> auxiliaryTextures;

		ofFbo * destinationFbo = nullptr; // optional; null = draw to whatever's currently bound
	};

} // namespace videoeffects
