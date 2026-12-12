#pragma once
// AtlasEngine - the Novelty Atlas scene logic shared by the standalone sketch and NoveltyAtlasScene (the production
// adapter). Owns: the Core (detector + state machine), a pool of kSnapSlots specimen FBOs and the drawing.
// Never owns a player: callers hand in the canonical video texture/pixels each frame (MediaIn).
//
// PIXEL ACCESS: the shared video pipeline already exposes the decoder's CPU pixels (VideoPlaybackService::
// currentPixels(), the same buffer the texture is uploaded from). Detection reuses them: each analysis step reads only
// the visible crop at 4 taps per analysis pixel (96 x 56 x 4 = 21,504 taps, 8 Hz). There is NO GPU readback and no
// extra decode, so "readback cost" is zero by construction (see detectorCostUs() for the measured CPU cost). If the
// CPU pixels are unavailable the scene reports analysis unavailable and keeps the video visible, with no annotations.
//
// GPU/CPU RESOURCES (allocated once in setup(), freed in release(); nothing is allocated per frame):
//   specimen pool : 3 x (256 x 144) GL_RGBA8 FBOs = 3 x 147,456 B = 432 KiB   (2 displayed + 1 staging)
//   detector      : 2 x (96 x 56 x 3) RGB images + per-cell state ~ 40 KiB (CPU, fixed)
//   records       : 8 events, 6 candidates, 64-sample trace (CPU, fixed)
//   draw meshes   : reused vectors (grid <= ~700 line vertices)
// Specimens are written ONLY while their slot is not displayed (see Core::freeSlot), and the live video texture is
// sampled while a specimen FBO is the target (never the other way around).
// The scene output FBO belongs to ExperienceRuntime: draw() renders into whatever target is current and restores the
// viewport/blend/matrix state afterwards.
#include "AtlasCore.h"
#include "AtlasColor.h"
#include "ThemeTint.h"
#include "ofMain.h"

#include <cstdio>
#include <functional>
#include <optional>
#include <string>

namespace natlas {

struct MediaIn {
	const ofTexture* tex = nullptr;   // canonical video texture (null/unallocated = no media)
	const ofPixels* pix = nullptr;    // canonical CPU pixels (null = analysis unavailable)
	bool frameNew = false;
	std::optional<float> positionSeconds;
	std::string key;                  // media identity + activation count; a change = media switch
};

class Engine {
public:
	Engine() = default;

	void setFont(const std::string& path, int size) { fontOk_ = font_.load(path, size, true, true); }
	void setup(int W, int H) {
		release();
		W_ = W; H_ = H;
		ofFbo::Settings s;
		s.width = kSnapW; s.height = kSnapH; s.internalformat = GL_RGBA; s.textureTarget = GL_TEXTURE_2D;
		s.minFilter = GL_LINEAR; s.maxFilter = GL_LINEAR; s.wrapModeVertical = GL_CLAMP_TO_EDGE; s.wrapModeHorizontal = GL_CLAMP_TO_EDGE;
		s.useDepth = false; s.useStencil = false; s.numSamples = 0;
		for (auto& f : snap_) { f.allocate(s); f.begin(); ofClear(0, 0, 0, 255); f.end(); } // cleared before first use
		diffA_.allocate(s); diffA_.begin(); ofClear(0, 0, 0, 255); diffA_.end();           // Differential scratch (2 x 144 KiB)
		diffB_.allocate(s); diffB_.begin(); ofClear(0, 0, 0, 255); diffB_.end();
		ofFbo::Settings ls = s; ls.width = kLensW; ls.height = kLensH;                    // Lens crop target (shared effects need a 2D texture)
		lens_.allocate(ls); lens_.begin(); ofClear(0, 0, 0, 255); lens_.end();
		mesh_.setMode(OF_PRIMITIVE_LINES); fill_.setMode(OF_PRIMITIVE_LINES);
		ready_ = true;
		resetAll();
	}
	void release() { for (auto& f : snap_) f.clear(); diffA_.clear(); diffB_.clear(); lens_.clear(); ready_ = false; }
	bool ready() const { return ready_; }
	// Scene (re)activation: fresh baseline, no events, nothing from a previous visit.
	void resetAll() { core_.resetAll(); color_.resetAll(); splitE_ = 0.f; laidEvent_ = 0; trayAnchor_ = TopRight; trayAnchorSince_ = 0.f; key_.clear(); havePos_ = false; sinceFresh_ = 1e9f; freshSinceAnalysis_ = false; stallMarked_ = false; analysisAvailable_ = true; }
	void nextVariant() { core_.setVariant(core_.variant() + 1); }
	// Composition (presentation only; detector unchanged). Changing it keeps events but re-sizes the displayed specimen set.
	void setComposition(int c) {
		const bool wasColor = colorMode();
		comp_ = ((c % kCompositionCount) + kCompositionCount) % kCompositionCount; core_.setMaxSpecimens(compositionInfo(comp_).maxSpecimens); splitE_ = 0.f; laidEvent_ = 0;
		if (wasColor != colorMode()) { // crossing the novelty <-> colour boundary: media/playback untouched, both pipelines restart cleanly
			modeGen_++; freshSinceAnalysis_ = false;
			color_.markDiscontinuity();  // colour: fresh selection under a new generation (stale samples are rejected)
			core_.resetAll();            // novelty: fresh baseline, no events/specimens/ghosts (variant kept)
			core_.setMaxSpecimens(compositionInfo(comp_).maxSpecimens);
			trayAnchor_ = TopRight; trayAnchorSince_ = 0.f;
		}
	}
	void setTrayDraw(bool on) { trayDraw_ = on; }
	bool colorMode() const { return comp_ == int(Composition::ColorTrays); }
	// RECONFIGURE inside the colour mode: reseed the colour selection (never switches mode).
	void reseedColor() { color_.reseed(); trayAnchor_ = TopRight; trayAnchorSince_ = color_.clock(); }
	const ColorCore& color() const { return color_; }
	void nextComposition() { setComposition(comp_ + 1); }
	void previousComposition() { setComposition(comp_ - 1); }
	int composition() const { return comp_; }
	// Shared-effect hook: apply canonical video effect `id` to a texture subsection (texture px; empty rect = whole texture)
	// drawn into `dst`. Returns false when the effect is unavailable (the engine then draws the content untreated).
	struct FxArgs { float alpha = 1.f, amount = 0.f, gamma = 1.f, intensity = 1.f; int palette = 0; };
	using FxHook = std::function<bool(const char* id, const ofTexture& src, const ofRectangle& srcRect, const ofRectangle& dst, const FxArgs& a)>;
	void setFxHook(FxHook h) { fx_ = std::move(h); }
	void setVariant(int v) { core_.setVariant(v); }

	// CPU part: timeline + analysis. No GL.
	void update(float dt, const MediaIn& in) {
		const double t0 = ofGetElapsedTimeMicros();
		const bool haveTex = in.tex && in.tex->isAllocated() && in.tex->getWidth() > 0;
		if (in.key != key_) { key_ = in.key; core_.markDiscontinuity(); color_.markDiscontinuity(); havePos_ = false; freshSinceAnalysis_ = false; }
		if (!haveTex) { flowing_ = false; sinceFresh_ = 1e9f; core_.markUnavailable(); color_.markUnavailable(); core_.advance(dt, false); color_.advance(dt, false); updateUs_ = ofGetElapsedTimeMicros() - t0; return; }
		if (in.frameNew) { sinceFresh_ = 0.f; freshSinceAnalysis_ = true; } else sinceFresh_ += dt;
		if (in.positionSeconds) {
			if (havePos_ && isPositionDiscontinuity(prevPos_, *in.positionSeconds, std::max(dt, 0.f))) { core_.markDiscontinuity(); color_.markDiscontinuity(); freshSinceAnalysis_ = false; }
			prevPos_ = *in.positionSeconds; havePos_ = true;
		}
		flowing_ = sinceFresh_ < kFreshSeconds;
		if (!flowing_ && sinceFresh_ > kStaleAnalysisSeconds && !stallMarked_) { core_.markStall(); color_.markDiscontinuity(); stallMarked_ = true; }
		if (flowing_) stallMarked_ = false;
		const bool pixOk = in.pix && in.pix->isAllocated() && in.pix->getWidth() > 0 && in.pix->getBytesPerChannel() == 1;
		if (!pixOk) { analysisAvailable_ = false; core_.markUnavailable(); color_.markUnavailable(); core_.advance(dt, false); color_.advance(dt, false); updateUs_ = ofGetElapsedTimeMicros() - t0; return; }
		analysisAvailable_ = true; core_.markAvailable(); color_.markAvailable();
		core_.setView(ViewMap::make(float(in.tex->getWidth()), float(in.tex->getHeight()), float(W_), float(H_)));
		if (colorMode()) { // ONLY the colour pipeline runs in this mode: novelty candidates/events are not generated at all
			color_.advance(dt, flowing_);
			if (color_.analysisDue() && freshSinceAnalysis_) {
				const double a0 = ofGetElapsedTimeMicros();
				downsampleVisible(in.pix->getData(), (int)in.pix->getWidth(), (int)in.pix->getHeight(), (int)in.pix->getNumChannels(), core_.view(), img_);
				color_.submit(img_, color_.generation());
				detectorUs_ = ofGetElapsedTimeMicros() - a0; detectorMaxUs_ = std::max(detectorMaxUs_, detectorUs_);
				freshSinceAnalysis_ = false;
			}
			updateUs_ = ofGetElapsedTimeMicros() - t0;
			return;
		}
		core_.advance(dt, flowing_);
		if (core_.analysisDue() && freshSinceAnalysis_) {
			const double a0 = ofGetElapsedTimeMicros();
			downsampleVisible(in.pix->getData(), (int)in.pix->getWidth(), (int)in.pix->getHeight(), (int)in.pix->getNumChannels(), core_.view(), img_);
			core_.submitAnalysis(img_);
			detectorUs_ = ofGetElapsedTimeMicros() - a0; detectorMaxUs_ = std::max(detectorMaxUs_, detectorUs_);
			freshSinceAnalysis_ = false;
		}
		updateUs_ = ofGetElapsedTimeMicros() - t0;
	}

	const Core& core() const { return core_; }
	Core& core() { return core_; }
	bool analysisAvailable() const { return analysisAvailable_; }
	bool flowing() const { return flowing_; }
	float updateCostUs() const { return float(updateUs_); }
	float drawCostUs() const { return float(drawUs_); }
	float detectorCostUs() const { return float(detectorUs_); }
	float detectorMaxUs() const { return float(detectorMaxUs_); }
	size_t specimenBytes() const { return size_t(kSnapSlots + 2) * kSnapW * kSnapH * 4 + size_t(kLensW) * kLensH * 4; } // specimen pool + 2 Differential scratch

	void draw(const ofTexture* tex, int W, int H) {
		const double t0 = ofGetElapsedTimeMicros();
		const bool haveTex = tex && tex->isAllocated() && tex->getWidth() > 0;
		W_ = W; H_ = H;
		GlGuard guard;
		ofDisableDepthTest();
		ofEnableAlphaBlending();
		if (!haveTex) { ofSetColor(0); ofDrawRectangle(0, 0, W, H); drawUs_ = ofGetElapsedTimeMicros() - t0; return; }
		const float tw = tex->getWidth(), th = tex->getHeight();
		const ViewMap vm = ViewMap::make(tw, th, float(W), float(H));
		if (colorMode()) { drawColorTrays(*tex, tw, th, vm, W, H); drawUs_ = ofGetElapsedTimeMicros() - t0; return; }
		processCapture(*tex, tw, th);
		const bool annotate = ready_ && core_.state() != State::Unavailable && analysisAvailable_;
		const Core& c = core_;
		const int ev = annotate ? c.currentEvent() : -1;
		const float pa = annotate ? c.primaryAlpha() : 0.f;
		Rect px = {0, 0, 0, 0};
		if (ev >= 0) { const Rect d = vm.toDisplay(c.event(ev).srcRect); px = {d.x0 * W, d.y0 * H, d.x1 * W, d.y1 * H}; trackEvent(c.event(ev), px, W, H); }
		else if (splitE_ > 0.f) splitE_ = 0.f;
		const bool active = ev >= 0 && pa > 0.01f;
		switch (composition()) {
			case int(Composition::ContactSheet): drawContactSheet(*tex, tw, th, vm, W, H, annotate, active, px, pa); break;
			case int(Composition::Lens):         drawLens(*tex, tw, th, vm, W, H, annotate, active, px, pa); break;
			case int(Composition::SplitReveal):  drawSplit(*tex, tw, th, vm, W, H, annotate, active, px, pa); break;
			case int(Composition::Differential): drawDifferential(*tex, tw, th, vm, W, H, annotate, active, px, pa); break;
			default:                             drawFieldNotes(*tex, tw, th, vm, W, H, annotate, active, px, pa); break;
		}
		drawUs_ = ofGetElapsedTimeMicros() - t0;
	}

	// Re-hue the three UI line/label colours toward the HUD theme, keeping each one's saturation and brightness.
	void setThemeColors(const ofColor& primary, const ofColor& secondary, const ofColor& accent) {
		auto rh = [](const ofFloatColor& orig, const ofColor& src) {
			const ofColor o(orig.r * 255.f, orig.g * 255.f, orig.b * 255.f);
			const ofColor t = themetint::rehue(o, src);
			return ofFloatColor(t.r / 255.f, t.g / 255.f, t.b / 255.f);
		};
		ivory_ = rh(ofFloatColor(0.93f, 0.90f, 0.80f), primary);
		sage_ = rh(ofFloatColor(0.56f, 0.66f, 0.50f), secondary);
		amber_ = rh(ofFloatColor(0.93f, 0.63f, 0.19f), accent);
	}

private:
	static constexpr float kFreshSeconds = 0.5f;
	static constexpr int kLensW = 512, kLensH = 288;
	ofFloatColor ivory(float a) const { return ofFloatColor(ivory_.r, ivory_.g, ivory_.b, a); }
	ofFloatColor sage(float a) const { return ofFloatColor(sage_.r, sage_.g, sage_.b, a); }
	ofFloatColor amber(float a) const { return ofFloatColor(amber_.r, amber_.g, amber_.b, a); }
	// Defaults are the original ivory / sage / amber.
	ofFloatColor ivory_{0.93f, 0.90f, 0.80f}, sage_{0.56f, 0.66f, 0.50f}, amber_{0.93f, 0.63f, 0.19f};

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

	// Freeze the selected source rect into its specimen slot (inspection entry). Source-normalised rect -> texture px.
	void processCapture(const ofTexture& tex, float tw, float th) {
		const CaptureJob* j = core_.pendingCapture();
		if (!j) return;
		if (!ready_ || j->slot < 0 || j->slot >= kSnapSlots || !snap_[j->slot].isAllocated()) { core_.captureFailed(); return; }
		const Rect r = j->srcRect;
		snap_[j->slot].begin();
		ofDisableAlphaBlending();
		ofClear(0, 0, 0, 255);
		ofSetColor(255);
		tex.drawSubsection(0, 0, float(kSnapW), float(kSnapH), r.x0 * tw, r.y0 * th, r.w() * tw, r.h() * th);
		snap_[j->slot].end();
		ofEnableAlphaBlending();
		core_.captureDone();
	}

	// ---- line / bracket primitives (1 px lines; glow = a wider, fainter duplicate) -----------------------------
	static void seg(ofMesh& m, float ax, float ay, float bx, float by, const ofFloatColor& c) {
		m.addVertex({ax, ay, 0}); m.addColor(c); m.addVertex({bx, by, 0}); m.addColor(c);
	}
	static void bracket(ofMesh& m, const Rect& r, float len, const ofFloatColor& c) {
		len = std::min(len, std::min(r.w(), r.h()) * 0.45f);
		seg(m, r.x0, r.y0, r.x0 + len, r.y0, c); seg(m, r.x0, r.y0, r.x0, r.y0 + len, c);
		seg(m, r.x1, r.y0, r.x1 - len, r.y0, c); seg(m, r.x1, r.y0, r.x1, r.y0 + len, c);
		seg(m, r.x0, r.y1, r.x0 + len, r.y1, c); seg(m, r.x0, r.y1, r.x0, r.y1 - len, c);
		seg(m, r.x1, r.y1, r.x1 - len, r.y1, c); seg(m, r.x1, r.y1, r.x1, r.y1 - len, c);
	}
	void flush(ofMesh& m) { if (m.getNumVertices()) m.draw(); m.clear(); }
	void text(const std::string& s, float x, float y, const ofFloatColor& c) {
		// Legibility: 1 px dark drop under the text, then the text.
		if (fontOk_) {
			ofSetColor(0, 0, 0, int(c.a * 255 * 0.7f)); font_.drawString(s, x + 1, y + 1);
			ofSetColor(ofColor(c.r * 255, c.g * 255, c.b * 255, c.a * 255)); font_.drawString(s, x, y);
		} else {
			ofSetColor(0, 0, 0, int(c.a * 255 * 0.7f)); ofDrawBitmapString(s, x + 1, y + 1);
			ofSetColor(ofColor(c.r * 255, c.g * 255, c.b * 255, c.a * 255)); ofDrawBitmapString(s, x, y);
		}
	}
	float textWidth(const std::string& s) { return fontOk_ ? font_.stringWidth(s) : 8.f * s.size(); }
	static std::string evId(const Event& e) { char b[16]; std::snprintf(b, sizeof b, "EV-%03u", e.number % 1000u); return b; }

	// COLOR TRAYS: live footage + up to three floating colour cards. Each card = live crop of a fixed source region + an
	// equal-size flat swatch (representative local mean colour) + ID; a corner/crosshair marker on the region joined to the
	// card by an elbow leader. No grid, no novelty overlays, no event history. All geometry goes through ViewMap.
	void drawColorTrays(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H) {
		drawVideo(tex, tw, th, vm, W, H);
		if (!trayDraw_) return; // developer A/B: colour analysis still runs, drawing is skipped
		const ColorCore& cc = color_;
		if (!ready_ || !analysisAvailable_ || cc.state() == ColorState::Unavailable) return;
		int pr[kTrayMax]; const int n = cc.byPriority(pr);          // pr[0] = best (the amber one)
		if (n == 0) return;
		// card positions: ordered top-to-bottom by region so leaders rarely cross; priority ranks decide who is hidden
		int pos[kTrayMax]; for (int i = 0; i < n; i++) pos[i] = pr[i];
		std::sort(pos, pos + n, [&cc](int a, int b) { const Rect ra = cc.tray(a).displayRect(), rb = cc.tray(b).displayRect(); return ra.y0 != rb.y0 ? ra.y0 < rb.y0 : cc.tray(a).number < cc.tray(b).number; });
		Rect reg[kTrayMax]; int rank[kTrayMax];
		for (int k = 0; k < n; k++) {
			const Rect d = cc.tray(pos[k]).displayRect(); reg[k] = {d.x0 * W, d.y0 * H, d.x1 * W, d.y1 * H};
			rank[k] = int(std::find(pr, pr + n, pos[k]) - pr);
		}
		const bool canSwitch = cc.clock() - trayAnchorSince_ >= 2.0f || cc.clock() < trayAnchorSince_;
		const int a = chooseTrayAnchor(trayAnchor_, reg, rank, n, float(W), float(H), canSwitch);
		if (a != trayAnchor_) { trayAnchor_ = a; trayAnchorSince_ = cc.clock(); }
		bool hide[kTrayMax] = {false, false, false};
		trayConflicts(trayAnchor_, reg, rank, n, float(W), float(H), hide);
		const TrayStack S = trayStack(trayAnchor_, float(W), float(H));
		const float fade = cc.warmFade();
		for (int k = 0; k < n; k++) {
			if (hide[k]) continue;
			const Tray& t = cc.tray(pos[k]);
			const float al = t.alpha * fade;
			if (al <= 0.01f) continue;
			const bool selected = rank[k] == 0;
			const TrayCard& c = S.card[k];
			const ofFloatColor line = selected ? amber(0.95f * al) : ivory(0.85f * al);
			// marker on the source region (fixed rectangle, never glides) + leader to the live crop
			const Rect mr = reg[k]; const Pt mc = mr.center();
			const Leader ld = leaderBetween(mr, c.crop);
			auto markers = [&](float ox, float oy, const ofFloatColor& m, const ofFloatColor& l) { // a dark 1 px underlay keeps the fine lines legible on bright footage
				bracket(mesh_, {mr.x0 + 4 + ox, mr.y0 + 4 + oy, mr.x1 - 4 + ox, mr.y1 - 4 + oy}, 18.f, m);
				seg(mesh_, mc.x - 7 + ox, mc.y + oy, mc.x + 7 + ox, mc.y + oy, m); seg(mesh_, mc.x + ox, mc.y - 7 + oy, mc.x + ox, mc.y + 7 + oy, m);
				for (int i = 0; i < 3; i++) seg(mesh_, ld.p[i].x + ox, ld.p[i].y + oy, ld.p[i + 1].x + ox, ld.p[i + 1].y + oy, l);
				flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
			};
			markers(1.f, 1.f, ofFloatColor(0, 0, 0, 0.55f * al), ofFloatColor(0, 0, 0, 0.45f * al));
			markers(0.f, 0.f, line, ivory(0.8f * al));
			// card
			ofSetColor(0, 0, 0, int(105 * al)); ofDrawRectangle(c.panel.x0, c.panel.y0, c.panel.w(), c.panel.h());
			const Rect s = vm.toSource(t.displayRect());
			ofSetColor(255, 255, 255, int(255 * al));
			tex.drawSubsection(c.crop.x0, c.crop.y0, c.crop.w(), c.crop.h(), s.x0 * tw, s.y0 * th, s.w() * tw, s.h() * th);
			ofSetColor(ofColor(t.rep.r * 255.f + 0.5f, t.rep.g * 255.f + 0.5f, t.rep.b * 255.f + 0.5f, 255.f * al));
			ofDrawRectangle(c.swatch.x0, c.swatch.y0, c.swatch.w(), c.swatch.h());
			frame(c.crop, line); frame(c.swatch, ivory(0.6f * al));
			char buf[32];
			std::snprintf(buf, sizeof buf, "C%02u  #%02X%02X%02X", t.number % 100u, int(t.rep.r * 255.f + 0.5f), int(t.rep.g * 255.f + 0.5f), int(t.rep.b * 255.f + 0.5f));
			text(buf, c.crop.x0, c.captionY, selected ? amber(0.9f * al) : ivory(0.75f * al));
		}
	}

	// ---- compositions --------------------------------------------------------------------------------------------
	void drawVideo(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H) {
		ofSetColor(255);
		tex.drawSubsection(0, 0, float(W), float(H), vm.nx0 * tw, vm.ny0 * th, vm.nw * tw, vm.nh * th);
	}
	// Source-normalised rect -> texture-pixel rect.
	static ofRectangle texRect(const Rect& s, float tw, float th) { return ofRectangle(s.x0 * tw, s.y0 * th, s.w() * tw, s.h() * th); }
	static ofRectangle ofr(const Rect& r) { return ofRectangle(r.x0, r.y0, r.w(), r.h()); }
	bool fx(const char* id, const ofTexture& src, const ofRectangle& sr, const Rect& dst, const FxArgs& a) { return fx_ && fx_(id, src, sr, ofr(dst), a); }
	void frame(const Rect& w, const ofFloatColor& c) {
		seg(mesh_, w.x0, w.y0, w.x1, w.y0, c); seg(mesh_, w.x1, w.y0, w.x1, w.y1, c);
		seg(mesh_, w.x1, w.y1, w.x0, w.y1, c); seg(mesh_, w.x0, w.y1, w.x0, w.y0, c);
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
	}
	// New inspection: pick the side the composition's furniture uses (once per event; never flips mid-inspection).
	void trackEvent(const Event& e, const Rect& px, int W, int H) {
		if (e.number == laidEvent_) return;
		laidEvent_ = e.number;
		stripRight_ = chooseStripRight(px, stripRight_, float(W), float(H));
		splitLeft_ = chooseSplitVideoLeft(px, splitLeft_, float(W));
	}
	void drawTrace(float bx, float by, float bw, float bh, float a) {
		const int n = core_.traceCount();
		if (n < 2) return;
		for (int i = 0; i + 1 < n; i++) {
			const float off = bw * float(kTraceCap - n) / (kTraceCap - 1);
			seg(mesh_, bx + off + bw * float(i) / (kTraceCap - 1), by + bh * (1.f - core_.traceAt(i)), bx + off + bw * float(i + 1) / (kTraceCap - 1), by + bh * (1.f - core_.traceAt(i + 1)), amber(0.85f * a));
		}
		seg(mesh_, bx, by + bh + 1, bx + bw, by + bh + 1, ivory(0.25f * a));
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
	}

	void drawFieldNotes(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H, bool annotate, bool active, const Rect& px, float pa) {
		drawVideo(tex, tw, th, vm, W, H);
		if (!annotate) return;
		const Core& c = core_;
		drawGrid(W, H); drawGhosts(vm, W, H); drawSecondary(W, H);
		const Layout L = layoutFor(c.anchor(), float(W), float(H));
		if (active) {
			const Event& e = c.event(c.currentEvent());
			drawLeader(leaderBetween(px, L.window), pa);
			drawPrimary(px, e, pa, W, H);
			drawWindow(L, tex, e, tw, th, pa);
		}
		drawSpecimens(L.thumb, 2);
	}

	// CONTACT SHEET: video stays full frame; a proof strip along one safe edge holds the live sample on top and up to five
	// frozen specimens (desaturated by the shared `desaturate` effect) below it, each with its real age.
	void drawContactSheet(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H, bool annotate, bool active, const Rect& px, float pa) {
		drawVideo(tex, tw, th, vm, W, H);
		if (!annotate) return;
		const Core& c = core_;
		drawGrid(W, H); drawGhosts(vm, W, H); drawSecondary(W, H);
		int sp[kMaxDisplaySpecimens]; const int n = c.specimens(sp);
		if (!active && n == 0) return;
		const StripLayout S = stripLayout(stripRight_, float(W), float(H), n);
		ofSetColor(0, 0, 0, 120); ofDrawRectangle(S.panel.x0, S.panel.y0, S.panel.w(), S.panel.h());
		const float hx = stripRight_ ? S.panel.x0 : S.panel.x1;
		seg(mesh_, hx, S.panel.y0, hx, S.panel.y1, sage(0.45f)); flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		text("CONTACT SHEET", S.tile[0].x0, S.panel.y0 + 12.f, ivory(0.75f));
		const Rect& lt = S.tile[0];
		if (active) {
			const Event& e = c.event(c.currentEvent());
			drawLeader(leaderBetween(px, lt), pa);
			drawPrimary(px, e, pa, W, H);
			ofSetColor(255, 255, 255, int(255 * pa));
			tex.drawSubsection(lt.x0, lt.y0, lt.w(), lt.h(), e.srcRect.x0 * tw, e.srcRect.y0 * th, e.srcRect.w() * tw, e.srcRect.h() * th);
			frame(lt, amber(0.95f * pa)); frame({lt.x0 - 1, lt.y0 - 1, lt.x1 + 1, lt.y1 + 1}, amber(0.35f * pa));
			text(evId(e) + "  LIVE", lt.x0, lt.y1 + 12.f, amber(0.9f * pa));
		} else {
			frame(lt, ivory(0.25f));
			text("STANDBY", lt.x0 + 4, lt.y0 + lt.h() * 0.5f + 4, ivory(0.45f));
		}
		for (int i = 0; i < n; i++) {
			const Event& e = c.event(sp[i]);
			const float age = c.ageOf(e);
			const float a = std::min(1.f, (kSnapLife - age) / 6.f) * std::min(1.f, 0.35f + age / 1.5f) * 0.92f;
			const Rect& t = S.tile[i + 1];
			ofSetColor(255, 255, 255, int(255 * a));
			snap_[e.slot].getTexture().draw(t.x0, t.y0, t.w(), t.h());
			FxArgs fa; fa.alpha = 0.85f * a; fx("desaturate", snap_[e.slot].getTexture(), ofRectangle(), t, fa);
			frame(t, ivory(0.45f * a));
			char buf[40]; std::snprintf(buf, sizeof buf, "%02d  %s  %ds ago", i + 1, evId(e).c_str(), int(age + 0.5f));
			text(buf, t.x0, t.y1 + 12.f, ivory(0.7f * a));
		}
	}

	// LENS: the selected region is magnified in place under a bezel; the rest of the frame dims. The lens image goes through
	// the shared `chromatic_aberration` effect (optical fringing) once fully open.
	void drawLens(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H, bool annotate, bool active, const Rect& px, float pa) {
		drawVideo(tex, tw, th, vm, W, H);
		if (!annotate) return;
		const Core& c = core_;
		if (active) { ofSetColor(0, 0, 0, int(125 * pa)); ofDrawRectangle(0, 0, W, H); }
		drawGrid(W, H); drawGhosts(vm, W, H); drawSecondary(W, H);
		if (!active) return;
		const Event& e = c.event(c.currentEvent());
		const Rect full = lensRect(px, float(W), float(H));
		const float z = pa * pa * (3.f - 2.f * pa);
		auto lerp = [z](float a, float b) { return a + (b - a) * z; };
		const Rect l = {lerp(px.x0, full.x0), lerp(px.y0, full.y0), lerp(px.x1, full.x1), lerp(px.y1, full.y1)};
		drawPrimary(px, e, pa, W, H);
		const ofFloatColor f = ivory(0.20f * pa);   // frustum: region corners -> lens corners
		seg(mesh_, px.x0, px.y0, l.x0, l.y0, f); seg(mesh_, px.x1, px.y0, l.x1, l.y0, f);
		seg(mesh_, px.x0, px.y1, l.x0, l.y1, f); seg(mesh_, px.x1, px.y1, l.x1, l.y1, f);
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		const ofRectangle sr = texRect(e.srcRect, tw, th);
		FxArgs fa; fa.amount = 1.6f;
		ofSetColor(255, 255, 255, int(255 * pa));
		bool treated = false;
		if (pa >= 0.999f && lens_.isAllocated()) {
			ofSetColor(255); lens_.begin(); ofDisableAlphaBlending(); tex.drawSubsection(0, 0, float(kLensW), float(kLensH), sr.x, sr.y, sr.width, sr.height); lens_.end(); ofEnableAlphaBlending();
			treated = fx("chromatic_aberration", lens_.getTexture(), ofRectangle(), l, fa);
		}
		if (!treated) { ofSetColor(255, 255, 255, int(255 * pa)); tex.drawSubsection(l.x0, l.y0, l.w(), l.h(), sr.x, sr.y, sr.width, sr.height); }
		frame({l.x0 - 4, l.y0 - 4, l.x1 + 4, l.y1 + 4}, ivory(0.85f * pa));
		frame(l, sage(0.55f * pa));
		const float k = 14.f;
		bracket(mesh_, {l.x0 - 4, l.y0 - 4, l.x1 + 4, l.y1 + 4}, k, amber(0.95f * pa)); flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		const float my = std::floor(H * kSafeY);
		float ly = l.y0 - 12.f; if (ly < my) ly = l.y1 + 20.f;
		char cap[48]; std::snprintf(cap, sizeof cap, "LENS  x%.1f  %s", l.w() / std::max(1.f, px.w()), evId(e).c_str());
		text(cap, l.x0, ly, ivory(0.9f * pa));
		drawTrace(l.x1 - 64.f, ly - 12.f, 64.f, 14.f, pa);
	}

	// SPLIT REVEAL: the frame is set aside as a smaller plate while the live sample is enlarged into an editorial column
	// (figure, local-change trace and the two newest specimens).
	void drawSplit(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H, bool annotate, bool active, const Rect& px, float pa) {
		const Core& c = core_;
		const float dt = std::min(0.1f, std::max(0.f, float(ofGetLastFrameTime())));
		const float target = (annotate && c.state() == State::Inspecting) ? 1.f : 0.f;
		splitE_ += std::max(-dt / 0.6f, std::min(dt / 0.6f, target - splitE_));
		const float e = splitE_ * splitE_ * (3.f - 2.f * splitE_);
		const SplitLayout SL = splitLayout(splitLeft_, e, float(W), float(H));
		if (e > 0.001f) { ofSetColor(0); ofDrawRectangle(0, 0, W, H); }
		ofPushMatrix(); ofTranslate(SL.tx, SL.ty); ofScale(SL.s, SL.s, 1.f);
		drawVideo(tex, tw, th, vm, W, H);
		if (annotate) { drawGrid(W, H); drawGhosts(vm, W, H); drawSecondary(W, H); }
		ofPopMatrix();
		if (!annotate || e < 0.002f) return;
		frame({SL.tx, SL.ty, SL.tx + SL.s * W, SL.ty + SL.s * H}, ivory(0.55f * e));
		if (!active) return;
		const Event& ev = c.event(c.currentEvent());
		const Rect mp = splitMapRect(px, SL);
		const float a = e * pa;
		drawLeader(leaderBetween(mp, SL.crop), a);
		drawPrimary(mp, ev, a, W, H);
		const float vx = SL.videoLeft ? SL.column.x0 - 9.f : SL.column.x1 + 9.f;
		seg(mesh_, vx, SL.column.y0, vx, SL.column.y1, sage(0.35f * e)); flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		const Rect& cr = SL.crop;
		text("CHANGE SAMPLE  " + evId(ev), cr.x0, cr.y0 - 6.f, ivory(0.9f * a));
		text("LIVE", cr.x1 - textWidth("LIVE") - 2, cr.y0 - 6.f, amber(0.9f * a));
		ofSetColor(255, 255, 255, int(255 * a));
		tex.drawSubsection(cr.x0, cr.y0, cr.w(), cr.h(), ev.srcRect.x0 * tw, ev.srcRect.y0 * th, ev.srcRect.w() * tw, ev.srcRect.h() * th);
		frame(cr, ivory(0.85f * a));
		text("LOCAL CHANGE", cr.x0, cr.y1 + 16.f, ivory(0.6f * a));
		drawTrace(cr.x1 - 96.f, cr.y1 + 6.f, 96.f, 14.f, a);
		drawSpecimens(SL.thumb, 2, e);
	}

	// DIFFERENTIAL: the window shows how the selected area has changed since the inspection began (|now - entry| amplified
	// and mapped through the shared `heatmap_recolor` effect), with the entry frame and the live frame as chips beneath.
	void drawDifferential(const ofTexture& tex, float tw, float th, const ViewMap& vm, int W, int H, bool annotate, bool active, const Rect& px, float pa) {
		drawVideo(tex, tw, th, vm, W, H);
		if (!annotate) return;
		const Core& c = core_;
		drawGrid(W, H); drawGhosts(vm, W, H); drawSecondary(W, H);
		if (!active) return;
		const Layout L = layoutFor(c.anchor(), float(W), float(H));
		const Event& e = c.event(c.currentEvent());
		const bool haveEntry = e.captured && e.slot >= 0 && snap_[e.slot].isAllocated() && diffA_.isAllocated();
		drawLeader(leaderBetween(px, L.window), pa);
		drawPrimary(px, e, pa, W, H);
		const Rect& w = L.window;
		ofSetColor(0, 0, 0, int(120 * pa)); ofDrawRectangle(w.x0 - 3, w.y0 - 18, w.w() + 6, w.h() + 21);
		const ofRectangle sr = texRect(e.srcRect, tw, th);
		ofSetColor(255, 255, 255, int(255 * pa));
		if (haveEntry) {
			renderDifference(tex, sr, snap_[e.slot].getTexture());
			FxArgs fa; fa.gamma = 1.25f; fa.intensity = 1.f; fa.palette = 0;
			if (!fx("heatmap_recolor", diffA_.getTexture(), ofRectangle(), w, fa)) diffA_.getTexture().draw(w.x0, w.y0, w.w(), w.h());
		} else tex.drawSubsection(w.x0, w.y0, w.w(), w.h(), sr.x, sr.y, sr.width, sr.height);
		frame(w, ivory(0.8f * pa));
		text("CHANGE SINCE ENTRY", w.x0 + 2, w.y0 - 5, ivory(0.9f * pa));
		text(evId(e), w.x1 - textWidth(evId(e)) - 2, w.y0 - 5, amber(0.9f * pa));
		if (haveEntry) {
			const Rect& t0 = L.thumb[0]; const Rect& t1 = L.thumb[1];
			ofSetColor(255, 255, 255, int(255 * pa));
			snap_[e.slot].getTexture().draw(t0.x0, t0.y0, t0.w(), t0.h());
			tex.drawSubsection(t1.x0, t1.y0, t1.w(), t1.h(), sr.x, sr.y, sr.width, sr.height);
			frame(t0, ivory(0.45f * pa)); frame(t1, amber(0.6f * pa));
			text("ENTRY", t0.x0, t0.y1 + 12.f, ivory(0.7f * pa)); text("NOW", t1.x0, t1.y1 + 12.f, amber(0.8f * pa));
		}
	}
	// diffA_ <- 2x amplified |live crop - entry specimen| using fixed-function blending only (no shader, ES2-safe):
	// A = (live-entry)+ ; B = (entry-live)+ ; A += B ; then one doubling (x2).
	void renderDifference(const ofTexture& tex, const ofRectangle& sr, const ofTexture& entry) {
		const float W = float(kSnapW), H = float(kSnapH);
		auto live = [&]() { tex.drawSubsection(0, 0, W, H, sr.x, sr.y, sr.width, sr.height); };
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
		ofSetColor(255);
		diffA_.begin(); glDisable(GL_BLEND); live();
		glEnable(GL_BLEND); glBlendEquation(GL_FUNC_REVERSE_SUBTRACT); glBlendFunc(GL_ONE, GL_ONE); entry.draw(0, 0, W, H);
		glBlendEquation(GL_FUNC_ADD); diffA_.end();
		diffB_.begin(); glDisable(GL_BLEND); entry.draw(0, 0, W, H);
		glEnable(GL_BLEND); glBlendEquation(GL_FUNC_REVERSE_SUBTRACT); glBlendFunc(GL_ONE, GL_ONE); live();
		glBlendEquation(GL_FUNC_ADD); diffB_.end();
		for (int k = 0; k < 2; k++) {
			diffA_.begin(); glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD); glBlendFunc(GL_ONE, GL_ONE); diffB_.getTexture().draw(0, 0, W, H); diffA_.end();
			if (k == 1) break;
			diffB_.begin(); glDisable(GL_BLEND); diffA_.getTexture().draw(0, 0, W, H); diffB_.end();
		}
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); ofEnableAlphaBlending();
	}

	void drawGrid(int W, int H) {
		const Core& c = core_;
		const float cw = float(W) / kCols, ch = float(H) / kRows;
		const bool surveying = c.state() == State::Surveying || c.state() == State::Warming;
		const float base = c.state() == State::Settling ? 0.04f : 0.075f;
		for (int i = 0; i <= kCols; i++) seg(mesh_, i * cw, 0, i * cw, float(H), sage(base));
		for (int j = 0; j <= kRows; j++) seg(mesh_, 0, j * ch, float(W), j * ch, sage(base));
		// Local glow: cells near measured change show their own outline a little brighter (inactive areas stay quiet).
		int order[kCells], n = 0;
		for (int i = 0; i < kCells; i++) if (c.cellScore(i) > 0.12f) order[n++] = i;
		std::sort(order, order + n, [&c](int a, int b) { return c.cellScore(a) > c.cellScore(b); });
		for (int k = 0; k < n; k++) {
			const int i = order[k]; const float s = c.cellScore(i);
			const float x = (i % kCols) * cw, y = (i / kCols) * ch;
			const ofFloatColor col = sage(std::min(0.55f, 0.10f + 0.5f * s));
			seg(fill_, x, y, x + cw, y, col); seg(fill_, x + cw, y, x + cw, y + ch, col);
			seg(fill_, x + cw, y + ch, x, y + ch, col); seg(fill_, x, y + ch, x, y, col);
		}
		flush(mesh_ ); mesh_.setMode(OF_PRIMITIVE_LINES);
		flush(fill_); fill_.setMode(OF_PRIMITIVE_LINES);
		// Amber fills: only a few strongest changing cells.
		int shown = 0;
		for (int k = 0; k < n && shown < 6; k++) {
			const int i = order[k]; const float s = c.cellScore(i);
			if (!c.cellActive(i) && s < 0.3f) continue;
			ofSetColor(236, 160, 48, int(255 * std::min(0.24f, 0.06f + 0.18f * s)));
			ofDrawRectangle((i % kCols) * cw + 1, (i / kCols) * ch + 1, cw - 2, ch - 2);
			shown++;
		}
		// Presentation-only scan: one faint line sweeping down while calmly surveying (not tied to any measurement).
		if (surveying) {
			const float y = std::fmod(c.animClock() * 0.08f, 1.f) * H;
			ofSetColor(143, 168, 128, 22); ofDrawLine(0, y, float(W), y);
		}
	}
	void drawGhosts(const ViewMap& vm, int W, int H) {
		int g[kEventCap]; const int n = core_.ghosts(g);
		for (int i = 0; i < n; i++) {
			const Event& e = core_.event(g[i]);
			const float life = 1.f - (core_.clock() - e.startClock) / kGhostLife;
			const Rect d = vm.toDisplay(e.srcRect);
			bracket(mesh_, {d.x0 * W, d.y0 * H, d.x1 * W, d.y1 * H}, 10.f, ivory(0.28f * life * life));
		}
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
	}
	void drawSecondary(int W, int H) {
		const int s = core_.secondaryCandidate();
		if (s < 0 || s >= core_.candidateCount()) return;
		const Candidate& c = core_.candidate(s);
		const float cw = float(W) / kCols, ch = float(H) / kRows;
		bracket(mesh_, {c.cells.x0 * cw, c.cells.y0 * ch, c.cells.x1 * cw, c.cells.y1 * ch}, 9.f, amber(0.35f));
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
	}
	void drawPrimary(const Rect& r, const Event& e, float pa, int W, int H) {
		const float len = std::min(26.f, std::max(10.f, std::min(r.w(), r.h()) * 0.2f));
		bracket(mesh_, {r.x0 - 1, r.y0 - 1, r.x1 + 1, r.y1 + 1}, len, amber(0.22f * pa)); // restrained glow
		bracket(mesh_, r, len, amber(0.95f * pa));
		bracket(mesh_, {r.x0 + 1, r.y0 + 1, r.x1 - 1, r.y1 - 1}, len, amber(0.85f * pa)); // 2 px weight
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
		const std::string id = evId(e);
		const float tw = textWidth(id);
		float lx = std::min(std::max(r.x0, mx), float(W) - mx - tw - 80.f);
		float ly = r.y0 - 7.f; if (ly < my) ly = r.y1 + 15.f;
		text(id, lx, ly, amber(0.95f * pa));
		// short local change trace: the measured strength of the fixed rect, 8 s at 8 Hz, 0..1.
		const float bx = lx + tw + 10.f, bw = 64.f, bh = 14.f, by = ly - bh + 2.f;
		const int n = core_.traceCount();
		if (n >= 2) {
			for (int i = 0; i + 1 < n; i++) {
				const float x0 = bx + bw * float(i) / (kTraceCap - 1), x1 = bx + bw * float(i + 1) / (kTraceCap - 1);
				seg(mesh_, x0 + bw * float(kTraceCap - n) / (kTraceCap - 1), by + bh * (1.f - core_.traceAt(i)), x1 + bw * float(kTraceCap - n) / (kTraceCap - 1), by + bh * (1.f - core_.traceAt(i + 1)), amber(0.85f * pa));
			}
			seg(mesh_, bx, by + bh + 1, bx + bw, by + bh + 1, ivory(0.25f * pa));
			flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		}
	}
	void drawLeader(const Leader& l, float pa) {
		for (int i = 0; i < 3; i++) seg(mesh_, l.p[i].x, l.p[i].y, l.p[i + 1].x, l.p[i + 1].y, ivory(0.55f * pa));
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		ofSetColor(236, 230, 205, int(200 * pa));
		ofDrawCircle(l.p[0].x, l.p[0].y, 2.f); ofDrawCircle(l.p[3].x, l.p[3].y, 2.f);
	}
	void drawWindow(const Layout& L, const ofTexture& tex, const Event& e, float tw, float th, float pa) {
		const Rect& w = L.window; const Rect& s = e.srcRect;
		ofSetColor(0, 0, 0, int(120 * pa)); ofDrawRectangle(w.x0 - 3, w.y0 - 18, w.w() + 6, w.h() + 21);   // quiet backing for the caption strip
		ofSetColor(255, 255, 255, int(255 * pa));
		tex.drawSubsection(w.x0, w.y0, w.w(), w.h(), s.x0 * tw, s.y0 * th, s.w() * tw, s.h() * th);        // LIVE magnification
		seg(mesh_, w.x0, w.y0, w.x1, w.y0, ivory(0.8f * pa)); seg(mesh_, w.x1, w.y0, w.x1, w.y1, ivory(0.8f * pa));
		seg(mesh_, w.x1, w.y1, w.x0, w.y1, ivory(0.8f * pa)); seg(mesh_, w.x0, w.y1, w.x0, w.y0, ivory(0.8f * pa));
		flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
		text("CHANGE SAMPLE", w.x0 + 2, w.y0 - 5, ivory(0.9f * pa));
		const std::string live = "LIVE"; text(live, w.x1 - textWidth(live) - 2, w.y0 - 5, amber(0.9f * pa));
	}
	void drawSpecimens(const Rect* thumbs, int slots, float fade = 1.f) {
		int sp[kMaxDisplaySpecimens]; const int n = std::min(slots, core_.specimens(sp));
		for (int i = 0; i < n; i++) {
			const Event& e = core_.event(sp[i]);
			const float age = core_.ageOf(e);
			const float a = std::min(1.f, (kSnapLife - age) / 6.f) * std::min(1.f, 0.35f + age / 1.5f) * 0.9f * fade;
			const Rect& t = thumbs[i];
			ofSetColor(255, 255, 255, int(255 * a));
			snap_[e.slot].getTexture().draw(t.x0, t.y0, t.w(), t.h());
			const ofFloatColor b = ivory(0.45f * a);
			seg(mesh_, t.x0, t.y0, t.x1, t.y0, b); seg(mesh_, t.x1, t.y0, t.x1, t.y1, b); seg(mesh_, t.x1, t.y1, t.x0, t.y1, b); seg(mesh_, t.x0, t.y1, t.x0, t.y0, b);
			flush(mesh_); mesh_.setMode(OF_PRIMITIVE_LINES);
			char buf[40]; std::snprintf(buf, sizeof buf, "%s  %ds ago", evId(e).c_str(), int(age + 0.5f));
			text(buf, t.x0, t.y1 + 12.f, ivory(0.7f * a));
		}
	}

	Core core_;
	ColorCore color_;
	uint32_t modeGen_ = 0;
	bool trayDraw_ = true;
	int trayAnchor_ = TopRight;
	float trayAnchorSince_ = 0.f;
	ofFbo snap_[kSnapSlots], diffA_, diffB_, lens_;
	int comp_ = 0;
	FxHook fx_;
	bool stripRight_ = true, splitLeft_ = true;
	uint32_t laidEvent_ = 0;
	float splitE_ = 0.f;
	ofTrueTypeFont font_;
	ofMesh mesh_, fill_;
	uint8_t img_[kAnW * kAnH * 3];
	int W_ = 1280, H_ = 720;
	bool ready_ = false, fontOk_ = false, flowing_ = false, analysisAvailable_ = true, freshSinceAnalysis_ = false, havePos_ = false, stallMarked_ = false;
	float prevPos_ = 0.f, sinceFresh_ = 1e9f;
	std::string key_;
	double updateUs_ = 0, drawUs_ = 0, detectorUs_ = 0, detectorMaxUs_ = 0;
};

} // namespace natlas
