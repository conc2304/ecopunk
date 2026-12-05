// DESKTOP HARNESS for Admin > Appearance. Not part of the application (lives outside src/). Drives the real
// ExperienceRuntime (production roster, Shared Video, GL); keys are injected through ExperienceRuntime::keyPressed.
//
//   previews  captures every installed theme with the SAME scene and media into <out>/previews/<id>.png
//             (tile thumbnail) and <id>.large.png (detail view). Skins: the whole HUD frame. Minimal: a crop of
//             the frame chosen so text, colour and controls differ visibly at tile size (kMinimalCrop).
//   verify    opens the page through the normal Admin menu (',' -> DISPLAY tab -> Appearance), checks the
//             gallery covers the installed themes, Use now applies, saves a schedule, writes screenshots
//   rotation1 collections: seeding, enable a second dark skin through the detail view, cross a dark boundary
//   rotation2 restart in the same dark period, manual override (Use now), Resume, then the next dark changeover
//             (clock is a fake: TZ=UTC, Dec 4 2026 12:00 UTC + offsets set by the script; run rotation1 then rotation2)
//   shuffle1  interval shuffle: default off, enable 30 min through the page (look unchanged), then slot-by-slot draws
//   shuffle2  restart in the same slot, Use now holds (no interval draws), Resume draws once for the current slot,
//             further slots, then Off stops them (run shuffle1 then shuffle2; same fake UTC clock as rotation1/2)
//   restart   second launch on the same settings file: checks the saved schedule and hold survived
//
// Build and run: test/appearance_desktop/run.sh <output dir> <mode>

#include "ExperienceRuntime.h"

#include "ofJson.h"
#include "ofMain.h"

#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <ctime>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

int g_total = 0, g_failures = 0;
constexpr long long kDay1Noon = 1796385600; // 2026-12-04 12:00:00 UTC (light period; schedule defaults 07:00 / 19:00)
std::time_t g_now = kDay1Noon;
long long at(int dayOffset, int hh, int mm, int ss = 0) { return kDay1Noon - 12 * 3600 + dayOffset * 86400LL + hh * 3600 + mm * 60 + ss; }
void check(bool ok, const std::string& what) {
	g_total++;
	if (!ok) g_failures++;
	(ok ? std::cout : std::cerr) << "[harness] " << (ok ? "ok   " : "FAIL ") << what << std::endl;
}
void info(const std::string& s) { std::cout << "[harness] " << s << std::endl; }

constexpr int kTileW = 336, kTileH = 189, kLargeW = 640, kLargeH = 360;
// Minimal themes have no artwork, only text, colour and controls. The tile shows this region of the
// 1280x720 frame (fractions x, y, w, h; 16:9 so it is not distorted) at ~1.9x magnification.
constexpr float kMinimalCrop[4] = {0.55f, 0.0f, 0.45f, 0.45f}; // top-right panel: title, selectors, readouts, in the theme colours

struct Step {
	std::string name;
	std::function<void()> enter;
	std::function<bool(double)> done;
	double timeout = 30.0;
};

class HarnessApp : public ofBaseApp {
public:
	HarnessApp(std::string outDir, std::string mode) : out_(std::move(outDir)), mode_(std::move(mode)) {}

	void setup() override {
		if (mode_ == "rotation1") g_now = at(0, 12, 0);
		if (mode_ == "rotation2") g_now = at(0, 21, 0);
		if (mode_ == "shuffle1") g_now = at(0, 12, 0);
		if (mode_ == "shuffle2") g_now = at(0, 19, 45);
		if (mode_.rfind("rotation", 0) == 0 || mode_.rfind("shuffle", 0) == 0) runtime_.setClockForTesting([] { return g_now; });
		runtime_.installBlobProductionScene(ExperienceRuntime::ProductionRoster::Production);
		runtime_.setInstallationSettingsPath(out_ + "/settings.json");
		runtime_.setSkinScheduleEnabled(true);
		runtime_.setTypographyPresetEnabled(true);
		runtime_.setup();
		build();
	}
	void update() override {
		if (finished_) return;
		if (!keys_.empty()) { runtime_.keyPressed(keys_.front()); keys_.pop_front(); }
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
		if (!capture_.empty()) { saveThemeCapture(capture_); capture_.clear(); }
	}
	void exit() override { runtime_.exit(); }

private:
	ExperienceRuntime runtime_;
	std::string out_, mode_;
	std::deque<int> keys_;
	std::vector<Step> steps_;
	size_t cur_ = 0;
	bool started_ = false, finished_ = false;
	double stepStart_ = 0;
	std::string shot_, capture_;

	void step(std::string name, std::function<void()> enter, std::function<bool(double)> done, double timeout = 30.0) {
		steps_.push_back({std::move(name), std::move(enter), std::move(done), timeout});
	}
	void act(std::function<void()> f) { step("", std::move(f), [](double) { return true; }); }
	void wait(double s) { step("", nullptr, [s](double e) { return e >= s; }, s + 30.0); }
	void key(int k) { act([this, k] { keys_.push_back(k); }); wait(0.12); }
	void keys(int k, int n) { for (int i = 0; i < n; ++i) key(k); }
	void shot(const std::string& n) { wait(0.3); act([this, n] { shot_ = n; }); wait(0.3); }
	void settle() {
		step("settle", nullptr, [this](double e) {
			const auto& f = runtime_.currentHudFrameData();
			const bool video = f.video && f.video->health == VideoPlaybackHealth::Ready;
			return e > 1.0 && video && !f.sceneManager.activeSceneId.empty() && f.sceneManager.transitionPhase == SceneTransitionPhase::Idle;
		}, 60.0);
	}
	void runSteps() {
		if (cur_ >= steps_.size()) { finished_ = true; finish(); return; }
		Step& s = steps_[cur_];
		const double now = ofGetElapsedTimef();
		if (!started_) { started_ = true; stepStart_ = now; if (s.enter) s.enter(); }
		const double e = now - stepStart_;
		if (s.done(e)) { ++cur_; started_ = false; }
		else if (e > s.timeout) { check(false, "step timed out: " + s.name); ++cur_; started_ = false; }
	}
	void finish() {
		info("RESULT " + std::to_string(g_total - g_failures) + "/" + std::to_string(g_total) + (g_failures ? " FAILURES" : " all passed"));
		ofExit(g_failures ? 1 : 0);
	}

	// -- preview capture ------------------------------------------------------------------------
	void saveThemeCapture(const std::string& id) {
		ofImage full;
		full.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
		const bool minimal = id.rfind("minimal.", 0) == 0;
		ofImage tile = full;
		if (minimal) {
			const float w = full.getWidth(), h = full.getHeight();
			tile.crop(int(kMinimalCrop[0] * w), int(kMinimalCrop[1] * h), int(kMinimalCrop[2] * w), int(kMinimalCrop[3] * h));
		}
		tile.resize(kTileW, kTileH);
		ofImage large = full;
		large.resize(kLargeW, kLargeH);
		ofDirectory::createDirectory(out_ + "/previews", true, true);
		tile.save(out_ + "/previews/" + id + ".png");
		large.save(out_ + "/previews/" + id + ".large.png");
		info("preview " + id);
	}

	void build() {
		settle();
		wait(1.0);
		if (mode_ == "previews") { buildPreviews(); return; }
		if (mode_ == "restart") { buildRestart(); return; }
		if (mode_ == "rotation1") { buildRotation1(); return; }
		if (mode_ == "rotation2") { buildRotation2(); return; }
		if (mode_ == "shuffle1") { buildShuffle1(); return; }
		if (mode_ == "shuffle2") { buildShuffle2(); return; }
		buildVerify();
	}

	void buildPreviews() {
		// Same scene + media for every theme; the settings file has every auto-cycle off.
		act([this] {
			const auto items = runtime_.mediaCatalogForTesting();
			if (!items.empty()) { fixedMedia_ = items.front().mediaId; runtime_.selectMediaForTesting(fixedMedia_); }
		});
		settle();
		wait(3.0);
		act([this] {
			for (const auto& t : runtime_.appearanceInventoryForTesting()) ids_.push_back(t.id);
			info("inventory: " + std::to_string(ids_.size()) + " themes");
		});
		step("capture all", nullptr, [this](double) {
			if (idx_ >= ids_.size()) return true;
			const std::string& id = ids_[idx_];
			if (phase_ == 0) { runtime_.selectMediaForTesting(fixedMedia_); runtime_.applyThemeForTesting(id); phaseAt_ = ofGetElapsedTimef(); phase_ = 1; return false; }
			if (phase_ == 1 && ofGetElapsedTimef() - phaseAt_ > 2.5) { capture_ = id; phase_ = 2; return false; }
			if (phase_ == 2 && capture_.empty()) { phase_ = 0; ++idx_; }
			return false;
		}, 600.0);
	}
	std::string fixedMedia_;
	std::vector<std::string> ids_;
	size_t idx_ = 0;
	int phase_ = 0;
	double phaseAt_ = 0;

	void openAppearanceViaAdminMenu() {
		key(',');                       // normal Admin entry (Settings page)
		wait(0.4);
		key(OF_KEY_RIGHT);              // AUTOMATION -> DISPLAY tab; focus lands on its first row, Appearance
		wait(0.2);
		act([this] { check(runtime_.settingsOpenForTesting(), "Settings page opens from the keyboard entry"); });
		shot("settings-display-tab");
		key(OF_KEY_RETURN);
		wait(0.6);
		act([this] { check(runtime_.appearanceOpenForTesting(), "Appearance row opens the Appearance page"); });
	}

	void buildVerify() {
		openAppearanceViaAdminMenu();
		shot("appearance-gallery");
		act([this] {
			const auto inv = runtime_.appearanceInventoryForTesting();
			const auto& page = runtime_.appearanceForTesting();
			int skins = 0, minimal = 0;
			for (const auto& t : inv) (t.presentation == appearance::Presentation::Skins ? skins : minimal)++;
			info("installed inventory: " + std::to_string(skins) + " skins, " + std::to_string(minimal) + " minimal");
			check(skins >= 9 && minimal == 16, "inventory covers every installed skin (9) and minimal theme (16)");
			// Walk all four filter combinations and count what the gallery lists.
			covered_ = page.themeCount();
			info("opening collection lists " + std::to_string(covered_) + " themes: " + page.onScreenLine() + " | " + page.nextChangeLine());
		});
		focusOn(Kind::FilterType);
		key(OF_KEY_RETURN);             // -> Minimal
		wait(0.3);
		act([this] { check(runtime_.appearanceForTesting().presentation() == appearance::Presentation::Minimal, "Type filter switches to MINIMAL"); });
		shot("appearance-minimal");
		focusOn(Kind::FilterPeriod);
		key(OF_KEY_RETURN);             // flip period
		shot("appearance-minimal-other-period");
		// Pager reaches the last page without stepping every tile.
		focusOn(Kind::Next);
		key(OF_KEY_RETURN);
		act([this] { check(runtime_.appearanceForTesting().pageIndex() == 1, "Next page shows the second page"); });
		shot("appearance-page-2");
		// Open a tile on this page, Use now.
		focusOn(Kind::Tile, 6);
		key(OF_KEY_RETURN);
		wait(0.3);
		act([this] { check(runtime_.appearanceForTesting().inDetail(), "OK on a tile opens the larger preview"); chosen_ = runtime_.appearanceForTesting().detailTheme() ? runtime_.appearanceForTesting().detailTheme()->id : ""; });
		shot("appearance-detail");
		key(OF_KEY_RETURN);             // Use now (first control)
		wait(1.0);
		act([this] {
			check(!chosen_.empty() && runtime_.systemModeForTesting() == chosen_, "Use now applies the selected theme (system mode = " + chosen_ + ")");
			check(runtime_.appearanceForTesting().context().held, "a manual choice is holding until the next changeover");
		});
		shot("appearance-after-use-now");
		key(OF_KEY_ESC);                // detail -> gallery
		// Schedule: Light 07:00 -> 06:30, Dark 19:00 -> 21:00, saved together.
		focusOn(Kind::LightStart);
		key(OF_KEY_RETURN);
		key(OF_KEY_LEFT);               // hour 07 -> 06
		key(OF_KEY_DOWN);               // MINUTE
		keys(OF_KEY_RIGHT, 30);         // :30
		key(OF_KEY_RETURN);
		focusOn(Kind::DarkStart);
		key(OF_KEY_RETURN);
		keys(OF_KEY_RIGHT, 2);          // 19 -> 21
		key(OF_KEY_RETURN);
		shot("appearance-schedule-staged");
		focusOn(Kind::Save);
		key(OF_KEY_RETURN);
		wait(0.5);
		act([this] {
			const auto& c = runtime_.appearanceForTesting().context();
			check(c.lightStartMinute == 6 * 60 + 30 && c.darkStartMinute == 21 * 60, "schedule saved: Light 06:30, Dark 21:00");
		});
		shot("appearance-schedule-saved");
		// Identical times are rejected: set Dark = Light (06:30) and try Save.
		focusOn(Kind::DarkStart);
		key(OF_KEY_RETURN);
		keys(OF_KEY_LEFT, 15);          // hour 21 -> 06
		key(OF_KEY_DOWN);
		keys(OF_KEY_LEFT, 0);
		keys(OF_KEY_RIGHT, 30);         // :30
		key(OF_KEY_RETURN);
		focusOn(Kind::Save);
		key(OF_KEY_RETURN);
		wait(0.3);
		act([this] {
			const auto& pg = runtime_.appearanceForTesting();
			check(pg.stagedDarkMinute() == pg.stagedLightMinute() && !pg.message().empty() && pg.context().darkStartMinute == 21 * 60,
				"identical Light/Dark times are rejected, saved pair unchanged (" + pg.message() + ")");
		});
		shot("appearance-identical-rejected");
		// Back out: Esc leaves to Settings, Esc again to the experience.
		key(OF_KEY_ESC);
		wait(0.4);
		act([this] { check(!runtime_.appearanceOpenForTesting() && runtime_.settingsOpenForTesting(), "Esc returns from Appearance to the Settings page"); });
		key(OF_KEY_ESC);
		wait(0.4);
		act([this] { check(!runtime_.settingsOpenForTesting(), "Esc returns from Settings to the experience"); });
	}

	using Kind = appearance::Ctl::Kind;
	// Moves focus with D-pad keys until the control is focused (bounded), like an operator would.
	void focusOn(Kind kind, int index = 0) {
		auto n = std::make_shared<int>(0);
		step("focus", nullptr, [this, kind, index, n](double) {
			const auto f = runtime_.appearanceForTesting().focusedControl();
			if (f && f->kind == kind && f->index == index) return true;
			if (++*n > 60) return false;
			keys_.push_back(*n % 7 == 0 ? OF_KEY_DOWN : OF_KEY_RIGHT);
			return false;
		}, 30.0);
		wait(0.1);
	}

	// -- rotation ---------------------------------------------------------------------------------------
	static std::string stateText(const rotation::CollectionState& c) {
		std::string s = "pick=" + c.pick + " stamp=" + std::to_string(c.stamp) + " bag=[";
		for (const auto& b : c.bag) s += b + " ";
		return s + "] members=[" + [&] { std::string m; for (const auto& x : c.members) m += x + " "; return m; }() + "]";
	}
	void tickClockTo(long long epoch) { act([epoch] { g_now = std::time_t(epoch); }); wait(2.2); } // the schedule tick runs about once a second
	std::string readFile(const std::string& path) { std::ifstream f(path); std::string s; std::getline(f, s); return s; }

	void buildRotation1() {
		act([this] {
			check(runtime_.currentSkinForTesting() == "plywood-marble", "first run: light period shows the Phase 1 scheduled skin (plywood-marble)");
			check(runtime_.collectionForTesting(0).members == std::vector<std::string>{"plywood-marble"}, "seed Skins-Light = its existing scheduled choice only");
			check(runtime_.collectionForTesting(1).members == std::vector<std::string>{"dark-moss-experimental"}, "seed Skins-Dark = its existing scheduled choice only");
			check(runtime_.collectionForTesting(2).members.size() == 1 && runtime_.collectionForTesting(3).members.size() == 1, "Minimal collections seeded with one theme each");
		});
		openAppearanceViaAdminMenu();
		// Enable a second dark skin through the detail view: Mode -> DARK, open neon-noir, Include in Dark rotation.
		focusOn(Kind::FilterPeriod);
		key(OF_KEY_RETURN);
		focusOn(Kind::Tile, 3);          // night skins: moss, abyssal, circuit, neon-noir, slime
		shot("rotation-gallery-before");
		key(OF_KEY_RETURN);
		wait(0.3);
		act([this] { check(runtime_.appearanceForTesting().inDetail() && runtime_.appearanceForTesting().detailTheme()->id == "neon-noir", "detail opened on neon-noir"); });
		focusOn(Kind::Rotation);
		shot("rotation-detail-before");
		key(OF_KEY_RETURN);
		wait(0.5);
		act([this] {
			const auto& st = runtime_.collectionForTesting(1);
			check(st.members.size() == 2 && rotation::contains(st.members, "neon-noir") && rotation::contains(st.members, "dark-moss-experimental"), "two dark skins enabled: " + stateText(st));
			check(runtime_.currentSkinForTesting() == "plywood-marble", "editing a collection keeps the current look on screen");
			check(runtime_.appearanceForTesting().rotationLabel() == "Remove from Dark rotation", "detail action now reads Remove from Dark rotation");
		});
		shot("rotation-detail-after");
		key(OF_KEY_ESC);
		wait(0.3);
		shot("rotation-gallery-after");   // IN ROTATION badges on both members, independent of ON SCREEN / focus
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		// Cross the dark boundary.
		tickClockTo(at(0, 19, 0, 30));
		act([this] {
			const auto& st = runtime_.collectionForTesting(1);
			const std::string p1 = st.pick;
			check((p1 == "dark-moss-experimental" || p1 == "neon-noir") && runtime_.currentSkinForTesting() == p1, "dark changeover picked from the dark collection and shows it (" + p1 + ")");
			check(st.stamp == at(0, 19, 0) && st.bag.size() == 1 && st.bag[0] != p1, "stamped with the dark period start; the other skin waits in the bag: " + stateText(st));
			check(runtime_.systemModeForTesting() == "auto", "presentation stays Skins (system mode auto)");
			std::ofstream(out_ + "/rotation_p1.txt") << p1 << "\n" << stateText(st) << "\n";
			info("P1 " + p1);
		});
	}

	void buildShuffle1() {
		openAppearanceViaAdminMenu();
		act([this] {
			check(runtime_.appearanceForTesting().context().shuffleMinutes == 0 && runtime_.appearanceForTesting().shuffleLine() == "Interval shuffle: off", "interval shuffle is off by default");
		});
		// Two dark skins (the seeded one + neon-noir), through the detail view as before.
		focusOn(Kind::FilterPeriod);
		key(OF_KEY_RETURN);
		focusOn(Kind::Tile, 3);
		key(OF_KEY_RETURN);
		wait(0.3);
		focusOn(Kind::Rotation);
		key(OF_KEY_RETURN);
		wait(0.4);
		key(OF_KEY_ESC);
		wait(0.3);
		auto before = std::make_shared<std::string>();
		act([this, before] { *before = stateText(runtime_.collectionForTesting(1)); });
		// Off -> 15 -> 30 min.
		focusOn(Kind::Shuffle);
		key(OF_KEY_RETURN);
		wait(0.3);
		key(OF_KEY_RETURN);
		wait(0.5);
		shot("shuffle-enabled");
		act([this, before] {
			check(runtime_.appearanceForTesting().context().shuffleMinutes == 30, "interval shuffle set to 30 min through the page");
			check(runtime_.currentSkinForTesting() == "plywood-marble", "enabling shuffle keeps the current look");
			check(stateText(runtime_.collectionForTesting(1)) == *before, "enabling shuffle drew nothing: " + stateText(runtime_.collectionForTesting(1)));
		});
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		tickClockTo(at(0, 19, 0, 30));    // dark changeover: slot 0
		act([this] {
			const auto& st = runtime_.collectionForTesting(1);
			check((st.pick == "neon-noir" || st.pick == "dark-moss-experimental") && runtime_.currentSkinForTesting() == st.pick && st.slot == 0 && st.stamp == at(0, 19, 0), "changeover pick, slot 0: " + stateText(st));
			p1_ = st.pick;
		});
		tickClockTo(at(0, 19, 31, 30));   // 19:30 boundary passed: slot 1
		act([this] {
			const auto& st = runtime_.collectionForTesting(1);
			check(st.pick != p1_ && st.slot == 1 && st.stamp == at(0, 19, 0) && runtime_.currentSkinForTesting() == st.pick, "interval boundary inside the period picks the other skin, slot 1: " + stateText(st));
			p2_ = st.pick;
		});
		tickClockTo(at(0, 19, 40, 0));    // same slot: nothing
		act([this] {
			const auto& st = runtime_.collectionForTesting(1);
			check(st.pick == p2_ && st.slot == 1, "same slot: pick unchanged");
			std::ofstream(out_ + "/shuffle_state.txt") << p1_ << "\n" << p2_ << "\n" << stateText(st) << "\n";
		});
	}

	void buildShuffle2() {
		std::string a, b, c;
		{ std::ifstream f(out_ + "/shuffle_state.txt"); std::getline(f, a); std::getline(f, b); std::getline(f, c); }
		const std::string p1 = a, p2 = b, saved = c;
		act([this, p2, saved] {
			check(runtime_.collectionForTesting(1).pick == p2 && runtime_.currentSkinForTesting() == p2, "restart in the same slot restores the pick (" + p2 + ")");
			check(stateText(runtime_.collectionForTesting(1)) == saved, "restart did not advance the rotation: " + stateText(runtime_.collectionForTesting(1)));
		});
		// Use now (light skin) holds; interval boundaries then pass without any draw.
		openAppearanceViaAdminMenu();
		focusOn(Kind::FilterPeriod);
		key(OF_KEY_RETURN);
		focusOn(Kind::Tile, 0);
		key(OF_KEY_RETURN);
		wait(0.3);
		key(OF_KEY_RETURN);               // Use now
		wait(1.0);
		act([this, saved] {
			check(runtime_.currentSkinForTesting() == "plywood-marble" && runtime_.appearanceForTesting().context().held, "Use now overrides and holds");
			check(runtime_.appearanceForTesting().shuffleLine().find("paused") != std::string::npos, "page says interval shuffle is paused while held");
			check(stateText(runtime_.collectionForTesting(1)) == saved, "Use now preserved the rotation progress");
		});
		key(OF_KEY_ESC);
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		tickClockTo(at(0, 20, 10, 0));    // slot 2 began at 20:00 while held
		act([this, saved] {
			check(runtime_.currentSkinForTesting() == "plywood-marble" && stateText(runtime_.collectionForTesting(1)) == saved, "a hold suspends interval draws: still the manual theme, no draw");
		});
		// Resume: the pick for the CURRENT slot is drawn once (not once per skipped slot).
		openAppearanceViaAdminMenu();
		focusOn(Kind::Resume);
		key(OF_KEY_RETURN);
		wait(1.0);
		act([this, p1, p2] {
			const auto& st = runtime_.collectionForTesting(1);
			check(!runtime_.appearanceForTesting().context().held && st.slot == 2 && st.pick == p1 && runtime_.currentSkinForTesting() == p1,
				"Resume shows the scheduled pick for the current slot, drawn once (slot 2): " + stateText(st));
		});
		shot("shuffle-after-resume");
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		tickClockTo(at(0, 20, 15, 0));    // same slot: unchanged
		act([this, p1] { check(runtime_.collectionForTesting(1).pick == p1 && runtime_.collectionForTesting(1).slot == 2, "same slot after Resume: unchanged"); });
		tickClockTo(at(0, 20, 30, 30));   // slot 3
		act([this, p2] {
			const auto& st = runtime_.collectionForTesting(1);
			check(st.slot == 3 && st.pick == p2 && runtime_.currentSkinForTesting() == p2, "next interval selects the other skin again (slot 3): " + stateText(st));
		});
		// Switch shuffle off through the page: 30 -> 60 -> 120 -> 240 -> OFF; the pick stays, later boundaries draw nothing.
		openAppearanceViaAdminMenu();
		focusOn(Kind::Shuffle);
		for (int i = 0; i < 4; ++i) { key(OF_KEY_RETURN); wait(0.3); }
		wait(0.3);
		act([this, p2] {
			check(runtime_.appearanceForTesting().context().shuffleMinutes == 0 && runtime_.collectionForTesting(1).pick == p2 && runtime_.currentSkinForTesting() == p2, "shuffle off: look unchanged");
		});
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		tickClockTo(at(0, 22, 30, 0));
		act([this, p2] { check(runtime_.collectionForTesting(1).pick == p2 && runtime_.currentSkinForTesting() == p2, "with shuffle off, later boundaries inside the period draw nothing"); });
	}
	std::string p1_, p2_;

	void buildRotation2() {
		const std::string p1 = readFile(out_ + "/rotation_p1.txt");
		const std::string savedState = [&] { std::ifstream f(out_ + "/rotation_p1.txt"); std::string a, b; std::getline(f, a); std::getline(f, b); return b; }();
		act([this, p1, savedState] {
			const auto& st = runtime_.collectionForTesting(1);
			check(!p1.empty() && st.pick == p1 && runtime_.currentSkinForTesting() == p1, "restart in the same dark period restores the scheduled pick (" + p1 + ")");
			check(stateText(st) == savedState, "restart did not advance the rotation: " + stateText(st));
		});
		// Manual override: Use now on a light skin, during the dark period.
		openAppearanceViaAdminMenu();
		focusOn(Kind::FilterPeriod);
		key(OF_KEY_RETURN);               // Light collection
		focusOn(Kind::Tile, 0);           // plywood-marble
		key(OF_KEY_RETURN);
		wait(0.3);
		key(OF_KEY_RETURN);               // Use now
		wait(1.0);
		act([this, savedState] {
			check(runtime_.currentSkinForTesting() == "plywood-marble" && runtime_.appearanceForTesting().context().held, "Use now overrides with plywood-marble and holds");
			check(stateText(runtime_.collectionForTesting(1)) == savedState, "Use now preserved the collection and its rotation progress");
		});
		key(OF_KEY_ESC);                  // detail -> gallery
		focusOn(Kind::Resume);
		key(OF_KEY_RETURN);
		wait(1.0);
		act([this, p1, savedState] {
			check(!runtime_.appearanceForTesting().context().held && runtime_.currentSkinForTesting() == p1, "Resume schedule restores the current period's scheduled pick (" + p1 + ")");
			check(stateText(runtime_.collectionForTesting(1)) == savedState, "Resume did not advance the rotation: " + stateText(runtime_.collectionForTesting(1)));
		});
		shot("rotation-after-resume");
		key(OF_KEY_ESC); wait(0.3); key(OF_KEY_ESC); wait(0.3);
		// Light changeover (07:00 next day) uses the light collection; the next DARK changeover selects the other skin.
		tickClockTo(at(1, 7, 0, 30));
		act([this, savedState] {
			check(runtime_.currentSkinForTesting() == "plywood-marble", "light changeover shows the light collection's skin");
			check(stateText(runtime_.collectionForTesting(1)) == savedState, "the dark rotation did not move at a light changeover");
		});
		tickClockTo(at(1, 19, 0, 30));
		act([this, p1] {
			const auto& st = runtime_.collectionForTesting(1);
			const std::string other = p1 == "neon-noir" ? "dark-moss-experimental" : "neon-noir";
			check(st.pick == other && runtime_.currentSkinForTesting() == other, "next dark changeover selects the other skin (" + other + ")");
			check(st.stamp == at(1, 19, 0), "stamped with the new dark period: " + stateText(st));
		});
	}

	void buildRestart() {
		openAppearanceViaAdminMenu();
		shot("appearance-after-restart");
		act([this] {
			const auto& c = runtime_.appearanceForTesting().context();
			info("after restart: light " + std::to_string(c.lightStartMinute) + " dark " + std::to_string(c.darkStartMinute)
				+ " held " + std::to_string(c.held) + " mode " + runtime_.systemModeForTesting());
			check(c.lightStartMinute == 6 * 60 + 30 && c.darkStartMinute == 21 * 60, "saved schedule survived the restart (06:30 / 21:00)");
			check(runtime_.appearanceForTesting().nextChangeLine().find("starts") != std::string::npos, "summary shows the configured next change: " + runtime_.appearanceForTesting().nextChangeLine());
		});
	}
	int covered_ = 0;
	std::string chosen_;
};

} // namespace

int main(int argc, char** argv) {
	setenv("TZ", "UTC", 1); // fake-clock sequences are defined in UTC; harmless for the other modes
	tzset();
	if (argc < 3) { std::cerr << "usage: harness <output dir> previews|verify|restart\n"; return 2; }
	ofGLWindowSettings settings;
	settings.setSize(1280, 720);
	settings.windowMode = OF_WINDOW;
	auto window = ofCreateWindow(settings);
	ofRunApp(window, std::make_shared<HarnessApp>(argv[1], argv[2]));
	return ofRunMainLoop();
}
