// DESKTOP VERIFICATION HARNESS for HUD-007 Phase 1 selectors. Not part of the application (it
// lives outside src/). Drives the real ExperienceRuntime, production scene roster, Shared Video and
// GL; keys are injected through ExperienceRuntime::keyPressed (the call ofApp::keyPressed makes).
// It does NOT exercise the OS/GLFW keyboard path.
//
// Build and run: test/hud_selector_desktop/run.sh <output dir>

#include "ExperienceRuntime.h"
#include "HudSelectorModel.h"

#include "ofMain.h"

#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace {

using hudpresent::HudChevron;
using hudpresent::HudSelectorKind;

int g_total = 0, g_failures = 0;
void check(bool ok, const std::string& what) {
	g_total++;
	if (!ok) g_failures++;
	(ok ? std::cout : std::cerr) << "[harness] " << (ok ? "ok   " : "FAIL ") << what << std::endl;
}
void info(const std::string& s) { std::cout << "[harness] " << s << std::endl; }

const std::string kScene = hudpresent::kSceneSelectorRegionId;
const std::string kMode = hudpresent::kModeSelectorRegionId;
const std::string kMedia = hudpresent::kMediaSelectorRegionId;

struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double elapsed)> done;
	double timeout = 30.0;
};

struct Snap {
	std::string scene, mode, media;
	uint64_t serial = 0, activations = 0;
};

class HarnessApp : public ofBaseApp {
public:
	explicit HarnessApp(std::string outDir) : out_(std::move(outDir)) {}

	void setup() override {
		runtime_.installBlobProductionScene(ExperienceRuntime::ProductionRoster::Production);
		runtime_.setInstallationSettingsPath(out_ + "/settings.json");
		runtime_.setSkinScheduleEnabled(true); // the production look, as ofApp sets it
		runtime_.setTypographyPresetEnabled(true);
		runtime_.setup();
		build();
	}

	void update() override {
		if (finished_) return;
		if (!keys_.empty()) { // one key per frame, between frames like a real key event
			runtime_.keyPressed(keys_.front());
			keys_.pop_front();
		}
		runtime_.update(ofGetLastFrameTime());
		if (keys_.empty()) runSteps();
	}

	void draw() override {
		runtime_.draw();
		if (!shot_.empty()) {
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(out_ + "/" + shot_ + ".png");
			info("screenshot " + shot_ + ".png");
			shot_.clear();
		}
	}

	void exit() override { runtime_.exit(); }

private:
	// -- inspection ---------------------------------------------------------------------------
	const HudFrameData& frame() const { return runtime_.currentHudFrameData(); }
	std::string focused() const {
		const auto& f = runtime_.hudForTesting().focus().focused();
		return f ? *f : std::string();
	}
	std::string scene() const { return frame().sceneManager.activeSceneId; }
	bool idle() const { return frame().sceneManager.transitionPhase == SceneTransitionPhase::Idle; }
	std::string mode() const { return frame().scene.mode ? frame().scene.mode->modeId : std::string(); }
	std::string media() const { return frame().video && frame().video->mediaId ? *frame().video->mediaId : std::string(); }
	bool videoReady() const { return frame().video && frame().video->health == VideoPlaybackHealth::Ready; }
	const ExperienceRuntime::FocusActivationRecord& rec() const { return runtime_.lastFocusActivationForTesting(); }
	hudpresent::HudSelectorState state(HudSelectorKind k) const { return runtime_.hudForTesting().selectorState(k); }
	Snap snap() const { return {scene(), mode(), media(), rec().serial, runtime_.videoForTesting().activationCount()}; }
	static std::string chev(HudChevron c) { return c == HudChevron::None ? "none" : c == HudChevron::Dim ? "dim" : "active"; }
	std::string describe(HudSelectorKind k) const {
		const auto s = state(k);
		return std::string(s.present ? "" : "absent ") + "<" + chev(s.previous) + " " + chev(s.next) + ">";
	}

	// -- script helpers -----------------------------------------------------------------------
	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		steps_.push_back({std::move(name), std::move(enter), std::move(done), timeout});
	}
	void act(std::function<void()> f) { step("", std::move(f), [](double) { return true; }); }
	void wait(double s) { step("", nullptr, [s](double e) { return e >= s; }, s + 30.0); }
	void key(int k) { act([this, k] { keys_.push_back(k); }); wait(0.15); }
	void settle() {
		step("", nullptr, [this](double e) { return e > 1.2 && idle() && !scene().empty() && videoReady(); }, 40.0);
	}
	void shot(const std::string& name) { act([this, name] { shot_ = name; }); wait(0.1); }
	// Presses Down until `target` holds focus (bounded by one full ring).
	void focusOn(const std::string& target) {
		auto n = std::make_shared<int>(0);
		step("focus " + target, nullptr, [this, target, n](double) {
			if (focused() == target) return true;
			if (++*n > 40) return false;
			keys_.push_back(OF_KEY_DOWN);
			return false;
		}, 10.0);
		wait(0.1);
	}
	void mark() { act([this] { before_ = snap(); }); }

	void build() {
		settle();
		wait(1.0);
		traversal();
		sceneSelector();
		modeAndMedia();
		nonSelectors();
		settingsModal();
		orbitModal();
		hiddenHud();
		everyScene();
		noModeScene();
		parameterRows();
		skins();
	}

	void traversal() {
		mark();
		auto seen = std::make_shared<std::vector<std::string>>();
		for (int i = 0; i < 20; ++i) {
			key(OF_KEY_DOWN);
			act([this, seen] { seen->push_back(focused()); });
		}
		act([this, seen] {
			std::vector<std::string> ring;
			for (const auto& f : *seen) {
				if (!ring.empty() && f == ring.front()) break;
				ring.push_back(f);
			}
			std::string all;
			for (const auto& f : ring) all += f + " | ";
			info("Down ring on " + scene() + ": " + all);
			auto at = [&ring](const std::string& id) { return std::find(ring.begin(), ring.end(), id) - ring.begin(); };
			check(at(kScene) < long(ring.size()) && at(kMode) == at(kScene) + 1 && at(kMedia) < long(ring.size()) && at(kMedia) > at(kMode),
				"scene then mode, media further down");
			bool rowsOnly = true;
			for (long i = at(kMode) + 1; i < at(kMedia) && i < long(ring.size()); ++i) rowsOnly = rowsOnly && ring[size_t(i)].rfind("interactive.region", 0) == 0;
			check(rowsOnly, "only parameter rows sit between the mode and media selectors (scene block above media block)");
			check(at("controls.brightness") == at(kMedia) + 1 && at("controls.fullscreen") == at("controls.brightness") + 1, "v6 bottom strip: BRIGHTNESS follows the media selector, then FULLSCREEN");
			for (const char* c : {"controls.fullscreen", "controls.menu"})
				check(at(c) < long(ring.size()), std::string("utility stop reachable: ") + c);
			check(at(kScene) == 0 && at("controls.menu") == at("controls.fullscreen") + 1 && at("controls.menu") == long(ring.size()) - 1,
				"blueprint 4 ring: starts on the scene selector, ends BRIGHTNESS, FULLSCREEN, MENU");
			for (const char* c : {"controls.scene_previous", "controls.scene_next", "controls.mode", "controls.media_previous", "controls.media_next"})
				check(at(c) == long(ring.size()), std::string("removed control is not a stop: ") + c);
			for (const char* c : {"orbit.a", "orbit.b"})
				check((at(c) < long(ring.size())) == hudpresent::kOrbitMetricSelectionEnabled, std::string("Orbit stop present only while selection is enabled: ") + c);
			check(scene() == before_.scene && mode() == before_.mode && media() == before_.media && rec().serial == before_.serial,
				"Down traversal changed no scene/mode/media and dispatched nothing");
			ring_ = ring;
		});
		focusOn(kMedia);
		key(OF_KEY_UP);
		act([this] {
			const auto it = std::find(ring_.begin(), ring_.end(), std::string(kMedia));
			check(it != ring_.begin() && it != ring_.end() && focused() == *(it - 1), "Up from media: the stop above it (" + focused() + ")");
		});
		focusOn(kMode);
		key(OF_KEY_UP);
		act([this] { check(focused() == kScene, "Up: mode -> scene"); });
		key(OF_KEY_UP);
		act([this] { check(focused() == "controls.menu", "Up: scene -> controls.menu"); });
		key(OF_KEY_DOWN);
		act([this] { check(focused() == kScene && rec().serial == before_.serial, "Down: controls.menu -> scene, still nothing dispatched"); });
	}

	void sceneSelector() {
		focusOn(kScene);
		settle();
		shot("focus-scene");
		mark();
		act([this] { keys_.push_back(OF_KEY_RIGHT); });
		step("", nullptr, [](double e) { return e >= 0.05; });
		act([this] {
			check(rec().serial == before_.serial + 1 && rec().command == "RuntimeCommand::NextScene" && rec().accepted, "scene Right: one NextScene, accepted");
			check(!idle(), "scene switch is asynchronous: transition running");
			check(scene() != frame().sceneManager.pendingSceneId.value_or("?"), "incoming scene not shown as selected before activation (active='" + scene() + "')");
			check(focused() == kScene && state(HudSelectorKind::Scene).next == HudChevron::Dim, "during transition: focus kept, chevrons dim");
			before_.serial = rec().serial;
			keys_.push_back(OF_KEY_RIGHT);
		});
		step("", nullptr, [](double e) { return e >= 0.05; });
		shot("transition-scene");
		act([this] { check(rec().serial == before_.serial + 1 && !rec().accepted, "scene Right during transition: rejected by SceneManager, not queued"); });
		settle();
		act([this] {
			check(scene() == "temporal-fields", "one accepted step = next registry scene (" + scene() + ")");
			check(focused() == kScene, "focus preserved across the scene change");
		});
		mark();
		key(OF_KEY_LEFT);
		settle();
		act([this] {
			check(rec().serial == before_.serial + 1 && rec().command == "RuntimeCommand::PreviousScene" && rec().accepted, "scene Left: one PreviousScene, accepted");
			check(scene() == "blob-region-prototype", "back to the previous scene (" + scene() + ")");
			check(focused() == kScene, "focus preserved");
		});
		key(OF_KEY_RETURN);
		wait(0.5);
		act([this] { check(rec().serial == before_.serial + 2 && rec().command == "HudCatalog::Open" && idle(), "Enter on a selector opens its catalog, selecting nothing"); });
		key(OF_KEY_ESC);
		wait(0.8);
		act([this] { check(!runtime_.catalogForTesting().isOpen() && focused() == kScene && idle(), "Escape closes it; focus kept"); });
	}

	void modeAndMedia() {
		focusOn(kMode);
		shot("focus-mode");
		mark();
		key(OF_KEY_RIGHT);
		wait(1.0);
		act([this] {
			check(rec().serial == before_.serial + 1 && rec().command == "SceneCommand::NextMode" && rec().accepted, "mode Right: one NextMode, accepted");
			check(mode() != before_.mode && scene() == before_.scene, "published mode changed: " + before_.mode + " -> " + mode());
		});
		// Some scenes refuse a step while their own transition is playing: let it finish first.
		wait(4.0);
		act([this] { modeA_ = before_.mode; });
		mark();
		key(OF_KEY_LEFT);
		wait(4.0);
		act([this] {
			check(rec().serial == before_.serial + 1 && rec().command == "SceneCommand::PreviousMode" && rec().accepted, "mode Left: one PreviousMode, accepted");
			check(state(HudSelectorKind::Mode).previous == HudChevron::Active, "mode left chevron active");
			check(mode() == modeA_ && scene() == before_.scene && focused() == kMode, "mode Left returns to the starting mode (" + mode() + ")");
			check(media() == before_.media, "mode steps leave media alone");
		});
		// Wrap: from any starting mode, one step back lands on the preceding index.
		mark();
		act([this] { indexBefore_ = frame().scene.mode ? frame().scene.mode->index : -1; });
		key(OF_KEY_LEFT);
		wait(4.0);
		act([this] {
			const auto& m = frame().scene.mode;
			check(m && indexBefore_ >= 0 && m->index == (indexBefore_ + m->count - 1) % m->count,
				"mode Left steps back one index with wrap (" + std::to_string(indexBefore_) + " -> " + std::to_string(m ? m->index : -1) + ")");
		});
		key(OF_KEY_RIGHT);
		wait(4.0);
		focusOn(kMedia);
		settle();
		shot("focus-media");
		mark();
		key(OF_KEY_RIGHT);
		settle();
		act([this] {
			check(rec().serial == before_.serial + 1 && rec().command == "SceneCommand::NextMedia" && rec().accepted, "media Right: one NextMedia, accepted");
			check(media() != before_.media && runtime_.videoForTesting().activationCount() == before_.activations + 1,
				"exactly one media activation; id changed " + before_.media + " -> " + media());
			check(media() == *runtime_.videoForTesting().status().mediaId, "HUD item equals Shared Video's own status");
			mediaA_ = before_.media;
		});
		mark();
		key(OF_KEY_LEFT);
		settle();
		act([this] {
			check(rec().command == "SceneCommand::PreviousMedia" && rec().accepted && media() == mediaA_, "media Left: back to the previous item");
			check(runtime_.videoForTesting().activationCount() == before_.activations + 1, "exactly one activation");
		});
	}

	void nonSelectors() {
		focusOn("controls.menu");
		mark();
		key(OF_KEY_RIGHT);
		act([this] { check(focused() == kScene && rec().serial == before_.serial, "non-selector keeps old behaviour: Right on controls.menu steps focus"); });
		focusOn("controls.menu");
		key(OF_KEY_LEFT);
		act([this] { check(focused() == "controls.fullscreen" && rec().serial == before_.serial && scene() == before_.scene, "Left on a control steps focus, no command"); });
		focusOn(kMedia);
		key('\t');
		act([this] { check(focused() != kMedia && rec().serial == before_.serial, "Tab still steps focus off a selector"); });
	}

	void settingsModal() {
		focusOn(kMode);
		mark();
		key(OF_KEY_F1);
		act([this] { check(runtime_.settingsOpenForTesting(), "Settings open"); });
		shot("settings-open");
		key(OF_KEY_RIGHT);
		key(OF_KEY_LEFT);
		key(OF_KEY_DOWN);
		wait(0.5);
		act([this] { check(rec().serial == before_.serial && mode() == before_.mode && scene() == before_.scene && media() == before_.media && focused() == kMode,
			"Settings consumes arrows: no selector command, focus unmoved"); });
		key(OF_KEY_ESC);
		wait(0.8);
		act([this] { check(!runtime_.settingsOpenForTesting() && focused() == kMode, "Settings closed: focus restored to mode selector"); });
		key(OF_KEY_RIGHT);
		act([this] { check(rec().serial == before_.serial + 1 && rec().command == "SceneCommand::NextMode", "selector live again after Settings"); });
		wait(0.8);
	}

	void orbitModal() {
		if (!hudpresent::kOrbitMetricSelectionEnabled) return; // all Orbit rows are fixed: no editor to exercise
		focusOn("orbit.a");
		wait(0.3);
		shot("focus-orbit");
		focusOn("controls.menu");
		shot("focus-button");
		focusOn("orbit.a");
		mark();
		key(OF_KEY_RETURN);
		act([this] { check(runtime_.hudForTesting().orbitEditorOpen(), "Orbit editor open"); });
		key(OF_KEY_RIGHT);
		key(OF_KEY_LEFT);
		key(OF_KEY_DOWN);
		act([this] { check(runtime_.hudForTesting().orbitEditorOpen() && rec().serial == before_.serial + 1 && focused() == "orbit.a" && scene() == before_.scene && media() == before_.media,
			"Orbit editor consumes arrows (only its own open was recorded)"); });
		key(OF_KEY_ESC);
		wait(0.8);
		act([this] { check(!runtime_.hudForTesting().orbitEditorOpen() && focused() == "orbit.a", "Orbit editor cancelled: focus restored"); });
		focusOn(kScene);
		act([this] { check(focused() == kScene, "selectors reachable after the editor"); });
	}

	void hiddenHud() {
		focusOn(kMedia);
		settle();
		key('h');
		wait(0.3);
		act([this] { check(focused() != kMedia, "HUD hidden: selector leaves focus traversal (fallback " + focused() + ")"); });
		key('h');
		wait(0.5);
		act([this] { check(focused() == kMedia, "HUD shown: intended selector focus restored"); });
		key('h');
		wait(0.3);
		mark();
		key(OF_KEY_RIGHT); // lands on whatever stands in for the selector; must never reach it
		wait(0.5);
		act([this] { check(media() == before_.media && mode() == before_.mode && scene() == before_.scene && rec().serial == before_.serial, "HUD hidden: Right changes no selection"); });
		key('h');
		wait(0.5);
	}

	// Walks the whole scene ring with the scene selector, exercising mode and media on each.
	void everyScene() {
		for (int i = 0; i < 14; ++i) {
			focusOn(kScene);
			mark();
			key(OF_KEY_RIGHT);
			settle();
			wait(1.0);
			act([this] {
				check(scene() != before_.scene && focused() == kScene, "ring -> " + scene() + ", focus kept");
				info("scene " + scene() + ": scene " + describe(HudSelectorKind::Scene) + " mode " + describe(HudSelectorKind::Mode)
					+ " '" + mode() + "' (" + ofToString(frame().scene.mode ? frame().scene.mode->count : 0) + ") media " + describe(HudSelectorKind::Media));
			});
			act([this] {
				if (!state(HudSelectorKind::Mode).present) return;
				focusSteps_ = 0;
			});
			step("mode on this scene", nullptr, [this](double) {
				if (!state(HudSelectorKind::Mode).present || focused() == kMode) return true;
				keys_.push_back(OF_KEY_DOWN);
				return ++focusSteps_ > 30;
			}, 10.0);
			act([this] { before_ = snap(); if (focused() == kMode) keys_.push_back(OF_KEY_RIGHT); });
			wait(2.0);
			act([this] {
				if (rec().serial == before_.serial) { info("  mode: no stop on this scene"); return; }
				const bool changed = mode() != before_.mode;
				info("  mode Right: command='" + rec().command + "' accepted=" + ofToString(rec().accepted) + " " + before_.mode + " -> " + mode());
				if (rec().accepted && !changed) info("  NOTE: accepted but not yet published after 2 s (deferred by the scene)");
				else check(rec().accepted == changed, scene() + ": displayed mode follows the accepted result");
				modeA_ = before_.mode; // the mode before the Right step
			});
			wait(3.0); // let a scene's own mode transition finish
			act([this] { before_ = snap(); if (focused() == kMode) keys_.push_back(OF_KEY_LEFT); });
			wait(3.0);
			act([this] {
				if (rec().serial == before_.serial) return; // no mode stop on this scene
				info("  mode Left: command='" + rec().command + "' accepted=" + ofToString(rec().accepted) + " " + before_.mode + " -> " + mode());
				check(rec().serial == before_.serial + 1 && rec().command == "SceneCommand::PreviousMode" && rec().accepted
					&& mode() == modeA_ && state(HudSelectorKind::Mode).previous == HudChevron::Active,
					scene() + ": mode Left accepted and returns to " + modeA_);
				indexBefore_ = frame().scene.mode ? frame().scene.mode->index : -1;
				before_ = snap();
				keys_.push_back(OF_KEY_LEFT);
			});
			wait(3.0);
			act([this] {
				if (rec().serial == before_.serial) return;
				const auto& m = frame().scene.mode;
				check(m && indexBefore_ >= 0 && rec().accepted && m->index == (indexBefore_ + m->count - 1) % m->count,
					scene() + ": mode Left steps back one with wrap (" + std::to_string(indexBefore_) + " -> " + std::to_string(m ? m->index : -1) + ")");
				check(media() == before_.media, scene() + ": mode steps leave media alone");
			});
			act([this] { if (state(HudSelectorKind::Mode).present && focused() == kMode) shot_ = "mode-" + scene(); });
			focusOn(kMedia);
			settle();
			mark();
			key(OF_KEY_RIGHT);
			settle();
			act([this] {
				info("  media Right: accepted=" + ofToString(rec().accepted) + " " + before_.media + " -> " + media());
				check(rec().command == "SceneCommand::NextMedia" && rec().accepted == (media() != before_.media), scene() + ": displayed media follows Shared Video");
				check(rec().serial == before_.serial + 1 && runtime_.videoForTesting().activationCount() <= before_.activations + 1, scene() + ": one command, at most one activation");
				mediaA_ = before_.media;
				before_ = snap();
				keys_.push_back(OF_KEY_LEFT);
			});
			settle();
			act([this] {
				check(rec().command == "SceneCommand::PreviousMedia" && rec().accepted && media() == mediaA_ && rec().serial == before_.serial + 1,
					scene() + ": media Left returns to the previous item");
			});
			shot("ring-" + ofToString(i, 2, '0'));
		}
		act([this] { check(scene() == "blob-region-prototype", "14 steps close the ring (" + scene() + ")"); });
	}

	// Raw Video has no mode model: the mode stop hides, then returns with a scene that has one.
	void noModeScene() {
		focusOn(kScene);
		key(OF_KEY_LEFT); // blob -> raw-video (last in the ring)
		settle();
		act([this] { check(scene() == "raw-video", "raw-video (" + scene() + ")"); });
		act([this] { check(!state(HudSelectorKind::Mode).present, "raw-video: mode selector unsupported -> hidden"); });
		focusOn(kMedia);
		key(OF_KEY_UP);
		act([this] { check(focused().rfind("interactive.region", 0) == 0, "raw-video: Up from media reaches its last parameter row (" + focused() + ")"); });
		shot("raw-video-no-mode");
		// Focus on mode, then change scene underneath it with the keyboard shortcut.
		key(']');
		settle();
		focusOn(kMode);
		key('[');
		settle();
		act([this] {
			check(scene() == "raw-video" && focused() == kMedia && runtime_.hudForTesting().focus().restorationPending(),
				"mode focus falls back to the next stop on a scene without modes (" + focused() + ")");
		});
		key(']');
		settle();
		act([this] { check(focused() == kMode, "mode focus restored on the next scene with modes"); });
		mark();
		key('n');
		settle();
		act([this] { check(media() != before_.media && rec().serial == before_.serial, "'n' shortcut unchanged"); });
	}

	// Every scheduled skin ('v'), each focus look on the selectors, a control and an observation.
	// The scene's published option values (row text and position), keyed by metric id.
	std::string optionValues() const {
		std::string out;
		if (!frame().scene.semantic) return out;
		for (const auto& m : frame().scene.semantic->metrics) {
			const std::string& id = m.metricId;
			const bool option = id.find("_pos") != std::string::npos || id.find("_value") != std::string::npos
				|| id == "scene.crt.metric.structure" || id == "scene.crt.metric.palette";
			if (option) out += id + "=" + m.valueId.value_or("") + ";";
		}
		return out;
	}

	// Every parameter row of every scene that has them: focus by Up/Down, step with Left/Right, no Enter.
	void parameterRows() {
		for (const char* sceneId : {"crt-phosphor", "shared-effects-gallery", "phosphor-contours", "raw-video",
				"shred-reconstruction", "mosaic-assembly", "optical-lens", "temporal-seismograph"}) {
			const std::string id = sceneId;
			act([this, id] { if (scene() != id) runtime_.sceneManagerForTesting().requestSceneById(id); });
			step("scene " + id, nullptr, [this, id](double e) { return e > 1.2 && scene() == id && idle() && videoReady(); }, 40.0);
			for (int region = 1; region >= 0; --region) {
				for (int row = 0; row < hudpresent::kParameterRows; ++row) parameterRow(id, hudpresent::parameterRowFocusId(region, row));
			}
		}
	}

	void parameterRow(const std::string& sceneId, const std::string& rowId) {
		// Walk the ring once; a row the scene does not render is simply never reached.
		auto n = std::make_shared<int>(0);
		auto found = std::make_shared<bool>(false);
		step("find " + rowId, nullptr, [this, rowId, n, found](double) {
			if (focused() == rowId) { *found = true; return true; }
			if (++*n > 30) return true;
			keys_.push_back(OF_KEY_DOWN);
			return false;
		}, 10.0);
		wait(0.3);
		auto before = std::make_shared<std::string>();
		auto key = std::make_shared<int>(OF_KEY_RIGHT);
		act([this, before, found, key] {
			if (!*found) return;
			*before = optionValues();
			before_ = snap();
			keys_.push_back(*key);
		});
		wait(0.4);
		act([this, before, found, key] {
			if (!*found || rec().accepted) return;
			*key = OF_KEY_LEFT; // a clamped value at its upper bound: step the other way
			before_ = snap();
			keys_.push_back(*key);
		});
		wait(0.4);
		act([this, sceneId, rowId, before, found, key] {
			if (!*found) return;
			check(rec().command == "HudInteractive::Step" && rec().region == rowId && rec().accepted,
				sceneId + " " + rowId + ": arrow steps the focused row without Enter");
			check(optionValues() != *before, sceneId + " " + rowId + ": the published value changed");
			check(focused() == rowId && scene() == before_.scene && media() == before_.media, sceneId + " " + rowId + ": focus, scene and media unchanged");
			shot_ = "row-" + sceneId + "-" + ofToString(rowId.back()) + (rowId.find(".2#") != std::string::npos ? "-upper" : "");
			keys_.push_back(*key == OF_KEY_RIGHT ? OF_KEY_LEFT : OF_KEY_RIGHT);
		});
		wait(0.4);
		auto serial = std::make_shared<uint64_t>(0);
		act([this, found, serial] {
			if (!*found) return;
			*serial = rec().serial;
			before_ = snap();
			keys_.push_back(OF_KEY_RETURN);
		});
		wait(0.8);
		act([this, sceneId, rowId, found, serial] {
			if (!*found) return;
			check(rec().serial == *serial && focused() == rowId && !runtime_.catalogForTesting().isOpen(),
				sceneId + " " + rowId + ": Enter does nothing");
		});
	}

	void skins() {
		for (int i = 0; i < 3; ++i) {
			key('v');
			wait(1.0);
			const std::string tag = "skin-" + ofToString(i);
			focusOn(kScene); settle(); shot(tag + "-scene");
			focusOn(kMode); shot(tag + "-mode");
			focusOn(kMedia); shot(tag + "-media");
			if (hudpresent::kOrbitMetricSelectionEnabled) {
				focusOn("orbit.a"); shot(tag + "-orbit-a");
				focusOn("orbit.b"); shot(tag + "-orbit-b");
			}
			focusOn("controls.menu"); shot(tag + "-button");
		}
	}

	void runSteps() {
		const double now = ofGetElapsedTimef();
		if (steps_.empty()) { finish(); return; }
		Step& s = steps_.front();
		if (!entered_) {
			entered_ = true;
			stepStart_ = now;
			if (!s.name.empty()) info("-- " + s.name);
			if (s.enter) s.enter();
			return;
		}
		const double elapsed = now - stepStart_;
		const bool done = s.done(elapsed);
		if (!done && elapsed < s.timeout) return;
		if (!done) check(false, "step timed out: '" + s.name + "' scene=" + scene() + " focus=" + focused());
		steps_.pop_front();
		entered_ = false;
	}

	void finish() {
		finished_ = true;
		std::cout << "[harness] RESULT " << (g_total - g_failures) << "/" << g_total << " checks passed" << std::endl;
		ofExit(g_failures ? 1 : 0);
	}

	ExperienceRuntime runtime_;
	std::string out_, shot_, mediaA_, modeA_;
	int indexBefore_ = -1;
	std::deque<Step> steps_;
	std::deque<int> keys_;
	std::vector<std::string> ring_;
	Snap before_;
	bool entered_ = false, finished_ = false;
	double stepStart_ = 0;
	int focusSteps_ = 0;
};

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) { std::cerr << "usage: harness <output dir>\n"; return 2; }
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1]));
	return ofRunMainLoop();
}
