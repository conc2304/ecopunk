#include "PhosphorContoursScene.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace {
struct GlSnapshot {
	GLint viewport[4] = {0, 0, 0, 0}, fbo = 0, program = 0;
	GLboolean blend = 0, scissor = 0, depth = 0;
	bool operator==(const GlSnapshot& o) const {
		return viewport[0] == o.viewport[0] && viewport[1] == o.viewport[1] && viewport[2] == o.viewport[2] && viewport[3] == o.viewport[3]
			&& fbo == o.fbo && program == o.program && blend == o.blend && scissor == o.scissor && depth == o.depth;
	}
};
GlSnapshot snapGl() {
	GlSnapshot s;
	glGetIntegerv(GL_VIEWPORT, s.viewport);
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &s.fbo);
	glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
	s.blend = glIsEnabled(GL_BLEND); s.scissor = glIsEnabled(GL_SCISSOR_TEST); s.depth = glIsEnabled(GL_DEPTH_TEST);
	return s;
}
SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m;
	m.metricId = id;
	m.valueType = HudMetricValueType::Identifier;
	m.dataClass = HudDataClass::Literal;
	m.valueId = value;
	return m;
}
int wrapStep(int v, int delta) { return ((v + delta) % phc::kSelectorSteps + phc::kSelectorSteps) % phc::kSelectorSteps; }
int envIndex(const char* name, int fallback, int count) {
	const char* v = std::getenv(name);
	return v ? ((std::atoi(v) % count) + count) % count : fallback;
}
} // namespace

PhosphorContoursScene::PhosphorContoursScene(VideoPlaybackService& video)
	: video_(video) {
}

void PhosphorContoursScene::setup(const SceneServices& services) {
	(void)services; // consumes the canonical VideoPlaybackService directly, like the other scenes
	// Configuration (all optional; every unset value is the release default). See shared/src/phosphor-contours/README.md.
	// Quality: desktop (default) | pisafe. Anything else keeps the default and is reported.
	if (const char* q = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY")) {
		const std::string v = q;
		if (v == "pisafe") quality_ = phc::Quality::PiSafe;
		else {
			quality_ = phc::Quality::Desktop;
			if (v != "desktop") ofLogError("PhosphorContours") << "EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY='" << v << "' is not desktop|pisafe: using desktop";
		}
	}
	presetIdx_ = envIndex("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_PRESET", presetIdx_, phc::kPresetCount); // MODE (0..3)
	density_ = envIndex("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_DENSITY", density_, phc::kSelectorSteps);
	decay_ = envIndex("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_DECAY", decay_, phc::kSelectorSteps);
	refreshLook();
	if (const char* s = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SEED")) seed_ = static_cast<uint32_t>(std::max(0, std::atoi(s)));
	// Rollback switch (default = skip): EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_ACCUM=always runs the accumulate pass even when persistence is off (the pre-optimisation parent).
	if (const char* a = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_ACCUM")) skipIdleAccum_ = std::string(a) != "always";
	// Rollback switch (default = direct): EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_FINAL=copy renders the final composite into the pipeline's own target and copies it (parent path).
	if (const char* f = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_FINAL")) finalDirect_ = std::string(f) != "copy";
	// Raster path: legacy (default) | row-cache (same pixels, less work; falls back to legacy by itself if it cannot be set up). Anything else keeps legacy and is reported.
	if (const char* r = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_RASTER")) {
		const std::string v = r;
		if (v == "row-cache") raster_ = phc::RasterPath::RowCache;
		else {
			raster_ = phc::RasterPath::Legacy;
			if (v != "legacy") ofLogError("PhosphorContours") << "EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_RASTER='" << v << "' is not legacy|row-cache: using legacy";
		}
	}
	// PiSafe contour resolution: current (default, 640x360) | balanced (480x270) | aggressive (320x180). Desktop ignores it. Anything else keeps current and is reported.
	if (const char* c = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_CONTOUR")) {
		const std::string v = c;
		if (v == "balanced") contour_ = phc::ContourLevel::Balanced;
		else if (v == "aggressive") contour_ = phc::ContourLevel::Aggressive;
		else {
			contour_ = phc::ContourLevel::Current;
			if (v != "current") ofLogError("PhosphorContours") << "EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_CONTOUR='" << v << "' is not current|balanced|aggressive: using current";
		}
	}
	pipe_.setContourLevel(contour_);
	pipe_.setRasterPath(raster_);
	pipe_.loadShaders(); // failure is reported via hudStatus(); the scene then passes video through untreated
	pipe_.allocate(width_, height_, quality_);
	// The configuration actually in force (after any rejection or fallback), stated once per setup.
	didSetup_ = true;
	didShutdown_ = false;
}

bool PhosphorContoursScene::qualityTiersAvailable(std::string& whyNot) const {
	if (!didSetup_ || didShutdown_ || !active_ || !pipe_.allocated()) whyNot = "scene resources are not live";
	else if (!pipe_.usable()) whyNot = "contour shaders are unusable";
	else if (quality_ != phc::Quality::PiSafe) whyNot = "contour tiers exist only in PiSafe quality (EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=pisafe)";
	else return true;
	return false;
}

std::string PhosphorContoursScene::effectiveQualityProfile() const {
	const phc::ContourLevel level = pipe_.effectiveContourLevel();
	if (level == phc::ContourLevel::Current) return kProfileOriginal;
	return level == phc::ContourLevel::Balanced ? kProfileBalanced : kProfilePerformance;
}

bool PhosphorContoursScene::applyQualityProfile(const std::string& profileId) {
	std::string why;
	if (!qualityTiersAvailable(why)) return false;
	phc::ContourLevel level;
	if (profileId == kProfileOriginal) level = phc::ContourLevel::Current;
	else if (profileId == kProfileBalanced) level = phc::ContourLevel::Balanced;
	else if (profileId == kProfilePerformance) level = phc::ContourLevel::Aggressive; // the pipeline's name for 320x180
	else return false;
	if (!pipe_.retargetContour(level)) return false;
	contour_ = level; // deactivate()/activate() re-allocates at this level
	return effectiveQualityProfile() == profileId;
}

void PhosphorContoursScene::clearHistory() {
	if (pipe_.allocated()) pipe_.clearHistory();
	historyClears_++;
}

void PhosphorContoursScene::resizeTargets(int w, int h) {
	if (!didSetup_ || didShutdown_ || w < 16 || h < 16) return;
	width_ = w; height_ = h;
	pipe_.allocate(width_, height_, quality_); // reallocates + clears history
	historyClears_++;
}

void PhosphorContoursScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	if (!pipe_.allocated()) pipe_.allocate(width_, height_, quality_); // deactivate() released the targets
	active_ = true;
	time_ = 0.f;
	lastMediaId_ = video_.status().mediaId;
	lastActivationCount_ = video_.activationCount();
	clearHistory(); // nothing from a previous visit may persist
}

void PhosphorContoursScene::deactivate() {
	active_ = false;
	// Free the GPU targets while this scene is not on screen (it can be revisited: activate() re-allocates).
	if (didSetup_ && !didShutdown_) pipe_.release();
}

void PhosphorContoursScene::update(float dt) {
	if (!active_) return;
	dt_ = dt;
	time_ += dt;
	// Media identity is owned by the canonical service; we only observe it so persistence never smears one
	// clip into the next.
	const VideoPlaybackStatus st = video_.status();
	const uint64_t act = video_.activationCount();
	if (st.mediaId != lastMediaId_ || act != lastActivationCount_) {
		lastMediaId_ = st.mediaId;
		lastActivationCount_ = act;
		clearHistory();
	}
}

void PhosphorContoursScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_ || !pipe_.allocated()) return;
	GlSnapshot before;
	if (glProbe_) before = snapGl();
	const ofTexture* tex = video_.currentTexture();

	// Source into the pipeline's own target, cover-fit (the same framing every other scene uses).
	ofFbo& src = pipe_.sourceFbo();
	src.begin();
	ofDisableAlphaBlending();
	ofSetColor(0);
	ofDrawRectangle(0, 0, pipe_.width(), pipe_.height());
	haveFrame_ = tex != nullptr && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	if (haveFrame_) {
		const float vw = tex->getWidth(), vh = tex->getHeight();
		const float s = std::max(pipe_.width() / vw, pipe_.height() / vh);
		const float dw = vw * s, dh = vh * s;
		ofSetColor(255);
		tex->draw((pipe_.width() - dw) * 0.5f, (pipe_.height() - dh) * 0.5f, dw, dh);
	}
	src.end();

	phc::Pipeline::Options opt;
	opt.seed = seed_;
	opt.skipIdleAccum = skipIdleAccum_;
	opt.finalToCurrentTarget = finalDirect_;
	pipe_.process(look_, time_, dt_, opt);

	// Present into the runtime-owned scene target (already bound + cleared). Blank input -> the pipeline's
	// own dark background + grain: a stable safe fallback, never a stale frame.
	ofSetColor(255);
	if (!(pipe_.usable() && pipe_.finalWasDirect())) (pipe_.usable() ? pipe_.output() : src).draw(0, 0, width_, height_); // direct: the final pass already drew into this target
	if (glProbe_) { glProbeSamples_++; if (!(snapGl() == before)) glMismatches_++; }
}

SceneHudStatus PhosphorContoursScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();
	if (didShutdown_) {
		status.health = SceneHealth::Failed;
		status.message = std::string("shut down");
	} else if (!didSetup_ || !active_) {
		status.health = SceneHealth::Loading;
	} else if (!pipe_.usable()) {
		status.health = SceneHealth::Degraded;
		status.message = std::string("Contour shaders failed; untreated video");
	} else if (!haveFrame_) {
		status.health = SceneHealth::Degraded;
		status.message = std::string("No video frame; safe dark fallback");
	} else {
		status.health = SceneHealth::Ready;
	}
	{
		VideoPlaybackStatus videoStatus = video_.status();
		if (videoStatus.fallbackDisplayTitle) status.mediaName = videoStatus.fallbackDisplayTitle;
		else if (videoStatus.titleId) status.mediaName = videoStatus.titleId;
	}
	// The look is this scene's mode (existing SceneHudStatus.mode).
	SceneModeStatus mode;
	mode.modeId = phc::modeId(presetIdx_);
	mode.displayName = phc::modeLabel(presetIdx_);
	mode.index = presetIdx_;
	mode.count = phc::kPresetCount;
	status.modeName = mode.displayName;
	status.mode = mode;
	// Two selector rows (DENSITY / DECAY), published only while running (missing data -> HUD rows hide).
	if (didSetup_ && active_ && !didShutdown_) {
		SceneSemanticData data;
		data.state.primaryStateId = "scene.contours.state.online";
		data.timing.activeSeconds = time_;
		data.metrics.push_back(identifierMetric("scene.contours.metric.c0_label", "DENSITY"));
		data.metrics.push_back(identifierMetric("scene.contours.metric.c0_value", phc::densityLabel(density_)));
		data.metrics.push_back(identifierMetric("scene.contours.metric.c0_pos", std::to_string(density_ + 1) + "/" + std::to_string(phc::kSelectorSteps)));
		data.metrics.push_back(identifierMetric("scene.contours.metric.c1_label", "DECAY"));
		data.metrics.push_back(identifierMetric("scene.contours.metric.c1_value", phc::decayLabel(decay_)));
		data.metrics.push_back(identifierMetric("scene.contours.metric.c1_pos", std::to_string(decay_ + 1) + "/" + std::to_string(phc::kSelectorSteps)));
		// Scene-primary telemetry: the clip's measured tonal range (the pipeline's slow auto-range from luminance
		// percentiles, so it moves with the footage; the preset's manual range when auto-range is off) and how
		// many contour levels / relief lines the active look is drawing.
		const float lo = look_.autoRange ? pipe_.rangeLo() : look_.tonalLo;
		const float hi = look_.autoRange ? pipe_.rangeHi() : look_.tonalHi;
		const float span = std::min(1.f, std::max(0.f, hi - lo));
		SceneMetric tm; tm.metricId = "scene.contours.metric.tone_span"; tm.valueType = HudMetricValueType::Scalar; tm.dataClass = HudDataClass::Literal; tm.value = span; tm.normalizedValue = span;
		data.metrics.push_back(tm);
		const bool relief = look_.algorithm == phc::Algorithm::RasterRelief;
		data.metrics.push_back(identifierMetric("scene.contours.metric.structure",
			std::to_string(int(std::lround(relief ? look_.reliefLines : look_.levels))) + (relief ? " LINES" : " LEVELS")));
		data.metrics.push_back(identifierMetric("scene.contours.metric.tone_kind", "TONE"));
		status.semantic = data;
	}
	status.paused = false;
	return status;
}

SceneCapabilities PhosphorContoursScene::capabilities() const {
	SceneCapabilities caps;
	SceneCommandDescriptor next;
	next.command = SceneCommand::NextMedia; next.label = "Next"; next.shortLabel = "NEXT";
	caps.commands.push_back(next);
	SceneCommandDescriptor prev;
	prev.command = SceneCommand::PreviousMedia; prev.label = "Previous"; prev.shortLabel = "PREV";
	caps.commands.push_back(prev);
	SceneCommandDescriptor mode;
	mode.command = SceneCommand::NextMode; mode.label = "Next mode"; mode.shortLabel = "NEXT MODE";
	caps.commands.push_back(mode);
	mode.command = SceneCommand::PreviousMode; mode.label = "Previous mode"; mode.shortLabel = "PREV MODE";
	caps.commands.push_back(mode);
	SceneCommandDescriptor regen;
	regen.command = SceneCommand::Regenerate; regen.label = "Reseed"; regen.shortLabel = "RESEED";
	caps.commands.push_back(regen);
	for (auto [id, label] : {std::pair<const char*, const char*>{"density", "DENSITY"}, {"decay", "DECAY"}}) {
		SceneOptionAxis a;
		a.id = id; a.label = label; a.count = phc::kSelectorSteps;
		caps.optionAxes.push_back(a);
	}
	return caps; // Reset honored but not advertised
}

bool PhosphorContoursScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::NextMode:
		case SceneCommand::PreviousMode:
			presetIdx_ = (presetIdx_ + (command == SceneCommand::NextMode ? 1 : phc::kPresetCount - 1)) % phc::kPresetCount;
			refreshLook();
			clearHistory();
			return true;
		case SceneCommand::Regenerate:
			seed_++;
			clearHistory();
			return true;
		case SceneCommand::Reset:
			reset();
			return true;
		default:
			return false;
	}
}

bool PhosphorContoursScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || (delta != 1 && delta != -1)) return false;
	if (axisIndex == 0) density_ = wrapStep(density_, delta);
	else if (axisIndex == 1) decay_ = wrapStep(decay_, delta);
	else return false;
	refreshLook(); // history is kept: the change should read as a live retune, not a cut
	return true;
}

void PhosphorContoursScene::reset() {
	presetIdx_ = 0;
	density_ = 1; decay_ = 1;
	refreshLook();
	seed_ = 1;
	time_ = 0.f;
	clearHistory();
}

void PhosphorContoursScene::shutdown() {
	active_ = false;
	if (didSetup_ && !didShutdown_) pipe_.release(); // permanent release
	didShutdown_ = true;
}

// HUD-007 mode catalog: PhosphorContoursScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> PhosphorContoursScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < phc::kPresetCount; ++i) modes.push_back({phc::modeId(i), phc::modeLabel(i), true});
	return modes;
}

bool PhosphorContoursScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == presetIdx_) return true;
		presetIdx_ = i;
		refreshLook();
		clearHistory();
		return true;
	}
	return false;
}

bool PhosphorContoursScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
