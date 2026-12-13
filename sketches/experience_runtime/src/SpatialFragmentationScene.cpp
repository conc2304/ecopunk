#include "SpatialFragmentationScene.h"

#include "ofMain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace spatfrag;
constexpr int kGridModes = spatfrag::kPatterns;
constexpr int kEchoModes = fragecho::kPresets;
constexpr float kAspect = 16.f / 9.f;

float sstep(float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

// Hybrid movements: each one is a composition (which of the three layers feeds the base and the clones) plus an aesthetic (grid pattern/tone,
// one shared effect, an Echo preset). layer: 0 = the raw frame, 1 = the grid-displaced frame, 2 = the shared-effect frame.
struct Movement { const char* title; int pattern, tone; float strength, tile, coh, speed; int base, clone; const char* fx; float fxAmt; bool fxOnGrid; int preset; };
constexpr int kMovements = 8;
const Movement kMoves[kMovements] = {
	{"SEDIMENT",           1, 0, .55f, .45f, .35f, .30f, 1, 0, nullptr,           .5f,  false, 0},
	{"THERMAL FAULT",      5, 0, .60f, .35f, .40f, .45f, 2, 0, "THERMAL",         .5f,  true,  1},
	{"NEGATIVE SPACE",     2, 3, .50f, .50f, .40f, .40f, 0, 1, nullptr,           .5f,  false, 7},
	{"INK STRATA",         6, 1, .65f, .30f, .50f, .35f, 2, 0, "INK OUTLINES",    .6f,  true,  8},
	{"BIOLUM BLOOM",       4, 0, .50f, .40f, .50f, .40f, 1, 2, "BIOLUMINESCENCE", .5f,  false, 3},
	{"REFRACTION CASCADE", 7, 0, .45f, .35f, .40f, .50f, 0, 2, "WATER REFRACT",   .55f, true,  2},
	{"CHECKER GLITCH",     8, 2, .70f, .50f, .40f, .50f, 2, 1, "EDGE GLOW",       .5f,  false, 5},
	{"QUIET HUE",          1, 0, .35f, .60f, .30f, .25f, 2, 1, "HUE ROTATE",      .5f,  false, 4},
};

int detentOf(float n) { return std::clamp(int(std::lround(n * float(kDetents - 1))), 0, kDetents - 1); }
float valueOf(int detent) { return float(detent) / float(kDetents - 1); }

SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Identifier; m.dataClass = HudDataClass::Literal; m.valueId = value; return m;
}
SceneMetric scalarMetric(const std::string& id, float v) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Scalar; m.dataClass = HudDataClass::Literal; m.value = v; m.normalizedValue = std::clamp(v, 0.f, 1.f); return m;
}
std::string fmt(const char* f, double a) { char b[48]; std::snprintf(b, sizeof(b), f, a); return b; }
std::string upper(std::string s) { for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c))); return s; }

void setParam(videoeffects::VideoEffectParameters& p, const videoeffects::VideoEffectDefinition* d, const std::string& id, float v) {
	const auto* pd = d ? d->findParam(id) : nullptr;
	if (!pd) return;
	if (pd->type == videoeffects::VideoEffectParameterType::Int) p.set(id, int(std::lround(v)));
	else if (pd->type == videoeffects::VideoEffectParameterType::Float) p.set(id, v);
}
} // namespace

SpatialFragmentationScene::SpatialFragmentationScene(VideoPlaybackService& video) : video_(video) {}

// ------------------------------------------------------------------------------------------------ mode table
int SpatialFragmentationScene::modeCount() const { return kGridModes + kEchoModes + (fx_.empty() ? 0 : 1) + 1; }
SpatialFragmentationScene::Family SpatialFragmentationScene::family(int m) const {
	if (m < kGridModes) return Family::Grid;
	if (m < kGridModes + kEchoModes) return Family::Echo;
	return (!fx_.empty() && m == kGridModes + kEchoModes) ? Family::Fx : Family::Hybrid;
}
int SpatialFragmentationScene::familyIndex(int m) const { return family(m) == Family::Grid ? m : family(m) == Family::Echo ? m - kGridModes : 0; }
std::string SpatialFragmentationScene::modeKey(int m) const {
	const int i = familyIndex(m);
	switch (family(m)) {
		case Family::Grid: return std::string("grid_") + patternId(i);
		case Family::Echo: return std::string("echo_") + fragecho::presetId(i);
		case Family::Fx: return "fx";
		default: return "hybrid";
	}
}
std::string SpatialFragmentationScene::modeTitle(int m) const {
	const int i = familyIndex(m);
	switch (family(m)) {
		case Family::Grid: return std::string("GRID: ") + patternTitle(i);
		case Family::Echo: return std::string("ECHO: ") + fragecho::presetTitle(i);
		case Family::Fx: return "FX: " + curFx().title;
		default: return "HYBRID";
	}
}

void SpatialFragmentationScene::setMode(int mode) {
	mode = std::clamp(mode, 0, std::max(0, modeCount() - 1));
	mode_ = mode;
	const int i = familyIndex(mode_);
	switch (family(mode_)) {
		case Family::Grid: dials_.pattern = i; break;
		case Family::Echo: echo_.reset(seed_); echo_.setConfig(fragecho::applyPreset(i, seed_)); time_ = 0.f; break;
		case Family::Fx:
			echo_.reset(seed_); echo_.setConfig(fragecho::applyPreset(fragecho::kFxPreset, seed_)); time_ = 0.f;
			fxAmount_ = 0.5f; fxScope_ = 0; fxSel_ = std::clamp(fxSel_, 0, int(fx_.size()) - 1);
			applyFxParams();
			break;
		case Family::Hybrid:
			echo_.reset(seed_); time_ = 0.f; hybPhase_ = -1; updateHybrid();
			break;
	}
}

void SpatialFragmentationScene::reseed(uint32_t seed) {
	seed_ = seed;
	echo_.reseed(seed);
	// Deterministic: the seed alone fixes the noise lattice offsets and the wave orientation.
	uint32_t h = seed * 2654435761u;
	params_.seedA = float((h >> 8) & 0xFFFFu) / 65535.f * 97.f;
	params_.seedB = float((h >> 4) & 0xFFFFu) / 65535.f * 97.f;
	static const float kAngles[3] = {0.f, 1.5707963f, 0.7853982f}; // horizontal, vertical, diagonal
	params_.waveAngle = kAngles[(h >> 20) % 3u];
}

// ------------------------------------------------------------------------------------------------ shared effects (FX family)
// Curated roster: canonical effect id, a title, ONE main canonical parameter narrowed to a curated range (the AMOUNT dial) and fixed
// canonical parameters. Eligibility is the FX Gallery's rule; an entry that fails it is simply not a mode.
void SpatialFragmentationScene::buildFxRoster() {
	struct Row { const char* id; const char* title; const char* main; float lo, hi; std::vector<std::pair<std::string, float>> fixed; };
	const std::vector<Row> rows = {
		{"edge_glow", "EDGE GLOW", "edgeStrength", 0.8f, 3.0f, {{"glowStrength", 1.2f}}},
		{"heatmap_recolor", "THERMAL", "intensity", 0.6f, 1.5f, {{"palette", 0.f}}},
		{"heatmap_recolor", "BIOLUM HEAT", "intensity", 0.6f, 1.5f, {{"palette", 1.f}}},
		{"ink_outlines", "INK OUTLINES", "inkStrength", 0.3f, 1.0f, {{"posterizeLevels", 6.f}}},
		{"chromatic_aberration", "CHROMATIC", "amount", 0.5f, 6.0f, {{"radial", 0.6f}}},
		{"bioluminescence", "BIOLUMINESCENCE", "intensity", 0.6f, 2.4f, {{"threshold", 0.25f}}},
		{"hue_rotate", "HUE ROTATE", "hueOffset", 0.f, 360.f, {}},
		{"water_refraction", "WATER REFRACT", "amplitude", 2.f, 12.f, {}},
	};
	fx_.clear(); fxExcluded_.clear();
	for (const Row& r : rows) {
		const auto* d = effects_.getDefinition(r.id);
		if (!d) { fxExcluded_.push_back(std::string(r.id) + ": not in the canonical registry"); continue; }
		if (d->kind != videoeffects::VideoEffectKind::SinglePassShader) { fxExcluded_.push_back(std::string(r.id) + ": stateful/processor effect"); continue; }
		if (!d->capabilities.safeForAutomaticSelection) { fxExcluded_.push_back(std::string(r.id) + ": canonical safeForAutomaticSelection=false"); continue; }
		if (const auto k = effects_.knowledgeBase().loadEffectLevelKnowledge(r.id); k && k->piSafe.has_value() && !*k->piSafe) { fxExcluded_.push_back(std::string(r.id) + ": canonical piSafe=false"); continue; }
		const auto* p = d->findParam(r.main);
		if (!p) { fxExcluded_.push_back(std::string(r.id) + "/" + r.main + ": not a canonical parameter"); continue; }
		FxEntry e; e.effectId = r.id; e.title = r.title; e.mainParam = r.main; e.fixed = r.fixed;
		e.minV = std::max(r.lo, videoeffects::asFloat(p->hardMin)); e.maxV = std::min(r.hi, videoeffects::asFloat(p->hardMax)); // curation only narrows canonical bounds
		fx_.push_back(std::move(e));
	}
	for (const auto& x : fxExcluded_) ofLogNotice("SpatialFragmentation") << "FX mode excluded: " << x;
}

void SpatialFragmentationScene::buildFxParams(const FxEntry& e, float amount, videoeffects::VideoEffectParameters& out) {
	const auto* d = effects_.getDefinition(e.effectId);
	out = {};
	for (const auto& kv : e.fixed) setParam(out, d, kv.first, kv.second);
	setParam(out, d, e.mainParam, e.minV + (e.maxV - e.minV) * amount);
}

void SpatialFragmentationScene::applyFxParams() {
	if (family(mode_) != Family::Fx) return;
	buildFxParams(curFx(), fxAmount_, fxParams_);
}

void SpatialFragmentationScene::allocFbos() {
	if (srcFbo_.isAllocated()) return;
	for (ofFbo* f : {&srcFbo_, &effFbo_, &gridFbo_}) { f->allocate(kNativeWidth, kNativeHeight, GL_RGBA); f->begin(); ofClear(0, 0, 0, 255); f->end(); }
}

// Lazily creates (and caches) an effect's canonical instance; a failure is remembered so the scene stays operable.
bool SpatialFragmentationScene::ensureFx(const std::string& id) {
	allocFbos();
	if (instances_.count(id)) return true;
	if (failed_.count(id)) return false;
	auto inst = effects_.createInstance(id);
	if (inst && inst->isReady()) { instances_[id] = std::move(inst); return true; }
	failed_.insert(id);
	ofLogError("SpatialFragmentation") << "effect '" << id << "' could not be created; showing the unprocessed video";
	return false;
}

// cover-fit video -> srcFbo_ (the ONE source of every layer; the FBOs are reused, never reallocated per frame)
void SpatialFragmentationScene::renderCoverFit(const ofTexture& video) {
	srcFbo_.begin();
	ofDisableAlphaBlending();
	ofSetColor(0); ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight);
	const float sc = std::max(float(kNativeWidth) / video.getWidth(), float(kNativeHeight) / video.getHeight());
	const float dw = video.getWidth() * sc, dh = video.getHeight() * sc;
	ofSetColor(255);
	video.draw((kNativeWidth - dw) * 0.5f, (kNativeHeight - dh) * 0.5f, dw, dh);
	srcFbo_.end();
}

// canonical effect on `in` -> effFbo_
void SpatialFragmentationScene::runEffect(const FxEntry& e, const ofTexture& in, const videoeffects::VideoEffectParameters& params) {
	auto& inst = instances_[e.effectId];
	effFbo_.begin();
	ofClear(0, 0, 0, 255);
	videoeffects::VideoEffectContext ctx;
	ctx.sourceTexture = &in;
	ctx.destinationRect = ofRectangle(0, 0, kNativeWidth, kNativeHeight);
	ctx.time = time_; ctx.deltaTime = dt_; ctx.alpha = 1.0f;
	inst->update(ctx, params);
	inst->render(ctx, params);
	effFbo_.end();
	ofSetColor(255);
}

void SpatialFragmentationScene::drawFx(const ofTexture& video) {
	const FxEntry& e = curFx();
	const bool ok = ensureFx(e.effectId);
	fxReady_ = ok;
	fragecho::FragmentEchoRenderer::Source raw{&video, false}, eff = raw;
	if (ok) {
		renderCoverFit(video);
		runEffect(e, srcFbo_.getTexture(), fxParams_);
		eff = {&effFbo_.getTexture(), true};
	}
	const auto& base = (fxScope_ == 1 || fxScope_ == 2) ? eff : raw;
	const auto& clones = (fxScope_ == 0 || fxScope_ == 2) ? eff : raw;
	echoRenderer_.draw(base, clones, echoRegions_, float(kNativeWidth), float(kNativeHeight), echo_.config().monoContrast);
}

// ------------------------------------------------------------------------------------------------ hybrid (grid + echo + shared effect)
int SpatialFragmentationScene::findFx(const char* title) const {
	if (!title) return -1;
	for (size_t i = 0; i < fx_.size(); ++i) if (fx_[i].title == title) return int(i);
	return -1;
}

// Advances the composition. AUTO walks the movements (stride 3, so neighbours contrast) and dips the grid + the picture through a
// short breath at each boundary, where the discrete choices (layers, effect, Echo preset) change; a pinned movement only drifts.
void SpatialFragmentationScene::updateHybrid() {
	const float L = 60.f - 52.f * hybDrift_; // phase length, 60 s .. 8 s
	const bool pinned = hybSel_ > 0;
	int n = 0, mov = std::clamp(hybSel_ - 1, 0, kMovements - 1);
	float u = 0.5f;
	if (!pinned) { n = int(std::floor(time_ / L)); u = time_ / L - float(n); mov = (int((seed_ >> 3) % uint32_t(kMovements)) + n * 3) % kMovements; }
	const int key = pinned ? 1000 + mov : n;
	const Movement& m = kMoves[mov];
	if (key != hybPhase_) {
		hybPhase_ = key;
		echo_.setConfig(fragecho::applyPreset(m.preset, seed_));
		hyb_.fxIdx = findFx(m.fx);
	}
	const float e = pinned ? 1.f : sstep(0.f, 0.15f, u) * (1.f - sstep(0.85f, 1.f, u));
	const float w = 6.2831853f / L, t = time_, sc = 0.5f + hybIntensity_;
	spatfrag::Dials d;
	d.pattern = m.pattern; d.boundary = 3; d.tone = m.tone; d.coherence = m.coh; d.speed = m.speed;
	d.strength = std::clamp(m.strength * sc * (0.8f + 0.2f * std::sin(w * t)) * e, 0.f, 1.f);
	d.tile = std::clamp(m.tile + 0.08f * std::sin(w * 0.6f * t + 1.f), 0.f, 1.f);
	hyb_.dials = d;
	hyb_.mov = mov; hyb_.e = e; hyb_.period = L; hyb_.pinned = pinned;
	hyb_.base = m.base; hyb_.clone = m.clone; hyb_.fxOnGrid = m.fxOnGrid;
	const bool fxOk = hyb_.fxIdx >= 0;
	if (!fxOk) { if (hyb_.base == 2) hyb_.base = 1; if (hyb_.clone == 2) hyb_.clone = 1; }
	hyb_.fxUsed = fxOk && (hyb_.base == 2 || hyb_.clone == 2);
	hyb_.needGrid = hyb_.base == 1 || hyb_.clone == 1 || (hyb_.fxUsed && hyb_.fxOnGrid);
	if (hyb_.fxUsed) buildFxParams(fx_[size_t(hyb_.fxIdx)], std::clamp(m.fxAmt + 0.3f * std::sin(w * 0.8f * t + 2.f), 0.f, 1.f), hybFxParams_);
}

void SpatialFragmentationScene::drawHybrid(const ofTexture& video) {
	allocFbos();
	renderCoverFit(video);
	if (hyb_.needGrid) {
		params_.dials = hyb_.dials; params_.time = time_;
		gridFbo_.begin();
		ofSetColor(255);
		renderer_.draw(srcFbo_.getTexture(), params_, float(kNativeWidth), float(kNativeHeight));
		gridFbo_.end();
	}
	bool fxOk = false;
	if (hyb_.fxUsed) {
		const FxEntry& fe = fx_[size_t(hyb_.fxIdx)];
		if (ensureFx(fe.effectId)) { runEffect(fe, hyb_.fxOnGrid ? gridFbo_.getTexture() : srcFbo_.getTexture(), hybFxParams_); fxOk = true; }
	}
	auto layer = [&](int l) -> fragecho::FragmentEchoRenderer::Source {
		if (l == 2 && !fxOk) l = hyb_.needGrid ? 1 : 0;
		const ofFbo& f = l == 0 ? srcFbo_ : l == 1 ? gridFbo_ : effFbo_;
		return {&f.getTexture(), true};
	};
	ofSetColor(255);
	echoRenderer_.draw(layer(hyb_.base), layer(hyb_.clone), echoRegions_, float(kNativeWidth), float(kNativeHeight), echo_.config().monoContrast);
	if (hyb_.e < 0.999f) { // the breath between movements
		ofEnableAlphaBlending();
		ofSetColor(0, 0, 0, int(255.f * 0.75f * (1.f - hyb_.e)));
		ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight);
		ofDisableAlphaBlending();
		ofSetColor(255);
	}
}

// ------------------------------------------------------------------------------------------------ lifecycle
void SpatialFragmentationScene::setup(const SceneServices& services) {
	(void)services;
	shaderOk_ = renderer_.setup();
	echoShaderOk_ = echoRenderer_.setup();
	echoRegions_.reserve(size_t(fragecho::kMaxRegions));
	if (!effects_.setup()) ofLogWarning("SpatialFragmentation") << "VideoEffectService setup failed: no FX modes";
	else buildFxRoster();
	reseed(kDefaultSeed);
	// Verification only. EXPERIENCE_RUNTIME_SPATFRAG_MODE=<global mode index> | _PATTERN=0..9 | _PRESET=0..8 | _FX=<fx roster index>,
	// _HYBRID=0..8 (0 = AUTO), _BOUNDARY=0..3 (Grid edge mode, no dial), _TONE=0..3, _STATS=1 (logs Fragment Echo CPU cost every 10 s).
	int start = 1;
	if (const char* m = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_MODE")) start = std::atoi(m);
	else if (const char* p = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_PATTERN")) start = std::atoi(p);
	else if (const char* pr = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_PRESET")) start = kGridModes + std::atoi(pr);
	else if (const char* hy = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_HYBRID")) { start = modeCount() - 1; hybSel_ = std::clamp(std::atoi(hy), 0, kMovements); }
	else if (const char* fx = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_FX")) { start = kGridModes + kEchoModes; fxSel_ = std::atoi(fx); }
	if (const char* tn = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_TONE")) dials_.tone = std::clamp(std::atoi(tn), 0, kTones - 1);
	if (const char* b = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_BOUNDARY")) dials_.boundary = std::clamp(std::atoi(b), 0, kBoundaries - 1);
	echoStats_ = std::getenv("EXPERIENCE_RUNTIME_SPATFRAG_STATS") != nullptr;
	didSetup_ = true; didShutdown_ = false;
	setMode(start);
}

void SpatialFragmentationScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	active_ = true; time_ = 0.f; ++generation_; // dials persist across reactivation; time restarts deterministically
	echo_.reset(seed_);
	if (family(mode_) == Family::Echo) echo_.setConfig([&] { auto c = echo_.config(); c.seed = seed_; return c; }());
	if (family(mode_) == Family::Hybrid) { hybPhase_ = -1; updateHybrid(); }
	schematicAt_ = -1.f;
}
void SpatialFragmentationScene::deactivate() { active_ = false; }

void SpatialFragmentationScene::update(float dt) {
	if (!active_) return;
	dt_ = std::clamp(dt, 0.f, 0.1f);
	time_ += dt_;
	if (family(mode_) == Family::Hybrid) updateHybrid();
	if (family(mode_) != Family::Grid) echo_.update(time_);
}

void SpatialFragmentationScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_) return;
	const ofTexture* tex = video_.currentTexture();
	haveFrame_ = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	ofDisableAlphaBlending();
	const bool shaderReady = family(mode_) == Family::Grid ? shaderOk_ : family(mode_) == Family::Hybrid ? (shaderOk_ && echoShaderOk_) : echoShaderOk_;
	if (!haveFrame_ || !shaderReady) { ofSetColor(0); ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight); ofSetColor(255); return; }
	ofSetColor(255);
	if (family(mode_) == Family::Grid) {
		params_.dials = dials_;
		params_.time = time_;
		renderer_.draw(*tex, params_, float(kNativeWidth), float(kNativeHeight));
		return;
	}
	const uint64_t t0 = ofGetElapsedTimeMicros();
	echo_.build(time_, echoRegions_);
	const double us = double(ofGetElapsedTimeMicros() - t0);
	if (family(mode_) == Family::Fx) drawFx(*tex);
	else if (family(mode_) == Family::Hybrid) drawHybrid(*tex);
	else echoRenderer_.draw(*tex, echoRegions_, float(kNativeWidth), float(kNativeHeight), echo_.config().monoContrast);
	if (echoStats_) {
		echoBuildUsSum_ += us; echoBuildUsMax_ = std::max(echoBuildUsMax_, us); ++echoFrames_;
		echoMaxRegions_ = std::max(echoMaxRegions_, int(echoRegions_.size()));
		const auto st = echo_.stats(); echoMaxFrags_ = std::max(echoMaxFrags_, st.primaries + st.secondaries);
		if (time_ - echoStatAt_ >= 10.f) { logEchoStats(); echoStatAt_ = time_; }
	}
}

void SpatialFragmentationScene::logEchoStats() {
	if (echoFrames_ <= 0) return;
	ofLogNotice("FragmentEcho") << modeKey(mode_) << " frames " << echoFrames_ << " build avg " << (echoBuildUsSum_ / echoFrames_) << " us, max " << echoBuildUsMax_
		<< " us; max regions " << echoMaxRegions_ << " (" << echoMaxRegions_ * 2 << " triangles), max active fragments " << echoMaxFrags_ << "; fps " << ofGetFrameRate();
	echoBuildUsSum_ = 0.0; echoBuildUsMax_ = 0.0; echoFrames_ = 0; echoMaxRegions_ = 0; echoMaxFrags_ = 0;
}

// ------------------------------------------------------------------------------------------------ dials (the active mode's rows)
int SpatialFragmentationScene::dialCount() const { { const Family f = family(mode_); return f == Family::Hybrid ? 3 : (f == Family::Grid || f == Family::Fx) ? 5 : 4; } }

SpatialFragmentationScene::Dial SpatialFragmentationScene::dial(int axis) const {
	Dial d;
	const fragecho::Config& c = echo_.config();
	switch (family(mode_)) {
		case Family::Grid:
			switch (axis) {
				case 0: d = {"STRENGTH", fmt("%.1f CELLS", strengthCells(dials_.strength)), detentOf(dials_.strength), kDetents}; break;
				case 1: d = {"TILE", fmt("%.0f PX", double(computeGrid(kNativeWidth, kNativeHeight, tileFraction(dials_.tile)).cellPx)), detentOf(dials_.tile), kDetents}; break;
				case 2: d = {"SPEED", fmt("%.2f HZ", rate(dials_.speed)), detentOf(dials_.speed), kDetents}; break;
				case 3: d = {"COHERENCE", fmt("%.2f", frequency(dials_.coherence)), detentOf(dials_.coherence), kDetents}; break;
				default: d = {"TONE", toneTitle(dials_.tone), dials_.tone, kTones}; break;
			}
			break;
		case Family::Hybrid:
			switch (axis) {
				case 0: d = {"MOVEMENT", hybSel_ == 0 ? "AUTO" : kMoves[hybSel_ - 1].title, hybSel_, kMovements + 1}; break;
				case 1: d = {"DRIFT", fmt("%.0f S", 60.0 - 52.0 * hybDrift_), detentOf(hybDrift_), kDetents}; break;
				default: d = {"AMOUNT", fmt("%.0f%%", (0.5 + hybIntensity_) * 100.0), detentOf(hybIntensity_), kDetents}; break;
			}
			break;
		case Family::Echo:
		case Family::Fx: {
			const bool fxFam = family(mode_) == Family::Fx;
			if (fxFam) {
				const FxEntry& e = curFx();
				switch (axis) {
					case 0: d = {"EFFECT", e.title, fxSel_, int(fx_.size())}; break;
					case 1: d = {"AMOUNT", fmt("%.2f", e.minV + (e.maxV - e.minV) * fxAmount_), detentOf(fxAmount_), kDetents}; break;
					case 2: { static const char* k[3] = {"CLONES", "BASE", "ALL"}; d = {"SCOPE", k[std::clamp(fxScope_, 0, 2)], fxScope_, 3}; break; }
						case 3: d = {"INVERT", c.invEnabled && c.invDensity > 0.f ? fmt("%.0f%%", c.invDensity * 100.0) : "OFF", detentOf(c.invEnabled ? c.invDensity : 0.f), kDetents}; break;
					default: d = {"FADE", c.invSoftness <= 0.f ? "STEP" : fmt("%.0f%%", c.invSoftness * 100.0), detentOf(c.invSoftness), kDetents}; break;
				}
			} else {
				switch (axis) {
					case 0: d = {"INVERT", c.invEnabled && c.invDensity > 0.f ? fmt("%.0f%%", c.invDensity * 100.0) : "OFF", detentOf(c.invEnabled ? c.invDensity : 0.f), kDetents}; break;
					case 1: d = {"FADE", c.invSoftness <= 0.f ? "STEP" : fmt("%.0f%%", c.invSoftness * 100.0), detentOf(c.invSoftness), kDetents}; break;
					case 2: d = {"TONE", fragecho::monoScopeTitle(int(c.monoScope)), int(c.monoScope), fragecho::kMonoScopes}; break;
					default: d = {"CHILDREN", c.secondaryProbability <= 0.f || c.maxSecondary <= 0 ? "OFF" : fmt("%.0f%%", c.secondaryProbability * 100.0), detentOf(c.secondaryProbability), kDetents}; break;
				}
			}
			break;
		}
	}
	return d;
}

bool SpatialFragmentationScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || axisIndex < 0 || axisIndex >= dialCount()) return false;
	const int d = delta > 0 ? 1 : -1;
	auto stepDial = [d](float& v) { v = valueOf(std::clamp(detentOf(v) + d, 0, kDetents - 1)); };
	if (family(mode_) == Family::Grid) {
		switch (axisIndex) {
			case 0: stepDial(dials_.strength); break;
			case 1: stepDial(dials_.tile); break;
			case 2: stepDial(dials_.speed); break;
			case 3: stepDial(dials_.coherence); break;
			default: dials_.tone = std::clamp(dials_.tone + d, 0, kTones - 1); break;
		}
		return true;
	}
	if (family(mode_) == Family::Hybrid) {
		switch (axisIndex) {
			case 0: hybSel_ = (hybSel_ + d + kMovements + 1) % (kMovements + 1); hybPhase_ = -1; if (hybSel_ == 0) time_ = 0.f; break;
			case 1: stepDial(hybDrift_); break;
			default: stepDial(hybIntensity_); break;
		}
		updateHybrid();
		return true;
	}
	fragecho::Config c = echo_.config();
	auto stepInvert = [&] { const int i = std::clamp(detentOf(c.invEnabled ? c.invDensity : 0.f) + d, 0, kDetents - 1); c.invDensity = valueOf(i); c.invEnabled = i > 0; };
	auto stepFade = [&] { c.invSoftness = valueOf(std::clamp(detentOf(c.invSoftness) + d, 0, kDetents - 1)); };
	if (family(mode_) == Family::Fx) {
		switch (axisIndex) {
			case 0: fxSel_ = (fxSel_ + d + int(fx_.size())) % int(fx_.size()); fxAmount_ = 0.5f; applyFxParams(); break;
			case 1: stepDial(fxAmount_); applyFxParams(); break;
			case 2: fxScope_ = std::clamp(fxScope_ + d, 0, 2); break;
				case 3: stepInvert(); break;
			default: stepFade(); break;
		}
	} else {
		switch (axisIndex) {
			case 0: stepInvert(); break;
			case 1: stepFade(); break;
			case 2: c.monoScope = fragecho::MonoScope(std::clamp(int(c.monoScope) + d, 0, fragecho::kMonoScopes - 1)); break;
			default: { const int i = std::clamp(detentOf(c.secondaryProbability) + d, 0, kDetents - 1); c.secondaryProbability = valueOf(i); if (i > 0 && c.maxSecondary == 0) c.maxSecondary = 4; break; }
		}
	}
	echo_.setConfig(c);
	return true;
}

// ------------------------------------------------------------------------------------------------ HUD
// Live schematic for the primary-state slot (schematic.v1, height units: x in 0..16/9, y in 0..1).
const std::string& SpatialFragmentationScene::schematic() const {
	if (schematicAt_ >= 0.f && time_ >= schematicAt_ && time_ - schematicAt_ < 1.f / 15.f) return schematic_.str();
	schematicAt_ = time_;
	using symbio::Schematic;
	using symbio::Vec2;
	char l1[48], l2[48];
	if (family(mode_) == Family::Grid) {
		const GridGeometry g = computeGrid(kNativeWidth, kNativeHeight, tileFraction(dials_.tile));
		std::snprintf(l1, sizeof(l1), "%d X %d CELLS", g.cols, g.rows);
		std::snprintf(l2, sizeof(l2), "SHIFT %.1f CELLS", strengthCells(dials_.strength));
		schematic_.begin(l1, l2);
		const float cellN = float(g.cellPx) / float(kNativeHeight); // cell edge in height units
		const int step = std::max(1, int(std::lround(float(std::max(g.cols, g.rows)) / 12.f)));
		// the stationary grid (coarse lines) - cells never move
		for (int i = 0; i <= g.cols; i += step) { const float x = std::min(float(i) * cellN, kAspect); const Vec2 p[2] = {{x, 0.f}, {x, 1.f}}; schematic_.add('L', Schematic::Muted, 0.22f, p, 2); }
		for (int j = 0; j <= g.rows; j += step) { const float y = std::min(float(j) * cellN, 1.f); const Vec2 p[2] = {{0.f, y}, {kAspect, y}}; schematic_.add('L', Schematic::Muted, 0.22f, p, 2); }
		// what each sampled cell shows: where its crop is taken from (arrow = the displacement, to scale, capped to one sample step)
		cpu::Field F;
		F.gridX = float(kNativeWidth) / float(g.cellPx); F.gridY = float(kNativeHeight) / float(g.cellPx);
		F.freq = frequency(dials_.coherence); F.rate = rate(dials_.speed); F.seedA = params_.seedA; F.seedB = params_.seedB;
		F.dirX = std::cos(params_.waveAngle); F.dirY = std::sin(params_.waveAngle);
		const float amp = strengthCells(dials_.strength), cap = 0.9f * float(step) * cellN;
		for (int cy = 0; cy < g.rows; cy += step) for (int cx = 0; cx < g.cols; cx += step) {
			float ox, oy; cpu::displacement(dials_.pattern, float(cx), float(cy), time_, F, ox, oy);
			float dx = ox * amp * cellN, dy = oy * amp * cellN;
			const float len = std::sqrt(dx * dx + dy * dy);
			if (len < 0.004f) continue;
			if (len > cap) { dx *= cap / len; dy *= cap / len; }
			const Vec2 c0{(float(cx) + 0.5f) * cellN, (float(cy) + 0.5f) * cellN};
			if (c0.x > kAspect || c0.y > 1.f) continue;
			const Vec2 p[2] = {c0, {c0.x + dx, c0.y + dy}};
			schematic_.add('A', Schematic::Primary, std::clamp(0.3f + len / cap * 0.7f, 0.f, 1.f), p, 2);
		}
		return schematic_.str();
	}
	const auto st = echo_.stats();
	if (family(mode_) == Family::Hybrid) {
		std::snprintf(l1, sizeof(l1), "%s", kMoves[hyb_.mov].title);
		static const char* kL[3] = {"RAW", "GRID", "FX"};
		std::snprintf(l2, sizeof(l2), "%s %s > %s", hyb_.pinned ? "HOLD" : "DRIFT", kL[hyb_.base], kL[hyb_.clone]);
		schematic_.begin(l1, l2);
		if (hyb_.needGrid) { // the displaced grid under the fragments
			const GridGeometry g = computeGrid(kNativeWidth, kNativeHeight, tileFraction(hyb_.dials.tile));
			const float cellN = float(g.cellPx) / float(kNativeHeight);
			const int step = std::max(1, int(std::lround(float(std::max(g.cols, g.rows)) / 10.f)));
			const float jit = hyb_.dials.strength * 0.03f;
			for (int i = 0; i <= g.cols; i += step) { const float x = std::min(float(i) * cellN, kAspect); const Vec2 p[2] = {{x, 0.f}, {x + jit * std::sin(time_ + float(i)), 1.f}}; schematic_.add('L', Schematic::Muted, 0.2f, p, 2); }
			for (int j = 0; j <= g.rows; j += step) { const float y = std::min(float(j) * cellN, 1.f); const Vec2 p[2] = {{0.f, y}, {kAspect, y + jit * std::sin(time_ * 1.3f + float(j))}}; schematic_.add('L', Schematic::Muted, 0.2f, p, 2); }
		}
	} else {
		std::snprintf(l1, sizeof(l1), "%d CLONES %d CHILD", st.primaries, st.secondaries);
		std::snprintf(l2, sizeof(l2), "%s", upper(fragecho::wavePatternId(int(echo_.config().pattern))).c_str());
		schematic_.begin(l1, l2);
	}
	for (const auto& r : echoRegions_) {
		if (r.layer != 0) continue;
		const Vec2 p[4] = {{r.dst.x * kAspect, r.dst.y}, {(r.dst.x + r.dst.w) * kAspect, r.dst.y}, {(r.dst.x + r.dst.w) * kAspect, r.dst.y + r.dst.h}, {r.dst.x * kAspect, r.dst.y + r.dst.h}};
		schematic_.add('O', Schematic::Muted, 0.22f, p, 4);
		const float inv = std::max({r.inv[0], r.inv[1], r.inv[2], r.inv[3]});
		if (inv > 0.15f) schematic_.add('F', Schematic::Accent, 0.15f + 0.35f * inv, p, 4); // negative regions of the base
	}
	for (int s = 0; s < fragecho::kPoolSize; ++s) {
		const fragecho::Fragment& f = echo_.fragment(s);
		if (!f.active) continue;
		const float env = fragecho::evaluateLifecycleEnvelope(time_ - f.birth, f.fadeIn, f.hold, f.fadeOut);
		if (env <= 0.03f) continue;
		const auto role = f.generation == 2 ? Schematic::Accent : Schematic::Primary;
		const Vec2 d[4] = {{f.dst.x * kAspect, f.dst.y}, {(f.dst.x + f.dst.w) * kAspect, f.dst.y}, {(f.dst.x + f.dst.w) * kAspect, f.dst.y + f.dst.h}, {f.dst.x * kAspect, f.dst.y + f.dst.h}};
		const Vec2 sc{(f.src.x + f.src.w * 0.5f) * kAspect, f.src.y + f.src.h * 0.5f}, dc{(f.dst.x + f.dst.w * 0.5f) * kAspect, f.dst.y + f.dst.h * 0.5f};
		const Vec2 sb[4] = {{f.src.x * kAspect, f.src.y}, {(f.src.x + f.src.w) * kAspect, f.src.y}, {(f.src.x + f.src.w) * kAspect, f.src.y + f.src.h}, {f.src.x * kAspect, f.src.y + f.src.h}};
		schematic_.add('O', Schematic::Muted, 0.35f * env, sb, 4); // where the crop is taken from
		const Vec2 ar[2] = {sc, dc};
		schematic_.add('A', Schematic::Muted, 0.6f * env, ar, 2); // ... and where it lands
		schematic_.add('O', role, std::max(0.3f, env), d, 4);
	}
	return schematic_.str();
}

SceneHudStatus SpatialFragmentationScene::hudStatus() const {
	SceneHudStatus status; status.schemaVersion = 1; status.sceneId = kSceneId; status.displayName = displayName();
	const bool grid = family(mode_) == Family::Grid;
	const bool shader = grid ? shaderOk_ : family(mode_) == Family::Hybrid ? (shaderOk_ && echoShaderOk_) : echoShaderOk_;
	if (didShutdown_) { status.health = SceneHealth::Failed; status.message = std::string("shut down"); }
	else if (!didSetup_ || !active_) status.health = SceneHealth::Loading;
	else if (!shader) { status.health = SceneHealth::Degraded; status.message = std::string("Scene shader unavailable"); }
	else if (family(mode_) == Family::Fx && failed_.count(curFx().effectId)) { status.health = SceneHealth::Degraded; status.message = std::string("Shared effect unavailable"); }
	else if (!haveFrame_) { status.health = SceneHealth::Degraded; status.message = std::string("No video frame"); }
	else status.health = SceneHealth::Ready;
	{ VideoPlaybackStatus vs = video_.status(); if (vs.fallbackDisplayTitle) status.mediaName = vs.fallbackDisplayTitle; else if (vs.titleId) status.mediaName = vs.titleId; }
	if (didSetup_ && !didShutdown_) {
		SceneModeStatus mode; mode.modeId = modeKey(mode_); mode.displayName = modeTitle(mode_); mode.index = mode_; mode.count = modeCount();
		status.mode = mode; status.modeName = mode.displayName;
	}
	if (didSetup_ && active_ && !didShutdown_) {
		SceneSemanticData data; data.state.primaryStateId = "scene.spatfrag.state.online"; data.timing.activeSeconds = time_; data.timing.generation = generation_;
		for (int i = 0; i < dialCount(); ++i) {
			const Dial dl = dial(i);
			const std::string k = "scene.spatfrag.metric.c" + std::to_string(i) + "_";
			data.metrics.push_back(identifierMetric(k + "label", dl.label));
			data.metrics.push_back(identifierMetric(k + "value", dl.value));
			data.metrics.push_back(identifierMetric(k + "pos", std::to_string(dl.detent + 1) + "/" + std::to_string(dl.count)));
		}
		data.metrics.push_back(identifierMetric("scene.spatfrag.metric.mode", modeKey(mode_)));
		data.metrics.push_back(identifierMetric("scene.spatfrag.metric.schematic", schematic()));
		if (grid) {
			const GridGeometry g = computeGrid(kNativeWidth, kNativeHeight, tileFraction(dials_.tile));
			status.activeItemCount = g.cols * g.rows;
		} else {
			const auto st = echo_.stats();
			status.activeItemCount = st.primaries + st.secondaries;
			data.metrics.push_back(scalarMetric("scene.spatfrag.metric.fragments", float(st.primaries + st.secondaries)));
		}
		status.semantic = data;
	}
	status.paused = false;
	return status;
}

SceneCapabilities SpatialFragmentationScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) { SceneCommandDescriptor d; d.command = c; d.label = label; d.shortLabel = shortLabel; caps.commands.push_back(d); };
	cmd(SceneCommand::NextMedia, "Next", "NEXT"); cmd(SceneCommand::PreviousMedia, "Previous", "PREV"); cmd(SceneCommand::Regenerate, "Reseed", "RESEED");
	cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE"); cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	for (int i = 0; i < dialCount(); ++i) { const Dial d = dial(i); SceneOptionAxis ax; ax.id = "dial" + std::to_string(i); ax.label = d.label; ax.count = d.count; caps.optionAxes.push_back(ax); }
	return caps; // exactly the active mode's dials
}

bool SpatialFragmentationScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::Regenerate: ++generation_; reseed(seed_ * 1664525u + 1013904223u + uint32_t(generation_)); return true;
		case SceneCommand::NextMode: setMode((mode_ + 1) % modeCount()); return true;
		case SceneCommand::PreviousMode: setMode((mode_ + modeCount() - 1) % modeCount()); return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

void SpatialFragmentationScene::reset() { dials_ = Dials(); reseed(kDefaultSeed); time_ = 0.f; setMode(mode_); }
void SpatialFragmentationScene::shutdown() {
	active_ = false; didShutdown_ = true; renderer_.exit(); echoRenderer_.exit();
	instances_.clear();
}

std::vector<SceneModeDescriptor> SpatialFragmentationScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < modeCount(); ++i) modes.push_back({modeKey(i), modeTitle(i), true});
	return modes;
}

bool SpatialFragmentationScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	for (int i = 0; i < modeCount(); ++i) if (modeKey(i) == modeId) { if (i != mode_) setMode(i); return true; }
	return false;
}

bool SpatialFragmentationScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
