#pragma once

#include "CrtPhosphorPipeline.h"
#include "CrtRegistries.h"
#include "SceneContract.h"
#include "VideoPlaybackService.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

// CrtPhosphorScene — the green-phosphor CRT treatment (shared crt::Pipeline,
// also used by sketches/crt-phosphor) as an IEcopunkScene. Sixth scene of the
// normal-run ProductionRoster::Production (after Quadrant), per explicit user
// instruction. Harness rosters (BlobTemporal/ThreeScene/Full) are unchanged.
// Starting in it is opt-in via EXPERIENCE_RUNTIME_CRT_SCENE.
//
// Media: consumes ONLY the runtime's canonical VideoPlaybackService texture
// (currentTexture()); no player, no selection, no folder scan. NextMedia /
// PreviousMedia delegate to that service. Persistence history is cleared on
// activation, media change, and reset.
//
// Selectable state (scene-owned): three INDEPENDENT axes held in crt::Selection
// - composition mode (implemented modes only: 4), pixel structure (6) and colour
// palette (8; theme_primary_secondary is hidden because no scene-accessible
// theme API exists). They drive crt::Pipeline for real. The ONLY input path that
// exists today is SceneCommand::NextMode, which steps the COMPOSITION axis
// forward (wrapping); structure/palette have no contract-preserving command yet
// (see docs/reviews/crt-selectors-tier-c-proposal.md), so they are chosen at
// startup (EXPERIENCE_RUNTIME_CRT_MODE / _STRUCTURE / _PALETTE, stable ids).
//
// HUD: hudStatus() publishes SceneHudStatus.mode (composition; presented ONCE, in
// universal.media_title) plus structure/palette SceneMetrics; the CRT HUD profile renders
// the two PIXELS / PALETTE rows as one interactive selector group (no MODE row).
// No effect-activity producer.
// Desktop GL 2.1 only; Pi/GLES2 untested.
class CrtPhosphorScene : public IEcopunkScene {
public:
	static constexpr const char* kSceneId = "crt-phosphor";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;

	explicit CrtPhosphorScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;

	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }

	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "PHOSPHOR"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Axis 0 = PIXELS (structure), axis 1 = PALETTE; wraps. Dispatched by SceneManager::dispatchSceneOption.
	bool stepOption(int axisIndex, int delta) override;

	// Not part of IEcopunkScene (frozen): ExperienceRuntime calls this on its own instance each frame.
	// The pipeline's emission palette (Classic Mono and the other palette-driven looks) follows the theme: primary
	// is the dominant phosphor hue, secondary the restrained accent. Until called, the green fallback stands.
	void setThemeColors(const ofColor& primary, const ofColor& secondary) {
		auto hex = [](const ofColor& c) { return (unsigned(c.r) << 16) | (unsigned(c.g) << 8) | unsigned(c.b); };
		themePalette_ = crt::makePalette(hex(primary), hex(secondary), "theme");
		haveThemePalette_ = true;
	}
	void reset() override;
	void shutdown() override;


private:
	void clearHistory();
	void drawLean(const ofTexture* tex);
	bool useLean() const; // the selected look is the one the optimized pipeline draws

	VideoPlaybackService& video_; // not owned — RuntimeServices' canonical instance
	crt::Pipeline pipe_;          // full pipeline: every look except the optimized one
	crt::Pipeline lean_;          // optimized pipeline: quality set by crt::kProductionQuality (CrtRegistries.h)
	bool leanLastFrame_ = true;
	std::array<crt::Params, 3> presets_;
	int presetIdx_ = 0; // look preset: fixed REFERENCE (no selector in this slice)
	crt::Selection selection_;
	crt::Palette themePalette_;
	bool haveThemePalette_ = false;

	float time_ = 0.f;
	float dt_ = 1.f / 60.f;
	bool active_ = false;
	bool didSetup_ = false;
	bool didShutdown_ = false;

	std::optional<std::string> lastMediaId_;
	uint64_t lastActivationCount_ = 0;
	uint64_t historyClears_ = 0;
};
