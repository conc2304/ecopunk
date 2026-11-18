// Media upload portal, runtime side (OF-free): status parsing, the upload-screen model, and the real
// portal process (tools/media-portal/portal_server.py) started, driven and stopped through Session.

#include "MediaPortalSession.h"
#include "MediaUploadScreen.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

using namespace mediaportal;

namespace {

int g_total = 0, g_failures = 0;
void check(bool cond, const std::string& what) {
	g_total++;
	if (!cond) { g_failures++; std::cerr << "FAIL: " << what << "\n"; }
}

std::string script() {
	if (const char* e = std::getenv("PORTAL_SCRIPT")) return e;
	return "../../../tools/media-portal/portal_server.py";
}

Status status(const std::string& state, bool withJob = false) {
	Status s;
	s.valid = true;
	s.state = state;
	if (withJob) { s.job.present = true; s.job.mediaName = "a.mp4"; }
	return s;
}

void test_parse() {
	const std::string good = R"({"schema":1,"state":"Uploading","message":"Receiving aé.mp4...","url":"http://10.0.0.5:8765/?t=abc",
		"qr":["101","010","101"],"error":null,"recoveryHint":null,
		"job":{"id":"job-1","mediaName":"a.mp4","bytesReceived":5242880,"bytesTotal":10485760,"stage":"upload","stageLabel":"Uploading",
		"stageIndex":1,"stageCount":2,"progress":0.5}})";
	Status s = parseStatus(good);
	check(s.valid && s.state == "Uploading", "parses a status record");
	check(s.url == "http://10.0.0.5:8765/?t=abc" && s.qr.size() == 3 && s.qr[0] == "101", "url and QR rows");
	check(s.job.present && s.job.mediaName == "a.mp4" && s.job.bytesReceived == 5242880 && s.job.bytesTotal == 10485760, "job bytes");
	check(s.job.progress && *s.job.progress == 0.5 && s.job.stageIndex == 1 && s.job.stageCount == 2, "job progress and step N of M");
	check(s.message.find("\xC3\xA9") != std::string::npos, "unicode escapes decode to UTF-8");

	Status ind = parseStatus(R"({"state":"Preparing","message":"x","job":{"mediaName":"a.mp4","stageLabel":"Checking video","progress":null,"stageIndex":2,"stageCount":2}})");
	check(ind.valid && ind.job.present && !ind.job.progress, "null progress stays indeterminate (no invented percentage)");

	Status probe = parseStatus(R"({"state":"Staged","job":{"mediaName":"a.mp4","probe":{"codec":"h264","width":640,"height":360,"durationSec":3.5}}})");
	check(probe.job.hasProbe && probe.job.width == 640 && probe.job.height == 360 && probe.job.codec == "h264", "probe summary");

	check(!parseStatus("").valid, "empty text is invalid");
	check(!parseStatus("{\"state\":\"Ready\",\"qr\":[").valid, "a torn (truncated) read is invalid, never a half record");
	check(!parseStatus("{\"message\":\"no state\"}").valid, "a record without a state is invalid");
	check(!parseStatus("[1,2,3]").valid, "a non-object is invalid");
	check(!parseStatus(std::string(R"({"state":"Ready"})") + "garbage").valid, "trailing garbage is invalid");
	std::string deep = "{\"state\":\"Ready\",\"x\":" + std::string(40, '[') + std::string(40, ']') + "}";
	check(!parseStatus(deep).valid, "absurd nesting is rejected, not recursed into");
}

void test_link_rules() {
	Status ready = parseStatus(R"({"state":"Ready","url":"http://1.2.3.4:8765/?t=x","qr":["1"]})");
	check(linkUsable(ready), "Ready with url + QR shows the link");
	for (const char* st : {"Starting", "Recovering", "Error", "Closed"}) {
		Status s = ready;
		s.state = st;
		check(!linkUsable(s), std::string("no link/QR in state ") + st);
	}
	Status noQr = ready;
	noQr.qr.clear();
	check(!linkUsable(noQr), "no QR matrix -> no link shown");
	check(isBusyState("Uploading") && isBusyState("Preparing") && isBusyState("Cancelling") && !isBusyState("Staged") && !isBusyState("Ready") && !isBusyState("Error"),
		"busy states");
}

void test_screen_model() {
	using uploadscreen::Action;
	using uploadscreen::Model;
	using uploadscreen::Phase;
	Model m;
	m.open();
	check(m.isOpen() && m.phase() == Phase::Normal, "opens in Normal");

	// idle: OK closes straight away
	check(m.handle(DpadInput::Ok, status("Ready")).kind == Action::Kind::CloseSession && m.phase() == Phase::Closing, "idle OK -> close session");
	check(m.handle(DpadInput::Ok, status("Ready")).kind == Action::Kind::None, "input is ignored while closing");

	// busy: dialog, default KEEP; Back keeps
	Model b;
	b.open();
	check(b.handle(DpadInput::Ok, status("Uploading", true)).kind == Action::Kind::None && b.phase() == Phase::Confirming && b.choice() == 0,
		"busy OK -> confirm dialog, default choice is the safe one (keep)");
	check(b.handle(DpadInput::Ok, status("Uploading", true)).kind == Action::Kind::None && b.phase() == Phase::Normal, "OK on KEEP dismisses the dialog and changes nothing");
	b.handle(DpadInput::Back, status("Preparing", true));
	check(b.phase() == Phase::Confirming, "Back also opens the dialog while busy");
	b.handle(DpadInput::Back, status("Preparing", true));
	check(b.phase() == Phase::Normal, "Back inside the dialog = keep processing");
	b.handle(DpadInput::Back, status("Preparing", true));
	b.handle(DpadInput::Right, status("Preparing", true));
	check(b.choice() == 1, "Right moves to CANCEL & DISCARD");
	check(b.handle(DpadInput::Ok, status("Preparing", true)).kind == Action::Kind::CancelAndClose && b.phase() == Phase::Closing, "OK on CANCEL & DISCARD -> cancel and close");

	// the job finishing while the dialog is open removes the dialog (no stale choice on a finished job)
	Model c;
	c.open();
	c.handle(DpadInput::Ok, status("Uploading", true));
	c.sync(status("Staged", true));
	check(c.phase() == Phase::Normal, "dialog disappears when the job is no longer busy");
	check(c.handle(DpadInput::Ok, status("Staged", true)).kind == Action::Kind::CloseSession, "completed job: exit closes without asking");

	check(Model::headline(status("Ready"), true, true) == "Ready", "headline mirrors the record");
	check(Model::headline(status("Uploading"), false, true) == "Error", "portal process gone without saying Closed -> headline Error (never a frozen 'Uploading')");
	check(Model::headline(status("Closed"), false, true) == "Closed", "a clean close is not an error");
	check(Model::headline(Status(), false, false) == "Starting", "before the first record: Starting");
}

bool waitFor(Session& s, const std::string& state, int ms = 15000) {
	for (int t = 0; t < ms; t += 50) {
		s.update();
		if (s.status().valid && s.status().state == state) return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	return false;
}

void test_live_session() {
	namespace fs = std::filesystem;
	if (!fs::exists(script())) { std::cerr << "SKIP live session: " << script() << " not found\n"; return; }
	const std::string dir = fs::temp_directory_path().string() + "/portal-session-test-" + std::to_string(::getpid());
	fs::remove_all(dir);
	Config cfg;
	cfg.script = script();
	cfg.stateDir = dir;
	cfg.port = 0;
	cfg.hostIp = "127.0.0.1";
	cfg.bind = "127.0.0.1";
	cfg.extra = "--close-grace 0.3";

	Session s;
	std::string err;
	check(s.start(cfg, err), "portal process starts: " + err);
	check(!s.start(cfg, err) && !err.empty(), "a second start while running is refused");
	check(waitFor(s, "Ready"), "record reaches Ready");
	check(linkUsable(s.status()) && s.status().url.rfind("http://127.0.0.1:", 0) == 0, "Ready record carries a usable link");
	check(s.running(), "process is running");

	// Upload through the real HTTP endpoint with curl, then watch the record the screen would show.
	const std::string vid = dir + "/t.mp4";
	const std::string mk = "ffmpeg -nostdin -v error -y -f lavfi -i testsrc=size=160x90:rate=24:duration=1 -pix_fmt yuv420p " + vid + " 2>/dev/null";
	if (std::system(mk.c_str()) == 0) {
		const std::string url = s.status().url;
		const std::string tok = url.substr(url.find("t=") + 2);
		const std::string base = url.substr(0, url.find("/?t="));
		const std::string cmd = "curl -s -o /dev/null -X POST -H 'X-Portal-Token: " + tok + "' --data-binary @" + vid + " '" + base + "/api/upload?name=t.mp4'";
		check(std::system(cmd.c_str()) == 0, "upload accepted over HTTP");
		check(waitFor(s, "Staged"), "record reaches Staged");
		check(s.status().job.present && s.status().job.hasProbe && s.status().job.width == 160, "Staged record carries the probe result");
		check(s.status().state != "Ready" && s.status().state != "Complete", "never claims the clip is installed");
	}

	check(s.command("close"), "command channel accepts close");
	for (int t = 0; t < 10000 && s.running(); t += 50) std::this_thread::sleep_for(std::chrono::milliseconds(50));
	check(!s.running() && s.exited() && s.exitCode() == 0, "portal exits cleanly (code 0) on close");
	check(!fs::exists(dir + "/portal.lock"), "lock file removed");

	// stop() on a live portal always reaps it
	Session s2;
	cfg.stateDir = dir + "-b";
	fs::remove_all(cfg.stateDir);
	check(s2.start(cfg, err) && waitFor(s2, "Ready"), "second portal starts");
	s2.stop();
	check(!s2.running() && !fs::exists(cfg.stateDir + "/portal.lock"), "stop() terminates, reaps and leaves no lock");

	// a missing interpreter is a reported error, not a hang or crash
	Session s3;
	Config bad = cfg;
	bad.stateDir = dir + "-c";
	bad.python = "/nonexistent/python3";
	check(!s3.start(bad, err) && !err.empty(), "missing interpreter is reported");

	fs::remove_all(dir);
	fs::remove_all(dir + "-b");
	fs::remove_all(dir + "-c");
}

} // namespace

int main() {
	test_parse();
	test_link_rules();
	test_screen_model();
	test_live_session();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
