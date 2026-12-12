#pragma once

#include "SceneContract.h"
#include "SymbioticFrame.h"
#include "AtlasEffects.h"
#include "VideoPlaybackService.h"

#include <string>

// NoveltyAtlasScene - production adapter for the Novelty Atlas (shared natlas::Engine, also used by
// sketches/novelty-atlas). It selects regional VISUAL change in the playing video (12x7 grid, 96x56 analysis at 8 Hz),
// inspects it with a magnified live crop and leaves short-lived specimens. It does not identify or track objects.
//
// Media: consumes ONLY the canonical VideoPlaybackService (currentTexture / currentPixels / isFrameNew /
// status().positionSeconds); NextMedia/PreviousMedia delegate to it. No second player. Detection reuses the decoder's CPU
// pixels (no GPU readback, no extra decode).
// Resources: 6 specimen FBOs + 2 Differential scratch FBOs, all 256x144 RGBA8 (1.1 MiB), allocated in setup(), released in
// deactivate()/shutdown(). Shared effects (canonical VideoEffectService): desaturate, chromatic_aberration, heatmap_recolor.
// Analysis runs only while active; scene (re)activation starts from a fresh baseline with no events.
// Controls: NextMedia, PreviousMedia, NextMode = next COMPOSITION (FIELD NOTES / CONTACT SHEET / LENS / SPLIT REVEAL /
// DIFFERENTIAL: different layouts over the same detector), Regenerate (shown as RECONFIGURE) = next curated
// sensitivity/pacing variant (STANDARD / SENSITIVE / CALM) which re-baselines the detector. Reset restores
// FIELD NOTES + STANDARD (honoured, not advertised). EXPERIENCE_RUNTIME_ATLAS_COMPOSITION=0..4 picks the start composition.
class NoveltyAtlasScene : public IEcopunkScene {
public:
	static constexpr const char* kSceneId = "novelty-atlas";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;

	explicit NoveltyAtlasScene(VideoPlaybackService& video) : video_(video) {}

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "NOVELTY ATLAS"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Not part of IEcopunkScene (frozen): ExperienceRuntime calls this on its own instance each frame.
	void setThemeColors(const ofColor& primary, const ofColor& secondary, const ofColor& accent) { engine_.setThemeColors(primary, secondary, accent); }
	void reset() override;
	void shutdown() override;


private:
	// HUD survey map (schematic.v1): the 12x7 activity grid, retained events and the region under inspection (novelty
	// compositions), or the sampled colour regions (Color Trays).
	const std::string& surveyMap() const;
	mutable symbio::Schematic surveyMap_;
	mutable float surveyMapAt_ = -1.f;
	natlas::MediaIn mediaIn() const;

	VideoPlaybackService& video_; // not owned: RuntimeServices' canonical instance
	natlas::Engine engine_;
	natlas::EffectBridge fxBridge_;
	bool didSetup_ = false, didShutdown_ = false, active_ = false;
	float activeSeconds_ = 0.f;
	uint64_t generation_ = 0;
};
