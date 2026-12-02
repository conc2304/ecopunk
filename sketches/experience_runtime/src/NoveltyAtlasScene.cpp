#include "NoveltyAtlasScene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

void NoveltyAtlasScene::setup(const SceneServices&) {
	if (didSetup_ && !didShutdown_) return;
	engine_.setFont(ofToDataPath("fonts/MadawaskaRiver.otf"), 13);
	engine_.setup(kNativeWidth, kNativeHeight);
	fxBridge_.setup(engine_); // canonical shared effects via VideoEffectService (no per-effect binding here)
	if (const char* c = std::getenv("EXPERIENCE_RUNTIME_ATLAS_COMPOSITION")) engine_.setComposition(std::atoi(c));
	didSetup_ = true; didShutdown_ = false;
}

natlas::MediaIn NoveltyAtlasScene::mediaIn() const {
	natlas::MediaIn in;
	in.tex = video_.currentTexture();
	in.pix = video_.currentPixels();
	in.frameNew = video_.isFrameNew();
	const VideoPlaybackStatus st = video_.status();
	in.positionSeconds = st.positionSeconds;
	in.key = st.mediaId.value_or("") + "#" + std::to_string(video_.activationCount());
	return in;
}

void NoveltyAtlasScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	if (!engine_.ready()) engine_.setup(kNativeWidth, kNativeHeight); // deactivate() released the specimen pool
	engine_.resetAll();                                                // fresh baseline, no events from a previous visit
	active_ = true;
	activeSeconds_ = 0.f;
	generation_++;
}

void NoveltyAtlasScene::deactivate() {
	active_ = false; // analysis stops: update() and draw() are no-ops while inactive
	if (didSetup_ && !didShutdown_) engine_.release();
}

void NoveltyAtlasScene::update(float dt) {
	if (!active_ || !engine_.ready()) return;
	activeSeconds_ += dt; fxBridge_.tick(dt);
	engine_.update(dt, mediaIn());
}

void NoveltyAtlasScene::drawToCurrentTarget() {
	if (!active_ || !engine_.ready()) return;
	engine_.draw(video_.currentTexture(), kNativeWidth, kNativeHeight);
}

const std::string& NoveltyAtlasScene::surveyMap() const {
	if (surveyMapAt_ >= 0.f && activeSeconds_ >= surveyMapAt_ && activeSeconds_ - surveyMapAt_ < 1.f / 15.f) return surveyMap_.str();
	surveyMapAt_ = activeSeconds_;
	const float aspect = float(kNativeWidth) / float(kNativeHeight);
	char l1[40], l2[40];
	if (engine_.colorMode()) {
		const natlas::ColorCore& cc = engine_.color();
		std::snprintf(l1, sizeof(l1), "COLOR SAMPLING");
		std::snprintf(l2, sizeof(l2), "%d SPECIMENS", cc.trayCount());
		surveyMap_.begin(l1, l2);
		for (int i = 0; i < natlas::kTrayMax; ++i) {
			const natlas::Tray& t = cc.tray(i);
			if (!t.valid) continue;
			const natlas::Rect r = t.displayRect();
			surveyMap_.box('F', symbio::Schematic::Primary, 0.15f + 0.4f * std::clamp(t.alpha, 0.f, 1.f), r.x0 * aspect, r.y0, r.x1 * aspect, r.y1);
			surveyMap_.box('O', symbio::Schematic::Primary, 0.9f, r.x0 * aspect, r.y0, r.x1 * aspect, r.y1);
		}
		return surveyMap_.str();
	}
	const natlas::Core& c = engine_.core();
	const char* word = "SURVEYING";
	switch (c.state()) {
		case natlas::State::Unavailable: word = "NO ANALYSIS"; break;
		case natlas::State::Warming: word = "WARMING"; break;
		case natlas::State::Inspecting: word = "INSPECTING"; break;
		case natlas::State::Releasing: word = "RELEASING"; break;
		case natlas::State::Settling: word = "SETTLING"; break;
		default: break;
	}
	std::snprintf(l1, sizeof(l1), "%s", word);
	std::snprintf(l2, sizeof(l2), "%d EVENTS RETAINED", c.retainedEvents());
	surveyMap_.begin(l1, l2);
	const float cw = aspect / float(natlas::kCols), ch = 1.f / float(natlas::kRows);
	for (int cy = 0; cy < natlas::kRows; ++cy)
		for (int cx = 0; cx < natlas::kCols; ++cx) {
			const int i = cy * natlas::kCols + cx;
			if (!c.cellActive(i)) continue;
			surveyMap_.box('F', symbio::Schematic::Primary, 0.25f + 0.6f * std::clamp(c.cellScore(i), 0.f, 1.f), float(cx) * cw, float(cy) * ch, float(cx + 1) * cw, float(cy + 1) * ch);
		}
	const int current = c.currentEvent();
	for (int i = 0; i < c.eventSlots(); ++i) {
		const natlas::Event& e = c.event(i);
		if (!e.valid) continue;
		const natlas::Rect r = c.view().toDisplay(e.srcRect);
		surveyMap_.box('O', i == current ? symbio::Schematic::Accent : symbio::Schematic::Muted, i == current ? 1.f : 0.6f,
			std::clamp(r.x0, 0.f, 1.f) * aspect, std::clamp(r.y0, 0.f, 1.f), std::clamp(r.x1, 0.f, 1.f) * aspect, std::clamp(r.y1, 0.f, 1.f));
	}
	return surveyMap_.str();
}

SceneHudStatus NoveltyAtlasScene::hudStatus() const {
	SceneHudStatus s;
	s.schemaVersion = 1;
	s.sceneId = kSceneId;
	s.displayName = displayName();
	{
		const VideoPlaybackStatus v = video_.status();
		if (v.fallbackDisplayTitle) s.mediaName = v.fallbackDisplayTitle;
		else if (v.titleId) s.mediaName = v.titleId;
	}
	{
		SceneModeStatus mode; // the composition (layout); sensitivity is reported as a metric
		const natlas::CompositionInfo& ci = natlas::compositionInfo(engine_.composition());
		mode.modeId = ci.id; mode.displayName = ci.label; mode.index = engine_.composition(); mode.count = natlas::kCompositionCount;
		s.modeName = mode.displayName; s.mode = mode;
	}
	if (didShutdown_) { s.health = SceneHealth::Failed; s.message = std::string("shut down"); return s; }
	if (!didSetup_ || !active_) { s.health = SceneHealth::Loading; return s; }

	if (engine_.colorMode()) { // COLOUR mode: truthful colour state only; no novelty activity, event counts or variant leak in
		const natlas::ColorCore& cc = engine_.color();
		const bool off = !engine_.analysisAvailable() || cc.state() == natlas::ColorState::Unavailable;
		SceneSemanticData d;
		if (off) {
			s.health = SceneHealth::Degraded; s.message = std::string("No colour analysis input; video only");
			s.statusLines.push_back("ANALYSIS UNAVAILABLE");
			d.state.primaryStateId = "scene.atlas.state.color_unavailable";
		} else {
			s.health = SceneHealth::Ready;
			if (cc.state() == natlas::ColorState::Warming) { d.state.primaryStateId = "scene.atlas.state.color_warming"; s.message = std::string("Sampling colour"); }
			else d.state.primaryStateId = "scene.atlas.state.color_sampling";
		}
		d.timing.activeSeconds = activeSeconds_; d.timing.generation = generation_;
		d.metrics.push_back(metric("scene.atlas.metric.color_specimens", HudMetricValueType::Count, HudDataClass::Literal, off ? 0.f : float(cc.trayCount())));
		d.metrics.push_back(identifier("scene.atlas.metric.schematic", surveyMap()));
		s.semantic = d; // motionEnergy / activity / activeItemCount intentionally unset: colour specimens are not change events
		return s;
	}
	const natlas::Core& c = engine_.core();
	const char* stateId = "scene.atlas.state.surveying";
	const bool unavailable = !engine_.analysisAvailable() || c.state() == natlas::State::Unavailable;
	if (unavailable) {
		s.health = SceneHealth::Degraded; s.message = std::string("No analysis input; video only");
		s.statusLines.push_back("ANALYSIS UNAVAILABLE");
		stateId = "scene.atlas.state.unavailable";
	} else {
		s.health = SceneHealth::Ready;
		switch (c.state()) {
			case natlas::State::Warming: stateId = "scene.atlas.state.warming"; s.message = std::string("Establishing baseline"); break;
			case natlas::State::Settling: stateId = "scene.atlas.state.settling"; s.message = std::string("Broad visual change; settling"); break;
			case natlas::State::Inspecting: stateId = "scene.atlas.state.inspecting"; break;
			default: break; // Surveying / Releasing
		}
	}
	// Protected activity semantics: only report a measured activity while analysis is genuinely running.
	const bool haveActivity = !unavailable && c.haveActivity();
	if (haveActivity) s.motionEnergy = c.overallActivity();
	if (!unavailable) s.activeItemCount = c.retainedEvents();

	SceneSemanticData d;
	d.state.primaryStateId = stateId;
	d.timing.activeSeconds = activeSeconds_;
	if (c.state() == natlas::State::Inspecting) d.timing.stateProgress = c.inspectProgress();
	d.timing.generation = generation_;
	if (haveActivity) d.activity.overall = c.overallActivity();
	d.metrics.push_back(identifier("scene.atlas.metric.variant", c.tuning().label));
	if (haveActivity) d.metrics.push_back(metric("scene.atlas.metric.region_strength", HudMetricValueType::Ratio, HudDataClass::Normalized, c.state() == natlas::State::Inspecting ? c.selectedStrength() : 0.f));
	d.metrics.push_back(metric("scene.atlas.metric.events", HudMetricValueType::Count, HudDataClass::Literal, float(c.retainedEvents())));
	d.metrics.push_back(identifier("scene.atlas.metric.schematic", surveyMap()));
	s.semantic = d;
	return s;
}

SceneCapabilities NoveltyAtlasScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) { SceneCommandDescriptor d; d.command = c; d.label = label; d.shortLabel = shortLabel; caps.commands.push_back(d); };
	cmd(SceneCommand::NextMedia, "Next", "NEXT");
	cmd(SceneCommand::PreviousMedia, "Previous", "PREV");
	cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE"); // steps the composition (HUD mode control)
	cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	cmd(SceneCommand::Regenerate, "Reseed", "RESEED"); // surfaces as RECONFIGURE (control.scene.reseed.label): next sensitivity variant + re-baseline
	return caps;
}

bool NoveltyAtlasScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::NextMode: engine_.nextComposition(); generation_++; return true; // detector keeps running; layout changes
		case SceneCommand::PreviousMode: engine_.previousComposition(); generation_++; return true;
		case SceneCommand::Regenerate: // acts WITHIN the active mode (never switches it)
			if (engine_.colorMode()) engine_.reseedColor(); else engine_.nextVariant(); // colour: reseed selection; others: sensitivity variant + re-baseline
			generation_++; return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

void NoveltyAtlasScene::reset() {
	if (!didSetup_ || didShutdown_) return;
	engine_.setVariant(0); engine_.setComposition(0);
	activeSeconds_ = 0.f;
	generation_++;
}

void NoveltyAtlasScene::shutdown() {
	active_ = false;
	if (didSetup_ && !didShutdown_) { engine_.release(); fxBridge_.release(); }
	didShutdown_ = true;
}

// HUD-007 mode catalog: NoveltyAtlasScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> NoveltyAtlasScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < natlas::kCompositionCount; ++i) modes.push_back({natlas::compositionInfo(i).id, natlas::compositionInfo(i).label, true});
	return modes;
}

bool NoveltyAtlasScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == engine_.composition()) return true;
		engine_.setComposition(i);
		generation_++;
		return true;
	}
	return false;
}

bool NoveltyAtlasScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
