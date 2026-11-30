// DESKTOP VERIFICATION HARNESS for the Mosaic Assembly / Shred Reconstruction render-scale profiles. Not part of
// the application. Drives the real ExperienceRuntime, scenes, shared video service and GL. Dynamic cases use INJECTED
// (synthetic) telemetry: nothing here measures Raspberry/ROCK Pi performance or temperature.
//
// MosaicRefScene / ShredRefScene are the scene sources of the pre-change commit, renamed by run_scale.sh, so that the
// current "original" output can be compared with the old code on the same video frame.
//
// Build and run: test/adaptive_desktop/run_scale.sh

#include "ExperienceRuntime.h"
#include "MosaicRefScene.h"
#include "ShredRefScene.h"
#include "VideoEffectDefinition.h"

#include "ofMain.h"

#include <mach/mach.h>

#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <set>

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
	bool operator==(const GlCounts& o) const { return textures == o.textures && fbos == o.fbos && programs == o.programs; }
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
std::string text(const GlCounts& c) { return "textures=" + ofToString(c.textures) + " fbos=" + ofToString(c.fbos) + " programs=" + ofToString(c.programs); }

constexpr int W = 1280, H = 720;
const std::vector<std::string> kLevels{"original", "balanced", "performance"};
glm::ivec2 sizeOf(const std::string& level) {
	return level == "original" ? glm::ivec2(1280, 720) : level == "balanced" ? glm::ivec2(960, 540) : glm::ivec2(640, 360);
}

ofPixels readBack(ofFbo& f) {
	ofPixels p;
	f.readToPixels(p);
	return p;
}
int maxDiff(const ofPixels& a, const ofPixels& b) {
	if (a.size() != b.size() || a.size() == 0) return -1;
	int m = 0;
	for (size_t i = 0; i < a.size(); ++i) m = std::max(m, std::abs(int(a[i]) - int(b[i])));
	return m;
}
// Mean per-channel difference, optionally with b shifted by (dx, dy) pixels over the common area.
double meanDiff(const ofPixels& a, const ofPixels& b, int dx = 0, int dy = 0) {
	if (a.size() != b.size() || a.size() == 0) return -1;
	const int w = a.getWidth(), h = a.getHeight(), c = a.getNumChannels();
	double sum = 0;
	size_t n = 0;
	for (int y = 4; y < h - 4; ++y)
		for (int x = 4; x < w - 4; ++x)
			for (int k = 0; k < 3; ++k, ++n) sum += std::abs(int(a[(size_t(y) * w + x) * c + k]) - int(b[(size_t(y + dy) * w + x + dx) * c + k]));
	return sum / double(n);
}
double litFraction(const ofPixels& p) {
	size_t lit = 0, n = p.getWidth() * p.getHeight();
	const int c = p.getNumChannels();
	for (size_t i = 0; i < n; ++i)
		if (p[i * c] > 12 || p[i * c + 1] > 12 || p[i * c + 2] > 12) ++lit;
	return n ? double(lit) / double(n) : 0;
}

// DESKTOP timing only: median of 9 batches of 40 draws, each batch closed by glFinish (no readback).
template <class Scene> double drawMs(Scene& s, ofFbo& target) {
	std::vector<double> ms;
	for (int b = 0; b < 10; ++b) {
		glFinish();
		const uint64_t t0 = ofGetElapsedTimeMicros();
		for (int i = 0; i < 40; ++i) { target.begin(); s.drawToCurrentTarget(); target.end(); }
		glFinish();
		if (b) ms.push_back((ofGetElapsedTimeMicros() - t0) / 40000.0); // batch 0 warms up
	}
	std::sort(ms.begin(), ms.end());
	return ms[ms.size() / 2];
}

struct Canvas {
	ofFbo fbo;
	Canvas() { fbo.allocate(W, H, GL_RGBA); }
	template <class Scene> ofPixels draw(Scene& s) {
		fbo.begin();
		ofClear(0, 0, 0, 255);
		ofSetColor(255);
		s.drawToCurrentTarget();
		fbo.end();
		return readBack(fbo);
	}
};

// Rows = cases, columns = original / balanced / performance, thumbnails with labels.
struct Sheet {
	static constexpr int kW = 426, kH = 240, kLabel = 16;
	std::vector<std::pair<std::string, std::array<ofPixels, 3>>> rows;
	void add(const std::string& name, const std::array<ofPixels, 3>& px) { rows.push_back({name, px}); }
	void save(const std::string& path) {
		if (rows.empty()) return;
		ofFbo f;
		f.allocate(3 * kW + 8, int(rows.size()) * (kH + kLabel), GL_RGBA);
		f.begin();
		ofClear(40, 0, 40, 255);
		ofSetColor(255);
		for (size_t r = 0; r < rows.size(); ++r) {
			const int y = int(r) * (kH + kLabel);
			for (int i = 0; i < 3; ++i) {
				ofImage img;
				img.setFromPixels(rows[r].second[i]);
				img.draw(i * (kW + 4), y + kLabel, kW, kH);
				ofDrawBitmapStringHighlight(rows[r].first + "  " + kLevels[i], i * (kW + 4) + 4, y + 12);
			}
		}
		f.end();
		ofSaveImage(readBack(f), path);
		info("sheet " + ofFilePath::getFileName(path) + " (" + ofToString(rows.size()) + " rows)");
	}
};

// Engine state that a quality change must not touch.
std::string stateOf(const mosaic::Engine& e) {
	std::ostringstream o;
	o << int(e.mode()) << ":" << e.generation() << ":" << e.currentSeed();
	for (const auto& t : e.allTiles()) o << "|" << t.live << t.moving << t.pending << "," << t.rx << "," << t.ry << "," << t.rw << "," << t.rh << "," << t.alpha << "," << t.mix << "," << int(t.a.type) << "," << t.a.u << "," << t.a.v;
	return o.str();
}
std::string stateOf(shred::Engine& e) {
	std::ostringstream o;
	o << int(e.mode()) << ":" << e.currentSeed() << ":" << e.telemetry().phase;
	for (int s = 0; s < 2; ++s) { const auto i = e.slotInfo(s); o << ";" << i.effectId << "," << i.assigned << "," << i.progress; }
	for (const auto& f : e.fragments()) o << "|" << f.visible << "," << f.dx << "," << f.dy << "," << f.dw << "," << f.dh << "," << f.u0 << "," << f.v0 << "," << f.u1 << "," << f.v1 << "," << f.alpha << "," << f.effectSlot << "," << f.effAlpha;
	return o.str();
}

template <class Scene> void advance(Scene& s, Canvas& c, int frames, float dt = 1.f / 30.f) {
	for (int i = 0; i < frames; ++i) { s.update(dt); c.draw(s); }
}

// Same state, same video frame, every level. update(0) freezes time and the engine; restores "original".
template <class Scene> std::array<ofPixels, 3> atEveryLevel(Scene& s, Canvas& c, const std::string& tag) {
	std::array<ofPixels, 3> out;
	s.update(0.f);
	for (int i = 0; i < 3; ++i) {
		GLint fb0 = 0, fb1 = 0, vp0[4], vp1[4], tex0 = 0, tex1 = 0;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb0); glGetIntegerv(GL_VIEWPORT, vp0); glGetIntegerv(GL_TEXTURE_BINDING_RECTANGLE_ARB, &tex0);
		const bool ok = s.applyQualityProfile(kLevels[i]);
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb1); glGetIntegerv(GL_VIEWPORT, vp1); glGetIntegerv(GL_TEXTURE_BINDING_RECTANGLE_ARB, &tex1);
		if (!ok || s.effectiveQualityProfile() != kLevels[i]) check(false, tag + ": apply " + kLevels[i]);
		if (fb0 != fb1 || tex0 != tex1 || std::memcmp(vp0, vp1, sizeof(vp0)) != 0) check(false, tag + ": apply " + kLevels[i] + " changed GL bindings or viewport");
		out[i] = c.draw(s);
	}
	s.applyQualityProfile("original");
	return out;
}

// Lower levels must be the same picture (UVs, crops, alignment): the zero-offset difference is the smallest.
void alignment(const std::array<ofPixels, 3>& px, const std::string& tag) {
	for (int i = 1; i < 3; ++i) {
		const double at0 = meanDiff(px[0], px[i]);
		double shifted = 1e9;
		for (auto d : {std::pair<int, int>{3, 0}, {-3, 0}, {0, 3}, {0, -3}}) shifted = std::min(shifted, meanDiff(px[0], px[i], d.first, d.second));
		info("diff " + tag + " " + kLevels[i] + ": mean " + ofToString(at0, 3) + " (best of 3 px shifts " + ofToString(shifted, 3) + "), max " + ofToString(maxDiff(px[0], px[i])));
		check(at0 <= shifted + 0.05, tag + " " + kLevels[i] + ": aligned with original (no UV or crop offset)");
	}
}

// ---------------------------------------------------------------------------
void mosaicChecks(VideoPlaybackService& video, const std::string& outDir) {
	MosaicAssemblyScene cur(video), mixed(video);
	MosaicRefScene ref(video);
	const SceneServices services{};
	cur.setup(services); ref.setup(services); mixed.setup(services);
	cur.activate(); ref.activate(); mixed.activate();
	Canvas a, b, c;
	Sheet sheet;
	check(!cur.applyQualityProfile("aggressive") && !cur.applyQualityProfile("") && cur.targetSizeForTesting() == sizeOf("original"),
		"mosaic: unknown profile refused, targets unchanged");
	const auto modes = cur.modeCatalog();
	check(modes.size() == 14, "mosaic: live catalog has " + ofToString(modes.size()) + " modes");
	int parityWorst = 0, stateMismatch = 0, step = 0;
	for (const auto& m : modes) {
		cur.selectMode(m.modeId); ref.selectMode(m.modeId); mixed.selectMode(m.modeId);
		for (int frames : {20, 90, 200}) {
			// "mixed" changes level on every step; its composition must stay that of the untouched scene.
			for (int i = 0; i < frames; ++i) {
				cur.update(1.f / 30.f); ref.update(1.f / 30.f); mixed.update(1.f / 30.f);
				mixed.applyQualityProfile(kLevels[size_t(step++ / 7) % 3]);
				a.draw(cur); b.draw(ref); c.draw(mixed);
				if (stateOf(cur.engineForTesting()) != stateOf(mixed.engineForTesting())) ++stateMismatch;
			}
			const ofPixels now = a.draw(cur), old = b.draw(ref);
			parityWorst = std::max(parityWorst, maxDiff(now, old));
			c.draw(mixed);
		}
		const auto px = atEveryLevel(cur, a, "mosaic " + m.modeId);
		b.draw(ref); // keeps both scenes' colour-sampling clocks in step
		const ofPixels restored = a.draw(cur);
		check(maxDiff(restored, px[0]) == 0, "mosaic " + m.modeId + ": original after a level cycle is identical");
		check(litFraction(px[0]) > 0.02, "mosaic " + m.modeId + ": frame has content (" + ofToString(litFraction(px[0]), 3) + " lit)");
		alignment(px, "mosaic " + m.modeId);
		sheet.add(m.modeId, px);
		if (m.modeId == "CHROMATIC_EXCAVATION" || m.modeId == "KALEIDOSCOPE_FIELD")
			for (int i = 0; i < 3; ++i) ofSaveImage(px[i], outDir + "/mosaic-" + m.modeId + "-" + kLevels[i] + ".png");
	}
	check(parityWorst == 0, "mosaic: original equals the pre-change scene on the same frames, 14 modes x 3 times (max diff " + ofToString(parityWorst) + ")");
	check(stateMismatch == 0, "mosaic: changing level never changes tiles, layout, timers or random state (" + ofToString(stateMismatch) + " mismatching steps of " + ofToString(step) + ")");
	sheet.save(outDir + "/sheet-mosaic.png");

	// The one intended side effect: the 16x9 colour map is now sampled from the smaller source.
	ofFbo cells;
	cells.allocate(16, 9, GL_RGBA);
	std::array<ofPixels, 3> grid;
	for (int i = 0; i < 3; ++i) {
		const glm::ivec2 s = sizeOf(kLevels[i]);
		ofFbo src;
		src.allocate(s.x, s.y, GL_RGBA);
		const ofTexture* t = video.currentTexture();
		src.begin(); ofClear(0, 0, 0, 255);
		const float k = std::max(float(s.x) / t->getWidth(), float(s.y) / t->getHeight());
		t->draw((s.x - t->getWidth() * k) * 0.5f, (s.y - t->getHeight() * k) * 0.5f, t->getWidth() * k, t->getHeight() * k);
		src.end();
		cells.begin(); ofDisableAlphaBlending(); src.getTexture().draw(0, 0, 16, 9); cells.end();
		grid[i] = readBack(cells);
	}
	for (int i = 1; i < 3; ++i) {
		double sum = 0;
		for (size_t k = 0; k < grid[0].size(); ++k) sum += std::abs(int(grid[0][k]) - int(grid[i][k]));
		info("mosaic colour map " + kLevels[i] + " vs original: mean " + ofToString(sum / grid[0].size(), 2) + ", max " + ofToString(maxDiff(grid[0], grid[i])) + " of 255");
	}

	// Forced failure of either target leaves the whole set and the level as they were.
	cur.applyQualityProfile("original");
	for (int index : {0, 1}) {
		const unsigned id = cur.sourceTextureForTesting();
		const ofPixels before = a.draw(cur);
		const GlCounts g = glCounts();
		cur.failTargetForTesting(index);
		check(!cur.applyQualityProfile("performance"), "mosaic: forced failure of target " + ofToString(index) + " is reported");
		cur.failTargetForTesting(-1);
		check(cur.effectiveQualityProfile() == "original" && cur.sourceTextureForTesting() == id && cur.targetSizeForTesting() == sizeOf("original")
			&& cur.desatSizeForTesting() == sizeOf("original") && glCounts() == g, "mosaic: failure keeps both targets, the level and the GL objects");
		check(maxDiff(before, a.draw(cur)) == 0, "mosaic: output unchanged after the failure");
	}
	const GlCounts first = glCounts();
	for (int i = 0; i < 200; ++i) { cur.applyQualityProfile(kLevels[size_t(i) % 3]); a.draw(cur); }
	cur.applyQualityProfile("original");
	check(glCounts() == first, "mosaic: 200 direct level changes, GL objects unchanged (" + text(glCounts()) + ")");
	const unsigned id = cur.sourceTextureForTesting();
	cur.applyQualityProfile("original");
	check(cur.sourceTextureForTesting() == id, "mosaic: applying the effective level again reallocates nothing");

	// DESKTOP timing only: draw + glFinish.
	for (const char* m : {"OPEN_SLOT_PUZZLE", "CHROMATIC_EXCAVATION", "HIERARCHICAL_MOSAIC"}) {
		cur.selectMode(m);
		advance(cur, a, 90);
		for (const auto& level : kLevels) {
			cur.applyQualityProfile(level);
			cur.update(0.f);
			info(std::string("desktop draw ms mosaic ") + m + " " + level + ": " + ofToString(drawMs(cur, a.fbo), 3));
		}
		cur.applyQualityProfile("original");
	}
	cur.shutdown(); ref.shutdown(); mixed.shutdown();
	check(glGetError() == GL_NO_ERROR, "mosaic checks left no GL error");
}

// Runs the engine until `slots` effect slots are fully faded in (or gives up).
bool settleEffects(ShredReconstructionScene& s, Canvas& c, int slots) {
	for (int i = 0; i < 1200; ++i) {
		s.update(0.2f);
		int ready = 0;
		for (int k = 0; k < 2; ++k) { const auto in = s.engineForTesting().slotInfo(k); if (!in.retiring && in.assigned >= 1 && in.progress > 0.5f) ++ready; }
		if (ready >= slots) { c.draw(s); return true; }
	}
	return false;
}
int drawnSlots(const ShredReconstructionScene& s) { return int(!s.effectDrawnForTesting(0).empty()) + int(!s.effectDrawnForTesting(1).empty()); }

// One effect, full frame: how far is each reduced rendering from the original, with and without the pixel scaling?
void effectScaleChecks(const ofTexture& video, const std::vector<std::string>& ids, const std::string& outDir) {
	videoeffects::VideoEffectService service;
	check(service.setup(), "effects: service for the shader comparison");
	Sheet sheet;
	for (const auto& id : ids) {
		auto fx = service.createInstance(id);
		if (!fx || !fx->isReady()) { check(false, "effects: " + id + " unavailable"); continue; }
		auto render = [&](glm::ivec2 s, bool scaled) {
			ofFbo src, dst, up;
			src.allocate(s.x, s.y, GL_RGBA); dst.allocate(s.x, s.y, GL_RGBA); up.allocate(W, H, GL_RGBA);
			src.begin(); ofClear(0, 0, 0, 255); ofSetColor(255); video.draw(0, 0, s.x, s.y); src.end();
			dst.begin(); ofDisableAlphaBlending(); ofClear(0, 0, 0, 255);
			videoeffects::VideoEffectContext ctx;
			ctx.sourceTexture = &src.getTexture(); ctx.destinationRect = ofRectangle(0, 0, s.x, s.y); ctx.time = 3.5f; ctx.deltaTime = 1.f / 30.f; ctx.alpha = 1.f;
			videoeffects::VideoEffectParameters params;
			if (scaled) ShredReconstructionScene::applyPixelScale(*service.getDefinition(id), float(s.x) / W, params);
			fx->update(ctx, params); fx->render(ctx, params); dst.end();
			up.begin(); ofDisableAlphaBlending(); ofSetColor(255); dst.getTexture().draw(0, 0, W, H); up.end();
			return readBack(up);
		};
		const std::array<ofPixels, 3> px{render({1280, 720}, true), render({960, 540}, true), render({640, 360}, true)};
		videoeffects::VideoEffectParameters probe;
		ShredReconstructionScene::applyPixelScale(*service.getDefinition(id), 0.5f, probe);
		const bool scalable = !probe.all().empty();
		std::string line = "effect " + id + (scalable ? " (pixel parameters scaled)" : "") + ": mean diff vs original";
		bool better = true;
		for (int i = 1; i < 3; ++i) {
			const double with = meanDiff(px[0], px[i]), without = meanDiff(px[0], render(sizeOf(kLevels[i]), false));
			line += "  " + kLevels[i] + " " + ofToString(with, 2) + (scalable ? " (unscaled " + ofToString(without, 2) + ")" : "");
			if (scalable) better = better && with <= without + 0.05;
		}
		info(line);
		if (scalable) check(better, "effects: " + id + " is closer to the original with its pixel parameters scaled");
		sheet.add(id, px);
	}
	sheet.save(outDir + "/sheet-shred-effects-fullframe.png");
}

void shredChecks(VideoPlaybackService& video, const std::string& outDir) {
	ShredReconstructionScene cur(video), mixed(video);
	ShredRefScene ref(video);
	const SceneServices services{};
	cur.setup(services); ref.setup(services); mixed.setup(services);
	cur.activate(); ref.activate(); mixed.activate();
	Canvas a, b, c;
	Sheet sheet, loads;
	std::string list;
	for (const auto& id : cur.candidatesForTesting()) list += " " + id;
	info("shred effect candidates (" + ofToString(cur.candidatesForTesting().size()) + "):" + list);
	for (const auto& e : cur.excludedForTesting()) info("shred excluded: " + e);
	check(!cur.applyQualityProfile("aggressive") && cur.targetSizeForTesting(0) == sizeOf("original"), "shred: unknown profile refused, targets unchanged");
	const auto modes = cur.modeCatalog();
	check(modes.size() == 13, "shred: live catalog has " + ofToString(modes.size()) + " modes");
	int parityWorst = 0, stateMismatch = 0, step = 0, parityWithEffects = 0;
	for (const auto& m : modes) {
		cur.selectMode(m.modeId); ref.selectMode(m.modeId); mixed.selectMode(m.modeId);
		for (int frames : {30, 150, 420}) {
			for (int i = 0; i < frames; ++i) {
				cur.update(0.1f); ref.update(0.1f); mixed.update(0.1f);
				mixed.applyQualityProfile(kLevels[size_t(step++ / 7) % 3]);
				c.draw(mixed);
				if (stateOf(cur.engineForTesting()) != stateOf(mixed.engineForTesting())) ++stateMismatch;
			}
			const ofPixels now = a.draw(cur), old = b.draw(ref);
			parityWorst = std::max(parityWorst, maxDiff(now, old));
			if (drawnSlots(cur) > 0) ++parityWithEffects;
		}
		const auto px = atEveryLevel(cur, a, "shred " + m.modeId);
		check(maxDiff(a.draw(cur), px[0]) == 0, "shred " + m.modeId + ": original after a level cycle is identical");
		check(litFraction(px[0]) > 0.02, "shred " + m.modeId + ": frame has content (" + ofToString(litFraction(px[0]), 3) + " lit, " + ofToString(drawnSlots(cur)) + " effects)");
		alignment(px, "shred " + m.modeId);
		sheet.add(m.modeId + " fx" + ofToString(drawnSlots(cur)), px);
	}
	check(parityWorst == 0, "shred: original equals the pre-change scene on the same frames, 13 modes x 3 times, " + ofToString(parityWithEffects) + " with effects (max diff " + ofToString(parityWorst) + ")");
	check(parityWithEffects > 0, "shred: the parity set includes active effects");
	check(stateMismatch == 0, "shred: changing level never changes fragments, effect slots, timers or random state (" + ofToString(stateMismatch) + " mismatching steps of " + ofToString(step) + ")");
	sheet.save(outDir + "/sheet-shred.png");

	// Controlled 0 / 1 / 2 effect workloads.
	const auto candidates = cur.candidatesForTesting();
	for (const char* m : {"shred", "recursive", "moire"}) {
		cur.selectMode(m);
		for (int slots = 0; slots <= 2; ++slots) {
			shred::Engine& e = cur.engineForTesting();
			cur.reset();
			e.setEffectsEnabled(slots > 0);
			std::vector<std::string> use{"chromatic_aberration", "scanlines"};
			if (slots == 1) use = {"chromatic_aberration"};
			e.setEffectCandidates(use);
			const bool reached = slots == 0 ? (advance(cur, a, 200, 0.2f), true) : settleEffects(cur, a, slots);
			const auto px = atEveryLevel(cur, a, std::string("shred ") + m);
			check(reached && drawnSlots(cur) == slots, std::string("shred ") + m + ": " + ofToString(slots) + " active effects rendered (" + ofToString(drawnSlots(cur)) + ")");
			alignment(px, std::string("shred ") + m + " fx" + ofToString(slots));
			loads.add(std::string(m) + " effects=" + ofToString(slots), px);
			if (slots == 2) for (int i = 0; i < 3; ++i) ofSaveImage(px[i], outDir + "/shred-" + m + "-2fx-" + kLevels[i] + ".png");
		}
	}
	// Every candidate through the real fragment pipeline.
	cur.selectMode("shred");
	int composed = 0;
	for (const auto& id : candidates) {
		cur.reset();
		cur.engineForTesting().setEffectsEnabled(true);
		cur.engineForTesting().setEffectCandidates({id});
		if (!settleEffects(cur, a, 1)) { check(false, "shred: effect " + id + " never became active"); continue; }
		const auto px = atEveryLevel(cur, a, "shred effect " + id);
		check(cur.effectDrawnForTesting(0) == id || cur.effectDrawnForTesting(1) == id, "shred: " + id + " rendered through fragments at every level");
		loads.add("fragments " + id, px);
		++composed;
	}
	info("shred: " + ofToString(composed) + " of " + ofToString(candidates.size()) + " candidates composed");
	loads.save(outDir + "/sheet-shred-effects.png");
	effectScaleChecks(*video.currentTexture(), candidates, outDir);

	// Turnover while the level changes: slots fade in and out, nothing leaks.
	cur.reset();
	cur.engineForTesting().setEffectsEnabled(true);
	cur.engineForTesting().setEffectCandidates(candidates);
	std::set<std::string> seen;
	std::array<int, 3> active{0, 0, 0};
	advance(cur, a, 20, 0.2f);
	const GlCounts first = glCounts();
	for (int i = 0; i < 3000; ++i) {
		if (i % 25 == 0) cur.applyQualityProfile(kLevels[size_t(i / 25) % 3]);
		cur.update(0.2f);
		a.draw(cur);
		++active[size_t(drawnSlots(cur))];
		for (int k = 0; k < 2; ++k) if (!cur.effectDrawnForTesting(k).empty()) seen.insert(cur.effectDrawnForTesting(k));
	}
	cur.applyQualityProfile("original");
	info("turnover: 600 simulated s, 120 level changes, frames with 0/1/2 effects " + ofToString(active[0]) + "/" + ofToString(active[1]) + "/" + ofToString(active[2])
		+ ", distinct effects " + ofToString(seen.size()));
	check(active[0] > 0 && active[1] > 0 && active[2] > 0 && seen.size() >= 6, "turnover covers zero, one and two active effects");
	check(glCounts() == first, "turnover: GL objects unchanged (" + text(glCounts()) + ")");

	for (int index : {0, 1, 2, 3}) {
		std::array<unsigned, 2> ids{cur.effectTextureForTesting(0), cur.effectTextureForTesting(1)};
		const ofPixels before = (cur.update(0.f), a.draw(cur));
		const GlCounts g = glCounts();
		cur.failTargetForTesting(index);
		check(!cur.applyQualityProfile("performance"), "shred: forced failure of target " + ofToString(index) + " is reported");
		cur.failTargetForTesting(-1);
		bool same = cur.effectiveQualityProfile() == "original" && cur.effectTextureForTesting(0) == ids[0] && cur.effectTextureForTesting(1) == ids[1] && glCounts() == g;
		for (int k = 0; k < 4; ++k) same = same && cur.targetSizeForTesting(k) == sizeOf("original");
		check(same, "shred: failure keeps all four targets, the level and the GL objects");
		check(maxDiff(before, a.draw(cur)) == 0, "shred: output unchanged after the failure");
	}

	// DESKTOP timing only: draw + glFinish.
	for (const char* m : {"shred", "recursive", "moire"}) {
		for (int slots : {0, 2}) {
			cur.selectMode(m);
			cur.reset();
			cur.engineForTesting().setEffectsEnabled(slots > 0);
			cur.engineForTesting().setEffectCandidates({"water_refraction", "pixel_sorting"});
			if (slots == 0) advance(cur, a, 100, 0.2f); else settleEffects(cur, a, 2);
			for (const auto& level : kLevels) {
				cur.applyQualityProfile(level);
				cur.update(0.f); a.draw(cur);
				info(std::string("desktop draw ms shred ") + m + " fx" + ofToString(drawnSlots(cur)) + " " + level + ": " + ofToString(drawMs(cur, a.fbo), 3));
			}
			cur.applyQualityProfile("original");
		}
	}
	cur.shutdown(); ref.shutdown(); mixed.shutdown();
	check(glGetError() == GL_NO_ERROR, "shred checks left no GL error");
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
	HarnessApp(std::string mode, std::string outDir) : mode_(std::move(mode)), outDir_(std::move(outDir)) {}

	void setup() override {
		runtime_.installMosaicAssemblyProductionScene();
		settingsPath_ = outDir_ + "/settings-" + mode_ + ".json";
		runtime_.setInstallationSettingsPath(settingsPath_);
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
		runtime_.setAdaptiveMetricsOverrideForTesting([this](double now) {
			adaptive::Metrics m;
			if (frameMs_ > 0) m.frameTimeMs = adaptive::Reading{frameMs_, now};
			if (tempC_ > 0) m.tempC = adaptive::Reading{tempC_, now};
			return m;
		});
		info("telemetry is INJECTED (synthetic) in this run");
		runtime_.setup();
		step("wait for video and Mosaic", nullptr, [this](double e) {
			return e > 3.0 && idle() && activeScene() == "mosaic-assembly" && runtime_.videoForTesting().currentTexture() != nullptr;
		});
		if (mode_ == "scale") buildScale();
		else if (mode_ == "scale-off") buildOff();
		else buildLegacy();
	}

	void update() override {
		if (finished_) return;
		if (!pendingKeys_.empty()) {
			runtime_.keyPressed(pendingKeys_.front());
			pendingKeys_.pop_front();
		}
		GLint fb0 = 0, fb1 = 0, vp0[4], vp1[4];
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb0);
		glGetIntegerv(GL_VIEWPORT, vp0);
		const int applied = counters().applied;
		runtime_.update(ofGetLastFrameTime());
		if (counters().applied != applied) {
			glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb1);
			glGetIntegerv(GL_VIEWPORT, vp1);
			const GLenum err = glGetError();
			++runtimeApplies_;
			if (fb0 != fb1 || std::memcmp(vp0, vp1, sizeof(vp0)) != 0 || err != GL_NO_ERROR) check(false, "runtime apply disturbed GL state (error " + ofToString(int(err)) + ")");
		}
		runSteps();
	}

	void draw() override {
		if (finished_) return;
		runtime_.draw();
		const GLenum err = glGetError();
		if (err != GL_NO_ERROR) ++glErrors_;
		if (!shot_.empty()) {
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(outDir_ + "/" + shot_);
			shot_.clear();
		}
	}
	void exit() override { runtime_.exit(); }

private:
	using R = adaptive::AdaptiveQualityRuntime;
	R::Counters counters() const { return runtime_.adaptiveQuality() ? runtime_.adaptiveQuality()->counters() : R::Counters{}; }
	R::Snapshot snap() const { return runtime_.adaptiveQuality() ? runtime_.adaptiveQuality()->snapshot() : R::Snapshot{}; }
	std::string activeScene() const { return runtime_.currentHudFrameData().sceneManager.activeSceneId; }
	bool idle() const { return runtime_.currentHudFrameData().sceneManager.transitionPhase == SceneTransitionPhase::Idle; }
	MosaicAssemblyScene& mosaicScene() { return runtime_.mosaicForTesting(); }
	ShredReconstructionScene& shredScene() { return runtime_.shredForTesting(); }
	bool isMosaic() const { return activeScene() == "mosaic-assembly"; }
	// Every target of the live scene at the level's size.
	bool targetsAre(const std::string& level) {
		const glm::ivec2 s = sizeOf(level);
		if (isMosaic()) return mosaicScene().targetSizeForTesting() == s && mosaicScene().desatSizeForTesting() == s;
		bool ok = true;
		for (int i = 0; i < 4; ++i) ok = ok && shredScene().targetSizeForTesting(i) == s;
		return ok;
	}
	std::string modeKey() { return isMosaic() ? mosaicScene().qualityCapabilityKey() : shredScene().qualityCapabilityKey(); }
	std::string diag() {
		const auto s = snap();
		return s.sceneId + " [" + s.capability + "] setting " + s.setting + ", effective " + s.effectiveProfileId + (s.fallback ? " (fallback)" : "") + (s.reason.empty() ? "" : ", " + s.reason);
	}
	void setProfile(const std::string& v) {
		installation::Request r;
		r.kind = installation::Request::Kind::SetPerformanceProfile;
		r.text = v;
		if (!runtime_.submitInstallationRequest(r).accepted) check(false, "setting " + v + " rejected");
	}
	std::string savedProfile() const {
		if (!ofFile::doesFileExist(settingsPath_, false)) return "";
		return ofLoadJson(settingsPath_).value("renderQuality", std::string());
	}
	void telemetry(double frameMs, double tempC) { frameMs_ = frameMs; tempC_ = tempC; }
	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		steps_.push_back(Step{std::move(name), std::move(enter), std::move(done), timeout});
	}
	void act(std::string name, std::function<void()> f) { step(std::move(name), std::move(f), [](double) { return true; }); }
	void hold(std::string name, double seconds, std::function<void()> enter) {
		step(std::move(name), std::move(enter), [seconds](double e) { return e >= seconds; }, seconds + 30.0);
	}
	void waitScene(const std::string& id, int key) {
		step("switch to " + id, [this, key] { pendingKeys_.push_back(key); }, [this, id](double e) { return e > 0.5 && idle() && activeScene() == id; });
	}
	void untilLevel(const std::string& name, const std::string& level, std::function<void()> enter, double timeout = 40.0) {
		step(name, std::move(enter), [this, level](double) { return idle() && snap().effectiveProfileId == level && !snap().pending; }, timeout);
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
			return;
		}
		const double elapsed = now - stepStart_;
		const bool done = s.done(elapsed);
		if (!done && elapsed < s.timeout) return;
		if (!done) check(false, "step timed out: " + s.name + " | " + diag());
		steps_.pop_front();
		entered_ = false;
	}
	void finish() {
		finished_ = true;
		check(glErrors_ == 0, "no GL error after any runtime draw (" + ofToString(glErrors_) + ")");
		std::cout << "[harness] RESULT mode=" << mode_ << " " << (g_total - g_failures) << "/" << g_total << " checks passed" << std::endl;
		ofExit(g_failures == 0 ? 0 : 1);
	}

	struct Probe {
		const void* service = nullptr;
		uint64_t activations = 0;
		std::string media;
		double position = -1;
	};
	Probe probe() const {
		Probe p;
		const VideoPlaybackService& v = runtime_.videoForTesting();
		p.service = &v;
		p.activations = v.activationCount();
		const VideoPlaybackStatus st = v.status();
		p.media = st.mediaId.value_or("");
		p.position = st.positionSeconds.value_or(-1.0f);
		return p;
	}
	static std::string text_(const Probe& p) { return "media=" + p.media + " activation=" + ofToString(p.activations) + " position=" + ofToString(p.position, 2) + "s"; }
	void videoCheck(const std::string& tag, const Probe& from) {
		const Probe p = probe();
		check(p.service == from.service, tag + ": same VideoPlaybackService");
		if (p.activations == from.activations)
			check(p.media == from.media && p.position >= 0 && std::fabs(p.position - from.position) > 0.1, tag + ": playhead progressing, no reload [" + text_(from) + "] -> [" + text_(p) + "]");
		else
			info(tag + ": normal clip advance [" + text_(from) + "] -> [" + text_(p) + "]");
	}

	// Every mode at every fixed level in the real runtime.
	void matrix(const std::string& sceneId, const std::vector<std::string>& modes) {
		for (const auto& mode : modes) {
			for (const auto& level : kLevels) {
				step(sceneId + " " + mode + " " + level, [this, mode, level] {
					const bool ok = isMosaic() ? mosaicScene().selectMode(mode) : shredScene().selectMode(mode);
					if (!ok) check(false, "select " + mode);
					setProfile(level);
				}, [this](double e) { return e >= 0.6; });
				act("check", [this, sceneId, mode, level] {
					const auto s = snap();
					const bool ok = s.sceneId == sceneId && s.mode == R::Mode::Fixed && s.capability == mode && modeKey() == mode
						&& s.effectiveProfileId == level && !s.fallback && s.eligibleProfiles == 3 && s.experimental && targetsAre(level);
					check(ok, "matrix " + sceneId + " " + mode + " " + level + " effective, targets " + ofToString(sizeOf(level).x) + "x" + ofToString(sizeOf(level).y) + (ok ? "" : " | " + diag()));
					if (ok) ++matrixOk_;
				});
			}
		}
	}

	// Ten O -> B -> P -> O cycles through the setting.
	void cycles(const std::string& sceneId) {
		for (int k = 1; k <= 10; ++k) {
			for (const char* level : {"balanced", "performance", "original"}) {
				const std::string l = level;
				untilLevel(sceneId + " cycle " + ofToString(k) + " " + l, l, [this, l] { setProfile(l); });
				hold("render", 0.3, nullptr);
				act("check", [this, l, k] { if (!targetsAre(l)) check(false, "cycle " + ofToString(k) + " " + l + " target size"); });
			}
			act("resources", [this, sceneId, k] {
				const GlCounts c = glCounts();
				const double rss = rssMiB();
				info("resources " + sceneId + " cycle " + ofToString(k) + ": " + text(c) + " rssMiB=" + ofToString(rss, 1));
				if (k == 2) { counts_ = c; rss_ = rss; } // cycle 1 includes first-use allocations
				if (k == 10) {
					check(c.fbos == counts_.fbos && c.programs == counts_.programs && c.textures <= counts_.textures + 2,
						sceneId + ": 10 cycles, no progressive GL object growth (cycle 2: " + text(counts_) + "; cycle 10: " + text(c) + ")");
					check(rss - rss_ < 48.0, sceneId + ": no progressive resident-memory growth, cycle 2 -> 10: " + ofToString(rss - rss_, 1) + " MiB");
				}
			});
		}
	}

	void dynamicCases(const std::string& sceneId, const std::string& neighbour, int away, int back, const std::string& otherMode) {
		act("dynamic", [this] { telemetry(33.3, 55.0); setProfile("dynamic"); });
		untilLevel(sceneId + " dynamic starts at original", "original", nullptr, 10.0);
		hold("settle", 1.0, nullptr);
		act("check", [this] {
			check(snap().mode == R::Mode::Active && targetsAre("original") && savedProfile() == "dynamic", "dynamic active at original and saved | " + diag());
			settingsBefore_ = ofBufferFromFile(settingsPath_).getText();
			probe_ = probe();
		});
		untilLevel(sceneId + " load -> balanced", "balanced", [this] { telemetry(60.0, 55.0); });
		untilLevel(sceneId + " load -> performance", "performance", nullptr);
		hold("settle", 1.0, [this] { telemetry(40.0, 69.0); });
		act("check", [this] { check(targetsAre("performance"), "downshifts reached 640x360 targets"); videoCheck("after downshifts", probe_); });
		untilLevel(sceneId + " healthy -> balanced", "balanced", [this] { probe_ = probe(); telemetry(33.3, 55.0); });
		untilLevel(sceneId + " healthy -> original", "original", nullptr);
		act("check", [this] { check(targetsAre("original"), "recovery restored 1280x720 targets"); videoCheck("after recovery", probe_); });
		untilLevel(sceneId + " heat -> balanced", "balanced", [this] { telemetry(33.3, 80.0); });
		act("hold", [this] { telemetry(40.0, 69.0); });

		act("mode switch while reduced", [this, otherMode] { if (isMosaic()) mosaicScene().selectMode(otherMode); else shredScene().selectMode(otherMode); });
		hold("settle", 3.0, nullptr);
		act("check", [this, otherMode] { check(snap().capability == otherMode && snap().effectiveProfileId == "balanced" && targetsAre("balanced"), "the level carries across a mode change | " + diag()); });

		step(sceneId + ": mode change while a request is pending", [this] { invalid_ = counters().invalidated; applied_ = counters().applied; telemetry(60.0, 55.0); }, [this](double) {
			if (!snap().pending) return false;
			if (isMosaic()) mosaicScene().selectMode(mosaicScene().modeCatalog()[0].modeId); else shredScene().selectMode(shredScene().modeCatalog()[0].modeId);
			telemetry(40.0, 69.0);
			return true;
		});
		hold("settle", 1.0, nullptr);
		act("check", [this] { check(counters().invalidated - invalid_ == 1 && counters().applied == applied_ && snap().effectiveProfileId == "balanced", "mode change invalidates the pending request | " + diag()); });

		step(sceneId + ": deactivate while a request is pending", [this] { invalid_ = counters().invalidated; applied_ = counters().applied; telemetry(60.0, 55.0); }, [this, away](double) {
			if (!snap().pending) return false;
			pendingKeys_.push_back(away); // delivered before the next update(), i.e. before execution
			return true;
		});
		step("transition away", nullptr, [this, neighbour](double e) { return e > 0.5 && idle() && activeScene() == neighbour; });
		act("check", [this] { check(counters().invalidated - invalid_ == 1 && counters().applied == applied_, "deactivation invalidates the pending request, never applied"); telemetry(40.0, 69.0); });
		waitScene(sceneId, back);
		hold("re-entry", 3.0, nullptr);
		act("check", [this] { check(snap().effectiveProfileId == "balanced" && targetsAre("balanced"), "re-entry keeps the retained level | " + diag()); });
		act("check settings", [this] { check(ofBufferFromFile(settingsPath_).getText() == settingsBefore_ && savedProfile() == "dynamic", "automatic changes were not persisted"); });

		untilLevel(sceneId + " fixed original while reduced", "original", [this] { setProfile("original"); }, 5.0);
		untilLevel(sceneId + " fixed performance", "performance", [this] { setProfile("performance"); }, 5.0);
		untilLevel(sceneId + " dynamic after a fixed level starts at original", "original", [this] { telemetry(33.3, 55.0); setProfile("dynamic"); }, 5.0);
		act("inject allocation failure", [this] { if (isMosaic()) mosaicScene().failTargetForTesting(1); else shredScene().failTargetForTesting(3); failed_ = counters().failed; });
		hold("failure: bounded retries", 14.0, [this] { telemetry(60.0, 55.0); });
		act("check", [this] {
			check(counters().failed - failed_ == 2 && snap().suspended && snap().effectiveProfileId == "original" && targetsAre("original"),
				"forced failure under dynamic: 2 attempts, suspended, all targets stay 1280x720 (" + ofToString(counters().failed - failed_) + ") | " + diag());
			failed_ = counters().failed;
			setProfile("performance");
		});
		hold("failure under a fixed setting", 3.0, nullptr);
		act("check", [this] {
			check(counters().failed - failed_ == 1 && snap().effectiveProfileId == "original" && targetsAre("original"), "fixed setting: one failed attempt, no retry loop, original retained | " + diag());
			if (isMosaic()) mosaicScene().failTargetForTesting(-1); else shredScene().failTargetForTesting(-1);
			telemetry(33.3, 55.0);
		});
		untilLevel(sceneId + " recovers on the next setting change", "balanced", [this] { setProfile("balanced"); }, 5.0);
		act("screenshot", [this, sceneId] { shot_ = "runtime-" + sceneId + "-balanced.png"; });
		hold("capture", 0.3, nullptr);
		untilLevel(sceneId + " original", "original", [this] { setProfile("original"); }, 5.0);
	}

	void buildScale() {
		act("mosaic standalone checks", [this] { mosaicChecks(const_cast<VideoPlaybackService&>(runtime_.videoForTesting()), outDir_); });
		act("shred standalone checks", [this] { shredChecks(const_cast<VideoPlaybackService&>(runtime_.videoForTesting()), outDir_); });
		std::vector<std::string> mm, sm;
		for (int i = 0; i < mosaic::kModeCount; ++i) mm.push_back(mosaic::spec(mosaic::ModeId(i)).key);
		for (int i = 0; i < shred::kModeCount; ++i) sm.push_back(shred::spec(shred::ModeId(i)).key);
		matrix("mosaic-assembly", mm);
		cycles("mosaic-assembly");
		dynamicCases("mosaic-assembly", "shred-reconstruction", '[', ']', "ECHO_MATRIX");
		waitScene("shred-reconstruction", '[');
		matrix("shred-reconstruction", sm);
		cycles("shred-reconstruction");
		dynamicCases("shred-reconstruction", "mosaic-assembly", ']', '[', "moire");
		act("matrix summary", [this] { check(matrixOk_ == 81, "81 mode/level combinations effective in the real runtime (" + ofToString(matrixOk_) + ")"); info("runtime applies " + ofToString(runtimeApplies_)); probe_ = probe(); });
		hold("playhead", 2.0, nullptr);
		act("video", [this] { videoCheck("end of run", probe_); });
	}

	// Gates unset: both scenes behave as before this change.
	void buildOff() {
		for (const std::string id : {"mosaic-assembly", "shred-reconstruction"}) {
			if (id == "shred-reconstruction") waitScene(id, '[');
			hold(id + ": gate off, fixed performance under load and heat", 6.0, [this] { telemetry(80.0, 85.0); setProfile("performance"); });
			act("check", [this] { info(diag()); check(snap().fallback && snap().effectiveProfileId == "default" && targetsAre("original") && counters().requests == 0 && counters().applied == 0, "gate off: fallback to default, targets 1280x720, nothing applied"); });
			hold(id + ": gate off, dynamic under load and heat", 15.0, [this] { setProfile("dynamic"); });
			act("check", [this] { info(diag()); check(snap().effectiveProfileId == "default" && targetsAre("original") && counters().requests == 0 && counters().applied == 0, "gate off: dynamic changes nothing"); });
		}
	}

	// Gates on AND the legacy pi environment: the legacy size wins, no live writer.
	void buildLegacy() {
		for (const std::string id : {"mosaic-assembly", "shred-reconstruction"}) {
			if (id == "shred-reconstruction") waitScene(id, '[');
			for (const char* setting : {"original", "performance", "balanced", "dynamic"}) {
				const std::string v = setting;
				hold(id + ": legacy pi, " + v, v == "dynamic" ? 12.0 : 2.0, [this, v] { telemetry(v == "dynamic" ? 80.0 : 33.3, v == "dynamic" ? 85.0 : 55.0); setProfile(v); });
				act("check", [this, v] {
					info(diag());
					check(snap().mode == R::Mode::Disabled && snap().reason.find("legacy") != std::string::npos && targetsAre("performance") && counters().applied == 0 && counters().requests == 0,
						"legacy pi + " + v + ": disabled with a reason, legacy 640x360 targets untouched");
				});
			}
		}
	}

	ExperienceRuntime runtime_;
	std::string mode_, outDir_, settingsPath_, settingsBefore_, shot_;
	std::deque<Step> steps_;
	std::deque<int> pendingKeys_;
	bool entered_ = false, finished_ = false;
	double stepStart_ = 0, rss_ = 0, frameMs_ = 33.3, tempC_ = 55.0;
	int matrixOk_ = 0, glErrors_ = 0, runtimeApplies_ = 0, invalid_ = 0, applied_ = 0, failed_ = 0;
	Probe probe_;
	GlCounts counts_;
};

} // namespace

int main(int argc, char** argv) {
	if (argc < 3) { std::cerr << "usage: harness scale|scale-off|scale-legacy <output dir>\n"; return 2; }
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1], argv[2]));
	return ofRunMainLoop();
}
