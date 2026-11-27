#include "PhosphorContoursHarness.h"

#include "PhosphorContoursScene.h"

#include "ofMain.h"

#include <cstdlib>
#include <filesystem>

namespace {
constexpr const char* kCaptureDir = "captures/phosphor-contours";
const std::string kPhcId = PhosphorContoursScene::kSceneId;
}

bool PhosphorContoursHarness::isRequested() {
	return std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_HARNESS") != nullptr;
}

PhosphorContoursHarness::PhosphorContoursHarness(ExperienceRuntime& runtime) : runtime_(runtime) {
	std::filesystem::create_directories(ofToDataPath(kCaptureDir, true));
	if (const char* m = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_HARNESS_MEDIA")) seekMedia_ = m;
	const auto ids = runtime_.sceneManagerForTesting().registeredSceneIdsForTesting();
	check("production roster: phosphor-contours is the 7th scene (after CRT Phosphor)", ids.size() >= 7 && ids[6] == kPhcId, "count=" + ofToString(ids.size()));
	// Raw Video is ALWAYS the last scene of the Production roster (convention in ExperienceRuntime::installProductionScenes).
	check("production roster: raw-video is the last scene", !ids.empty() && ids.back() == RawVideoScene::kSceneId, ids.empty() ? "empty" : "last=" + ids.back());
	check("production roster: shared-effects-gallery is second to last (gallery + raw-video always close the ring)",
		ids.size() >= 2 && ids[ids.size() - 2] == SharedEffectsGalleryScene::kSceneId, ids.size() < 2 ? "too few scenes" : "second-to-last=" + ids[ids.size() - 2]);
}

void PhosphorContoursHarness::check(const std::string& name, bool passed, const std::string& detail) {
	(passed ? passes_ : failures_)++;
	note(std::string(passed ? "PASS " : "FAIL ") + name + (detail.empty() ? "" : " - " + detail));
}
void PhosphorContoursHarness::note(const std::string& line) { ofLogNotice("PhosphorContoursHarness") << line; }

bool PhosphorContoursHarness::idleOn(const std::string& sceneId) const {
	const HudFrameData& f = runtime_.currentHudFrameData();
	return f.sceneManager.transitionPhase == SceneTransitionPhase::Idle && f.sceneManager.activeSceneId == sceneId && f.scene.sceneId == sceneId;
}
std::string PhosphorContoursHarness::metricValue(const std::string& metricId) const {
	const auto& sem = runtime_.currentHudFrameData().scene.semantic;
	if (!sem) return std::string();
	for (const auto& m : sem->metrics) if (m.metricId == metricId && m.valueId) return *m.valueId;
	return std::string();
}
int PhosphorContoursHarness::modeIndex() const { const auto& m = runtime_.currentHudFrameData().scene.mode; return m ? m->index : -1; }
std::string PhosphorContoursHarness::mediaId() const { return runtime_.videoServiceForTesting().status().mediaId.value_or(std::string()); }

void PhosphorContoursHarness::capture(const std::string& name) {
	const char* tagEnv = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_TAG");
	const std::string tag = tagEnv ? std::string(tagEnv) + "_" : std::string();
	ofImage img;
	img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
	const std::string path = std::string(kCaptureDir) + "/" + tag + name + ".png";
	img.save(path);
	note("capture: bin/data/" + path + " " + ofToString(img.getWidth()) + "x" + ofToString(img.getHeight()) + " mode " + ofToString(modeIndex() + 1) + "/4 media '" + mediaId() + "'");
}

namespace {
void drawCoverFit(ofFbo& dst, const ofTexture* tex, bool black) {
	dst.begin();
	ofDisableAlphaBlending();
	ofSetColor(0);
	ofDrawRectangle(0, 0, dst.getWidth(), dst.getHeight());
	if (!black && tex && tex->isAllocated() && tex->getWidth() > 0) {
		const float s = std::max(dst.getWidth() / tex->getWidth(), dst.getHeight() / tex->getHeight());
		ofSetColor(255);
		tex->draw((dst.getWidth() - tex->getWidth() * s) * 0.5f, (dst.getHeight() - tex->getHeight() * s) * 0.5f, tex->getWidth() * s, tex->getHeight() * s);
	}
	dst.end();
}
constexpr phc::ContourLevel kContourLevels[3] = { phc::ContourLevel::Current, phc::ContourLevel::Balanced, phc::ContourLevel::Aggressive };
// Deterministic synthetic source (no media dependence): soft rings, hard edges and fine detail, so the structure, raster and detail terms are all exercised.
void drawSynthetic(ofFbo& dst) {
	dst.begin();
	ofDisableAlphaBlending();
	ofSetColor(0);
	ofDrawRectangle(0, 0, dst.getWidth(), dst.getHeight());
	const float w = dst.getWidth(), h = dst.getHeight();
	for (int i = 0; i < 40; i++) { const float f = 1.f - float(i) / 40.f; ofSetColor(int(255 * f * f), int(230 * f), int(120 * f * f * f)); ofDrawCircle(w * 0.38f, h * 0.45f, h * 0.48f * f); }
	for (int i = 0; i < 30; i++) { const float f = 1.f - float(i) / 30.f; ofSetColor(int(200 * f), int(255 * f * f), int(90 * f)); ofDrawCircle(w * 0.72f, h * 0.60f, h * 0.30f * f); }
	ofSetColor(255); ofDrawRectangle(w * 0.08f, h * 0.10f, w * 0.12f, h * 0.05f);
	for (int x = 0; x < int(w); x += 7) { ofSetColor(60 + (x * 13) % 120); ofDrawRectangle(x, h * 0.88f, 3, h * 0.08f); }
	dst.end();
}
// max / mean absolute 8-bit difference over RGB
void diffStats(ofFbo& a, ofFbo& b, int& maxD, double& meanD) {
	ofPixels pa, pb;
	a.readToPixels(pa);
	b.readToPixels(pb);
	maxD = 0; double sum = 0; size_t n = 0;
	const size_t m = std::min(pa.size(), pb.size());
	const int ch = int(pa.getNumChannels());
	for (size_t i = 0; i < m; i++) {
		if (ch == 4 && (i % 4) == 3) continue;
		const int d = std::abs(int(pa[i]) - int(pb[i]));
		maxD = std::max(maxD, d); sum += d; n++;
	}
	meanD = n ? sum / double(n) : 0.0;
}
} // namespace

void PhosphorContoursHarness::accumSkipChecks() {
	const ofTexture* tex = runtime_.videoServiceForTesting().currentTexture();
	phc::Params look = phc::resolveLook(0, 1, 1);
	look.autoRange = false; // deterministic structure input: no stats readback state
	phc::Pipeline::Options skip, always;
	skip.skipIdleAccum = true; always.skipIdleAccum = false;
	skip.seed = always.seed = 7;
	{ // PiSafe (persistence never on): identical image with and without the accumulate pass
		phc::Pipeline p;
		p.loadShaders();
		p.allocate(1280, 720, phc::Quality::PiSafe);
		const size_t piSafeBytes = p.gpuBytes(); // measured BEFORE any process(): the 'always' parent allocates history lazily
		drawCoverFit(p.sourceFbo(), tex, false);
		p.process(look, 3.0f, 1.f / 30.f, always);
		const bool alwaysSkipped = p.accumWasSkipped();
		ofPixels ref; p.output().readToPixels(ref);
		ofFbo keep; keep.allocate(1280, 720, GL_RGBA); keep.begin(); ofSetColor(255); p.output().draw(0, 0); keep.end();
		p.process(look, 3.0f, 1.f / 30.f, skip);
		check("accumulate pass: the always-run bypasses nothing, the skip run bypasses it", !alwaysSkipped && p.accumWasSkipped());
		int maxD = 0; double meanD = 0;
		diffStats(keep, p.output(), maxD, meanD);
		// The only difference is 8-bit rounding of emission*tint (accumulate quantises twice, skip once), amplified by gain/glow at hot pixels: sparse, <= a few 8-bit steps.
		check("lever A: PiSafe output with the accumulate pass skipped equals the accumulate path (rounding only: max 8-bit diff <= 8, mean <= 0.2)", maxD <= 8 && meanD <= 0.2,
			"max=" + ofToString(maxD) + " mean=" + ofToString(meanD, 4));
		check("lever A: PiSafe allocates no history targets (2 x 3.7 MB saved)", piSafeBytes < size_t(1280) * 720 * 4 * 4, "gpuBytes=" + ofToString(piSafeBytes));
	}
	{ // lever B: the final composite drawn straight into the bound target must equal render-into-finalFbo + copy (the parent path); size mismatch must fall back
		phc::Pipeline p;
		p.loadShaders();
		p.allocate(1280, 720, phc::Quality::PiSafe);
		ofFbo tgtCopy, tgtDirect, tgtSmall;
		tgtCopy.allocate(1280, 720, GL_RGBA); tgtDirect.allocate(1280, 720, GL_RGBA); tgtSmall.allocate(640, 360, GL_RGBA);
		phc::Pipeline::Options viaCopy = skip, viaDirect = skip;
		viaCopy.finalToCurrentTarget = false; viaDirect.finalToCurrentTarget = true;
		drawCoverFit(p.sourceFbo(), tex, false);
		tgtCopy.begin(); ofClear(0, 0, 0, 255); ofSetColor(255);
		p.process(look, 3.0f, 1.f / 30.f, viaCopy);
		const bool copyWasDirect = p.finalWasDirect();
		p.output().draw(0, 0, 1280, 720);
		tgtCopy.end();
		tgtDirect.begin(); ofClear(0, 0, 0, 255); ofSetColor(255);
		p.process(look, 3.0f, 1.f / 30.f, viaDirect);
		const bool directWasDirect = p.finalWasDirect();
		tgtDirect.end();
		int maxD = 0; double meanD = 0;
		diffStats(tgtCopy, tgtDirect, maxD, meanD);
		check("lever B: direct-to-target final composite equals the copy path (upright; max 8-bit diff <= 2, mean <= 0.05)", maxD <= 2 && meanD <= 0.05 && !copyWasDirect && directWasDirect, "max=" + ofToString(maxD) + " mean=" + ofToString(meanD, 4) + " direct=" + ofToString(directWasDirect));
		tgtSmall.begin(); ofClear(0, 0, 0, 255);
		p.process(look, 3.0f, 1.f / 30.f, viaDirect);
		const bool smallDirect = p.finalWasDirect();
		tgtSmall.end();
		check("lever B: a target whose viewport is not W x H falls back to the copy path", !smallDirect);
	}
	{ // Desktop: persistence off -> on must not resurrect trails from before the skipped frames
		phc::Pipeline x, y;
		x.loadShaders(); y.loadShaders();
		x.allocate(1280, 720, phc::Quality::Desktop); y.allocate(1280, 720, phc::Quality::Desktop);
		phc::Pipeline::Options on = skip, off = skip;
		off.persistence = false;
		for (int i = 0; i < 6; i++) { drawCoverFit(x.sourceFbo(), tex, false); x.process(look, 1.0f + i * 0.033f, 1.f / 30.f, on); }      // build trails
		for (int i = 0; i < 4; i++) { drawCoverFit(x.sourceFbo(), tex, true); x.process(look, 1.2f + i * 0.033f, 1.f / 30.f, off); }       // persistence off (accumulate skipped)
		drawCoverFit(x.sourceFbo(), tex, false); x.process(look, 2.0f, 1.f / 30.f, on);                                                       // persistence back on
		drawCoverFit(y.sourceFbo(), tex, false); y.process(look, 2.0f, 1.f / 30.f, on);                                                       // fresh pipeline, same frame
		int maxD = 0; double meanD = 0;
		diffStats(x.output(), y.output(), maxD, meanD);
		check("lever A: persistence off->on starts fresh (equals a clean pipeline; no resurrected trails)", maxD <= 2, "max=" + ofToString(maxD) + " mean=" + ofToString(meanD, 4));
		// persistence-on frames themselves are untouched by the optimisation: skip==always when persistence is on
		phc::Pipeline::Options onAlways = always;
		phc::Pipeline z;
		z.loadShaders(); z.allocate(1280, 720, phc::Quality::Desktop);
		for (int i = 0; i < 6; i++) { drawCoverFit(z.sourceFbo(), tex, false); z.process(look, 1.0f + i * 0.033f, 1.f / 30.f, onAlways); }
		phc::Pipeline w;
		w.loadShaders(); w.allocate(1280, 720, phc::Quality::Desktop);
		for (int i = 0; i < 6; i++) { drawCoverFit(w.sourceFbo(), tex, false); w.process(look, 1.0f + i * 0.033f, 1.f / 30.f, on); }
		diffStats(z.output(), w.output(), maxD, meanD);
		check("lever A: Desktop with persistence on is bit-for-bit unchanged by the option (max diff 0)", maxD == 0, "max=" + ofToString(maxD));
	}
}

// RGB mean (0..255) and the share of channel values at 255, for the boundedness check
namespace {
struct DiffD { int maxD = 0; size_t n = 0; int x = -1, y = -1; double sum = 0; size_t px = 0; };
// per-pixel RGB comparison with the first (row-major, top-left origin) coordinate that attains the maximum
DiffD diffDetail(ofFbo& a, ofFbo& b) {
	ofPixels pa, pb; a.readToPixels(pa); b.readToPixels(pb);
	DiffD d; const int ch = int(pa.getNumChannels()); const int w = int(pa.getWidth());
	const size_t m = std::min(pa.size(), pb.size());
	for (size_t i = 0; i + size_t(ch) <= m; i += size_t(ch)) {
		int worst = 0;
		for (int c = 0; c < std::min(ch, 3); c++) worst = std::max(worst, std::abs(int(pa[i + c]) - int(pb[i + c])));
		d.px++; d.sum += worst;
		if (worst > 0) d.n++;
		if (worst > d.maxD) { d.maxD = worst; const size_t pix = i / size_t(ch); d.x = int(pix % size_t(w)); d.y = int(pix / size_t(w)); }
	}
	return d;
}
std::string diffText(const DiffD& d) { return "max=" + ofToString(d.maxD) + " differingPixels=" + ofToString(d.n) + (d.maxD ? " firstMax@(" + ofToString(d.x) + "," + ofToString(d.y) + ")" : std::string()); }
} // namespace

void PhosphorContoursHarness::rasterEquivalenceChecks() {
	const ofTexture* tex = runtime_.videoServiceForTesting().currentTexture();
	struct Res { int w, h; const char* name; };
	const Res resList[] = { {1280, 720, "1280x720"}, {960, 540, "960x540 (k=0.75, cell 2.25 px)"}, {853, 480, "853x480 (odd width, k=0.667)"} };
	const float times[] = { 1.25f, 3.0f, 7.7f };
	const uint32_t seeds[] = { 7u, 311u };
	for (phc::RasterPath variant : { phc::RasterPath::RowCache }) {
		const std::string vn = phc::rasterPathName(variant);
		for (phc::Quality q : { phc::Quality::PiSafe, phc::Quality::Desktop }) {
			for (const Res& r : resList) {
				phc::Pipeline legacy, var;
				legacy.setRasterPath(phc::RasterPath::Legacy); var.setRasterPath(variant);
				const bool ok = legacy.loadShaders() && var.loadShaders() && var.loadedRasterPath() == variant && legacy.loadedRasterPath() == phc::RasterPath::Legacy;
				legacy.allocate(r.w, r.h, q); var.allocate(r.w, r.h, q);
				DiffD wr, wo; int cases = 0; std::string wrAt, woAt; int ppMax[4] = {0, 0, 0, 0}, ppN[4] = {0, 0, 0, 0}, curPreset = 0;
				auto runCase = [&](const phc::Params& look, float t, uint32_t seed, const std::string& what) {
					phc::Pipeline::Options o; o.seed = seed; o.skipIdleAccum = true; o.persistence = (q == phc::Quality::Desktop);
					drawCoverFit(legacy.sourceFbo(), tex, false); drawCoverFit(var.sourceFbo(), tex, false);
					legacy.process(look, t, 1.f / 30.f, o); var.process(look, t, 1.f / 30.f, o);
					DiffD dr = diffDetail(legacy.view(phc::View::Raster), var.view(phc::View::Raster));
					DiffD dout = diffDetail(legacy.output(), var.output());
					ppMax[curPreset] = std::max(ppMax[curPreset], dr.maxD); ppN[curPreset] = std::max<int>(ppN[curPreset], int(dr.n));
					if (dr.maxD > wr.maxD || (dr.maxD == wr.maxD && dr.n > wr.n)) { wr = dr; wrAt = what; }
					if (dout.maxD > wo.maxD || (dout.maxD == wo.maxD && dout.n > wo.n)) { wo = dout; woAt = what; }
					cases++;
				};
				for (int preset = 0; preset < phc::kPresetCount; preset++)
					for (float t : times)
						for (uint32_t seed : seeds) {
							curPreset = preset; phc::Params look = phc::resolveLook(preset, 1, 1); look.autoRange = false;
							runCase(look, t, seed, "preset " + ofToString(preset) + " t=" + ofToString(t) + " seed=" + ofToString(seed));
						}
				if (r.w == 1280) { // fractional cell geometry at the production resolution
					for (const float ch : { 2.5f, 3.7f, 4.3f }) {
						phc::Params look = phc::resolveLook(0, 1, 1); look.autoRange = false; look.cellH = ch; look.cellW = ch + 0.6f;
						curPreset = 0;
						runCase(look, 3.0f, 7u, "fractional cell " + ofToString(look.cellW) + "x" + ofToString(ch));
					}
				}
				const std::string grp = vn + " [" + (q == phc::Quality::PiSafe ? "PiSafe " : "Desktop ") + r.name + ", " + ofToString(cases) + " cases]";
				check("raster " + grp + ": programs compile and the loaded path is the selected one", ok);
				check("raster " + grp + ": RASTER stage pixel-identical to legacy", wr.maxD == 0, diffText(wr) + (wr.maxD ? " worst case: " + wrAt + " | per-preset max (raster) [0..3]=" + ofToString(ppMax[0]) + "," + ofToString(ppMax[1]) + "," + ofToString(ppMax[2]) + "," + ofToString(ppMax[3]) + " maxDifferingPixels=" + ofToString(ppN[0]) + "," + ofToString(ppN[1]) + "," + ofToString(ppN[2]) + "," + ofToString(ppN[3]) : std::string()));
				check("raster " + grp + ": FINAL composite pixel-identical to legacy", wo.maxD == 0, diffText(wo) + (wo.maxD ? " worst case: " + woAt : std::string()));
			}
		}
	}
	// mode transitions on ONE pipeline object (row-cache <-> legacy): every step is identical to a never-switched legacy pipeline
	{
		phc::Pipeline ref, sw;
		ref.loadShaders(); ref.allocate(1280, 720, phc::Quality::PiSafe);
		phc::Params look = phc::resolveLook(0, 1, 1); look.autoRange = false;
		phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true;
		bool pathsOk = true; int worst = 0, steps = 0;
		sw.setRasterPath(phc::RasterPath::Legacy); sw.loadShaders(); sw.allocate(1280, 720, phc::Quality::PiSafe);
		for (phc::RasterPath m : { phc::RasterPath::RowCache, phc::RasterPath::Legacy, phc::RasterPath::RowCache, phc::RasterPath::RowCache, phc::RasterPath::Legacy, phc::RasterPath::RowCache }) {
			sw.setRasterPath(m); sw.loadShaders(); sw.allocate(1280, 720, phc::Quality::PiSafe);
			pathsOk = pathsOk && sw.loadedRasterPath() == m;
			drawCoverFit(sw.sourceFbo(), tex, false); drawCoverFit(ref.sourceFbo(), tex, false);
			sw.process(look, 3.0f, 1.f / 30.f, o); ref.process(look, 3.0f, 1.f / 30.f, o);
			const int d = diffDetail(ref.view(phc::View::Raster), sw.view(phc::View::Raster)).maxD; steps++;
			worst = std::max(worst, d);
		}
		check("raster mode transitions on one pipeline (" + ofToString(steps) + " switches): loaded path always the selected one", pathsOk);
		check("raster mode transitions: raster output identical to a never-switched legacy pipeline after every step", worst == 0, "max=" + ofToString(worst));
	}
	// TEMPORAL: 90 consecutive frames (3 s at 30 fps) of the animated raster (row slip, per-cell flicker keys, the 0.5 s slip clock) against legacy, frame by frame, for the two animation-heavy presets
	for (phc::RasterPath variant : { phc::RasterPath::RowCache }) {
		int worstR = 0, worstO = 0, frames = 0;
		for (int preset : { 0, 2 }) {
			phc::Pipeline legacy, var;
			legacy.setRasterPath(phc::RasterPath::Legacy); var.setRasterPath(variant);
			legacy.loadShaders(); var.loadShaders(); legacy.allocate(1280, 720, phc::Quality::PiSafe); var.allocate(1280, 720, phc::Quality::PiSafe);
			phc::Params look = phc::resolveLook(preset, 1, 1); look.autoRange = false;
			phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
			for (int i = 0; i < 90; i++) {
				const float t = 0.5f + float(i) / 30.f;
				drawCoverFit(legacy.sourceFbo(), tex, false); drawCoverFit(var.sourceFbo(), tex, false);
				legacy.process(look, t, 1.f / 30.f, o); var.process(look, t, 1.f / 30.f, o);
				worstR = std::max(worstR, diffDetail(legacy.view(phc::View::Raster), var.view(phc::View::Raster)).maxD);
				worstO = std::max(worstO, diffDetail(legacy.output(), var.output()).maxD);
				frames++;
			}
		}
		check(std::string("raster ") + phc::rasterPathName(variant) + " temporal sequence (" + ofToString(frames) + " consecutive frames, presets 0 and 2): RASTER stage and FINAL composite identical to legacy on every frame", worstR == 0 && worstO == 0, "maxRaster=" + ofToString(worstR) + " maxFinal=" + ofToString(worstO));
	}
	// ---- PiSafe contour resolution (current | balanced | aggressive) -------------------------------------------------------------------------------------------------------
	{
		using phc::ContourLevel;
		const auto chk = [this](const std::string& n, bool ok, const std::string& d = std::string()) { check(n, ok, d); };
		const auto same = [](ofFbo& a, ofFbo& b) { int m = 0; double mean = 0; diffStats(a, b, m, mean); return m == 0; };
		// (1) the unset level IS `current` (raster stage and final composite)
		{
			phc::Pipeline u, c; c.setContourLevel(ContourLevel::Current); u.loadShaders(); c.loadShaders(); u.allocate(1280, 720, phc::Quality::PiSafe); c.allocate(1280, 720, phc::Quality::PiSafe);
			bool ok = true;
			for (int preset = 0; preset < phc::kPresetCount; preset++) {
				phc::Params look = phc::resolveLook(preset, 1, 1); look.autoRange = false; phc::Pipeline::Options o; o.seed = 7; o.persistence = false;
				drawSynthetic(u.sourceFbo()); drawSynthetic(c.sourceFbo()); u.process(look, 3.f, 1.f / 30.f, o); c.process(look, 3.f, 1.f / 30.f, o);
				ok = ok && same(u.view(phc::View::Raster), c.view(phc::View::Raster)) && same(u.output(), c.output());
			}
			chk("contour ladder: level unset and `current` render identically (all presets)", ok && u.contourWidth() == 640 && u.contourHeight() == 360);
		}
		// (2) target sizes, effective level, Desktop ignores the level
		for (const auto& r : { std::pair<int,int>{1280, 720}, {960, 540}, {853, 480} }) {
			bool ok = true; std::string d;
			for (ContourLevel c : kContourLevels) {
				phc::Pipeline p; p.setContourLevel(c); p.loadShaders(); p.allocate(r.first, r.second, phc::Quality::PiSafe);
				int ew, eh; phc::contourTargetSize(r.first, r.second, phc::Quality::PiSafe, c, ew, eh);
				ok = ok && p.effectiveContourLevel() == c && p.contourWidth() == ew && p.contourHeight() == eh && ew >= 8 && eh >= 8;
				d += std::string(phc::contourLevelName(c)) + "=" + ofToString(p.contourWidth()) + "x" + ofToString(p.contourHeight()) + " ";
			}
			chk("contour ladder: PiSafe " + ofToString(r.first) + "x" + ofToString(r.second) + ": requested == effective and the target is the computed size", ok, d);
		}
		{
			phc::Pipeline pa, pb; pa.setContourLevel(ContourLevel::Aggressive); pa.loadShaders(); pa.allocate(1280, 720, phc::Quality::Desktop); pb.loadShaders(); pb.allocate(1280, 720, phc::Quality::Desktop);
			phc::Params look = phc::resolveLook(0, 1, 1); look.autoRange = false; phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
			drawSynthetic(pa.sourceFbo()); drawSynthetic(pb.sourceFbo()); pa.process(look, 3.f, 1.f / 30.f, o); pb.process(look, 3.f, 1.f / 30.f, o);
			chk("contour ladder: Desktop quality ignores the level (effective current, full-resolution contour, output identical to an unset Desktop pipeline)",
				pa.requestedContourLevel() == ContourLevel::Aggressive && pa.effectiveContourLevel() == ContourLevel::Current && pa.contourWidth() == 1280 && pa.contourHeight() == 720 && same(pa.output(), pb.output()));
		}
		// (3) row-cache is preserved at EVERY level: row-cache raster == legacy raster pixel for pixel on the same (reduced) contour; GL state restored by process()
		for (ContourLevel c : kContourLevels) {
			phc::Pipeline pl, pr; pl.setContourLevel(c); pr.setContourLevel(c); pr.setRasterPath(phc::RasterPath::RowCache);
			pl.loadShaders(); pr.loadShaders(); pl.allocate(1280, 720, phc::Quality::PiSafe); pr.allocate(1280, 720, phc::Quality::PiSafe);
			int worstR = 0, worstF = 0, n = 0; bool glOk = true;
			for (int preset = 0; preset < 4; preset++) for (float t : { 1.25f, 3.0f, 7.7f }) {
				phc::Params look = phc::resolveLook(preset, 1, 1); look.autoRange = false; phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
				drawSynthetic(pl.sourceFbo()); drawSynthetic(pr.sourceFbo());
				GLint fb0, vp0[4]; GLboolean bl0 = glIsEnabled(GL_BLEND), sc0 = glIsEnabled(GL_SCISSOR_TEST), de0 = glIsEnabled(GL_DEPTH_TEST); GLint pg0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb0); glGetIntegerv(GL_VIEWPORT, vp0); glGetIntegerv(GL_CURRENT_PROGRAM, &pg0);
				pl.process(look, t, 1.f / 30.f, o); pr.process(look, t, 1.f / 30.f, o);
				GLint fb1, vp1[4], pg1; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb1); glGetIntegerv(GL_VIEWPORT, vp1); glGetIntegerv(GL_CURRENT_PROGRAM, &pg1);
				glOk = glOk && fb0 == fb1 && pg0 == pg1 && vp0[0] == vp1[0] && vp0[1] == vp1[1] && vp0[2] == vp1[2] && vp0[3] == vp1[3] && bl0 == glIsEnabled(GL_BLEND) && sc0 == glIsEnabled(GL_SCISSOR_TEST) && de0 == glIsEnabled(GL_DEPTH_TEST);
				int mr, mf; double dm;
				diffStats(pl.view(phc::View::Raster), pr.view(phc::View::Raster), mr, dm); diffStats(pl.output(), pr.output(), mf, dm);
				worstR = std::max(worstR, mr); worstF = std::max(worstF, mf); n++;
			}
			chk(std::string("contour ladder ") + phc::contourLevelName(c) + ": row-cache stays pixel-identical to the legacy raster on the same contour (RASTER and FINAL, " + ofToString(n) + " cases) and the pipeline restores GL state",
				worstR == 0 && worstF == 0 && glOk && pr.loadedRasterPath() == phc::RasterPath::RowCache, "maxRaster=" + ofToString(worstR) + " maxFinal=" + ofToString(worstF) + " glRestored=" + ofToString(glOk));
		}
		// (4) allocation failure of a reduced target falls back to current (identical to a current pipeline); recovery when the fault clears
		for (ContourLevel c : { ContourLevel::Balanced, ContourLevel::Aggressive }) {
			phc::Pipeline pf, pc; pf.setContourLevel(c); pf.failReducedContourForTesting(true); pc.setContourLevel(ContourLevel::Current);
			pf.setRasterPath(phc::RasterPath::RowCache); pc.setRasterPath(phc::RasterPath::RowCache);
			pf.loadShaders(); pc.loadShaders(); pf.allocate(1280, 720, phc::Quality::PiSafe); pc.allocate(1280, 720, phc::Quality::PiSafe);
			phc::Params look = phc::resolveLook(0, 1, 1); look.autoRange = false; phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
			drawSynthetic(pf.sourceFbo()); drawSynthetic(pc.sourceFbo()); pf.process(look, 3.f, 1.f / 30.f, o); pc.process(look, 3.f, 1.f / 30.f, o);
			const bool identical = same(pf.output(), pc.output());
			chk(std::string("contour ladder fallback: ") + phc::contourLevelName(c) + " target unavailable -> effective current (640x360), pipeline usable, row-cache intact, output identical to current",
				pf.requestedContourLevel() == c && pf.effectiveContourLevel() == ContourLevel::Current && pf.contourWidth() == 640 && pf.contourHeight() == 360 && pf.usable() && pf.loadedRasterPath() == phc::RasterPath::RowCache && identical);
			pf.failReducedContourForTesting(false); pf.allocate(1280, 720, phc::Quality::PiSafe);
			chk(std::string("contour ladder fallback: ") + phc::contourLevelName(c) + " recovers on the next allocate() once the fault clears", pf.effectiveContourLevel() == c && pf.contourWidth() == (c == ContourLevel::Balanced ? 480 : 320));
		}
		// (5) repeated activation and level transitions: no leaked contour target, right size every time, final state identical to a fresh pipeline
		{
			phc::Pipeline p; p.setRasterPath(phc::RasterPath::RowCache); p.loadShaders();
			int cycles = 0, leaked = 0, wrong = 0;
			for (int i = 0; i < 60; i++) {
				const ContourLevel c = kContourLevels[i % 3];
				p.setContourLevel(c); p.allocate(1280, 720, phc::Quality::PiSafe);
				const int ew = c == ContourLevel::Current ? 640 : c == ContourLevel::Balanced ? 480 : 320;
				if (p.contourWidth() != ew || p.effectiveContourLevel() != c) wrong++;
				if (i % 4 == 1) { const unsigned f = p.contourFboId(); p.setContourLevel(kContourLevels[(i + 1) % 3]); p.allocate(1280, 720, phc::Quality::PiSafe); if (p.contourFboId() != f && glIsFramebuffer(f)) leaked++; }   // level change without release
				const unsigned f = p.contourFboId(), tx = p.contourTextureId(); p.release();
				if (glIsFramebuffer(f) || glIsTexture(tx) || p.contourFboId() != 0) leaked++;
				cycles++;
			}
			p.setContourLevel(ContourLevel::Balanced); p.allocate(1280, 720, phc::Quality::PiSafe);
			phc::Pipeline fresh; fresh.setContourLevel(ContourLevel::Balanced); fresh.setRasterPath(phc::RasterPath::RowCache); fresh.loadShaders(); fresh.allocate(1280, 720, phc::Quality::PiSafe);
			phc::Params look = phc::resolveLook(2, 1, 1); look.autoRange = false; phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
			drawSynthetic(p.sourceFbo()); drawSynthetic(fresh.sourceFbo()); p.process(look, 3.f, 1.f / 30.f, o); fresh.process(look, 3.f, 1.f / 30.f, o);
			chk("contour ladder: " + ofToString(cycles) + " allocate/release cycles cycling current/balanced/aggressive (plus level changes without release): contour target right-sized every time, none leaked, final state identical to a fresh pipeline",
				leaked == 0 && wrong == 0 && same(p.output(), fresh.output()), "leaked=" + ofToString(leaked) + " wrong=" + ofToString(wrong));
		}
		// (7) scene-level: the level the scene actually runs equals what the environment asks for (invalid -> current; Desktop quality -> current)
		{
			const char* e = std::getenv("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_CONTOUR");
			const std::string v = e ? e : "";
			ContourLevel want = v == "balanced" ? ContourLevel::Balanced : v == "aggressive" ? ContourLevel::Aggressive : ContourLevel::Current;
			phc::Pipeline& sp = runtime_.phosphorContoursSceneForTesting().pipelineForTesting();
			if (sp.quality() == phc::Quality::Desktop) want = ContourLevel::Current;
			chk("contour ladder: the running scene's effective contour level matches the environment (" + std::string(e ? v : "unset") + ", quality " + (sp.quality() == phc::Quality::PiSafe ? "pisafe" : "desktop") + ")",
				sp.effectiveContourLevel() == want, std::string("effective=") + phc::contourLevelName(sp.effectiveContourLevel()) + " target=" + ofToString(sp.contourWidth()) + "x" + ofToString(sp.contourHeight()));
		}
	}
	// ROW-CACHE HARDENING: automatic fallback, resource cleanup, rollback. Failures are injected through the pipeline's test seam (invalid GLSL for the shader cases, an unavailable float target for the
	// target case). Every fallback must (a) keep the pipeline usable, (b) run the legacy raster and say so, (c) produce output IDENTICAL to a never-failed legacy pipeline, (d) leave no row-cache GL object.
	{
		using TF = phc::Pipeline::TestFail;
		phc::Params look = phc::resolveLook(0, 1, 1); look.autoRange = false;
		phc::Pipeline::Options o; o.seed = 7; o.skipIdleAccum = true; o.persistence = false;
		phc::Pipeline ref; ref.loadShaders(); ref.allocate(1280, 720, phc::Quality::PiSafe);
		auto sameAsLegacy = [&](phc::Pipeline& p, int& worstR, int& worstO) {
			for (float t : { 1.25f, 3.0f, 7.7f }) {
				drawCoverFit(ref.sourceFbo(), tex, false); drawCoverFit(p.sourceFbo(), tex, false);
				ref.process(look, t, 1.f / 30.f, o); p.process(look, t, 1.f / 30.f, o);
				worstR = std::max(worstR, diffDetail(ref.view(phc::View::Raster), p.view(phc::View::Raster)).maxD);
				worstO = std::max(worstO, diffDetail(ref.output(), p.output()).maxD);
			}
		};
		struct Case { TF f; const char* name; bool allocateFirst; };
		const Case cases[] = {
			{ TF::RasterShader, "row-cache raster shader fails to compile", false },
			{ TF::RowShader, "row-cache row-pass shader fails to compile", false },
			{ TF::Target, "float32 row target unavailable (loadShaders then allocate)", false },
			{ TF::Target, "float32 row target unavailable (allocate then loadShaders)", true },
		};
		for (const Case& c : cases) {
			phc::Pipeline p;
			p.setRasterPath(phc::RasterPath::RowCache); p.failRowCacheForTesting(c.f);
			bool loaded;
			if (c.allocateFirst) { p.allocate(1280, 720, phc::Quality::PiSafe); loaded = p.loadShaders(); }
			else { loaded = p.loadShaders(); p.allocate(1280, 720, phc::Quality::PiSafe); }
			int wr = 0, wo = 0; sameAsLegacy(p, wr, wo);
			const bool usable = loaded && p.usable() && p.allocated();
			check(std::string("row-cache fallback: ") + c.name + ": pipeline stays usable and runs the LEGACY raster (reported as executed variant)", usable && p.loadedRasterPath() == phc::RasterPath::Legacy && !p.rowCacheFallbackReason().empty(), "reason='" + p.rowCacheFallbackReason() + "' status=" + p.status());
			check(std::string("row-cache fallback: ") + c.name + ": RASTER stage and FINAL composite identical to a never-failed legacy pipeline", wr == 0 && wo == 0, "maxRaster=" + ofToString(wr) + " maxFinal=" + ofToString(wo));
			check(std::string("row-cache fallback: ") + c.name + ": no row-cache GL object is left allocated", p.rowCacheFboId() == 0 && p.rowCacheTextureId() == 0);
			// recovery: the fallback is not sticky across loadShaders() once the fault is gone
			p.failRowCacheForTesting(TF::None);
			const bool again = p.loadShaders();
			p.allocate(1280, 720, phc::Quality::PiSafe);
			int wr2 = 0, wo2 = 0; sameAsLegacy(p, wr2, wo2);
			check(std::string("row-cache fallback: ") + c.name + ": after the fault clears, loadShaders() restores row-cache (output still identical)", again && p.loadedRasterPath() == phc::RasterPath::RowCache && p.rowCacheFallbackReason().empty() && p.rowCacheFboId() != 0 && wr2 == 0 && wo2 == 0, "maxRaster=" + ofToString(wr2) + " maxFinal=" + ofToString(wo2));
		}
		// healthy row-cache: no fallback reported
		{
			phc::Pipeline p; p.setRasterPath(phc::RasterPath::RowCache); p.loadShaders(); p.allocate(1280, 720, phc::Quality::PiSafe);
			check("row-cache healthy: executed path is row-cache and no fallback is reported", p.loadedRasterPath() == phc::RasterPath::RowCache && p.rowCacheFallbackReason().empty());
		}
		// RESOURCE CLEANUP / REPEATED ACTIVATION: allocate -> release cycles (deactivate / activate) must free the row target every time and never leave more than one.
		{
			phc::Pipeline p; p.setRasterPath(phc::RasterPath::RowCache); p.loadShaders();
			int cycles = 0, leaked = 0, notAllocated = 0, wrongPath = 0; unsigned maxIds = 0;
			for (int i = 0; i < 60; i++) {
				p.allocate(1280, 720, phc::Quality::PiSafe);
				const unsigned fbo = p.rowCacheFboId(), tx = p.rowCacheTextureId();
				if (!fbo || !tx || !glIsFramebuffer(fbo) || !glIsTexture(tx)) notAllocated++;
				if (p.loadedRasterPath() != phc::RasterPath::RowCache) wrongPath++;
				if (i % 5 == 0) { phc::Params l2 = phc::resolveLook(i % 4, 1, 1); l2.autoRange = false; drawCoverFit(p.sourceFbo(), tex, false); p.process(l2, 1.f + i * 0.1f, 1.f / 30.f, o); }
				if (i % 7 == 3) { p.allocate(1280, 720, phc::Quality::PiSafe); const unsigned f2 = p.rowCacheFboId(); if (f2 != fbo && glIsFramebuffer(fbo)) leaked++; }   // re-allocate without release (resize): the old target must be gone
				const unsigned liveF = p.rowCacheFboId(), liveT = p.rowCacheTextureId();
				p.release();
				if (glIsFramebuffer(liveF) || glIsTexture(liveT) || p.rowCacheFboId() != 0) leaked++;
				cycles++; maxIds = std::max(maxIds, fbo);
			}
			check("row-cache resources: " + ofToString(cycles) + " allocate/release (deactivate/activate) cycles: row target created every time, freed on every release, none leaked", notAllocated == 0 && leaked == 0 && wrongPath == 0, "notAllocated=" + ofToString(notAllocated) + " leaked=" + ofToString(leaked) + " wrongPath=" + ofToString(wrongPath));
			// after the last release a fresh allocation still renders identically (state fully rebuilt)
			p.allocate(1280, 720, phc::Quality::PiSafe);
			int wr = 0, wo = 0; sameAsLegacy(p, wr, wo);
			check("row-cache resources: after repeated activation the pipeline renders identically to legacy", wr == 0 && wo == 0 && p.loadedRasterPath() == phc::RasterPath::RowCache, "maxRaster=" + ofToString(wr) + " maxFinal=" + ofToString(wo));
			// permanent release (shutdown) leaves nothing
			const unsigned lf = p.rowCacheFboId(), lt = p.rowCacheTextureId();
			p.release();
			check("row-cache resources: release() (shutdown) frees the row target", lf != 0 && !glIsFramebuffer(lf) && !glIsTexture(lt) && p.rowCacheFboId() == 0);
		}
		// MODE TRANSITIONS AWAY FROM ROW-CACHE free its target and program; RASTER=legacy is an explicit rollback
		{
			phc::Pipeline p; p.setRasterPath(phc::RasterPath::RowCache); p.loadShaders(); p.allocate(1280, 720, phc::Quality::PiSafe);
			const unsigned f1 = p.rowCacheFboId(), t1 = p.rowCacheTextureId();
			p.setRasterPath(phc::RasterPath::Legacy); p.loadShaders(); p.allocate(1280, 720, phc::Quality::PiSafe);
			int wr = 0, wo = 0; sameAsLegacy(p, wr, wo);
			check("row-cache -> legacy (explicit rollback): legacy raster runs, row target and program freed, output identical", p.loadedRasterPath() == phc::RasterPath::Legacy && p.rowCacheFallbackReason().empty() && p.rowCacheFboId() == 0 && f1 != 0 && !glIsFramebuffer(f1) && !glIsTexture(t1) && wr == 0 && wo == 0);
		}
	}
}

void PhosphorContoursHarness::step(float dt) {
	(void)dt;
	if (phase_ == 99) return;
	frame_++;
	PhosphorContoursScene& scene = runtime_.phosphorContoursSceneForTesting();
	switch (phase_) {
	case 0: // settled in the scene
		if (idleOn(kPhcId) && frame_ > 150) {
			const HudFrameData& f = runtime_.currentHudFrameData();
			check("starts in phosphor-contours, health Ready", f.scene.health == SceneHealth::Ready, "health=" + ofToString((int)f.scene.health));
			check("shaders compiled; targets allocated at native 1280x720", scene.pipelineUsableForTesting() && scene.pipelineAllocatedForTesting() && scene.pipelineWidthForTesting() == 1280);
			check("mode 1/4 (TOPOLOGY) published as the scene mode", modeIndex() == 0 && f.scene.mode && f.scene.mode->count == 4 && f.scene.mode->displayName == "TOPOLOGY");
			scene.enableGlStateProbeForTesting();
			check("TOPOLOGY selects the Hybrid structure algorithm", scene.algorithmForTesting() == phc::Algorithm::Hybrid);
			{
				const float lo = scene.pipelineForTesting().rangeLo(), hi = scene.pipelineForTesting().rangeHi();
				check("auto tonal range measured (span >= 0.2, inside [0,1])", hi - lo >= 0.199f && lo >= 0.f && hi <= 1.001f, ofToString(lo, 2) + ".." + ofToString(hi, 2));
			}
			check("selector rows published: DENSITY MEDIUM 2/3, DECAY TRAIL 2/3", metricValue("scene.contours.metric.c0_label") == "DENSITY" && metricValue("scene.contours.metric.c0_value") == "MEDIUM" && metricValue("scene.contours.metric.c0_pos") == "2/3"
				&& metricValue("scene.contours.metric.c1_label") == "DECAY" && metricValue("scene.contours.metric.c1_value") == "TRAIL" && metricValue("scene.contours.metric.c1_pos") == "2/3");
			check("scene advertises exactly two option axes (DENSITY, DECAY) of 3 steps", runtime_.sceneManagerForTesting().activeOptionAxisCount() == 2);
			check("media title comes from the canonical video snapshot", f.scene.mediaName.has_value());
			capture("01_reference_dense_a");
			mediaBefore_ = mediaId(); clearsBefore_ = scene.historyClearsForTesting();
			runtime_.keyPressed('n'); // canonical NEXT MEDIA
			phase_ = 1; frame_ = 0;
		}
		if (frame_ > 1800) { check("phosphor-contours became active", false, "timeout"); phase_ = 99; ofExit(1); }
		break;
	case 1: // media change -> different content, history cleared
		if (frame_ >= 120) {
			check("NEXT MEDIA changed the canonical media id", mediaId() != mediaBefore_, mediaBefore_ + " -> " + mediaId());
			check("history cleared on media change", scene.historyClearsForTesting() > clearsBefore_, "clears " + ofToString(clearsBefore_) + " -> " + ofToString(scene.historyClearsForTesting()));
			capture("02_reference_dense_other_media");
			runtime_.keyPressed('m'); phase_ = 2; frame_ = 0; k_ = 1;
		}
		break;
	case 2: // NEXT MODE x4 -> 2/4, 3/4, 4/4, wraps 1/4
		if (frame_ >= 40) {
			const int want = k_ % 4;
			check("NEXT MODE #" + ofToString(k_) + " -> mode " + ofToString(want + 1) + "/4 (wraps)", modeIndex() == want, "idx=" + ofToString(modeIndex()));
			check("mode " + ofToString(want + 1) + " selects algorithm " + std::string(phc::algorithmName(scene.algorithmForTesting())),
				scene.algorithmForTesting() == ((want == 1 || want == 3) ? phc::Algorithm::Isophote : (want == 2 ? phc::Algorithm::RasterRelief : phc::Algorithm::Hybrid)));
			if (k_ == 1) capture("03_isolines");
			if (k_ == 2) capture("04_scanlines");
			if (k_ == 3) capture("04b_strata");
			if (k_ >= 4) { phase_ = 3; frame_ = 0; runtime_.keyPressed('2'); break; }
			k_++; runtime_.keyPressed('m'); frame_ = 0;
		}
		break;
	case 3: // selector axes through the production port, then reseed + reset
		if (frame_ == 1) {
			SceneManager& sm = runtime_.sceneManagerForTesting();
			bool ok = sm.dispatchSceneOption(0, +1);          // DENSITY MEDIUM -> DENSE
			const int d1 = scene.densityForTesting(); const float lv1 = scene.lookForTesting().levels;
			ok = sm.dispatchSceneOption(0, +1) && ok;         // DENSE -> SPARSE (wraps)
			const int d2 = scene.densityForTesting(); const float lv2 = scene.lookForTesting().levels;
			ok = sm.dispatchSceneOption(1, -1) && ok;         // DECAY TRAIL -> CRISP
			const int c1 = scene.decayForTesting(); const float tau1 = scene.lookForTesting().persistenceTau;
			ok = sm.dispatchSceneOption(1, -1) && ok;         // CRISP -> SMEAR (wraps)
			const int c2 = scene.decayForTesting(); const float tau2 = scene.lookForTesting().persistenceTau;
			check("option axes step through SceneManager::dispatchSceneOption", ok);
			check("DENSITY wraps MEDIUM->DENSE->SPARSE and scales line count (dense > sparse)", d1 == 2 && d2 == 0 && lv1 > lv2, "levels " + ofToString(lv1) + " vs " + ofToString(lv2));
			check("DECAY wraps TRAIL->CRISP->SMEAR and scales persistence (smear > crisp)", c1 == 0 && c2 == 2 && tau2 > tau1, "tau " + ofToString(tau1) + " vs " + ofToString(tau2));
			check("invalid axis rejected", !sm.dispatchSceneOption(2, +1));
		}
		if (frame_ == 12) {
			check("HUD rows show SPARSE 1/3 and SMEAR 3/3", metricValue("scene.contours.metric.c0_value") == "SPARSE" && metricValue("scene.contours.metric.c0_pos") == "1/3"
				&& metricValue("scene.contours.metric.c1_value") == "SMEAR" && metricValue("scene.contours.metric.c1_pos") == "3/3");
			capture("05b_sparse_smear");
		}
		if (frame_ >= 20) {
			check("Regenerate reseeds (seed 1 -> 2)", scene.seedForTesting() == 2, "seed=" + ofToString(scene.seedForTesting()));
			runtime_.keyPressed('1');
			phase_ = 4; frame_ = 0;
		}
		break;
	case 4:
		if (frame_ >= 10) {
			check("Reset returns to mode 1/4, DENSITY MEDIUM, DECAY TRAIL, seed 1", modeIndex() == 0 && scene.seedForTesting() == 1 && scene.densityForTesting() == 1 && scene.decayForTesting() == 1, "idx=" + ofToString(modeIndex()) + " seed=" + ofToString(scene.seedForTesting()));
			runtime_.keyPressed(']'); phase_ = 5; frame_ = 0;
		}
		break;
	case 5: // away: GPU targets released while inactive
		if (idleOn(runtime_.currentHudFrameData().sceneManager.activeSceneId) && runtime_.currentHudFrameData().sceneManager.activeSceneId != kPhcId && frame_ > 30) {
			check("targets released while another scene is active", !scene.pipelineAllocatedForTesting());
			clearsBefore_ = scene.historyClearsForTesting();
			runtime_.keyPressed('['); phase_ = 6; frame_ = 0;
		}
		if (frame_ > 1800) { check("scene switch away", false, "timeout"); phase_ = 99; ofExit(1); }
		break;
	case 6: // back: reallocated + history cleared
		if (idleOn(kPhcId) && frame_ > 60) {
			check("re-entry re-allocates targets and clears history", scene.pipelineAllocatedForTesting() && scene.historyClearsForTesting() > clearsBefore_);
			check("health Ready after re-entry", runtime_.currentHudFrameData().scene.health == SceneHealth::Ready);
			capture("05_after_reentry");
			scene.resizeForTesting(960, 540);
			phase_ = 7; frame_ = 0;
		}
		if (frame_ > 1800) { check("scene re-entry", false, "timeout"); phase_ = 99; ofExit(1); }
		break;
	case 7: // resize at runtime, then restore; GPU timing
		if (frame_ == 10) {
			check("resize to 960x540 reallocated the pipeline", scene.pipelineWidthForTesting() == 960 && scene.nativeRenderSize().x == 960);
			scene.resizeForTesting(1280, 720);
			scene.pipelineForTesting().setPassTiming(true);
		}
		if (frame_ > 30) { gpuMsSum_ += scene.pipelineForTesting().totalMs(); gpuMsN_++; }
		if (frame_ >= 200) {
			scene.pipelineForTesting().setPassTiming(false);
			check("restored 1280x720", scene.pipelineWidthForTesting() == 1280);
			accumSkipChecks();
			rasterEquivalenceChecks();
			note("GPU pipeline cost at 1280x720 (glFinish-bracketed, EMA): " + ofToString(gpuMsSum_ / std::max(1, gpuMsN_), 2) + " ms/frame on this desktop GPU (NOT Pi)");
			phase_ = 40;
			frame_ = 0;
		}
		break;
	case 40: // shader failure: scene degrades honestly (untreated video), then recovers when shaders reload
		if (frame_ == 1) scene.pipelineForTesting().failShadersForTesting();
		if (frame_ == 20) {
			const HudFrameData& f = runtime_.currentHudFrameData();
			check("simulated shader failure -> health Degraded with a message", f.scene.health == SceneHealth::Degraded && f.scene.message.has_value(), "health=" + ofToString((int)f.scene.health));
			check("simulated shader failure -> pipeline unusable, scene still drawing (no crash)", !scene.pipelineUsableForTesting());
			capture("07_shader_failure_fallback");
			scene.pipelineForTesting().loadShaders();
		}
		if (frame_ == 40) {
			check("shaders reloaded -> health Ready again", runtime_.currentHudFrameData().scene.health == SceneHealth::Ready && scene.pipelineUsableForTesting());
			check("no GL state leak: blend/scissor/depth/viewport/FBO/program identical before and after every scene draw (" + ofToString(scene.glProbeSamplesForTesting()) + " frames probed)",
				scene.glProbeSamplesForTesting() > 100 && scene.glStateMismatchesForTesting() == 0, "mismatches=" + ofToString(scene.glStateMismatchesForTesting()));
			phase_ = seekMedia_.empty() ? 8 : 30;
			frame_ = 0;
		}
		break;
	case 30: { // optional: step NEXT MEDIA (canonical) until the title contains EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_HARNESS_MEDIA
		if (frame_ >= 150) {
			const auto& nm = runtime_.currentHudFrameData().scene.mediaName;
			if (nm && nm->find(seekMedia_) != std::string::npos) {
				capture("06_media_" + seekMedia_);
				check("sought media is shown through the HUD viewport: " + *nm, true);
				phase_ = 8;
			} else if (++seekTries_ > 30) {
				check("sought media '" + seekMedia_ + "' found within 30 NEXT MEDIA steps", false);
				phase_ = 8;
			} else {
				runtime_.keyPressed('n');
				frame_ = 0;
			}
		}
		break;
	}
	case 8:
		note("RESULT: " + ofToString(passes_) + " passed, " + ofToString(failures_) + " failed");
		phase_ = 99;
		ofExit(failures_ == 0 ? 0 : 1);
		break;
	}
}
