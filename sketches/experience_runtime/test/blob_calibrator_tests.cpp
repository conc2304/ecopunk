// BlobCalibrator lifecycle: when a trial starts, what is persisted, restart, and which clips are never touched.
// OpenFrameworks-free. Run from this directory: make -f Makefile.tests blob_calibrator_tests && ./blob_calibrator_tests

#include "../src/BlobCalibrator.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>

using nlohmann::json;
namespace fs = std::filesystem;

namespace {
int g_total = 0, g_failures = 0;
#define CHECK(cond, what) do { g_total++; if (!(cond)) { g_failures++; std::cerr << "FAIL: " << (what) << "  (" << __LINE__ << ")\n"; } } while (0)

json readJson(const fs::path & p) {
	std::ifstream in(p);
	return json::parse(in, nullptr, false);
}

struct Env {
	fs::path dir;
	BlobCalibrator::Config cfg;
	BlobDetectionProfileStore store;
	std::vector<std::string> logs;

	Env(const char * tag) {
		dir = fs::temp_directory_path() / (std::string("blob_calibrator_") + tag);
		fs::remove_all(dir);
		fs::create_directories(dir / "local/clip-activity");
		// A 30 s clip whose motion rises and falls.
		json raw = json::array();
		for (int i = 0; i < 300; i++) raw.push_back(0.02 + 0.015 * (1 + std::sin(i * 0.15)));
		json act = { { "schemaVersion", 1 }, { "stepSeconds", 0.1 }, { "clips", { { "Upload.mp4", { { "durationSeconds", 30.0 }, { "raw", raw } } } } } };
		std::ofstream(dir / "local/clip-activity/clip-activity.json") << act.dump();
		cfg.referencePath = "../../../tools/blob-calibration/reference/corpus-reference.json";
		cfg.activitySharedPath = (dir / "shared-activity-missing.json").string();
		cfg.activityLocalPath = (dir / "local/clip-activity/clip-activity.json").string();
		cfg.statePath = (dir / "local/blob/calibration-state.json").string();
		cfg.profilesPath = (dir / "local/blob/blob-detection-profiles.json").string();
		store.load(cfg.profilesPath);
	}
	~Env() { fs::remove_all(dir); }
	BlobCalibrator::Logger logger() { return [this](const std::string & s) { logs.push_back(s); }; }
};

BlobCalibrator::Clip uploaded() {
	BlobCalibrator::Clip c;
	c.mediaId = "media.auto.0000beef";
	c.fileName = "Upload.mp4";
	c.local = true;
	return c;
}

// Plays the clip from `from` for `seconds` at `fps` with two moving regions, returning the last non-null result.
std::optional<blobcal::Candidate> play(BlobCalibrator & c, double from, double seconds, double fps = 30.0) {
	std::optional<blobcal::Candidate> last;
	const double dt = 1.0 / fps;
	for (double t = 0; t < seconds; t += dt) {
		BlobCalibrator::Tick tk;
		tk.dt = dt;
		tk.positionSeconds = from + t;
		tk.detectorRan = true;
		tk.detections = 2;
		const float wob = static_cast<float>(0.1 * std::sin((from + t) * 1.7));
		tk.regionIds = { 1, 2 };
		tk.regionBounds = { { 0.2f + wob, 0.2f, 0.2f, 0.3f }, { 0.6f, 0.5f - wob, 0.25f, 0.3f } };
		if (auto r = c.update(tk)) last = r;
	}
	return last;
}
} // namespace

int main() {
	{ // A fresh uploaded clip starting at its first frame: trial 1 is the production default, measured over the window.
		Env e("fresh");
		BlobCalibrator c;
		CHECK(c.setup(e.cfg, &e.store, e.logger()) && c.enabled(), "setup");
		auto first = c.beginClip(uploaded(), 30.0, 0.0);
		CHECK(first && first->threshold == 40 && first->dilateIterations == 2, "trial 1 is the production default");
		CHECK(c.status().calibrating && c.status().measuring && c.status().trial == 1, "status: calibrating, trial 1, measuring");
		CHECK(c.hudText() == "CALIBRATING 1/12", "HUD text while calibrating: " + c.hudText());
		auto after = play(c, 0.0, 15.6);
		CHECK(after.has_value(), "the window ending hands back a preset to play for the rest of the loop");
		CHECK(!c.status().measuring, "no longer measuring after the window");
		CHECK(fs::exists(e.cfg.statePath) && fs::exists(e.cfg.profilesPath), "state and preset were written (blob/ did not exist before)");
		const json st = readJson(e.cfg.statePath);
		CHECK(st["clips"].contains("media.auto.0000beef") && st["clips"]["media.auto.0000beef"]["trials"] == 1, "state records one trial");
		CHECK(e.store.find("media.auto.0000beef") != nullptr, "the best preset so far is in the local profile store");
		CHECK(!e.logs.empty(), "a trial is logged");

		if (!c.status().calibrating) { // settled at once (default in range): nothing more to do
			CHECK(c.hudText() == "CALIBRATED", "settled text");
		} else {
			// The next loop starts the next candidate.
			auto next = c.beginLoop(0.1);
			CHECK(next.has_value() && c.status().measuring && c.status().trial == 2, "next loop: trial 2 measuring");
			CHECK(!(next->threshold == 40 && next->dilateIterations == 2 && next->erodeIterations == 1 && next->minBlobAreaNormalized == 0.0008 && next->maxBlobAreaNormalized == 0.35), "and it is a different candidate");
		}

		// Restart: a new calibrator on the same files continues where this one stopped.
		BlobDetectionProfileStore store2;
		store2.load(e.cfg.profilesPath);
		BlobCalibrator c2;
		c2.setup(e.cfg, &store2, e.logger());
		c2.beginClip(uploaded(), 30.0, 0.0);
		CHECK(c2.status().calibrating == c.status().calibrating || !c.status().calibrating, "restart restores the search");
		if (c2.status().calibrating) CHECK(c2.status().trial >= 2, "restored search continues after trial 1, at " + std::to_string(c2.status().trial));
	}
	{ // Joining mid-clip: the best so far plays, a trial waits for the loop.
		Env e("mid");
		BlobCalibrator c;
		c.setup(e.cfg, &e.store, e.logger());
		auto p = c.beginClip(uploaded(), 30.0, 12.0);
		CHECK(p.has_value() && c.status().calibrating && !c.status().measuring, "mid-clip: calibrating, not measuring yet");
		play(c, 12.0, 3.0);
		CHECK(!c.status().measuring, "playing on without a loop never starts a trial");
		auto n = c.beginLoop(0.2);
		CHECK(n.has_value() && c.status().measuring, "the loop starts it");
	}
	{ // A seek inside the window abandons the trial; nothing is recorded.
		Env e("seek");
		BlobCalibrator c;
		c.setup(e.cfg, &e.store, e.logger());
		c.beginClip(uploaded(), 30.0, 0.0);
		play(c, 0.0, 4.0);
		BlobCalibrator::Tick jump;
		jump.dt = 0.033; jump.positionSeconds = 20.0;
		CHECK(c.update(jump).has_value() && !c.status().measuring, "a jump abandons the trial");
		CHECK(!fs::exists(e.cfg.statePath), "and records nothing");
	}
	{ // Clips that are not ours.
		Env e("skip");
		BlobCalibrator c;
		c.setup(e.cfg, &e.store, e.logger());
		BlobCalibrator::Clip deployed = uploaded();
		deployed.local = false;
		CHECK(!c.beginClip(deployed, 30.0, 0.0) && !c.status().calibrating, "a deployed clip is never calibrated");
		BlobCalibrator::Clip withProfile = uploaded();
		withProfile.hasDeployedProfile = true;
		CHECK(!c.beginClip(withProfile, 30.0, 0.0), "a clip with a deployed preset is left alone");
		std::string err;
		BlobDetectionProfile p;
		p.threshold = 12;
		e.store.set("media.auto.0000beef", p, err);
		CHECK(!c.beginClip(uploaded(), 30.0, 0.0), "a local clip that already has a preset (no state) is left alone");
		BlobCalibrator::Clip noCurve = uploaded();
		noCurve.fileName = "Missing.mp4";
		noCurve.mediaId = "media.auto.0000cafe";
		CHECK(!c.beginClip(noCurve, 30.0, 0.0), "no activity curve: skipped");
		BlobCalibrator::Clip tiny = uploaded();
		tiny.mediaId = "media.auto.0000f00d";
		CHECK(!c.beginClip(tiny, 2.0, 0.0), "a clip shorter than the minimum is skipped");
	}
	{ // A settled clip stays settled across restarts.
		Env e("settled");
		BlobCalibrator c;
		c.setup(e.cfg, &e.store, e.logger());
		c.beginClip(uploaded(), 30.0, 0.0);
		int guard = 0;
		while (c.status().calibrating && guard++ < 40) {
			play(c, 0.0, 15.6);
			c.beginLoop(0.1);
		}
		CHECK(!c.status().calibrating, "calibration ends (in range or by budget) within the loop limit");
		const json st = readJson(e.cfg.statePath);
		CHECK(st["clips"]["media.auto.0000beef"]["status"] == "settled", "state says settled");
		BlobDetectionProfileStore store2;
		store2.load(e.cfg.profilesPath);
		BlobCalibrator c2;
		c2.setup(e.cfg, &store2, e.logger());
		CHECK(!c2.beginClip(uploaded(), 30.0, 0.0), "a settled clip is not calibrated again");
	}
	{ // A damaged local profile file disables calibration instead of being overwritten.
		Env e("bad");
		fs::create_directories(fs::path(e.cfg.profilesPath).parent_path());
		std::ofstream(e.cfg.profilesPath) << "{ not json";
		BlobDetectionProfileStore bad;
		bad.load(e.cfg.profilesPath);
		BlobCalibrator c;
		CHECK(!c.setup(e.cfg, &bad, e.logger()) && !c.enabled(), "unwritable profile store: calibration off");
	}
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
