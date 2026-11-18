#include "SettingsPageHarness.h"

#include "ofAppRunner.h"
#include "ofEvents.h"
#include "ofImage.h"
#include "ofLog.h"
#include "ofUtils.h"

#include <cstdlib>
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace { constexpr const char* kDir = "captures/settings-page"; }

bool SettingsPageHarness::isRequested() { return std::getenv("EXPERIENCE_RUNTIME_SETTINGS_PAGE_HARNESS") != nullptr; }

SettingsPageHarness::SettingsPageHarness(ExperienceRuntime& runtime) : runtime_(runtime) {
	const char* v = std::getenv("EXPERIENCE_RUNTIME_SETTINGS_PAGE_HARNESS");
	verify_ = v != nullptr && std::string(v) == "verify";
	menu_ = v != nullptr && std::string(v) == "menu";
	upload_ = v != nullptr && std::string(v) == "upload";
	import_ = v != nullptr && std::string(v) == "import";
	// This scenario is the Phase 1 flow (ends at Staged); the processing pipeline has its own tests.
	if (upload_ && !std::getenv("EXPERIENCE_RUNTIME_PORTAL_PIPELINE")) setenv("EXPERIENCE_RUNTIME_PORTAL_PIPELINE", "off", 1);
	// OK is debounced to 250 ms, so keep >= 24 frames between OKs.
	const int ok = 26, mv = 4;
	if (upload_) {
		const int R = OF_KEY_RIGHT;
		ops_ = {
			{OF_KEY_F1, 30, "open"},
			{R, mv, "tab 2"}, {R, mv, "tab 3"}, {R, 10, "tab 4 = MEDIA"},
			{'#', 6, "capture media tab"},
			{OF_KEY_DOWN, mv, "to Upload Media"},
			{OF_KEY_RETURN, 200, "open upload screen"},
			{'#', 6, "capture upload ready"},
			{'U', 240, "http upload"},
			{'#', 6, "capture staged"},
			{']', 10, "']' must not reach the experience"},
			{OF_KEY_RETURN, 200, "exit upload screen"},
			{'#', 10, "capture after exit"},
		};
		std::filesystem::create_directories(ofToDataPath(kDir, true));
		return;
	}
	if (import_) {
		// A fake "drive" folder with two real clips; the service lists its sub-folders as drives (same scan/copy code).
		importDir_ = (std::filesystem::temp_directory_path() / ("ecopunk-import-harness-" + std::to_string(::getpid()))).string();
		// An externally set root/state (the supervised chain test shares them with the maintenance process) wins.
		setenv("EXPERIENCE_RUNTIME_IMPORT_ROOT", (importDir_ + "/drives").c_str(), 0);
		setenv("EXPERIENCE_RUNTIME_IMPORT_STATE_DIR", (importDir_ + "/state").c_str(), 0);
		drivesDir_ = std::getenv("EXPERIENCE_RUNTIME_IMPORT_ROOT");
		stateDir_ = std::getenv("EXPERIENCE_RUNTIME_IMPORT_STATE_DIR");
		std::filesystem::create_directories(drivesDir_);
		const int R = OF_KEY_RIGHT, D = OF_KEY_DOWN;
		ops_ = {
			{OF_KEY_F1, 30, "open"},
			{R, mv, "tab 2"}, {R, mv, "tab 3"}, {R, 10, "tab 4 = MEDIA"},
			{'#', 6, "capture no drive"},
			{'D', 150, "insert drive"},                 // creates the folder; the passive watcher notices within its period
			{'#', 6, "capture drive detected"},
			{OF_KEY_RETURN, 90, "open import screen"},
			{'#', 6, "capture drives"},
			{OF_KEY_RETURN, 150, "open the drive"},
			{'#', 6, "capture files"},
			{D, mv, "to file 1"}, {OF_KEY_RETURN, ok, "select file 1"},
			{D, mv, "to file 2"}, {OF_KEY_RETURN, ok, "select file 2"},
			{'#', 6, "capture selected"},
			{D, mv, "to select toggle"}, {D, mv, "to Copy"},
			{OF_KEY_RETURN, 40, "start copy"},
			{'#', 6, "capture copying"},
			{']', 300, "copy finishes; ']' must not reach the experience"},
			{'#', 6, "capture staged"},
			{OF_KEY_RETURN, ok, "process now asks first"},
			{'#', 6, "capture process confirm"},
			{R, mv, "choose PROCESS NOW"}, {OF_KEY_RETURN, ok, "process now (unsupervised)"},
			{'#', 6, "capture process note"},
			{D, mv, "to Eject"}, {D, mv, "to Exit"},
			{OF_KEY_RETURN, 200, "exit import screen"},
			{'#', 10, "capture after exit"},
		};
		std::filesystem::create_directories(ofToDataPath(kDir, true));
		return;
	}
	if (menu_) {
		const int R = OF_KEY_RIGHT;
		ops_ = {
			{R, mv, "focus 1"}, {R, mv, "focus 2"}, {R, mv, "focus 3"}, {R, mv, "focus 4"}, {R, mv, "focus 5"}, {R, mv, "focus 6"}, {R, 12, "focus 7 = MENU"},
			{'#', 6, "capture menu focused"},
			{OF_KEY_RETURN, 30, "open via MENU"},
			{OF_KEY_DOWN, mv, "-> Scene auto-cycle"}, {OF_KEY_RETURN, ok, "toggle Scene auto-cycle ON"},
			{OF_KEY_DOWN, mv, "-> Scene interval"}, {OF_KEY_RETURN, ok, "edit"}, {OF_KEY_RIGHT, mv, "+1"}, {OF_KEY_RIGHT, mv, "+2"},
			{OF_KEY_RETURN, ok, "confirm 300 s"},
			{OF_KEY_UP, mv, "up"}, {OF_KEY_UP, mv, "-> Return to Experience"},
			{'#', 6, "capture return focused"},
			{OF_KEY_RETURN, 40, "return via Return row"},
			{'#', 6, "capture closed"},
			{OF_KEY_F1, 30, "keyboard F1 still opens"},
			{OF_KEY_ESC, 40, "close again"},
		};
		std::filesystem::create_directories(ofToDataPath(kDir, true));
		return;
	}
	ops_ = {
		{OF_KEY_F1, 30, "open"},
		{OF_KEY_DOWN, mv, "-> Scene auto-cycle"}, {OF_KEY_RETURN, ok, "toggle Scene auto-cycle ON"},
		{OF_KEY_DOWN, mv, "-> Scene interval"}, {OF_KEY_RETURN, ok, "edit"}, {OF_KEY_RIGHT, mv, "+1"}, {OF_KEY_RIGHT, mv, "+2"},
		{OF_KEY_RETURN, ok, "confirm 300 s"},
		{OF_KEY_DOWN, mv, "-> Media auto-cycle"}, {OF_KEY_RETURN, ok, "toggle Media auto-cycle OFF"},
		{OF_KEY_DOWN, mv, "-> Media interval"}, {OF_KEY_RETURN, ok, "edit"}, {OF_KEY_LEFT, mv, "-1"}, {OF_KEY_LEFT, mv, "-2"},
		{OF_KEY_RETURN, ok, "confirm 15 s"},
		{OF_KEY_DOWN, mv, "-> Time display"}, {OF_KEY_RETURN, ok, "toggle 12-hour"},
		{OF_KEY_DOWN, mv, "-> Timezone"}, {OF_KEY_RETURN, ok, "edit"}, {OF_KEY_DOWN, mv, "ZONE slot"}, {OF_KEY_RIGHT, mv, "next zone"},
		{'#', 10, "capture editing"},
		{OF_KEY_ESC, 6, "Esc cancels the edit"},
		{OF_KEY_DOWN, mv, "-> Time sync"}, {OF_KEY_DOWN, mv, "-> Set date & time"}, {OF_KEY_RETURN, ok, "edit"}, {OF_KEY_RIGHT, mv, "year +1"},
		{OF_KEY_RETURN, ok, "stage date/time"},
		{OF_KEY_DOWN, mv, "-> Apply clock changes"}, {OF_KEY_RETURN, ok, "OK on Apply (disabled or confirm)"},
		{'#', 10, "capture apply"},
		{']', 10, "']' must not change scene while open"}, {'n', 10, "'n' must not change media while open"},
		{OF_KEY_ESC, 40, "Esc returns to the experience"},
		{'#', 20, "capture closed"},
	};
	std::filesystem::create_directories(ofToDataPath(kDir, true));
}

void SettingsPageHarness::check(const std::string& name, bool passed, const std::string& detail) {
	(passed ? passes_ : failures_)++;
	const std::string l = std::string(passed ? "PASS " : "FAIL ") + name + (detail.empty() ? "" : " — " + detail);
	ofLogNotice("SettingsPageHarness") << l;
	lines_.push_back(l);
}

void SettingsPageHarness::capture(const std::string& name) {
	ofImage img;
	img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
	img.save(std::string(kDir) + "/" + name + ".png");
	lines_.push_back("capture: bin/data/" + std::string(kDir) + "/" + name + ".png");
}

std::string SettingsPageHarness::fileText() const {
	const char* path = std::getenv("EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS");
	if (!path) return std::string();
	std::ifstream in(path);
	std::stringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

// -- =upload: the Media Management flow through the real runtime -----------------------------
void SettingsPageHarness::httpUpload() {
	auto& portal = runtime_.mediaPortalForTesting();
	const auto& st = portal.status();
	const std::string vid = ofToDataPath(std::string(kDir) + "/upload_fixture.mp4", true);
	const std::string mk = "ffmpeg -nostdin -v error -y -f lavfi -i testsrc=size=320x180:rate=24:duration=2 -pix_fmt yuv420p '" + vid + "' 2>/dev/null";
	uploadStarted_ = std::system(mk.c_str()) == 0 && !st.url.empty();
	if (!uploadStarted_) return;
	const std::string tok = st.url.substr(st.url.find("t=") + 2);
	const std::string base = st.url.substr(0, st.url.find("/?t="));
	const std::string cmd = "curl -s -o /dev/null -X POST -H 'X-Portal-Token: " + tok + "' --data-binary @'" + vid + "' '" + base + "/api/upload?name=Harness%20Upload.mp4' &";
	std::system(cmd.c_str());
}

void SettingsPageHarness::checkUploadStep(const std::string& label, const std::string& scene) {
	const auto& page = runtime_.settingsPageForTesting();
	const auto& screen = runtime_.uploadScreenForTesting();
	auto& portal = runtime_.mediaPortalForTesting();
	const auto& st = portal.status();
	if (label == "open") {
		check("F1 opens the Settings page", page.isOpen());
		sceneAtStart_ = scene;
	} else if (label == "tab 4 = MEDIA") {
		check("Right x3 reaches the MEDIA tab", page.tab() == settingspage::Tab::Media);
		check("focus starts on Import Media (the first media action)", page.focusedRow() == settingspage::RowId::ImportMedia);
		check("no portal process before Upload Media is chosen", !portal.running() && !portal.started());
	} else if (label == "to Upload Media") {
		check("Down reaches Upload Media", page.focusedRow() == settingspage::RowId::UploadMedia);
	} else if (label == "open upload screen") {
		check("OK on Upload Media opens the upload screen", screen.isOpen());
		check("the portal process is running", portal.running());
		check("record reached Ready with a verified link and QR", st.state == "Ready" && mediaportal::linkUsable(st), st.state);
		check("link is a LAN-style http address with a session token", st.url.rfind("http://", 0) == 0 && st.url.find("/?t=") != std::string::npos, st.url);
		capture("upload_ready");
	} else if (label == "http upload") {
		check("test upload was sent", uploadStarted_);
		check("record reached Staged (not Ready/Complete)", st.state == "Staged", st.state);
		check("job shows the uploaded name and probe", st.job.mediaName == "Harness Upload.mp4" && st.job.hasProbe && st.job.width == 320, st.job.mediaName);
		capture("upload_staged");
	} else if (label == "']' must not reach the experience") {
		check("keys do not leak under the upload screen", runtime_.sceneManagerForTesting().status().activeSceneId == sceneAtStart_);
		check("upload screen still open", screen.isOpen());
	} else if (label == "exit upload screen") {
		check("Exit closed the upload screen", !screen.isOpen());
		check("the portal process is gone (reaped)", !portal.running() && portal.exited());
		check("the Settings page closed too: normal experience resumes", !page.isOpen());
		check("same scene as before", runtime_.sceneManagerForTesting().status().activeSceneId == sceneAtStart_);
		check("automation resumed", !runtime_.installationForTesting().automationSuspended());
	}
}

// -- =import ------------------------------------------------------------------------------------------
void SettingsPageHarness::makeDrive() {
	const std::string d = drivesDir_ + "/STICK";
	std::filesystem::create_directories(d + "/clips");
	const auto mk = [&](const std::string& src, const std::string& out) {
		const std::string c = "ffmpeg -nostdin -v error -y -f lavfi -i " + src + "=size=320x180:rate=24 -t 2 -pix_fmt yuv420p '" + out + "' 2>/dev/null";
		return std::system(c.c_str()) == 0;
	};
	driveReady_ = mk("testsrc", d + "/Alpha Clip.mp4") && mk("smptebars", d + "/clips/Beta Clip.mov");
	std::ofstream(d + "/notes.txt") << "not a video";
	driveBefore_ = ofToString(std::filesystem::file_size(d + "/Alpha Clip.mp4")) + "/" + ofToString(std::filesystem::file_size(d + "/clips/Beta Clip.mov"));
}

void SettingsPageHarness::checkImportStep(const std::string& label, const std::string& scene) {
	const auto& page = runtime_.settingsPageForTesting();
	const auto& screen = runtime_.importScreenForTesting();
	auto& svc = runtime_.importServiceForTesting();
	const mediaimport::Status& st = runtime_.importStatusForTesting();
	auto rowValue = [&]() { for (const auto& r : page.rows()) if (r.id == settingspage::RowId::ImportMedia) return r.value; return std::string(); };
	if (label == "open") {
		check("F1 opens the Settings page", page.isOpen());
		sceneAtStart_ = scene;
	} else if (label == "tab 4 = MEDIA") {
		check("MEDIA tab, focus on Import Media", page.tab() == settingspage::Tab::Media && page.focusedRow() == settingspage::RowId::ImportMedia);
		check("no drive: row shows no notification", rowValue() == "OPEN IMPORT", rowValue());
		check("no import service before Import Media is chosen", !svc.running() && !svc.started());
	} else if (label == "insert drive") {
		check("test drive created", driveReady_);
		check("passive detection: row says media detected (no screen, no prompt, nothing started)",
			rowValue().find("MEDIA DETECTED: STICK") == 0 && !screen.isOpen() && !svc.started(), rowValue());
		check("the experience was not touched by the insertion", runtime_.sceneManagerForTesting().status().activeSceneId == sceneAtStart_);
	} else if (label == "open import screen") {
		check("OK opens the import screen and starts the service", screen.isOpen() && svc.running());
		check("record is valid and lists the drive", st.valid && st.devices.size() == 1 && st.devices[0].label == "STICK", st.state);
		capture("import_drives");
	} else if (label == "open the drive") {
		check("OK on the drive lists its videos (readme ignored, depth handled)", st.files.size() == 2, ofToString(st.files.size()));
		check("file list carries size and cheap probe info", !st.files.empty() && st.files[0].size > 0 && st.files[0].probe.present && st.files[0].probe.w == 320, st.files.empty() ? "" : st.files[0].name);
		check("nothing selected or copied yet", st.totals.selected == 0 && st.jobs.empty());
		capture("import_files");
	} else if (label == "select file 1") {
		check("OK toggles file 1", st.totals.selected == 1, ofToString(st.totals.selected));
	} else if (label == "select file 2") {
		check("OK toggles file 2; storage totals shown", st.totals.selected == 2 && st.totals.copyBytes > 0 && st.totals.footprintBytes > st.totals.copyBytes && st.totals.enough);
		capture("import_selected");
	} else if (label == "start copy") {
		check("Copy & Import starts the copy", st.state == "Copying" || st.state == "Staged", st.state);
		capture("import_copying");
	} else if (label == "copy finishes; ']' must not reach the experience") {
		check("copy finished: both clips staged and verified", st.state == "Staged" && st.jobs.size() == 2 && st.jobs[0].state == "Staged" && st.jobs[1].state == "Staged", st.state);
		check("SAFE TO REMOVE is announced only now", st.safeOk && st.safeReason.find("verified") != std::string::npos, st.safeReason);
		check("keys do not leak under the import screen", runtime_.sceneManagerForTesting().status().activeSceneId == sceneAtStart_ && screen.isOpen());
		const std::string d = drivesDir_ + "/STICK";
		check("the drive's files are unchanged", driveBefore_ == ofToString(std::filesystem::file_size(d + "/Alpha Clip.mp4")) + "/" + ofToString(std::filesystem::file_size(d + "/clips/Beta Clip.mov")));
		capture("import_staged");
	} else if (label == "process now asks first") {
		check("the cursor moved to Process on its own when the copy finished", screen.phase() == mediaimport::Phase::ConfirmingProcess);
		check("the default choice is NOT NOW (it would stop the experience)", screen.choice() == 0);
	} else if (label == "process now (unsupervised)") {
		check("unsupervised: Process explains what it needs instead of running heavy work beside the scenes",
			st.message.find("supervised launcher") != std::string::npos, st.message);
		check("still open and nothing was processed", screen.isOpen() && st.stagedCount == 2);
		capture("import_process_note");
	} else if (label == "exit import screen") {
		check("Exit closed the import screen and reaped the service", !screen.isOpen() && !svc.running() && svc.exited());
		check("the Settings page closed too: normal experience resumes", !page.isOpen());
		check("same scene as before", runtime_.sceneManagerForTesting().status().activeSceneId == sceneAtStart_);
		check("staged clips are kept for later (durable)", std::filesystem::exists(stateDir_ + "/import/jobs"));
	}
}

void SettingsPageHarness::step(float) {
	if (done_) return;
	runtime_.draw();
	++frame_;
	const auto& inst = runtime_.installationForTesting();
	const auto& page = runtime_.settingsPageForTesting();
	const std::string scene = runtime_.sceneManagerForTesting().status().activeSceneId;

	if (verify_) {
		if (frame_ < 40) return;
		const auto& s = inst.settings();
		check("restart: Scene auto-cycle ON persisted", s.sceneAutoCycle.enabled);
		check("restart: Scene interval 300 s persisted", s.sceneAutoCycle.durationSeconds == 300.0f, ofToString(s.sceneAutoCycle.durationSeconds));
		check("restart: Media auto-cycle OFF persisted", !s.mediaAutoCycle.enabled);
		check("restart: Media interval 15 s persisted", s.mediaAutoCycle.durationSeconds == 15.0f, ofToString(s.mediaAutoCycle.durationSeconds));
		check("restart: 12-hour display persisted", !s.clock24Hour);
		check("restart: page starts closed", !page.isOpen());
		finish();
		return;
	}

	switch (stage_) {
		case 0:
			if (frame_ < 90) return;
			sceneAtStart_ = scene;
			focusSerialAtStart_ = runtime_.lastFocusActivationForTesting().serial;
			check("startup: a production scene is active", !sceneAtStart_.empty(), sceneAtStart_);
			capture("00_experience");
			stage_ = 1; frame_ = 0;
			return;
		case 1: { // scripted keys
			if (op_ >= ops_.size()) { stage_ = 2; frame_ = 0; return; }
			const Op& op = ops_[op_];
			if (frame_ == 1) {
				if (op.key == '#') capture("page_" + ofToString(int(op_)));
				else if (op.key == 'U') httpUpload();
				else if (op.key == 'D') makeDrive();
				else runtime_.keyPressed(op.key);
				if (op.label == "open") {
					// opened on this call: update() has not run yet, so check after the wait
				}
			}
			if (frame_ < op.waitFrames) return;
			if (upload_) { checkUploadStep(op.label, scene); ++op_; frame_ = 0; return; }
			if (import_) { checkImportStep(op.label, scene); ++op_; frame_ = 0; return; }
			// Per-step assertions (state after the wait)
			const std::string focusedHud = runtime_.hudCompositorBridgeForTesting().focus().focused().value_or("");
			if (op.label == "focus 7 = MENU") {
				check("D-pad reaches MENU as the seventh focus stop", focusedHud == "controls.menu", focusedHud);
			} else if (op.label == "open via MENU") {
				check("OK on MENU opens the Settings page", page.isOpen());
				check("opening Settings changed no scene", scene == sceneAtStart_, scene);
				check("MENU activation recorded as Runtime::OpenSettings", runtime_.lastFocusActivationForTesting().command == "Runtime::OpenSettings" && runtime_.lastFocusActivationForTesting().accepted);
				check("page starts on Return to Experience", page.focusedRow() == settingspage::RowId::ReturnTop);
				capture("menu_page_open");
			} else if (op.label == "-> Return to Experience") {
				check("focus is back on the Return row", page.focusedRow() == settingspage::RowId::ReturnTop);
			} else if (op.label == "return via Return row") {
				check("Return to Experience closes the page", !page.isOpen());
				check("HUD focus restored to MENU", focusedHud == "controls.menu", focusedHud);
				check("scene unchanged after closing", scene == sceneAtStart_, scene);
			} else if (op.label == "keyboard F1 still opens") {
				check("keyboard F1 still opens Settings", page.isOpen());
			} else if (op.label == "close again") {
				check("Esc closes it again", !page.isOpen());
			} else if (op.label == "open") {
				check("F1 opens the Settings page", page.isOpen());
				check("scene auto-cycle is suspended while open", inst.automationSuspended());
				check("focus starts on Return to Experience", page.focusedRow() == settingspage::RowId::ReturnTop);
				capture("01_open");
			} else if (op.label == "toggle Scene auto-cycle ON") {
				check("scene auto-cycle ON confirmed", inst.settings().sceneAutoCycle.enabled);
				check("...and written to the settings file immediately", fileText().find("\"enabled\": true") != std::string::npos);
			} else if (op.label == "confirm 300 s") {
				check("scene interval confirmed = 300 s", inst.settings().sceneAutoCycle.durationSeconds == 300.0f, ofToString(inst.settings().sceneAutoCycle.durationSeconds));
			} else if (op.label == "toggle Media auto-cycle OFF") {
				check("media auto-cycle OFF confirmed", !inst.settings().mediaAutoCycle.enabled);
				check("Shared Video timer is off", !runtime_.videoServiceForTesting().automaticAdvanceEnabled());
			} else if (op.label == "confirm 15 s") {
				check("media interval confirmed = 15 s (30 s, two list steps down)", inst.settings().mediaAutoCycle.durationSeconds == 15.0f, ofToString(inst.settings().mediaAutoCycle.durationSeconds));
			} else if (op.label == "toggle 12-hour") {
				check("12-hour display preference confirmed", !inst.settings().clock24Hour);
			} else if (op.label == "next zone") {
				check("timezone is being edited, nothing staged yet", page.editing() && !page.hasStagedChanges());
			} else if (op.label == "Esc cancels the edit") {
				check("Esc cancelled the edit; page still open; nothing staged", page.isOpen() && !page.editing() && !page.hasStagedChanges());
			} else if (op.label == "stage date/time") {
				check("date/time staged (not applied)", page.hasStagedChanges() && page.stagedChange().dateTime.has_value());
			} else if (op.label == "OK on Apply (disabled or confirm)") {
				check("Apply is disabled without platform authorisation (no confirmation started)", !page.confirming() && !page.applyBlockedReason().empty(), page.applyBlockedReason());
			} else if (op.label == "']' must not change scene while open") {
				check("']' did not change the scene", scene == sceneAtStart_, scene);
				check("scene cycle (ON, enabled while the page was open) accumulated nothing", inst.sceneCycleElapsed() < 0.5f, ofToString(inst.sceneCycleElapsed(), 2));
			} else if (op.label == "Esc returns to the experience") {
				check("Esc closed the page without quitting the app", !page.isOpen());
				check("automation resumed", !inst.automationSuspended());
				check("same scene as before the page", scene == sceneAtStart_, scene);
				check("no HUD control was activated by page input", runtime_.lastFocusActivationForTesting().serial == focusSerialAtStart_);
			}
			++op_;
			frame_ = 0;
			return;
		}
		case 2: // paused-vs-running proof, then finish
			if (frame_ < 90) return;
			if (!upload_ && !import_) check("scene cycle counts again after return (fresh period, no catch-up)", inst.sceneCycleElapsed() > 0.5f && inst.sceneCycleElapsed() < 5.0f, ofToString(inst.sceneCycleElapsed(), 2));
			finish();
			return;
	}
}

void SettingsPageHarness::finish() {
	lines_.push_back("RESULT: " + ofToString(passes_) + " passed, " + ofToString(failures_) + " failed");
	ofLogNotice("SettingsPageHarness") << lines_.back();
	std::ofstream out(ofToDataPath(std::string(kDir) + (verify_ ? "/results_verify.txt" : "/results.txt"), true));
	for (const auto& l : lines_) out << l << "\n";
	done_ = true;
	ofExit(failures_ == 0 ? 0 : 1);
}
