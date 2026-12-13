#pragma once

#include <functional>
#include <random>

#include "AllocationCounter.h"
#include "BlobProductionScene.h"
#include "BlueprintProductionScene.h"
#include "FragmentProductionScene.h"
#include "QuadrantProductionScene.h"
#include "CrtPhosphorScene.h"
#include "PhosphorContoursScene.h"
#include "RawVideoScene.h"
#include "ShredReconstructionScene.h"
#include "MorphogenicAtlasScene.h"
#include "MosaicAssemblyScene.h"
#include "OpticalLensScene.h"
#include "SpatialFragmentationScene.h"
#include "SymbioticOpticsScene.h"
#include "TemporalSeismographScene.h"
#include "NoveltyAtlasScene.h"
#include "SharedEffectsGalleryScene.h"
#include "HudCompositorBridge.h"
#include "HudCatalogOverlay.h" // HUD-007 catalog model, overlay and thumbnail cache
#include "HudFrameData.h"
#include "ExperienceSettingsPage.h"
#include "MediaPortalSession.h"
#include "MediaImportScreen.h"
#include "RemovableWatch.h"
#include "MediaUploadScreen.h"
#include "InstallationControl.h"
#include "SystemClockService.h"
#include "AdaptiveQualityRuntime.h"
#include "InputRouter.h"
#include "PresentationTransform.h"
#include "TypographyPlayground.h"
#include <map>
#include "AppearancePage.h"
#include "HudSkinSchedule.h"
#include "MinimalTheme.h"
#include "ShellTheme.h"
#include "ClipActivity.h"
#include "HudLogCapture.h"
#include "RuntimeServices.h"
#include "SceneContract.h"
#include "SceneManager.h"
#include "SceneColorSeries.h"
#include "CpuRawAcquisition.h"
#include "SceneActivityProbe.h" // OC-004 diagnostic, opt-in
#include "TemporalProductionScene.h"
#include "WallClockSampler.h"

#include "ofFbo.h"
#include <filesystem>
#include <memory>
#include "ofImage.h"

// ExperienceRuntime — top-level owner, per Scene-HUD-Contract-v1.md §4's
// sibling-system diagram:
//
//     ExperienceRuntime
//     ├── SceneManager
//     ├── HudCompositor        (HudCompositorBridge — Engineering Session 2's
//     │                          thin bridge to the real, shared
//     │                          hudpresent::HudWireframeRenderer; see that
//     │                          class's own header comment)
//     ├── InputRouter
//     └── RuntimeServices
//
// Owns the scene output FBO unambiguously, assembles and owns the current
// HudFrameData (never SceneManager/IEcopunkScene/RuntimeServices — see
// HudFrameData.h), and owns window/frame-rate/fullscreen/exit.
//
// update()+draw() together implement this task's exact required logical
// order (adapted into openFrameworks' idiomatic separate update()/draw()
// callbacks — see the two methods' own comments for exactly where each
// numbered step lands):
//
//   1. Resolve raw input.
//   2. Dispatch accepted RuntimeCommand and SceneCommand values.
//   3. SceneManager advances any scene transition (RT-003) and, on live
//      frames only, updates the active scene.
//   4. SceneManager captures SceneHudStatus exactly once (live frames only).
//   5. Obtain cached SceneCapabilities.
//   6. Obtain SceneManagerStatus.
//   7. Update and capture RuntimeServices/RuntimeTelemetry.
//   8. Capture VideoPlaybackStatus (RuntimeServices, already updated step 7).
//   9. Capture the authoritative EffectActivityStatus exactly once
//      (Architecture-Closure Session, DEC-015) — a separate pull from
//      step 4, never derived from SceneHudStatus::activeEffects.
//  10. Bind and clear the runtime-owned scene FBO (live frames only —
//      transition-only frames retain the outgoing scene's last frame).
//  11. SceneManager calls drawToCurrentTarget().
//  12. SceneRenderGuard restores the approved GL baseline.
//  13. Unbind the scene FBO.
//  14. Construct SceneFrame.
//  15. Assemble one immutable HudFrameData.
//  16. Pass const HudFrameData& to HudCompositorBridge (one production draw).
//  17. Present.
class ExperienceRuntime {
public:
	// Blob First Complete Production Migration: blobScene_ below binds a
	// reference to runtimeServices_.video() at construction time (the one
	// canonical VideoPlaybackService instance — valid immediately, since
	// RuntimeServices default-constructs its VideoPlaybackService member
	// regardless of whether RuntimeServices::setup() has run yet), so an
	// explicit constructor is required. See member declaration order below
	// (runtimeServices_ before blobScene_/temporalScene_ — C++ initializes
	// members in declaration order, not initializer-list order).
	ExperienceRuntime();

	// RT-003: registers the real production scene pair — BlobProductionScene
	// then TemporalProductionScene (fixed, deterministic NextScene ring
	// order) — in SceneManager's registry, both simultaneously, and selects
	// the startup scene. Caller-controlled (not called automatically inside
	// setup() below) so GlRestorationHarness's existing FakeScene-only proofs
	// keep running unmodified: ofApp only calls one of these when that
	// harness is NOT requested, and it MUST be called before setup().
	//
	// Blob has no approved canonical effect producer: it is registered with
	// no effect source, so its frames publish HudFrameData.effects =
	// std::nullopt directly (no FakeScene involvement). Temporal's source is
	// its real TFEffectPicker-backed currentEffectActivitySnapshot().
	//
	// installBlobProductionScene() starts in Blob (the default normal run and
	// RT-002's deterministic startup); installTemporalProductionScene()
	// registers the same roster but starts in Temporal (the
	// EXPERIENCE_RUNTIME_TEMPORAL_SCENE run and TemporalLifecycleHarness);
	// installBlueprintProductionScene() starts in Blueprint.
	//
	// Roster (NextScene ring order), fixed registry order Blob, Temporal,
	// Blueprint, Fragment, Quadrant, CrtPhosphor:
	//   Full         — [Blob, Temporal, Blueprint, Fragment, Quadrant]: the
	//                  normal run and the full-ring circuit proof.
	//   ThreeScene   — [Blob, Temporal, Blueprint] (BLUE-001): the ring the
	//                  Blueprint roster/HUD, parity-soak and RT-005 harnesses
	//                  were accepted against (each asserts that registry).
	//   BlobTemporal — [Blob, Temporal]: the original two-scene ring RT-002's
	//                  TwoSceneAcceptanceHarness and RT-003's
	//                  SceneSwitchHarness were accepted against (both assert
	//                  exactly that registry and step '['/']' assuming it).
	//   Production   — [Blob, Temporal, Blueprint, Fragment, Quadrant, CrtPhosphor, SharedEffectsGallery]:
	//                  the NORMAL (non-harness) run only. Every accepted harness keeps
	//                  the ring it was accepted against (Full stays five scenes).
	enum class ProductionRoster { BlobTemporal, ThreeScene, Full, Production };

	void installBlobProductionScene(ProductionRoster roster = ProductionRoster::Full) {
		installProductionScenes(BlobProductionScene::kSceneId, roster);
	}
	void installTemporalProductionScene(ProductionRoster roster = ProductionRoster::Full) {
		installProductionScenes(TemporalProductionScene::kSceneId, roster);
	}
	void installBlueprintProductionScene(ProductionRoster roster = ProductionRoster::Full) {
		installProductionScenes(BlueprintProductionScene::kSceneId, roster);
	}
	void installFragmentProductionScene() {
		installProductionScenes(FragmentProductionScene::kSceneId, ProductionRoster::Full);
	}
	void installQuadrantProductionScene() {
		installProductionScenes(QuadrantProductionScene::kSceneId, ProductionRoster::Full);
	}
	// CRT Phosphor, sixth scene of the normal-run (Production) roster, appended
	// after Quadrant. Starting here is opt-in (EXPERIENCE_RUNTIME_CRT_SCENE).
	void installCrtPhosphorProductionScene() {
		installProductionScenes(CrtPhosphorScene::kSceneId, ProductionRoster::Production);
	}
	// Shared Effects Gallery, seventh scene of the normal-run (Production) roster, appended after CRT
	// Phosphor. Starting here is opt-in (EXPERIENCE_RUNTIME_FX_SCENE).
	void installSharedEffectsGalleryProductionScene() {
		installProductionScenes(SharedEffectsGalleryScene::kSceneId, ProductionRoster::Production);
	}
	// Phosphor Contours: eighth scene of the normal-run (Production) roster, after the Shared Effects Gallery
	// (registered without any flag). Starting here is opt-in (EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE).
	void installPhosphorContoursProductionScene() {
		installProductionScenes(PhosphorContoursScene::kSceneId, ProductionRoster::Production);
	}
	// Raw Video: ALWAYS the last scene of the normal-run (Production) roster (registered without
	// any flag). Starting here is opt-in (EXPERIENCE_RUNTIME_RAW_VIDEO_SCENE).
	void installRawVideoProductionScene() {
		installProductionScenes(RawVideoScene::kSceneId, ProductionRoster::Production);
	}
	// Tenth scene: Shred Reconstruction (14-mode fragment collage). Starting here is opt-in
	// (EXPERIENCE_RUNTIME_SHRED_SCENE); it is registered last in the Production roster so the existing ring order is unchanged.
	void installShredReconstructionProductionScene() {
		installProductionScenes(ShredReconstructionScene::kSceneId, ProductionRoster::Production);
	}
	// Mosaic Assembly: registered unconditionally in the Production roster (after Shred). EXPERIENCE_RUNTIME_MOSAIC_SCENE
	// only chooses it as the STARTUP scene, exactly like the other scenes' opt-in startup selectors; it gates nothing.
	void installMosaicAssemblyProductionScene() { installProductionScenes(MosaicAssemblyScene::kSceneId, ProductionRoster::Production); }
	// Morphogenic Atlas: registered unconditionally in the Production roster (above the Gallery/Raw tail). Dev-only startup
	// selection (EXPERIENCE_RUNTIME_MORPHO_SCENE); gates nothing.
	void installMorphogenicAtlasProductionScene() { installProductionScenes(MorphogenicAtlasScene::kSceneId, ProductionRoster::Production); }
	// Dev-only startup selection (EXPERIENCE_RUNTIME_OPTICAL_SCENE); gates nothing.
	void installSpatialFragmentationProductionScene() { installProductionScenes(SpatialFragmentationScene::kSceneId, ProductionRoster::Production); }
	void installOpticalLensProductionScene() { installProductionScenes(OpticalLensScene::kSceneId, ProductionRoster::Production); }
	void installSymbioticOpticsProductionScene() { installProductionScenes(SymbioticOpticsScene::kSceneId, ProductionRoster::Production); }

	// Temporal Seismograph: registered unconditionally in the Production roster (after Optical Lens, above the Gallery/Raw tail).
	// Dev-only startup selection (EXPERIENCE_RUNTIME_SEISMOGRAPH_SCENE); gates nothing.
	void installTemporalSeismographProductionScene() { installProductionScenes(TemporalSeismographScene::kSceneId, ProductionRoster::Production); }

	// Novelty Atlas: registered unconditionally in the Production roster (after Temporal Seismograph, above the Gallery/Raw tail).
	// Dev-only startup selection (EXPERIENCE_RUNTIME_ATLAS_SCENE); gates nothing.
	void installNoveltyAtlasProductionScene() { installProductionScenes(NoveltyAtlasScene::kSceneId, ProductionRoster::Production); }




	void setup();
	void update(float dt);
	void draw();
	void exit();

	void keyPressed(int key);
	// Any pointer/device press (ofApp mouse events) — exits IMMERSIVE.
	// (x, y) are framebuffer pixels (OF's mouse space); RT-007 maps them
	// through the inverse final presentation transform to canvas pixels.
	void pointerPressed(float x = -1.0f, float y = -1.0f);

	// RT-007: the final presentation transform used for the current frame
	// (canonical 1280x720 composition -> physical framebuffer, contain).
	const PresentationTransform& presentationTransform() const { return presentation_; }

	const HudFrameData& currentHudFrameData() const { return currentHudFrameData_; }

	// -- Installation Controls & ENERGY v0.1 -----------------------------
	// The one validated request interface (keyboard/HUD today, a future
	// local REST server tomorrow). submit: runtime thread only, applied
	// immediately (fullscreen/scene work still happens at the next frame's
	// start). enqueue: thread-safe, drained by the runtime thread at the
	// start of update() — no other thread touches scenes, decoders or GL.
	installation::Result submitInstallationRequest(const installation::Request& r) { return installation_.submit(r); }
	void enqueueInstallationRequest(const installation::Request& r) { installation_.enqueue(r); }
	// Settings file. Call before setup(); "" = no load/save (harness runs).
	void setInstallationSettingsPath(std::string path) { installationSettingsPath_ = std::move(path); }
	// Saved typography preset applies to normal runs only; harnesses keep the
	// stock HUD fonts their pixel measurements are baselined on (the dev
	// playground env still forces it on).
	void setTypographyPresetEnabled(bool enabled) { typographyPresetEnabled_ = enabled; }
	// Day/night HUD skin schedule (assets/hud/skins/skin-schedule.json):
	// normal runs only — harnesses keep their explicit skin selection.
	void setSkinScheduleEnabled(bool enabled) { skinScheduleEnabled_ = enabled; }
	uint64_t frameNumber() const { return frameNumber_; }

	// -- Render quality (Settings: dynamic | original | balanced | performance) -------------------------------------
	// Created by setup(). EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=0 stops automatic changes; fixed choices still apply.
	// EXPERIENCE_RUNTIME_OPTICAL_TIERS=0 leaves Optical Lens at its authored density.
	// EXPERIENCE_RUNTIME_MOSAIC_TIERS=1 / EXPERIENCE_RUNTIME_SHRED_TIERS=1 register that scene's unqualified
	// render-scale profiles (both off by default).
	const adaptive::AdaptiveQualityRuntime* adaptiveQuality() const { return adaptive_.get(); }
	// Verification only (test/adaptive_desktop). Call the first two before setup(). The metrics override REPLACES
	// real telemetry with injected values; no production path sets it.
	void setAdaptiveConfigForTesting(const adaptive::Config& c) { adaptiveConfigOverride_ = c; }
	void setAdaptiveMetricsOverrideForTesting(std::function<adaptive::Metrics(double now)> f) { adaptiveMetricsOverride_ = std::move(f); }
	PhosphorContoursScene& phosphorContoursForTesting() { return phosphorContoursScene_; }
	OpticalLensScene& opticalLensForTesting() { return opticalLensScene_; }
	SymbioticOpticsScene& symbioticOpticsForTesting() { return symbioticOpticsScene_; }
	MosaicAssemblyScene& mosaicForTesting() { return mosaicAssemblyScene_; }
	MorphogenicAtlasScene& morphogenicForTesting() { return morphogenicAtlasScene_; }
	ShredReconstructionScene& shredForTesting() { return shredReconstructionScene_; }
	const VideoPlaybackService& videoForTesting() const { return runtimeServices_.video(); }



	// Architecture-Closure Session: HUD-ONLY allocation delta, isolated
	// from the whole-process AllocationCounter measurement
	// GlRestorationHarness already reports (Development Stream 1 §14) —
	// this reads alloccounter's counters immediately before and after
	// ONLY the hudCompositorBridge_.update()+draw() calls in draw()
	// below, excluding SceneManager/RuntimeServices/video-decode work
	// that happens earlier in the same frame. Reuses the SAME global
	// counter (no second instrumentation subsystem) — isolation comes
	// from WHERE the before/after reads are taken, not a different
	// mechanism. Counting itself must still be enabled externally
	// (alloccounter::setEnabled(true), same as today) for these to be
	// meaningful; both stay 0 when disabled.
	long long lastHudOnlyNewCount() const { return lastHudOnlyNewCount_; }
	long long lastHudOnlyDeleteCount() const { return lastHudOnlyDeleteCount_; }



	// RT-003 evidence counters — test/report instrumentation only, never read
	// by production logic.
	struct PresentationCounters {
		uint64_t hudFrameDataAssemblies = 0;
		uint64_t hudDraws = 0;
		uint64_t liveSceneFrames = 0;   // the active scene drew into sceneFbo_ this frame
		uint64_t staticSceneFrames = 0; // transition-only: sceneFbo_ retained the last outgoing frame
		uint64_t sceneFboAllocations = 0; // every allocate(), including setup()'s
		uint64_t sceneFboSwitchReallocations = 0; // incoming native size differed on activation
		// RT-007: frames presented through the canonical composition FBO
		// (framebuffer != 1280x720) vs drawn directly; and its allocations
		// (expected: at most 1 per process — never on resize).
		uint64_t composedPresentationFrames = 0;
		uint64_t directPresentationFrames = 0;
		uint64_t presentationFboAllocations = 0;
	};



	// Provisional development frame rate. NOT the Raspberry Pi 3B
	// production target — the six existing runtime scenes set 24/30/unset
	// inconsistently (see the placement/readiness probe §6). This value
	// exists only so the scaffold runs at a sane, centralized rate during
	// development; the real target is Roadmap Phase 9 (Raspberry Pi
	// Build, Deployment, and Baseline Profiling) work, not decided here.
	static constexpr float kProvisionalDevelopmentFrameRateFps = 30.0f;

	// -- Interactive HUD region: option port ---------------------------------------------------
	// The ONE place a Left/Right value step leaves the HUD. `row` = the selected row of the
	// scene's declared selector group, `delta` = +/-1 (the scene wraps). The constructor installs
	// the production port: SceneManager::dispatchSceneOption (the approved Tier C extension,
	// docs/reviews/crt-selectors-tier-c-proposal.md). The region is available only while the
	// active scene ADVERTISES enough option axes; clearing the port makes it unavailable. Never a
	// concrete-scene cast.
	void setRegionOptionSink(std::function<bool(int row, int delta)> sink) { regionOptionSink_ = std::move(sink); }

private:
	void establishGlobalRenderingBaseline();
	void handleRuntimeCommand(RuntimeCommand command);
	void handleFocusInput(const HudFocusInput& input);
	// HUD-007: Left/Right on a focused selector. False (not consumed) unless a selector holds focus.
	bool handleSelectorInput(DpadInput input);

public:
	// Playable HUD Menu v0.1 — last focus activation, for logs/harness only.
	struct FocusActivationRecord {
		std::string region;      // focused control, "" if none focused
		std::string command;     // command dispatched, "" if none
		bool refused = false;    // focused control not enabled -> nothing dispatched
		bool accepted = false;   // result from the existing command path
		uint64_t serial = 0;     // increments on every Activate input
	};

	// Verification only (test/hud_selector_desktop): read-only views, no production caller.
	const FocusActivationRecord& lastFocusActivationForTesting() const { return lastFocusActivation_; }
	const HudCompositorBridge& hudForTesting() const { return hudCompositorBridge_; }
	bool settingsOpenForTesting() const { return settingsPage_.isOpen(); }
	bool appearanceOpenForTesting() const { return appearancePage_.isOpen(); }
	const appearance::Page& appearanceForTesting() const { return appearancePage_; }
	// Preview capture / harness: apply a theme by stable id through the same path as Use now, without a hold.
	bool applyThemeForTesting(const std::string& id) { return applySystemMode(id, "harness"); }
	std::vector<appearance::Theme> appearanceInventoryForTesting() const { return appearanceInventory(); }
	void setClockForTesting(std::function<std::time_t()> f) { clockOverride_ = std::move(f); }
	const rotation::CollectionState& collectionForTesting(int ci) const { return installation_.settings().collections[ci]; }
	std::string currentSkinForTesting() const { return currentSkin_; }
	std::string systemModeForTesting() const { return installation_.settings().systemMode; }
	// HUD-007 catalog (tests / thumbnail capture): read-only state, and the owners' direct selection.
	const hudpresent::HudCatalogModel& catalogForTesting() const { return catalog_; }
	const hudpresent::HudThumbnailCache& thumbnailsForTesting() const { return thumbnails_; }
	SceneManager& sceneManagerForTesting() { return sceneManager_; }
	std::vector<VideoPlaybackService::CatalogItem> mediaCatalogForTesting() const { return runtimeServices_.video().catalogItems(); }
	bool selectMediaForTesting(const std::string& id) { return runtimeServices_.video().select(id); }
	const ofTexture& sceneTextureForTesting() const { return sceneFbo_.getTexture(); }

private:
	// HUD-007 Stage 2: the one visual catalog. Lists, current item and every selection come from the
	// owners (SceneManager, the active scene, Shared Video); this only presents and dispatches.
	std::vector<hudpresent::HudCatalogItem> catalogItemsFor(hudpresent::HudSelectorKind kind) const;
	bool openCatalog(hudpresent::HudSelectorKind kind);
	void closeCatalog(const char* why);
	bool handleCatalogKey(int key);
	void activateCatalogItem();
	void tickCatalog();
	hudpresent::HudCatalogModel catalog_;
	mutable hudpresent::HudThumbnailCache thumbnails_;
	std::string catalogSceneId_;      // the scene whose modes are listed
	double catalogOpenedAt_ = -1.0;   // the opening Enter's key-repeat must not activate a tile
	double catalogClosedAt_ = -1.0;   // the closing Enter must not re-open it
	double catalogInputAt_ = -1.0;    // idle close
	FocusActivationRecord lastFocusActivation_;
	void installProductionScenes(const std::string& startupSceneId, ProductionRoster roster);

	// Per-scene Shared Video cadence, applied every frame from SceneManager's
	// live owner: a scene listed here drives media changes itself with
	// next() at its own boundaries, so timer-driven auto-advance is off while
	// it is live; every other state (other scenes, transitions, a failed
	// activation, shutdown) gets normal automatic advance back — with a fresh
	// dwell window (VideoPlaybackService::setAutomaticAdvanceEnabled()).
	void applyMediaCadence(bool liveThisFrame);
	void enterImmersive();
	bool exitImmersiveOnInput();
	void drawImmersiveScene() const;
	void loadInstallationSettings();
	void saveInstallationSettings();
	void applyOrbitSettingsToHud();                     // OC-005 Stage 2: committed selection -> HUD
	void commitOrbitObservation(hudpresent::OrbitObs which); // OC-005 Stage 2: Done -> installation settings
	// -- Experience Settings page v0.1 -----------------------------------
	void openSettingsPage();
	// Admin > Appearance (theme gallery + Light/Dark schedule). Opens above the Settings page and returns to it.
	void openAppearancePage();
	void closeAppearancePage();
	bool handleAppearanceKey(int key);
	void performAppearanceAction(const appearance::Action& action);
	void refreshAppearanceContext();
	std::vector<appearance::Theme> appearanceInventory() const;
	void useThemeNow(const std::string& themeId);
	void resumeSchedule();
	// The scheduled look for a period WITHIN the current presentation: skins -> the period's scheduled skin
	// (systemMode "auto"); minimal -> the same hue in that period's group.
	void applyScheduledLook(HudSkinSchedule::Period period, const std::string& reason);
	void applyInstalledSchedule();   // installation-saved Light/Dark times override the skin-schedule.json defaults
	void resolveStartupLook();
	void endManualHold();
	void setStatusAppearance(const std::string& s, bool failed) { appearanceStatus_ = s; appearanceStatusFailed_ = failed; }
	void closeSettingsPage();
	bool handleSettingsKey(int key); // true = consumed (every key is, while open)
	void performSettingsAction(const settingspage::Action& action);
	// -- Media Management > Upload Media (on-demand LAN upload portal, a separate process) --
	void openUploadScreen();
	void requestMaintenance();
	void closeUploadScreen();          // stops the portal process (always reaped) and hides the screen
	bool handleImportKey(int key);
	void openImportScreen();
	void closeImportScreen();
	void tickImportScreen();
	bool importAvailable(std::string& why) const;
	bool handleUploadKey(int key);     // true = consumed (every key is, while the screen is open)
	void tickUploadScreen();
	bool uploadPortalAvailable(std::string& why) const;
	void refreshSettingsContext(bool rereadOsClock);
	void tickInstallation(float dt);
	InstallationStatus buildInstallationStatus() const;
	std::vector<std::string> boundaryDrivenMediaScenes_;

	// RT-003: on the frame an incoming scene's activation succeeds, reallocate
	// the runtime-owned scene FBO iff its native size differs. Clears the
	// published SceneFrame texture reference first so no consumer can read a
	// texture that is being replaced. Never called on any other frame — a
	// per-frame auto-resize would undo GlRestorationHarness's deliberate
	// forced-size proof.
	void reallocateSceneFboForActiveSceneIfNeeded();

	ofFbo sceneFbo_;
	uint64_t sceneColorGeneration_ = 0; // bumps on every scene activation
	std::string sceneColorSceneId_;     // scene identity of the current generation
	// CPU RAW colour acquisition (decoder-resident pixels).
	cpuraw::Sampler cpuRaw_;
	rawvideo::Gate cpuRawGate_;       // eligibility / generations
	scenecolorsampling::SnapshotPublisher cpuRawPublisher_;
	std::string cpuRawMediaId_;
	bool cpuRawStats_ = false;
	double cpuRawLastLogAt_ = 0.0;
	void sampleCpuRaw();
	// OC-004 visual-activity probe: diagnostic only, inert unless EXPERIENCE_RUNTIME_SCENE_ACTIVITY_PROBE is set.
	sceneactivity::SceneActivityProbe sceneActivityProbe_;
	sceneactivity::VisualActivityPublisher sceneVisualActivityPublisher_; // OC-004: immutable snapshot -> HudFrameData::sceneVisualActivity
	// OC-004 cost-effective path: per-clip activity curves measured offline (assets/shared/clip-activity/), looked up at
	// the shared video's playhead. Publishes scene.visual.activity with no GL work; the live probe above wins when enabled.
	// append: add this file's curves to the ones already loaded (the device-local file after the deployed one).
	void loadClipActivity(const std::string& path, bool append = false);
	clipactivity::ClipActivityIndex clipActivityIndex_;
	clipactivity::ClipActivityFeeder clipActivity_{clipActivityIndex_};
	bool clipActivityEnabled_ = false; // curves loaded and EXPERIENCE_RUNTIME_CLIP_ACTIVITY != 0
	// RT-007: canonical 1280x720 composition target (scene viewport + shell +
	// HUD), allocated lazily the first time the framebuffer is not exactly
	// 1280x720 and never reallocated on resize; then scaled once to the
	// physical framebuffer. Unused (not even allocated) in a 1280x720 window.
	// Development-only Live Typography Playground: constructed only when
	// EXPERIENCE_RUNTIME_TYPOGRAPHY_PLAYGROUND=1 (never in production).
	std::unique_ptr<TypographyPlayground> typography_;
	ofFbo presentationFbo_;
	PresentationTransform presentation_;
	glm::vec2 lastPointerCanvas_{-1.0f, -1.0f};
	void drawComposition();               // the canonical-canvas HUD composition, into the current target
	// Global software brightness: the runtime OWNS the value (installation_.settings().brightness) and the final
	// attenuation. tickBrightness() eases the applied value toward it and debounces persistence; the overlay is one
	// screen-space black quad after every other draw (skipped at 100 %). No FBO, no readback, no scene shader change.
	void tickBrightness(float dt);
	void drawBrightnessOverlay() const;
	bool stepBrightness(int dir);          // HUD gauge Left/Right: next strictly higher/lower detent
	float brightnessApplied_ = -1.0f;      // eased value actually drawn; <0 = not initialised (first frame snaps: no startup flash)
	double brightnessSaveDueAt_ = -1.0;    // steady-clock time the debounced save fires; <0 = none pending
	void presentComposedFrame();          // presentationFbo_ -> framebuffer (contain, one draw)
	uint64_t frameNumber_ = 0;

	// Captured at the top of update(float dt) (step 3-7's own dt) and
	// reused in draw() (step 14) to call HudCompositorBridge::update() —
	// openFrameworks' draw() callback itself takes no dt parameter, and
	// this class deliberately does not call ofGetLastFrameTime() a second
	// time (which could observably differ from the dt this frame's
	// SceneManager/RuntimeServices update already advanced by).
	float lastDt_ = 0.0f;

	SceneManager sceneManager_;
	InputRouter inputRouter_;
	RuntimeServices runtimeServices_;
	HudCompositorBridge hudCompositorBridge_;

	// The first real production scene — see class header comment and
	// setup() for installation into sceneManager_. Constructed here
	// (member declaration order, not the constructor body) bound to
	// runtimeServices_.video(); must stay declared after runtimeServices_.
	BlobProductionScene blobScene_;

	// Temporal Production Scene #2 Migration: the second real production
	// scene, same construction-order rule as blobScene_ above (must stay
	// declared after runtimeServices_). RT-003: registered alongside
	// blobScene_ (see installProductionScenePair()); set up lazily, at most
	// once, the first time it becomes active.
	TemporalProductionScene temporalScene_;

	// BLUE-001: the third real production scene, same construction-order
	// rule (declared after runtimeServices_); set up lazily on first switch.
	BlueprintProductionScene blueprintScene_;

	// RT-006: Fragment Trail, the fourth real production scene, same
	// construction-order rule (declared after runtimeServices_); set up lazily
	// on first switch.
	FragmentProductionScene fragmentScene_;

	// Quadrant Crosshair: the fifth real production scene, same
	// construction-order rule (declared after runtimeServices_); set up lazily
	// on first switch.
	QuadrantProductionScene quadrantScene_;

	// CRT Phosphor: sixth scene of the Production roster, same construction-order
	// rule (declared after runtimeServices_); set up lazily on first switch.
	CrtPhosphorScene crtPhosphorScene_;
	PhosphorContoursScene phosphorContoursScene_;
	RawVideoScene rawVideoScene_;
	ShredReconstructionScene shredReconstructionScene_;
	MosaicAssemblyScene mosaicAssemblyScene_;
	MorphogenicAtlasScene morphogenicAtlasScene_;
	OpticalLensScene opticalLensScene_;
	SpatialFragmentationScene spatialFragmentationScene_;
	SymbioticOpticsScene symbioticOpticsScene_;
	TemporalSeismographScene temporalSeismographScene_;
	NoveltyAtlasScene noveltyAtlasScene_;
	SharedEffectsGalleryScene sharedEffectsGalleryScene_;

	// Render quality; see adaptiveQuality(). Declared after the scenes it points at.
	void setupAdaptiveQuality();
	std::unique_ptr<adaptive::AdaptiveQualityRuntime> adaptive_;
	std::optional<adaptive::Config> adaptiveConfigOverride_;
	std::function<adaptive::Metrics(double)> adaptiveMetricsOverride_;
	uint64_t adaptiveActivationSerial_ = 0;
	bool adaptiveIgnoreTemperature_ = false; // synthetic vitals: the reported GPU temperature is fake

	bool productionScenesInstalled_ = false;

	// The one current aggregate — replaced once per completed runtime
	// frame in draw(), valid for the whole compositor draw call, passed
	// only by const&. Contains value snapshots, not references to mutable
	// scene/service state; SceneFrame::texture is the sole intentional
	// non-owning reference (into sceneFbo_, which outlives every frame).
	HudFrameData currentHudFrameData_;

	// HUD Clock v0.1: sole producer of HudFrameData::wallClock.
	wallclock::WallClockSampler wallClockSampler_;

	// Installation Controls & ENERGY v0.1: sole owner of installation
	// settings, the scene auto-cycle schedule and ENERGY.
	installation::Controller installation_;
	std::string installationSettingsPath_;
	bool typographyPresetEnabled_ = true;
	// Experience Settings page: runtime-owned overlay (not a scene). The page
	// model holds no settings; it reads installation_ and SystemClockService.
	settingspage::Page settingsPage_;
	appearance::Page appearancePage_;
	std::vector<appearance::Theme> appearanceThemes_;  // inventory snapshot taken when the page opens
	std::string appearanceStatus_;
	bool appearanceStatusFailed_ = false;
	double lastAppearanceOkAt_ = -1.0;
	bool envSkinPinned_ = false;                        // EXPERIENCE_RUNTIME_HUD_SKIN fixes the skin: no schedule, no hold
	mediaportal::Session portal_;
	mediaportal::Session importSvc_;          // tools/media-import/import_service.py (browse mode next to the experience)
	mediaimport::Model importScreen_;
	mediaimport::Status importStatus_;        // last parsed record, or a synthetic Error when the service could not start
	bool importEverStarted_ = false;
	double importCloseRequestedAt_ = -1.0;
	double lastImportOkAt_ = -1.0;
	std::string importLocalNote_;             // runtime-side notice (for example: processing needs the supervisor)
	removable::Watch removableWatch_;         // passive drive detection (names only)
	uploadscreen::Model uploadScreen_;
	mediaportal::Status portalStartFailure_; // shown when the portal process could not even be started
	bool portalEverStarted_ = false;
	double portalCloseRequestedAt_ = -1.0;
	double lastUploadOkAt_ = -1.0;
	bool uploadScreenAutoOpened_ = false;
	systemclock::SystemClockService clockService_;
	systemclock::Snapshot clockSnapshot_;
	double clockSnapshotAt_ = 0.0;        // monotonic seconds of the last OS read
	std::string saveStatus_;              // last settings-file outcome shown on the page
	bool saveFailed_ = false;
	std::string clockResult_;
	bool clockResultFailed_ = false;
	bool escapeQuitSuppressed_ = false;   // OF quits on ESC by itself; off while the page is open
	double settingsClosedAt_ = -1.0;      // monotonic; guards the closing Enter against re-activating MENU
	double lastOkInputAt_ = -1.0;         // monotonic; debounces OK auto-repeat
	double orbitEditorClosedAt_ = -1.0;   // monotonic; the closing Enter must not re-open the Orbit editor
	std::function<bool(int row, int delta)> regionOptionSink_; // see setRegionOptionSink()
	bool stepInteractiveOption(int axis, int delta); // the sole exit of a parameter value step
	// Recent console activity for the HUD log (installed in setup()).
	std::shared_ptr<HudLogCapture> logCapture_;

	// Day/night skins (see setSkinScheduleEnabled()).
	bool skinScheduleEnabled_ = false;
	HudSkinSchedule skinSchedule_;
	bool skinAuto_ = false;              // following the schedule (vs a manual 'v' / env choice)
	std::string currentSkin_;            // active skin package id ("" = wireframe)
	std::optional<HudSkinSchedule::Period> skinPeriod_;
	float skinCheckSeconds_ = 0.0f;
	bool loadSkinSchedule(const std::string& path);
	bool applySkin(const std::string& skinId, const std::string& reason);
	// System Mode (Experience Settings page): "auto" | skin id | "minimal.<light|dark>.<hue>".
	// A minimal mode drops the skin artwork (plain wireframe HUD) and recolours it from one primary.
	bool applySystemMode(const std::string& modeId, const std::string& reason);
	void leaveMinimal();
	void applyButtonLabelMode();
	void loadMinimalThemes(const std::string& path);
	// Per-skin shell palettes (assets/hud/themes/shell-palettes.json), keyed by skin id. A skin
	// without an entry keeps the built-in day/night palette.
	void loadShellPalettes(const std::string& path);
	std::map<std::string, shelltheme::Seeds> shellPalettes_;
	minimaltheme::ThemeSet themes_ = minimaltheme::ThemeSet::defaults();
	bool minimalActive_ = false;
	// Live reload: the theme file is stat()ed about once a second; a newer mtime reloads it and,
	// while a minimal mode is showing, re-applies it so edits appear without a restart.
	std::string themePath_;
	std::filesystem::file_time_type themeMtime_{};
	float themeCheckSeconds_ = 0.0f;
	void tickThemeFile(float dt);
	ofColor canvasBackground_ = ofColor(12, 12, 12);
	void tickSkinSchedule(bool force);
	int localMinuteNow() const;
	std::time_t nowEpoch() const;   // the one clock the schedule, hold and rotation stamps read (overridable for tests)
	std::function<std::time_t()> clockOverride_;
	std::mt19937 rotationRng_{std::random_device{}()};
	std::vector<std::string> availableThemeIds(appearance::Presentation pres, appearance::Period per) const;
	std::string scheduledThemeFor(HudSkinSchedule::Period p);
	void seedCollections();
	// Interval shuffle: whole intervals elapsed since the current period began (0 while shuffle is off).
	long long rotationSlot() const;
	int nextShuffleMinutes() const;                 // -1 when none is pending in this period (off, held, or the changeover comes first)
	void rebaseRotation(long long oldStamp);        // an edit alone (schedule times, interval) must never count as a draw
	std::optional<long long> skinSlot_;
	void saveCollection(int collection, const rotation::CollectionState& state);
	bool installationLoaded_ = false;
	// Set by every input entry point (key, pointer, encoder/D-pad, accepted remote request); consumed
	// once per frame in tickInstallation() to restart the scene/mode/media autoplay periods.
	bool interactionPending_ = false;
	// IMMERSIVE scene presentation (HUD hidden, scene cover-scaled to the
	// current window). Runtime presentation state only.
	bool immersive_ = false;

	// Captured during update() (step 6) and reused, unchanged, when
	// assembling HudFrameData during draw() (step 13) — avoids a second,
	// draw-phase call into SceneManager::status() (which itself reads
	// the scene's sceneId()), keeping the "status/manager-state obtained
	// during the update phase" ordering literal, not just observably
	// equivalent.
	SceneManagerStatus lastSceneManagerStatus_;

	long long lastHudOnlyNewCount_ = 0;
	long long lastHudOnlyDeleteCount_ = 0;

	PresentationCounters presentationCounters_;

	bool didSetup_ = false;
};
