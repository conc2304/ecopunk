#include "BlueprintProductionScene.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include "BESettings.h"
#include "BlueprintSemanticMapping.h"

namespace {

std::string cycleModeSemanticId(CycleMode mode) {
	switch (mode) {
		case CycleMode::GHOST_LAYERS: return "ghost_layers";
		case CycleMode::PERPETUAL: return "perpetual";
	}
	return std::string();
}

SceneMetric schematicMetric(const std::string& id, const std::string& value) {
	SceneMetric m;
	m.metricId = id;
	m.valueType = HudMetricValueType::Identifier;
	m.dataClass = HudDataClass::Literal;
	m.valueId = value;
	return m;
}

} // namespace

BlueprintProductionScene::BlueprintProductionScene(VideoPlaybackService& video)
	: video_(video) {
}

void BlueprintProductionScene::setup(const SceneServices& services) {
	// Same as Blob/Temporal: consumes the runtime's canonical
	// VideoPlaybackService directly (video_), not services' root strings.
	(void)services;

	BlueprintSceneCore::Config config;
	config.canvasW = kNativeWidth;
	config.canvasH = kNativeHeight;
	config.advanceMediaPerCycle = kMediaAdvancesAtCycleBoundary; // runtime suspends auto-advance while live
	// EDITORIAL_COLLAGE is the third entry of this scene's mode selection
	// (ghost_layers -> editorial_collage -> strata -> contact_sheet -> exploded_view -> section_cut via NEXT MODE). Off at
	// startup; scene id, HUD status schema and shared video/effect authority are
	// unchanged.
	config.editorialCollage = false;
	{ core_.setup(&video_, config); }
	didSetup_ = true;
}

void BlueprintProductionScene::activate() {
	// Fresh composition cycle on every activation (incl. reactivation) —
	// fragments, grid occupancy, annotations and erosion history are
	// cleared, so no pre-deactivation imagery survives.
	{ core_.activate(); }
	activeSeconds_ = 0.0f;
	generation_++;
}

void BlueprintProductionScene::deactivate() {
	// SceneManager stops calling update()/draw() on an inactive scene; the
	// composition simply stops advancing.
	core_.deactivate();
}

void BlueprintProductionScene::update(float dt) {
	if (!core_.isActive()) {
		return;
	}
	activeSeconds_ += dt;
	{ core_.update(dt); }
}

void BlueprintProductionScene::drawToCurrentTarget() {
	// ExperienceRuntime has already bound + cleared the runtime-owned scene
	// FBO. Artwork only — no debug text, occupancy overlay or dev panel.
	core_.draw();
}

glm::ivec2 BlueprintProductionScene::nativeRenderSize() const {
	return glm::ivec2(kNativeWidth, kNativeHeight);
}

std::string BlueprintProductionScene::sceneId() const {
	return kSceneId;
}

std::string BlueprintProductionScene::displayName() const {
	return "SIGNAL BLUEPRINT";
}

SceneHudStatus BlueprintProductionScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();
	status.health = (core_.didSetup() && core_.isActive()) ? SceneHealth::Ready : SceneHealth::Loading;

	// Compatibility-only mirror of the canonical video status — same as
	// Blob/Temporal.
	{
		VideoPlaybackStatus videoStatus = video_.status();
		if (videoStatus.fallbackDisplayTitle) {
			status.mediaName = videoStatus.fallbackDisplayTitle;
		} else if (videoStatus.titleId) {
			status.mediaName = videoStatus.titleId;
		}
	}

	// activeEffects: left empty — no canonical effect-activity owner, and
	// per-fragment shader names are artwork internals, not curated labels.
	if (core_.editorialCollage())
		status.activeItemCount = core_.collage().fragmentStats().visible;
	else if (core_.altGrammar() != nullptr)
		status.activeItemCount = core_.altGrammar()->stats().visible;
	else
		status.activeItemCount = static_cast<int>(core_.composition().getFragments().size());
	status.paused = false;

	// Semantic data only once there is real media to build fragments from.
	if (core_.didSetup() && core_.isActive() && core_.hasVideoFrame()) {
		status.semantic = buildSemanticData();
	}

	// Under EDITORIAL_COLLAGE the composition is pinned to GHOST_LAYERS, so the
	// frozen two-mode vocabulary below stays valid; NEXT MODE then steps the
	// plate template (see BlueprintSceneCore::requestNextMode()).
	// Scene & Pattern Navigation: BEComposition's two CycleModes. Each cycle
	// still draws its mode at random (selectNextMode()); NEXT MODE
	// (BEComposition::requestNextMode()) switches the running cycle's mode
	// until the next natural mode point. Read live, so the status changes
	// exactly when the composition's mode does.
	if (core_.didSetup() && core_.isActive()) {
		const CycleMode current = core_.composition().getCurrentMode();
		SceneModeStatus mode;
		// Grammar order == NEXT MODE order (BlueprintSceneCore::Grammar).
		mode.modeId = BlueprintSceneCore::grammarId(core_.grammar());
		mode.index = static_cast<int>(core_.grammar());
		if (core_.grammar() == BlueprintSceneCore::Grammar::Classic) mode.modeId = cycleModeSemanticId(current);
		mode.displayName = mode.modeId;
		mode.count = BlueprintSceneCore::GRAMMAR_COUNT;
		status.modeName = mode.displayName;
		status.mode = mode;
	}
	return status;
}

const std::string& BlueprintProductionScene::cycleTimeline(int phase, std::optional<float> progress, int fragments, int zoneA, int zoneB) const {
	if (timelineAt_ >= 0.f && activeSeconds_ >= timelineAt_ && activeSeconds_ - timelineAt_ < 1.f / 15.f) return timeline_.str();
	timelineAt_ = activeSeconds_;
	static const char* kWords[5] = {"BLANK", "PLACING", "BUILDING", "DISSOLVING", "HOLDING"};
	const int cur = std::clamp(phase, 0, 4);
	char l2[40];
	std::snprintf(l2, sizeof(l2), "%d FRAGS A%d B%d", fragments, zoneA, zoneB);
	timeline_.begin(kWords[cur], l2);
	// Equal-width segments in cycle order (the phases are not equal in length; this shows order and position).
	const float gap = 0.015f, w = (1.f - gap * 4.f) / 5.f;
	for (int i = 0; i < 5; ++i) {
		const float x0 = float(i) * (w + gap), x1 = x0 + w;
		if (i < cur) {
			timeline_.boxNorm('F', symbio::Schematic::Primary, 0.55f, x0, 0.25f, x1, 0.75f);
		} else if (i == cur) {
			const float p = progress ? std::clamp(*progress, 0.f, 1.f) : 0.f;
			if (p > 0.f) timeline_.boxNorm('F', symbio::Schematic::Accent, 0.7f, x0, 0.25f, x0 + w * p, 0.75f);
			timeline_.boxNorm('O', symbio::Schematic::Accent, 1.f, x0, 0.1f, x1, 0.9f);
		} else {
			timeline_.boxNorm('O', symbio::Schematic::Muted, 0.6f, x0, 0.25f, x1, 0.75f);
		}
	}
	return timeline_.str();
}

SceneSemanticData BlueprintProductionScene::buildSemanticData() const {
	const BEComposition& composition = core_.composition();
	const BECompositionState state = composition.getState();

	blueprintsemantics::Inputs in;
	in.phase = state.currentPhase;
	in.phaseElapsedSeconds = composition.getPhaseElapsed();
	in.phaseProgress = composition.getPhaseProgress();
	// DISSOLVE has no timer progress; its real progress is the share of scheduled fragments that have
	// finished fading (CompositionBase::getDissolveProgress). Same slot, so the HUD shows a moving
	// value for the whole phase instead of an empty bar.
	if (!in.phaseProgress && state.currentPhase == static_cast<int>(CompositionBase::CyclePhase::DISSOLVE)) in.phaseProgress = composition.getDissolveProgress();
	in.cycleModeId = cycleModeSemanticId(composition.getCurrentMode());
	in.fragmentCount = state.fragmentCount;
	in.zoneACount = state.zoneACount;
	in.zoneBCount = state.zoneBCount;
	in.maxFragments = MAX_FRAGMENTS;
	if (core_.editorialCollage()) {
		// The composition owns no fragments in this grammar; the same slots are
		// fed from the visible collage fragments (left/right halves = zones).
		const auto st = core_.collage().fragmentStats();
		in.fragmentCount = st.visible;
		in.zoneACount = st.left;
		in.zoneBCount = st.right;
		in.maxFragments = std::max(1, st.total);
	} else if (core_.altGrammar() != nullptr) {
		// Same slots fed from the grammar's visible parts (left/right halves = zones).
		const auto st = core_.altGrammar()->stats();
		in.fragmentCount = st.visible;
		in.zoneACount = st.left;
		in.zoneBCount = st.right;
		in.maxFragments = std::max(1, st.total);
	}
	in.activeSeconds = activeSeconds_;
	in.generation = generation_;
	SceneSemanticData data = blueprintsemantics::compute(in);
	data.metrics.push_back(schematicMetric("scene.blueprint.metric.schematic", cycleTimeline(in.phase, in.phaseProgress, in.fragmentCount, in.zoneACount, in.zoneBCount)));
	return data;
}

SceneCapabilities BlueprintProductionScene::capabilities() const {
	SceneCapabilities caps;

	// NextMedia/PreviousMedia delegate to the canonical shared
	// VideoPlaybackService — same pattern as Blob/Temporal.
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

	// Regenerate: a new composition cycle with a fresh seed — the exact path
	// CompositionBase::update() itself takes at the end of every cycle
	// (CompositionBase.cpp startCycle()), so it is a bounded, artwork-native
	// variation rather than a raw debug action.
	SceneCommandDescriptor regenCmd;
	regenCmd.command = SceneCommand::Regenerate;
	regenCmd.label = "Reseed";
	regenCmd.shortLabel = "RESEED";
	regenCmd.prominent = false;
	caps.commands.push_back(regenCmd);

	// NextMode: manual ghost_layers -> editorial_collage -> strata (separate from Regenerate,
	// which restarts the whole cycle and re-rolls the mode at random).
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

	// Reset: not advertised (product direction forbids a visible reset
	// control); still honored via executeCommand(), same split as Blob.
	return caps;
}

bool BlueprintProductionScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) {
		return false;
	}
	switch (command) {
		case SceneCommand::NextMedia:
			return video_.next();
		case SceneCommand::PreviousMedia:
			return video_.previous();
		case SceneCommand::Regenerate:
			if (!core_.isActive()) return false;
			core_.restartCycle();
			return true;
		case SceneCommand::NextMode:
			// ghost_layers -> editorial_collage -> strata; refused during DISSOLVE (the
			// composition's own mode change). Never advances shared media.
			if (!core_.isActive()) return false;
			return core_.requestNextMode();
		case SceneCommand::PreviousMode: // same refusal during DISSOLVE
			if (!core_.isActive()) return false;
			return core_.requestPreviousMode();
		case SceneCommand::Reset:
			reset();
			return true;
		default:
			return false;
	}
}

void BlueprintProductionScene::reset() {
	if (core_.isActive()) core_.restartCycle();
	activeSeconds_ = 0.0f;
}

void BlueprintProductionScene::shutdown() {
	core_.deactivate();
	didShutdown_ = true;
}

// HUD-007 mode catalog: the composition grammars, in NextMode order. The published modeId of the
// classic grammar is its cycle mode ("ghost_layers"), which grammarId() also returns.
std::vector<SceneModeDescriptor> BlueprintProductionScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < BlueprintSceneCore::GRAMMAR_COUNT; ++i) {
		const char* id = BlueprintSceneCore::grammarId(static_cast<BlueprintSceneCore::Grammar>(i));
		modes.push_back({id, id, true});
	}
	return modes;
}

bool BlueprintProductionScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_ || !core_.isActive()) return false;
	for (int i = 0; i < BlueprintSceneCore::GRAMMAR_COUNT; ++i) {
		const auto grammar = static_cast<BlueprintSceneCore::Grammar>(i);
		if (modeId != BlueprintSceneCore::grammarId(grammar)) continue;
		return grammar == core_.grammar() || core_.requestGrammar(grammar);
	}
	return false;
}

bool BlueprintProductionScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
