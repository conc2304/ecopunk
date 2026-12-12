#include "MorphogenicAtlasScene.h"
#include "ShredEngine.h" // shred::effectEligible: the same positive-eligibility rule Shred Reconstruction applies
#include "SharedEffectKnowledge.h"
#include "VideoEffectDefinition.h"

#include "GraphicPrimitives.h" // hud::DataBar, hud::TickRail, hud::GraphicBlock, hud::pickCollagePalette

#include "ofMain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using morpho::Leaf;
using morpho::ModeId;
using morpho::PanelKind;
using morpho::Phase;

namespace {
constexpr int kDetents = 11;
int detentOf(float n) { return std::clamp(int(std::lround(n * float(kDetents - 1))), 0, kDetents - 1); }
const char* env(const char* k) { return std::getenv(k); }
using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

SceneMetric identifierMetric(const std::string& id, const std::string& value) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Identifier; m.dataClass = HudDataClass::Literal; m.valueId = value; return m;
}
SceneMetric scalarMetric(const std::string& id, float v) {
	SceneMetric m; m.metricId = id; m.valueType = HudMetricValueType::Scalar; m.dataClass = HudDataClass::Literal; m.value = v; m.normalizedValue = std::clamp(v, 0.f, 1.f); return m;
}

ofColor withAlpha(ofColor c, float a) { c.a = uint8_t(std::clamp(a, 0.f, 1.f) * float(c.a)); return c; }

} // namespace

MorphogenicAtlasScene::MorphogenicAtlasScene(VideoPlaybackService& video) : video_(video) {}

void MorphogenicAtlasScene::setup(const SceneServices& services) {
	(void)services;
	if (const char* s = env("EXPERIENCE_RUNTIME_MORPHO_SEED")) seed_ = std::strtoull(s, nullptr, 10);
	profile_ = env("EXPERIENCE_RUNTIME_MORPHO_PROFILE") != nullptr;
	if (const char* d = env("EXPERIENCE_RUNTIME_MORPHO_CAPTURE_DIR")) captureDir_ = d;
	if (const char* e = env("EXPERIENCE_RUNTIME_MORPHO_CAPTURE_EVERY")) captureEvery_ = std::max(0.02f, float(std::atof(e)));
	if (const char* m = env("EXPERIENCE_RUNTIME_MORPHO_CAPTURE_MAX")) captureMax_ = std::max(1, std::atoi(m));
	engine_.configure(float(kNativeWidth), float(kNativeHeight), seed_);
	if (const char* m = env("EXPERIENCE_RUNTIME_MORPHO_METABOLISM")) engine_.setMetabolism(float(std::atof(m)));
	if (const char* c = env("EXPERIENCE_RUNTIME_MORPHO_COMPLEXITY")) engine_.setComplexity(float(std::atof(c)));
	if (const char* t = env("EXPERIENCE_RUNTIME_MORPHO_TIER")) engine_.setTier(std::strcmp(t, "aggressive") == 0 ? morpho::Tier::Aggressive : std::strcmp(t, "balanced") == 0 ? morpho::Tier::Balanced : morpho::Tier::Normal);
	if (const char* m = env("EXPERIENCE_RUNTIME_MORPHO_MODE"))
		for (int i = 0; i < morpho::kModeCount; ++i) if (std::strcmp(morpho::spec(ModeId(i)).key, m) == 0) engine_.setMode(ModeId(i));
	// Diagnostic: a registration test pattern (red = x, green = y, 80 px checks, one bright block top-left) in place of
	// video. Proves neutral reconstruction (no seams / flips / distortion) and fixed-UV stretch on any footage-free run.
	if (env("EXPERIENCE_RUNTIME_MORPHO_CHECKER")) {
		ofPixels px; px.allocate(kNativeWidth, kNativeHeight, OF_PIXELS_RGB);
		for (int y = 0; y < kNativeHeight; ++y) for (int x = 0; x < kNativeWidth; ++x) {
			const bool chk = ((x / 80) + (y / 80)) & 1;
			float r = float(x) / kNativeWidth, g = float(y) / kNativeHeight, b = 0.35f;
			if (x < 160 && y < 160) { r = 1; g = 0.9f; b = 0.1f; }
			const float k = chk ? 1.f : 0.55f;
			px.setColor(x, y, ofColor(uint8_t(255 * r * k), uint8_t(255 * g * k), uint8_t(255 * b * k)));
		}
		checker_.allocate(px); checker_.loadData(px); useChecker_ = true;
	}
	videoMesh_.setMode(OF_PRIMITIVE_TRIANGLES); solidMesh_.setMode(OF_PRIMITIVE_TRIANGLES); lineMesh_.setMode(OF_PRIMITIVE_TRIANGLES);
	videoMesh_.getVertices().reserve(size_t(morpho::kMaxLeaves) * 4); videoMesh_.getTexCoords().reserve(size_t(morpho::kMaxLeaves) * 4); videoMesh_.getIndices().reserve(size_t(morpho::kMaxLeaves) * 6);
	videoMesh_.getVertices().reserve(size_t(morpho::DeformMesh::kVertexBudget)); videoMesh_.getTexCoords().reserve(size_t(morpho::DeformMesh::kVertexBudget)); videoMesh_.getIndices().reserve(size_t(morpho::DeformMesh::kVertexBudget) * 6);
	lineMesh_.getVertices().reserve(size_t(morpho::DeformMesh::kVertexBudget)); lineMesh_.getColors().reserve(size_t(morpho::DeformMesh::kVertexBudget));
	solidMesh_.getVertices().reserve(size_t(morpho::kMaxLeaves) * 4); solidMesh_.getColors().reserve(size_t(morpho::kMaxLeaves) * 4);
	lineMesh_.getVertices().reserve(size_t(morpho::kMaxInternal) * 4); lineMesh_.getColors().reserve(size_t(morpho::kMaxInternal) * 4);
	if (!effects_.setup()) ofLogError("MorphogenicAtlas") << "VideoEffectService setup failed";
	buildCandidates();
	ensureEffect("desaturate");
	desatOk_ = instances_["desaturate"] != nullptr;
	for (const auto& id : candidates_) ensureEffect(id); // compile once at setup, never during playback
	candidates_.erase(std::remove_if(candidates_.begin(), candidates_.end(), [&](const std::string& id) { return instances_[id] == nullptr; }), candidates_.end());
	engine_.setMutationAvailable(!candidates_.empty());
	coverMesh_.setMode(OF_PRIMITIVE_TRIANGLES);
	didSetup_ = true; didShutdown_ = false;
}

void MorphogenicAtlasScene::activate() {
	if (!didSetup_ || didShutdown_) return;
	active_ = true; time_ = 0;
	engine_.hardReset(); // a fresh neutral, recognisable frame on every (re)activation; dials and mode persist
	lastMediaId_.clear(); meshLeaves_ = -1;
	refreshSnapshot();
}
void MorphogenicAtlasScene::deactivate() { active_ = false; }

void MorphogenicAtlasScene::update(float dt) {
	if (!active_) return;
	const auto t0 = Clock::now();
	time_ += dt;
	const VideoPlaybackStatus st = video_.status();
	const std::string mid = st.mediaId ? *st.mediaId : std::string();
	if (mid != lastMediaId_) lastMediaId_ = mid;
	const ofTexture* tex = useChecker_ ? &checker_ : video_.currentTexture();
	haveFrame_ = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	if (haveFrame_) engine_.setVideoSize(tex->getWidth(), tex->getHeight()); // no-op unless the media dimensions changed
lastDt_ = dt;
	engine_.update(dt);
	if (engine_.telemetryTick() || snap_.generation != engine_.generation() || snap_.topology != engine_.topologyVersion()) refreshSnapshot();
	if (profile_) accUpdate_ += msSince(t0);
}

// Geometry-derived overlay state, refreshed at the tier's telemetry rate (not per frame): label text, label
// visibility with hysteresis, areas for the allocation widget and the readout.
void MorphogenicAtlasScene::refreshSnapshot() {
	const int n = engine_.leafCount();
	const float A = float(kNativeWidth) * float(kNativeHeight);
	std::array<int, morpho::kMaxLeaves> order{};
	for (int i = 0; i < n; ++i) { order[size_t(i)] = i; snap_.areaFrac[size_t(i)] = engine_.leaf(i).dest.area() / A; }
	std::sort(order.begin(), order.begin() + n, [&](int a, int b) { return snap_.areaFrac[size_t(a)] > snap_.areaFrac[size_t(b)]; });
	for (int i = 0; i < n; ++i) snap_.byArea[size_t(i)] = order[size_t(i)];
	snap_.strain = engine_.telemetry().strain; snap_.dominance = engine_.telemetry().dominance;	snap_.generation = engine_.generation(); snap_.topology = engine_.topologyVersion();
	const int maxLabels = morpho::contentLevelCap(engine_.tier()) >= 3 ? (engine_.tier() == morpho::Tier::Normal ? 6 : 4) : 2;
	const ModeId mode = engine_.mode();
	const uint32_t focal = engine_.telemetry().focalId;
	int shown = 0;
	const auto prevShow = snap_.showLabel; // hysteresis reads last tick's visibility
	for (int i = 0; i < n; ++i) snap_.showLabel[size_t(i)] = false;
	auto consider = [&](int li) {
		if (shown >= maxLabels || snap_.showLabel[size_t(li)]) return;
		const Leaf& l = engine_.leaf(li);
		if (l.panel != PanelKind::None && mode == ModeId::Archive) return; // panels carry their own content
		const float minDim = std::min(l.dest.w, l.dest.h);
		const bool was = prevShow[size_t(li)];
		if (minDim < (was ? 52.f : 64.f)) return; // hysteresis: no flicker at the threshold
		char buf[40];
		const float pct = snap_.areaFrac[size_t(li)] * 100.f;
		if (mode == ModeId::Dislocation && l.srcCustom && l.dest.w >= 124.f) {
			const morpho::Rect s = l.src; // source offset from the cell's own position, percent of the canvas
			const int dx = int(std::lround(((s.x + s.w * 0.5f) - (l.dest.x + l.dest.w * 0.5f)) / float(kNativeWidth) * 100.f)), dy = int(std::lround(((s.y + s.h * 0.5f) - (l.dest.y + l.dest.h * 0.5f)) / float(kNativeHeight) * 100.f));
			std::snprintf(buf, sizeof(buf), "%s SRC %+d,%+d", l.label, dx, dy);
		}
		else if (mode == ModeId::Competition && l.id == focal && l.dest.w >= 150.f) std::snprintf(buf, sizeof(buf), "%s TERRITORY %.0f%%", l.label, pct);
		else if (l.dest.w >= 92.f) std::snprintf(buf, sizeof(buf), "%s %.1f%%", l.label, pct);
		else std::snprintf(buf, sizeof(buf), "%s", l.label);
		snap_.label[size_t(li)] = buf; snap_.showLabel[size_t(li)] = true; ++shown;
	};
	if (mode == ModeId::Competition && focal) for (int i = 0; i < n; ++i) if (engine_.leaf(i).id == focal) consider(i);
	// events first: remapped cells (Spatial Dislocation) are what is worth annotating
	if (mode == ModeId::Dislocation) for (int i = 0; i < n; ++i) if (engine_.leaf(i).srcCustom) consider(i);
	for (int k = 0; k < n; ++k) consider(order[size_t(k)]);
}

// Spatial Deformation: ONE indexed mesh for every cell. Positions are rewritten each frame; texture coordinates are the anchored mapping of the
// REFERENCE positions and only change when the video size / orientation / topology changes.
void MorphogenicAtlasScene::updateDeformMesh(const ofTexture* tex) {
	const morpho::DeformMesh& m = engine_.mesh();
	const int N = m.vertexCount();
	auto& V = videoMesh_.getVertices(); auto& T = videoMesh_.getTexCoords(); auto& I = videoMesh_.getIndices();
	const bool flip = tex && tex->getTextureData().bFlipTexture;
	bool uvs = !usedDeform_ || deformUv_ != m.uvVersion() || deformFlip_ != flip || (tex && (tex->getWidth() != deformTexW_ || tex->getHeight() != deformTexH_));
	if (!usedDeform_ || deformVer_ != m.version() || deformN_ != N) {
		V.resize(size_t(N)); T.resize(size_t(N));
		I.resize(size_t(m.triangleCount()) * 3); std::memcpy(I.data(), m.indices(), I.size() * sizeof(ofIndexType));
		deformVer_ = m.version(); deformN_ = N; uvs = true;
	}
	if (uvs) {
		for (int i = 0; i < N; ++i) { const float v = m.texV()[i]; T[size_t(i)] = tex ? tex->getCoordFromPercent(m.texU()[i], flip ? 1.f - v : v) : glm::vec2(m.texU()[i], v); }
		deformUv_ = m.uvVersion(); deformFlip_ = flip; if (tex) { deformTexW_ = tex->getWidth(); deformTexH_ = tex->getHeight(); }
	}
	const float* dx = m.destX(); const float* dy = m.destY(); const float* sh = m.shade();
	auto& C = videoMesh_.getColors(); C.resize(size_t(N));
	for (int i = 0; i < N; ++i) { V[size_t(i)] = {dx[i], dy[i], 0}; C[size_t(i)] = ofFloatColor(sh[i], sh[i], sh[i], 1.f); }
	usedDeform_ = true; meshLeaves_ = -1; // the rectangular path rebuilds its own index buffer when it next runs
}

// The shared boundaries of the deformation mesh, each drawn once as a thin quad along the DEFORMED polyline.
void MorphogenicAtlasScene::drawDeformLines() {
	const morpho::DeformMesh& m = engine_.mesh();
	lineMesh_.clear();
	const Look lk = look();
	const float alpha = 0.58f;
	const ofFloatColor c(withAlpha(lk.fg, alpha)), edge(withAlpha(lk.bg, alpha * 0.8f));
	const float hw = 0.95f;
	const float* dx = m.destX(); const float* dy = m.destY(); const uint32_t* S = m.segments();
	for (int k = 0; k < m.segmentCount(); ++k) {
		const uint32_t a = S[size_t(k) * 2], b = S[size_t(k) * 2 + 1];
		float tx = dx[b] - dx[a], ty = dy[b] - dy[a]; const float len = std::hypot(tx, ty); if (len < 1e-3f) continue;
		tx /= len; ty /= len; const float nx = -ty * hw, ny = tx * hw;
		const ofIndexType i0 = ofIndexType(lineMesh_.getNumVertices());
		lineMesh_.addVertex({dx[a] - nx, dy[a] - ny, 0}); lineMesh_.addVertex({dx[b] - nx, dy[b] - ny, 0}); lineMesh_.addVertex({dx[b] + nx, dy[b] + ny, 0}); lineMesh_.addVertex({dx[a] + nx, dy[a] + ny, 0});
		for (int q = 0; q < 4; ++q) lineMesh_.addColor(c);
		lineMesh_.addIndex(i0); lineMesh_.addIndex(i0 + 1); lineMesh_.addIndex(i0 + 2); lineMesh_.addIndex(i0); lineMesh_.addIndex(i0 + 2); lineMesh_.addIndex(i0 + 3);
		const ofIndexType i1 = i0 + 4;
		lineMesh_.addVertex({dx[a] + nx, dy[a] + ny, 0}); lineMesh_.addVertex({dx[b] + nx, dy[b] + ny, 0}); lineMesh_.addVertex({dx[b] + nx * 2.6f, dy[b] + ny * 2.6f, 0}); lineMesh_.addVertex({dx[a] + nx * 2.6f, dy[a] + ny * 2.6f, 0});
		for (int q = 0; q < 4; ++q) lineMesh_.addColor(edge);
		lineMesh_.addIndex(i1); lineMesh_.addIndex(i1 + 1); lineMesh_.addIndex(i1 + 2); lineMesh_.addIndex(i1); lineMesh_.addIndex(i1 + 2); lineMesh_.addIndex(i1 + 3);
	}
	if (lineMesh_.getNumVertices()) { lineMesh_.draw(); ++batches_; }
	lineMesh_.clear();
}

void MorphogenicAtlasScene::updateVideoMesh(const ofTexture* tex) {
	if (engine_.meshActive()) { updateDeformMesh(tex); return; }
	if (usedDeform_) videoMesh_.getColors().clear();
	usedDeform_ = false;
	const int n = engine_.leafCount();
	auto& V = videoMesh_.getVertices(); auto& T = videoMesh_.getTexCoords();
	if (n != meshLeaves_) {
		V.resize(size_t(n) * 4); T.resize(size_t(n) * 4);
		auto& I = videoMesh_.getIndices(); I.resize(size_t(n) * 6);
		for (int i = 0; i < n; ++i) { const ofIndexType b = ofIndexType(i * 4); const size_t o = size_t(i) * 6; I[o] = b; I[o + 1] = b + 1; I[o + 2] = b + 2; I[o + 3] = b; I[o + 4] = b + 2; I[o + 5] = b + 3; }
		meshLeaves_ = n;
	}
	const bool flip = tex && tex->getTextureData().bFlipTexture; // explicit Y orientation: engine v = 0 is the TOP of the picture
	auto coord = [&](float u, float v) { return tex ? tex->getCoordFromPercent(u, flip ? 1.f - v : v) : glm::vec2(u, v); };
	for (int i = 0; i < n; ++i) {
		const Leaf& l = engine_.leaf(i); const morpho::Rect& r = l.dest; const morpho::UV& uv = l.effective; const size_t b = size_t(i) * 4;
		V[b] = {r.x, r.y, 0}; V[b + 1] = {r.right(), r.y, 0}; V[b + 2] = {r.right(), r.bottom(), 0}; V[b + 3] = {r.x, r.bottom(), 0};
		T[b] = coord(uv.u0, uv.v0); T[b + 1] = coord(uv.u1, uv.v0); T[b + 2] = coord(uv.u1, uv.v1); T[b + 3] = coord(uv.u0, uv.v1);
	}
}

// Spatial Dislocation: a leaf whose source jumps far crossfades IN PLACE: the incoming source is drawn over the base quad with
// vertex alpha = mix. Same texture, one extra draw only while a fade is active (no FBO, no copy), bounded by the tier.
void MorphogenicAtlasScene::drawFades(const ofTexture* tex) {
	int count = 0;
	for (int i = 0; i < engine_.leafCount(); ++i) if (engine_.leaf(i).fading && engine_.leaf(i).mix > 0.002f) ++count;
	if (count == 0) return;
	const bool flip = tex->getTextureData().bFlipTexture;
	auto coord = [&](float u, float v) { return tex->getCoordFromPercent(u, flip ? 1.f - v : v); };
	fadeMesh_.clear();
	for (int i = 0; i < engine_.leafCount(); ++i) {
		const Leaf& l = engine_.leaf(i);
		if (!l.fading || l.mix <= 0.002f) continue;
		const morpho::Rect& r = l.dest; const morpho::UV& uv = l.effectiveB; const ofIndexType b = ofIndexType(fadeMesh_.getNumVertices());
		fadeMesh_.addVertex({r.x, r.y, 0}); fadeMesh_.addVertex({r.right(), r.y, 0}); fadeMesh_.addVertex({r.right(), r.bottom(), 0}); fadeMesh_.addVertex({r.x, r.bottom(), 0});
		fadeMesh_.addTexCoord(coord(uv.u0, uv.v0)); fadeMesh_.addTexCoord(coord(uv.u1, uv.v0)); fadeMesh_.addTexCoord(coord(uv.u1, uv.v1)); fadeMesh_.addTexCoord(coord(uv.u0, uv.v1));
		for (int k = 0; k < 4; ++k) fadeMesh_.addColor(ofFloatColor(1.f, 1.f, 1.f, l.mix));
		fadeMesh_.addIndex(b); fadeMesh_.addIndex(b + 1); fadeMesh_.addIndex(b + 2); fadeMesh_.addIndex(b); fadeMesh_.addIndex(b + 2); fadeMesh_.addIndex(b + 3);
	}
	ofEnableAlphaBlending(); ofSetColor(255);
	tex->bind(); fadeMesh_.draw(); tex->unbind(); ++batches_;
	ofDisableAlphaBlending();
}

// Curated chromatic candidates (canonical ids only). Eligibility is POSITIVE: single-pass shader, safeForAutomaticSelection and not piSafe == false.
void MorphogenicAtlasScene::buildCandidates() {
	static const char* kCurated[] = {"recolor", "heatmap_recolor", "hue_rotate", "channelshift", "solarize", "invert", "bioluminescence", "chromatic_aberration", "threshold", "dither"};
	candidates_.clear();
	for (const char* id : kCurated) {
		const auto* d = effects_.getDefinition(id);
		if (!d) continue;
		const auto fx = effects_.knowledgeBase().loadEffectLevelKnowledge(id);
		const int piState = !fx || !fx->piSafe.has_value() ? -1 : (*fx->piSafe ? 1 : 0);
		if (!shred::effectEligible(d->kind == videoeffects::VideoEffectKind::SinglePassShader, d->capabilities.safeForAutomaticSelection, piState, false)) continue;
		candidates_.push_back(id);
	}
}

void MorphogenicAtlasScene::ensureEffect(const std::string& id) {
	if (id.empty() || instances_.count(id)) return;
	auto inst = effects_.createInstance(id);
	if (inst && inst->isReady()) instances_[id] = std::move(inst);
	else { instances_[id] = nullptr; ofLogError("MorphogenicAtlas") << "effect '" << id << "' unavailable"; }
}

// A slot that becomes active gets a (seeded) canonical effect and the settings the shared selector chooses for it; the two slots never share an id.
void MorphogenicAtlasScene::refreshSlotEffects() {
	if (candidates_.empty()) return;
	for (int s = 0; s < 2; ++s) {
		const uint32_t ep = engine_.slotEpoch(s);
		if (ep == slotEpochSeen_[size_t(s)] || !engine_.slotActive(s)) continue;
		slotEpochSeen_[size_t(s)] = ep;
		const std::string other = engine_.slotActive(1 - s) ? slotEffect_[size_t(1 - s)] : std::string();
		std::string pick;
		for (size_t k = 0; k < candidates_.size() && pick.empty(); ++k) {
			const std::string& c = candidates_[(size_t(seed_) + size_t(7919u * ++choices_)) % candidates_.size()];
			if (c != other || candidates_.size() == 1) pick = c;
		}
		if (pick.empty()) pick = candidates_[0] == other && candidates_.size() > 1 ? candidates_[1] : candidates_[0];
		slotEffect_[size_t(s)] = pick;
		slotParams_[size_t(s)] = {};
		if (const auto* def = effects_.getDefinition(pick)) {
			videoeffects::SettingsRequest request; request.randomWithoutWhitelist = false; request.piTarget = false; request.seed = uint32_t(seed_ + 104729u * choices_);
			slotParams_[size_t(s)] = videoeffects::chooseEffectSettings(*def, effects_.knowledgeBase(), request).params;
		}
	}
}

// Chromatic Mutation: each mutating cell renders its slot's canonical effect DIRECTLY into the cell's destination rectangle from the
// cell's own source sub-rectangle (no FBO, no copy, no readback, never samples a bound output). The effect is drawn opaque; a fade is
// the untreated video drawn back over it with alpha (1 - strength), all cells batched in one mesh. Desaturation (the default look) uses the
// canonical `desaturate` the same way and is not part of the mutation budget.
void MorphogenicAtlasScene::drawMutations(const ofTexture* tex) {
	bool any = false;
	for (int i = 0; i < engine_.leafCount() && !any; ++i) any = engine_.leaf(i).mutSlot >= 0 || engine_.leaf(i).desat > 0.004f;
	if (!any) return;
	refreshSlotEffects();
	const float tw = tex->getWidth(), th = tex->getHeight();
	const bool flip = tex->getTextureData().bFlipTexture;
	auto raw = [&](const morpho::UV& uv) { // source sub-rectangle in raw texture pixels (picture v = 0 is the top)
		const float v0 = flip ? 1.f - uv.v1 : uv.v0, v1 = flip ? 1.f - uv.v0 : uv.v1;
		return ofRectangle(uv.u0 * tw, v0 * th, (uv.u1 - uv.u0) * tw, (v1 - v0) * th);
	};
	auto coord = [&](float u, float v) { return tex->getCoordFromPercent(u, flip ? 1.f - v : v); };
	coverMesh_.clear();
	ofDisableAlphaBlending(); ofSetColor(255);
	static videoeffects::VideoEffectParameters desatParams; desatParams.set("alpha", 1.0f);
	for (int i = 0; i < engine_.leafCount(); ++i) {
		const Leaf& l = engine_.leaf(i);
		const bool mutating = l.mutSlot >= 0 && !slotEffect_[size_t(l.mutSlot)].empty();
		const bool desat = !mutating && l.mutSlot < 0 && l.desat > 0.004f && desatOk_;
		if (!mutating && !desat) continue;
		auto it = instances_.find(mutating ? slotEffect_[size_t(l.mutSlot)] : std::string("desaturate"));
		if (it == instances_.end() || !it->second) continue;
		const videoeffects::VideoEffectParameters& params = mutating ? slotParams_[size_t(l.mutSlot)] : desatParams;
		videoeffects::VideoEffectContext ctx;
		ctx.sourceTexture = tex; ctx.destinationRect = ofRectangle(l.dest.x, l.dest.y, l.dest.w, l.dest.h); ctx.sourceRect = raw(l.effective);
		ctx.time = time_; ctx.deltaTime = lastDt_; ctx.alpha = 1.f;
		it->second->update(ctx, params); it->second->render(ctx, params); ++batches_;
		const float cover = 1.f - (mutating ? l.mut : l.desat);
		if (cover > 0.003f) {
			const morpho::Rect& r = l.dest; const morpho::UV& uv = l.effective; const ofIndexType b = ofIndexType(coverMesh_.getNumVertices());
			coverMesh_.addVertex({r.x, r.y, 0}); coverMesh_.addVertex({r.right(), r.y, 0}); coverMesh_.addVertex({r.right(), r.bottom(), 0}); coverMesh_.addVertex({r.x, r.bottom(), 0});
			coverMesh_.addTexCoord(coord(uv.u0, uv.v0)); coverMesh_.addTexCoord(coord(uv.u1, uv.v0)); coverMesh_.addTexCoord(coord(uv.u1, uv.v1)); coverMesh_.addTexCoord(coord(uv.u0, uv.v1));
			for (int k = 0; k < 4; ++k) coverMesh_.addColor(ofFloatColor(1.f, 1.f, 1.f, cover));
			coverMesh_.addIndex(b); coverMesh_.addIndex(b + 1); coverMesh_.addIndex(b + 2); coverMesh_.addIndex(b); coverMesh_.addIndex(b + 2); coverMesh_.addIndex(b + 3);
		}
	}
	if (coverMesh_.getNumVertices()) { ofEnableAlphaBlending(); ofSetColor(255); tex->bind(); coverMesh_.draw(); tex->unbind(); ++batches_; ofDisableAlphaBlending(); }
}

std::optional<videoeffects::EffectActivityStatus> MorphogenicAtlasScene::currentEffectActivitySnapshot() const {
	if (!didSetup_ || didShutdown_) return std::nullopt;
	videoeffects::EffectActivityStatus st;
	if (!desatOk_ || candidates_.empty()) { st.health = videoeffects::EffectHealth::Degraded; st.messageId = "effect.shader_unavailable"; }
	static const char* ids[2] = {"slot_a", "slot_b"};
	for (int s = 0; s < 2; ++s) {
		if (!engine_.slotActive(s) || slotEffect_[size_t(s)].empty()) continue;
		float strength = 0; int n = 0; bool trans = false;
		for (int i = 0; i < engine_.leafCount(); ++i) { const Leaf& l = engine_.leaf(i); if (l.mutSlot != s) continue; strength += l.mut; ++n; trans = trans || l.mutState == morpho::MutState::Emerging || l.mutState == morpho::MutState::Receding; }
		videoeffects::EffectActivitySlot slot;
		slot.slotId = ids[s]; slot.effectId = slotEffect_[size_t(s)];
		const auto* d = effects_.getDefinition(slot.effectId); slot.displayName = d ? d->displayName : slot.effectId;
		slot.phase = trans ? videoeffects::EvolutionPhase::Transitioning : videoeffects::EvolutionPhase::Holding;
		slot.transitionProgress01 = n ? strength / float(n) : 1.f;
		slot.prominence = 1.0f; // constant: coverage / intensity stay in scene telemetry
		st.slots.push_back(slot);
	}
	return st;
}

MorphogenicAtlasScene::Look MorphogenicAtlasScene::look() const {
	Look k;
	if (themed_) { // current HUD theme
		k.fg = thPrimary_; k.p1 = thAccent_; k.p2 = thSecondary_; k.bg = thSurface_; k.solidA = thAccent_; k.solidB = thSecondary_;
	} else { // curated fallback before the runtime has pushed a theme
		const hud::HudCollagePalette& pal = hud::pickCollagePalette(uint32_t(engine_.seed() ^ (engine_.seed() >> 32)));
		k.fg = pal.resolve(hud::PaletteToken::Light); k.p1 = pal.resolve(hud::PaletteToken::Primary); k.p2 = pal.resolve(hud::PaletteToken::Secondary);
		k.bg = pal.resolve(hud::PaletteToken::Dark); k.solidA = k.p1; k.solidB = k.p2;
	}
	k.fg.a = k.p1.a = k.p2.a = k.bg.a = k.solidA.a = k.solidB.a = 255;
	return k;
}

void MorphogenicAtlasScene::drawPanels() {
	if (engine_.mode() != ModeId::Archive || engine_.panelAlpha() < 0.01f) return;
	const Look lk = look();
	solidMesh_.clear();
	const float a = engine_.panelAlpha();
	for (int i = 0; i < engine_.leafCount(); ++i) {
		const Leaf& l = engine_.leaf(i);
		if (l.panel == PanelKind::None || l.level < 1) continue;
		const bool widget = l.panel >= PanelKind::Allocation && l.level >= 2;
		const ofFloatColor c = widget ? ofFloatColor(withAlpha(lk.bg, 0.9f * a)) : ofFloatColor(withAlpha(l.paletteToken == 2 ? lk.solidB : lk.solidA, 0.82f * a));
		const morpho::Rect& r = l.dest; const ofIndexType b = ofIndexType(solidMesh_.getNumVertices());
		solidMesh_.addVertex({r.x, r.y, 0}); solidMesh_.addVertex({r.right(), r.y, 0}); solidMesh_.addVertex({r.right(), r.bottom(), 0}); solidMesh_.addVertex({r.x, r.bottom(), 0});
		for (int k = 0; k < 4; ++k) solidMesh_.addColor(c);
		solidMesh_.addIndex(b); solidMesh_.addIndex(b + 1); solidMesh_.addIndex(b + 2); solidMesh_.addIndex(b); solidMesh_.addIndex(b + 2); solidMesh_.addIndex(b + 3);
	}
	if (solidMesh_.getNumVertices()) { solidMesh_.draw(); ++batches_; }
	solidMesh_.clear();
}

// One quad per internal node: a shared boundary is drawn once (no bright double edges).
void MorphogenicAtlasScene::drawLines() {
	if (engine_.meshActive()) { drawDeformLines(); return; }
	lineMesh_.clear();
	const float alpha = engine_.mode() == ModeId::Competition ? 0.30f : 0.22f;
	const Look lk = look(); // theme primary for the line, theme surface for its shadow edge
	const ofFloatColor c(withAlpha(lk.fg, alpha)), edge(withAlpha(lk.bg, alpha * 0.9f));
	const float hw = 0.55f;
	auto quad = [&](float x0, float y0, float x1, float y1, const ofFloatColor& col) {
		const ofIndexType b = ofIndexType(lineMesh_.getNumVertices());
		lineMesh_.addVertex({x0, y0, 0}); lineMesh_.addVertex({x1, y0, 0}); lineMesh_.addVertex({x1, y1, 0}); lineMesh_.addVertex({x0, y1, 0});
		for (int k = 0; k < 4; ++k) lineMesh_.addColor(col);
		lineMesh_.addIndex(b); lineMesh_.addIndex(b + 1); lineMesh_.addIndex(b + 2); lineMesh_.addIndex(b); lineMesh_.addIndex(b + 2); lineMesh_.addIndex(b + 3);
	};
	for (int k = 0; k < engine_.internalCount(); ++k) {
		const auto s = engine_.seam(k);
		if (s.alpha < 0.01f) continue; // a seam being born / merged fades in or out
		ofFloatColor cc = c, ee = edge; cc.a *= s.alpha; ee.a *= s.alpha;
		const float w = hw * s.weight;
		if (s.weight > 1.f) { cc = ofFloatColor(withAlpha(lk.p1, 0.62f)); cc.a *= s.alpha; } // Tectonic Strain: plate interfaces are drawn heavier, in the accent role
		else if (s.weight < 1.f) { cc.a *= 0.7f; ee.a *= 0.7f; }
		if (s.x0 == s.x1) { quad(s.x0 - w, s.y0, s.x0 + w, s.y1, cc); quad(s.x0 + w, s.y0, s.x0 + w + 1.f, s.y1, ee); }
		else { quad(s.x0, s.y0 - w, s.x1, s.y0 + w, cc); quad(s.x0, s.y0 + w, s.x1, s.y0 + w + 1.f, ee); }
	}
	lineMesh_.draw(); ++batches_;
	lineMesh_.clear();
}

void MorphogenicAtlasScene::drawLabels() {
	const float a = engine_.mode() == ModeId::Archive ? 0.7f : 0.62f;
	const Look lk = look();
	for (int i = 0; i < engine_.leafCount(); ++i) {
		if (!snap_.showLabel[size_t(i)]) continue;
		const std::string& s = snap_.label[size_t(i)];
		const morpho::Rect& r = engine_.leaf(i).dest;
		if (float(s.size()) * 8.f + 10.f > r.w) continue; // never clip text: the cell is too narrow right now
		ofSetColor(withAlpha(lk.bg, 0.63f * a)); ofDrawBitmapString(s, r.x + 7.f, r.y + 15.f);
		ofSetColor(withAlpha(lk.fg, 0.92f * a)); ofDrawBitmapString(s, r.x + 6.f, r.y + 14.f);
		++batches_;
	}
}

// Specimen Archive widgets: contained in their cell (inset, never clipped mid-glyph), built from the existing hud::
// graphics primitives. Every figure drawn is live geometry (leaf area / strain history) — no invented data.
void MorphogenicAtlasScene::drawWidget(int li) {
	const Leaf& l = engine_.leaf(li);
	const float pa = engine_.panelAlpha();
	if (pa < 0.02f || l.level < 2 || !engine_.widgetVisible(l)) return;
	const Look lk = look();
	const ofColor fg = lk.fg, p1 = lk.p1, p2 = lk.p2;
	const bool full = l.level >= 3;
	const float pad = 6.f;
	const ofRectangle box(l.dest.x + pad, l.dest.y + pad, std::max(0.f, l.dest.w - 2 * pad), std::max(0.f, l.dest.h - 2 * pad));
	if (box.width < 20.f || box.height < 14.f) return;
	hud::GraphicBlockStyle border; border.fill = ofColor(0, 0); border.border = true; border.borderColor = withAlpha(fg, 0.35f); border.alpha = pa;
	hud::GraphicBlock::draw(ofRectangle(box.x - 2, box.y - 2, box.width + 4, box.height + 4), border);
	float y = box.y;
	auto text = [&](const std::string& s, float x, float yy, float alpha) {
		if (float(s.size()) * 8.f > box.getRight() - x) return; // no clipping: skip rather than overflow
		ofSetColor(withAlpha(fg, alpha * pa)); ofDrawBitmapString(s, x, yy); ++batches_;
	};
	switch (l.panel) {
		case PanelKind::Allocation: { // territorial allocation: each leaf's share of the canvas, largest first
			if (full) { text("TERRITORY", box.x, y + 10.f, 0.85f); y += 16.f; }
			const int rows = std::min(engine_.leafCount(), std::min(8, int((box.getBottom() - y) / (full ? 12.f : 9.f))));
			const float top = snap_.areaFrac[size_t(snap_.byArea[0])], lbl = full ? 30.f : 0.f;
			for (int k = 0; k < rows; ++k) {
				const int idx = snap_.byArea[size_t(k)]; const float ry = y + float(k) * (full ? 12.f : 9.f);
				if (full) { char b[8]; std::snprintf(b, sizeof(b), "%s", engine_.leaf(idx).label); text(b, box.x, ry + 8.f, 0.7f); }
				hud::DataBarStyle st; st.value = top > 0 ? snap_.areaFrac[size_t(idx)] / top : 0.f; st.fill = p1; st.track = fg; st.trackAlpha = 0.14f; st.alpha = pa;
				hud::DataBar::draw(ofRectangle(box.x + lbl, ry, box.width - lbl, full ? 7.f : 5.f), st); ++batches_;
			}
			break;
		}
		case PanelKind::Strain: { // spatial-strain history (bar history), refreshed at telemetry rate
			char b[24]; std::snprintf(b, sizeof(b), "STRAIN %.2f", snap_.strain);
			if (full) { text(b, box.x, y + 10.f, 0.85f); y += 16.f; }
			const float h = box.getBottom() - y, step = 3.f;
			const int cols = std::min(engine_.historyCount(), std::min(morpho::kHistory, int(box.width / step)));
			for (int k = 0; k < cols; ++k) {
				hud::DataBarStyle st; st.vertical = true; st.value = std::clamp(engine_.history(engine_.historyCount() - cols + k) * 2.4f, 0.f, 1.f); st.fill = p2; st.track = fg; st.trackAlpha = 0.10f; st.alpha = pa;
				hud::DataBar::draw(ofRectangle(box.x + float(k) * step, y, 2.f, h), st);
			}
			++batches_;
			break;
		}
		case PanelKind::Growth: { // growth activity (time-normalised area reallocation) as a short trace
			if (full) { char b[24]; std::snprintf(b, sizeof(b), "GROWTH %.2f", engine_.telemetry().growth); text(b, box.x, y + 10.f, 0.85f); y += 16.f; }
			const int n = std::min(engine_.historyCount(), morpho::kHistory);
			const float h = box.getBottom() - y;
			if (n >= 2 && h > 8.f) {
				hud::DataBarStyle base; base.value = 1.f; base.fill = fg; base.track = fg; base.trackAlpha = 0.12f; base.alpha = 0.f;
				hud::DataBar::draw(ofRectangle(box.x, box.getBottom() - 1.f, box.width, 1.f), base);
				ofSetColor(withAlpha(p1, pa)); ofSetLineWidth(1.5f);
				for (int k = 1; k < n; ++k) {
					const float x0 = box.x + box.width * float(k - 1) / float(n - 1), x1 = box.x + box.width * float(k) / float(n - 1);
					ofDrawLine(x0, box.getBottom() - h * std::clamp(engine_.historyGrowth(k - 1) * 1.2f, 0.f, 1.f), x1, box.getBottom() - h * std::clamp(engine_.historyGrowth(k) * 1.2f, 0.f, 1.f));
				}
				ofSetLineWidth(1.f); ++batches_;
			}
			break;
		}
		case PanelKind::Readout: { // largest territory: identifier, area and aspect, with a tick scale for its share
			const int idx = snap_.byArea[0]; const Leaf& d = engine_.leaf(idx);
			char b[48];
			if (full) {
				std::snprintf(b, sizeof(b), "%s  AREA %.1f%%", d.label, snap_.areaFrac[size_t(idx)] * 100.f); text(b, box.x, y + 10.f, 0.9f);
				std::snprintf(b, sizeof(b), "ASPECT %.2f", d.dest.w / std::max(1.f, d.dest.h)); text(b, box.x, y + 24.f, 0.7f);
				y += 30.f;
			} else { std::snprintf(b, sizeof(b), "%s %.0f%%", d.label, snap_.areaFrac[size_t(idx)] * 100.f); text(b, box.x, y + 10.f, 0.85f); y += 14.f; }
			hud::TickRailStyle tr; tr.color = fg; tr.alpha = 0.7f * pa; tr.minorSpacing = 6.f; tr.majorEvery = 5; tr.minorLength = 4.f; tr.majorLength = 8.f; tr.endCaps = false;
			if (box.getBottom() - y > 10.f) {
				hud::TickRail::draw(ofRectangle(box.x, y, box.width, 10.f), tr);
				const float mx = box.x + box.width * std::clamp(snap_.areaFrac[size_t(idx)] / 0.6f, 0.f, 1.f);
				ofSetColor(withAlpha(p1, pa)); ofDrawRectangle(mx - 1.f, y - 1.f, 3.f, 12.f); batches_ += 2;
			}
			break;
		}
		default: break;
	}
}

void MorphogenicAtlasScene::drawToCurrentTarget() {
	if (!didSetup_ || didShutdown_) return;
	const auto t0 = Clock::now();
	batches_ = 0;
	const ofTexture* tex = useChecker_ ? &checker_ : video_.currentTexture();
	const bool ok = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
	ofDisableAlphaBlending(); ofSetColor(0); ofDrawRectangle(0, 0, kNativeWidth, kNativeHeight); // opaque base: a missing frame never shows stale pixels
	const auto t1 = Clock::now();
	if (ok) {
		updateVideoMesh(tex);
		ofSetColor(255);
		tex->bind(); videoMesh_.draw(); tex->unbind(); ++batches_; // ONE draw call, shared texture bound once
drawFades(tex);
		drawMutations(tex);
	}
	const double meshMs = profile_ ? msSince(t1) : 0.0;
	const auto t2 = Clock::now();
	ofEnableAlphaBlending();
	drawPanels();
	drawLines();
	if (engine_.mode() == ModeId::Archive) for (int i = 0; i < engine_.leafCount(); ++i) if (engine_.leaf(i).panel >= PanelKind::Allocation) drawWidget(i);
	drawLabels();
	ofDisableAlphaBlending(); ofSetColor(255);
	if (profile_) {
		accMesh_ += meshMs; accOverlay_ += msSince(t2); accDraw_ += msSince(t0); ++accFrames_; accClock_ += ofGetLastFrameTime(); if (frameN_ < int(frameMs_.size())) frameMs_[size_t(frameN_++)] = ofGetLastFrameTime() * 1000.f;
		if (accClock_ >= 10.f && accFrames_ > 0) {
			const double f = double(accFrames_);
			std::sort(frameMs_.begin(), frameMs_.begin() + frameN_);
			double sum = 0; for (int i = 0; i < frameN_; ++i) sum += double(frameMs_[size_t(i)]);
			const float p95 = frameN_ ? frameMs_[size_t(std::min(frameN_ - 1, int(frameN_ * 0.95f)))] : 0.f, mx = frameN_ ? frameMs_[size_t(frameN_ - 1)] : 0.f;
			ofLogNotice("MorphogenicAtlas") << "frame time ms (app, " << frameN_ << " frames): avg=" << (frameN_ ? sum / frameN_ : 0.0) << " p95=" << p95 << " max=" << mx;
			frameN_ = 0;
			ofLogNotice("MorphogenicAtlas") << "profile mode=" << morpho::spec(engine_.mode()).key << " tier=" << morpho::tierId(engine_.tier()) << " leaves=" << engine_.leafCount()
				<< " batches=" << batches_ << " avg ms/frame: update=" << accUpdate_ / f << " videoMesh+draw=" << accMesh_ / f << " overlay=" << accOverlay_ / f << " draw(total)=" << accDraw_ / f
				<< " | meshBytes=" << (videoMesh_.getVertices().capacity() * sizeof(glm::vec3) + videoMesh_.getTexCoords().capacity() * sizeof(glm::vec2) + videoMesh_.getIndices().capacity() * sizeof(ofIndexType))
				<< " fbos=0 textureCopies=0 readbacks=" << (captureDir_.empty() ? "0" : "dev-capture-on");
			accUpdate_ = accMesh_ = accOverlay_ = accDraw_ = 0; accFrames_ = 0; accClock_ = 0;
		}
	}
	if (!captureDir_.empty() && captureCount_ < captureMax_) {
		captureClock_ += ofGetLastFrameTime();
		if (captureClock_ >= captureEvery_) {
			captureClock_ = 0;
			ofImage img; img.grabScreen(0, 0, kNativeWidth, kNativeHeight); img.mirror(true, false); // glReadPixels inside an FBO is bottom-up
			char name[160]; std::snprintf(name, sizeof(name), "%s/%s_%04d.png", captureDir_.c_str(), morpho::spec(engine_.mode()).key, captureCount_++);
			img.save(name);
		}
	}
}

// The territories at their real positions: brightness = area share; the focal leaf is outlined in the accent role.
const std::string& MorphogenicAtlasScene::territoryMap() const {
	if (territoryAt_ >= 0.f && time_ >= territoryAt_ && time_ - territoryAt_ < 1.f / 15.f) return territory_.str();
	territoryAt_ = time_;
	const auto& t = engine_.telemetry();
	char l1[40], l2[40];
	std::snprintf(l1, sizeof(l1), "%s", (t.m.sub && *t.m.sub) ? t.m.sub : morpho::phaseName(t.phase));
	if (engine_.mode() == ModeId::Lens) std::snprintf(l2, sizeof(l2), "GROWTH FIELD %.1fX", 1.f + t.m.lensS);
	else if (engine_.mode() == ModeId::Tectonic) std::snprintf(l2, sizeof(l2), "%d PLATES P%d%%", t.m.plates, int(std::lround(t.m.pressure * 100.f)));
	else std::snprintf(l2, sizeof(l2), "%d CELLS DOM %d%%", t.leaves, int(std::lround(t.dominance * 100.f)));
	territory_.begin(l1, l2);
	const float H = float(kNativeHeight);
	for (int i = 0; i < engine_.leafCount(); ++i) {
		const Leaf& l = engine_.leaf(i); const morpho::Rect& r = l.dest;
		const float x0 = r.x / H, y0 = r.y / H, x1 = r.right() / H, y1 = r.bottom() / H;
		if (l.id == t.focalId && t.focalId) territory_.box('O', symbio::Schematic::Accent, 1.f, x0, y0, x1, y1);
		else territory_.box('F', symbio::Schematic::Primary, 0.2f + 0.7f * std::clamp(r.area() / (float(kNativeWidth) * H) * 4.f, 0.f, 1.f), x0, y0, x1, y1);
	}
	return territory_.str();
}

std::string MorphogenicAtlasScene::modeText() const { return morpho::spec(engine_.mode()).title; }

SceneHudStatus MorphogenicAtlasScene::hudStatus() const {
	SceneHudStatus status; status.schemaVersion = 1; status.sceneId = kSceneId; status.displayName = displayName();
	if (didShutdown_) { status.health = SceneHealth::Failed; status.message = std::string("shut down"); }
	else if (!didSetup_ || !active_) status.health = SceneHealth::Loading;
	else if (!haveFrame_) { status.health = SceneHealth::Degraded; status.message = std::string("No video frame"); }
	else status.health = SceneHealth::Ready;
	{ VideoPlaybackStatus vs = video_.status(); if (vs.fallbackDisplayTitle) status.mediaName = vs.fallbackDisplayTitle; else if (vs.titleId) status.mediaName = vs.titleId; }
	if (didSetup_ && !didShutdown_) {
		SceneModeStatus mode; mode.modeId = morpho::spec(engine_.mode()).key; mode.displayName = modeText(); mode.index = int(engine_.mode()); mode.count = morpho::kModeCount;
		status.mode = mode; status.modeName = mode.displayName;
	}
	if (didSetup_ && active_ && !didShutdown_) {
		const auto& t = engine_.telemetry();
		SceneSemanticData data; data.state.primaryStateId = "scene.morpho.state.online"; data.timing.activeSeconds = time_;
		char b[32];
		const char* labels[2] = {"METABOL", "COMPLEX"}; const float vals[2] = {engine_.metabolism(), engine_.complexity()};
		for (int d = 0; d < 2; ++d) {
			const std::string k = "scene.morpho.metric.c" + std::to_string(d) + "_";
			data.metrics.push_back(identifierMetric(k + "label", labels[d]));
			if (d == 0) std::snprintf(b, sizeof(b), "%.2fx", engine_.speed()); else std::snprintf(b, sizeof(b), "%d CELLS", engine_.desiredLeaves());
			data.metrics.push_back(identifierMetric(k + "value", b));
			data.metrics.push_back(identifierMetric(k + "pos", std::to_string(detentOf(vals[d]) + 1) + "/" + std::to_string(kDetents)));
		}
		data.metrics.push_back(identifierMetric("scene.morpho.metric.mode", morpho::spec(engine_.mode()).key));
		data.metrics.push_back(identifierMetric("scene.morpho.metric.phase", morpho::phaseName(t.phase)));
		data.metrics.push_back(identifierMetric("scene.morpho.metric.tier", morpho::tierId(engine_.tier())));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.cells", float(t.leaves)));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.dominance", t.dominance));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.strain", t.strain));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.growth", t.growth));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.alignment", t.visualAlignment));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.fragmentation", t.fragmentation));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.births", float(t.births)));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.merges", float(t.merges)));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.displacement", t.displacement));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.registered_area", t.registeredArea));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.dislocated", float(t.dislocated)));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.mutated_area", t.mutatedArea));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.mutated_cells", float(t.affectedCells)));
		data.metrics.push_back(scalarMetric("scene.morpho.metric.active_effects", float(t.activeEffects)));
		data.metrics.push_back(identifierMetric("scene.morpho.metric.mutation_state", morpho::mutStateName(t.mutState)));
		{ // Spatial Deformation readouts (geometry-derived, normalised; definitions in MorphogenicMesh.h / MorphogenicEngine.h)
			const morpho::ModeTel& m = t.m;
			data.metrics.push_back(scalarMetric("scene.morpho.metric.shear", m.stretch));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.area_strain", m.areaStrain));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.deform_activity", m.activity));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.curvature", m.curvature));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.expansion_balance", m.balance));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.peak_expansion", std::clamp((m.peakExpansion - 1.f) / 5.f, 0.f, 1.f)));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.lens_x", m.lensX)); data.metrics.push_back(scalarMetric("scene.morpho.metric.lens_y", m.lensY));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.lens_radius", m.lensR)); data.metrics.push_back(scalarMetric("scene.morpho.metric.lens_strength", m.lensS));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.directional", m.directional));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.aspect_max", std::clamp(std::log(std::max(1.f, m.aspectMax)) / std::log(24.f), 0.f, 1.f)));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.wave_progress", m.wave));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.plates", float(m.plates)));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.pressure", m.pressure));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.interface_compression", m.interfaceCompression));
			data.metrics.push_back(scalarMetric("scene.morpho.metric.fault_coverage", m.faultCoverage));
			data.metrics.push_back(identifierMetric("scene.morpho.metric.sub_phase", (m.sub && *m.sub) ? m.sub : morpho::phaseName(t.phase)));
		}
		data.metrics.push_back(identifierMetric("scene.morpho.metric.schematic", territoryMap()));
		status.activeItemCount = t.leaves;
		status.progress = t.phaseProgress;
		status.motionEnergy = t.growth;
		status.semantic = data;
	}
	status.paused = false;
	return status;
}

SceneCapabilities MorphogenicAtlasScene::capabilities() const {
	SceneCapabilities caps;
	auto cmd = [&caps](SceneCommand c, const char* label, const char* shortLabel) { SceneCommandDescriptor d; d.command = c; d.label = label; d.shortLabel = shortLabel; caps.commands.push_back(d); };
	cmd(SceneCommand::NextMedia, "Next", "NEXT"); cmd(SceneCommand::PreviousMedia, "Previous", "PREV");
	cmd(SceneCommand::Regenerate, "Reseed", "RESEED"); cmd(SceneCommand::NextMode, "Next mode", "NEXT MODE"); cmd(SceneCommand::PreviousMode, "Previous mode", "PREV MODE");
	const char* ids[2] = {"metabolism", "complexity"}; const char* labels[2] = {"METABOL", "COMPLEX"};
	for (int d = 0; d < 2; ++d) { SceneOptionAxis a; a.id = ids[d]; a.label = labels[d]; a.count = kDetents; caps.optionAxes.push_back(a); }
	return caps;
}

bool MorphogenicAtlasScene::executeCommand(SceneCommand command) {
	if (!didSetup_ || didShutdown_) return false;
	switch (command) {
		case SceneCommand::NextMedia: return video_.next();
		case SceneCommand::PreviousMedia: return video_.previous();
		case SceneCommand::Regenerate: ++reseeds_; seed_ = seed_ * 6364136223846793005ULL + 1442695040888963407ULL + reseeds_; engine_.reseed(seed_); return true; // curated, applied at the next neutral pose
		case SceneCommand::NextMode: engine_.setMode(ModeId((int(engine_.mode()) + 1) % morpho::kModeCount)); return true;
		case SceneCommand::PreviousMode: engine_.setMode(ModeId((int(engine_.mode()) + morpho::kModeCount - 1) % morpho::kModeCount)); return true;
		case SceneCommand::Reset: reset(); return true;
		default: return false;
	}
}

bool MorphogenicAtlasScene::stepOption(int axisIndex, int delta) {
	if (!didSetup_ || didShutdown_ || axisIndex < 0 || axisIndex > 1) return false;
	const float cur = axisIndex == 0 ? engine_.metabolism() : engine_.complexity();
	const int i = std::clamp(detentOf(cur) + (delta > 0 ? 1 : -1), 0, kDetents - 1);
	const float v = float(i) / float(kDetents - 1);
	if (axisIndex == 0) engine_.setMetabolism(v); else engine_.setComplexity(v); // complexity: topology waits for a safe boundary
	return true;
}

void MorphogenicAtlasScene::reset() { engine_.setMetabolism(0.40f); engine_.setComplexity(0.45f); engine_.hardReset(); time_ = 0; }

void MorphogenicAtlasScene::shutdown() { active_ = false; didShutdown_ = true; checker_.clear(); }

bool MorphogenicAtlasScene::qualityTiersAvailable(std::string& whyNot) const {
	if (!didSetup_ || didShutdown_) { whyNot = "the scene is not set up"; return false; }
	return true;
}

// Tiers change leaf budget and overlay work only; no GPU resource is (re)allocated, so this cannot fail midway.
bool MorphogenicAtlasScene::applyQualityProfile(const std::string& profileId) {
	std::string why;
	if (!qualityTiersAvailable(why)) return false;
	if (profileId == kProfileNormal) engine_.setTier(morpho::Tier::Normal);
	else if (profileId == kProfileBalanced) engine_.setTier(morpho::Tier::Balanced);
	else if (profileId == kProfileAggressive) engine_.setTier(morpho::Tier::Aggressive);
	else return false;
	return true;
}

std::vector<SceneModeDescriptor> MorphogenicAtlasScene::modeCatalog() const {
	std::vector<SceneModeDescriptor> modes;
	if (!didSetup_ || didShutdown_) return modes;
	for (int i = 0; i < morpho::kModeCount; ++i) modes.push_back({morpho::spec(ModeId(i)).key, morpho::spec(ModeId(i)).title, true});
	return modes;
}

bool MorphogenicAtlasScene::selectMode(const std::string& modeId) {
	if (!didSetup_ || didShutdown_) return false;
	for (int i = 0; i < morpho::kModeCount; ++i) {
		if (modeId != morpho::spec(ModeId(i)).key) continue;
		engine_.setMode(ModeId(i)); // selecting the current mode succeeds and changes nothing
		return true;
	}
	return false;
}

bool MorphogenicAtlasScene::selectMedia(const std::string& mediaId) {
	if (!didSetup_ || didShutdown_) return false;
	return video_.select(mediaId);
}
