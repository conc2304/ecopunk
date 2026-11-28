#include "TemporalSeismographScene.h"

#include <cstdio>

namespace {
SceneMetric metric(const char* id, HudMetricValueType type, HudDataClass cls, float value, std::optional<float> norm = std::nullopt) {
	SceneMetric m;
	m.metricId = id; m.valueType = type; m.dataClass = cls; m.value = value; m.normalizedValue = norm;
	return m;
}
SceneMetric identifier(const char* id, const std::string& value) {
	SceneMetric m;
	m.metricId = id; m.valueType = HudMetricValueType::Identifier; m.dataClass = HudDataClass::Literal; m.valueId = value;
	return m;
}
}

void TemporalSeismographScene::setup(const SceneServices&) {
	if (didSetup_ && !didShutdown_) return;
	engine_.setFont(ofToDataPath("fonts/MadawaskaRiver.otf"), 30);
	engine_.setup(kNativeWidth, kNativeHeight);
	didSetup_ = true; didShutdown_ = false;
}

tseis::MediaIn TemporalSeismographScene::mediaIn() const {
	tseis::MediaIn in;
	in.tex = video_.currentTexture();
	in.pix = video_.currentPixels();
	in.frameNew = video_.isFrameNew();
	const VideoPlaybackStatus st = video_.status();
	in.positionSeconds = st.positionSeconds;
	in.key = st.mediaId.value_or("") + "#" + std::to_string(video_.activationCount());
	return in;
}

void TemporalSeismographScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	if (!engine_.ready()) engine_.setup(kNativeWidth, kNativeHeight); // deactivate() released the history
	engine_.resetHistory(); // nothing from a previous visit may persist
	active_ = true;
	activeSeconds_ = 0.f;
	generation_++;
}

void TemporalSeismographScene::deactivate() {
	active_ = false; // capture/analysis stop: update() and draw() are no-ops while inactive
	if (didSetup_ && !didShutdown_) engine_.release();
}

void TemporalSeismographScene::update(float dt) {
	if (!active_ || !engine_.ready()) return;
	activeSeconds_ += dt;
	engine_.update(dt, mediaIn());
}

void TemporalSeismographScene::drawToCurrentTarget() {
	if (!active_ || !engine_.ready()) return;
	engine_.draw(video_.currentTexture(), kNativeWidth, kNativeHeight);
}

SceneHudStatus TemporalSeismographScene::hudStatus() const {
	SceneHudStatus s;
	s.schemaVersion = 1;
	s.sceneId = kSceneId;
	s.displayName = displayName();
	{
		const VideoPlaybackStatus v = video_.status();
		if (v.fallbackDisplayTitle) s.mediaName = v.fallbackDisplayTitle;
		else if (v.titleId) s.mediaName = v.titleId;
	}
	SceneModeStatus mode;
	mode.modeId = tseis::modeId(engine_.modeIndex()); mode.displayName = tseis::modeLabel(engine_.modeIndex());
	mode.index = engine_.modeIndex(); mode.count = tseis::kModeCount;
	s.modeName = mode.displayName; s.mode = mode;
	if (didShutdown_) { s.health = SceneHealth::Failed; s.message = std::string("shut down"); return s; }
	if (!didSetup_ || !active_) { s.health = SceneHealth::Loading; return s; }

	const tseis::Core& c = engine_.core();
	const char* stateId = "scene.seismograph.state.recording";
	switch (engine_.state()) {
		case tseis::State::Unavailable:
			s.health = SceneHealth::Degraded; s.message = std::string("No video frame; history not recording");
			stateId = "scene.seismograph.state.unavailable"; break;
		case tseis::State::Stalled:
			s.health = SceneHealth::Degraded; s.message = std::string("Media stalled; recording paused");
			stateId = "scene.seismograph.state.stalled"; break;
		case tseis::State::Warming: {
			char b[64]; std::snprintf(b, sizeof b, "Warming %.1f/%.0fs", c.validSeconds(), c.windowSeconds());
			s.health = SceneHealth::Ready; s.message = std::string(b);
			stateId = "scene.seismograph.state.warming"; break;
		}
		case tseis::State::Recording: s.health = SceneHealth::Ready; break;
	}
	if (!engine_.analysisAvailable()) s.statusLines.push_back("ANALYSIS UNAVAILABLE");
	s.progress = c.fill();
	if (engine_.analysisAvailable() && c.haveActivity()) s.motionEnergy = c.overallActivity();

	SceneSemanticData d;
	d.state.primaryStateId = stateId;
	d.timing.activeSeconds = activeSeconds_;
	d.timing.stateProgress = c.fill();
	d.timing.generation = generation_;
	if (engine_.analysisAvailable() && c.haveActivity()) d.activity.overall = c.overallActivity();
	// Two selector rows in universal.effect_summary (SAMPLE / TIME), data-driven like the other selector scenes.
	d.metrics.push_back(identifier("scene.seismograph.metric.c0_label", "SAMPLE"));
	d.metrics.push_back(identifier("scene.seismograph.metric.c0_value", engine_.sampleName()));
	d.metrics.push_back(identifier("scene.seismograph.metric.c0_pos", std::to_string(engine_.sampleIndex() + 1) + "/" + std::to_string(tseis::kAxisSteps)));
	d.metrics.push_back(identifier("scene.seismograph.metric.c1_label", "TIME"));
	d.metrics.push_back(identifier("scene.seismograph.metric.c1_value", engine_.timeName()));
	d.metrics.push_back(identifier("scene.seismograph.metric.c1_pos", std::to_string(engine_.timeIndex() + 1) + "/" + std::to_string(tseis::kAxisSteps)));
	d.metrics.push_back(metric("scene.seismograph.metric.history_seconds", HudMetricValueType::DurationSeconds, HudDataClass::Literal, c.validSeconds()));
	d.metrics.push_back(metric("scene.seismograph.metric.events", HudMetricValueType::Count, HudDataClass::Literal, float(c.eventsTotal())));
	s.semantic = d;
	return s;
}

SceneCapabilities TemporalSeismographScene::capabilities() const {
	SceneCapabilities caps;
	SceneCommandDescriptor next; next.command = SceneCommand::NextMedia; next.label = "Next"; next.shortLabel = "NEXT";
	SceneCommandDescriptor prev; prev.command = SceneCommand::PreviousMedia; prev.label = "Previous"; prev.shortLabel = "PREV";
	SceneCommandDescriptor mode; mode.command = SceneCommand::NextMode; mode.label = "Next mode"; mode.shortLabel = "NEXT MODE";
	SceneCommandDescriptor modeBack; modeBack.command = SceneCommand::PreviousMode; modeBack.label = "Previous mode"; modeBack.shortLabel = "PREV MODE";
	caps.commands = {next, prev, mode, modeBack};
	for (auto [id, label] : {std::pair<const char*, const char*>{"sample", "SAMPLE"}, {"time", "TIME"}}) {
		SceneOptionAxis a; a.id = id; a.label = label; a.count = tseis::kAxisSteps;
		caps.optionAxes.push_back(a);
	}
	return caps;
}

bool TemporalSeismographScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::NextMode: engine_.nextMode(); generation_++; return true; // history is continuous across modes
		case SceneCommand::PreviousMode: engine_.previousMode(); generation_++; return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

bool TemporalSeismographScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || (delta != 1 && delta != -1)) return false;
	if (axisIndex == 0) engine_.stepSample(delta);
	else if (axisIndex == 1) engine_.stepTime(delta);
	else return false;
	return true; // history is kept: a retune, not a cut
}

void TemporalSeismographScene::reset() {
	if (!didSetup_ || didShutdown_) return;
	engine_.setDefaults(); // defaults; the record itself is kept
	activeSeconds_ = 0.f;
	generation_++;
}

void TemporalSeismographScene::shutdown() {
	active_ = false;
	if (didSetup_ && !didShutdown_) engine_.release();
	didShutdown_ = true;
}

// HUD-007 mode catalog: TemporalSeismographScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> TemporalSeismographScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < tseis::kModeCount; ++i) modes.push_back({tseis::modeId(i), tseis::modeLabel(i), true});
	return modes;
}

bool TemporalSeismographScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == engine_.modeIndex()) return true;
		engine_.setMode(i);
		generation_++;
		return true;
	}
	return false;
}

bool TemporalSeismographScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
