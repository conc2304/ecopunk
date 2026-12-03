#include "BlobProductionScene.h"
#include "BlobSemanticMapping.h"
#include "BlobDetectionProfileApply.h"
#include "SharedMediaRoot.h"
#include "ofAppRunner.h"
#include "ofLog.h"
#include "ofUtils.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include <cctype>
#include <cstdlib>

namespace {
// Scene & Pattern Navigation: Blob's three visual modes are its existing
// BlobSceneCore background draw modes — no new renderer. Debug frame,
// blob IDs and miss timing stay independent display toggles, not modes.
struct BlobBackgroundMode {
	const char * id;
	const char * name;
	int backgroundDrawMode; // BlobSceneCore::BackgroundConfig::mode
	bool analysis;          // Analysis Overlay: blobanalysis::Director drives background, caps, palette
};
constexpr BlobBackgroundMode kBackgroundModes[] = {
	{"natural_background", "Natural Background", 1, false},         // unshaded cover-fit video
	{"desaturated_background", "Desaturated Background", 2, false}, // background effect (production model)
	{"no_background", "No Background", 0, false},                   // canvas left cleared; regions only
	{"analysis_overlay", "Analysis Overlay", 2, true},              // evolving instrument overlay (BlobAnalysisDirector)
};
constexpr int kBackgroundModeCount = static_cast<int>(sizeof(kBackgroundModes) / sizeof(kBackgroundModes[0]));
} // namespace

BlobProductionScene::BlobProductionScene(VideoPlaybackService & video)
	: video_(video) {
}

void BlobProductionScene::setup(const SceneServices & services) {
	// Blob does not currently read sceneAssetRoot/sharedMediaRoot/
	// sharedEffectAssetRoot — it consumes the runtime's single canonical
	// VideoPlaybackService directly (video_, injected via the constructor)
	// rather than re-deriving a media root from SceneServices itself,
	// matching VideoPlaybackService.h's own rule ("a scene adapter never
	// touches MediaCatalog/VideoSelectionPolicy/IVideoDecoder directly —
	// only this class's public surface").
	(void)services;
	core_.setup(video_);
	didSetup_ = true;

	// Per-video detection presets: READ ONLY here — only developer tooling
	// (the standalone blob-region-prototype) ever writes the file. A missing
	// or invalid file just means every media item uses detector defaults.
	{
		std::string path = blobdetectionprofile::profilesPath();
		BlobDetectionProfileStore::LoadStatus st = detectionProfiles_.load(path);
		if (st == BlobDetectionProfileStore::LoadStatus::Invalid) {
			ofLogWarning("BlobDetectionProfile") << "profiles REJECTED: " << path;
			for (const std::string & m : detectionProfiles_.messages()) {
				ofLogWarning("BlobDetectionProfile") << m;
			}
		}
		// Device-local overlay: clips uploaded on this device. Absent until the first upload.
		const std::string localPath = blobdetectionprofile::localProfilesPath();
		if (localDetectionProfiles_.load(localPath) == BlobDetectionProfileStore::LoadStatus::Invalid) {
			ofLogWarning("BlobDetectionProfile") << "local profiles REJECTED: " << localPath;
			for (const std::string & m : localDetectionProfiles_.messages()) {
				ofLogWarning("BlobDetectionProfile") << m;
			}
		}

		// On-device calibration for device-local clips without a preset. EXPERIENCE_RUNTIME_BLOB_CALIBRATION=off disables.
		const char * calEnv = std::getenv("EXPERIENCE_RUNTIME_BLOB_CALIBRATION");
		if (!(calEnv && std::string(calEnv) == "off")) {
			BlobCalibrator::Config cc;
			cc.referencePath = ofToDataPath("../../../../tools/blob-calibration/reference/corpus-reference.json", true);
			cc.activitySharedPath = ofToDataPath("../../../../assets/shared/clip-activity/clip-activity.json", true);
			cc.activityLocalPath = ecopunk::localAssetsRoot() + "/clip-activity/clip-activity.json";
			cc.statePath = ecopunk::localAssetsRoot() + "/blob/calibration-state.json";
			cc.profilesPath = localPath;
			if (const char * w = std::getenv("EXPERIENCE_RUNTIME_BLOB_CALIBRATION_WINDOW")) { // dev/test: seconds per trial
				const double v = std::atof(w);
				if (v >= 3.0 && v <= 60.0) cc.windowSeconds = v;
			}
			calibrator_.setup(cc, &localDetectionProfiles_, [](const std::string & m) { ofLogNotice("BlobCalibration") << m; });
		}
	}

	// Per-fragment treatments come from the production effect budget
	// (BlobEffectBudget.h): chosen once at fragment creation, cost held
	// until the fragment is gone.
	if (const char * weights = std::getenv("EXPERIENCE_RUNTIME_BLOB_BUDGET_WEIGHTS")) {
		// Art-direction tuning only; costs/eligibility are not overridable.
		std::vector<std::string> ignored;
		budget_.setTable(blobbudget::withWeights(blobbudget::defaultTable(), weights, &ignored));
		for (const std::string & e : ignored) {
			ofLogWarning("BlobEffectBudget") << "weights override entry ignored (not in the budget table): " << e;
		}
	}
	// The table Analysis Overlay's palette epochs are layered over, and the
	// one it restores when the mode is left.
	baseBudgetTable_ = budget_.table();
	baseMaxFragments_ = core_.regionParams().maxActiveFragments;
	// Dev/preview only: speed up Analysis Overlay's evolution clock (e.g. 10
	// = ten times faster) to review a full cycle quickly. Never set in production.
	if (const char * scale = std::getenv("EXPERIENCE_RUNTIME_BLOB_ANALYSIS_TIMESCALE")) {
		float v = static_cast<float>(std::atof(scale));
		if (v > 0.0f && v <= 60.0f) {
			analysisTimeScale_ = v;
		}
	}
	core_.regionController().effectAssigner = [this](int id) { return budget_.assign(id); };
	core_.regionController().effectReleaser = [this](int id) { budget_.release(id); };

	// Blob production visual model: desaturated full-frame world, tracked
	// regions reveal original color or a budgeted shader treatment (see
	// BlobEffectPolicy.h / BlobEffectBudget.h). Background mode 2 runs the full frame through
	// BlobSceneCore's existing background effect renderer — same cover-fit
	// crop as mode 1, so geometry is unchanged.
	BlobSceneCore::BackgroundConfig & background = core_.backgroundConfig();
	background.mode = 2;
	background.effectName = blobeffects::backgroundEffectId();
	background.effectAmount = 1.0f;
}

void BlobProductionScene::activate() {
	core_.activate(); // also clears transient detector/tracker/fragment state — see BlobSceneCore::activate()
	// Re-resolve the clip's preset (and any calibration in progress) from scratch: a trial preset left in the detector
	// by the last activation must not outlive it.
	calibrator_.endClip();
	calibClipBegun_ = false;
	detectionProfileTracker_.invalidate();
	lastVideoPosition_ = 0.0;
	activeSeconds_ = 0.0f;
	generation_++;
	if (analysisModeActive()) {
		// Fresh sparse cycle on every (re)activation, like the tracks it annotates.
		director_.reset();
		overlay_.reset();
		applyAnalysisState();
	}
}

void BlobProductionScene::deactivate() {
	core_.deactivate();
}

void BlobProductionScene::update(float dt) {
	if (!core_.isActive()) {
		return;
	}
	activeSeconds_ += dt;

	// Curated fragment effect, one per canonical media item (see
	// BlobEffectPolicy.h). Only new fragments pick up a changed effect —
	// VideoRegionController captures effectName at fragment creation — so
	// fragments already on screen keep theirs until they dissolve.
	// New media -> new palette generation: new fragments draw fresh
	// treatments; fragments already on screen keep theirs until they
	// dissolve (VideoRegionController captures the treatment at creation).
	const VideoPlaybackStatus videoStatus = video_.status(); // once per update
	std::optional<std::string> mediaId = videoStatus.mediaId;

	// Detection preset for this media (once per media change, including the
	// first media seen); no profile restores the canonical defaults so a
	// previous media's preset never leaks.
	const BlobDetectionProfileStore & profileStore = (mediaId && localDetectionProfiles_.find(*mediaId)) ? localDetectionProfiles_ : detectionProfiles_;
	if (auto applied = detectionProfileTracker_.observe(mediaId, profileStore, blobdetectionprofile::canonicalDefaults())) {
		blobdetectionprofile::applyTo(core_.detectionConfig(), applied->effective);
		calibrator_.endClip();
		calibClipBegun_ = false;
		// Clip boundary: drop the previous clip's tracks, fragments and the
		// detector's frame-difference reference so nothing leaks into the new
		// clip. Includes the region controller because its fragments are keyed
		// by tracker id, and reset() restarts ids at 1.
		core_.reset();
	}

	if (mediaGeneration_.observeMedia(mediaId)) {
		budget_.setGeneration(mediaGeneration_.generation());
	}

	ofRectangle destRect(0, 0, static_cast<float>(kNativeWidth), static_cast<float>(kNativeHeight));
	if (analysisModeActive()) {
		// Decide this frame's composition/look/growth BEFORE core update so the
		// region cap and background settings apply to this frame's work.
		director_.update(dt * analysisTimeScale_);
		applyAnalysisState();
	}
	if (mediaId && !calibClipBegun_ && beginCalibrationClip()) {
		calibClipBegun_ = true;
		if (calibrator_.status().measuring) core_.reset(); // a trial starts from a clean tracker
	}
	// A loop of a clip under calibration starts its next trial: back to a clean tracker with the trial's preset.
	{
		const double pos = videoStatus.positionSeconds ? static_cast<double>(*videoStatus.positionSeconds) : 0.0;
		if (calibrator_.status().calibrating && pos + 0.75 < lastVideoPosition_) {
			if (auto c = calibrator_.beginLoop(pos)) {
				applyCalibrationPreset(*c);
				core_.reset();
			}
		}
		lastVideoPosition_ = pos;
	}
	core_.update(dt, destRect);
	if (calibrator_.status().measuring) {
		BlobCalibrator::Tick tk;
		tk.dt = dt;
		tk.positionSeconds = videoStatus.positionSeconds ? static_cast<double>(*videoStatus.positionSeconds) : 0.0;
		const uint64_t runs = core_.detector().getRunCount();
		tk.detectorRan = runs != lastDetectorRuns_;
		lastDetectorRuns_ = runs;
		tk.detections = core_.detector().getDetections().size();
		tk.maxBlobs = core_.detectionConfig().maxBlobs;
		tk.detectorMs = core_.detector().getLastProcessingTimeMs();
		for (const VideoRegion & r : core_.activeRegions()) {
			tk.regionIds.push_back(r.id);
			const ofRectangle & b = r.smoothedNormalizedBounds;
			tk.regionBounds.push_back({ b.x, b.y, b.width, b.height });
		}
		if (auto c = calibrator_.update(tk)) applyCalibrationPreset(*c);
	} else {
		lastDetectorRuns_ = core_.detector().getRunCount();
	}
	if (analysisModeActive()) {
		float srcW = 0.0f, srcH = 0.0f;
		if (core_.sourceSize(srcW, srcH)) {
			overlay_.update(dt, core_.activeRegions(), srcW, srcH, destRect);
		}
	}
}

void BlobProductionScene::applyCalibrationPreset(const blobcal::Candidate & c) {
	blobdetectionprofile::applyTo(core_.detectionConfig(), BlobCalibrator::profileOf(c));
}

// The current clip became active (media change, or this scene activated). Hands it to the calibrator, which only ever
// takes device-local clips that have no preset; for those it returns the preset to run (the trial candidate when the
// clip is at its first frame, else the best so far).
bool BlobProductionScene::beginCalibrationClip() {
	if (!calibrator_.enabled()) return true;
	const VideoPlaybackStatus vs = video_.status();
	if (!vs.mediaId || !vs.displayFileName || !vs.durationSeconds) return false; // not ready: try again next update
	BlobCalibrator::Clip clip;
	clip.mediaId = *vs.mediaId;
	clip.fileName = *vs.displayFileName;
	for (const auto & item : video_.catalogItems()) {
		if (item.mediaId == clip.mediaId) { clip.local = item.relativePath.rfind("local/", 0) == 0; break; }
	}
	clip.hasDeployedProfile = detectionProfiles_.find(clip.mediaId) != nullptr;
	const double pos = vs.positionSeconds ? static_cast<double>(*vs.positionSeconds) : 0.0;
	lastVideoPosition_ = pos;
	if (auto c = calibrator_.beginClip(clip, *vs.durationSeconds, pos)) applyCalibrationPreset(*c);
	return true;
}

bool BlobProductionScene::analysisModeActive() const {
	return kBackgroundModes[backgroundModeIndex_].analysis;
}

void BlobProductionScene::applyAnalysisState() {
	const blobanalysis::State & s = director_.state();
	const blobanalysis::Changes changes = director_.takeChanges();

	BlobSceneCore::BackgroundConfig & background = core_.backgroundConfig();
	background.mode = s.backgroundMode;
	background.dim = s.backgroundDim;
	if (background.mode == 2) {
		background.effectName = s.backgroundEffect;
	}

	core_.regionParams().maxActiveFragments = s.maxFragments;

	if (changes.paletteChanged) {
		// New palette epoch: affects only fragments created from now on —
		// live fragments keep the treatment (and cost) they were charged,
		// exactly like a media-change generation (BlobEffectPolicy.h).
		std::vector<std::string> ignored;
		budget_.setTable(blobbudget::withWeights(baseBudgetTable_, blobanalysis::palette(s.paletteIndex).weightsSpec, &ignored));
	}
}

void BlobProductionScene::leaveAnalysisState() {
	// Hand every knob the analysis mode touched back to the production values.
	BlobSceneCore::BackgroundConfig & background = core_.backgroundConfig();
	background.dim = 0.0f;
	background.effectName = blobeffects::backgroundEffectId();
	core_.regionParams().maxActiveFragments = baseMaxFragments_;
	budget_.setTable(baseBudgetTable_);
	overlay_.reset();
}

void BlobProductionScene::drawAnalysisOverlay(const ofRectangle & destRect) {
	if (!analysisModeActive() || !core_.isActive()) {
		return;
	}
	const blobanalysis::State & s = director_.state();
	BlobAnalysisOverlay::Readout ro;
	ro.tracks = core_.trackCount();
	ro.fragments = core_.activeFragmentCount();
	ro.maxFragments = s.maxFragments;
	ro.coverage = core_.occupiedAreaFraction();
	ro.compositionName = blobanalysis::composition(s.compositionIndex).name;
	ro.paletteName = ofToUpper(blobanalysis::palette(s.paletteIndex).id);
	ro.lookName = ofToUpper(blobanalysis::look(s.lookIndex).id);
	ro.cycle = s.cycle;
	ro.stage = s.stage;
	ro.stageCount = director_.config().stageCount;
	ro.growth = s.growth;
	overlay_.draw(s, ro, destRect);
}

void BlobProductionScene::drawToCurrentTarget() {
	// ExperienceRuntime has already bound + cleared the runtime-owned
	// scene FBO before calling this (see ExperienceRuntime::draw(), step
	// 8) — this draws background + region fragments only, straight into
	// whatever's currently bound. No GUI, no debug overlay, no local HUD
	// (see class header comment / docs/hud-double-hud-prevention-and-
	// migration-matrix.md's Blob row).
	ofRectangle destRect(0, 0, static_cast<float>(kNativeWidth), static_cast<float>(kNativeHeight));
	core_.draw(destRect);
	drawAnalysisOverlay(destRect);
}

glm::ivec2 BlobProductionScene::nativeRenderSize() const {
	return glm::ivec2(kNativeWidth, kNativeHeight);
}

std::string BlobProductionScene::sceneId() const {
	return kSceneId;
}

namespace {
SceneMetric schematicMetric(const std::string& id, const std::string& value) {
	SceneMetric m;
	m.metricId = id;
	m.valueType = HudMetricValueType::Identifier;
	m.dataClass = HudDataClass::Literal;
	m.valueId = value;
	return m;
}
} // namespace

std::string BlobProductionScene::displayName() const {
	return "SPECIMEN TRACK";
}

SceneHudStatus BlobProductionScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();

	// Scene-owned health only — deliberately NOT mirroring
	// VideoPlaybackStatus::health here. HudFrameData.video is the
	// authoritative channel for media health; duplicating it into
	// scene-owned health would violate the "do not duplicate video/effect
	// health into scene health" rule (see migration report's semantic-
	// mapping notes). Blob's own health reflects only whether the scene
	// itself is set up and active.
	status.health = (core_.didSetup() && core_.isActive()) ? SceneHealth::Ready : SceneHealth::Loading;

	// Compatibility-only mirror of the canonical video status — HudFrameData.
	// video remains authoritative; this just lets any consumer still
	// reading SceneHudStatus directly see the same active-media title.
	{
		VideoPlaybackStatus videoStatus = video_.status();
		if (videoStatus.fallbackDisplayTitle) {
			status.mediaName = videoStatus.fallbackDisplayTitle;
		} else if (videoStatus.titleId) {
			status.mediaName = videoStatus.titleId;
		}
	}

	// modeName: Blob has no structural mode concept (no scene mode/state
	// machine — see docs/blob-region-architecture.md) — left absent
	// rather than exposing a raw GUI draw-mode/background-mode enum.

	// activeEffects: compatibility-only, per DEC-015 (canonical effect
	// activity, when it exists, is authoritative; this field is not).
	// No canonical EffectActivityStatus owner exists for Blob yet (see
	// class header comment), so this mirrors the two real, currently-
	// selected effect names rather than being left to imply "no effects
	// running" when effects genuinely are.
	// One entry per distinct shader treatment on a live fragment; Original
	// runs no effect, so it adds none.
	if (core_.regionParams().fragmentsEnabled) {
		std::vector<std::string> names;
		core_.regionController().collectActiveEffectNames(names);
		std::sort(names.begin(), names.end());
		names.erase(std::unique(names.begin(), names.end()), names.end());
		for (const std::string & e : names) {
			if (!e.empty()) {
				status.activeEffects.push_back("region: " + e);
			}
		}
	}
	if (core_.backgroundConfig().mode == 2) {
		status.activeEffects.push_back("background: " + core_.backgroundConfig().effectName);
	}

	status.activeItemCount = core_.activeFragmentCount();
	status.paused = false;

	// semantic: only reported once there is a real video frame to derive
	// it from — std::nullopt (not a zeroed struct) whenever setup/active/
	// video-ready conditions aren't all met, so "genuinely zero regions"
	// and "no data yet" stay distinguishable (see SceneSemanticTypes.h /
	// migration report).
	if (core_.didSetup() && core_.isActive() && core_.hasVideoFrame()) {
		status.semantic = buildSemanticData();
	}

	if (core_.didSetup() && core_.isActive()) {
		const BlobBackgroundMode & current = kBackgroundModes[backgroundModeIndex_];
		SceneModeStatus mode;
		mode.modeId = current.id;
		mode.displayName = current.name;
		mode.index = backgroundModeIndex_;
		mode.count = kBackgroundModeCount;
		status.modeName = mode.displayName;
		status.mode = mode;
	}

	return status;
}

void BlobProductionScene::applyBackgroundMode() {
	// Always start from production values; entering Analysis Overlay then
	// layers its director on top, and leaving it never leaks dim/caps/palette.
	leaveAnalysisState();
	BlobSceneCore::BackgroundConfig & background = core_.backgroundConfig();
	background.mode = kBackgroundModes[backgroundModeIndex_].backgroundDrawMode;
	if (background.mode == 2) background.effectName = blobeffects::backgroundEffectId();
	if (analysisModeActive()) {
		director_.reset();
		overlay_.reset();
		applyAnalysisState();
	}
}

const std::string& BlobProductionScene::regionMap() const {
	if (regionMapAt_ >= 0.f && activeSeconds_ >= regionMapAt_ && activeSeconds_ - regionMapAt_ < 1.f / 15.f) return regionMap_.str();
	regionMapAt_ = activeSeconds_;
	char l1[40], l2[40];
	std::snprintf(l1, sizeof(l1), "%d REGIONS", core_.trackCount());
	std::snprintf(l2, sizeof(l2), "%d FRAGS COV %d%%", core_.activeFragmentCount(), int(std::lround(std::clamp(core_.occupiedAreaFraction(), 0.f, 1.f) * 100.f)));
	const std::string calibration = calibrator_.hudText(); // "CALIBRATING 2/12" while a clip without a preset is being tuned
	if (!calibration.empty()) std::snprintf(l2, sizeof(l2), "%s", calibration.c_str());
	regionMap_.begin(l1, l2);
	const float aspect = float(kNativeWidth) / float(kNativeHeight);
	for (const VideoRegion& r : core_.activeRegions()) {
		const ofRectangle& b = r.smoothedNormalizedBounds;
		if (b.width <= 0.f || b.height <= 0.f) continue;
		const float fade = r.missingSeconds > 0.f ? 0.4f : 1.f; // lost tracks held in their grace period read dimmer
		const float x0 = b.x * aspect, y0 = b.y, x1 = (b.x + b.width) * aspect, y1 = b.y + b.height;
		if (!r.effectName.empty()) regionMap_.box('F', symbio::Schematic::Primary, 0.35f * fade, x0, y0, x1, y1);
		regionMap_.box('O', r.effectName.empty() ? symbio::Schematic::Muted : symbio::Schematic::Primary, 0.9f * fade, x0, y0, x1, y1);
	}
	return regionMap_.str();
}

SceneSemanticData BlobProductionScene::buildSemanticData() const {
	// Blob First Production Acceptance narrow patch: the actual derivation
	// logic (bucketing/clamping/metric construction) now lives in
	// blobsemantics::compute() — an OF-free pure function, unchanged in
	// behavior from what used to be inline here, extracted specifically so
	// it can be exercised deterministically by
	// test/blob_semantic_mapping_tests.cpp with controlled inputs instead
	// of only via live video. This method's only remaining job is
	// gathering real, already-computed BlobSceneCore/timing state into an
	// Inputs value.
	blobsemantics::Inputs in;
	in.regionCount = core_.trackCount();
	in.fragmentCount = core_.activeFragmentCount();
	in.maxActiveFragments = core_.regionParams().maxActiveFragments;
	in.occupiedAreaFraction = core_.occupiedAreaFraction();
	in.activeSeconds = activeSeconds_;
	in.generation = generation_;
	SceneSemanticData data = blobsemantics::compute(in);
	data.metrics.push_back(schematicMetric("scene.blob.metric.schematic", regionMap()));
	return data;
}

SceneCapabilities BlobProductionScene::capabilities() const {
	SceneCapabilities caps;

	// NextMedia/PreviousMedia delegate to the canonical shared
	// VideoPlaybackService (executeCommand() below) — advertised
	// unconditionally, matching FakeScene's own static-descriptor
	// pattern; VideoPlaybackService::next()/previous() already reject
	// cleanly (return false, no state change) when navigation isn't
	// currently possible, so executeCommand()'s return value is the
	// truthful per-call signal, not this static list.
	SceneCommandDescriptor nextCmd;
	nextCmd.command = SceneCommand::NextMedia;
	nextCmd.label = "Next";
	nextCmd.shortLabel = "NEXT";
	nextCmd.prominent = false;
	caps.commands.push_back(nextCmd);

	SceneCommandDescriptor prevCmd;
	prevCmd.command = SceneCommand::PreviousMedia;
	prevCmd.label = "Previous";
	prevCmd.shortLabel = "PREV";
	prevCmd.prominent = false;
	caps.commands.push_back(prevCmd);

	// NextMode (Scene & Pattern Navigation): steps the three background
	// modes (Natural -> Desaturated -> No Background, wrapping).
	SceneCommandDescriptor modeCmd;
	modeCmd.command = SceneCommand::NextMode;
	modeCmd.label = "Next mode";
	modeCmd.shortLabel = "NEXT MODE";
	modeCmd.prominent = false;
	caps.commands.push_back(modeCmd);
	modeCmd.command = SceneCommand::PreviousMode;
	modeCmd.label = "Previous mode";
	modeCmd.shortLabel = "PREV MODE";
	caps.commands.push_back(modeCmd);

	// Regenerate: not advertised — no curated/proven-safe visual-variant
	// table exists yet (see migration report "Explicitly out of scope").
	// Reset: not advertised — product direction forbids a visible
	// reset/restart control; still reachable via SceneCommand::Reset
	// directly (executeCommand() below still honors it) for parity with
	// IEcopunkScene::reset()/FakeScene's own direct-vs-command split.
	return caps;
}

bool BlobProductionScene::executeCommand(SceneCommand command) {
	// Blob First Production Acceptance narrow patch: reject every command
	// (including the hidden, non-advertised Reset) before setup() has run
	// or after shutdown() has already happened, rather than silently
	// mutating core_ state in an invalid lifecycle position — see
	// didSetup_/didShutdown_'s own comment.
	if (!didSetup_ || didShutdown_) {
		return false;
	}
	switch (command) {
		case SceneCommand::NextMedia:
			return video_.next();
		case SceneCommand::PreviousMedia:
			return video_.previous();
		case SceneCommand::Reset:
			reset();
			return true;
		case SceneCommand::NextMode:
		case SceneCommand::PreviousMode:
			if (!core_.isActive()) return false;
			backgroundModeIndex_ = (backgroundModeIndex_
				+ (command == SceneCommand::NextMode ? 1 : kBackgroundModeCount - 1)) % kBackgroundModeCount;
			applyBackgroundMode();
			return true;
		case SceneCommand::Regenerate:
		default:
			return false;
	}
}

void BlobProductionScene::reset() {
	core_.reset();
	activeSeconds_ = 0.0f;
}

void BlobProductionScene::shutdown() {
	core_.shutdown();
	didShutdown_ = true;
}

// HUD-007 mode catalog: BlobProductionScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> BlobProductionScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < kBackgroundModeCount; ++i) modes.push_back({kBackgroundModes[i].id, kBackgroundModes[i].name, true});
	return modes;
}

bool BlobProductionScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_ || !core_.isActive()) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == backgroundModeIndex_) return true;
		backgroundModeIndex_ = i;
		applyBackgroundMode();
		return true;
	}
	return false;
}

bool BlobProductionScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
