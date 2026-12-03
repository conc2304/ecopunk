#include "ShredReconstructionScene.h"
#include "RenderScaleTargets.h"
#include "VideoEffectDefinition.h"
#include "SharedEffectKnowledge.h"

#include "ofMain.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using shred::Engine;
using shred::Fragment;
using shred::ModeId;

namespace {
SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m;
	m.metricId = id;
	m.valueType = HudMetricValueType::Identifier;
	m.dataClass = HudDataClass::Literal;
	m.valueId = value;
	return m;
}
const char* env(const char* k) { return std::getenv(k); }
} // namespace

namespace {
constexpr int kDetents = 11;
int detentOf(float n) { return std::clamp(int(std::lround(n * float(kDetents - 1))), 0, kDetents - 1); }
std::string dialText(const shred::ModeSpec& sp, int d, float phys) {
	char b[48];
	const char* u = sp.dial[d].unit;
	if (phys >= 10.f) std::snprintf(b, sizeof(b), "%.0f %s", phys, u); else std::snprintf(b, sizeof(b), "%.2f %s", phys, u);
	return b;
}
} // namespace

ShredReconstructionScene::ShredReconstructionScene(VideoPlaybackService& video) : video_(video) {}

// Curated candidate list (canonical ids). Eligibility is POSITIVE: single-pass, safeForAutomaticSelection, and
// not piSafe==false; on the Pi profile piSafe must be explicitly true (unclassified != eligible).
void ShredReconstructionScene::buildCandidates() {
	static const char* kCurated[] = {"invert", "solarize", "recolor", "heatmap_recolor", "hue_rotate", "threshold", "dither", "channelshift",
		"bioluminescence", "chromatic_aberration", "edge_glow", "ink_outlines", "pixel_drift", "scanlines", "ascii_solarpunk", "pixel_sorting", "water_refraction"};
	candidates_.clear(); excluded_.clear();
	for (const char* id : kCurated) {
		const auto* d = effects_.getDefinition(id);
		if (!d) { excluded_.push_back(std::string(id) + ": not in the canonical registry"); continue; }
		const auto fx = effects_.knowledgeBase().loadEffectLevelKnowledge(id);
		int piState = !fx || !fx->piSafe.has_value() ? -1 : (*fx->piSafe ? 1 : 0);
		if (!shred::effectEligible(d->kind == videoeffects::VideoEffectKind::SinglePassShader, d->capabilities.safeForAutomaticSelection, piState, pi_)) {
			excluded_.push_back(std::string(id) + ": not positively classified eligible");
			continue;
		}
		candidates_.push_back(id);
	}
}

void ShredReconstructionScene::ensureEffect(const std::string& id) {
	if (id.empty() || instances_.count(id)) return;
	auto inst = effects_.createInstance(id);
	if (inst && inst->isReady()) instances_[id] = std::move(inst);
	else {
		instances_[id] = nullptr; // remembered failure
		ofLogError("ShredReconstruction") << "effect '" << id << "' unavailable";
	}
}

void ShredReconstructionScene::setup(const SceneServices& services) {
	(void)services;
	const char* q = env("EXPERIENCE_RUNTIME_SHRED_QUALITY");
	pi_ = q && std::strcmp(q, "pi") == 0;
	renderScale_ = pi_ ? 0.5f : 1.f;
	rw_ = int(kNativeWidth * renderScale_); rh_ = int(kNativeHeight * renderScale_);
	if (!effects_.setup()) ofLogError("ShredReconstruction") << "VideoEffectService setup failed";
	buildCandidates();
	if (const char* e = env("EXPERIENCE_RUNTIME_SHRED_EFFECTS")) if (std::strcmp(e, "0") == 0) candidates_.clear();
	ensureEffect("desaturate");
	desatOk_ = instances_["desaturate"] != nullptr;
	for (const auto& id : candidates_) ensureEffect(id); // compile once at setup, not during playback
	candidates_.erase(std::remove_if(candidates_.begin(), candidates_.end(), [&](const std::string& id) { return instances_[id] == nullptr; }), candidates_.end());

	for (ofFbo* f : {&srcFbo_, &desatFbo_, &effFbo_[0], &effFbo_[1]}) {
		f->allocate(rw_, rh_, GL_RGBA);
		f->begin(); ofClear(0, 0, 0, 255); f->end();
	}

	uint64_t seed = 20261113;
	if (const char* s = env("EXPERIENCE_RUNTIME_SHRED_SEED")) seed = std::strtoull(s, nullptr, 10);
	engine_.configure(kNativeWidth, kNativeHeight, pi_, seed);
	seed_ = seed;
	// Measurement diagnostic, unset in normal operation: a comma list of candidate ids limits the effect pool, so that at
	// most that many (1 or 2) effects can be active; each change of what is drawn is then logged. Unknown ids are dropped.
	if (const char* pool = env("EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL")) {
		const auto wanted = ofSplitString(pool, ",", true, true);
		candidates_.erase(std::remove_if(candidates_.begin(), candidates_.end(), [&](const std::string& id) { return !ofContains(wanted, id); }), candidates_.end());
		logEffects_ = true;
		ofLogNotice("ShredReconstruction") << "diagnostic effect pool: " << ofJoinString(candidates_, ",");
	}
	engine_.setEffectCandidates(candidates_);
	// Mode cycling is scheduled by the runtime (installation modeAutoCycle -> SceneCommand::NextMode), not by
	// the scene. The env var remains a development-only opt-in to the engine's own legacy timer.
	engine_.setAutoCycle(false);
	if (const char* en = env("EXPERIENCE_RUNTIME_SHRED_ENERGY")) engine_.setEnergy(std::strtof(en, nullptr)); // in-code tempo dial, 0..1 (0.5 = house tempo)
	if (const char* a = env("EXPERIENCE_RUNTIME_SHRED_AUTOCYCLE")) engine_.setAutoCycle(std::strcmp(a, "0") != 0);
	if (const char* m = env("EXPERIENCE_RUNTIME_SHRED_MODE")) {
		for (int i = 0; i < shred::kModeCount; ++i) if (std::strcmp(shred::spec(ModeId(i)).key, m) == 0) { engine_.setMode(ModeId(i)); if (!env("EXPERIENCE_RUNTIME_SHRED_AUTOCYCLE")) engine_.setAutoCycle(false); }
	}
	didSetup_ = true; didShutdown_ = false;
}

void ShredReconstructionScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	active_ = true; time_ = 0;
	++generation_;
	engine_.hardReset(engine_.mode()); // fresh, deterministic layout on every (re)activation; dials persist
	engine_.setEffectCandidates(candidates_);
	lastMediaId_.clear();
	for (auto& id : settingsId_) id.clear();
	choices_ = 0;
}

void ShredReconstructionScene::deactivate() { active_ = false; }

void ShredReconstructionScene::update(float dt) {
	if (!active_) return;
	dt_ = dt; time_ += dt;
	const VideoPlaybackStatus st = video_.status();
	const std::string mid = st.mediaId ? *st.mediaId : std::string();
	if (mid != lastMediaId_) { // media change: retarget the composition to the new source
		if (!lastMediaId_.empty()) engine_.onMediaChanged();
		lastMediaId_ = mid;
	}
	engine_.update(dt);
}

void ShredReconstructionScene::renderSource(const ofTexture* tex) {
	srcFbo_.begin();
	ofDisableAlphaBlending();
	ofClear(0, 0, 0, 255);
	haveFrame_ = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	if (haveFrame_) {
		const float s = std::max(float(rw_) / tex->getWidth(), float(rh_) / tex->getHeight());
		const float dw = tex->getWidth() * s, dh = tex->getHeight() * s;
		ofSetColor(255);
		tex->draw((rw_ - dw) * 0.5f, (rh_ - dh) * 0.5f, dw, dh); // cover-fit: any aspect (portrait included)
	}
	srcFbo_.end();
}

// An effect with no usable whitelist entry keeps its catalog defaults (empty settings). Seeded, so a run with a
// fixed seed repeats its choices.
const videoeffects::VideoEffectParameters& ShredReconstructionScene::settingsForSlot(int slot, const std::string& effectId) {
	if (settingsId_[slot] != effectId) {
		settingsId_[slot] = effectId;
		settings_[slot] = {};
		if (const auto* def = effects_.getDefinition(effectId)) {
			videoeffects::SettingsRequest request;
			request.randomWithoutWhitelist = false;
			request.piTarget = pi_;
			request.seed = static_cast<uint32_t>(seed_ + 7919u * ++choices_);
			settings_[slot] = videoeffects::chooseEffectSettings(*def, effects_.knowledgeBase(), request).params;
		}
	}
	return settings_[slot];
}

void ShredReconstructionScene::drawFragments() {
	const float W = float(kNativeWidth), H = float(kNativeHeight);
	std::vector<const Fragment*> all;
	for (const auto& f : engine_.ghostFragments()) if (f.visible) all.push_back(&f);
	for (const auto& f : engine_.fragments()) if (f.visible) all.push_back(&f);
	(void)W; (void)H;
	ofEnableAlphaBlending();
	mesh_.setMode(OF_PRIMITIVE_TRIANGLES);
	auto quad = [&](const ofTexture& tex, const Fragment& f, float a) {
		const glm::vec2 t00 = tex.getCoordFromPercent(f.u0, f.v0), t10 = tex.getCoordFromPercent(f.u1, f.v0);
		const glm::vec2 t11 = tex.getCoordFromPercent(f.u1, f.v1), t01 = tex.getCoordFromPercent(f.u0, f.v1);
		const float x0 = f.dx, y0 = f.dy, x1 = f.dx + f.dw, y1 = f.dy + f.dh;
		const ofFloatColor c(1.f, 1.f, 1.f, a);
		auto v = [&](float x, float y, const glm::vec2& t) { mesh_.addVertex({x, y, 0}); mesh_.addTexCoord(t); mesh_.addColor(c); };
		v(x0, y0, t00); v(x1, y0, t10); v(x1, y1, t11);
		v(x0, y0, t00); v(x1, y1, t11); v(x0, y1, t01);
	};
	auto flush = [&](const ofTexture& tex) {
		if (mesh_.getNumVertices() == 0) return;
		tex.bind(); mesh_.draw(); tex.unbind(); mesh_.clear();
	};
	for (int z = 0; z <= 1; ++z) {
		// solid (vacant island) patches
		for (const Fragment* f : all) if (f->z == z && f->solid) { ofSetColor(0, 0, 0, int(255.f * f->alpha)); ofDrawRectangle(f->dx, f->dy, f->dw, f->dh); }
		ofSetColor(255);
		// desaturated baseline: one batch
		std::vector<const ofTexture*> srcs;
		auto srcOf = [&](const Fragment&) -> const ofTexture* { return &desatFbo_.getTexture(); };
		for (const Fragment* f : all) if (f->z == z && !f->solid) { const ofTexture* t = srcOf(*f); if (std::find(srcs.begin(), srcs.end(), t) == srcs.end()) srcs.push_back(t); }
		for (const ofTexture* t : srcs) {
			for (const Fragment* f : all) if (f->z == z && !f->solid && srcOf(*f) == t) quad(*t, *f, f->alpha);
			flush(*t);
		}
		// non-default effect fragments: revealed through the SAME geometry from the slot's effect FBO
		for (int s = 0; s < 2; ++s) {
			if (effFboId_[s].empty()) continue;
			const ofTexture& et = effFbo_[s].getTexture();
			for (const Fragment* f : all) if (f->z == z && f->effectSlot == s && f->effAlpha > 0.f) quad(et, *f, f->alpha * f->effAlpha);
			flush(et);
		}
	}
	ofDisableAlphaBlending();
	ofSetColor(255);
}

void ShredReconstructionScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_ || !srcFbo_.isAllocated()) return;
	renderSource(video_.currentTexture());

	// default look: canonical desaturate (not counted as a non-default effect)
	auto runEffect = [&](const std::string& id, ofFbo& dst, const ofTexture& src, const videoeffects::VideoEffectParameters& chosen) -> bool {
		auto it = instances_.find(id);
		if (it == instances_.end() || !it->second) return false;
		dst.begin(); ofDisableAlphaBlending(); ofClear(0, 0, 0, 255);
		videoeffects::VideoEffectContext ctx;
		ctx.sourceTexture = &src; ctx.destinationRect = ofRectangle(0, 0, rw_, rh_);
		ctx.time = time_; ctx.deltaTime = dt_; ctx.alpha = 1.f;
		videoeffects::VideoEffectParameters params = chosen;
		if (id == "desaturate") params.set("alpha", 1.0f);
		if (const auto* def = effects_.getDefinition(id)) applyPixelScale(*def, pixelScale_, params);
		it->second->update(ctx, params); it->second->render(ctx, params);
		dst.end();
		return true;
	};
	if (!desatOk_ || !runEffect("desaturate", desatFbo_, srcFbo_.getTexture(), {})) {
		desatFbo_.begin(); ofSetColor(255); srcFbo_.draw(0, 0, rw_, rh_); desatFbo_.end(); // degraded: untreated video (reported by hudStatus)
	}
	// effects: render each ACTIVE slot's canonical effect once (full frame); fragments reveal it
	for (int s = 0; s < 2; ++s) {
		const auto info = engine_.slotInfo(s);
		if (info.effectId.empty() || info.assigned == 0) { effFboId_[s].clear(); settingsId_[s].clear(); continue; }
		if (!runEffect(info.effectId, effFbo_[s], srcFbo_.getTexture(), settingsForSlot(s, info.effectId))) { effFboId_[s].clear(); continue; }
		effFboId_[s] = info.effectId;
	}
	if (logEffects_) {
		const std::string drawn = effFboId_[0] + "|" + effFboId_[1];
		if (drawn != loggedEffects_) {
			loggedEffects_ = drawn;
			ofLogNotice("ShredReconstruction") << "effects drawn " << int(!effFboId_[0].empty()) + int(!effFboId_[1].empty()) << " [" << drawn << "] at " << time_ << " s";
		}
	}
	drawFragments();
}

std::optional<videoeffects::EffectActivityStatus> ShredReconstructionScene::currentEffectActivitySnapshot() const {
	if (!didSetup_ || didShutdown_) return std::nullopt;
	videoeffects::EffectActivityStatus st;
	if (!desatOk_) { st.health = videoeffects::EffectHealth::Degraded; st.messageId = "effect.shader_unavailable"; }
	static const char* ids[2] = {"slot_a", "slot_b"};
	for (int s = 0; s < 2; ++s) {
		const auto info = engine_.slotInfo(s);
		if (info.effectId.empty() || info.assigned == 0 || effFboId_[s].empty()) continue;
		videoeffects::EffectActivitySlot slot;
		slot.slotId = ids[s]; slot.effectId = info.effectId;
		const auto* d = effects_.getDefinition(info.effectId); slot.displayName = d ? d->displayName : info.effectId;
		const bool trans = info.retiring || info.progress < 0.98f;
		slot.phase = trans ? videoeffects::EvolutionPhase::Transitioning : videoeffects::EvolutionPhase::Holding;
		slot.transitionProgress01 = trans ? (info.retiring ? 1.f - info.progress : info.progress) : 1.f;
		slot.prominence = 1.0f; // constant: NOT coverage/intensity (those stay in scene telemetry)
		st.slots.push_back(slot);
	}
	return st;
}

// The visible fragments at their real rectangles: at home = filled primary, displaced from home = accent outline,
// vacant islands = muted outline. Same wire format and widget as the other schematic scenes.
const std::string& ShredReconstructionScene::fragmentMap() const {
	if (fragmentMapAt_ >= 0.f && time_ >= fragmentMapAt_ && time_ - fragmentMapAt_ < 1.f / 15.f) return fragmentMap_.str();
	fragmentMapAt_ = time_;
	const auto& t = engine_.telemetry();
	char l1[40], l2[40];
	std::snprintf(l1, sizeof(l1), "%.20s", t.phase.c_str());
	std::snprintf(l2, sizeof(l2), "%d FRAGS %d%%", t.activeFragments, int(std::lround(std::clamp(t.coherence, 0.f, 1.f) * 100.f)));
	fragmentMap_.begin(l1, l2);
	const float H = float(kNativeHeight);
	for (const auto& f : engine_.fragments()) {
		if (!f.visible || f.alpha <= 0.02f || f.dw <= 0.f || f.dh <= 0.f) continue;
		const float x0 = f.dx / H, y0 = f.dy / H, x1 = (f.dx + f.dw) / H, y1 = (f.dy + f.dh) / H;
		const float away = std::fabs(f.dx - f.hx) + std::fabs(f.dy - f.hy);
		if (f.solid) fragmentMap_.box('O', symbio::Schematic::Muted, 0.8f, x0, y0, x1, y1);
		else if (away > 8.f) fragmentMap_.box('O', symbio::Schematic::Accent, 1.f, x0, y0, x1, y1);
		else fragmentMap_.box('F', symbio::Schematic::Primary, 0.25f + 0.6f * std::clamp(f.alpha, 0.f, 1.f), x0, y0, x1, y1);
	}
	return fragmentMap_.str();
}

SceneHudStatus ShredReconstructionScene::hudStatus() const {
	SceneHudStatus status;
	status.schemaVersion = 1;
	status.sceneId = kSceneId;
	status.displayName = displayName();
	if (didShutdown_) { status.health = SceneHealth::Failed; status.message = std::string("shut down"); }
	else if (!didSetup_ || !active_) status.health = SceneHealth::Loading;
	else if (!desatOk_) { status.health = SceneHealth::Degraded; status.message = std::string("Desaturate unavailable; untreated video"); }
	else if (!haveFrame_) { status.health = SceneHealth::Degraded; status.message = std::string("No video frame"); }
	else status.health = SceneHealth::Ready;
	{
		VideoPlaybackStatus vs = video_.status();
		if (vs.fallbackDisplayTitle) status.mediaName = vs.fallbackDisplayTitle;
		else if (vs.titleId) status.mediaName = vs.titleId;
	}
	if (didSetup_ && !didShutdown_) {
		const auto& sp = shred::spec(engine_.mode());
		SceneModeStatus mode; mode.modeId = sp.key; mode.displayName = sp.title; mode.index = int(engine_.mode()); mode.count = shred::kModeCount;
		status.mode = mode; status.modeName = mode.displayName;
	}
	if (didSetup_ && active_ && !didShutdown_) {
		const auto& t = engine_.telemetry();
		SceneSemanticData data;
		data.state.primaryStateId = "scene.shred.state.online";
		data.timing.activeSeconds = time_;
		data.metrics.push_back(identifierMetric("scene.shred.metric.mode", shred::spec(engine_.mode()).key));
		data.metrics.push_back(identifierMetric("scene.shred.metric.phase", t.phase));
		const ModeId mm = engine_.mode();
		for (int d = 0; d < 2; ++d) {
			const std::string k = "scene.shred.metric.c" + std::to_string(d) + "_";
			data.metrics.push_back(identifierMetric(k + "label", shred::spec(mm).dial[d].label));
			data.metrics.push_back(identifierMetric(k + "value", dialText(shred::spec(mm), d, engine_.dialPhys(mm, d))));
			data.metrics.push_back(identifierMetric(k + "pos", std::to_string(detentOf(engine_.dial(mm, d)) + 1) + "/" + std::to_string(kDetents)));
		}
		SceneMetric coh; coh.metricId = "scene.shred.metric.coherence"; coh.valueType = HudMetricValueType::Scalar; coh.dataClass = HudDataClass::Literal; coh.value = t.coherence; coh.normalizedValue = t.coherence;
		data.metrics.push_back(coh);
		SceneMetric frag; frag.metricId = "scene.shred.metric.fragments"; frag.valueType = HudMetricValueType::Scalar; frag.dataClass = HudDataClass::Literal; frag.value = float(t.activeFragments);
		data.metrics.push_back(frag);
		data.metrics.push_back(identifierMetric("scene.shred.metric.schematic", fragmentMap()));
		status.activeItemCount = t.activeFragments;
		status.semantic = data;
	}
	status.paused = false;
	return status;
}

SceneCapabilities ShredReconstructionScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) { SceneCommandDescriptor d; d.command = c; d.label = label; d.shortLabel = shortLabel; caps.commands.push_back(d); };
	cmd(SceneCommand::NextMedia, "Next", "NEXT");
	cmd(SceneCommand::PreviousMedia, "Previous", "PREV");
	cmd(SceneCommand::Regenerate, "Reseed", "RESEED");
	cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE"); cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	for (int d = 0; d < 2; ++d) { SceneOptionAxis a; a.id = "dial" + std::to_string(d); a.label = shred::spec(engine_.mode()).dial[d].label; a.count = kDetents; caps.optionAxes.push_back(a); }
	return caps; // Reset honoured, not advertised.
}

bool ShredReconstructionScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::Regenerate: ++generation_; engine_.reseed(engine_.currentSeed() * 6364136223846793005ULL + 1442695040888963407ULL + generation_); return true;
		case SceneCommand::NextMode: engine_.setMode(ModeId((int(engine_.mode()) + 1) % shred::kModeCount)); return true;
		case SceneCommand::PreviousMode: engine_.setMode(ModeId((int(engine_.mode()) + shred::kModeCount - 1) % shred::kModeCount)); return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

void ShredReconstructionScene::reset() {
	engine_.resetDials();
	engine_.hardReset(engine_.mode());
	engine_.setEffectCandidates(candidates_);
	time_ = 0;
}

void ShredReconstructionScene::shutdown() {
	active_ = false; didShutdown_ = true;
	instances_.clear();
}


bool ShredReconstructionScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || axisIndex < 0 || axisIndex > 1) return false;
	const ModeId m = engine_.mode();
	const int i = std::clamp(detentOf(engine_.dial(m, axisIndex)) + (delta > 0 ? 1 : -1), 0, kDetents - 1);
	engine_.setDial(m, axisIndex, float(i) / float(kDetents - 1));
	return true;
}

void ShredReconstructionScene::applyPixelScale(const videoeffects::VideoEffectDefinition& def, float scale, videoeffects::VideoEffectParameters& params) {
	if (scale == 1.f) return;
	// inverse: the parameter is a frequency per pixel, not a length in pixels.
	// dither's maxPixelation is deliberately absent: its Bayer matrix is indexed by pixel position, so another block size
	// changes which thresholds are used and with them the tone (measured further from the original than leaving it).
	struct PixelParam { const char* effect; const char* param; bool inverse; };
	static constexpr PixelParam kPixelParams[] = {
		{"chromatic_aberration", "amount", false}, {"pixel_drift", "amount", false}, {"pixel_drift", "scale", true},
		{"water_refraction", "amplitude", false}, {"water_refraction", "frequency", true}, {"pixel_sorting", "rangePx", false},
		{"ascii_solarpunk", "cellSize", false}};
	for (const auto& p : kPixelParams) {
		if (def.id != p.effect) continue;
		for (const auto& schema : def.params) {
			if (schema.id != p.param) continue;
			const float authored = params.getFloat(schema.id, videoeffects::asFloat(schema.defaultValue));
			const float current = schema.type == videoeffects::VideoEffectParameterType::Int && params.has(schema.id)
				? static_cast<float>(params.getInt(schema.id)) : authored;
			const float scaled = p.inverse ? current / scale : current * scale;
			if (schema.type == videoeffects::VideoEffectParameterType::Int) params.set(p.param, static_cast<int>(std::lround(scaled)));
			else params.set(p.param, scaled);
		}
	}
}

bool ShredReconstructionScene::qualityTiersAvailable(std::string& whyNot) const {
	if (!didSetup_ || didShutdown_) { whyNot = "the scene is not set up"; return false; }
	if (pi_) { whyNot = "legacy EXPERIENCE_RUNTIME_SHRED_QUALITY=pi fixes the render size and effect profile"; return false; }
	return true;
}

std::string ShredReconstructionScene::qualityCapabilityKey() const { return shred::spec(engine_.mode()).key; }

std::string ShredReconstructionScene::effectiveQualityProfile() const {
	if (pi_) return "legacy-pi";
	return renderscale::profileFor({rw_, rh_}, {kNativeWidth, kNativeHeight});
}

// Every target is redrawn from the current video frame before fragments sample it, so there is no history to carry
// over. The engine and the effect slots are not touched.
bool ShredReconstructionScene::applyQualityProfile(const std::string& profileId) {
	std::string why;
	if (!qualityTiersAvailable(why)) return false;
	const renderscale::Size size = renderscale::sizeFor(profileId, {kNativeWidth, kNativeHeight});
	if (size.width <= 0) return false;
	if (size.width == rw_ && size.height == rh_) return true;
	if (!renderscale::replaceTargets({&srcFbo_, &desatFbo_, &effFbo_[0], &effFbo_[1]}, size.width, size.height, failTarget_)) return false;
	rw_ = size.width; rh_ = size.height;
	pixelScale_ = float(rw_) / float(kNativeWidth);
	return true;
}

glm::ivec2 ShredReconstructionScene::targetSizeForTesting(int i) const {
	const ofFbo* all[4] = {&srcFbo_, &desatFbo_, &effFbo_[0], &effFbo_[1]};
	return {int(all[i]->getWidth()), int(all[i]->getHeight())};
}

// HUD-007 mode catalog: ShredReconstructionScene's own modes, in NextMode order.
std::vector<SceneModeDescriptor> ShredReconstructionScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < shred::kModeCount; ++i) modes.push_back({shred::spec(static_cast<shred::ModeId>(i)).key, shred::spec(static_cast<shred::ModeId>(i)).title, true});
	return modes;
}

bool ShredReconstructionScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	const auto modes = modeCatalog();
	for (int i = 0; i < static_cast<int>(modes.size()); ++i) {
		if (modes[static_cast<size_t>(i)].modeId != modeId) continue;
		if (!modes[static_cast<size_t>(i)].available) return false;
		if (i == static_cast<int>(engine_.mode())) return true;
		engine_.setMode(static_cast<shred::ModeId>(i));
		return true;
	}
	return false;
}

bool ShredReconstructionScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
