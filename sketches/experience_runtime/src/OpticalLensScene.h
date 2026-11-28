#pragma once

#include "LensDirector.h"
#include "OpticalLensRenderer.h"
#include "SceneContract.h"
#include "SceneQualityRegistry.h"
#include "VideoPlaybackService.h"

#include <array>
#include <cstdint>
#include <string>

// OpticalLensScene - the shared video seen through up to 4 floating refractive glass lenses (circle + horizontal
// capsule), as an IEcopunkScene. Independent scene: consumes ONLY the runtime's canonical VideoPlaybackService
// texture (currentTexture(); NextMedia/PreviousMedia delegate to it). Registered unconditionally in the Production
// roster, above the Shared Effects Gallery / Raw Video tail; there is no enabling flag.
//
// Rendering: optlens::OpticalLensRenderer = ONE full-frame fragment pass sampling the video texture directly
// (no FBO, no readback, no per-frame allocation). Only the lens regions are refracted; the base video is
// otherwise unchanged. Desktop GL 2.1 / GLSL 1.20 only; Pi 3B+ NOT measured.
//
// Modes (SceneCommand::NextMode, wrapping; the runtime's modeAutoCycle schedules it - the scene never self-cycles).
// Each mode has exactly two dials (see LensDirector.h for the authoritative table):
//   0 portrait_capsule  SMEAR | REFRACT          4 metaballs       MERGE | SPEED
//   1 specimen_lens     MAGNIFY | SIZE           5 pill_rows       ANGLE | SPEED
//   2 drift_field       LENSES | DRIFT           6 bounce          BALLS | SPEED
//   3 rising_bubbles    RISE | BUBBLES
// HUD: the ACTIVE mode's two dials use the existing Tier-C option port (capabilities().optionAxes + stepOption), per-row
// scene metrics scene.optical.metric.c0/c1_label|value|pos, and a data-only `optical-lens` presentation profile in
// the shared interactive selector group - the same pipeline as Mosaic Assembly / Shred. 11 detents (0..10).
// Effects: none (no EffectActivityStatus producer -> HudFrameData.effects = nullopt).
// Quality (PROTOTYPE, adaptive::QualityTarget): "original" | "balanced" | "aggressive", orthogonal to the mode. Only
// rising_bubbles and pill_rows implement the reduced profiles (fewer visible lenses); every other mode renders "original"
// whatever is requested. The scene is deliberately NOT registered with the adaptive runtime: nothing calls this unless
// EXPERIENCE_RUNTIME_OPTICAL_QUALITY=balanced|aggressive selects a profile at setup for evaluation.
class OpticalLensScene : public IEcopunkScene, public adaptive::QualityTarget {
public:
	static constexpr const char* kProfileOriginal = "original";
	static constexpr const char* kProfileBalanced = "balanced";
	static constexpr const char* kProfileAggressive = "aggressive";

	static constexpr const char* kSceneId = "optical-lens";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;
	static constexpr int kDetents = 11;
	static constexpr uint32_t kDefaultSeed = 20261114u;

	explicit OpticalLensScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "OPTICAL LENS"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Axis 0/1 = the ACTIVE mode's two dials, 11 detents, clamped (no wrap).
	bool stepOption(int axisIndex, int delta) override;

	void reset() override;
	void shutdown() override;

	bool qualityTiersAvailable(std::string& whyNot) const override;
	std::string effectiveQualityProfile() const override;
	// Stores the request; the next update() starts fading lenses out or in. No lifecycle, layout or media change.
	bool applyQualityProfile(const std::string& profileId) override;


private:
	static bool modeHasQualityPaths(int mode) { return mode == 3 || mode == 5; } // rising_bubbles, pill_rows
	void applyDensity();

	VideoPlaybackService& video_; // not owned
	std::string requestedProfile_ = kProfileOriginal; // survives mode changes and reactivation
	optlens::OpticalLensRenderer renderer_;
	optlens::OpticalLensParams params_;
	LensDirector director_;
	std::array<float, 4> phases_{{0, 0, 0, 0}};
	uint32_t seed_ = kDefaultSeed;
	uint64_t generation_ = 0;
	float time_ = 0.f;
	int loggedPath_ = -1; // diagnostic log de-duplication (OC-004 A/B)
	bool active_ = false, didSetup_ = false, didShutdown_ = false, haveFrame_ = false, shaderOk_ = false;
};
