// Media import, runtime side (OF-free): status parsing, the screen model (focus, confirms, exit rules) and the real
// import service (tools/media-import/import_service.py) started, driven through its command queue and stopped.

#include "MediaImportScreen.h"

#include <chrono>
#include <functional>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

using namespace mediaimport;
namespace fs = std::filesystem;

namespace {
int g_total = 0, g_failures = 0;
void check(bool cond, const std::string& what) {
	g_total++;
	if (!cond) { g_failures++; std::cerr << "FAIL: " << what << "\n"; }
}

const char* kBrowse = R"({"schema":1,"phase":"browse","state":"Idle","message":"2 videos on STICK.","device":"dir:STICK",
 "devices":[{"id":"dir:STICK","label":"STICK","fs":"dir","size":0}],
 "files":[{"id":"a.mp4","name":"a.mp4","size":1500000,"selected":true,"probe":{"w":1920,"h":1080,"codec":"h264","dur":12.5}},
          {"id":"clips/b.mov","name":"b.mov","size":2000000,"selected":false,"note":"already staged or installed"},
          {"id":"bad.mp4","name":"bad.mp4","size":10,"selected":false,"probe":{"bad":true}}],
 "totals":{"selected":1,"copyBytes":1500000,"footprintBytes":4500000,"freeBytes":9e10,"enough":true},
 "jobs":[],"batch":{"jobs":0,"bytesTotal":0,"bytesCopied":0},"safeToRemove":{"ok":false,"reason":"Nothing has been copied yet."},"stagedCount":0})";

Status browse() { return parseStatus(kBrowse); }

void test_parse() {
	Status s = browse();
	check(s.valid && s.phase == "browse" && s.state == "Idle" && s.deviceId == "dir:STICK", "parses the record");
	check(s.devices.size() == 1 && s.devices[0].label == "STICK", "devices");
	check(s.files.size() == 3 && s.files[0].selected && !s.files[1].selected, "files and selection");
	check(s.files[0].probe.present && s.files[0].probe.w == 1920 && s.files[0].probe.dur == 12.5 && s.files[0].probe.codec == "h264", "probe info");
	check(s.files[1].note == "already staged or installed" && s.files[2].probe.bad, "notes and unreadable flag");
	check(s.totals.selected == 1 && s.totals.copyBytes == 1500000 && s.totals.footprintBytes == 4500000 && s.totals.enough, "storage totals");
	check(!s.safeOk && s.safeReason == "Nothing has been copied yet.", "safe-to-remove starts false");
	check(!parseStatus("{not json").valid && !parseStatus("{}").valid && !parseStatus(R"({"state":"x"})").valid, "garbage and portal-style records are not an import record");
	Status j = parseStatus(R"({"phase":"process","state":"Processing","jobs":[{"id":"job-1","state":"Processing","name":"a.mp4","size":10,"stage":{"label":"Tuning","index":5,"count":7}},
		{"id":"job-2","state":"Failed","name":"b.mp4","error":"boom"}]})");
	check(j.valid && j.jobs.size() == 2 && j.jobs[0].stage.present && j.jobs[0].stage.index == 5 && j.jobs[1].error == "boom", "job rows with stage");
	check(busy(j) && failedJobs(j), "busy and failed detection");
}

void test_items_and_focus() {
	Status s = browse();
	auto it = Model::items(s);
	check(it.size() == 1 + 3 + 1 + 1 + 1 && it[0].kind == Item::Kind::Device && it[1].kind == Item::Kind::File && it.back().kind == Item::Kind::Exit, "browse list: device, files, select toggle, copy, exit");
	check(it[5].kind == Item::Kind::Copy && it[5].enabled, "Copy enabled with a selection and room");
	s.totals.selected = 0;
	check(!Model::items(s)[5].enabled, "Copy disabled with nothing selected");
	s.totals.selected = 1; s.totals.enough = false;
	check(!Model::items(s)[5].enabled, "Copy disabled when there is not enough space");
	Status none; none.valid = true; none.phase = "browse"; none.state = "Idle";
	auto e = Model::items(none);
	check(e.size() == 1 && e[0].kind == Item::Kind::Exit, "no drive: only Exit (never a fake action)");
	Status copying = browse(); copying.state = "Copying";
	auto c = Model::items(copying);
	check(c.size() == 1 && c[0].kind == Item::Kind::Cancel, "while copying: only Cancel");
}

void test_model_actions() {
	Model m; m.open();
	Status s = browse();
	m.sync(s);
	check(m.handle(DpadInput::Ok, s).json == "{\"cmd\":\"open\",\"device\":\"dir:STICK\"}", "OK on a drive opens it");
	m.handle(DpadInput::Down, s);
	check(m.handle(DpadInput::Ok, s).json == "{\"cmd\":\"toggle\",\"file\":\"a.mp4\"}", "OK on a file toggles it");
	m.handle(DpadInput::Down, s); m.handle(DpadInput::Down, s); m.handle(DpadInput::Down, s);
	check(m.handle(DpadInput::Ok, s).json == "{\"cmd\":\"select_all\"}", "select toggle: select all");
	for (auto& f : s.files) f.selected = true;
	check(m.handle(DpadInput::Ok, s).json == "{\"cmd\":\"select_none\"}", "select toggle flips to select none when all are chosen");
	m.handle(DpadInput::Down, s);
	check(m.handle(DpadInput::Ok, s).json == "{\"cmd\":\"copy\"}", "Copy & Import sends copy");
	m.handle(DpadInput::Down, s);   // Exit
	auto a = m.handle(DpadInput::Ok, s);
	check(a.kind == Action::Kind::Exit && m.phase() == Phase::Closing, "idle EXIT closes straight away (nothing to lose)");

	Model b; b.open();
	auto back = b.handle(DpadInput::Back, s);
	check(back.kind == Action::Kind::Exit, "Back exits when idle");
	check(q("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"", "ids are JSON-escaped in commands");
}

void test_exit_while_busy_asks_first() {
	Status copying = browse(); copying.state = "Copying";
	Model m; m.open(); m.sync(copying);
	check(m.handle(DpadInput::Back, copying).kind == Action::Kind::None && m.phase() == Phase::Confirming && m.choice() == 0, "Back while copying asks; default is STAY");
	check(m.handle(DpadInput::Ok, copying).kind == Action::Kind::None && m.phase() == Phase::Normal, "OK on STAY keeps going");
	m.handle(DpadInput::Back, copying);
	m.handle(DpadInput::Right, copying);
	auto a = m.handle(DpadInput::Ok, copying);
	check(a.kind == Action::Kind::CancelExit && m.phase() == Phase::Closing, "CANCEL & DISCARD cancels and exits");
	Model c; c.open();
	c.handle(DpadInput::Ok, copying);   // the Cancel button
	check(c.phase() == Phase::Confirming && c.choice() == 1, "Cancel button always confirms");
	Status idle = browse();
	c.sync(idle);
	check(c.phase() == Phase::Normal, "the dialog disappears when the work finishes meanwhile");
}

void test_process_confirm_and_cursor_move() {
	Model m; m.open();
	Status copying = browse(); copying.state = "Copying";
	m.sync(copying);
	Status staged = browse();
	staged.state = "Staged"; staged.stagedCount = 2; staged.safeOk = true; staged.safeReason = "verified";
	m.sync(staged);
	auto it = Model::items(staged);
	check(it[size_t(m.focus())].kind == Item::Kind::ProcessNow, "when the copy finishes the cursor lands on Process");
	check(m.handle(DpadInput::Ok, staged).kind == Action::Kind::None && m.phase() == Phase::ConfirmingProcess && m.choice() == 0, "Process always asks; default is NOT NOW");
	check(m.handle(DpadInput::Ok, staged).kind == Action::Kind::None && m.phase() == Phase::Normal, "OK on NOT NOW does nothing");
	m.handle(DpadInput::Ok, staged);
	m.handle(DpadInput::Right, staged);
	check(m.handle(DpadInput::Ok, staged).kind == Action::Kind::ProcessNow, "PROCESS NOW is the only way to stop the experience");
	Model fresh; fresh.open();
	fresh.sync(browse());
	check(fresh.focus() == 0, "the cursor is not moved on first sight of a record");
}

void test_process_phase() {
	Status p = parseStatus(R"({"phase":"process","state":"Done","jobs":[{"id":"job-1","state":"Installed","name":"a.mp4"},{"id":"job-2","state":"Failed","name":"b.mp4","error":"x"}]})");
	auto it = Model::items(p);
	check(it.size() == 2 && it[0].kind == Item::Kind::Retry && it[0].id == "job-2" && it[1].kind == Item::Kind::Exit, "maintenance: retry for failed jobs, then Exit");
	Model m; m.open();
	Status proc = p; proc.state = "Processing";
	m.sync(proc); m.sync(p);
	check(m.handle(DpadInput::Ok, p).json == "{\"cmd\":\"retry\",\"job\":\"job-2\"}", "after processing the cursor is on Retry");
}

// ---- the real service ----------------------------------------------------------------------------------
std::string script() { return "../../../tools/media-import/import_service.py"; }

bool waitFor(mediaportal::Session& s, const std::string& what, const std::function<bool(const Status&)>& pred, int ms = 30000) {
	for (int t = 0; t < ms; t += 50) {
		s.update();
		Status st = parseStatus(s.raw());
		if (st.valid && pred(st)) return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	std::cerr << "timed out waiting for " << what << " (last: " << s.raw().substr(0, 200) << ")\n";
	return false;
}

void test_live_service() {
	const std::string root = (fs::temp_directory_path() / ("import-cpp-test-" + std::to_string(::getpid()))).string();
	fs::remove_all(root);
	fs::create_directories(root + "/drives/STICK");
	const std::string clip = root + "/drives/STICK/c.mp4";
	if (std::system(("ffmpeg -nostdin -v error -y -f lavfi -i testsrc=size=160x90:rate=24 -t 1 -pix_fmt yuv420p " + clip + " 2>/dev/null").c_str()) != 0) {
		std::cerr << "ffmpeg unavailable; live service test skipped\n";
		return;
	}
	mediaportal::Session s;
	mediaportal::Config cfg;
	cfg.script = script();
	cfg.stateDir = root + "/state";
	cfg.port = -1;
	cfg.extra = "--mode browse --source-dir " + root + "/drives --refresh-seconds 0.2 --close-grace 0.1";
	std::string err;
	check(s.start(cfg, err), "service starts: " + err);
	check(waitFor(s, "drive", [](const Status& st) { return st.phase == "browse" && st.devices.size() == 1; }), "lists the drive");
	check(s.commandJson("{\"cmd\":\"open\",\"device\":\"dir:STICK\"}"), "command queue accepts open");
	check(waitFor(s, "files", [](const Status& st) { return st.files.size() == 1; }), "lists the clip");
	s.commandJson("{\"cmd\":\"select_all\"}");
	s.commandJson("{\"cmd\":\"copy\"}");     // two commands back to back are applied in order
	check(waitFor(s, "staged", [](const Status& st) { return st.state == "Staged" && st.safeOk; }), "copied, verified, safe to remove");
	Status st = parseStatus(s.raw());
	check(st.jobs.size() == 1 && st.jobs[0].state == "Staged" && st.stagedCount == 1, "one staged job");
	s.commandJson("{\"cmd\":\"exit\"}");
	for (int t = 0; t < 10000 && s.running(); t += 50) std::this_thread::sleep_for(std::chrono::milliseconds(50));
	check(!s.running() && s.exited() && s.exitCode() == 0, "service exits cleanly (0) on exit");
	check(!fs::exists(root + "/state/import.lock"), "lock removed");
	check(fs::exists(clip), "the drive's file is untouched");
	fs::remove_all(root);
}
} // namespace

int main() {
	test_parse();
	test_items_and_focus();
	test_model_actions();
	test_exit_while_busy_asks_first();
	test_process_confirm_and_cursor_move();
	test_process_phase();
	test_live_service();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
