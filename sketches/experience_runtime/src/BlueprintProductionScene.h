#pragma once

#include "BlueprintSceneCore.h"
#include "SceneContract.h"
#include "SymbioticFrame.h"
#include "VideoPlaybackService.h"

#include <cstdint>
#include <string>

// BlueprintProductionScene — Blueprint Emergence as the third real
// IEcopunkScene (BLUE-001). A thin adapter over BlueprintSceneCore (the same
// artwork the standalone blueprint_emergence sketch runs), driven by
// ExperienceRuntime/SceneManager into the runtime-owned scene FBO.
//
// Media: reads the runtime's single canonical VideoPlaybackService (injected,
// not owned) and, like the standalone sketch, requests one canonical advance
// (VideoPlaybackService::advanceAtBoundary())
// per composition-cycle start (none for the cycle activation starts). The
// runtime suspends the service's timer-driven auto-advance while this scene
// is live, so the cycle is the only cadence; Shared Video still decides which
// media comes next (history, shuffle, resume windows).
//
// Effects: per-fragment ShaderLibrary effects are artwork-internal; there is
// no canonical EffectActivityStatus producer for this scene, so it registers
// without an effect source (HudFrameData.effects = nullopt), same as Blob.
//
// Not constructed here at all: hud_overlay glitch panel, occupancy debug,
// fps/debug text, raw debug keys (they live only in the standalone ofApp).
class BlueprintProductionScene : public IEcopunkScene {
public:
	static constexpr const char* kSceneId = "blueprint_emergence"; // matches HudPresentationProfile's flexible profile
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;
	// Media cadence: one canonical advance per composition cycle; the runtime
	// keeps Shared Video's timer-driven auto-advance off while this scene is
	// the live owner (ExperienceRuntime::applyMediaCadence()).
	static constexpr bool kMediaAdvancesAtCycleBoundary = true;

	explicit BlueprintProductionScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;

	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override;

	std::string sceneId() const override;
	std::string displayName() const override;

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;

	// Not part of IEcopunkScene (frozen): ExperienceRuntime calls this on its own instance each frame.
	void setThemeColors(const ofColor& primary, const ofColor& secondary, const ofColor& accent) { core_.setThemeColors(primary, secondary, accent); }
	void reset() override;
	void shutdown() override;


private:
	// HUD cycle timeline (schematic.wide.v1): the five drawing phases with the running one marked and its progress.
	const std::string& cycleTimeline(int phase, std::optional<float> progress, int fragments, int zoneA, int zoneB) const;
	mutable symbio::Schematic timeline_;
	mutable float timelineAt_ = -1.f;
	SceneSemanticData buildSemanticData() const;

	VideoPlaybackService& video_; // not owned — RuntimeServices' canonical instance
	BlueprintSceneCore core_;

	float activeSeconds_ = 0.0f;
	uint64_t generation_ = 0;

	bool didSetup_ = false;
	bool didShutdown_ = false;
};
