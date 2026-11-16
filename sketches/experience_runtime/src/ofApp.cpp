#include "ofApp.h"
#include <sstream>
#include "BlobEffectCapacityBench.h"
#include "BlobRenderPathAbHarness.h"
#include "Rt004StallProbe.h" // RT-004 diagnostic probe (env-gated)

#include <cstdlib>

void ofApp::setup() {
	// RT-004 GL error attribution (diagnostic; no-op unless the probe and
	// EXPERIENCE_RUNTIME_GL_ERROR_TRACE are both set). The context exists here.
	rt004::Probe::get().setGlErrorHook([]() -> unsigned { return static_cast<unsigned>(glGetError()); });
	rt004::Probe::get().glCheckpoint("(before ofApp::setup: window/context creation)");
	if (rt004::Probe::get().glTraceActive()) {
		// Proves the tracer works: must appear once as glError,...,0x500.
		RT004_SCOPE("rt004.glTraceSelfTest(expect 0x500)");
		glEnable(0xFFFF);
	}
	// Blob First Complete Production Migration: the GL harness's existing
	// proofs (GlRestorationHarness) directly manipulate
	// runtime.sceneManagerForTesting().devScene() (FakeScene) and assume
	// it is the scene actually driving the pipeline — so Blob or Temporal
	// is installed as the resident production scene whenever the GL
	// harness is NOT requested (the normal run and every lifecycle harness
	// need one of them installed), and only before runtime.setup() runs
	// (see ExperienceRuntime::installBlobProductionScene()/
	// installTemporalProductionScene()'s own comments for why the ordering
	// matters).
	//
	// Blob First Production Acceptance narrow patch / Blob Post-Acceptance
	// Hardening / Temporal Production Scene #2 Migration: up to six
	// mutually exclusive paths now exist (normal-Blob / normal-Temporal /
	// GL harness / Blob lifecycle harness / Blob soak harness / Temporal
	// lifecycle harness). If more than one env var is somehow set at once,
	// priority is GL harness, then Blob lifecycle, then Blob soak, then
	// Temporal lifecycle (documented here, not silently ambiguous).
	//
	// EXPERIENCE_RUNTIME_TEMPORAL_SCENE selects which production scene a
	// NORMAL run (no harness at all) installs — unset/0 keeps today's
	// default (Blob), matching every existing test/usage path byte-for-
	// byte unaffected by this migration.
	bool glHarnessRequested = GlRestorationHarness::isRequested();
	bool blobLifecycleRequested = !glHarnessRequested && BlobLifecycleHarness::isRequested();
	bool blobSoakRequested = !glHarnessRequested && !blobLifecycleRequested && BlobLifecycleHarness::isSoakRequested();
	bool temporalLifecycleRequested =
		!glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested && TemporalLifecycleHarness::isRequested();
	// RT-003: lowest-priority harness; always starts in Blob (RT-002's
	// deterministic startup), so it never selects the Temporal startup.
	bool switchHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && SceneSwitchHarness::isRequested();
	// RT-002: lowest priority; always starts in Blob (deterministic startup).
	bool acceptanceRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && TwoSceneAcceptanceHarness::isRequested();
	// HUD-004 first shell loader proof: lowest priority; runs with the normal
	// installed production scene (Blob by default) so the live scene is
	// visible through the shell — see SkinLoaderHarness.h.
	bool skinHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& SkinLoaderHarness::isRequested();
	// HUD Art reference export (tooling): lowest priority, normal production scene.
	bool artExportRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && HudArtReferenceExporter::isRequested();
	// Playable HUD Menu v0.1 demonstration: lowest priority, normal production scene.
	bool focusHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && FocusMenuHarness::isRequested();
	// BLUE-001 roster verification: lowest priority; starts in Blueprint.
	bool blueprintHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested
		&& BlueprintRosterHarness::isRequested();
	// Blueprint HUD integration check: lowest priority; default roster, startup Blob.
	bool blueprintHudHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& BlueprintHudHarness::isRequested();
	// Three-scene production-parity soak: lowest priority; default roster, startup Blob.
	bool paritySoakRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && ParitySoakHarness::isRequested();
	// Shared Video resume-window verification: lowest priority; default roster, startup Blob.
	bool resumeWindowRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && ResumeWindowHarness::isRequested();
	// Blueprint cycle-driven cadence verification: lowest priority; default roster, startup Blob.
	bool cadenceRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && CadenceHarness::isRequested();
	// Temporal first-activation stall verification: lowest priority; default roster, startup Blob.
	bool temporalWarmRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& TemporalWarmHarness::isRequested();
	// RT-005 three-scene circuit proof: lowest priority; default roster, startup Blob.
	bool threeSceneRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && ThreeSceneCircuitHarness::isRequested();
	// Scene & Pattern Navigation check: lowest priority; full five-scene
	// roster (deliberately not in anyThreeSceneHarness below), startup Blob.
	bool modeHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && ModeNavigationHarness::isRequested();
	// Installation Controls & ENERGY check: lowest priority; full roster.
	bool installationHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && InstallationHarness::isRequested();
	// HUD & Scene Experience v0.3 check: lowest priority; full roster.
	bool v03HarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && !installationHarnessRequested
		&& ExperienceV03Harness::isRequested();
	// RT-007 Fullscreen Presentation & HUD Scaling check: lowest priority; full roster.
	bool presentationHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && !installationHarnessRequested
		&& !v03HarnessRequested && PresentationHarness::isRequested();
	// Reactive Control Artwork v0.1 check: lowest priority; full roster.
	bool reactiveHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && !installationHarnessRequested
		&& !v03HarnessRequested && !presentationHarnessRequested && ReactiveControlHarness::isRequested();
	// Live Typography Playground check: lowest priority; full roster.
	bool typographyHarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && !installationHarnessRequested
		&& !v03HarnessRequested && !presentationHarnessRequested && !reactiveHarnessRequested && TypographyHarness::isRequested();
	bool hud006v2HarnessRequested = !glHarnessRequested && !blobLifecycleRequested && !blobSoakRequested
		&& !temporalLifecycleRequested && !switchHarnessRequested && !acceptanceRequested
		&& !skinHarnessRequested && !artExportRequested && !focusHarnessRequested && !blueprintHarnessRequested
		&& !blueprintHudHarnessRequested && !paritySoakRequested && !resumeWindowRequested && !cadenceRequested
		&& !temporalWarmRequested && !threeSceneRequested && !modeHarnessRequested && !installationHarnessRequested
		&& !v03HarnessRequested && !presentationHarnessRequested && !reactiveHarnessRequested && !typographyHarnessRequested
		&& Hud006v2Harness::isRequested();
	bool skinCycleHarnessRequested = !hud006v2HarnessRequested && !typographyHarnessRequested && !reactiveHarnessRequested
		&& !presentationHarnessRequested && !v03HarnessRequested && !installationHarnessRequested && !modeHarnessRequested
		&& !focusHarnessRequested && !skinHarnessRequested && !artExportRequested && !glHarnessRequested
		&& SkinCycleHarness::isRequested();
	bool orbitInjectRequested = OrbitInjectHarness::isRequested();
	bool settingsPageHarnessRequested = !skinCycleHarnessRequested && !hud006v2HarnessRequested && !typographyHarnessRequested
		&& !reactiveHarnessRequested && !presentationHarnessRequested && !v03HarnessRequested && !installationHarnessRequested
		&& !modeHarnessRequested && !focusHarnessRequested && !skinHarnessRequested && !artExportRequested && !glHarnessRequested
		&& SettingsPageHarness::isRequested();
	bool wantTemporalScene = temporalLifecycleRequested
		|| (!switchHarnessRequested && !acceptanceRequested && std::getenv("EXPERIENCE_RUNTIME_TEMPORAL_SCENE") != nullptr);

	// BLUE-001: EXPERIENCE_RUNTIME_BLUEPRINT_SCENE starts a normal run in
	// Blueprint Emergence (same opt-in pattern as the Temporal variable).
	bool wantBlueprintScene = !wantTemporalScene && !switchHarnessRequested && !acceptanceRequested
		&& !blobLifecycleRequested && !blobSoakRequested
		&& (blueprintHarnessRequested || std::getenv("EXPERIENCE_RUNTIME_BLUEPRINT_SCENE") != nullptr);

	// RT-006: EXPERIENCE_RUNTIME_FRAGMENT_SCENE / EXPERIENCE_RUNTIME_QUADRANT_SCENE
	// start a normal run in Fragment Trail / Quadrant Crosshair (same opt-in
	// pattern).
	bool wantFragmentScene = !wantTemporalScene && !wantBlueprintScene && !switchHarnessRequested
		&& !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_FRAGMENT_SCENE") != nullptr;
	bool wantQuadrantScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !switchHarnessRequested
		&& !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_QUADRANT_SCENE") != nullptr;

	// EXPERIENCE_RUNTIME_CRT_SCENE starts a normal run in CRT Phosphor (same opt-in
	// pattern as the other scenes; the scene itself is in the Production roster).
	// EXPERIENCE_RUNTIME_FX_SCENE starts a normal run in the Shared Effects Gallery (same opt-in pattern).
	const bool wantFxScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_FX_SCENE") != nullptr;
	// EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE starts a normal run in Phosphor Contours (the scene itself is the eighth Production-roster entry).
	const bool wantPhcScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene && !wantFxScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE") != nullptr;
	// EXPERIENCE_RUNTIME_RAW_VIDEO_SCENE starts a normal run in Raw Video (the scene itself is the ninth Production-roster entry).
	const bool wantRawScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene && !wantFxScene && !wantPhcScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_RAW_VIDEO_SCENE") != nullptr;
	// EXPERIENCE_RUNTIME_SHRED_SCENE starts a normal run in Shred Reconstruction (the scene itself is the tenth Production-roster entry).
	const bool wantShredScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene && !wantFxScene && !wantPhcScene && !wantRawScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_SHRED_SCENE") != nullptr;
	// EXPERIENCE_RUNTIME_MOSAIC_SCENE starts a normal run in Mosaic Assembly (startup selection only; the scene is always registered).
	const bool wantMosaicScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene && !wantFxScene && !wantPhcScene && !wantRawScene && !wantShredScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_MOSAIC_SCENE") != nullptr;
	bool wantCrtScene = !wantTemporalScene && !wantBlueprintScene && !wantFragmentScene && !wantQuadrantScene && !wantFxScene && !wantPhcScene && !wantRawScene && !wantShredScene && !wantMosaicScene
		&& !switchHarnessRequested && !acceptanceRequested && !blobLifecycleRequested && !blobSoakRequested
		&& std::getenv("EXPERIENCE_RUNTIME_CRT_SCENE") != nullptr;

	// Normal (non-harness) run -> six-scene Production roster incl. CRT Phosphor.
	const bool normalRun = !(glHarnessRequested || blobLifecycleRequested || blobSoakRequested || temporalLifecycleRequested
			|| switchHarnessRequested || acceptanceRequested || skinHarnessRequested || artExportRequested || focusHarnessRequested
			|| blueprintHarnessRequested || blueprintHudHarnessRequested || paritySoakRequested || resumeWindowRequested
			|| cadenceRequested || temporalWarmRequested || threeSceneRequested || modeHarnessRequested || installationHarnessRequested || v03HarnessRequested || presentationHarnessRequested || reactiveHarnessRequested || typographyHarnessRequested || hud006v2HarnessRequested || settingsPageHarnessRequested
			|| Rt004StallDriver::isRequested() || BlobRenderPathAbHarness::isRequested() || BlobEffectCapacityBench::isRequested());

	// Roster: every harness keeps the ring it was accepted against — RT-002/
	// RT-003 the two-scene ring, every other existing harness (and the RT-004
	// stall driver's scripted key sequences) the three-scene ring. The full-ring
	// circuit proof keeps the five-scene Full roster; the normal run gets the
	// six-scene Production roster (adds CRT Phosphor).
	using Roster = ExperienceRuntime::ProductionRoster;
	const bool anyThreeSceneHarness = blobLifecycleRequested || blobSoakRequested || temporalLifecycleRequested
		|| skinHarnessRequested || artExportRequested || focusHarnessRequested || blueprintHarnessRequested
		|| blueprintHudHarnessRequested || paritySoakRequested || resumeWindowRequested || cadenceRequested
		|| temporalWarmRequested || (threeSceneRequested && !ThreeSceneCircuitHarness::isFullRingRequested())
		|| Rt004StallDriver::isRequested();
	const Roster roster = (switchHarnessRequested || acceptanceRequested) ? Roster::BlobTemporal
		: anyThreeSceneHarness ? Roster::ThreeScene : normalRun ? Roster::Production : Roster::Full;

	if (!glHarnessRequested) {
		if (wantTemporalScene) {
			runtime.installTemporalProductionScene(roster);
		} else if (wantBlueprintScene) {
			runtime.installBlueprintProductionScene(roster);
		} else if (wantFragmentScene && (roster == Roster::Full || roster == Roster::Production)) {
			runtime.installFragmentProductionScene();
		} else if (wantQuadrantScene && (roster == Roster::Full || roster == Roster::Production)) {
			runtime.installQuadrantProductionScene();
		} else if (wantFxScene && roster == Roster::Production) {
			runtime.installSharedEffectsGalleryProductionScene();
		} else if (wantPhcScene && roster == Roster::Production) {
			runtime.installPhosphorContoursProductionScene();
		} else if (wantMosaicScene && roster == Roster::Production) {
			runtime.installMosaicAssemblyProductionScene();
		} else if (wantShredScene && roster == Roster::Production) {
			runtime.installShredReconstructionProductionScene();
		} else if (wantRawScene && roster == Roster::Production) {
			runtime.installRawVideoProductionScene();
		} else if (wantCrtScene && roster == Roster::Production) {
			runtime.installCrtPhosphorProductionScene();
		} else if (roster == Roster::Production && std::getenv("EXPERIENCE_RUNTIME_OPTICAL_SCENE") != nullptr) {
			runtime.installOpticalLensProductionScene();
		} else {
			runtime.installBlobProductionScene(roster);
		}
	}
	if (Rt004FramePhaseProbe::isRequested()) framePhaseProbe = std::make_unique<Rt004FramePhaseProbe>(runtime);
	// Installation settings persist only for normal runs: harnesses never
	// read or overwrite the installation's file. An explicit
	// EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS path always wins.
	{
		const bool anyHarness = glHarnessRequested || blobLifecycleRequested || blobSoakRequested || temporalLifecycleRequested
			|| switchHarnessRequested || acceptanceRequested || skinHarnessRequested || artExportRequested || focusHarnessRequested
			|| blueprintHarnessRequested || blueprintHudHarnessRequested || paritySoakRequested || resumeWindowRequested
			|| cadenceRequested || temporalWarmRequested || threeSceneRequested || modeHarnessRequested || installationHarnessRequested || v03HarnessRequested || presentationHarnessRequested || reactiveHarnessRequested || typographyHarnessRequested || hud006v2HarnessRequested || settingsPageHarnessRequested
			|| Rt004StallDriver::isRequested() || BlobRenderPathAbHarness::isRequested() || BlobEffectCapacityBench::isRequested();
		const char* settingsPath = std::getenv("EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS");
		runtime.setInstallationSettingsPath(settingsPath ? std::string(settingsPath)
			: anyHarness ? std::string() : ofToDataPath("installation-settings.json", true));
	}
	// Day/night HUD skin schedule: normal runs only (harnesses keep their
	// explicit skin selection and wireframe baselines).
	{
		const bool anyHarnessForSkins = glHarnessRequested || blobLifecycleRequested || blobSoakRequested || temporalLifecycleRequested
			|| switchHarnessRequested || acceptanceRequested || skinHarnessRequested || artExportRequested || focusHarnessRequested
			|| blueprintHarnessRequested || blueprintHudHarnessRequested || paritySoakRequested || resumeWindowRequested
			|| cadenceRequested || temporalWarmRequested || threeSceneRequested || modeHarnessRequested || installationHarnessRequested
			|| v03HarnessRequested || presentationHarnessRequested || reactiveHarnessRequested || typographyHarnessRequested
			|| hud006v2HarnessRequested || skinCycleHarnessRequested || settingsPageHarnessRequested || orbitInjectRequested || Rt004StallDriver::isRequested() || BlobRenderPathAbHarness::isRequested()
			|| BlobEffectCapacityBench::isRequested();
		runtime.setSkinScheduleEnabled(!anyHarnessForSkins || std::getenv("EXPERIENCE_RUNTIME_SKIN_SCHEDULE") != nullptr);
		const char* typoEnv = std::getenv("EXPERIENCE_RUNTIME_TYPOGRAPHY");
		runtime.setTypographyPresetEnabled(!anyHarnessForSkins || (typoEnv != nullptr && std::string(typoEnv) == "on")); // "on" = apply the preset under a harness
	}
	runtime.setup();
	if (FxGalleryHarness::isRequested()) fxGalleryHarness = std::make_unique<FxGalleryHarness>(runtime);
	if (CrtInteractiveHarness::isRequested()) crtInteractiveHarness = std::make_unique<CrtInteractiveHarness>(runtime);
	if (PhosphorContoursHarness::isRequested()) phcHarness = std::make_unique<PhosphorContoursHarness>(runtime);
	if (CrtSelectorHarness::isRequested()) crtSelectorHarness = std::make_unique<CrtSelectorHarness>(runtime); // normal-run Production roster + opt-in env
	if (framePhaseProbe) framePhaseProbe->afterRuntimeSetup(); // limiter/vsync controls apply after the runtime's own baseline

	// Blob render-path A/B pixel check: self-contained, runs once here
	// (needs only a live GL context) and exits — see BlobRenderPathAbHarness.h.
	if (BlobRenderPathAbHarness::isRequested()) {
		BlobRenderPathAbHarness::run();
		ofExit();
		return;
	}

	if (glHarnessRequested) {
		harness = std::make_unique<GlRestorationHarness>(runtime);
	} else if (blobLifecycleRequested) {
		blobHarness = std::make_unique<BlobLifecycleHarness>(runtime, BlobLifecycleHarness::Mode::Lifecycle);
	} else if (blobSoakRequested) {
		blobHarness = std::make_unique<BlobLifecycleHarness>(runtime, BlobLifecycleHarness::Mode::Soak);
	} else if (temporalLifecycleRequested) {
		temporalHarness = std::make_unique<TemporalLifecycleHarness>(runtime);
	} else if (switchHarnessRequested) {
		switchHarness = std::make_unique<SceneSwitchHarness>(runtime);
	} else if (acceptanceRequested) {
		acceptanceHarness = std::make_unique<TwoSceneAcceptanceHarness>(runtime);
	} else if (skinHarnessRequested) {
		skinHarness = std::make_unique<SkinLoaderHarness>(runtime);
	} else if (artExportRequested) {
		artExporter = std::make_unique<HudArtReferenceExporter>(runtime);
	} else if (focusHarnessRequested) {
		focusHarness = std::make_unique<FocusMenuHarness>(runtime);
	} else if (blueprintHarnessRequested) {
		blueprintHarness = std::make_unique<BlueprintRosterHarness>(runtime);
	} else if (blueprintHudHarnessRequested) {
		blueprintHudHarness = std::make_unique<BlueprintHudHarness>(runtime);
	} else if (paritySoakRequested) {
		paritySoakHarness = std::make_unique<ParitySoakHarness>(runtime);
	} else if (resumeWindowRequested) {
		resumeWindowHarness = std::make_unique<ResumeWindowHarness>(runtime);
	} else if (cadenceRequested) {
		cadenceHarness = std::make_unique<CadenceHarness>(runtime);
	} else if (temporalWarmRequested) {
		temporalWarmHarness = std::make_unique<TemporalWarmHarness>(runtime);
	} else if (threeSceneRequested) {
		threeSceneHarness = std::make_unique<ThreeSceneCircuitHarness>(runtime);
	} else if (modeHarnessRequested) {
		modeHarness = std::make_unique<ModeNavigationHarness>(runtime);
	} else if (installationHarnessRequested) {
		installationHarness = std::make_unique<InstallationHarness>(runtime);
	} else if (v03HarnessRequested) {
		v03Harness = std::make_unique<ExperienceV03Harness>(runtime);
	} else if (presentationHarnessRequested) {
		presentationHarness = std::make_unique<PresentationHarness>(runtime);
	} else if (reactiveHarnessRequested) {
		reactiveHarness = std::make_unique<ReactiveControlHarness>(runtime);
	} else if (typographyHarnessRequested) {
		typographyHarness = std::make_unique<TypographyHarness>(runtime);
	} else if (hud006v2HarnessRequested) {
		hud006v2Harness = std::make_unique<Hud006v2Harness>(runtime);
	} else if (settingsPageHarnessRequested) {
		settingsPageHarness = std::make_unique<SettingsPageHarness>(runtime);
	} else if (PredominantHarness::isRequested()) {
		predominantHarness = std::make_unique<PredominantHarness>(runtime);
	} else if (orbitInjectRequested) {
		orbitInjectHarness = std::make_unique<OrbitInjectHarness>(runtime);
	} else if (skinCycleHarnessRequested) {
		skinCycleHarness = std::make_unique<SkinCycleHarness>(runtime);
	} else if (Rt004StallDriver::isRequested()) {
		stallDriver = std::make_unique<Rt004StallDriver>(runtime);
	}
	if (rt004::Probe::get().enabled()) {
		rt004::Probe::get().note("probe.scopeOverheadNs", std::to_string(rt004::Probe::get().measureScopeOverheadNs()));
	}
}

void ofApp::update() {
	rt004::Probe::get().beginFrame();
	RT004_SCOPE("ofApp.update");
	if (Rt004FramePhaseProbe::presentOnlyControl()) return; // diagnostic control: no runtime/harness work, clear + swap only
	if (!blobHarness && !temporalHarness && !switchHarness && !acceptanceHarness) {
		// Normal path and GL-harness path both want runtime.update()
		// called exactly once per real tick, unconditionally, here — see
		// GlRestorationHarness.h's own "call step() AFTER runtime.update()"
		// contract. BlobLifecycleHarness/TemporalLifecycleHarness are the
		// exception: each needs full control over exactly when update()
		// happens relative to its own activateScene()/deactivateScene()
		// calls (e.g. asserting a no-stale-carryover status immediately
		// after activateScene(), strictly before that cycle's first
		// update()) — see each class's own step()/runOneFrame() comments
		// for why it drives update() itself instead.
		runtime.update(ofGetLastFrameTime());
	}
	if (harness) {
		harness->step(ofGetLastFrameTime());
	}
	if (skinHarness) {
		skinHarness->step(ofGetLastFrameTime());
	}
	if (artExporter) {
		artExporter->step(ofGetLastFrameTime());
	}
	if (focusHarness) {
		focusHarness->step(ofGetLastFrameTime());
	}
	if (blueprintHarness) {
		blueprintHarness->step(ofGetLastFrameTime());
	}
	if (blueprintHudHarness) {
		blueprintHudHarness->step(ofGetLastFrameTime());
	}
	if (paritySoakHarness) {
		paritySoakHarness->step(ofGetLastFrameTime());
	}
	if (resumeWindowHarness) {
		resumeWindowHarness->step(ofGetLastFrameTime());
	}
	if (cadenceHarness) {
		cadenceHarness->step(ofGetLastFrameTime());
	}
	if (temporalWarmHarness) {
		temporalWarmHarness->step(ofGetLastFrameTime());
	}
	if (threeSceneHarness) {
		threeSceneHarness->step(ofGetLastFrameTime());
	}
	if (fxGalleryHarness) fxGalleryHarness->step(ofGetLastFrameTime());
	if (crtInteractiveHarness) crtInteractiveHarness->step(ofGetLastFrameTime());
	if (crtSelectorHarness) crtSelectorHarness->step(ofGetLastFrameTime());
	if (phcHarness) phcHarness->step(ofGetLastFrameTime());
	if (modeHarness) {
		modeHarness->step(ofGetLastFrameTime());
	}
	if (installationHarness) {
		installationHarness->step(ofGetLastFrameTime());
	}
	if (v03Harness) {
		v03Harness->step(ofGetLastFrameTime());
	}
	if (presentationHarness) {
		presentationHarness->step(ofGetLastFrameTime());
	}
	if (reactiveHarness) {
		reactiveHarness->step(ofGetLastFrameTime());
	}
	if (typographyHarness) {
		typographyHarness->step(ofGetLastFrameTime());
	}
	if (hud006v2Harness) {
		hud006v2Harness->step(ofGetLastFrameTime());
	}
	if (orbitInjectHarness) {
		orbitInjectHarness->step(ofGetLastFrameTime());
	}
	if (predominantHarness) {
		predominantHarness->step(ofGetLastFrameTime());
	}
	if (skinCycleHarness) {
		skinCycleHarness->step(ofGetLastFrameTime());
	}
	if (settingsPageHarness) {
		settingsPageHarness->step(ofGetLastFrameTime());
	}
	if (blobHarness) {
		blobHarness->step(ofGetLastFrameTime());
	}
	if (temporalHarness) {
		temporalHarness->step(ofGetLastFrameTime());
	}
	if (switchHarness) {
		switchHarness->step(ofGetLastFrameTime());
	}
	if (acceptanceHarness) {
		acceptanceHarness->step(ofGetLastFrameTime());
	}
	if (stallDriver) {
		stallDriver->step(ofGetLastFrameTime());
	}
}

void ofApp::draw() {
	RT004_SCOPE("ofApp.draw");
	if (Rt004FramePhaseProbe::presentOnlyControl()) { ofClear(0, 0, 0, 255); return; }
	if (!harness && !blobHarness && !temporalHarness && !switchHarness && !acceptanceHarness && !skinHarness && !artExporter && !focusHarness && !blueprintHarness && !blueprintHudHarness && !paritySoakHarness && !resumeWindowHarness && !cadenceHarness && !temporalWarmHarness && !threeSceneHarness && !modeHarness && !installationHarness && !v03Harness && !presentationHarness && !reactiveHarness && !typographyHarness && !hud006v2Harness && !skinCycleHarness && !orbitInjectHarness && !predominantHarness && !settingsPageHarness) {
		runtime.draw();

		// Verification only (OC-003B): EXPERIENCE_RUNTIME_SHOT_SCHEDULE="name@seconds,name@seconds" saves the
		// composited window (the real app, HUD included) to captures/raw_video/<name>.png once each. Off by default.
		{
			static const std::string schedule = [] { const char* v = std::getenv("EXPERIENCE_RUNTIME_SHOT_SCHEDULE"); return std::string(v ? v : ""); }();
			static std::vector<std::pair<std::string, double>> shots = [] {
				std::vector<std::pair<std::string, double>> out;
				std::stringstream ss(schedule);
				std::string item;
				while (std::getline(ss, item, ',')) {
					const auto at = item.find('@');
					if (at != std::string::npos) out.emplace_back(item.substr(0, at), std::atof(item.c_str() + at + 1));
				}
				return out;
			}();
			for (auto it = shots.begin(); it != shots.end();) {
				if (ofGetElapsedTimef() >= it->second) {
					ofImage shot;
					shot.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
					shot.save("captures/raw_video/" + it->first + ".png");
					ofLogNotice("ShotSchedule") << "saved captures/raw_video/" << it->first << ".png at " << ofGetElapsedTimef() << " s";
					it = shots.erase(it);
				} else ++it;
			}
		}

		// Blob Experiment 2: serve the bench's capture requests (scene-only
		// from the runtime-owned scene FBO, plus the full composited window).
		std::string label;
		if (runtime.blobSceneForTesting().takeCapacityCaptureRequest(label)) {
			std::string base = "captures/blob_capacity/" + label;
			runtime.saveSceneFrameCaptureForTesting(base + "_scene_only.png");
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(base + "_hud.png");
			ofLogNotice("BlobCapacity") << "captured " << base << "_{scene_only,hud}.png";
		}
	}
	// When a harness is active, it drives runtime.draw() itself (see
	// GlRestorationHarness::step()/BlobLifecycleHarness::step()/
	// TemporalLifecycleHarness::step()) so it can inspect state and grab
	// screenshots between specific, scripted calls.
}

void ofApp::exit() {
	runtime.exit();
	rt004::Probe::get().writeSummary();
}

void ofApp::mousePressed(int x, int y, int) {
	// Framebuffer pixels; the runtime maps them to canvas pixels (RT-007).
	runtime.pointerPressed(static_cast<float>(x), static_cast<float>(y)); // device input: exits IMMERSIVE (only effect today)
}

void ofApp::keyPressed(int key) {
	// Blob Experiment 2: capacity keys first, only when the bench is on.
	if (runtime.blobSceneForTesting().handleCapacityKey(key)) {
		return;
	}
	runtime.keyPressed(key);
}
