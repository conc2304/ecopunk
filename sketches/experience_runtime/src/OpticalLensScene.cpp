#include "OpticalLensScene.h"

#include "ofMain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
int detentOf(float n) { return std::clamp(int(std::lround(n * float(OpticalLensScene::kDetents - 1))), 0, OpticalLensScene::kDetents - 1); }

SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Identifier; m.dataClass = HudDataClass::Literal; m.valueId = value; return m;
}
SceneMetric scalarMetric(const std::string& id, float v) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Scalar; m.dataClass = HudDataClass::Literal; m.value = v; m.normalizedValue = std::clamp(v, 0.f, 1.f); return m;
}
std::string dialText(int comp, int d, float dialValue) {
	const float phys = LensDirector::dialPhysical(comp, d, dialValue);
	const char* u = LensDirector::dialUnit(comp, d);
	char b[48];
	if (phys == std::floor(phys)) std::snprintf(b, sizeof(b), "%.0f", phys); else std::snprintf(b, sizeof(b), "%.2f", phys);
	std::string s = b;
	if (*u) { s += " "; s += u; }
	return s;
}
const char* modeKey(int c) {
	static const char* k[LensDirector::kCompositions] = { "portrait_capsule", "specimen_lens", "drift_field", "rising_bubbles", "metaballs", "pill_rows", "bounce" };
	return k[LensDirector::wrap(c)];
}
const char* modeTitle(int c) {
	static const char* k[LensDirector::kCompositions] = { "PORTRAIT CAPSULE", "SPECIMEN LENS", "DRIFT FIELD", "RISING BUBBLES", "METABALLS", "PILL ROWS", "BOUNCE" };
	return k[LensDirector::wrap(c)];
}
} // namespace

OpticalLensScene::OpticalLensScene(VideoPlaybackService& video) : video_(video) {}

void OpticalLensScene::setup(const SceneServices& services) {
	(void)services;
	shaderOk_ = renderer_.setup();
	renderer_.setCullOffscreen(true);
	// Lens-region rendering is the DEFAULT (no flag needed). EXPERIENCE_RUNTIME_OPTICAL_FULLFRAME=1 is a retained legacy comparison/diagnostic override that restores the
	// original single full-frame lens pass on the same binary (only the exact value "1"; unset/0/anything else = default region path). Not for production use.
	{
		const char* ff = std::getenv("EXPERIENCE_RUNTIME_OPTICAL_FULLFRAME");
		renderer_.setForceFullFrame(ff && std::string(ff) == "1");
	}
	director_.setAspect(float(kNativeWidth) / float(kNativeHeight));
	applyDensity(); // before init, so a retained reduced level does not show the full density first
	{ // Verification only: EXPERIENCE_RUNTIME_OPTICAL_START_MODE=<0..6> starts on a given composition.
		const char* sm = std::getenv("EXPERIENCE_RUNTIME_OPTICAL_START_MODE");
		// Modes this platform may not run; EXPERIENCE_RUNTIME_OPTICAL_DISABLED_MODES="4,5" replaces the built-in list.
		uint32_t mask = kPlatformDisabledModes;
		if (const char* list = std::getenv("EXPERIENCE_RUNTIME_OPTICAL_DISABLED_MODES")) {
			mask = 0;
			for (const std::string& item : ofSplitString(list, ",", true, true)) mask |= 1u << LensDirector::wrap(ofToInt(item));
		}
		setDisabledModes(mask);
		int start = 0;
		while (!modeAllowed(start)) ++start;
		director_.init(seed_, sm ? LensDirector::wrap(std::atoi(sm)) : start); // the start-mode override may name a disabled mode (measurement)
	}
	director_.setAutoCycle(false); // mode cycling is the runtime's (NextMode), never the scene's
	didSetup_ = true; didShutdown_ = false;
}

void OpticalLensScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	active_ = true; time_ = 0.f; ++generation_;
	director_.setComposition(director_.composition(), true); // fresh deterministic layout on every (re)activation; dials persist
	director_.update(0.f);
}
void OpticalLensScene::deactivate() { active_ = false; }

void OpticalLensScene::update(float dt) {
	if (!active_) return;
	dt = std::clamp(dt, 0.f, 0.1f);
	time_ += dt;
	applyDensity();
	director_.update(dt);
	const float kTwoPi = 6.2831853f, rates[4] = {0.35f, 0.27f, 0.05f, 0.11f};
	for (int i = 0; i < 4; i++) phases_[i] = std::fmod(phases_[i] + rates[i] * dt, kTwoPi);
}

void OpticalLensScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_) return;
	const ofTexture* tex = video_.currentTexture();
	haveFrame_ = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	ofDisableAlphaBlending();
	if (!haveFrame_ || !shaderOk_) { ofSetColor(0); ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight); ofSetColor(255); return; }
	ofSetColor(255);
	params_.merge = director_.merge(); params_.mergeBlend = director_.mergeBlend(); params_.mergeDepth = director_.mergeDepth();
	renderer_.draw(*tex, director_.lenses(), director_.count(), params_, float(kNativeWidth), float(kNativeHeight), phases_);
}

// The live lenses as outlines at their real position, size and presence (capsules rotated). Same wire format and
// widget as Symbiotic Optics; built from the descriptors the renderer draws.
const std::string& OpticalLensScene::lensMap(int lenses, float coverage) const {
	if (lensMapAt_ >= 0.f && time_ >= lensMapAt_ && time_ - lensMapAt_ < 1.f / 15.f) return lensMap_.str();
	lensMapAt_ = time_;
	char l1[32], l2[32];
	std::snprintf(l1, sizeof(l1), "%d LENS%s", lenses, lenses == 1 ? "" : "ES");
	std::snprintf(l2, sizeof(l2), "COVERAGE %d%%", int(std::lround(std::clamp(coverage, 0.f, 1.f) * 100.f)));
	lensMap_.begin(l1, l2);
	const float aspect = float(kNativeWidth) / float(kNativeHeight);
	const auto& la = director_.lenses();
	for (int i = 0; i < director_.count(); ++i) {
		const auto& L = la[size_t(i)];
		if (L.presence <= 0.02f) continue;
		const float cx = L.cx * aspect, cy = L.cy, r = std::max(L.radius, 0.01f), hl = std::max(L.halfLength, 0.f);
		const float ca = std::cos(L.rotation), sa = std::sin(L.rotation);
		symbio::Vec2 pts[14];
		int n = 0;
		if (hl < 0.01f) { // circle
			for (int k = 0; k < 10; ++k) {
				const float a = 6.2831853f * float(k) / 10.f;
				pts[n++] = {cx + r * std::cos(a), cy + r * std::sin(a)};
			}
		} else { // stadium: two half-circles joined along the rotated axis
			for (int k = 0; k <= 5; ++k) {
				const float a = -1.5707963f + 3.1415927f * float(k) / 5.f;
				const float px = hl + r * std::cos(a), py = r * std::sin(a);
				pts[n++] = {cx + px * ca - py * sa, cy + px * sa + py * ca};
			}
			for (int k = 0; k <= 5; ++k) {
				const float a = 1.5707963f + 3.1415927f * float(k) / 5.f;
				const float px = -hl + r * std::cos(a), py = r * std::sin(a);
				pts[n++] = {cx + px * ca - py * sa, cy + px * sa + py * ca};
			}
		}
		lensMap_.add('F', symbio::Schematic::Muted, L.presence * 0.35f, pts, n);
		lensMap_.add('O', symbio::Schematic::Primary, 0.35f + 0.65f * L.presence, pts, n);
	}
	return lensMap_.str();
}

SceneHudStatus OpticalLensScene::hudStatus() const {
	SceneHudStatus status; status.schemaVersion = 1; status.sceneId = kSceneId; status.displayName = displayName();
	if (didShutdown_) { status.health = SceneHealth::Failed; status.message = std::string("shut down"); }
	else if (!didSetup_ || !active_) status.health = SceneHealth::Loading;
	else if (!shaderOk_) { status.health = SceneHealth::Degraded; status.message = std::string("Lens shader unavailable"); }
	else if (!haveFrame_) { status.health = SceneHealth::Degraded; status.message = std::string("No video frame"); }
	else status.health = SceneHealth::Ready;
	{ VideoPlaybackStatus vs = video_.status(); if (vs.fallbackDisplayTitle) status.mediaName = vs.fallbackDisplayTitle; else if (vs.titleId) status.mediaName = vs.titleId; }
	const int comp = director_.composition();
	if (didSetup_ && !didShutdown_) {
		SceneModeStatus mode; mode.modeId = modeKey(comp); mode.displayName = modeTitle(comp); mode.index = comp; mode.count = LensDirector::kCompositions;
		status.mode = mode; status.modeName = mode.displayName;
	}
	if (didSetup_ && active_ && !didShutdown_) {
		SceneSemanticData data; data.state.primaryStateId = "scene.optical.state.online"; data.timing.activeSeconds = time_; data.timing.generation = generation_;
		for (int d = 0; d < 2; ++d) {
			const std::string k = "scene.optical.metric.c" + std::to_string(d) + "_";
			const float v = director_.dial(comp, d);
			data.metrics.push_back(identifierMetric(k + "label", LensDirector::dialLabel(comp, d)));
			data.metrics.push_back(identifierMetric(k + "value", dialText(comp, d, v)));
			data.metrics.push_back(identifierMetric(k + "pos", std::to_string(detentOf(v) + 1) + "/" + std::to_string(kDetents)));
		}
		const int lenses = director_.activeCount();
		data.metrics.push_back(identifierMetric("scene.optical.metric.mode", modeKey(comp)));
		data.metrics.push_back(scalarMetric("scene.optical.metric.lenses", float(lenses)));
		// Share of the frame the visible lenses cover (capsule area = pi r^2 + 4 r hl, radii in canvas-height
		// units; overlaps counted twice, so clamped). Moves as lenses fade in/out, drift and resize.
		float area = 0.f;
		const auto& la = director_.lenses();
		for (int i = 0; i < director_.count(); ++i) {
			const auto& L = la[size_t(i)];
			area += std::max(0.f, L.presence) * (3.14159265f * L.radius * L.radius + 4.f * L.radius * L.halfLength);
		}
		const float coverage = area / (float(kNativeWidth) / float(kNativeHeight));
		data.metrics.push_back(scalarMetric("scene.optical.metric.coverage", coverage));
		data.metrics.push_back(identifierMetric("scene.optical.metric.schematic", lensMap(lenses, coverage)));
		status.activeItemCount = lenses;
		status.semantic = data;
	}
	status.paused = false;
	return status;
}

SceneCapabilities OpticalLensScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) { SceneCommandDescriptor d; d.command = c; d.label = label; d.shortLabel = shortLabel; caps.commands.push_back(d); };
	cmd(SceneCommand::NextMedia, "Next", "NEXT"); cmd(SceneCommand::PreviousMedia, "Previous", "PREV");
	cmd(SceneCommand::Regenerate, "Reseed", "RESEED"); cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE"); cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	for (int d = 0; d < 2; ++d) { SceneOptionAxis a; a.id = "dial" + std::to_string(d); a.label = LensDirector::dialLabel(director_.composition(), d); a.count = kDetents; caps.optionAxes.push_back(a); }
	return caps; // exactly the active mode's two dials; Reset honoured, not advertised
}

bool OpticalLensScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::Regenerate: ++generation_; seed_ = seed_ * 1664525u + 1013904223u + uint32_t(generation_); director_.reseed(seed_); return true;
		case SceneCommand::NextMode: stepMode(1); return true;
		case SceneCommand::PreviousMode: stepMode(-1); return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

bool OpticalLensScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || axisIndex < 0 || axisIndex > 1) return false;
	const int comp = director_.composition();
	const int i = std::clamp(detentOf(director_.dial(comp, axisIndex)) + (delta > 0 ? 1 : -1), 0, kDetents - 1);
	director_.setDial(comp, axisIndex, float(i) / float(kDetents - 1));
	return true;
}

void OpticalLensScene::setDisabledModes(uint32_t mask) {
	const uint32_t all = (1u << LensDirector::kCompositions) - 1u;
	if ((mask & all) == all) { ofLogWarning("OpticalLens") << "every mode disabled: ignoring the list"; mask = 0; }
	disabledModes_ = mask & all;
	if (disabledModes_) ofLogNotice("OpticalLens") << "disabled mode mask " << disabledModes_;
}

void OpticalLensScene::stepMode(int direction) {
	int mode = director_.targetComposition();
	for (int i = 0; i < LensDirector::kCompositions; ++i) {
		mode = LensDirector::wrap(mode + direction);
		if (modeAllowed(mode)) break;
	}
	director_.setComposition(mode, false);
}

void OpticalLensScene::applyDensity() {
	LensDirector::Density d; // original
	if (requestedProfile_ == kProfileBalanced) { d.bubbleFraction = 0.75f; d.pillsPerRow = 3; d.metaSizeScale = 0.85f; }
	else if (requestedProfile_ == kProfileAggressive) { d.bubbleFraction = 0.5f; d.pillsPerRow = 2; d.metaSizeScale = 0.7f; }
	director_.setDensity(d); // each supporting mode reads its own field
}

bool OpticalLensScene::qualityTiersAvailable(std::string& whyNot) const {
	if (!didSetup_ || didShutdown_ || !active_) whyNot = "scene is not live";
	else if (!shaderOk_) whyNot = "lens shader unavailable";
	else return true;
	return false;
}

std::string OpticalLensScene::qualityCapabilityKey() const { return modeKey(director_.composition()); }

std::string OpticalLensScene::effectiveQualityProfile() const {
	return modeHasQualityPaths(director_.composition()) ? requestedProfile_ : std::string(kProfileOriginal);
}

bool OpticalLensScene::applyQualityProfile(const std::string& profileId) {
	std::string why;
	if (!qualityTiersAvailable(why)) return false;
	if (profileId != kProfileOriginal && profileId != kProfileBalanced && profileId != kProfileAggressive) return false;
	if (profileId != kProfileOriginal && !modeHasQualityPaths(director_.composition())) return false;
	requestedProfile_ = profileId;
	applyDensity();
	return true;
}

void OpticalLensScene::reset() {
	seed_ = kDefaultSeed;
	director_.setSeed(seed_);
	director_.resetDials();
	director_.setComposition(director_.composition(), true);
	time_ = 0.f;
}

void OpticalLensScene::shutdown() { active_ = false; didShutdown_ = true; renderer_.exit(); }

// HUD-007 mode catalog: OpticalLensScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> OpticalLensScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < LensDirector::kCompositions; ++i) modes.push_back({modeKey(i), modeTitle(i), modeAllowed(i)});
	return modes;
}

bool OpticalLensScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == director_.composition()) return true;
		director_.setComposition(i, false);
		return true;
	}
	return false;
}

bool OpticalLensScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
