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
// Rendering: optlens::OpticalLensRenderer samples the video texture directly (no FBO, no readback): a cheap base
// pass, then the lens shader inside each lens rectangle with only the lenses that can reach it; Metaballs uses one
// full-frame pass. Desktop GL 2.1 / GLSL 1.20 only. ROCK Pi 4B (2026-11-28): every mode but Metaballs held 15 fps at
// original; Metaballs is disabled on ARM Linux (EXPERIENCE_RUNTIME_OPTICAL_DISABLED_MODES replaces that list).
// Raspberry Pi 3B+ NOT measured.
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
// Quality (adaptive::QualityTarget): "original" | "balanced" | "aggressive", orthogonal to the mode. Only
// rising_bubbles and pill_rows implement the reduced profiles (fewer visible lenses); every other mode renders
// "original" whatever is requested. Driven by the adaptive runtime (capability key = catalog mode ID) unless
// EXPERIENCE_RUNTIME_OPTICAL_TIERS=0.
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
	std::string qualityCapabilityKey() const override; // catalog ID of the composition being rendered
	std::string effectiveQualityProfile() const override;
	// Sets the lens limit at once; the following frames fade lenses out or in. No lifecycle, layout or media change.
	// A mode without reduced paths accepts "original" only.
	bool applyQualityProfile(const std::string& profileId) override;

	// Verification only (test/adaptive_desktop): lenses and area the renderer submitted for the last frame.
	const optlens::OpticalLensRenderer::Stats& renderStatsForTesting() const { return renderer_.lastStats(); }
	int activeLensCountForTesting() const { return director_.activeCount(); }

	// Modes that may not run: bit i = composition i. The scene skips them when cycling, reports them unavailable in its mode
	// catalog and refuses to select them. A mask that would disable every mode is ignored.
	void setDisabledModes(uint32_t mask);
	bool modeAllowed(int mode) const { return (disabledModes_ & (1u << LensDirector::wrap(mode))) == 0; }


private:
	static bool modeHasQualityPaths(int mode) { return mode == 3 || mode == 5; } // rising_bubbles, pill_rows
	void applyDensity();
	void stepMode(int direction); // next/previous allowed composition
	// Compositions that have not held 15 fps (95 % of frames) at original quality on the ARM Linux target.
	// Metaballs (4): 97.7 ms median, 110.8 ms p95 on a ROCK Pi 4B, 2026-11-28; the other six passed.
#if defined(__linux__) && (defined(__aarch64__) || defined(__arm__))
	static constexpr uint32_t kPlatformDisabledModes = 1u << 4;
#else
	static constexpr uint32_t kPlatformDisabledModes = 0u;
#endif
	uint32_t disabledModes_ = 0;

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
