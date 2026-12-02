// DESKTOP VERIFICATION HARNESS for Symbiotic Optics (macOS). Not part of the application (it lives outside src/).
// Drives the real ExperienceRuntime, scene, HUD, shared video service and GL. Adaptive telemetry is INJECTED
// (synthetic). Timings are desktop measurements only and say nothing about target hardware.
//
// Build and run: test/symbiotic_desktop/run.sh <output dir>

#include "AllocationCounter.h"
#include "ExperienceRuntime.h"

#include "ofMain.h"

#include <mach/mach.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using symbio::Director;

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
	int textures = 0, fbos = 0, programs = 0, buffers = 0;
};
GlCounts glCounts() {
	GlCounts c;
	for (GLuint id = 1; id < 8192; ++id) {
		if (glIsTexture(id)) c.textures++;
		if (glIsFramebuffer(id)) c.fbos++;
		if (glIsProgram(id)) c.programs++;
		if (glIsBuffer(id)) c.buffers++;
	}
	return c;
}
std::string text(const GlCounts& c) {
	return "textures=" + ofToString(c.textures) + " fbos=" + ofToString(c.fbos) + " programs=" + ofToString(c.programs) + " buffers=" + ofToString(c.buffers);
}

constexpr int W = 1280, H = 720;

// ---------------------------------------------------------------------------
// Exact optical checks on a still, strongly asymmetric source (canvas sized, so sampling is 1:1).
ofImage asymmetricSource() {
	ofFbo f;
	f.allocate(W, H, GL_RGBA);
	f.begin();
	ofClear(0, 0, 0, 255);
	ofPushStyle();
	for (int x = 0; x < W; x += 4) { ofSetColor(x * 255 / W, 40, 60); ofDrawRectangle(x, 0, 4, H); }
	ofSetColor(30, 220, 90);
	ofDrawRectangle(90, 80, 70, 520); // a large "F" in the left half
	ofDrawRectangle(160, 80, 300, 70);
	ofDrawRectangle(160, 290, 200, 60);
	ofSetColor(250, 230, 40);
	ofDrawCircle(1110, 140, 90); // top right
	ofSetColor(40, 120, 255);
	ofDrawTriangle(760, 690, 1180, 690, 1180, 430); // bottom right
	ofSetColor(255);
	ofDrawBitmapStringHighlight("ASYMMETRIC SOURCE ->", 520, 40);
	ofPopStyle();
	f.end();
	ofPixels p;
	f.readToPixels(p);
	ofImage img;
	img.setFromPixels(p);
	return img;
}

ofPixels render(symbio::Renderer& r, const symbio::Director& d, const ofTexture& source) {
	ofFbo to;
	to.allocate(W, H, GL_RGBA);
	symbio::Frame frame;
	d.emit(frame);
	to.begin();
	ofClear(0, 0, 0, 0);
	r.draw(source, frame, W, H);
	to.end();
	ofPixels p;
	to.readToPixels(p);
	return p;
}

void exactOpticalChecks(const std::string& outDir) {
	const ofImage source = asymmetricSource();
	const ofPixels& src = source.getPixels();
	ofSaveImage(src, outDir + "/source-asymmetric.png");
	symbio::Renderer r;
	check(r.setup(), "optical shader compiles and links");
	// Worst per-channel difference between the render and a per-pixel expectation.
	auto compare = [&](const ofPixels& got, const std::function<ofColor(int, int)>& want, int& worst, int& minAlpha) {
		worst = 0;
		minAlpha = 255;
		for (int y = 1; y < H - 1; ++y)
			for (int x = 1; x < W - 1; ++x) {
				if (std::abs(x - W / 2) < 2 || std::abs(y - H / 2) < 2) continue; // seam pixels
				const ofColor g = got.getColor(x, y), w = want(x, y);
				worst = std::max({worst, std::abs(g.r - w.r), std::abs(g.g - w.g), std::abs(g.b - w.b)});
				minAlpha = std::min(minAlpha, int(g.a));
			}
	};
	Director d;
	struct Case { int layout, opacity; const char* name; };
	const Case cases[] = {{0, 5, "x"}, {1, 5, "y"}, {2, 5, "xy"}, {3, 0, "overlay-000"}, {3, 5, "overlay-050"}, {3, 10, "overlay-100"}};
	for (const Case& c : cases) {
		d.setDial(symbio::BasicMirror, 0, c.layout);
		d.setDial(symbio::BasicMirror, 1, c.opacity);
		const ofPixels got = render(r, d, source.getTexture());
		int worst = 0, minAlpha = 0;
		compare(got, [&](int x, int y) {
			const int mx = x < W / 2 ? x : W - 1 - x, my = y < H / 2 ? y : H - 1 - y;
			if (c.layout == 0) return src.getColor(mx, y);
			if (c.layout == 1) return src.getColor(x, my);
			if (c.layout == 2) return src.getColor(mx, my);
			const float a = c.opacity / 10.f;
			const ofColor s = src.getColor(x, y), f = src.getColor(W - 1 - x, y);
			return ofColor(std::round(s.r + (f.r - s.r) * a), std::round(s.g + (f.g - s.g) * a), std::round(s.b + (f.b - s.b) * a));
		}, worst, minAlpha);
		check(worst <= 2, std::string("mirror ") + c.name + ": matches the per-pixel definition (max diff " + ofToString(worst) + ")");
		check(minAlpha == 255, std::string("mirror ") + c.name + ": target stays opaque (min alpha " + ofToString(minAlpha) + ")");
		ofSaveImage(got, outDir + "/exact-mirror-" + c.name + ".png");
	}
	check(glGetError() == GL_NO_ERROR, "exact optical checks left no GL error");
	r.exit();
}

// CPU descriptor work and CPU+GPU time per scene frame, for each mode and tier, into a 1280x720 FBO.
void timingChecks(const ofTexture& video) {
	symbio::Renderer r;
	r.setup();
	ofFbo to;
	to.allocate(W, H, GL_RGBA);
	symbio::Frame frame;
	symbio::Schematic schematic;
	auto timed = [&](const std::function<void()>& body) {
		const int n = 240;
		for (int i = 0; i < 20; ++i) body();
		glFinish();
		const uint64_t t0 = ofGetElapsedTimeMicros();
		for (int i = 0; i < n; ++i) body();
		glFinish();
		return double(ofGetElapsedTimeMicros() - t0) / n / 1000.0;
	};
	const double base = timed([&] { to.begin(); video.draw(0, 0, W, H); to.end(); });
	info("timing baseline (video drawn once, full frame): " + ofToString(base, 3) + " ms/frame");
	for (int m = 0; m < symbio::kModes; ++m)
		for (int tier = 0; tier < (Director::modeHasQualityPaths(m) ? 3 : 1); ++tier) {
			Director d;
			d.setMode(m);
			d.setTier(tier);
			if (m == symbio::BasicMirror) d.setDial(m, 0, 3);
			// Heaviest control settings.
			if (m == symbio::MechanicalIris) { d.setDial(m, 0, 3); d.setDial(m, 1, 10); }
			for (int i = 0; i < 400; ++i) d.update(1.f / 30.f);
			int verts = 0, maxVerts = 0;
			double overdraw = 0, descriptorMs = 0;
			int regions = 0, samples = 0;
			const double ms = timed([&] {
				d.update(1.f / 60.f);
				const uint64_t a = ofGetElapsedTimeMicros();
				d.emit(frame);
				descriptorMs += double(ofGetElapsedTimeMicros() - a) / 1000.0;
				to.begin();
				r.draw(video, frame, W, H);
				to.end();
				verts += r.lastStats().vertices;
				maxVerts = std::max(maxVerts, r.lastStats().vertices);
				regions = std::max(regions, r.lastStats().regions);
				overdraw = std::max(overdraw, double(r.lastStats().overdraw));
				++samples;
			});
			// Steady-state heap allocations per frame (process wide) for update + emit + draw, and for the HUD schematic.
			alloccounter::reset();
			alloccounter::setEnabled(true);
			for (int i = 0; i < 100; ++i) { d.update(1.f / 60.f); d.emit(frame); to.begin(); r.draw(video, frame, W, H); to.end(); }
			alloccounter::setEnabled(false);
			const double perFrame = alloccounter::newCount() / 100.0;
			alloccounter::reset();
			alloccounter::setEnabled(true);
			for (int i = 0; i < 100; ++i) d.describe(schematic);
			alloccounter::setEnabled(false);
			info(std::string("timing ") + Director::modeId(m) + " tier " + ofToString(tier) + ": " + ofToString(ms, 3) + " ms/frame (CPU+GPU, glFinish), descriptors "
				+ ofToString(descriptorMs / (samples + 0.0), 4) + " ms, passes 1, draw calls 1, vertices avg " + ofToString(verts / samples) + " max " + ofToString(maxVerts)
				+ ", regions max " + ofToString(regions) + ", overdraw max " + ofToString(overdraw, 2) + ", allocs/frame " + ofToString(perFrame, 1)
				+ ", allocs/schematic " + ofToString(alloccounter::newCount() / 100.0, 1));
		}
	check(glGetError() == GL_NO_ERROR, "timing runs left no GL error");
	r.exit();
}

// ---------------------------------------------------------------------------
struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double elapsed)> done;
	double timeout = 30.0;
};

class HarnessApp : public ofBaseApp {
public:
	explicit HarnessApp(std::string outDir) : outDir_(std::move(outDir)) {}

	void setup() override {
		runtime_.installSymbioticOpticsProductionScene();
		settingsPath_ = outDir_ + "/settings.json";
		runtime_.setInstallationSettingsPath(settingsPath_);
		adaptive::Config c = adaptive::AdaptiveQualityRuntime::defaultRuntimeConfig(); // shortened, TEST-ONLY timings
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
		runtime_.setAdaptiveMetricsOverrideForTesting([this](double now) {
			adaptive::Metrics m;
			m.frameTimeMs = adaptive::Reading{frameMs_, now};
			m.tempC = adaptive::Reading{tempC_, now};
			return m;
		});
		info("adaptive telemetry is INJECTED (synthetic) in this run");
		runtime_.setSkinScheduleEnabled(true);
		runtime_.setTypographyPresetEnabled(true);
		runtime_.setup();
		build();
	}

	void update() override {
		if (finished_) return;
		if (!keys_.empty()) {
			runtime_.keyPressed(keys_.front());
			keys_.pop_front();
		}
		runtime_.update(ofGetLastFrameTime());
		runSteps();
	}

	void draw() override {
		if (finished_) return;
		runtime_.draw();
		const GLenum err = glGetError();
		if (err != GL_NO_ERROR && glErrors_++ < 5) check(false, "GL error after a runtime frame: " + ofToString(int(err)));
		if (!shot_.empty()) {
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(outDir_ + "/hud-" + shot_ + ".png");
			ofPixels p;
			runtime_.sceneTextureForTesting().readToPixels(p);
			ofSaveImage(p, outDir_ + "/scene-" + shot_ + ".png");
			info("capture " + shot_);
			shot_.clear();
		}
	}

	void exit() override { runtime_.exit(); }

private:
	using R = adaptive::AdaptiveQualityRuntime;
	SymbioticOpticsScene& scene() { return runtime_.symbioticOpticsForTesting(); }
	Director& director() { return scene().directorForTesting(); }
	SceneManager& manager() { return runtime_.sceneManagerForTesting(); }
	R::Snapshot snap() const { return runtime_.adaptiveQuality()->snapshot(); }
	const HudFrameData& hud() const { return runtime_.currentHudFrameData(); }
	bool idle() const { return hud().sceneManager.transitionPhase == SceneTransitionPhase::Idle; }
	std::string active() const { return hud().sceneManager.activeSceneId; }
	int rows() const { return runtime_.hudForTesting().renderer().interactiveRowCount(0); }
	std::string metric(const std::string& id) const {
		if (hud().scene.semantic)
			for (const auto& m : hud().scene.semantic->metrics)
				if (m.metricId == id) return m.valueId.value_or("");
		return "";
	}
	std::string schematicHead() const {
		const std::string s = metric("scene.symbiotic.metric.schematic");
		const size_t a = s.find('|'), b = s.find('|', a + 1), c = s.find('|', b + 1);
		return c == std::string::npos ? std::string() : s.substr(a + 1, b - a - 1) + " / " + s.substr(b + 1, c - b - 1);
	}

	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		steps_.push_back({std::move(name), std::move(enter), std::move(done), timeout});
	}
	void act(std::string name, std::function<void()> f) { step(std::move(name), std::move(f), [](double) { return true; }); }
	void hold(double seconds, std::function<void()> enter = nullptr) {
		step("hold " + ofToString(seconds, 1), std::move(enter), [seconds](double e) { return e >= seconds; }, seconds + 30.0);
	}
	void capture(const std::string& name) { act("capture " + name, [this, name] { shot_ = name; }); hold(0.15); }
	void toMode(int m) {
		act(std::string("mode ") + Director::modeId(m), [this, m] { check(manager().dispatchSceneMode(Director::modeId(m)), std::string("select ") + Director::modeId(m)); });
		hold(0.4);
	}
	void key(int k) {
		act("key", [this, k] { keys_.push_back(k); });
		hold(0.1);
	}
	// Moves the HUD focus (Down) until the wanted parameter row holds it.
	void focusRow(int axis) {
		step("focus row " + ofToString(axis), nullptr, [this, axis](double) {
			const auto f = runtime_.hudForTesting().focusedParameterAxis();
			if (f && *f == axis) return true;
			if (keys_.empty()) keys_.push_back(OF_KEY_DOWN);
			return false;
		}, 10.0);
		hold(0.15);
	}
	void setting(const std::string& v) {
		act("quality setting " + v, [this, v] {
			installation::Request r;
			r.kind = installation::Request::Kind::SetPerformanceProfile;
			r.text = v;
			check(runtime_.submitInstallationRequest(r).accepted, "renderQuality = " + v);
		});
		hold(1.2);
	}
	struct Probe {
		const void* service = nullptr;
		uint64_t activations = 0;
		std::string media;
		double position = -1;
	};
	Probe probe() const {
		const VideoPlaybackService& v = runtime_.videoForTesting();
		const auto s = v.status();
		return {&v, v.activationCount(), s.mediaId.value_or(""), s.positionSeconds.value_or(-1.f)};
	}
	static std::string text(const Probe& p) { return p.media + " activation " + ofToString(p.activations) + " at " + ofToString(p.position, 2) + " s"; }

	void checkModeHud(int m, int wantRows) {
		const auto& s = hud().scene;
		const std::string id = Director::modeId(m);
		check(s.health == SceneHealth::Ready && s.mode && s.mode->modeId == id && s.mode->count == symbio::kModes, id + ": ready and reported");
		check(metric("scene.symbiotic.metric.mode") == id, id + ": telemetry belongs to this mode");
		check(rows() == wantRows, id + ": " + ofToString(wantRows) + " control row(s) shown, got " + ofToString(rows()));
		const std::string label = metric("scene.symbiotic.metric.c0_label");
		check(label == Director::dialSpec(m, 0).label, id + ": first control " + label);
		check(wantRows < 2 ? metric("scene.symbiotic.metric.c1_label").empty() : metric("scene.symbiotic.metric.c1_label") == Director::dialSpec(m, 1).label,
			id + ": second control matches applicability");
		const auto stats = scene().renderStatsForTesting();
		check(stats.passes == 1 && stats.drawCalls == 1 && stats.vertices > 0, id + ": one pass, one draw call (" + ofToString(stats.vertices) + " vertices)");
		info(id + " HUD: " + schematicHead() + " | " + metric("scene.symbiotic.metric.c0_label") + " = " + metric("scene.symbiotic.metric.c0_value")
			+ (wantRows > 1 ? " | " + metric("scene.symbiotic.metric.c1_label") + " = " + metric("scene.symbiotic.metric.c1_value") : std::string()));
	}

	void build() {
		step("wait for video and Symbiotic Optics", nullptr, [this](double e) {
			return e > 3.0 && idle() && active() == "symbiotic-optics" && runtime_.videoForTesting().currentTexture() != nullptr;
		});
		act("exact optical checks", [this] { exactOpticalChecks(outDir_); });
		act("baseline", [this] {
			start_ = probe();
			info("video " + text(start_));
			check(manager().activeModeCatalog().size() == symbio::kModes, "two modes in the catalog");
		});
		// The fixed, repeatable video source for the pictures.
		act("quality original", [this] {
			installation::Request r;
			r.kind = installation::Request::Kind::SetPerformanceProfile;
			r.text = "original";
			runtime_.submitInstallationRequest(r);
		});
		hold(1.0);

		// -- Basic Mirror, driven through the HUD's own parameter rows --------------------
		toMode(0);
		act("mirror HUD", [this] { checkModeHud(0, 1); });
		capture("basic_mirror-x");
		focusRow(0);
		for (const char* name : {"y", "xy", "overlay-050"}) {
			key(OF_KEY_RIGHT);
			hold(0.3);
			const std::string n = name;
			act("layout " + n, [this, n] {
				const int want = n == "y" ? 1 : n == "xy" ? 2 : 3;
				check(director().dial(0, 0) == want, "HUD row steps Mirror Layout to " + n);
				checkModeHud(0, want == 3 ? 2 : 1);
			});
			capture("basic_mirror-" + n);
		}
		focusRow(1);
		for (int i = 0; i < 7; ++i) key(OF_KEY_RIGHT);
		hold(0.3);
		act("opacity max", [this] { check(director().dial(0, 1) == 10 && metric("scene.symbiotic.metric.c1_value") == "100 %", "opacity clamps at 100 %"); });
		capture("basic_mirror-overlay-100");
		for (int i = 0; i < 12; ++i) key(OF_KEY_LEFT);
		hold(0.3);
		act("opacity min", [this] { check(director().dial(0, 1) == 0 && metric("scene.symbiotic.metric.c1_value") == "0 %", "opacity clamps at 0 %"); });
		capture("basic_mirror-overlay-000");
		focusRow(0);
		key(OF_KEY_LEFT);
		hold(0.3);
		act("leave overlay", [this] {
			check(director().dial(0, 0) == 2 && rows() == 1, "opacity row disappears outside the overlay");
			check(!manager().dispatchSceneOption(1, 1) && director().dial(0, 1) == 0, "inapplicable opacity cannot be stepped");
		});

		// -- Mechanical Iris ---------------------------------------------------------------
		for (int m = 1; m < symbio::kModes; ++m) {
			toMode(m);
			hold(1.2);
			act("check", [this, m] { checkModeHud(m, 2); });
			capture(std::string(Director::modeId(m)) + "-a");
			hold(3.6);
			capture(std::string(Director::modeId(m)) + "-b");
			act("remember", [this] { head_ = metric("scene.symbiotic.metric.schematic"); });
			hold(4.2); // longer than the longest dwell
			capture(std::string(Director::modeId(m)) + "-c");
			act("live telemetry", [this, m] { check(metric("scene.symbiotic.metric.schematic") != head_, std::string(Director::modeId(m)) + ": primary schematic follows the animation"); });
			// Both rows step through the real HUD input path.
			for (int axis = 0; axis < 2; ++axis) {
				focusRow(axis);
				act("remember", [this, m, axis] { before_ = director().dial(m, axis); activations_ = runtime_.videoForTesting().activationCount(); });
				act("step", [this, m, axis] { keys_.push_back(director().dial(m, axis) + 1 < Director::dialSpec(m, axis).detents ? OF_KEY_RIGHT : OF_KEY_LEFT); });
				hold(0.4);
				act("check", [this, m, axis] {
					check(std::abs(director().dial(m, axis) - before_) == 1, std::string(Director::modeId(m)) + ": HUD row " + ofToString(axis) + " steps its control");
				});
			}
			// Extremes, for the evidence.
			act("high settings", [this, m] { for (int a = 0; a < 2; ++a) for (int i = 0; i < 24; ++i) manager().dispatchSceneOption(a, 1); (void)m; });
			hold(4.0);
			act("clamped high", [this, m] {
				for (int a = 0; a < 2; ++a) check(director().dial(m, a) == Director::dialSpec(m, a).detents - 1, std::string(Director::modeId(m)) + ": control " + ofToString(a) + " clamps high");
			});
			capture(std::string(Director::modeId(m)) + "-high");
			act("low settings", [this] { for (int a = 0; a < 2; ++a) for (int i = 0; i < 24; ++i) manager().dispatchSceneOption(a, -1); });
			hold(4.0);
			act("clamped low", [this, m] { for (int a = 0; a < 2; ++a) check(director().dial(m, a) == 0, std::string(Director::modeId(m)) + ": control " + ofToString(a) + " clamps low"); });
			capture(std::string(Director::modeId(m)) + "-low");
			act("restore", [this, m] {
				const int mid[symbio::kModes][2] = {{0, 5}, {2, 7}};
				for (int a = 0; a < 2; ++a) director().setDial(m, a, mid[m][a]);
			});
		}

		// -- Reseed ---------------------------------------------------------------------
		for (int m = 0; m < symbio::kModes; ++m) {
			toMode(m);
			act("reseed", [this, m] {
				before_ = int(runtime_.videoForTesting().activationCount());
				dials_ = {director().dial(m, 0), director().dial(m, 1)};
				seed_ = director().seed();
				check(manager().dispatchSceneCommand(SceneCommand::Regenerate), "reseed accepted");
				if (m == 0) check(director().dial(0, 0) != dials_.first || director().dial(0, 1) != dials_.second, "mirror reseed picks another curated layout");
				else check(director().seed() != seed_ && director().dial(m, 0) == dials_.first && director().dial(m, 1) == dials_.second, "reseed changes the layout, keeps controls");
			});
			hold(1.0);
			act("check", [this] { check(int(runtime_.videoForTesting().activationCount()) == before_ || idle(), "reseed did not restart video"); });
			if (m) capture(std::string(Director::modeId(m)) + "-reseeded");
		}

		// -- Video continuity over rapid mode switching and parameter edits ---------------
		act("remember", [this] { atRequest_ = probe(); });
		for (int i = 0; i < 60; ++i)
			act("switch", [this, i] {
				manager().dispatchSceneCommand(i % 7 == 6 ? SceneCommand::PreviousMode : SceneCommand::NextMode);
				manager().dispatchSceneOption(i % 2, i % 3 ? 1 : -1);
			});
		hold(1.5);
		act("video continued", [this] {
			const Probe p = probe();
			info("video [" + text(atRequest_) + "] -> [" + text(p) + "]");
			check(p.service == atRequest_.service && (p.activations != atRequest_.activations || (p.media == atRequest_.media && std::fabs(p.position - atRequest_.position) > 0.2)),
				"same decoder service, playhead progressing, no reload from mode/parameter changes");
		});

		// -- Media changes ----------------------------------------------------------------
		toMode(1);
		for (int i = 0; i < 4; ++i) {
			act("next media", [this] { atRequest_ = probe(); check(manager().dispatchSceneCommand(SceneCommand::NextMedia), "NextMedia accepted"); });
			hold(2.0);
			act("check", [this, i] {
				const Probe p = probe();
				const auto size = runtime_.videoForTesting().sourceSize();
				info("media " + p.media + " " + ofToString(size.x) + "x" + ofToString(size.y));
				check(p.media != atRequest_.media && hud().scene.health == SceneHealth::Ready, "media change " + ofToString(i) + ": new clip, scene ready");
			});
			if (i < 2) capture("media-" + ofToString(i));
		}

		// -- Quality tiers (fixed settings) -----------------------------------------------
		for (int m = 0; m < symbio::kModes; ++m) {
			toMode(m);
			act("max controls", [this, m] {
				if (m == 1) director().setDial(m, 0, 3);
				requested_ = {director().dial(m, 0), director().dial(m, 1)};
			});
			for (const char* q : {"performance", "balanced", "original"}) {
				const std::string quality = q;
				setting(quality);
				hold(2.5);
				act("check tier", [this, m, quality] {
					const std::string want = m == 0 || quality == "original" ? "original" : quality == "balanced" ? "balanced" : "aggressive";
					check(snap().effectiveProfileId == want && scene().effectiveQualityProfile() == want,
						std::string(Director::modeId(m)) + " setting " + quality + " -> " + snap().effectiveProfileId);
					check(director().dial(m, 0) == requested_.first && director().dial(m, 1) == requested_.second, "requested controls untouched by quality");
					info(std::string(Director::modeId(m)) + " " + want + ": " + schematicHead() + " | " + metric("scene.symbiotic.metric.c0_value") + " | vertices "
						+ ofToString(scene().renderStatsForTesting().vertices) + " regions " + ofToString(scene().renderStatsForTesting().regions)
						+ " overdraw " + ofToString(scene().renderStatsForTesting().overdraw, 2));
				});
				if (m > 0) capture(std::string("quality-") + Director::modeId(m) + "-" + (quality == "performance" ? "aggressive" : quality));
			}
		}
		// -- Dynamic quality with injected load -------------------------------------------
		toMode(1);
		setting("dynamic");
		step("injected load -> balanced", [this] { frameMs_ = 60.0; }, [this](double) { return snap().effectiveProfileId == "balanced"; }, 40.0);
		step("injected load -> aggressive", nullptr, [this](double) { return snap().effectiveProfileId == "aggressive"; }, 40.0);
		act("check", [this] { frameMs_ = 40.0; tempC_ = 69.0; check(director().tier() == 2, "dynamic reached the aggressive path"); });
		hold(1.0);
		step("injected recovery -> original", [this] { frameMs_ = 33.3; tempC_ = 55.0; }, [this](double) { return snap().effectiveProfileId == "original"; }, 60.0);
		setting("original");

		// -- Lifecycle: leave and return; resources stable; controls kept -----------------
		act("remember controls", [this] { director().setDial(1, 1, 3); });
		for (int cycle = 1; cycle <= 12; ++cycle) {
			step("leave", [this] { keys_.push_back(']'); }, [this](double e) { return e > 0.4 && idle() && active() == "temporal-seismograph"; });
			step("return", [this] { keys_.push_back('['); }, [this](double e) { return e > 0.4 && idle() && active() == "symbiotic-optics"; });
			for (int m = 0; m < symbio::kModes; ++m) { toMode(m); }
			act("resources", [this, cycle] {
				const GlCounts c = glCounts();
				const double rss = rssMiB();
				info("lifecycle " + ofToString(cycle) + ": " + ::text(c) + " rssMiB=" + ofToString(rss, 1));
				if (cycle == 2) { first_ = c; rssFirst_ = rss; }
				if (cycle > 2) check(c.programs == first_.programs && c.fbos == first_.fbos, "cycle " + ofToString(cycle) + ": program and FBO counts stable");
				if (cycle == 12) {
					check(c.buffers <= first_.buffers + 4, "buffer objects not accumulating (" + ofToString(first_.buffers) + " -> " + ofToString(c.buffers) + ")");
					check(rss - rssFirst_ < 64.0, "resident memory growth over 10 cycles " + ofToString(rss - rssFirst_, 1) + " MiB");
					check(director().dial(1, 1) == 3, "controls survive deactivation");
				}
			});
		}

		// -- Sustained frame rate and offscreen timings -----------------------------------
		for (int m = 0; m < symbio::kModes; ++m) {
			toMode(m);
			act("reset window", [this] { frames_ = ofGetFrameNum(); clock_ = ofGetElapsedTimef(); });
			hold(6.0);
			act("fps", [this, m] {
				info(std::string("app (HUD visible, vsync) ") + Director::modeId(m) + ": " + ofToString((ofGetFrameNum() - frames_) / (ofGetElapsedTimef() - clock_), 1) + " fps");
			});
		}
		act("timings", [this] { timingChecks(*runtime_.videoForTesting().currentTexture()); });
		act("GL errors", [this] { check(glErrors_ == 0, "no GL error in any runtime frame"); });
	}

	void runSteps() {
		const double now = ofGetElapsedTimef();
		if (steps_.empty()) { finish(); return; }
		Step& s = steps_.front();
		if (!entered_) {
			entered_ = true;
			stepStart_ = now;
			if (s.name != "key" && s.name != "switch" && s.name.compare(0, 4, "hold") != 0) info("-- " + s.name);
			if (s.enter) s.enter();
			return;
		}
		const bool done = s.done(now - stepStart_);
		if (!done && now - stepStart_ < s.timeout) return;
		if (!done) check(false, "step timed out: " + s.name);
		steps_.pop_front();
		entered_ = false;
	}

	void finish() {
		finished_ = true;
		std::cout << "[harness] RESULT " << (g_total - g_failures) << "/" << g_total << " checks passed" << std::endl;
		ofExit(g_failures == 0 ? 0 : 1);
	}

	ExperienceRuntime runtime_;
	std::string outDir_, settingsPath_, shot_, head_;
	std::deque<Step> steps_;
	std::deque<int> keys_;
	bool entered_ = false, finished_ = false;
	double stepStart_ = 0, frameMs_ = 33.3, tempC_ = 55.0, rssFirst_ = 0, clock_ = 0;
	uint64_t frames_ = 0, activations_ = 0;
	uint32_t seed_ = 0;
	int before_ = 0, glErrors_ = 0;
	std::pair<int, int> dials_, requested_;
	Probe start_, atRequest_;
	GlCounts first_;
};
} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: harness <output dir>\n";
		return 2;
	}
	ofGLWindowSettings settings;
	settings.setSize(W, H);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1]));
	return ofRunMainLoop();
}
