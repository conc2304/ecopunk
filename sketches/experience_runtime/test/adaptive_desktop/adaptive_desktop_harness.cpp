// DESKTOP VERIFICATION HARNESS for experimental adaptive quality. Not part of the
// application (it lives outside src/). Drives the real ExperienceRuntime, scenes,
// shared video service and GL, with INJECTED (synthetic) telemetry: nothing here
// measures performance or temperature.
//
// Build and run: test/adaptive_desktop/run.sh   (see that script for the modes)

#include "ExperienceRuntime.h"

#include "ofMain.h"

#include <mach/mach.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_total = 0, g_failures = 0;
void check(bool ok, const std::string& what) {
	g_total++;
	if (!ok) g_failures++;
	(ok ? std::cout : std::cerr) << "[harness] " << (ok ? "ok   " : "FAIL ") << what << std::endl;
}
void info(const std::string& s) { std::cout << "[harness] " << s << std::endl; }

double rssMiB() {
	mach_task_basic_info_data_t i;
	mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
	if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&i), &n) != KERN_SUCCESS) return -1;
	return i.resident_size / 1048576.0;
}
struct GlCounts {
	int textures = 0, fbos = 0, programs = 0;
};
GlCounts glCounts() {
	GlCounts c;
	for (GLuint id = 1; id < 8192; ++id) {
		if (glIsTexture(id)) c.textures++;
		if (glIsFramebuffer(id)) c.fbos++;
		if (glIsProgram(id)) c.programs++;
	}
	return c;
}

ofPixels readBack(ofFbo& f) {
	ofPixels p;
	f.readToPixels(p);
	return p;
}
// Largest per-channel difference; -1 for a size mismatch.
int maxDiff(const ofPixels& a, const ofPixels& b) {
	if (a.size() != b.size() || a.size() == 0) return -1;
	int m = 0;
	for (size_t i = 0; i < a.size(); ++i) m = std::max(m, std::abs(int(a[i]) - int(b[i])));
	return m;
}
double meanDiff(const ofPixels& a, const ofPixels& b) {
	if (a.size() != b.size() || a.size() == 0) return -1;
	double sum = 0;
	for (size_t i = 0; i < a.size(); ++i) sum += std::abs(int(a[i]) - int(b[i]));
	return sum / double(a.size());
}

// ---------------------------------------------------------------------------
// Pipeline-level checks on one real video frame: the retained optimisations and
// the live contour retarget, with identical source, time, seed and parameters.
void pipelineChecks(const ofTexture& video, const std::string& outDir) {
	const int W = 1280, H = 720;
	ofFbo frame;
	frame.allocate(W, H, GL_RGBA);
	frame.begin();
	ofClear(0, 0, 0, 255);
	video.draw(0, 0, W, H);
	frame.end();

	phc::Params look = phc::resolveLook(0, 1, 1);
	look.autoRange = false; // no history-dependent exposure between pipelines

	struct Cfg { phc::RasterPath raster; phc::ContourLevel level; };
	auto make = [&](phc::Pipeline& p, Cfg c) {
		p.setContourLevel(c.level);
		p.setRasterPath(c.raster);
		p.loadShaders();
		p.allocate(W, H, phc::Quality::PiSafe);
	};
	auto render = [&](phc::Pipeline& p, bool skipIdle, bool direct) {
		p.sourceFbo().begin();
		ofDisableAlphaBlending();
		ofSetColor(255);
		frame.draw(0, 0, W, H);
		p.sourceFbo().end();
		phc::Pipeline::Options o;
		o.seed = 7;
		o.skipIdleAccum = skipIdle;
		o.finalToCurrentTarget = direct;
		ofFbo target;
		target.allocate(W, H, GL_RGBA);
		target.begin();
		ofClear(0, 0, 0, 255);
		p.process(look, 3.5f, 1.f / 30.f, o);
		if (!p.finalWasDirect()) { ofSetColor(255); p.output().draw(0, 0, W, H); }
		target.end();
		return readBack(target);
	};

	phc::Pipeline legacy, rows, balanced, moving;
	make(legacy, {phc::RasterPath::Legacy, phc::ContourLevel::Current});
	make(rows, {phc::RasterPath::RowCache, phc::ContourLevel::Current});
	make(balanced, {phc::RasterPath::RowCache, phc::ContourLevel::Balanced});
	make(moving, {phc::RasterPath::RowCache, phc::ContourLevel::Current});
	check(rows.loadedRasterPath() == phc::RasterPath::RowCache, "pipeline: row-cache raster loads (no fallback)");

	const ofPixels ref = render(rows, true, true);
	int lit = 0;
	for (size_t i = 0; i < ref.size(); i += 4) if (ref[i + 1] > 40) lit++;
	check(lit > 1000, "pipeline: reference frame has visible content (" + ofToString(lit) + " lit pixels)");
	const int dRaster = maxDiff(ref, render(legacy, true, true));
	check(dRaster == 0, "pipeline: row-cache equals legacy raster (max diff " + ofToString(dRaster) + ")");
	// Tolerances for the next two are those of the project's earlier harness (8710aee, PhosphorContoursHarness):
	// 8-bit rounding of the tint product, amplified by gain and glow.
	const ofPixels always = render(rows, false, true);
	const int dAccum = maxDiff(ref, always);
	const double mAccum = meanDiff(ref, always);
	check(dAccum >= 0 && dAccum <= 8 && mAccum <= 0.2, "pipeline: skip-idle accumulate matches accumulate-always (max " + ofToString(dAccum) + ", mean " + ofToString(mAccum, 4) + ")");
	const ofPixels copied = render(rows, true, false);
	const int dCopy = maxDiff(ref, copied);
	const double mCopy = meanDiff(ref, copied);
	check(dCopy >= 0 && dCopy <= 2 && mCopy <= 0.05, "pipeline: direct final matches copy path (max " + ofToString(dCopy) + ", mean " + ofToString(mCopy, 4) + ")");

	const ofPixels bal = render(balanced, true, true);
	check(balanced.contourWidth() == 480 && balanced.contourHeight() == 270, "pipeline: fresh balanced target is 480x270");
	const int dTier = maxDiff(ref, bal);
	check(dTier > 0, "pipeline: balanced differs visibly from original (max diff " + ofToString(dTier) + ")");

	check(maxDiff(ref, render(moving, true, true)) == 0, "retarget: starting output equals the reference");
	check(moving.retargetContour(phc::ContourLevel::Balanced) && moving.contourWidth() == 480, "retarget: current -> balanced");
	const int dB = maxDiff(bal, render(moving, true, true));
	check(dB == 0, "retarget: output equals a freshly allocated balanced pipeline (max diff " + ofToString(dB) + ")");
	check(moving.retargetContour(phc::ContourLevel::Current) && moving.contourWidth() == 640 && moving.contourHeight() == 360, "retarget: balanced -> current");
	const int dC = maxDiff(ref, render(moving, true, true));
	check(dC == 0, "retarget: output returns to the reference exactly (max diff " + ofToString(dC) + ")");

	moving.failReducedContourForTesting(true);
	const unsigned id = moving.contourTextureId();
	check(!moving.retargetContour(phc::ContourLevel::Balanced), "retarget: injected allocation failure is reported");
	check(moving.contourWidth() == 640 && moving.effectiveContourLevel() == phc::ContourLevel::Current && moving.contourTextureId() == id,
		"retarget: failure keeps the prior target and level");
	check(maxDiff(ref, render(moving, true, true)) == 0, "retarget: output unchanged after the failure");
	moving.failReducedContourForTesting(false);

	// allocate() over a live target at another level (the stale-size defect).
	moving.retargetContour(phc::ContourLevel::Balanced);
	moving.setContourLevel(phc::ContourLevel::Current);
	moving.allocate(W, H, phc::Quality::PiSafe);
	check(moving.contourWidth() == 640 && moving.contourHeight() == 360, "allocate: a live reduced target is replaced when the level returns to current");

	phc::Pipeline desktop;
	desktop.loadShaders();
	desktop.allocate(W, H, phc::Quality::Desktop);
	check(!desktop.retargetContour(phc::ContourLevel::Balanced) && desktop.contourWidth() == W, "retarget: refused on Desktop quality");

	const GlCounts before = glCounts();
	for (int i = 0; i < 100; ++i) {
		moving.retargetContour(phc::ContourLevel::Balanced);
		render(moving, true, true);
		moving.retargetContour(phc::ContourLevel::Current);
	}
	const GlCounts after = glCounts();
	check(before.textures == after.textures && before.fbos == after.fbos && before.programs == after.programs,
		"retarget x200: GL object counts unchanged (textures " + ofToString(before.textures) + " -> " + ofToString(after.textures)
		+ ", fbos " + ofToString(before.fbos) + " -> " + ofToString(after.fbos) + ")");
	check(glGetError() == GL_NO_ERROR, "pipeline checks left no GL error");

	ofSaveImage(ref, outDir + "/pipeline-original-640x360.png");
	ofSaveImage(bal, outDir + "/pipeline-balanced-480x270.png");
}

// ---------------------------------------------------------------------------
// Optical Lens tiers on ONE real video frame: same seed, mode and animation time for every
// density, so the pictures are directly comparable.
void opticalRenderChecks(const ofTexture& video, const std::string& outDir) {
	const int W = 1280, H = 720;
	ofFbo frame;
	frame.allocate(W, H, GL_RGBA);
	frame.begin();
	ofClear(0, 0, 0, 255);
	video.draw(0, 0, W, H);
	frame.end();

	optlens::OpticalLensRenderer renderer;
	check(renderer.setup(), "optical: renderer shaders load");
	struct Tier { const char* id; float bubbles; int pills; };
	const Tier tiers[] = {{"original", 1.f, 4}, {"balanced", 0.75f, 3}, {"aggressive", 0.5f, 2}};
	for (int mode : {3, 5}) {
		const std::string name = mode == 3 ? "rising_bubbles" : "pill_rows";
		std::vector<optlens::LensArray> layouts;
		ofPixels originalPixels, untouched;
		int originalLenses = 0;
		double originalArea = 0;
		for (int t = -1; t < 3; ++t) { // -1: density never set (the pre-profile path)
			LensDirector d;
			d.setAspect(float(W) / float(H));
			if (t >= 0) { LensDirector::Density density; density.bubbleFraction = tiers[t].bubbles; density.pillsPerRow = tiers[t].pills; d.setDensity(density); }
			d.init(OpticalLensScene::kDefaultSeed, mode);
			d.setAutoCycle(false);
			for (int i = 0; i < 240; ++i) d.update(1.f / 30.f);
			ofFbo target;
			target.allocate(W, H, GL_RGBA);
			target.begin();
			ofClear(0, 0, 0, 255);
			optlens::OpticalLensParams params;
			renderer.draw(frame.getTexture(), d.lenses(), d.count(), params, W, H, {{0.4f, 1.1f, 0.7f, 2.0f}});
			target.end();
			const ofPixels px = readBack(target);
			if (t < 0) { untouched = px; continue; }
			double area = 0; // canvas-height units, visible lenses only
			for (int i = 0; i < d.count(); ++i) {
				const auto& l = d.lenses()[size_t(i)];
				area += l.presence * (3.14159265 * l.radius * l.radius + 4.0 * l.radius * l.halfLength);
			}
			const auto s = renderer.lastStats();
			info("optical " + name + " " + tiers[t].id + ": submitted lenses " + ofToString(s.lenses) + ", lens area " + ofToString(area, 4)
				+ " (canvas-height units), region area fraction " + ofToString(s.regionAreaFraction, 3) + ", path " + ofToString(int(s.path)));
			layouts.push_back(d.lenses());
			if (t == 0) {
				originalPixels = px; originalLenses = s.lenses; originalArea = area;
				check(maxDiff(untouched, px) == 0, name + ": original density renders pixel-identically to no density");
			} else {
				check(s.lenses < originalLenses && area < originalArea, name + " " + tiers[t].id + ": fewer submitted lenses and less area");
				bool same = true;
				for (int i = 0; i < d.count(); ++i) {
					const auto& a = layouts[0][size_t(i)];
					const auto& b = d.lenses()[size_t(i)];
					if (b.presence > 0.f) same = same && a.cx == b.cx && a.cy == b.cy && a.radius == b.radius && a.rotation == b.rotation;
				}
				check(same, name + " " + tiers[t].id + ": surviving lenses keep their layout and motion");
			}
			ofSaveImage(px, outDir + "/optical-" + name + "-" + tiers[t].id + ".png");
		}
	}
	{ // Metaballs: tiles + dedicated shader against the original full-frame merge pass, and the size levels.
		optlens::OpticalLensRenderer fast, full;
		check(fast.setup() && full.setup(), "metaballs: shaders load");
		full.setForceFullFrame(true);
		ofFbo a, b;
		a.allocate(W, H, GL_RGBA);
		b.allocate(W, H, GL_RGBA);
		const float scales[] = {1.f, 0.85f, 0.7f};
		double areaSum[3] = {0, 0, 0}, worstMean = 0, worstArea = 0;
		int worst = 0, frames = 0, tiled = 0;
		for (float dial : {0.f, 0.5f, 1.f}) {
			for (uint32_t seed : {OpticalLensScene::kDefaultSeed, 7u, 91u}) {
				for (int level = 0; level < 3; ++level) {
					LensDirector d;
					d.setAspect(float(W) / float(H));
					d.setDial(4, 0, dial);
					LensDirector::Density density;
					density.metaSizeScale = scales[level];
					d.setDensity(density);
					d.init(seed, 4);
					d.setAutoCycle(false);
					for (int step = 0; step < 4; ++step) {
						for (int i = 0; i < 97; ++i) d.update(1.f / 30.f);
						optlens::OpticalLensParams params;
						params.merge = d.merge(); params.mergeBlend = d.mergeBlend(); params.mergeDepth = d.mergeDepth();
						auto draw = [&](optlens::OpticalLensRenderer& r, ofFbo& to) {
							to.begin();
							ofClear(0, 0, 0, 255);
							r.draw(frame.getTexture(), d.lenses(), d.count(), params, W, H, {{0.4f, 1.1f, 0.7f, 2.0f}});
							to.end();
							return readBack(to);
						};
						const ofPixels ref = draw(full, a), px = draw(fast, b);
						const auto s = fast.lastStats();
						tiled += s.path == optlens::OpticalLensRenderer::Path::MergeTiles ? 1 : 0;
						worst = std::max(worst, maxDiff(ref, px));
						worstMean = std::max(worstMean, meanDiff(ref, px));
						worstArea = std::max(worstArea, double(s.regionAreaFraction));
						areaSum[level] += s.regionAreaFraction;
						++frames;
						if (dial == 0.5f && seed == OpticalLensScene::kDefaultSeed && step == 2)
							ofSaveImage(px, outDir + "/optical-metaballs-" + (level == 0 ? "original" : level == 1 ? "balanced" : "aggressive") + ".png");
					}
				}
			}
		}
		const double per = frames / 3.0;
		info("metaballs: " + ofToString(frames) + " frames, max pixel diff " + ofToString(worst) + ", worst mean " + ofToString(worstMean, 5)
			+ ", tile area mean original " + ofToString(areaSum[0] / per, 3) + " balanced " + ofToString(areaSum[1] / per, 3)
			+ " aggressive " + ofToString(areaSum[2] / per, 3) + ", worst " + ofToString(worstArea, 3));
		check(tiled == frames, "metaballs: every frame used the tile path (" + ofToString(tiled) + "/" + ofToString(frames) + ")");
		// Different arithmetic and geometry than the two-loop full-frame reference: a few levels at isolated pixels. A tile
		// wrongly skipped would lose part of a blob and fail this by far more.
		check(worst >= 0 && worst <= 6 && worstMean <= 0.05, "metaballs: dedicated shader matches the full-frame pass");
		check(areaSum[2] < areaSum[1] && areaSum[1] < areaSum[0] && worstArea < 0.9, "metaballs: smaller levels shade less area");
		check(glGetError() == GL_NO_ERROR, "metaballs: no GL error");
	}
	// Region rendering (per-rectangle lens lists, off-screen culling) against the single full-frame pass over every lens.
	optlens::OpticalLensRenderer reference;
	check(reference.setup(), "optical parity: reference shaders load");
	reference.setForceFullFrame(true);
	renderer.setCullOffscreen(true);
	ofFbo a, b;
	a.allocate(W, H, GL_RGBA);
	b.allocate(W, H, GL_RGBA);
	// A fixed, high-contrast source (independent of the video clock): blocks with hard edges, the worst case for sampling differences.
	ofImage pattern;
	{
		ofPixels p;
		p.allocate(W, H, OF_PIXELS_RGBA);
		for (int y = 0; y < H; ++y)
			for (int x = 0; x < W; ++x) {
				const uint32_t h = uint32_t(x / 9) * 2654435761u ^ uint32_t(y / 9) * 668265263u;
				p.setColor(x, y, ofColor((h >> 24) & 255, (h >> 16) & 255, (h >> 8) & 255));
			}
		pattern.setFromPixels(p);
	}
	for (int mode : {0, 1, 2, 3, 5, 6}) {
		int worst = 0, worstLists = 0, worstShared = 0, frames = 0, regionFrames = 0, perRegion = 0, offscreen = 0;
		double worstMean = 0, area = 0;
		for (float dial : {0.f, 0.3f, 0.5f, 1.f}) {
			for (uint32_t seed : {OpticalLensScene::kDefaultSeed, 7u}) {
				LensDirector d;
				d.setAspect(float(W) / float(H));
				d.setDial(mode, 0, dial);
				d.setDial(mode, 1, mode == 5 ? 0.5f : dial);
				d.init(seed, mode);
				d.setAutoCycle(false);
				for (int step = 0; step < 4; ++step) {
					for (int i = 0; i < 97; ++i) d.update(1.f / 30.f);
					optlens::OpticalLensParams params;
					auto draw = [&](optlens::OpticalLensRenderer& r, ofFbo& to) {
						to.begin();
						ofClear(0, 0, 0, 255);
						r.draw(pattern.getTexture(), d.lenses(), d.count(), params, W, H, {{0.4f, 1.1f, 0.7f, 2.0f}});
						to.end();
						return readBack(to);
					};
					const ofPixels full = draw(reference, a), fast = draw(renderer, b);
					const auto s = renderer.lastStats();
					renderer.setLocalLensLists(false);
					const ofPixels shared = draw(renderer, b);
					renderer.setLocalLensLists(true);
					worstLists = std::max(worstLists, maxDiff(shared, fast));
					worstShared = std::max(worstShared, maxDiff(full, shared));
					worst = std::max(worst, maxDiff(full, fast));
					worstMean = std::max(worstMean, meanDiff(full, fast));
					++frames;
					if (s.path != optlens::OpticalLensRenderer::Path::FullFrame) ++regionFrames;
					perRegion = std::max(perRegion, s.maxLensesPerRegion);
					offscreen = std::max(offscreen, reference.lastStats().lenses - s.lenses);
					area = std::max(area, double(s.regionAreaFraction));
				}
			}
		}
		const std::string name = LensDirector::compositionName(mode);
		info("optical parity " + name + ": frames " + ofToString(frames) + ", region frames " + ofToString(regionFrames) + ", max lenses per region "
			+ ofToString(perRegion) + ", max culled " + ofToString(offscreen) + ", max area " + ofToString(area, 3) + ", max diff " + ofToString(worst)
			+ ", max mean diff " + ofToString(worstMean, 5) + " | full vs all-lens regions " + ofToString(worstShared) + " | all-lens vs local-list regions " + ofToString(worstLists));
		check(worstLists <= 2, name + ": per-rectangle lens lists change nothing");
		check(worstMean <= 0.2, name + ": region rendering stays close to the full-frame pass");
	}
	reference.exit();
	renderer.exit();
	check(glGetError() == GL_NO_ERROR, "optical render checks left no GL error");
}

// ---------------------------------------------------------------------------
// The runtime script: a queue of steps, one advanced per frame.
struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double elapsed)> done; // true = finished
	double timeout = 30.0;
};

class HarnessApp : public ofBaseApp {
public:
	HarnessApp(std::string mode, std::string outDir) : mode_(std::move(mode)), outDir_(std::move(outDir)) {}

	void setup() override {
		if (optical()) runtime_.installOpticalLensProductionScene();
		else runtime_.installPhosphorContoursProductionScene();
		settingsPath_ = outDir_ + "/settings-" + mode_ + ".json";
		runtime_.setInstallationSettingsPath(settingsPath_);
		if (mode_ == "cycles" || mode_ == "optical") {
			// Shortened, TEST-ONLY timings so that many changes fit in one run.
			adaptive::Config c = adaptive::AdaptiveQualityRuntime::defaultRuntimeConfig();
			c.activationWarmupSeconds = 1.0;
			c.degradeWindowSeconds = 2.0;
			c.recoverWindowSeconds = 3.0;
			c.thermalSustainSeconds = 2.0;
			c.thermalRecoverSeconds = 3.0;
			c.stepDownDwellSeconds = 2.0;
			c.stepUpDwellSeconds = 3.0;
			c.retryDelaySeconds = 1.0;
			c.maxTransitionsPerWindow = 1000;
			runtime_.setAdaptiveConfigForTesting(c);
		}
		if (mode_ != "real") {
			runtime_.setAdaptiveMetricsOverrideForTesting([this](double now) {
				adaptive::Metrics m;
				if (frameMs_ > 0) {
					const bool spike = spikes_ && std::fmod(now, 1.0) < 0.04;
					m.frameTimeMs = adaptive::Reading{spike ? 250.0 : frameMs_, now};
				}
				if (tempC_ > 0) m.tempC = adaptive::Reading{tempC_, now};
				return m;
			});
			info("telemetry is INJECTED (synthetic) in this run");
		}
		runtime_.setup();
		if (mode_ == "off") buildOff();
		else if (mode_ == "cycles") buildCycles();
		else if (mode_ == "defaults") buildDefaults();
		else if (mode_ == "optical") buildOptical();
		else if (mode_ == "optical-off") buildOpticalOff();
		else buildReal();
	}

	void update() override {
		if (finished_) return;
		if (!pendingKeys_.empty()) { // between frames, like a real key event
			runtime_.keyPressed(pendingKeys_.front());
			pendingKeys_.pop_front();
		}
		GLint fboBefore = 0, fboAfter = 0, vpBefore[4], vpAfter[4];
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fboBefore);
		glGetIntegerv(GL_VIEWPORT, vpBefore);
		const int appliedBefore = counters().applied;
		runtime_.update(ofGetLastFrameTime());
		if (counters().applied != appliedBefore) {
			glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fboAfter);
			glGetIntegerv(GL_VIEWPORT, vpAfter);
			check(fboBefore == fboAfter && std::memcmp(vpBefore, vpAfter, sizeof(vpBefore)) == 0, "apply left framebuffer binding and viewport unchanged");
			const GLenum err = glGetError();
			if (err != GL_NO_ERROR) check(false, "GL error after apply: " + ofToString(int(err)));
		}
		runSteps();
	}

	void draw() override {
		if (finished_) return;
		runtime_.draw();
		if (!shot_.empty()) {
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(outDir_ + "/" + shot_);
			info("screenshot " + shot_);
			shot_.clear();
		}
	}

	void exit() override { runtime_.exit(); }

private:
	using R = adaptive::AdaptiveQualityRuntime;

	PhosphorContoursScene& scene() { return runtime_.phosphorContoursForTesting(); }
	phc::Pipeline& pipe() { return scene().pipelineForTesting(); }
	R::Counters counters() const { return runtime_.adaptiveQuality() ? runtime_.adaptiveQuality()->counters() : R::Counters{}; }
	R::Snapshot snap() const { return runtime_.adaptiveQuality() ? runtime_.adaptiveQuality()->snapshot() : R::Snapshot{}; }
	std::string activeScene() const { return runtime_.currentHudFrameData().sceneManager.activeSceneId; }
	bool idle() const { return runtime_.currentHudFrameData().sceneManager.transitionPhase == SceneTransitionPhase::Idle; }
	std::string sizeText() { return ofToString(pipe().contourWidth()) + "x" + ofToString(pipe().contourHeight()); }

	void setProfile(const std::string& v) {
		installation::Request r;
		r.kind = installation::Request::Kind::SetPerformanceProfile;
		r.text = v;
		check(runtime_.submitInstallationRequest(r).accepted, "setting performanceProfile = " + v);
	}
	std::string savedProfile() const {
		if (!ofFile::doesFileExist(settingsPath_, false)) return "";
		const ofJson j = ofLoadJson(settingsPath_);
		return j.value("renderQuality", std::string());
	}
	std::string settingsText() const { return ofBufferFromFile(settingsPath_).getText(); }

	void telemetry(double frameMs, double tempC, bool spikes = false) { frameMs_ = frameMs; tempC_ = tempC; spikes_ = spikes; }

	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		steps_.push_back(Step{std::move(name), std::move(enter), std::move(done), timeout});
	}
	void act(std::string name, std::function<void()> f) { step(std::move(name), std::move(f), [](double) { return true; }); }
	void hold(std::string name, double seconds, std::function<void()> enter) {
		step(std::move(name), std::move(enter), [seconds](double e) { return e >= seconds; }, seconds + 30.0);
	}
	void untilContour(const std::string& name, int width, std::function<void()> enter, double timeout = 30.0) {
		step(name, std::move(enter), [this, width](double) { return idle() && pipe().contourWidth() == width; }, timeout);
	}
	void waitScene(const std::string& id, int key) {
		step("switch to " + id, [this, key] { pendingKeys_.push_back(key); }, [this, id](double e) { return e > 0.5 && idle() && activeScene() == id; });
	}

	void runSteps() {
		const double now = ofGetElapsedTimef();
		if (steps_.empty()) { finish(); return; }
		Step& s = steps_.front();
		if (!entered_) {
			entered_ = true;
			stepStart_ = now;
			info("-- " + s.name);
			if (s.enter) s.enter();
			return; // done() is evaluated from the next frame
		}
		const double elapsed = now - stepStart_;
		const bool done = s.done(elapsed);
		if (!done && elapsed < s.timeout) return;
		if (!done) check(false, "step timed out: " + s.name);
		steps_.pop_front();
		entered_ = false;
	}

	void finish() {
		finished_ = true;
		std::cout << "[harness] RESULT mode=" << mode_ << " " << (g_total - g_failures) << "/" << g_total << " checks passed" << std::endl;
		ofExit(g_failures == 0 ? 0 : 1);
	}

	void waitForVideo() {
		step("wait for video and the Contours scene", nullptr, [this](double e) {
			return e > 3.0 && idle() && activeScene() == "phosphor-contours" && runtime_.videoForTesting().currentTexture() != nullptr;
		});
	}

	// Resource and video identity bookkeeping around quality changes.
	struct Probe {
		const void* service = nullptr;
		uint64_t activations = 0;
		std::string media;
		double position = -1;
		unsigned texture = 0;
	};
	Probe probe() const {
		Probe p;
		const VideoPlaybackService& v = runtime_.videoForTesting();
		p.service = &v;
		p.activations = v.activationCount();
		const VideoPlaybackStatus st = v.status();
		p.media = st.mediaId.value_or("");
		p.position = st.positionSeconds.value_or(-1.0f);
		if (const ofTexture* t = v.currentTexture()) p.texture = t->texData.textureID;
		return p;
	}
	static std::string text(const Probe& p) {
		return "media=" + p.media + " activation=" + ofToString(p.activations) + " position=" + ofToString(p.position, 2) + "s tex=" + ofToString(p.texture);
	}
	std::string sceneState() const {
		const SceneHudStatus& s = runtime_.currentHudFrameData().scene;
		std::string out = s.mode ? s.mode->modeId : "?";
		if (s.semantic) for (const auto& m : s.semantic->metrics) {
			if (m.metricId.find("_value") != std::string::npos && m.valueId) out += "," + *m.valueId;
		}
		const SceneFrame& f = runtime_.currentHudFrameData().sceneFrame;
		return out + " " + ofToString(f.nativeSize.x) + "x" + ofToString(f.nativeSize.y);
	}

	// ---- Optical Lens, experimental profiles registered (shortened timings) ----
	bool optical() const { return mode_.compare(0, 7, "optical") == 0; }
	OpticalLensScene& lens() { return runtime_.opticalLensForTesting(); }
	int visible() { return lens().activeLensCountForTesting(); }
	int submitted() { return lens().renderStatsForTesting().lenses; }
	void waitOptical() {
		step("wait for video and Optical Lens", nullptr, [this](double e) {
			return e > 3.0 && idle() && activeScene() == "optical-lens" && runtime_.videoForTesting().currentTexture() != nullptr;
		});
	}
	void toMode(const std::string& id) {
		step("mode " + id, [this, id] { check(lens().selectMode(id), "select " + id); },
			[this, id](double e) { return e > 1.0 && lens().qualityCapabilityKey() == id; });
	}
	std::string diag() {
		const auto s = snap();
		return "[" + s.capability + "] setting " + s.setting + ", effective " + s.effectiveProfileId + (s.fallback ? " (fallback)" : "")
			+ (s.experimental ? " (experimental)" : "") + ", eligible " + ofToString(s.eligibleProfiles) + ", visible " + ofToString(visible())
			+ ", submitted " + ofToString(submitted()) + ", region area " + ofToString(lens().renderStatsForTesting().regionAreaFraction, 3);
	}
	// After the fades settle, the visible and submitted counts must match.
	void fixedCase(const std::string& setting, const std::string& profile, bool fallback, int lenses, const std::string& shot = "") {
		hold("fixed " + setting, 6.0, [this, setting] { setProfile(setting); });
		act("check " + setting, [this, setting, profile, fallback, lenses, shot] {
			info(diag());
			const auto s = snap();
			check(s.mode == R::Mode::Fixed && s.effectiveProfileId == profile && s.fallback == fallback,
				s.capability + " " + setting + " -> " + profile + (fallback ? " (fallback)" : ""));
			// Wholly off-screen lenses are not submitted, so submitted may be below visible; the authored density also keeps submitting
			// bubbles that are still fading (presence above zero), which the reduced profiles cut off.
			if (lenses >= 0) check(visible() == lenses && submitted() > 0 && (profile == "original" || submitted() <= lenses),
				s.capability + " " + setting + ": " + ofToString(lenses) + " lenses visible, " + ofToString(submitted()) + " submitted");
			if (!shot.empty()) shot_ = shot;
		});
		if (!shot.empty()) hold("capture", 0.3, nullptr);
	}
	void untilProfile(const std::string& name, const std::string& profile, std::function<void()> enter) {
		step(name, std::move(enter), [this, profile](double) { return snap().effectiveProfileId == profile && !snap().pending; }, 40.0);
	}

	void buildOptical() {
		waitOptical();
		act("render checks", [this] { opticalRenderChecks(*runtime_.videoForTesting().currentTexture(), outDir_); });
		act("baseline", [this] {
			info(diag());
			check(snap().mode == R::Mode::Active && snap().capability == "portrait_capsule" && snap().eligibleProfiles == 1 && snap().effectiveProfileId == "original",
				"dynamic active on a single-tier mode");
			start_ = ofGetElapsedTimef();
			atRequest_ = probe();
		});
		fixedCase("performance", "original", true, -1);
		toMode("rising_bubbles");
		fixedCase("performance", "aggressive", false, 4, "runtime-bubbles-performance.png");
		fixedCase("balanced", "balanced", false, 6, "runtime-bubbles-balanced.png");
		fixedCase("original", "original", false, 8, "runtime-bubbles-original.png");
		act("minimum count: BUBBLES dial to its lowest", [this] { for (int i = 0; i < 12; ++i) lens().stepOption(1, -1); });
		fixedCase("original", "original", false, 3);
		fixedCase("balanced", "balanced", false, 3);
		fixedCase("performance", "aggressive", false, 3);
		act("restore dial", [this] { for (int i = 0; i < 6; ++i) lens().stepOption(1, 1); });
		fixedCase("original", "original", false, 8);
		act("choose performance", [this] { setProfile("performance"); });
		toMode("pill_rows");
		fixedCase("performance", "aggressive", false, 12, "runtime-pills-performance.png");
		fixedCase("balanced", "balanced", false, 18, "runtime-pills-balanced.png");
		fixedCase("original", "original", false, 24, "runtime-pills-original.png");
		act("choose performance", [this] { setProfile("performance"); failedBefore_ = counters().failed; });
		for (const char* m : {"bounce", "portrait_capsule", "specimen_lens", "drift_field"}) {
			toMode(m);
			fixedCase("performance", "original", true, -1);
		}
		toMode("metaballs");
		fixedCase("performance", "aggressive", false, 7, "runtime-metaballs-performance.png");
		fixedCase("balanced", "balanced", false, 7, "runtime-metaballs-balanced.png");
		fixedCase("original", "original", false, 7, "runtime-metaballs-original.png");
		act("choose performance", [this] { setProfile("performance"); });
		act("single-tier modes", [this] { check(counters().failed == failedBefore_, "unsupported tiers are not failures"); });

		// Dynamic after a fixed pin, entered on a single-tier mode.
		toMode("drift_field");
		act("dynamic on a single-tier mode", [this] { telemetry(33.3, 55.0); setProfile("dynamic"); });
		toMode("pill_rows");
		hold("settle", 5.0, nullptr);
		act("check", [this] {
			info(diag());
			check(snap().mode == R::Mode::Active && snap().effectiveProfileId == "original" && visible() == 24, "dynamic starts at original on the first multi-tier mode");
			settingsBefore_ = settingsText();
		});
		for (int k = 1; k <= 3; ++k) {
			const std::string tag = "cycle " + ofToString(k);
			untilProfile(tag + ": load -> balanced", "balanced", [this] { telemetry(60.0, 55.0); });
			untilProfile(tag + ": load -> aggressive", "aggressive", nullptr);
			hold(tag + ": fade", 6.0, [this] { telemetry(40.0, 69.0); });
			act(tag + ": check", [this, tag] { info(diag()); check(visible() == 12 && submitted() > 0 && submitted() <= 12, tag + ": 12 pills at aggressive"); });
			untilProfile(tag + ": healthy -> balanced", "balanced", [this] { telemetry(33.3, 55.0); });
			untilProfile(tag + ": healthy -> original", "original", nullptr);
		}
		untilProfile("lower again", "balanced", [this] { telemetry(60.0, 55.0); });
		act("hold level", [this] { telemetry(40.0, 69.0); });
		toMode("bounce");
		hold("single-tier mode under load and heat", 15.0, [this] { requests_ = counters().requests; suppressedBefore_ = counters().suppressedCooldown; failedBefore_ = counters().failed; telemetry(60.0, 80.0); });
		act("check", [this] {
			info(diag());
			check(snap().mode == R::Mode::Active && snap().effectiveProfileId == "original" && counters().requests == requests_ && counters().failed == failedBefore_,
				"single-tier mode: adaptation stays active, nothing requested or failed");
			check(counters().suppressedCooldown - suppressedBefore_ == 1, "one suppressed cooldown logged");
			telemetry(40.0, 69.0);
		});
		toMode("rising_bubbles");
		act("check", [this] { info(diag()); check(snap().effectiveProfileId == "balanced", "the reduced level carries into the next multi-tier mode"); });
		waitScene("temporal-seismograph", ']');
		waitScene("optical-lens", '[');
		hold("re-entry", 6.0, nullptr);
		act("check", [this] {
			info(diag());
			check(snap().capability == "rising_bubbles" && snap().effectiveProfileId == "balanced" && visible() == 6, "re-entry keeps mode and level");
			check(settingsText() == settingsBefore_ && savedProfile() == "dynamic", "automatic changes were not persisted");
			telemetry(33.3, 55.0);
			setProfile("performance");
		});
		// Repeated mode switching: stable GPU objects.
		for (int k = 1; k <= 5; ++k) {
			for (const char* m : {"pill_rows", "metaballs", "bounce", "rising_bubbles"}) toMode(m);
			act("resources", [this, k] { resources("optical round " + ofToString(k), originalCounts_, k); });
		}
		act("video", [this] {
			const Probe p = probe();
			info("video [" + text(atRequest_) + "] -> [" + text(p) + "] over " + ofToString(ofGetElapsedTimef() - start_, 1) + " s");
			check(p.service == atRequest_.service, "same VideoPlaybackService throughout");
			check(counters().failed == 0, "no failed application in the run (" + ofToString(counters().failed) + ")");
			videoStart_ = p;
		});
		hold("playhead", 2.0, nullptr);
		act("video progressing", [this] { atRequest_ = videoStart_; videoCheck("end of run"); });
	}

	// ---- Optical Lens without the experimental flag ---------------------------
	void buildOpticalOff() {
		waitOptical();
		// A disabled mode is unavailable, cannot be selected and is skipped in both cycling directions.
		toMode("rising_bubbles");
		act("disable metaballs", [this] {
			lens().setDisabledModes(1u << 4);
			const auto modes = lens().modeCatalog();
			int unavailable = 0;
			for (const auto& m : modes) unavailable += m.available ? 0 : 1;
			check(modes.size() == 7 && unavailable == 1 && !modes[4].available, "disabled mode is listed as unavailable, the others stay available");
			check(!lens().selectMode("metaballs"), "disabled mode cannot be selected");
			lens().executeCommand(SceneCommand::NextMode);
		});
		hold("next mode", 3.0, nullptr);
		act("check", [this] { check(lens().qualityCapabilityKey() == "pill_rows", "next mode skips the disabled mode: " + lens().qualityCapabilityKey()); lens().executeCommand(SceneCommand::PreviousMode); });
		hold("previous mode", 3.0, nullptr);
		act("check", [this] {
			check(lens().qualityCapabilityKey() == "rising_bubbles", "previous mode skips the disabled mode: " + lens().qualityCapabilityKey());
			lens().setDisabledModes(0x7f);
			check(lens().modeAllowed(4), "a list that disables every mode is ignored");
		});
		toMode("pill_rows");
		hold("flag unset: performance under load and heat", 8.0, [this] { telemetry(80.0, 85.0); setProfile("performance"); });
		act("check", [this] {
			info(diag());
			check(snap().fallback && snap().effectiveProfileId == "default", "reported as a fallback to the default profile");
			check(visible() == 24 && submitted() > 0 && submitted() <= 24 && counters().applied == 0 && counters().requests == 0, "flag unset: authored density, nothing applied");
		});
		hold("flag unset: dynamic under load and heat", 25.0, [this] { setProfile("dynamic"); });
		act("check", [this] { check(visible() == 24 && counters().requests == 0 && counters().applied == 0, "flag unset: dynamic changes nothing in this scene"); });
		toMode("rising_bubbles");
		hold("settle", 5.0, nullptr);
		act("check", [this] { check(visible() == 8 && counters().applied == 0, "flag unset: authored bubble count"); shot_ = "runtime-flag-off-bubbles.png"; });
		hold("capture", 0.3, nullptr);
	}

	// ---- dynamic disabled by environment ---------------------------------------
	void buildOff() {
		waitForVideo();
		act("rollback flag", [this] {
			check(snap().mode == R::Mode::Disabled, "flag 0: dynamic is inactive: " + snap().reason);
			check(pipe().contourWidth() == 640, "flag 0: configured contour target " + sizeText());
			textureId_ = pipe().contourTextureId();
		});
		hold("flag 0: injected sustained load and heat", 25.0, [this] { telemetry(80.0, 85.0); });
		act("dynamic changed nothing", [this] {
			check(pipe().contourWidth() == 640 && pipe().contourTextureId() == textureId_ && counters().requests == 0, "flag 0: load and heat change nothing");
			setProfile("balanced");
		});
		hold("flag 0: fixed balanced", 2.0, nullptr);
		act("check", [this] {
			check(savedProfile() == "balanced", "setting persisted");
			check(pipe().contourWidth() == 480 && snap().mode == R::Mode::Fixed, "flag 0: a fixed choice still applies");
			shot_ = "flag-off-fixed-balanced.png";
		});
		hold("capture", 0.5, nullptr);
	}

	// ---- shortened timings -----------------------------------------------------
	void buildCycles() {
		waitForVideo();
		act("pipeline checks", [this] { pipelineChecks(*runtime_.videoForTesting().currentTexture(), outDir_); });
		act("choose non-default mode and selectors", [this] {
			pendingKeys_.push_back('m');
			check(runtime_.phosphorContoursForTesting().stepOption(0, 1), "DENSITY stepped");
		});
		hold("settle", 2.0, [this] { telemetry(33.3, 55.0); });
		act("baseline", [this] {
			check(snap().mode == R::Mode::Active && snap().ceilingProfileId == "original" && snap().effectiveProfileId == "original", "default setting: dynamic active at original");
			sceneState_ = sceneState();
			info("scene state " + sceneState_);
			shot_ = "runtime-original.png";
		});
		hold("transient spikes (4% of frames at 250 ms)", 8.0, [this] { telemetry(33.3, 55.0, true); });
		act("spikes did nothing", [this] { check(counters().requests == 0, "transient spikes: no request"); });

		for (int k = 1; k <= 12; ++k) {
			const std::string tag = "cycle " + ofToString(k);
			untilContour(tag + ": sustained load -> balanced", 480, [this] { atRequest_ = probe(); telemetry(60.0, 55.0); });
			hold(tag + ": settle balanced", 1.0, [this] { telemetry(33.3, 55.0); });
			act(tag + ": check balanced", [this, tag, k] {
				videoCheck(tag + " down");
				check(pipe().contourHeight() == 270 && snap().effectiveProfileId == "balanced" && !snap().pending, tag + ": acknowledged effective balanced");
				resources(tag + " balanced", balancedCounts_, k);
				if (k == 1) shot_ = "runtime-balanced.png";
			});
			untilContour(tag + ": healthy and cool -> original", 640, [this] { atRequest_ = probe(); telemetry(33.3, 55.0); });
			hold(tag + ": settle original", 1.0, nullptr);
			act(tag + ": check original", [this, tag, k] {
				videoCheck(tag + " up");
				check(pipe().contourHeight() == 360 && snap().effectiveProfileId == "original", tag + ": acknowledged effective original");
				resources(tag + " original", originalCounts_, k);
			});
		}
		act("cycles summary", [this] {
			check(counters().applied == 24 && counters().failed == 0, "24 changes applied, none failed");
			check(sceneState() == sceneState_, "mode, selectors and output size preserved: " + sceneState());
			check(savedProfile().empty() || savedProfile() == "dynamic", "automatic changes were not persisted");
			settingsBefore_ = ofFile::doesFileExist(settingsPath_, false) ? settingsText() : std::string();
			info("RSS MiB after cycle 1 / 12: " + ofToString(rssFirst_, 1) + " / " + ofToString(rssLast_, 1));
			check(rssLast_ - rssFirst_ < 64.0, "no large resident-memory growth across cycles");
			shot_ = "runtime-after-cycles.png";
		});

		hold("hysteresis: between thresholds (40 ms, 69 C)", 8.0, [this] { requests_ = counters().requests; telemetry(40.0, 69.0); });
		act("check", [this] { check(counters().requests == requests_, "values in the hysteresis bands change nothing"); });

		untilContour("missing sensor: load -> balanced", 480, [this] { telemetry(60.0, -1.0); });
		hold("missing sensor: healthy frames", 12.0, [this] { telemetry(33.3, -1.0); });
		act("check", [this] { check(pipe().contourWidth() == 480, "no temperature: no promotion"); });
		hold("stale frames, cool sensor", 10.0, [this] { telemetry(-1.0, 55.0); });
		act("check", [this] { check(pipe().contourWidth() == 480, "no frame telemetry: no promotion"); });
		untilContour("both healthy again -> original", 640, [this] { telemetry(33.3, 55.0); });
		act("settings untouched", [this] { check((ofFile::doesFileExist(settingsPath_, false) ? settingsText() : std::string()) == settingsBefore_, "settings file unchanged by all automatic changes"); });

		untilContour("fixed balanced -> applied at once", 480, [this] { telemetry(33.3, 55.0); setProfile("balanced"); }, 3.0);
		hold("fixed balanced holds", 10.0, nullptr);
		act("check", [this] {
			check(pipe().contourWidth() == 480 && snap().mode == R::Mode::Fixed, "fixed choice holds");
			check(savedProfile() == "balanced", "user setting persisted");
		});
		untilContour("fixed performance -> 320x180", 320, [this] { setProfile("performance"); }, 3.0);
		hold("fixed performance under load and heat", 8.0, [this] { requests_ = counters().requests; telemetry(60.0, 80.0); shot_ = "runtime-performance.png"; });
		act("check", [this] {
			check(pipe().contourWidth() == 320 && pipe().contourHeight() == 180 && counters().requests == requests_, "performance holds");
		});
		untilContour("fixed original -> applied at once", 640, [this] { telemetry(33.3, -1.0); setProfile("original"); }, 3.0);
		untilContour("fixed performance again", 320, [this] { setProfile("performance"); }, 3.0);
		untilContour("dynamic after fixed starts at original without a sensor", 640, [this] { setProfile("dynamic"); }, 3.0);
		hold("settle dynamic", 1.0, [this] { telemetry(33.3, 55.0); });

		act("inject allocation failure", [this] { pipe().failReducedContourForTesting(true); failedBefore_ = counters().failed; textureId_ = pipe().contourTextureId(); });
		hold("failure: bounded retries", 20.0, [this] { telemetry(60.0, 55.0); });
		act("check", [this] {
			check(counters().failed - failedBefore_ == 2, "exactly 2 failed attempts (" + ofToString(counters().failed - failedBefore_) + ")");
			check(snap().suspended && snap().effectiveProfileId == "original", "suspended; effective stays original");
			check(pipe().contourWidth() == 640 && pipe().contourTextureId() == textureId_, "prior contour target retained");
			check(counters().suppressedCooldown >= 1, "cooldown logged as suppressed; no scene switch");
			check(activeScene() == "phosphor-contours", "scene unchanged");
			pipe().failReducedContourForTesting(false);
			telemetry(33.3, 55.0);
		});

		// Leave and return for a fresh failure budget; then drop a request mid-flight.
		waitScene("shred-reconstruction", ']');
		waitScene("phosphor-contours", '[');
		step("deactivate while pending", [this] { invalidBefore_ = counters().invalidated; appliedBefore_ = counters().applied; telemetry(60.0, 55.0); },
			[this](double) {
				if (!snap().pending) return false;
				pendingKeys_.push_back(']'); // delivered before the next update(), i.e. before execution
				return true;
			});
		step("transition away", nullptr, [this](double e) { return e > 0.5 && idle() && activeScene() == "shred-reconstruction"; });
		act("check", [this] {
			check(counters().invalidated - invalidBefore_ == 1 && counters().applied == appliedBefore_, "pending request invalidated, never applied");
		});
		hold("default-only scene under load and heat", 15.0, [this] {
			requests_ = counters().requests; suppressedBefore_ = counters().suppressedCooldown; telemetry(60.0, 80.0);
		});
		act("check", [this] {
			check(activeScene() == "shred-reconstruction", "default-only scene is not switched");
			check(snap().effectiveProfileId == "default" && counters().requests == requests_, "default profile only: no request");
			check(counters().suppressedCooldown - suppressedBefore_ == 1, "one suppressed cooldown logged");
			shot_ = "runtime-default-only-scene.png";
		});
		waitScene("phosphor-contours", '[');
		act("check", [this] { check(pipe().contourWidth() == 640, "returned scene still original " + sizeText()); });
		untilContour("lower, then leave and return", 480, [this] { telemetry(60.0, 55.0); });
		act("freeze", [this] { telemetry(33.3, -1.0); });
		waitScene("shred-reconstruction", ']');
		act("released", [this] { check(!pipe().allocated(), "inactive scene holds no targets"); });
		waitScene("phosphor-contours", '[');
		act("check", [this] { check(pipe().contourWidth() == 480 && snap().effectiveProfileId == "balanced", "reactivation re-allocates the retained balanced tier"); });
		hold("final", 1.0, nullptr);
	}

	// ---- default (provisional) timings -----------------------------------------
	void buildDefaults() {
		waitForVideo();
		untilContour("default timings: sustained 52.4 ms (19.07 FPS) -> balanced", 480, [this] { start_ = ofGetElapsedTimef(); telemetry(1000.0 / 19.07, 55.0); }, 40.0);
		act("timing", [this] {
			downAt_ = ofGetElapsedTimef();
			const double t = downAt_ - start_;
			check(t >= 9.0, "downshift needed a sustained window (" + ofToString(t, 1) + " s)");
		});
		hold("default timings: 48.2 ms (20.76 FPS) at balanced", 45.0, [this] { telemetry(1000.0 / 20.76, 55.0); });
		act("check", [this] {
			check(pipe().contourWidth() == 320 && counters().applied == 2, "48.2 ms is above the 45 ms threshold: steps again to performance " + sizeText());
			check(counters().suppressedCooldown == 1, "further pressure logged as suppressed cooldown");
		});
		untilContour("default timings: healthy and cool -> balanced", 480, [this] { start_ = ofGetElapsedTimef(); downAt_ = start_; telemetry(33.3, 55.0); }, 120.0);
		act("timing", [this] {
			const double now = ofGetElapsedTimef();
			// A 30 s window of which at most 5 % may still be slow (>= 28.5 s healthy).
			check(now - start_ >= 28.4, "recovery needed a stable window (" + ofToString(now - start_, 1) + " s healthy)");
		});
	}

	// ---- real telemetry, no injection --------------------------------------------
	void buildReal() {
		waitForVideo();
		hold("real desktop telemetry", 30.0, nullptr);
		act("check", [this] {
			const adaptive::ThermalState t = runtime_.adaptiveQuality()->controller().thermalState(RuntimeTelemetryCollector::monotonicSeconds());
			check(t == adaptive::ThermalState::Unknown, "desktop has no gpu-thermal sensor: temperature unknown");
			info("real run: requests=" + ofToString(counters().requests) + " contour=" + sizeText() + " fps=" + ofToString(ofGetFrameRate(), 1));
			check(snap().mode == R::Mode::Active, "controller active on real telemetry");
		});
	}

	void videoCheck(const std::string& tag) {
		const Probe p = probe();
		const bool sameClip = p.activations == atRequest_.activations;
		check(p.service == atRequest_.service, tag + ": same VideoPlaybackService");
		if (sameClip) {
			// A looping clip wraps its position; that is progress, not a reset.
			check(p.media == atRequest_.media && p.position >= 0 && std::fabs(p.position - atRequest_.position) > 0.2,
				tag + ": playhead progressing, no reload [" + text(atRequest_) + "] -> [" + text(p) + "]");
		} else {
			info(tag + ": normal clip advance [" + text(atRequest_) + "] -> [" + text(p) + "]");
			clipAdvances_++;
		}
	}

	void resources(const std::string& tag, GlCounts& first, int cycle) {
		const GlCounts c = glCounts();
		const double rss = rssMiB();
		info("resources " + tag + ": textures=" + ofToString(c.textures) + " fbos=" + ofToString(c.fbos) + " programs=" + ofToString(c.programs)
			+ " pipelineBytes=" + ofToString(pipe().gpuBytes()) + " rssMiB=" + ofToString(rss, 1));
		if (cycle == 1) { first = c; rssFirst_ = rss; return; }
		rssLast_ = rss;
		// Video textures come and go with clips; this scene's own objects are the FBO count and its byte total.
		check(c.fbos == first.fbos && c.programs == first.programs, tag + ": FBO and program counts match cycle 1");
	}

	ExperienceRuntime runtime_;
	std::string mode_, outDir_, settingsPath_, settingsBefore_, shot_, sceneState_;
	std::deque<Step> steps_;
	std::deque<int> pendingKeys_;
	bool entered_ = false, finished_ = false;
	double stepStart_ = 0, start_ = 0, downAt_ = 0, rssFirst_ = 0, rssLast_ = 0;
	double frameMs_ = 33.3, tempC_ = 55.0;
	bool spikes_ = false;
	unsigned textureId_ = 0;
	int requests_ = 0, failedBefore_ = 0, invalidBefore_ = 0, appliedBefore_ = 0, suppressedBefore_ = 0, clipAdvances_ = 0;
	Probe atRequest_, videoStart_;
	GlCounts originalCounts_, balancedCounts_;
};

} // namespace

int main(int argc, char** argv) {
	if (argc < 3) { std::cerr << "usage: harness off|cycles|defaults|real <output dir>\n"; return 2; }
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1], argv[2]));
	return ofRunMainLoop();
}
