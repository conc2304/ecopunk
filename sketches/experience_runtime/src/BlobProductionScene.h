#pragma once

#include "BlobAnalysisDirector.h"
#include "BlobAnalysisOverlay.h"
#include "ThemeTint.h"
#include "BlobCalibrator.h"
#include "BlobDetectionProfileStore.h"
#include "BlobEffectBudget.h"
#include "BlobEffectPolicy.h"
#include "BlobSceneCore.h"
#include "SceneContract.h"
#include "SymbioticFrame.h"
#include "VideoPlaybackService.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// BlobProductionScene — Blob First Complete Production Migration: the
// first real IEcopunkScene implementation hosted by SceneManager/
// ExperienceRuntime (see SceneManager.h's installProductionScene()).
//
// Delegates all real visual/detection/effect work to BlobSceneCore (the
// same reusable core the standalone blob-region-prototype dev sketch
// drives — see that class's header comment); this adapter's own job is
// strictly: implement the frozen IEcopunkScene contract, own no state
// BlobSceneCore doesn't already own, and forward canonical shared-service
// data (video) without reconstructing it.
//
// Deliberately does NOT:
//   - own a VideoPlaybackService instance — see video_'s own comment.
//   - author a canonical videoeffects::EffectActivityStatus — no real
//     effect-execution owner object currently exists for Blob (per-fragment
//     treatments from the Blob-local effect budget, plus the fixed
//     desaturated background — not an owned activity-tracking object);
//     see the migration report's "Effects" section. HudFrameData.effects
//     stays std::nullopt for this scene until that ownership gap is
//     closed by an Architecture-reviewed decision.
//   - advertise Regenerate (no curated/proven-safe variant table exists
//     yet) or Reset (product direction: no visible reset/restart control)
//     as scene HUD commands.
//   - draw ofxGui, debug overlays, or any local HUD — production draw is
//     background + region fragments only (BlobSceneCore::draw()).
class BlobProductionScene : public IEcopunkScene {
public:
	static constexpr const char * kSceneId = "blob-region-prototype";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;

	// video: the ONE canonical VideoPlaybackService instance this runtime
	// owns (RuntimeServices::video()) — not owned here, must outlive this
	// object. Never a second/local instance: DEC-013 and this increment's
	// "no second decoder" constraint both require Blob to consume the
	// exact same instance ExperienceRuntime already publishes through
	// HudFrameData.video, not a Blob-private one that could show
	// different media than what HudFrameData.video reports.
	explicit BlobProductionScene(VideoPlaybackService & video);

	void setup(const SceneServices & services) override;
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
	// Re-hues the overlay's mint accent toward the theme primary (same saturation/brightness); the alert tone stays fixed.
	void setThemeColors(const ofColor& primary) {
		const ofColor t = themetint::rehue(ofColor(158, 255, 219), primary);
		overlay_.setAccent(ofFloatColor(t.r / 255.f, t.g / 255.f, t.b / 255.f, 1.f));
	}
	void reset() override;
	void shutdown() override;

	// Blob Post-Acceptance Hardening: development/test-only, Blob-local
	// resource/config instrumentation — not IEcopunkScene members, not a
	// shared contract. Every one of these forwards to an existing
	// BlobSceneCore/VideoRegionController/VideoRegionEffectRenderer getter
	// (see each method's own comment); nothing new is computed here.
	// Reached in test code via ExperienceRuntime::blobSceneForTesting().






private:
	SceneSemanticData buildSemanticData() const;

	VideoPlaybackService & video_; // not owned, see constructor comment
	BlobSceneCore core_;

	// Media-change palette generations (BlobEffectPolicy.h) and the
	// per-fragment effect budget (BlobEffectBudget.h). Both deliberately
	// survive activate()/reset(): the generation follows media identity,
	// and the budget's books are emptied by the fragments' own release
	// (VideoRegionController::reset() releases every fragment it drops).
	blobeffects::MediaGeneration mediaGeneration_;

	// Per-video detection presets (read-only in production).
	BlobDetectionProfileStore detectionProfiles_;
	BlobDetectionProfileStore localDetectionProfiles_; // device-local overlay (assets/local); wins over detectionProfiles_
	BlobDetectionProfileTracker detectionProfileTracker_;
	// On-device calibration of device-local clips that have no preset (see BlobCalibrator.h). One trial per loop.
	BlobCalibrator calibrator_;
	double lastVideoPosition_ = 0.0;
	uint64_t lastDetectorRuns_ = 0;
	// True once the calibrator has been told about the current clip (it needs the clip's duration, which the decoder
	// reports a few frames after the media changes), or when there is nothing to tell it.
	bool beginCalibrationClip();
	bool calibClipBegun_ = false;
	void applyCalibrationPreset(const blobcal::Candidate & c);
	blobbudget::EffectBudget budget_;

	// Real, scene-owned timing state for SceneSemanticData.timing — reset
	// on every activate()/reset(), never fabricated.
	// HUD region map (schematic.v1): tracked regions at their real positions; those with a fragment effect filled.
	const std::string& regionMap() const;
	mutable symbio::Schematic regionMap_;
	mutable float regionMapAt_ = -1.f;
	float activeSeconds_ = 0.0f;
	uint64_t generation_ = 0;
	// Scene & Pattern Navigation: index into the three background modes
	// (BlobProductionScene.cpp kBackgroundModes); 1 = Desaturated, the
	// production visual model. Persists across activations.
	int backgroundModeIndex_ = 1;
	void applyBackgroundMode();

	// Analysis Overlay mode (4th mode): an evolving instrument layer.
	// director_ decides compositions / background looks / growth / effect
	// palette epochs over time; overlay_ draws the annotations. Both are
	// inert (never updated or drawn) in the other three modes.
	bool analysisModeActive() const;
	void applyAnalysisState();                       // director_ -> core_/budget_ (+ change logging)
	void leaveAnalysisState();                       // restore production background/cap/palette
	void drawAnalysisOverlay(const ofRectangle & destRect);
	blobanalysis::Director director_;
	BlobAnalysisOverlay overlay_;
	std::vector<blobbudget::Treatment> baseBudgetTable_; // production table (incl. env weights override)
	int baseMaxFragments_ = 10;                          // production VideoRegionController cap
	float analysisTimeScale_ = 1.0f;                     // dev preview only, see setup()

	// Blob First Production Acceptance narrow patch: closes the "hidden
	// Reset" gap flagged by acceptance review — executeCommand() previously
	// had no lifecycle gating at all, so e.g. SceneCommand::Reset would
	// silently "succeed" (mutate core_ state) even if called before
	// setup() or after shutdown(). didSetup_/didShutdown_ are set once each
	// (setup()/shutdown()) and checked at the top of executeCommand(); see
	// that method's own comment. Deliberately NOT a full
	// FakeSceneLifecycleState-equivalent state machine (out of scope for a
	// narrow patch) — just enough to make command rejection in invalid
	// states correct and testable.
	bool didSetup_ = false;
	bool didShutdown_ = false;
};
