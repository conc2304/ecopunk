#pragma once
// SeismographEngine - the Temporal Seismograph scene logic shared by the standalone sketch and
// TemporalSeismographScene (the production adapter). Owns: the Core bookkeeping, one fixed-size GPU history
// FBO (circular column buffer), a tiny polar shader (Radial mode) and the drawing. Never owns a player: callers
// hand in the canonical video texture/pixels each frame (MediaIn).
//
// MODES (see SeismographCore.h): LINE, ZIGZAG, HORIZONTAL, DUAL FALL, RADIAL. Each records one 1-D "strip" per
// column tick along its gate path, into the history FBO column; only the sampling path and the curtain layout
// differ. DUAL FALL is LINE mirrored: strip A (left) + strip B (right), each recording its own column into one half
// of the texture; the two curtains run inward, meet in the middle and end (no drop).
//
// CONTINUITY: history is never reset by a media change, loop, seek, mode change or parameter change (only by scene
// (re)activation / shutdown, because the GPU history is freed while inactive). A media change re-takes the
// frame-difference baseline so the cut is not read as activity.
//
// GPU/CPU RESOURCES (allocated once in setup(), freed in release(); nothing is allocated per frame):
//   history FBO  : (2 x 256) columns x 720 rows, GL_RGBA8, GL_TEXTURE_2D, linear filter -> 512 x 720 x 4 = 1.41 MiB
//   analysis     : 96x54 luma prev image + scratch (about 15 KiB), 4 x 384 trace samples, 48 events (CPU)
//   draw meshes  : reused vectors (capture <= 49 segment quads; curtain <= 8 quads)
// The history is written ONLY at destination columns (1 px wide) of the FBO; the video texture is sampled while the
// (independent) history FBO is the render target. The history texture is sampled only after its FBO is unbound.
#include "ofMain.h"
#include "SeismographCore.h"

#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace tseis {

struct MediaIn {
	const ofTexture* tex = nullptr;   // canonical video texture (null/unallocated = no media)
	const ofPixels* pix = nullptr;    // canonical CPU pixels (null = analysis unavailable)
	bool frameNew = false;
	std::optional<float> positionSeconds;
	std::string key;                  // media identity + activation count; a change = media switch
};

enum class State { Unavailable, Warming, Recording, Stalled };

// Radial curtain: polar lookup into the history texture (rank = radius, strip row = angle). GLSL 1.20, same
// convention as the other scenes' embedded shaders (desktop run; GLES2/Pi untested).
static const char* kPolarHeader =
	"#version 120\n"
	"#ifdef GL_ES\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n#endif\n";
static const char* kPolarVert = R"GLSL(
varying vec2 vPos;
void main() {
	vPos = gl_Vertex.xy;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)GLSL";
static const char* kPolarFrag = R"GLSL(
uniform sampler2D hist;
uniform vec2 uCenter;
uniform float uR0, uDr, uN, uW, uValid, uTexW;
varying vec2 vPos;
vec3 col(float rank, float t) {
	float idx = mod(uW - 1.0 - rank, uN);
	return texture2D(hist, vec2((idx + 0.5) / uTexW, t)).rgb;
}
void main() {
	vec2 d = vPos - uCenter;
	float rank = (length(d) - uR0) / uDr;
	if (rank < 0.0 || rank >= uValid) { gl_FragColor = vec4(0.024, 0.027, 0.024, 1.0); return; }
	float t = atan(d.y, d.x) / 6.2831853 + 0.5;
	float k0 = floor(rank);
	float k1 = min(k0 + 1.0, uValid - 1.0);
	vec3 c = mix(col(k0, t), col(k1, t), rank - k0);
	gl_FragColor = vec4(c * (1.0 - 0.45 * rank / uN), 1.0);
}
)GLSL";

class Engine {
public:
	static constexpr float kStripFrac = 0.32f;
	static constexpr float kFreshSeconds = 0.5f; // no new decoded frame for this long = media not flowing
	static constexpr int kColumns = 256;

	void setup(int w, int h) {
		w_ = w; h_ = h;
		histH_ = std::min(720, h);
		allocateHistory();
		core_.configure(kColumns, kWindowSeconds[timeIdx_]);
		core_.setAnalysisHz(8.f);
		resetHistory();
		if (!polar_.isLoaded()) {
			polarOk_ = polar_.setupShaderFromSource(GL_VERTEX_SHADER, std::string(kPolarHeader) + kPolarVert)
				&& polar_.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(kPolarHeader) + kPolarFrag)
				&& polar_.linkProgram();
			if (!polarOk_) ofLogError("temporal-seismograph") << "polar shader failed; Radial mode shows no curtain";
		}
		ready_ = true;
	}
	// UI line/label colours: text+baselines, the two trace lanes, and the gate/event highlight. Defaults are the
	// original ivory / moss / amber; the runtime scene overrides them with the active HUD theme.
	struct Palette {
		ofColor text{236, 230, 208}, laneA{236, 230, 208}, laneB{120, 146, 88}, gate{255, 176, 48};
	};
	void setPalette(const Palette& p) { pal_ = p; }
	// Optional label font (TrueType path, point size); falls back to the bitmap font when unset/unloadable.
	void setFont(const std::string& path, int size) { fontOk_ = font_.load(path, size, true, true); }
	void release() { fbo_.clear(); ready_ = false; }
	bool ready() const { return ready_; }

	// ---- the three HUD parameters (none of them resets history) ------------------------------------------------
	int modeIndex() const { return int(mode_); }
	Mode mode() const { return mode_; }
	void setMode(int i) {
		const Mode m = Mode(((i % kModeCount) + kModeCount) % kModeCount);
		if (m == Mode::Dual && mode_ != Mode::Dual) bValid_ = 0; // second strip starts recording now
		mode_ = m;
	}
	void nextMode() { setMode(int(mode_) + 1); }
	void previousMode() { setMode(int(mode_) - 1); }
	int sampleIndex() const { return sampleIdx_; }
	void stepSample(int d) { sampleIdx_ = wrapStep(sampleIdx_, d); }
	int timeIndex() const { return timeIdx_; }
	void stepTime(int d) { timeIdx_ = wrapStep(timeIdx_, d); core_.setWindow(kWindowSeconds[timeIdx_]); }
	void setDefaults() { setMode(0); sampleIdx_ = 0; timeIdx_ = 0; core_.setWindow(kWindowSeconds[0]); }
	const char* sampleName() const { return sampleLabel(mode_, sampleIdx_); }
	const char* timeName() const { return timeLabel(timeIdx_); }

	// Scene (re)activation: drop the record (the GPU history was freed while inactive; the clock was stopped).
	void resetHistory() { core_.resetAll(); needClear_ = true; bValid_ = 0; havePos_ = false; sinceFresh_ = 1e9f; freshSinceAnalysis_ = false; }

	// CPU part: timeline + analysis. Cheap, no GL.
	void update(float dt, const MediaIn& in) {
		const double t0 = ofGetElapsedTimeMicros();
		const bool haveTex = in.tex && in.tex->isAllocated() && in.tex->getWidth() > 0;
		haveTex_ = haveTex;
		if (in.key != key_) { key_ = in.key; core_.markDiscontinuity(); havePos_ = false; }
		if (!haveTex) { flowing_ = false; sinceFresh_ = 1e9f; core_.advance(0.f, false); return; }
		if (in.frameNew) { sinceFresh_ = 0.f; freshSinceAnalysis_ = true; } else sinceFresh_ += dt;
		if (in.positionSeconds) {
			if (havePos_ && isPositionDiscontinuity(prevPos_, *in.positionSeconds, std::max(dt, 0.f))) core_.markDiscontinuity();
			prevPos_ = *in.positionSeconds; havePos_ = true;
		}
		flowing_ = sinceFresh_ < kFreshSeconds;
		core_.advance(dt, flowing_);
		if (core_.analysisDue() && freshSinceAnalysis_) {
			if (in.pix && in.pix->isAllocated() && in.pix->getWidth() > 0 && in.pix->getBytesPerChannel() == 1) {
				downsampleLuma(in.pix->getData(), (int)in.pix->getWidth(), (int)in.pix->getHeight(), (int)in.pix->getNumChannels(), luma_);
				core_.submitAnalysis(luma_);
				analysisAvailable_ = true;
				freshSinceAnalysis_ = false;
			} else {
				analysisAvailable_ = false;
			}
		}
		updateUs_ += ((ofGetElapsedTimeMicros() - t0) - updateUs_) * 0.05;
	}

	// GL part. Draws into the CURRENT render target at (0,0,w,h). Leaves GL state as found.
	void draw(const ofTexture* tex, int w, int h) {
		if (!ready_) return;
		const double t0 = ofGetElapsedTimeMicros();
		GlGuard guard;
		const bool haveTex = tex && tex->isAllocated() && tex->getWidth() > 0 && tex->getHeight() > 0;
		const float W = float(w), H = float(h);
		computeLayout(W, H);
		if (haveTex) {
			const float f = kSampleFrac[sampleIdx_];
			if (mode_ == Mode::Dual) { // two different columns: f-0.18 (left gate) and f+0.18 (right gate)
				crop_ = computeCrop(mode_, tex->getWidth(), tex->getHeight(), view_.w, view_.h, f - 0.18f);
				cropB_ = computeCropMirror(tex->getWidth(), tex->getHeight(), viewB_.w, viewB_.h, f + 0.18f);
			} else {
				crop_ = computeCrop(mode_, tex->getWidth(), tex->getHeight(), view_.w, view_.h, f);
			}
		}

		// 1) history write (fbo is the target; texture sampled is the video, never the history)
		if (needClear_) { fbo_.begin(); ofClear(0, 0, 0, 255); fbo_.end(); needClear_ = false; }
		if (core_.captureDue()) {
			if (haveTex && flowing_) {
				captureColumn(*tex);
				core_.commitColumn();
				if (mode_ == Mode::Dual) bValid_ = std::min(kColumns, bValid_ + 1); else bValid_ = 0;
			} else {
				core_.skipColumn();
			}
		}

		// 2) scene
		ofDisableAlphaBlending();
		ofSetColor(6, 7, 6);
		ofDrawRectangle(0, 0, W, H);
		drawCurtain(W, H);
		if (haveTex) drawSourceView(*tex);
		drawBottomShade(W, H);
		drawTraces(W, H);
		drawGate();
		drawLabels(W, haveTex);
		drawUs_ += ((ofGetElapsedTimeMicros() - t0) - drawUs_) * 0.05;
	}

	// ---- status ------------------------------------------------------------------------------------------
	State state() const {
		if (!haveTex_) return State::Unavailable;
		if (!flowing_) return State::Stalled;
		return core_.full() ? State::Recording : State::Warming;
	}
	const Core& core() const { return core_; }
	bool analysisAvailable() const { return analysisAvailable_; }
	bool flowing() const { return flowing_; }
	float updateCostUs() const { return float(updateUs_); }
	float drawCostUs() const { return float(drawUs_); }
	size_t historyBytes() const { return size_t(2 * kColumns) * histH_ * 4; }
	int historyHeight() const { return histH_; }
	const ofFbo& historyFbo() const { return fbo_; }
	Crop lastCrop() const { return crop_; }

private:
	struct Rect { float x = 0, y = 0, w = 1, h = 1; };
	struct GlGuard {
		GLboolean blend, scissor, depth; GLint vp[4], src, dst, srcA, dstA, eq, eqA;
		GlGuard() {
			blend = glIsEnabled(GL_BLEND); scissor = glIsEnabled(GL_SCISSOR_TEST); depth = glIsEnabled(GL_DEPTH_TEST);
			glGetIntegerv(GL_VIEWPORT, vp);
			glGetIntegerv(GL_BLEND_SRC_RGB, &src); glGetIntegerv(GL_BLEND_DST_RGB, &dst);
			glGetIntegerv(GL_BLEND_SRC_ALPHA, &srcA); glGetIntegerv(GL_BLEND_DST_ALPHA, &dstA);
			glGetIntegerv(GL_BLEND_EQUATION_RGB, &eq); glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &eqA);
			ofPushStyle(); ofPushMatrix();
		}
		~GlGuard() {
			ofPopMatrix(); ofPopStyle();
			glBlendEquationSeparate(eq, eqA);
			glBlendFuncSeparate(src, dst, srcA, dstA);
			if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
			if (scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
			if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
			glViewport(vp[0], vp[1], vp[2], vp[3]);
		}
	};

	void allocateHistory() {
		ofFbo::Settings s;
		s.width = 2 * kColumns; s.height = histH_;
		s.internalformat = GL_RGBA; s.textureTarget = GL_TEXTURE_2D;
		s.minFilter = GL_LINEAR; s.maxFilter = GL_LINEAR;
		s.wrapModeVertical = GL_CLAMP_TO_EDGE; s.wrapModeHorizontal = GL_CLAMP_TO_EDGE;
		s.useDepth = false; s.useStencil = false; s.numSamples = 0;
		fbo_.allocate(s);
		fbo_.begin(); ofClear(0, 0, 0, 255); fbo_.end();
		needClear_ = false;
	}

	// ---- layout -------------------------------------------------------------------------------------------
	// view_ = rectangle showing the undistorted source (its edge/rim is the gate); curtain geometry derives from it.
	void computeLayout(float W, float H) {
		gateX_ = std::floor(W * kStripFrac + 0.5f);
		gateY_ = std::floor(H * kStripFrac + 0.5f);
		switch (mode_) {
			case Mode::Line: case Mode::Zigzag: view_ = {0, 0, gateX_, H}; break;
			case Mode::Horizontal: view_ = {0, 0, W, gateY_}; break;
			case Mode::Dual: { const float sw = std::floor(W * 0.20f); view_ = {0, 0, sw, H}; viewB_ = {W - sw, 0, sw, H}; break; }
			case Mode::Radial: radius0_ = 0.2f * H; view_ = {W * 0.5f - radius0_, H * 0.5f - radius0_, 2 * radius0_, 2 * radius0_}; break;
		}
	}
	glm::vec2 viewPt(Pt p, int strip = 0) const { const Rect& v = strip == 1 ? viewB_ : view_; return {v.x + p.u * v.w, v.y + p.v * v.h}; }

	// ---- capture: one strip per column tick, sampled along the gate path --------------------------------------
	void captureColumn(const ofTexture& tex) {
		const int idx = core_.writeIndex();
		const float sw = tex.getWidth(), sh = tex.getHeight();
		capMesh_.clear();
		capMesh_.setMode(OF_PRIMITIVE_TRIANGLES);
		for (int strip = 0; strip < (mode_ == Mode::Dual ? 2 : 1); strip++) {
			Pt path[kMaxPath];
			const int n = samplePath(mode_, strip, path);
			const float dx0 = float(strip * kColumns + idx);
			for (int i = 0; i + 1 < n; i++) {
				const float ay = float(i) / float(n - 1) * histH_, by = float(i + 1) / float(n - 1) * histH_;
				const Crop& cr = strip == 1 ? cropB_ : crop_;
				const glm::vec2 a(cr.x0 + path[i].u * cr.vw, cr.y0 + path[i].v * cr.vh);
				const glm::vec2 b(cr.x0 + path[i + 1].u * cr.vw, cr.y0 + path[i + 1].v * cr.vh);
				glm::vec2 dir = b - a; const float len = glm::length(dir);
				dir = len > 1e-4f ? dir / len : glm::vec2(0, 1);
				const glm::vec2 nrm(-dir.y, dir.x);                      // (1,0) for a downward path: left/right of the gate
				const glm::vec2 off = nrm * (cr.slitW * 0.5f);
				auto tc = [&](glm::vec2 p) {
					p.x = std::min(sw, std::max(0.f, p.x)); p.y = std::min(sh, std::max(0.f, p.y));
					return tex.getCoordFromPoint(p.x, p.y);
				};
				const int base = (int)capMesh_.getNumVertices();
				capMesh_.addVertex({dx0, ay, 0});       capMesh_.addTexCoord(tc(a - off));
				capMesh_.addVertex({dx0 + 1.f, ay, 0}); capMesh_.addTexCoord(tc(a + off));
				capMesh_.addVertex({dx0 + 1.f, by, 0}); capMesh_.addTexCoord(tc(b + off));
				capMesh_.addVertex({dx0, by, 0});       capMesh_.addTexCoord(tc(b - off));
				capMesh_.addIndex(base); capMesh_.addIndex(base + 1); capMesh_.addIndex(base + 2);
				capMesh_.addIndex(base); capMesh_.addIndex(base + 2); capMesh_.addIndex(base + 3);
			}
		}
		fbo_.begin();
		ofDisableAlphaBlending();
		ofSetColor(255);
		tex.bind();
		capMesh_.draw();
		tex.unbind();
		fbo_.end();
	}

	// ---- curtain: chronological, rank 0 = newest. Split quads handle the ring wrap ----------------------------
	//   A = ring [0, w)  -> ranks [0, w)   (columns run w..0, i.e. reversed)
	//   B = ring [w, N)  -> ranks [w, N)   (only once the ring is full)
	// Each quad's column range is inset by half a texel so linear filtering never blends across the quad seam.
	template <class Place>
	void emitRing(int strip, int rLo, int rHi, int valid, Place place, float t0 = 0.f, float t1 = 1.f) {
		const int N = kColumns, wi = core_.writeIndex();
		rHi = std::min(rHi, valid);
		if (rLo >= rHi) return;
		const int seam = core_.full() ? wi : valid; // ranks [0, seam) live in ring quad A, [seam, N) in B
		auto one = [&](int a, int b, bool inA) {
			if (a >= b) return;
			const float cL = (inA ? float(wi - a) : float(wi - a + N)) - 0.5f;
			const float cR = (inA ? float(wi - b) : float(wi - b + N)) + 0.5f;
			const float uL = (float(strip * N) + cL) / float(2 * N), uR = (float(strip * N) + cR) / float(2 * N);
			const float fL = 1.f - 0.45f * float(a) / float(N), fR = 1.f - 0.45f * float(b) / float(N); // depth falloff with age
			const ofFloatColor cl(fL, fL, fL, 1.f), cr(fR, fR, fR, 1.f);
			const int base = (int)mesh_.getNumVertices();
			mesh_.addVertex(place(float(a), t0)); mesh_.addTexCoord({uL, t0}); mesh_.addColor(cl);
			mesh_.addVertex(place(float(b), t0)); mesh_.addTexCoord({uR, t0}); mesh_.addColor(cr);
			mesh_.addVertex(place(float(b), t1)); mesh_.addTexCoord({uR, t1}); mesh_.addColor(cr);
			mesh_.addVertex(place(float(a), t1)); mesh_.addTexCoord({uL, t1}); mesh_.addColor(cl);
			mesh_.addIndex(base); mesh_.addIndex(base + 1); mesh_.addIndex(base + 2);
			mesh_.addIndex(base); mesh_.addIndex(base + 2); mesh_.addIndex(base + 3);
		};
		one(rLo, std::min(rHi, seam), true);
		one(std::max(rLo, seam), rHi, false);
	}

	void drawCurtain(float W, float H) {
		const int N = kColumns, valid = core_.validColumns();
		if (valid == 0) return;
		if (mode_ == Mode::Radial) { drawRadialCurtain(W, H, valid); return; }
		mesh_.clear();
		mesh_.setMode(OF_PRIMITIVE_TRIANGLES);
		if (mode_ == Mode::Line) {
			const float cw = (W - gateX_) / float(N);
			emitRing(0, 0, N, valid, [&](float r, float t) { return glm::vec3(gateX_ + r * cw, t * H, 0.f); });
		} else if (mode_ == Mode::Zigzag) {
			// The curtain STARTS ON the zigzag: rank 0 follows the gate polyline B(t), older ranks run right to the edge.
			Pt path[kMaxPath];
			const int n = samplePath(Mode::Zigzag, 0, path);
			for (int i = 0; i + 1 < n; i++) {
				const float t0 = float(i) / float(n - 1), t1 = float(i + 1) / float(n - 1);
				const float b0 = view_.x + path[i].u * view_.w, b1 = view_.x + path[i + 1].u * view_.w;
				emitRing(0, 0, N, valid, [&](float r, float t) {
					const float b = b0 + (b1 - b0) * (t - t0) / (t1 - t0);
					return glm::vec3(b + r * (W - b) / float(N), t * H, 0.f);
				}, t0, t1);
			}
		} else if (mode_ == Mode::Horizontal) {
			const float ch = (H - gateY_) / float(N);
			emitRing(0, 0, N, valid, [&](float r, float t) { return glm::vec3(t * W, gateY_ + r * ch, 0.f); });
		} else { // Dual: LINE mirrored. Left curtain starts at gate A and runs right; right curtain starts at gate B
			// and runs left; they meet in the middle and end (no drop).
			const float sw = view_.w, span = W * 0.5f - sw;
			for (int side = 0; side < 2; side++) {
				const int sv = side == 0 ? valid : std::min(valid, bValid_);
				emitRing(side, 0, N, sv, [&](float r, float t) {
					const float x = sw + r * span / float(N);
					return glm::vec3(side == 0 ? x : W - x, t * H, 0.f);
				});
			}
		}
		ofDisableAlphaBlending();
		ofSetColor(255);
		fbo_.getTexture().bind();
		mesh_.draw();
		fbo_.getTexture().unbind();
	}

	void drawRadialCurtain(float W, float H, int valid) {
		if (!polarOk_) return;
		const float rMax = 0.5f * std::sqrt(W * W + H * H);
		polar_.begin();
		polar_.setUniformTexture("hist", fbo_.getTexture(), 0);
		polar_.setUniform2f("uCenter", W * 0.5f, H * 0.5f);
		polar_.setUniform1f("uR0", radius0_);
		polar_.setUniform1f("uDr", (rMax - radius0_) / float(kColumns));
		polar_.setUniform1f("uN", float(kColumns));
		polar_.setUniform1f("uW", float(core_.writeIndex()));
		polar_.setUniform1f("uValid", float(valid));
		polar_.setUniform1f("uTexW", float(2 * kColumns));
		ofDrawRectangle(0, 0, W, H);
		polar_.end();
	}

	// ---- the live, undistorted source view; its edge (or rim) is the gate --------------------------------------
	void drawSourceView(const ofTexture& tex) {
		ofDisableAlphaBlending();
		ofSetColor(255);
		if (mode_ == Mode::Dual) { // two live strips: left (gate on its right edge) and right (gate on its left edge)
			tex.drawSubsection(view_.x, view_.y, view_.w, view_.h, crop_.x0, crop_.y0, crop_.vw, crop_.vh);
			tex.drawSubsection(viewB_.x, viewB_.y, viewB_.w, viewB_.h, cropB_.x0, cropB_.y0, cropB_.vw, cropB_.vh);
			return;
		}
		if (mode_ == Mode::Zigzag) { // masked along the zigzag: the clip shows only to the left of the gate polyline
			discMesh_.clear();
			discMesh_.setMode(OF_PRIMITIVE_TRIANGLES);
			Pt path[kMaxPath];
			const int n = samplePath(Mode::Zigzag, 0, path);
			auto tc = [&](float u, float v) { return tex.getCoordFromPoint(crop_.x0 + u * crop_.vw, crop_.y0 + v * crop_.vh); };
			for (int i = 0; i + 1 < n; i++) {
				const float y0 = view_.y + path[i].v * view_.h, y1 = view_.y + path[i + 1].v * view_.h;
				const int base = (int)discMesh_.getNumVertices();
				discMesh_.addVertex({view_.x, y0, 0});                                  discMesh_.addTexCoord(tc(0.f, path[i].v));
				discMesh_.addVertex({view_.x + path[i].u * view_.w, y0, 0});            discMesh_.addTexCoord(tc(path[i].u, path[i].v));
				discMesh_.addVertex({view_.x + path[i + 1].u * view_.w, y1, 0});        discMesh_.addTexCoord(tc(path[i + 1].u, path[i + 1].v));
				discMesh_.addVertex({view_.x, y1, 0});                                  discMesh_.addTexCoord(tc(0.f, path[i + 1].v));
				discMesh_.addIndex(base); discMesh_.addIndex(base + 1); discMesh_.addIndex(base + 2);
				discMesh_.addIndex(base); discMesh_.addIndex(base + 2); discMesh_.addIndex(base + 3);
			}
			tex.bind();
			discMesh_.draw();
			tex.unbind();
			return;
		}
		if (mode_ != Mode::Radial) {
			tex.drawSubsection(view_.x, view_.y, view_.w, view_.h, crop_.x0, crop_.y0, crop_.vw, crop_.vh);
			return;
		}
		discMesh_.clear();
		discMesh_.setMode(OF_PRIMITIVE_TRIANGLE_FAN);
		const float cx = view_.x + view_.w * 0.5f, cy = view_.y + view_.h * 0.5f;
		auto tc = [&](float u, float v) { return tex.getCoordFromPoint(crop_.x0 + u * crop_.vw, crop_.y0 + v * crop_.vh); };
		discMesh_.addVertex({cx, cy, 0}); discMesh_.addTexCoord(tc(0.5f, 0.5f));
		for (int i = 0; i <= 64; i++) {
			const float th = 6.2831853f * float(i) / 64.f;
			discMesh_.addVertex({cx + radius0_ * std::cos(th), cy + radius0_ * std::sin(th), 0});
			discMesh_.addTexCoord(tc(0.5f + 0.5f * std::cos(th), 0.5f + 0.5f * std::sin(th)));
		}
		tex.bind();
		discMesh_.draw();
		tex.unbind();
	}

	void drawBottomShade(float W, float H) {
		ofEnableAlphaBlending();
		const float y0 = H * 0.78f;
		ofMesh& m = shade_; m.clear(); m.setMode(OF_PRIMITIVE_TRIANGLE_STRIP);
		m.addVertex({0, y0, 0}); m.addColor(ofFloatColor(0, 0, 0, 0));
		m.addVertex({W, y0, 0}); m.addColor(ofFloatColor(0, 0, 0, 0));
		m.addVertex({0, H, 0}); m.addColor(ofFloatColor(0, 0, 0, 0.62f));
		m.addVertex({W, H, 0}); m.addColor(ofFloatColor(0, 0, 0, 0.62f));
		m.draw();
	}

	// Traces use their own explicit time axis along the bottom (x0 = the curtain start of the LINE layout), and
	// timestamp->rank so that axis follows the recorded column timeline. In LINE/ZIGZAG it coincides with the curtain.
	void drawTraces(float W, float H) {
		ofEnableAlphaBlending();
		const float x0 = gateX_, top = H * 0.82f, bottom = H - 18.f;
		const float laneH = (bottom - top) / kRegions;
		const int N = core_.columns();
		const float cw = (W - x0) / float(N);
		const ofColor ivory = pal_.text, laneA = pal_.laneA, laneB = pal_.laneB, amber = pal_.gate;
		ofSetLineWidth(1.f);
		for (int r = 0; r < kRegions; r++) {
			const float base = top + (r + 1) * laneH - 2.f;
			ofSetColor(ivory, 34);
			ofDrawLine(x0 + 4.f, base, W - 24.f, base);
		}
		for (int i = 0; i < core_.eventsVisible(); i++) { // actual events only
			const Event& e = core_.event(i);
			const float rk = core_.rankForTime(e.t);
			if (rk < 0.f) continue;
			const float x = x0 + rk * cw;
			ofSetColor(amber, 190);
			ofDrawLine(x, top, x, bottom);
			ofDrawLine(x - 2.f, top, x + 2.f, top);
		}
		if (!analysisAvailable_ && core_.traceCount() == 0) return;
		for (int r = 0; r < kRegions; r++) {
			const float base = top + (r + 1) * laneH - 2.f, amp = laneH - 5.f;
			const ofColor line = (r % 2 == 0) ? laneA : laneB;
			bool havePrev = false; float px = 0, py = 0, pv = 0;
			for (int i = core_.traceCount() - 1; i >= 0; i--) { // newest -> oldest
				const TraceSample& s = core_.trace(i);
				const float rk = core_.rankForTime(s.t);
				if (rk < 0.f) continue;
				const float x = x0 + rk * cw, y = base - s.v[r] * amp;
				if (havePrev) {
					const bool hot = std::max(pv, s.v[r]) >= kEventHigh;
					ofSetColor(hot ? amber : line, hot ? 235 : 190);
					ofDrawLine(px, py, x, y);
				}
				havePrev = true; px = x; py = y; pv = s.v[r];
			}
		}
	}

	// Amber gate = the sampling path itself, mapped through the same (u,v) -> view rectangle the sampler uses.
	void drawGate() {
		ofEnableAlphaBlending();
		const ofColor amber = pal_.gate;
		for (int strip = 0; strip < (mode_ == Mode::Dual ? 2 : 1); strip++) {
			Pt path[kMaxPath];
			const int n = samplePath(mode_, strip, path);
			ofSetColor(amber, 235);
			ofSetLineWidth(2.f);
			for (int i = 0; i + 1 < n; i++) {
				const glm::vec2 a = viewPt(path[i], strip), b = viewPt(path[i + 1], strip);
				if (std::fabs(a.x - b.x) < 0.01f) ofDrawRectangle(a.x - 1.f, std::min(a.y, b.y), 2.f, std::fabs(b.y - a.y));
				else if (std::fabs(a.y - b.y) < 0.01f) ofDrawRectangle(std::min(a.x, b.x), a.y - 1.f, std::fabs(b.x - a.x), 2.f);
				else ofDrawLine(a.x, a.y, b.x, b.y);
			}
			if (mode_ != Mode::Radial) { // small endpoint ticks
				const glm::vec2 a = viewPt(path[0], strip), b = viewPt(path[n - 1], strip);
				const Rect& vr = strip == 1 ? viewB_ : view_;
				const bool horizontal = std::fabs(path[0].v - path[n - 1].v) < 1e-4f;
				ofSetLineWidth(1.f);
				for (const glm::vec2& p : {a, b}) {
					const float cx = std::min(vr.x + vr.w - 4.f, std::max(vr.x + 4.f, p.x));
					const float cy = std::min(vr.y + vr.h - 14.f, std::max(vr.y + 14.f, p.y));
					if (horizontal) ofDrawLine(cx, p.y - 8.f, cx, p.y + 8.f); else ofDrawLine(p.x - 8.f, cy, p.x + 8.f, cy);
				}
			}
		}
	}

	// Labels use a TrueType font (bitmap strings render badly inside the runtime's scene FBO). Positions are fixed
	// (no per-frame movement) and the age is rounded to whole seconds so the text does not flicker.
	void text(const std::string& str, float x, float y) {
		const ofColor c = ofGetStyle().color;
		ofSetColor(0, 0, 0, 170); // soft shadow keeps the label legible over bright footage
		for (float o : {2.f, 1.f}) {
			if (fontOk_) font_.drawString(str, x + o, y + o); else ofDrawBitmapString(str, x + o, y + o);
		}
		ofSetColor(c);
		if (fontOk_) font_.drawString(str, x, y);
		else ofDrawBitmapString(str, x, y);
	}
	void drawLabels(float W, bool haveTex) {
		ofEnableAlphaBlending();
		const ofColor ivory = pal_.text;
		char buf[64];
		const float lx = (mode_ == Mode::Line || mode_ == Mode::Zigzag) ? gateX_ + 14.f : (mode_ == Mode::Dual ? view_.w + 14.f : 88.f); // 88: clear of the runtime viewport's rounded/clipped left edge
		ofSetColor(ivory, 225);
		std::snprintf(buf, sizeof buf, "%s %c%.2f", mode_ == Mode::Dual ? "GATES" : "GATE", mode_ == Mode::Horizontal ? 'y' : 'x', kSampleFrac[sampleIdx_]);
		text(buf, lx, 54.f);
		if (core_.validColumns() > 0) {
			if (mode_ == Mode::Line) { ofSetColor(ivory, 190); text("NOW", lx, 90.f); }
			const int secs = int(std::floor(core_.validSeconds() + 0.5f)); // whole seconds of recorded history
			std::snprintf(buf, sizeof buf, "-%ds", secs);
			ofSetColor(ivory, 225);
			text(buf, W - 200.f, 54.f); // fixed left anchor: never moves, stays clear of the right edge / bevel
		} else {
			ofSetColor(ivory, 170);
			text(haveTex ? "RECORDING" : "WAITING FOR MEDIA", lx, 90.f);
		}
	}

	Palette pal_;
	int w_ = 1280, h_ = 720, histH_ = 720, sampleIdx_ = 0, timeIdx_ = 0, bValid_ = 0;
	Mode mode_ = Mode::Line;
	bool ready_ = false, needClear_ = false, flowing_ = false, analysisAvailable_ = true, haveTex_ = false, polarOk_ = false, fontOk_ = false;
	bool havePos_ = false, freshSinceAnalysis_ = false;
	float prevPos_ = 0.f, sinceFresh_ = 1e9f, gateX_ = 410.f, gateY_ = 230.f, radius0_ = 144.f;
	Rect view_, viewB_;
	Crop cropB_;
	std::string key_;
	Core core_;
	ofFbo fbo_;
	ofShader polar_;
	ofTrueTypeFont font_;
	ofMesh mesh_, shade_, capMesh_, discMesh_;
	Crop crop_;
	uint8_t luma_[kAnW * kAnH] = {};
	double updateUs_ = 0.0, drawUs_ = 0.0;
};

} // namespace tseis
