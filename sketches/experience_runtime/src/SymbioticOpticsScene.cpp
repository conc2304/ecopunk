#include "SymbioticOpticsScene.h"

#include "ofMain.h"

#include <algorithm>

using symbio::Director;

namespace {
SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m;
	m.metricId = id;
	m.valueType = HudMetricValueType::Identifier;
	m.dataClass = HudDataClass::Literal;
	m.valueId = value;
	return m;
}
} // namespace

SymbioticOpticsScene::SymbioticOpticsScene(VideoPlaybackService& video) : video_(video) {}

void SymbioticOpticsScene::setup(const SceneServices& services) {
	(void)services;
	shaderOk_ = renderer_.setup();
	// Verification only: EXPERIENCE_RUNTIME_SYMBIOTIC_START_MODE=<0..1> starts on a given composition.
	if (const char* start = std::getenv("EXPERIENCE_RUNTIME_SYMBIOTIC_START_MODE")) director_.setMode(ofToInt(start));
	didSetup_ = true;
	didShutdown_ = false;
	refreshSchematic();
}

void SymbioticOpticsScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	active_ = true;
	haveFrame_ = false;
	time_ = 0.f;
	++generation_;
	director_.reseed(director_.seed()); // the same deterministic layout from its start; controls persist
	refreshSchematic();
}

void SymbioticOpticsScene::deactivate() { active_ = false; }

void SymbioticOpticsScene::update(float dt) {
	if (!active_) return;
	dt = std::clamp(dt, 0.f, 0.1f);
	time_ += dt;
	director_.update(dt);
	schematicAge_ += dt;
	if (schematicAge_ >= kSchematicInterval) refreshSchematic();
}

// Mode and control changes refresh at once, so the HUD never shows the previous mode's picture.
void SymbioticOpticsScene::refreshSchematic() {
	director_.describe(schematic_);
	schematicAge_ = 0.f;
}

void SymbioticOpticsScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_) return;
	const ofTexture* tex = video_.currentTexture();
	haveFrame_ = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	if (!haveFrame_ || !shaderOk_) {
		ofPushStyle();
		ofSetColor(0);
		ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight);
		ofPopStyle();
		return;
	}
	director_.emit(frame_);
	renderer_.draw(*tex, frame_, float(kNativeWidth), float(kNativeHeight));
}

SceneHudStatus SymbioticOpticsScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();
	if (didShutdown_) { status.health = SceneHealth::Failed; status.message = std::string("shut down"); }
	else if (!didSetup_ || !active_) status.health = SceneHealth::Loading;
	else if (!shaderOk_) { status.health = SceneHealth::Degraded; status.message = std::string("Optical shader unavailable"); }
	else if (!haveFrame_) { status.health = SceneHealth::Degraded; status.message = std::string("No video frame"); }
	else status.health = SceneHealth::Ready;
	{
		const VideoPlaybackStatus vs = video_.status();
		if (vs.fallbackDisplayTitle) status.mediaName = vs.fallbackDisplayTitle;
		else if (vs.titleId) status.mediaName = vs.titleId;
	}
	const int mode = director_.mode();
	if (didSetup_ && !didShutdown_) {
		SceneModeStatus m;
		m.modeId = Director::modeId(mode);
		m.displayName = Director::modeTitle(mode);
		m.index = mode;
		m.count = symbio::kModes;
		status.mode = m;
		status.modeName = m.displayName;
	}
	if (didSetup_ && active_ && !didShutdown_) {
		SceneSemanticData data;
		data.state.primaryStateId = "scene.symbiotic.state.online";
		data.timing.activeSeconds = time_;
		data.timing.generation = generation_;
		data.metrics.reserve(8);
		for (int d = 0; d < symbio::kDials; ++d) {
			if (!director_.dialApplicable(mode, d)) continue;
			const std::string k = "scene.symbiotic.metric.c" + std::to_string(d) + "_";
			const auto spec = Director::dialSpec(mode, d);
			data.metrics.push_back(identifierMetric(k + "label", spec.label));
			data.metrics.push_back(identifierMetric(k + "value", director_.valueText(mode, d)));
			data.metrics.push_back(identifierMetric(k + "pos", std::to_string(director_.dial(mode, d) + 1) + "/" + std::to_string(spec.detents)));
		}
		data.metrics.push_back(identifierMetric("scene.symbiotic.metric.mode", Director::modeId(mode)));
		data.metrics.push_back(identifierMetric("scene.symbiotic.metric.schematic", schematic_.str()));
		status.activeItemCount = director_.itemCount();
		status.semantic = std::move(data);
	}
	status.paused = false;
	return status;
}

SceneCapabilities SymbioticOpticsScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) {
		SceneCommandDescriptor d;
		d.command = c;
		d.label = label;
		d.shortLabel = shortLabel;
		caps.commands.push_back(d);
	};
	cmd(SceneCommand::NextMedia, "Next", "NEXT");
	cmd(SceneCommand::PreviousMedia, "Previous", "PREV");
	cmd(SceneCommand::Regenerate, "Reseed", "RESEED");
	cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE");
	cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	// Both slots are always advertised (capabilities are cached per activation); the HUD shows a row only while
	// that control publishes metrics.
	for (int d = 0; d < symbio::kDials; ++d) {
		SceneOptionAxis a;
		a.id = "dial" + std::to_string(d);
		a.label = Director::dialSpec(director_.mode(), d).label;
		a.count = Director::dialSpec(director_.mode(), d).detents;
		caps.optionAxes.push_back(a);
	}
	return caps; // Reset honoured, not advertised
}

bool SymbioticOpticsScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::Regenerate:
			++generation_;
			if (director_.mode() == symbio::BasicMirror) director_.curatedMirrorStep();
			else director_.reseed(director_.seed() * 1664525u + 1013904223u + uint32_t(generation_));
			break;
		case SceneCommand::NextMode: director_.setMode(director_.mode() + 1); break;
		case SceneCommand::PreviousMode: director_.setMode(director_.mode() - 1); break;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
	refreshSchematic();
	return true;
}

bool SymbioticOpticsScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || axisIndex < 0 || axisIndex >= symbio::kDials) return false;
	const int mode = director_.mode();
	if (!director_.dialApplicable(mode, axisIndex)) return false;
	director_.setDial(mode, axisIndex, director_.dial(mode, axisIndex) + (delta > 0 ? 1 : -1));
	refreshSchematic();
	return true;
}

std::vector<SceneModeDescriptor> SymbioticOpticsScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < symbio::kModes; ++i) modes.push_back({Director::modeId(i), Director::modeTitle(i), true});
	return modes;
}

bool SymbioticOpticsScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	for (int i = 0; i < symbio::kModes; ++i) {
		if (modeId != Director::modeId(i)) continue;
		if (i != director_.mode()) {
			director_.setMode(i);
			refreshSchematic();
		}
		return true;
	}
	return false;
}

bool SymbioticOpticsScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}

bool SymbioticOpticsScene::qualityTiersAvailable(std::string& whyNot) const {
	if (!didSetup_ || didShutdown_ || !active_) whyNot = "scene is not live";
	else if (!shaderOk_) whyNot = "optical shader unavailable";
	else return true;
	return false;
}

std::string SymbioticOpticsScene::qualityCapabilityKey() const { return Director::modeId(director_.mode()); }

std::string SymbioticOpticsScene::effectiveQualityProfile() const {
	return Director::modeHasQualityPaths(director_.mode()) ? requestedProfile_ : std::string(kProfileOriginal);
}

bool SymbioticOpticsScene::applyQualityProfile(const std::string& profileId) {
	std::string why;
	if (!qualityTiersAvailable(why)) return false;
	const int tier = profileId == kProfileOriginal ? 0 : profileId == kProfileBalanced ? 1 : profileId == kProfileAggressive ? 2 : -1;
	if (tier < 0 || (tier > 0 && !Director::modeHasQualityPaths(director_.mode()))) return false;
	requestedProfile_ = profileId;
	director_.setTier(tier);
	refreshSchematic();
	return true;
}

void SymbioticOpticsScene::reset() {
	director_.resetDials();
	director_.reseed(Director::kDefaultSeed);
	time_ = 0.f;
	refreshSchematic();
}

void SymbioticOpticsScene::shutdown() {
	active_ = false;
	didShutdown_ = true;
	renderer_.exit();
}
