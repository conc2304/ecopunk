#include "QuadrantProductionScene.h"
#include <cstdlib>


#include "ofFileUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include <cctype>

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

namespace {

quadrantsemantics::Expansion expansionOf(quadrantcrosshair::ExpansionState s) {
	using quadrantcrosshair::ExpansionState;
	switch (s) {
		case ExpansionState::IDLE: return quadrantsemantics::Expansion::Idle;
		case ExpansionState::TRAVEL_OUT: return quadrantsemantics::Expansion::TravelOut;
		case ExpansionState::HOLD: return quadrantsemantics::Expansion::Hold;
		case ExpansionState::TRAVEL_BACK: return quadrantsemantics::Expansion::TravelBack;
	}
	return quadrantsemantics::Expansion::Idle;
}

} // namespace

QuadrantProductionScene::QuadrantProductionScene(VideoPlaybackService& video)
	: video_(video) {
}

void QuadrantProductionScene::setup(const SceneServices& services) {
	// Same as the other production scenes: consumes the runtime's canonical
	// VideoPlaybackService directly (video_), not services' root strings.
	(void)services;

	quadrantcrosshair::QuadrantSceneCore::Config config;
	config.canvasW = kNativeWidth;
	config.canvasH = kNativeHeight;
	config.trackWindow = false;
	// Canonical shader files delivered by scripts/sync-video-effect-assets.py
	// per this sketch's effect-manifest.json (byte-identical to the
	// standalone's copies).
	config.shaderLayout = quadrantcrosshair::ShaderLibrary::AssetLayout::CanonicalSync;
	// Motion extraction: the same files the runtime's shared MotionExtraction
	// (Blueprint) loads.
	config.motionVertShader = "shared-video-effects/common/vert.glsl";
	config.motionAccumShader = "shaders/motion_accum.glsl";
	config.motionExtractShader = "shaders/motion_extract.glsl";
	config.showHudInformationLayer = false; // the production HUD carries it
	{ core_.setup(config); }
	didSetup_ = true;
}

quadrantcrosshair::QuadrantSceneCore::VideoFrame QuadrantProductionScene::canonicalFrame() const {
	quadrantcrosshair::QuadrantSceneCore::VideoFrame frame;
	frame.texture = video_.currentTexture();
	frame.pixels = video_.currentPixels();
	frame.isFrameNew = video_.isFrameNew();
	return frame;
}

void QuadrantProductionScene::observeCanonicalMedia(bool notifyCore) {
	const VideoPlaybackStatus status = video_.status();
	if (!status.mediaId.has_value() || *status.mediaId == observedMediaId_) return;
	observedMediaId_ = *status.mediaId;
	mediaChangesSeen_++;
	if (notifyCore) {
		// The standalone passes VideoSystem's filename; HudManager classifies
		// it by keyword for its nature copy. Same here from the canonical path.
		const std::optional<std::string> path = video_.currentAbsolutePath();
		core_.onMediaChanged(path ? ofFilePath::getFileName(*path) : observedMediaId_);
	}
}

void QuadrantProductionScene::applyMode(int index) {
	using QM = quadrantcrosshair::QuadrantManager;
	const int presets = core_.crosshair().getPresetCount();
	modeIndex_ = ((index % (presets + kExtraModes)) + presets + kExtraModes) % (presets + kExtraModes);
	if (modeIndex_ < presets) {
		core_.crosshair().setPreset(modeIndex_);
		core_.setCompositionStyle(QM::Theme::All, QM::Behavior::Independent);
	} else if (modeIndex_ == presets) { // LINEWORK
		core_.crosshair().setPreset(0);
		core_.setCompositionStyle(QM::Theme::Linework, QM::Behavior::Independent);
	} else { // RELAY
		core_.crosshair().setPreset(0);
		core_.setCompositionStyle(QM::Theme::All, QM::Behavior::Relay);
	}
}

void QuadrantProductionScene::activate() {
	// Fresh composition on every activation (incl. reactivation): idle
	// quadrants, re-dealt decks, cleared erosion and motion history,
	// crosshair/trigger/expansion/HUD-layer state rebuilt.
	core_.activate();
	modeIndex_ = 0; // activation resets the crosshair to DRIFT and the style to the original
	// Verification only (EXPERIENCE_RUNTIME_QUADRANT_START_MODE=<0..6>): start on a given mode so a
	// capture run can stay in it. Unset in production.
	if (const char* v = std::getenv("EXPERIENCE_RUNTIME_QUADRANT_START_MODE")) applyMode(std::atoi(v));
	// Label the HUD layer for the media playing right now.
	observedMediaId_.clear();
	observeCanonicalMedia(true);
	activeSeconds_ = 0.0f;
	lastPrimaryStateId_.clear();
	stateElapsedSeconds_ = 0.0f;
	generation_++;
}

void QuadrantProductionScene::deactivate() {
	// SceneManager stops calling update()/draw() on an inactive scene; the
	// composition simply stops advancing. Allocated FBOs are kept (reused on
	// reactivation, which clears them) so repeated switching does not churn
	// GPU memory.
	core_.deactivate();
}

void QuadrantProductionScene::update(float dt) {
	if (!core_.isActive()) {
		return;
	}
	activeSeconds_ += dt;
	// Canonical video already advanced this frame in RuntimeServices::update().
	observeCanonicalMedia(true);
	{ core_.update(dt, canonicalFrame()); }

	const std::string state = quadrantsemantics::primaryStateId(semanticInputs());
	if (state != lastPrimaryStateId_) {
		lastPrimaryStateId_ = state;
		stateElapsedSeconds_ = 0.0f;
	} else {
		stateElapsedSeconds_ += dt;
	}
}

void QuadrantProductionScene::drawToCurrentTarget() {
	// ExperienceRuntime has already bound + cleared the runtime-owned scene
	// FBO. Artwork only — no DebugMode, no hud_overlay takeover.
	core_.draw(canonicalFrame());
}

glm::ivec2 QuadrantProductionScene::nativeRenderSize() const {
	return glm::ivec2(kNativeWidth, kNativeHeight);
}

std::string QuadrantProductionScene::sceneId() const {
	return kSceneId;
}

std::string QuadrantProductionScene::displayName() const {
	return "FIELD SURVEY";
}

quadrantsemantics::Inputs QuadrantProductionScene::semanticInputs() const {
	quadrantsemantics::Inputs in;
	const auto& quadrants = core_.quadrants();
	for (int q = 0; q < 4; ++q) {
		const auto telemetry = quadrants.getTelemetry(q);
		in.channelPhase[static_cast<size_t>(q)] = quadrantsemantics::channelPhaseFromTelemetry(telemetry.phase);
		in.channelEffect[static_cast<size_t>(q)] = telemetry.activeShader;
	}
	in.expansion = expansionOf(core_.expansionDirector().getState());
	if (core_.expansionDirector().isActive()) in.expansionQuadrant = core_.expansionDirector().getTargetQuadrant();
	in.expansionT = core_.expansionDirector().getExpansionT();
	in.crosshairPreset = core_.crosshair().getCurrentPreset();
	in.motionEnergy = core_.motionExtraction().getMotionEnergy();
	in.stateElapsedSeconds = stateElapsedSeconds_;
	in.activeSeconds = activeSeconds_;
	in.generation = generation_;
	return in;
}

const std::string& QuadrantProductionScene::cellMap() const {
	if (cellMapAt_ >= 0.f && activeSeconds_ >= cellMapAt_ && activeSeconds_ - cellMapAt_ < 1.f / 15.f) return cellMap_.str();
	cellMapAt_ = activeSeconds_;
	const auto in = semanticInputs();
	const float W = float(kNativeWidth), H = float(kNativeHeight), aspect = W / H;
	const auto ch = core_.crosshair().getState();
	const float cx = std::clamp(ch.cx / W, 0.f, 1.f) * aspect, cy = std::clamp(ch.cy / H, 0.f, 1.f);
	int active = 0;
	for (int q = 0; q < 4; ++q) active += !in.channelEffect[size_t(q)].empty();
	char l1[40], l2[40];
	std::snprintf(l1, sizeof(l1), "%d/4 CELLS ACTIVE", active);
	if (in.expansion != quadrantsemantics::Expansion::Idle && in.expansionQuadrant >= 0)
		std::snprintf(l2, sizeof(l2), "EXPAND Q%d %d%%", in.expansionQuadrant + 1, int(std::lround(std::clamp(in.expansionT, 0.f, 1.f) * 100.f)));
	else
		std::snprintf(l2, sizeof(l2), "MOTION %d%%", int(std::lround(std::clamp(in.motionEnergy / 0.3f, 0.f, 1.f) * 100.f)));
	cellMap_.begin(l1, l2);
	const float x0[4] = {0.f, cx, 0.f, cx}, x1[4] = {cx, aspect, cx, aspect};
	const float y0[4] = {0.f, 0.f, cy, cy}, y1[4] = {cy, cy, 1.f, 1.f};
	for (int q = 0; q < 4; ++q) {
		const bool on = !in.channelEffect[size_t(q)].empty();
		const bool growing = in.expansion != quadrantsemantics::Expansion::Idle && in.expansionQuadrant == q;
		if (on || growing) cellMap_.box('F', growing ? symbio::Schematic::Accent : symbio::Schematic::Primary, growing ? 0.5f : 0.35f, x0[q], y0[q], x1[q], y1[q]);
		cellMap_.box('O', on || growing ? symbio::Schematic::Primary : symbio::Schematic::Muted, on || growing ? 0.9f : 0.5f, x0[q], y0[q], x1[q], y1[q]);
	}
	// Crosshair path over about the last second and a half.
	trail_.push_back({cx, cy});
	while (trail_.size() > 22) trail_.pop_front();
	if (trail_.size() >= 2) {
		std::vector<symbio::Vec2> pts(trail_.begin(), trail_.end());
		cellMap_.add('L', symbio::Schematic::Accent, 0.6f, pts.data(), int(pts.size()));
	}
	const float arm = 0.07f;
	cellMap_.segment('L', symbio::Schematic::Accent, 1.f, {cx - arm, cy}, {cx + arm, cy});
	cellMap_.segment('L', symbio::Schematic::Accent, 1.f, {cx, cy - arm}, {cx, cy + arm});
	return cellMap_.str();
}

SceneSemanticData QuadrantProductionScene::buildSemanticData() const {
	SceneSemanticData data = quadrantsemantics::compute(semanticInputs());
	data.metrics.push_back(schematicMetric("scene.quadrant.metric.schematic", cellMap()));
	return data;
}

SceneHudStatus QuadrantProductionScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();
	status.health = (core_.didSetup() && core_.isActive()) ? SceneHealth::Ready : SceneHealth::Loading;

	// Compatibility-only mirror of the canonical video status — same as the
	// other production scenes.
	{
		VideoPlaybackStatus videoStatus = video_.status();
		if (videoStatus.fallbackDisplayTitle) {
			status.mediaName = videoStatus.fallbackDisplayTitle;
		} else if (videoStatus.titleId) {
			status.mediaName = videoStatus.titleId;
		}
	}

	// activeEffects: left empty — no canonical effect-activity owner; the
	// per-quadrant shader names are published as semantic channel metrics.
	int online = 0;
	for (int q = 0; q < 4; ++q) {
		if (core_.quadrants().getTelemetry(q).phase == "ONLINE") online++;
	}
	status.activeItemCount = online;
	status.paused = false;

	if (core_.didSetup() && core_.isActive() && video_.currentTexture() != nullptr) {
		status.semantic = buildSemanticData();
	}

	// Scene & Pattern Navigation: the crosshair's five motion strategies
	// (CrosshairSystem presets DRIFT/SCAN/HUNT/NERVOUS/ORBIT). The crosshair
	// position drives the quadrant split, colour sampling and expansions,
	// and its speed drives VELOCITY re-deals, so each strategy changes the
	// composition's pacing — rendering itself is shared.
	if (core_.didSetup() && core_.isActive()) {
		const quadrantcrosshair::CrosshairSystem& crosshair = core_.crosshair();
		const int presets = crosshair.getPresetCount();
		SceneModeStatus mode;
		mode.modeId = modeIdAt(modeIndex_);
		mode.displayName = modeNameAt(modeIndex_);
		mode.index = modeIndex_;
		mode.count = presets + kExtraModes;
		status.modeName = mode.displayName;
		status.mode = mode;
	}
	return status;
}

SceneCapabilities QuadrantProductionScene::capabilities() const {
	SceneCapabilities caps;

	// NextMedia/PreviousMedia delegate to the canonical shared
	// VideoPlaybackService — same pattern as every other production scene.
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

	// NextMode (Scene & Pattern Navigation): next crosshair motion strategy.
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

	// Regenerate: not advertised. The standalone's only candidates are the
	// expansion trigger keys (E/F1-F4, commented "for testing") and raw preset
	// / overlay / output-mode cycling — no curated reseed exists. Reset: not
	// advertised (product direction); still honored via executeCommand().
	return caps;
}

bool QuadrantProductionScene::executeCommand(SceneCommand command) {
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
			applyMode(modeIndex_ + (command == SceneCommand::NextMode ? 1 : -1)); // applyMode wraps
			return true;
		case SceneCommand::Regenerate:
		default:
			return false;
	}
}

void QuadrantProductionScene::reset() {
	if (core_.isActive()) {
		core_.activate();
		modeIndex_ = 0;
		observedMediaId_.clear();
		observeCanonicalMedia(true);
	}
	activeSeconds_ = 0.0f;
	lastPrimaryStateId_.clear();
	stateElapsedSeconds_ = 0.0f;
}

void QuadrantProductionScene::shutdown() {
	core_.deactivate();
	didShutdown_ = true;
}

std::string QuadrantProductionScene::modeIdAt(int index) const {
	const quadrantcrosshair::CrosshairSystem& crosshair = core_.crosshair();
	const int presets = crosshair.getPresetCount();
	if (index >= presets) return index == presets ? "linework" : "relay";
	std::string id = crosshair.getPresetName(index);
	std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return "motion_" + id;
}

std::string QuadrantProductionScene::modeNameAt(int index) const {
	const quadrantcrosshair::CrosshairSystem& crosshair = core_.crosshair();
	const int presets = crosshair.getPresetCount();
	if (index >= presets) return index == presets ? "LINEWORK" : "RELAY";
	return crosshair.getPresetName(index);
}

// HUD-007 mode catalog: QuadrantProductionScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> QuadrantProductionScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < core_.crosshair().getPresetCount() + kExtraModes; ++i) modes.push_back({modeIdAt(i), modeNameAt(i), true});
	return modes;
}

bool QuadrantProductionScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_ || !core_.isActive()) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == modeIndex_) return true;
		applyMode(i);
		return true;
	}
	return false;
}

bool QuadrantProductionScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
