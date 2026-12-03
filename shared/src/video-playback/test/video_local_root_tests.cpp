// Device-local media root (VideoPlaybackService::Config::localMediaRoot, assets/local/media): clips found there join
// the catalog as "local/<file>" with their own mediaIds, load from the local root, and never collide with a deployed
// clip of the same file name. Same fake-decoder harness as video_startup_media_tests.cpp; OF-linked, no window.

#include "../VideoPlaybackService.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
#define CHECK(cond, what) do { g_total++; if (!(cond)) { g_failures++; std::cerr << "FAIL: " << (what) << "  (" << __LINE__ << ")\n"; } } while (0)

struct FakeControl {
	std::string lastPath;
};

class FakeDecoder : public IVideoDecoder {
public:
	explicit FakeDecoder(FakeControl* c) : ctl_(c) {}
	bool load(const std::string& path) override { ctl_->lastPath = path; loaded_ = true; return true; }
	void update(float) override {}
	void close() override { loaded_ = false; }
	bool isLoaded() const override { return loaded_; }
	bool isFrameNew() const override { return false; }
	float getPosition() const override { return loaded_ ? 0.0f : -1.0f; }
	float getDuration() const override { return loaded_ ? 10.0f : 0.0f; }
	bool seekToSeconds(float) override { return loaded_; }
	glm::ivec2 getSize() const override { return glm::ivec2(0, 0); }
	const ofTexture* getTexture() const override { return nullptr; }
	const ofPixels* getPixels() const override { return nullptr; }
private:
	FakeControl* ctl_;
	bool loaded_ = false;
};

std::string makeRoot(const char* tag, std::initializer_list<const char*> files) {
	const auto dir = std::filesystem::temp_directory_path() / (std::string("local_media_root_") + tag);
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	for (const char* f : files) std::ofstream(dir / f).put('x');
	return dir.string();
}

VideoPlaybackService::Config configFor(const std::string& shared, const std::string& local) {
	VideoPlaybackService::Config c;
	c.mediaRoot = shared;
	c.localMediaRoot = local;
	c.automaticAdvance = false;
	return c;
}
} // namespace

int main() {
	const std::string shared = makeRoot("shared", { "x.mp4", "y.mp4" });
	const std::string local = makeRoot("local", { "y.mp4", "z.mp4" }); // y.mp4 has the same file name as a deployed clip

	{ // both roots catalogued; a same-named local clip is a different item
		FakeControl ctl;
		VideoPlaybackService svc(std::make_unique<FakeDecoder>(&ctl));
		svc.setup(configFor(shared, local));
		const auto items = svc.catalogItems();
		CHECK(items.size() == 4, "two deployed + two local clips");
		std::set<std::string> ids, paths;
		for (const auto& i : items) { ids.insert(i.mediaId); paths.insert(i.relativePath); }
		CHECK(ids.size() == 4, "every clip has its own mediaId");
		CHECK(paths.count("y.mp4") == 1 && paths.count("local/y.mp4") == 1 && paths.count("local/z.mp4") == 1, "local clips are local/<file>");

		// each id loads from its own root
		for (const auto& i : items) {
			VideoPlaybackService::Config c = configFor(shared, local);
			c.verificationStartupMediaId = i.mediaId;
			FakeControl c2;
			VideoPlaybackService s2(std::make_unique<FakeDecoder>(&c2));
			s2.setup(c);
			const bool isLocal = i.relativePath.rfind("local/", 0) == 0;
			const std::string expectRoot = isLocal ? local : shared;
			const std::string file = isLocal ? i.relativePath.substr(6) : i.relativePath;
			CHECK(c2.lastPath.find(expectRoot) == 0 && c2.lastPath.find(file) != std::string::npos, "loads from the right root: " + i.relativePath + " -> " + c2.lastPath);
			CHECK(s2.currentAbsolutePath().value_or("") == c2.lastPath, "currentAbsolutePath agrees: " + i.relativePath);
		}
	}

	{ // the deployed ids are unchanged by the local root existing
		FakeControl a, b;
		VideoPlaybackService only(std::make_unique<FakeDecoder>(&a)), both(std::make_unique<FakeDecoder>(&b));
		only.setup(configFor(shared, ""));
		both.setup(configFor(shared, local));
		std::set<std::string> deployed, withLocal;
		for (const auto& i : only.catalogItems()) deployed.insert(i.mediaId);
		for (const auto& i : both.catalogItems()) if (i.relativePath.rfind("local/", 0) != 0) withLocal.insert(i.mediaId);
		CHECK(deployed.size() == 2 && deployed == withLocal, "deployed clips keep their mediaIds");
	}

	{ // no local root / a root that does not exist yet (nothing uploaded): normal, deployed clips only
		FakeControl ctl;
		VideoPlaybackService missing(std::make_unique<FakeDecoder>(&ctl));
		missing.setup(configFor(shared, local + "_does_not_exist"));
		CHECK(missing.catalogItems().size() == 2, "missing local root adds nothing");
		CHECK(missing.status().health == VideoPlaybackHealth::Ready, "and playback is Ready");
	}

	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
