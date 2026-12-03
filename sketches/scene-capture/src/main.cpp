// scene-capture: runs the production scenes WITHOUT ExperienceRuntime (no HUD, SceneManager, settings pages or media
// portal) to read the scene/mode list and to capture catalog thumbnails. Driven by tools/thumbnails/thumbnails.py.
//
//   scene-capture inventory <out dir>
//       writes <out>/inventory.json: every scene, its modes, and the media catalog
//   scene-capture capture <out dir> <clip file under assets/shared/media>
//       reads <out>/wanted.txt (thumbnail keys, one per line) and writes <out>/captures/<key>.png
//
// Each scene runs as the runtime runs it: setup(), activate(), update(dt), then drawToCurrentTarget() into an FBO of its
// native size, with the same GL baseline guard. The capture recipe (same clip, 6 s settle, ofRandom seed 1234, scene
// output only, centre-cropped to 16:9, 320x180) is the one thumbnails.py records as CAPTURE_RECIPE.

#include "SceneRoster.h"
#include "SceneRenderGuard.h"
#include "VideoPlaybackService.h"

#include "ofJson.h"
#include "ofMain.h"

#include <cctype>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <string>

namespace {

constexpr int kThumbW = 320, kThumbH = 180;
constexpr double kSettleSeconds = 6.0;
constexpr int kExitFailure = 1;

int g_failures = 0;
void info(const std::string& s) { std::cout << "[capture] " << s << std::endl; }
void fail(const std::string& s) { g_failures++; std::cerr << "[capture] FAIL " << s << std::endl; }

// Mirrors hudpresent::thumbnailSafeId and tools/thumbnails/thumbnails.py safe_id().
std::string safeId(std::string s) {
	for (char& c : s) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) c = '_';
	if (!s.empty() && s[0] == '.') s[0] = '_';
	return s;
}
std::string sceneKey(const std::string& id) { return "scenes/" + safeId(id); }
std::string modeKey(const std::string& scene, const std::string& mode) { return "modes/" + safeId(scene) + "/" + safeId(mode); }

struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double)> done;
	double timeout = 30.0;
};

class CaptureApp : public ofBaseApp {
public:
	CaptureApp(std::string out, std::string mode, std::string clip)
		: out_(std::move(out)), mode_(std::move(mode)), clip_(std::move(clip)), roster_(video_) {}

	void setup() override {
		ofSetVerticalSync(true);
		ofSetFrameRate(60);
		ofDisableArbTex(); // the shared shaders assume normalized [0,1] sampler2D coordinates (ExperienceRuntime baseline)

		VideoPlaybackService::Config config;
		config.mediaRoot = ofToDataPath("../../../../assets/shared/media", true);
		config.holdDurationSeconds = 30.0f;
		config.maxDwellSeconds = 120.0f;
		config.automaticAdvance = false; // the capture clip stays put
		video_.setup(config);
		video_.setAutomaticAdvanceEnabled(false);

		if (mode_ == "capture") {
			std::ifstream in(out_ + "/wanted.txt");
			for (std::string line; std::getline(in, line);) if (!line.empty()) wanted_.insert(line);
			info(std::to_string(wanted_.size()) + " thumbnails wanted");
			for (const auto& m : video_.catalogItems()) if (m.relativePath == clip_) captureMediaId_ = m.mediaId;
			if (captureMediaId_.empty()) { fail("capture clip is not in the media catalog: " + clip_); finish(); return; }
		}
		inventory_ = {{"scenes", ofJson::array()}, {"media", ofJson::array()}};
		for (const auto& m : video_.catalogItems())
			inventory_["media"].push_back({{"mediaId", m.mediaId}, {"title", m.title}, {"relativePath", m.relativePath}});
		for (IEcopunkScene* s : roster_.scenes()) queueScene(s);
		step("write inventory", [this] { writeInventory(); }, [](double) { return true; });
	}

	void update() override {
		if (finished_) return;
		const float dt = ofGetLastFrameTime();
		if (active_) {
			roster_.beforeFrame(*active_);
			active_->update(dt);
			status_ = active_->hudStatus(); // pulled once per frame, as the runtime does
		}
		video_.update(dt);
		runSteps();
	}

	void draw() override {
		ofBackground(20, 26, 24);
		if (!active_ || !fbo_.isAllocated()) return;
		fbo_.begin();
		ofClear(0, 0, 0, 0);
		{
			SceneRenderGuard guard(fbo_);
			active_->drawToCurrentTarget();
		}
		fbo_.end();
		const float w = ofGetWidth(), h = ofGetHeight();
		const float scale = std::min(w / fbo_.getWidth(), h / fbo_.getHeight());
		ofSetColor(255);
		fbo_.draw((w - fbo_.getWidth() * scale) / 2, (h - fbo_.getHeight() * scale) / 2, fbo_.getWidth() * scale, fbo_.getHeight() * scale);
	}

	void exit() override {
		if (active_) { active_->deactivate(); active_->shutdown(); active_ = nullptr; }
		video_.shutdown();
	}

private:
	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		Step s{std::move(name), std::move(enter), std::move(done), timeout};
		if (inserting_) steps_.insert(steps_.begin() + insertAt_++, std::move(s));
		else steps_.push_back(std::move(s));
	}
	void wait(double s) { step("wait", nullptr, [s](double e) { return e >= s; }, s + 30.0); }
	void act(std::function<void()> f) { step("", std::move(f), [](double) { return true; }); }
	// Builds further steps from state that exists only once an earlier step has run; they execute next, in order.
	void then(std::function<void()> builder) {
		act([this, builder] { inserting_ = true; insertAt_ = 1; builder(); inserting_ = false; });
	}

	std::string currentMode() const { return status_.mode ? status_.mode->modeId : std::string(); }
	std::optional<std::string> currentMedia() const { return video_.status().mediaId; }
	bool videoReady() const { return video_.status().health == VideoPlaybackHealth::Ready; }

	void queueScene(IEcopunkScene* scene) {
		const std::string id = scene->sceneId();
		const bool sceneWanted = wanted_.count(sceneKey(id)) > 0;
		const std::string modePrefix = "modes/" + safeId(id) + "/";
		const auto first = wanted_.lower_bound(modePrefix);
		const bool modesWanted = first != wanted_.end() && first->compare(0, modePrefix.size(), modePrefix) == 0;
		if (mode_ == "capture" && !sceneWanted && !modesWanted) return;

		step("setup " + id, [this, scene] {
			SceneServices services;
			services.canvasSize = glm::ivec2(1280, 720);
			services.sceneAssetRoot = "assets/scenes/" + scene->sceneId() + "/";
			services.sharedMediaRoot = ofToDataPath("../../../../assets/shared/media", true);
			services.sharedEffectAssetRoot = "assets/shared/video-effects/";
			roster_.beforeSetup(*scene);
			scene->setup(services);
			scene->activate();
			const glm::ivec2 size = scene->nativeRenderSize();
			if (!fbo_.isAllocated() || int(fbo_.getWidth()) != size.x || int(fbo_.getHeight()) != size.y) fbo_.allocate(size.x, size.y, GL_RGBA);
			active_ = scene;
		}, [this](double e) { return e > 0.5 && videoReady(); }, 60.0);
		useCaptureClip();
		then([this, scene, id, sceneWanted] {
			ofJson entry = {{"sceneId", id}, {"title", scene->displayName()}, {"modes", ofJson::array()}};
			for (const auto& m : scene->modeCatalog())
				entry["modes"].push_back({{"modeId", m.modeId}, {"title", m.displayName}, {"available", m.available}});
			inventory_["scenes"].push_back(entry);
			if (mode_ != "capture") return;
			if (sceneWanted) { wait(kSettleSeconds); capture(sceneKey(id)); }
			for (const auto& m : scene->modeCatalog()) {
				const std::string key = modeKey(id, m.modeId);
				if (!wanted_.count(key)) continue;
				if (!m.available) { info("UNSUPPORTED " + key + " (mode unavailable)"); continue; }
				const std::string modeId = m.modeId;
				auto selected = std::make_shared<bool>(false);
				step("mode " + modeId, nullptr, [this, scene, modeId, selected](double e) {
					if (!*selected) *selected = scene->selectMode(modeId);
					return (*selected && currentMode() == modeId) || e > 20.0;
				}, 30.0);
				useCaptureClip(); // a scene may advance media on its own mode change
				wait(kSettleSeconds);
				then([this, modeId, key] {
					if (currentMode() == modeId) capture(key);
					else fail("capture " + key + ": mode never became current");
				});
			}
		});
		act([this] { // release this scene before the next one is set up
			if (active_) { active_->deactivate(); active_->shutdown(); active_ = nullptr; }
		});
	}

	// Capture runs only: the same clip for every scene and mode.
	void useCaptureClip() {
		if (mode_ != "capture") return;
		act([this] { ofSetRandomSeed(1234); video_.select(captureMediaId_); });
		step("capture clip", nullptr, [this](double e) { return e > 0.3 && currentMedia() == captureMediaId_ && videoReady(); }, 30.0);
	}

	void capture(const std::string& key) {
		act([this, key] {
			if (currentMedia() != captureMediaId_) { fail("capture " + key + ": the capture clip is not playing"); return; }
			ofPixels source;
			fbo_.getTexture().readToPixels(source);
			if (!source.isAllocated() || source.getNumChannels() < 3) { fail("capture " + key + ": no scene pixels"); return; }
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
			const int w = rgb.getWidth(), h = rgb.getHeight();
			const int cw = std::min(w, h * 16 / 9), ch = std::min(h, w * 9 / 16);
			rgb.crop((w - cw) / 2, (h - ch) / 2, cw, ch);
			ofImage image;
			image.setUseTexture(false);
			image.setFromPixels(rgb);
			image.resize(kThumbW, kThumbH);
			const std::string path = out_ + "/captures/" + key + ".png";
			ofDirectory::createDirectory(ofFilePath::getEnclosingDirectory(path, false), false, true);
			if (image.save(path)) info("captured " + key);
			else fail("could not write " + path);
		});
	}

	void writeInventory() { std::ofstream(out_ + "/inventory.json") << inventory_.dump(2) << "\n"; info("inventory.json written"); }

	void runSteps() {
		if (steps_.empty()) { finish(); return; }
		const double now = ofGetElapsedTimef();
		if (!entered_) {
			entered_ = true;
			stepStart_ = now;
			const auto enter = steps_.front().enter; // a copy: enter() may insert steps
			if (enter) enter();
			return;
		}
		const double elapsed = now - stepStart_;
		const bool done = steps_.front().done(elapsed);
		if (!done && elapsed < steps_.front().timeout) return;
		if (!done) fail("step timed out: '" + steps_.front().name + "'");
		steps_.pop_front();
		entered_ = false;
	}

	void finish() {
		if (finished_) return;
		finished_ = true;
		info(g_failures ? "finished with failures" : "finished");
		ofExit(g_failures ? kExitFailure : 0);
	}

	std::string out_, mode_, clip_, captureMediaId_;
	VideoPlaybackService video_;
	SceneRoster roster_;
	IEcopunkScene* active_ = nullptr;
	SceneHudStatus status_;
	ofFbo fbo_;
	std::deque<Step> steps_;
	std::set<std::string> wanted_;
	ofJson inventory_;
	bool entered_ = false, finished_ = false, inserting_ = false;
	size_t insertAt_ = 0;
	double stepStart_ = 0;
};

} // namespace

int main(int argc, char** argv) {
	if (argc < 3 || (std::string(argv[1]) != "inventory" && !(std::string(argv[1]) == "capture" && argc >= 4))) {
		std::cerr << "usage: scene-capture inventory <out dir>\n       scene-capture capture <out dir> <clip file>\n";
		return 2;
	}
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<CaptureApp>(argv[2], argv[1], argc >= 4 ? argv[3] : ""));
	return ofRunMainLoop();
}
