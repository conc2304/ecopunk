// DESKTOP HARNESS for the HUD-007 catalog (Stage 2) and thumbnail capture (Stage 3). Not part of the
// application (it lives outside src/). Drives the real ExperienceRuntime, production roster, Shared
// Video and GL; keys are injected through ExperienceRuntime::keyPressed (NOT the OS keyboard path).
//
//   verify     catalog interaction and direct selection across every scene; screenshots
//   skinless   catalog screenshots without a skin
//   themes     catalog screenshots on each skin
//   inventory  writes inventory.json: the scenes, modes and media the runtime owners list
//   capture    writes <out>/captures/<thumbnail key>.png (SceneFBO only, no HUD) for the keys listed
//              in <out>/wanted.txt
//
// Build and run: test/hud_catalog_desktop/run.sh <output dir> <mode>

#include "ExperienceRuntime.h"
#include "HudCatalogModel.h"

#include "ofJson.h"
#include "ofMain.h"

#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

using hudpresent::HudSelectorKind;

int g_total = 0, g_failures = 0;
void check(bool ok, const std::string& what) {
	g_total++;
	if (!ok) g_failures++;
	(ok ? std::cout : std::cerr) << "[harness] " << (ok ? "ok   " : "FAIL ") << what << std::endl;
}
void info(const std::string& s) { std::cout << "[harness] " << s << std::endl; }

constexpr int kThumbW = 320, kThumbH = 180;
constexpr double kCaptureSettleSeconds = 6.0;

const char* selectorRegion(HudSelectorKind k) {
	return k == HudSelectorKind::Scene ? hudpresent::kSceneSelectorRegionId
		: k == HudSelectorKind::Mode ? hudpresent::kModeSelectorRegionId : hudpresent::kMediaSelectorRegionId;
}
const char* kindName(HudSelectorKind k) {
	return k == HudSelectorKind::Scene ? "scene" : k == HudSelectorKind::Mode ? "mode" : "media";
}

struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double elapsed)> done;
	double timeout = 30.0;
};

class HarnessApp : public ofBaseApp {
public:
	HarnessApp(std::string outDir, std::string mode) : out_(std::move(outDir)), mode_(std::move(mode)) {}

	void setup() override {
		runtime_.installBlobProductionScene(ExperienceRuntime::ProductionRoster::Production);
		runtime_.setInstallationSettingsPath(out_ + "/settings.json");
		runtime_.setSkinScheduleEnabled(mode_ != "skinless");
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
		if (observe_) observed_.insert(observe_());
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
	std::string selected(HudSelectorKind k) const {
		return k == HudSelectorKind::Scene ? scene() : k == HudSelectorKind::Mode ? mode() : media();
	}
	const hudpresent::HudCatalogModel& catalog() const { return runtime_.catalogForTesting(); }
	uint64_t activations() const { return runtime_.videoForTesting().activationCount(); }
	std::string triple() const { return scene() + " | " + mode() + " | " + media(); }

	// -- script helpers -----------------------------------------------------------------------
	// Steps may be appended while one runs: they execute right after it, in order.
	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		Step s{std::move(name), std::move(enter), std::move(done), timeout};
		if (inserting_) steps_.insert(steps_.begin() + insertAt_++, std::move(s));
		else steps_.push_back(std::move(s));
	}
	void act(std::function<void()> f) { step("", std::move(f), [](double) { return true; }); }
	// Builds further steps from current runtime state.
	void then(std::function<void()> builder) {
		act([this, builder] {
			inserting_ = true;
			insertAt_ = 1;
			builder();
			inserting_ = false;
		});
	}
	void wait(double s) { step("", nullptr, [s](double e) { return e >= s; }, s + 30.0); }
	void key(int k) { act([this, k] { keys_.push_back(k); }); wait(0.12); }
	void settle() {
		step("settle", nullptr, [this](double e) { return e > 1.0 && idle() && !scene().empty() && videoReady(); }, 60.0);
	}
	void shot(const std::string& name) { act([this, name] { shot_ = name; }); wait(0.15); }
	void focusOn(HudSelectorKind kind) {
		auto n = std::make_shared<int>(0);
		const std::string target = selectorRegion(kind);
		step("focus " + target, nullptr, [this, target, n](double) {
			if (focused() == target) return true;
			if (++*n > 60) return false;
			keys_.push_back(OF_KEY_DOWN);
			return false;
		}, 20.0);
		wait(0.1);
	}
	void openCatalog(HudSelectorKind kind) {
		wait(0.7); // past the guard that stops the closing Enter re-opening
		focusOn(kind);
		key(OF_KEY_RETURN);
		wait(0.5);
		act([this, kind] { check(catalog().isOpen() && catalog().kind() == kind, std::string(kindName(kind)) + " catalog opens with Enter"); });
	}
	void navigateTo(const std::string& id) {
		step("navigate " + id, nullptr, [this, id](double) {
			if (!catalog().isOpen()) return false;
			const int target = catalog().indexOf(id);
			if (target < 0) return false;
			const int at = catalog().highlight(), cols = catalog().columns();
			if (at == target) return true;
			if (target / cols != at / cols) keys_.push_back(target / cols > at / cols ? OF_KEY_DOWN : OF_KEY_UP);
			else keys_.push_back(target > at ? OF_KEY_RIGHT : OF_KEY_LEFT);
			return false;
		}, 15.0);
	}

	// Selects `id` in the open-by-this-call catalog and verifies: confirmed by the owner, and no other
	// item was ever published on the way.
	void selectViaCatalog(HudSelectorKind kind, const std::string& id) {
		openCatalog(kind);
		navigateTo(id);
		auto before = std::make_shared<std::string>();
		auto count = std::make_shared<uint64_t>(0);
		auto attempts = std::make_shared<int>(0);
		auto last = std::make_shared<double>(-10.0);
		act([this, kind, before, count] {
			*before = selected(kind);
			*count = activations();
			observed_.clear();
			observe_ = [this, kind] { return selected(kind); };
		});
		step("select " + id, nullptr, [this, id, attempts, last](double e) {
			if (!catalog().isOpen()) return true;
			// A scene may refuse while its own transition plays: press Enter again, as a person would.
			if (!catalog().pending() && e - *last > 1.5) {
				*last = e;
				++*attempts;
				keys_.push_back(OF_KEY_RETURN);
			}
			return false;
		}, 45.0);
		settle();
		act([this, kind, id, before, count, attempts] {
			observe_ = nullptr;
			const std::string label = std::string(kindName(kind)) + " " + *before + " -> " + id;
			check(selected(kind) == id, label + ": owner reports it selected (attempts " + std::to_string(*attempts) + ")");
			std::set<std::string> extra = observed_;
			extra.erase(*before);
			extra.erase(id);
			extra.erase(std::string()); // transition frames publish no identity
			std::string seen;
			for (const auto& s : extra) seen += s + " ";
			check(extra.empty(), label + ": no intermediate selection" + (extra.empty() ? "" : " (saw " + seen + ")"));
			if (kind == HudSelectorKind::Media) check(activations() == *count + 1, label + ": exactly one media activation");
			check(focused() == selectorRegion(kind) || scene() == "raw-video", label + ": focus back on its selector");
		});
	}

	void build() {
		settle();
		wait(1.0);
		if (mode_ == "inventory" || mode_ == "capture") { buildCapture(); return; }
		if (mode_ == "skinless") { screenshots("skinless"); return; }
		if (mode_ == "themes") { // screenshots on each scheduled skin
			for (int i = 0; i < 3; ++i) { key('v'); wait(1.0); screenshots("skin-" + std::to_string(i)); }
			return;
		}
		browsing();
		modals();
		screenshots("skin-0");
		everyScene();
		for (int i = 1; i < 3; ++i) { key('v'); wait(1.0); screenshots("skin-" + std::to_string(i)); }
		cacheObservations();
	}

	void browsing() {
		for (HudSelectorKind kind : {HudSelectorKind::Scene, HudSelectorKind::Mode, HudSelectorKind::Media}) {
			auto before = std::make_shared<std::string>();
			auto count = std::make_shared<uint64_t>(0);
			act([this, before, count] { *before = triple(); *count = activations(); });
			openCatalog(kind);
			act([this, kind] {
				size_t expected = 0;
				if (kind == HudSelectorKind::Scene) expected = runtime_.sceneManagerForTesting().sceneCatalog().size();
				else if (kind == HudSelectorKind::Mode) expected = runtime_.sceneManagerForTesting().activeModeCatalog().size();
				else expected = runtime_.mediaCatalogForTesting().size();
				check(catalog().items().size() == expected && expected > 0, std::string(kindName(kind)) + ": lists the owner's items (" + std::to_string(expected) + ")");
				check(catalog().highlightedId() == selected(kind), std::string(kindName(kind)) + ": highlight starts on the current item");
				std::set<std::string> ids;
				for (const auto& i : catalog().items()) ids.insert(i.id);
				check(ids.size() == catalog().items().size(), std::string(kindName(kind)) + ": item ids are unique");
			});
			for (int k : {OF_KEY_RIGHT, OF_KEY_RIGHT, OF_KEY_DOWN, OF_KEY_LEFT, OF_KEY_UP, OF_KEY_RIGHT}) key(k);
			for (int k : {int('n'), int('p'), int('m'), int(']'), int('['), int('i'), int('v')}) key(k);
			wait(0.5);
			act([this, kind, before, count] {
				check(catalog().isOpen() && triple() == *before && activations() == *count,
					std::string(kindName(kind)) + ": arrows and shortcuts changed nothing");
			});
			key(OF_KEY_ESC);
			act([this, kind, before] {
				check(!catalog().isOpen() && focused() == selectorRegion(kind) && triple() == *before,
					std::string(kindName(kind)) + ": Escape closes, focus restored, nothing selected");
			});
			openCatalog(kind);
			auto serial = std::make_shared<uint64_t>(0);
			act([this, serial] { *serial = runtime_.lastFocusActivationForTesting().serial; });
			key(OF_KEY_RETURN);
			act([this, kind, serial, before] {
				check(!catalog().isOpen() && runtime_.lastFocusActivationForTesting().serial == *serial && triple() == *before,
					std::string(kindName(kind)) + ": Enter on the current item closes with no command");
			});
		}
	}

	void modals() {
		openCatalog(HudSelectorKind::Media);
		key(OF_KEY_F1);
		act([this] { check(runtime_.settingsOpenForTesting() && !catalog().isOpen(), "Settings takes precedence and closes the catalog"); });
		key(OF_KEY_ESC);
		wait(1.0);
		// A scene change underneath an open mode catalog (not reachable by keys) closes it.
		openCatalog(HudSelectorKind::Mode);
		act([this] {
			check(runtime_.sceneManagerForTesting().requestSceneById("mosaic-assembly") == sceneswitch::RequestResult::Accepted, "direct request accepted");
			check(runtime_.sceneManagerForTesting().requestSceneById("raw-video") == sceneswitch::RequestResult::RejectedTransitionActive,
				"a second request during the transition is rejected, not queued");
			check(!runtime_.sceneManagerForTesting().dispatchSceneMode("anything"), "mode selection rejected during the transition");
		});
		wait(0.8);
		act([this] { check(!catalog().isOpen(), "mode catalog closed when its scene went away"); });
		settle();
		act([this] {
			check(scene() == "mosaic-assembly", "arrived at exactly the requested scene (" + scene() + ")");
			check(!runtime_.sceneManagerForTesting().dispatchSceneMode("no.such.mode") && !runtime_.selectMediaForTesting("no.such.media"),
				"unknown mode and media ids are rejected");
			check(runtime_.sceneManagerForTesting().requestSceneById("no-such-scene") == sceneswitch::RequestResult::RejectedUnknownScene,
				"unknown scene id is rejected");
		});
		// A scene without modes: no mode stop, so no mode catalog.
		selectViaCatalog(HudSelectorKind::Scene, "raw-video");
		act([this] {
			check(runtime_.sceneManagerForTesting().activeModeCatalog().empty()
				&& !runtime_.hudForTesting().selectorState(HudSelectorKind::Mode).present, "raw-video: empty mode catalog, no mode stop");
		});
		selectViaCatalog(HudSelectorKind::Scene, "blob-region-prototype");
	}

	// Every scene by direct selection (a stride of 3 visits all 14), every one of its modes, one media.
	void everyScene() {
		then([this] {
			const auto scenes = runtime_.sceneManagerForTesting().sceneCatalog();
			const int n = static_cast<int>(scenes.size());
			int at = 0;
			for (const auto& s : scenes) if (s.active) at = s.index;
			for (int i = 1; i <= n; ++i) {
				const std::string id = scenes[static_cast<size_t>((at + 3 * i) % n)].sceneId;
				selectViaCatalog(HudSelectorKind::Scene, id);
				allModes(id);
				then([this] {
					const auto items = runtime_.mediaCatalogForTesting();
					int active = 0;
					for (size_t k = 0; k < items.size(); ++k) if (items[k].active) active = static_cast<int>(k);
					selectViaCatalog(HudSelectorKind::Media, items[(active + 5) % items.size()].mediaId);
				});
			}
		});
	}

	void allModes(const std::string& sceneId) {
		then([this, sceneId] {
			const auto modes = runtime_.sceneManagerForTesting().activeModeCatalog();
			info("scene " + sceneId + ": " + std::to_string(modes.size()) + " modes");
			if (modes.empty()) { check(sceneId == "raw-video", sceneId + ": only raw-video has no modes"); return; }
			const auto& status = frame().scene.mode;
			check(status && status->count == static_cast<int>(modes.size())
				&& status->index >= 0 && modes[static_cast<size_t>(status->index)].modeId == status->modeId,
				sceneId + ": catalog order and ids match the published mode status");
			openCatalog(HudSelectorKind::Mode);
			shot("mode-catalog-" + sceneId);
			key(OF_KEY_ESC);
			// Farthest first, then every other mode.
			const int n = static_cast<int>(modes.size()), start = status ? status->index : 0;
			std::vector<int> order{(start + n / 2) % n};
			for (int i = 0; i < n; ++i) if (i != order[0]) order.push_back((start + i) % n);
			std::string previous = mode();
			for (int i : order) {
				const auto& m = modes[static_cast<size_t>(i)];
				if (m.modeId == previous || !m.available) continue;
				selectViaCatalog(HudSelectorKind::Mode, m.modeId);
				previous = m.modeId;
			}
		});
	}

	void screenshots(const std::string& tag) {
		for (HudSelectorKind kind : {HudSelectorKind::Scene, HudSelectorKind::Mode, HudSelectorKind::Media}) {
			openCatalog(kind);
			wait(1.5); // thumbnails load a few per frame
			key(OF_KEY_RIGHT);
			shot(tag + "-" + kindName(kind));
			key(OF_KEY_ESC);
		}
	}

	void cacheObservations() {
		openCatalog(HudSelectorKind::Media);
		wait(1.0);
		auto loads = std::make_shared<uint64_t>(0);
		act([this, loads] { *loads = runtime_.thumbnailsForTesting().loadCount(); });
		key(OF_KEY_ESC);
		openCatalog(HudSelectorKind::Media);
		wait(1.0);
		act([this, loads] {
			const auto& t = runtime_.thumbnailsForTesting();
			check(t.loadCount() == *loads, "reopening reuses cached textures (no new loads)");
			check(t.textureCount() <= hudpresent::HudThumbnailCache::kCapacity, "texture cache is bounded");
			info("thumbnail cache: " + std::to_string(t.textureCount()) + " textures, " + std::to_string(t.textureBytes()) + " bytes (RGBA estimate), "
				+ std::to_string(t.loadCount()) + " loads in total");
		});
		key(OF_KEY_ESC);
		// Frame time with the catalog closed and open.
		for (bool open : {false, true}) {
			if (open) openCatalog(HudSelectorKind::Scene);
			wait(1.0);
			auto sum = std::make_shared<std::pair<double, int>>(0.0, 0);
			step("frame time", nullptr, [sum](double e) { sum->first += ofGetLastFrameTime(); sum->second++; return e > 3.0; }, 10.0);
			act([sum, open] { info(std::string("mean frame time, catalog ") + (open ? "open: " : "closed: ") + ofToString(1000.0 * sum->first / sum->second, 2) + " ms"); });
		}
		key(OF_KEY_ESC);
	}

	// -- inventory / capture -------------------------------------------------------------------
	void buildCapture() {
		if (mode_ == "capture") {
			std::ifstream in(out_ + "/wanted.txt");
			for (std::string line; std::getline(in, line);) if (!line.empty()) wanted_.insert(line);
			info(std::to_string(wanted_.size()) + " thumbnails wanted");
			std::ifstream clip(out_ + "/capture-media.txt");
			std::string file;
			std::getline(clip, file);
			for (const auto& m : runtime_.mediaCatalogForTesting()) if (m.relativePath == file) captureMediaId_ = m.mediaId;
			check(!captureMediaId_.empty(), "capture clip is in the catalog: " + file);
			if (captureMediaId_.empty()) return;
		}
		then([this] {
			for (const auto& s : runtime_.sceneManagerForTesting().sceneCatalog()) captureScene(s.sceneId, s.displayName);
		});
		act([this] { writeInventory(); });
	}

	void captureScene(const std::string& id, const std::string& title) {
		const bool sceneWanted = wanted_.count(hudpresent::sceneThumbnailKey(id)) > 0;
		const std::string modePrefix = "modes/" + hudpresent::thumbnailSafeId(id) + "/";
		const auto firstMode = wanted_.lower_bound(modePrefix);
		const bool modesWanted = firstMode != wanted_.end() && firstMode->compare(0, modePrefix.size(), modePrefix) == 0;
		if (mode_ == "capture" && !sceneWanted && !modesWanted) return;
		act([this, id] {
			if (scene() != id) runtime_.sceneManagerForTesting().requestSceneById(id);
		});
		step("scene " + id, nullptr, [this, id](double e) { return e > 0.5 && scene() == id && idle() && videoReady(); }, 60.0);
		settle();
		useCaptureClip();
		then([this, id, title, sceneWanted] {
			ofJson entry = {{"sceneId", id}, {"title", title}, {"modes", ofJson::array()}};
			for (const auto& m : runtime_.sceneManagerForTesting().activeModeCatalog()) {
				entry["modes"].push_back({{"modeId", m.modeId}, {"title", m.displayName}, {"available", m.available}});
			}
			inventory_["scenes"].push_back(entry);
			if (mode_ != "capture") return;
			if (sceneWanted) { wait(kCaptureSettleSeconds); capture(hudpresent::sceneThumbnailKey(id)); }
			for (const auto& m : runtime_.sceneManagerForTesting().activeModeCatalog()) {
				const std::string key = hudpresent::modeThumbnailKey(id, m.modeId);
				if (!wanted_.count(key)) continue;
				if (!m.available) { info("UNSUPPORTED " + key + " (mode unavailable)"); continue; }
				auto selected = std::make_shared<bool>(false);
				const std::string modeId = m.modeId;
				step("mode " + modeId, nullptr, [this, modeId, selected](double e) {
					if (!*selected) *selected = runtime_.sceneManagerForTesting().dispatchSceneMode(modeId);
					return (*selected && mode() == modeId) || e > 20.0;
				}, 30.0);
				useCaptureClip(); // a scene may advance media on its own mode change
				wait(kCaptureSettleSeconds);
				then([this, modeId, key] {
					if (mode() == modeId) capture(key);
					else check(false, "capture " + key + ": mode never became current");
				});
			}
		});
	}

	// Capture runs only: the same clip for every scene and mode.
	void useCaptureClip() {
		if (mode_ != "capture") return;
		act([this] { ofSetRandomSeed(1234); runtime_.selectMediaForTesting(captureMediaId_); });
		step("capture clip", nullptr, [this](double e) { return e > 0.3 && media() == captureMediaId_ && videoReady(); }, 30.0);
	}

	void capture(const std::string& key) {
		act([this, key] {
			check(media() == captureMediaId_, "capture " + key + ": the capture clip is playing");
			ofPixels source;
			runtime_.sceneTextureForTesting().readToPixels(source);
			if (!source.isAllocated() || source.getNumChannels() < 3) { check(false, "capture " + key + ": no scene pixels"); return; }
			// Composite over the viewport backing, as the HUD presents the scene.
			ofPixels rgb;
			rgb.allocate(source.getWidth(), source.getHeight(), OF_PIXELS_RGB);
			const int channels = source.getNumChannels();
			const unsigned char backing[3] = {20, 26, 24};
			const unsigned char* in = source.getData();
			unsigned char* out = rgb.getData();
			for (size_t i = 0; i < source.getWidth() * source.getHeight(); ++i) {
				const int a = channels == 4 ? in[i * channels + 3] : 255;
				for (int c = 0; c < 3; ++c) out[i * 3 + c] = static_cast<unsigned char>((in[i * channels + c] * a + backing[c] * (255 - a)) / 255);
			}
			// Centre crop to 16:9, then scale.
			int w = rgb.getWidth(), h = rgb.getHeight();
			const int cw = std::min(w, h * 16 / 9), ch = std::min(h, w * 9 / 16);
			rgb.crop((w - cw) / 2, (h - ch) / 2, cw, ch);
			ofImage image;
			image.setUseTexture(false);
			image.setFromPixels(rgb);
			image.resize(kThumbW, kThumbH);
			const std::string path = out_ + "/captures/" + key + ".png";
			ofDirectory::createDirectory(ofFilePath::getEnclosingDirectory(path, false), false, true);
			check(image.save(path), "captured " + key);
		});
	}

	void writeInventory() {
		inventory_["media"] = ofJson::array();
		for (const auto& m : runtime_.mediaCatalogForTesting()) {
			inventory_["media"].push_back({{"mediaId", m.mediaId}, {"title", m.title}, {"relativePath", m.relativePath}});
		}
		std::ofstream(out_ + "/inventory.json") << inventory_.dump(2) << "\n";
		info("inventory.json written");
	}

	void runSteps() {
		const double now = ofGetElapsedTimef();
		if (steps_.empty()) { finish(); return; }
		if (!entered_) {
			entered_ = true;
			stepStart_ = now;
			// Copies: enter() may insert steps, which moves the queue.
			const auto enter = steps_.front().enter;
			if (enter) enter();
			return;
		}
		const double elapsed = now - stepStart_;
		const bool done = steps_.front().done(elapsed);
		if (!done && elapsed < steps_.front().timeout) return;
		if (!done) check(false, "step timed out: '" + steps_.front().name + "' scene=" + scene() + " focus=" + focused()
			+ " catalog=" + (catalog().isOpen() ? catalog().highlightedId() + " " + catalog().message() : std::string("closed")));
		steps_.pop_front();
		entered_ = false;
	}

	void finish() {
		finished_ = true;
		std::cout << "[harness] RESULT " << (g_total - g_failures) << "/" << g_total << " checks passed" << std::endl;
		ofExit(g_failures ? 1 : 0);
	}

	ExperienceRuntime runtime_;
	std::string out_, mode_, shot_, captureMediaId_;
	std::deque<Step> steps_;
	std::deque<int> keys_;
	std::function<std::string()> observe_;
	std::set<std::string> observed_, wanted_;
	ofJson inventory_ = {{"scenes", ofJson::array()}};
	bool entered_ = false, finished_ = false, inserting_ = false;
	size_t insertAt_ = 0;
	double stepStart_ = 0;
};

} // namespace

int main(int argc, char** argv) {
	if (argc < 3) { std::cerr << "usage: harness <output dir> verify|skinless|inventory|capture\n"; return 2; }
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1], argv[2]));
	return ofRunMainLoop();
}
