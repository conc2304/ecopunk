// Experience Settings page v0.1 — page model + SystemClockService (OF-free).

#include "ExperienceSettingsPage.h"
#include "SystemClockService.h"

#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace settingspage;
using systemclock::NtpState;

namespace {

int g_total = 0;
int g_failures = 0;

void check(bool cond, const std::string& what) {
	g_total++;
	if (!cond) {
		g_failures++;
		std::cerr << "FAIL: " << what << "\n";
	}
}

const std::vector<std::string> kZones = {"UTC", "America/Denver", "America/New_York", "Europe/Madrid", "America/Argentina/Buenos_Aires", "Asia/Tokyo"};

Context makeContext(bool writable, NtpState ntp = NtpState::On) {
	Context c;
	c.settings.sceneAutoCycle = {false, 120.0f};
	c.settings.mediaAutoCycle = {true, 30.0f};
	c.persistenceEnabled = true;
	c.clock.local = {2026, 10, 27, 16, 42};
	c.clock.second = 7;
	c.clock.timezone = "America/Denver";
	c.clock.ntp = ntp;
	c.clockWritable = writable;
	c.clockWriteNote = "Platform must authorise clock writes.";
	c.zones = &kZones;
	c.commonZones = 4;
	return c;
}

std::vector<Action> press(Page& p, Dpad d, int times = 1) {
	std::vector<Action> all;
	for (int i = 0; i < times; ++i) {
		auto a = p.handle(d);
		all.insert(all.end(), a.begin(), a.end());
	}
	return all;
}

void gotoRow(Page& p, RowId row) {
	if (!settingspage::isReturnRow(row) && !p.editing()) {
		for (int i = 0; i < settingspage::kTabCount && p.tab() != settingspage::tabOf(row); ++i) p.handle(Dpad::Right); // rows live on tabs
	}
	for (int i = 0; i < kRowCount && p.focusedRow() != row; ++i) p.handle(Dpad::Down);
}

void test_import_media_row() {
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::ImportMedia);
	check(p.tab() == Tab::Media && p.focusedRow() == RowId::ImportMedia, "Import Media is reachable on the MEDIA tab");
	auto acts = p.handle(Dpad::Ok);
	check(acts.size() == 1 && acts[0].kind == Action::Kind::OpenImportMedia, "OK on Import Media requests the import screen");
	check(!p.editing(), "Import Media is an action, not an editor");

	std::string v0, v1;
	for (const auto& r : p.rows()) if (r.id == RowId::ImportMedia) v0 = r.value;
	check(v0 == "OPEN IMPORT", "no drive: plain value, no notification");
	Context c = makeContext(false);
	c.importDrive = "STICK";
	Page d;
	d.open(c);
	gotoRow(d, RowId::ImportMedia);
	for (const auto& r : d.rows()) if (r.id == RowId::ImportMedia) v1 = r.value;
	check(v1.find("MEDIA DETECTED: STICK") == 0 && v1.find("IMPORT AVAILABLE") != std::string::npos, "drive present: passive 'Media detected - Import available' text on the row only");
	check(d.handle(Dpad::Ok).size() == 1, "a detected drive does not auto-start anything; OK is still required");

	Context u = makeContext(false);
	u.importAvailable = false;
	u.importNote = "python3 is not installed on this device.";
	Page x;
	x.open(u);
	gotoRow(x, RowId::ImportMedia);
	bool disabled = false; std::string note;
	for (const auto& r : x.rows()) if (r.id == RowId::ImportMedia) { disabled = r.disabled; note = r.note; }
	check(disabled && note == u.importNote, "unavailable import: row is disabled and says why");
	check(x.handle(Dpad::Ok).empty(), "unavailable import: OK does nothing");
}

void test_upload_media_row() {
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::UploadMedia);
	check(p.tab() == Tab::Media && p.focusedRow() == RowId::UploadMedia, "Upload Media is reachable on the MEDIA tab");
	auto acts = p.handle(Dpad::Ok);
	check(acts.size() == 1 && acts[0].kind == Action::Kind::OpenUploadMedia, "OK on Upload Media requests the upload screen");
	check(!p.editing(), "Upload Media is an action, not an editor");

	Context c = makeContext(false);
	c.uploadAvailable = false;
	c.uploadNote = "python3 is not installed on this device.";
	Page d;
	d.open(c);
	gotoRow(d, RowId::UploadMedia);
	bool disabled = false;
	std::string note;
	for (const auto& r : d.rows()) if (r.id == RowId::UploadMedia) { disabled = r.disabled; note = r.note; }
	check(disabled && note == c.uploadNote, "unavailable portal: row is disabled and says why");
	check(d.handle(Dpad::Ok).empty(), "unavailable portal: OK does nothing");
}

void test_tabs() {
	using settingspage::Tab;
	Page p;
	p.open(makeContext(false));
	check(p.tab() == Tab::Automation, "opens on the AUTOMATION tab");
	auto listed = [&](Page& pg) { std::vector<RowId> v; for (const auto& r : pg.rows()) v.push_back(r.id); return v; };
	auto has = [&](Page& pg, RowId id) { for (auto x : listed(pg)) if (x == id) return true; return false; };
	check(has(p, RowId::SceneAuto) && has(p, RowId::ModeInterval) && has(p, RowId::MediaInterval) && !has(p, RowId::SystemMode) && !has(p, RowId::Timezone),
		"AUTOMATION lists scene/mode/media rows only");
	check(has(p, RowId::ReturnTop) && has(p, RowId::ReturnBottom), "Return rows appear on every tab");
	check(listed(p).size() == 8, "AUTOMATION has 8 rows (2 Return + 6)");

	p.handle(Dpad::Right);
	check(p.tab() == Tab::Display && p.focusedRow() == RowId::SystemMode, "Right -> DISPLAY, focus on its first real row");
	check(has(p, RowId::ClockFormat) && has(p, RowId::ButtonLabels) && has(p, RowId::Brightness) && !has(p, RowId::SceneAuto) && listed(p).size() == 8, "DISPLAY lists its 6 rows (incl. Brightness) + 2 Return");
	p.handle(Dpad::Right);
	check(p.tab() == Tab::DateTime && p.focusedRow() == RowId::Timezone, "Right -> DATE & TIME, focus on Timezone");
	check(has(p, RowId::ApplyClock) && listed(p).size() == 6, "DATE & TIME lists its 4 rows + 2 Return");
	p.handle(Dpad::Right);
	check(p.tab() == Tab::Media && p.focusedRow() == RowId::ImportMedia, "Right -> MEDIA, focus on Import Media (the first media action)");
	check(has(p, RowId::ImportMedia) && has(p, RowId::UploadMedia) && !has(p, RowId::SceneAuto) && listed(p).size() == 4, "MEDIA lists Import Media + Upload Media + 2 Return");
	p.handle(Dpad::Right);
	check(p.tab() == Tab::Keyboard && p.focusedRow() == RowId::ReturnTop, "Right -> KEYBOARD, focus on Return (the tab is read-only)");
	check(listed(p).size() == 2 && has(p, RowId::ReturnTop) && has(p, RowId::ReturnBottom), "KEYBOARD lists only the 2 Return rows");
	p.handle(Dpad::Right);
	check(p.tab() == Tab::Automation, "Right wraps back to AUTOMATION");
	p.handle(Dpad::Left);
	check(p.tab() == Tab::Keyboard, "Left wraps to KEYBOARD");
	p.handle(Dpad::Left);
	check(p.tab() == Tab::Media, "Left -> MEDIA");
	p.handle(Dpad::Left);
	check(p.tab() == Tab::DateTime, "Left -> DATE & TIME");

	// Up/Down never leave the tab: wrap through its rows only.
	std::set<RowId> seen;
	for (int i = 0; i < 20; ++i) { p.handle(Dpad::Down); if (auto f = p.focusedRow()) seen.insert(*f); }
	check(seen.size() == 6 && seen.count(RowId::Timezone) && seen.count(RowId::ReturnTop) && !seen.count(RowId::SceneAuto), "Up/Down stay inside the current tab");

	// Left/Right still adjust values while editing (no tab switch).
	Page q;
	q.open(makeContext(false));
	gotoRow(q, RowId::SceneInterval);
	press(q, Dpad::Ok);
	press(q, Dpad::Right, 2);
	check(q.editing() && q.tab() == Tab::Automation, "while editing, Right adjusts the value and never switches tab");

	// Staged clock edits survive switching tabs.
	Page w;
	w.open(makeContext(true));
	gotoRow(w, RowId::TimeSync);
	press(w, Dpad::Ok);
	press(w, Dpad::Right);
	press(w, Dpad::Ok);
	const bool staged = w.hasStagedChanges();
	for (int i = 0; i < settingspage::kTabCount - 1; ++i) w.handle(Dpad::Right);
	check(staged && w.hasStagedChanges(), "staged clock edits survive tab switches");
}

void test_focus_traversal() {
	Page p;
	p.open(makeContext(false));
	check(p.isOpen() && p.focusedRow() == RowId::ReturnTop, "opens with focus on Return to Experience (first)");
	p.handle(Dpad::Down);
	check(p.focusedRow() == RowId::SceneAuto, "Down moves to the next row");
	p.handle(Dpad::Up);
	p.handle(Dpad::Up);
	check(p.focusedRow() == RowId::ReturnBottom, "Up from the first row wraps to Return (last)");
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::Close, "OK on Return closes");
	Page q;
	q.open(makeContext(false));
	auto b = press(q, Dpad::Back);
	check(b.size() == 1 && b[0].kind == Action::Kind::Close, "Back/Esc closes from the list");
	check(press(q, Dpad::Left).empty() && press(q, Dpad::Right).empty(), "Left/Right do nothing outside editing");
}

void test_toggles_and_intervals() {
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::SceneAuto);
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetSceneAuto && a[0].flag, "OK toggles scene auto-cycle (off -> on) immediately");
	gotoRow(p, RowId::ModeAuto);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetModeAuto && !a[0].flag, "OK toggles mode auto-cycle (default on -> off)");
	gotoRow(p, RowId::ModeInterval);
	press(p, Dpad::Ok);
	press(p, Dpad::Right, 1);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetModeInterval && a[0].seconds == 90.0f, "mode interval steps (60 s + 1 list step = 90 s) and commits");
	gotoRow(p, RowId::MediaAuto);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetMediaAuto && !a[0].flag, "OK toggles media auto-cycle (on -> off)");

	gotoRow(p, RowId::SceneInterval);
	check(press(p, Dpad::Ok).empty() && p.editing(), "OK on an interval enters editing without changing anything");
	check(press(p, Dpad::Right, 2).empty(), "stepping emits no action (nothing persists per D-pad step)");
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetSceneInterval && a[0].seconds == 300.0f && !p.editing(), "confirm commits the stepped value (120 s + 2 list steps = 300 s)");

	gotoRow(p, RowId::MediaInterval);
	press(p, Dpad::Ok);
	press(p, Dpad::Left, 99);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].seconds == 5.0f, "media interval clamps at the 5 s minimum (no wrap)");
	press(p, Dpad::Ok);
	press(p, Dpad::Right, 99);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].seconds == 3600.0f, "media interval clamps at the 3600 s maximum");

	// Cancel paths
	gotoRow(p, RowId::SceneInterval);
	press(p, Dpad::Ok);
	press(p, Dpad::Right);
	press(p, Dpad::Down); // CANCEL slot
	check(p.editing() && press(p, Dpad::Ok).empty() && !p.editing(), "OK on CANCEL abandons the edit with no action");
	press(p, Dpad::Ok);
	press(p, Dpad::Right);
	check(press(p, Dpad::Back).empty() && !p.editing(), "Back/Esc abandons the edit with no action");
	check(p.focusedRow() == RowId::SceneInterval, "focus stays on the row after cancelling (not trapped)");

	for (float s : sceneIntervalSteps()) check(installation::validSceneDuration(s), "scene step valid: " + std::to_string(s));
	for (float s : mediaIntervalSteps()) check(installation::validMediaDuration(s), "media step valid: " + std::to_string(s));
}

void test_clock_staging_and_apply() {
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::Timezone);
	press(p, Dpad::Ok);
	press(p, Dpad::Down); // ZONE slot
	press(p, Dpad::Right);
	press(p, Dpad::Ok);
	check(p.hasStagedChanges() && p.stagedChange().timezone && *p.stagedChange().timezone == "America/New_York", "timezone staged, not applied");
	gotoRow(p, RowId::ApplyClock);
	check(p.applyBlockedReason().find("Requires platform setup") == 0, "Apply is disabled with 'Requires platform setup' when writes are not authorised");
	check(press(p, Dpad::Ok).empty() && !p.confirming(), "OK on a disabled Apply never starts a confirmation");
	bool disabledShown = false;
	for (const auto& r : p.rows()) if (r.id == RowId::ApplyClock) disabledShown = r.disabled && r.value == "(disabled)" && r.note.find("platform") != std::string::npos;
	check(disabledShown, "disabled state is stated in text with the reason");

	Page w;
	w.open(makeContext(true));
	gotoRow(w, RowId::Timezone);
	press(w, Dpad::Ok); press(w, Dpad::Down); press(w, Dpad::Right); press(w, Dpad::Ok);
	gotoRow(w, RowId::ApplyClock);
	check(w.applyBlockedReason().empty(), "Apply enabled when authorised and something is staged");
	press(w, Dpad::Ok);
	check(w.confirming(), "OK on Apply asks for confirmation");
	check(press(w, Dpad::Left).empty() && !w.confirming() && w.hasStagedChanges(), "any other input cancels the confirmation, keeps staging");
	press(w, Dpad::Ok);
	auto a = press(w, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::ApplyClock && a[0].change.timezone && *a[0].change.timezone == "America/New_York", "second OK emits ApplyClock with the staged change");
	check(!w.hasStagedChanges(), "staging cleared after apply");

	// Nothing staged -> blocked with a reason
	Page n;
	n.open(makeContext(true));
	check(n.applyBlockedReason() == "No clock changes staged.", "no staged changes -> Apply blocked");
}

void test_datetime_editor_and_ntp_conflict() {
	Page p;
	Context c = makeContext(true, NtpState::On);
	c.clock.local = {2026, 1, 31, 23, 59};
	p.open(c);
	gotoRow(p, RowId::DateTime);
	press(p, Dpad::Ok);
	press(p, Dpad::Down);        // MONTH
	press(p, Dpad::Right);       // Feb: day must clamp 31 -> 28
	press(p, Dpad::Down);        // DAY
	bool clamped = false;
	for (const auto& r : p.rows()) if (r.id == RowId::DateTime) clamped = r.value.find("2026-[02]") == std::string::npos && r.value.find("-[28]") != std::string::npos;
	check(clamped, "changing the month clamps the day into the new month (31 -> 28)");
	press(p, Dpad::Down); press(p, Dpad::Right);       // HOUR 23 -> 00 (wraps)
	press(p, Dpad::Down); press(p, Dpad::Right);       // MINUTE 59 -> 00 (wraps)
	press(p, Dpad::Ok);
	check(p.hasStagedChanges() && p.stagedChange().dateTime && p.stagedChange().dateTime->month == 2 && p.stagedChange().dateTime->day == 28
		&& p.stagedChange().dateTime->hour == 0 && p.stagedChange().dateTime->minute == 0, "date/time staged with wrapped hour/minute");
	check(p.applyBlockedReason().find("Time sync = MANUAL") != std::string::npos, "manual time + NTP on -> explicit conflict, Apply blocked");

	gotoRow(p, RowId::TimeSync);
	press(p, Dpad::Ok);
	press(p, Dpad::Right); // AUTOMATIC -> MANUAL
	press(p, Dpad::Ok);
	check(p.stagedChange().ntp && !*p.stagedChange().ntp, "NTP staged OFF");
	check(p.applyBlockedReason().empty(), "staging NTP off clears the manual-time conflict");

	check(systemclock::validDateTime({2024, 2, 29, 10, 0}) && !systemclock::validDateTime({2026, 2, 29, 10, 0}) && !systemclock::validDateTime({2026, 13, 1, 0, 0}),
		"date validation (leap years, month range)");
}

void test_clock_format_and_labels() {
	Context c = makeContext(false);
	check(clockLine(c.clock, true) == "2026-10-27  16:42:07", "24-hour clock line");
	check(clockLine(c.clock, false) == "2026-10-27  4:42:07 PM", "12-hour clock line");
	c.clock.local.hour = 0;
	check(clockLine(c.clock, false) == "2026-10-27  12:42:07 AM", "12-hour midnight");
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::ClockFormat);
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetClock24 && !a[0].flag, "OK toggles the 24-hour preference");
}

void test_system_mode_and_minimal_theme() {
	using namespace minimaltheme;
	const ThemeSet themes = ThemeSet::defaults();
	const auto options = modeOptions({"plywood-marble", "dark-moss-experimental"}, themes);
	check(options.size() == 1 + 2 + 7 + 7, "options: auto + 2 skins + 7 light + 7 dark");
	check(options[0].id == "auto" && options[0].group == "AUTOMATIC", "first option is Auto");
	check(options[1].id == "plywood-marble" && options[1].label == "Wood" && options[1].group == "SKINS", "skins follow Auto with friendly labels");
	check(skinLabel("corroded-circuit") == "Circuit", "corroded-circuit has a friendly label");
	check(skinLabel("slime-containment") == "Slime Containment", "slime-containment uses its display name");
	check(options[3].id == "minimal.light.red" && options[3].group == "MINIMAL - LIGHT", "light group follows the skins");
	check(options.back().id == "minimal.dark.violet", "dark group is last");

	check(parseMinimalId("minimal.dark.blue") && parseMinimalId("minimal.dark.blue")->group == Group::Dark, "parse minimal dark id");
	check(!parseMinimalId("plywood-marble") && !parseMinimalId("minimal.") , "skin ids and bare prefixes are not minimal ids");
	check(parseHex("#3E63DD") && *parseHex("#3E63DD") == Rgb{0x3E, 0x63, 0xDD} && !parseHex("blue") && !parseHex("#12345"), "hex parsing");

	// Derived colours: dark group = light text, light group = dark ink; both from one primary.
	const auto dk = resolve(themes, "minimal.dark.blue", 0);
	const auto lt = resolve(themes, "minimal.light.blue", 0);
	check(dk && lt, "resolve both groups");
	check(dk->primary.r + dk->primary.g + dk->primary.b > 380, "dark group: text is light");
	check(lt->primary.r + lt->primary.g + lt->primary.b < 300, "light group: text is dark ink");
	check(dk->background == Rgb{12, 12, 12}, "dark default background is Ink");
	check(lt->background.r > 200 && lt->background.g > 200 && lt->background.b > 200 && !(lt->background == Rgb{255, 255, 255}), "light background is a light grey, not white");
	check(!resolve(themes, "minimal.dark.teal", 0) && !resolve(themes, "auto", 0), "unknown hue / non-minimal id do not resolve");
	check(resolve(themes, "minimal.dark.red", 99)->background == themes.dark.backgrounds.back().color, "background index clamps");

	// Page: System mode row cycles the grouped list and emits the chosen id.
	Context c = makeContext(false);
	c.modeOptions = options;
	c.lightBackgrounds = {"Mist", "Paper"};
	c.darkBackgrounds = {"Ink", "Graphite"};
	Page p;
	p.open(c);
	gotoRow(p, RowId::SystemMode);
	check(p.focusedRow() == RowId::SystemMode, "System mode row is reachable");
	press(p, Dpad::Ok);
	check(p.editing(), "OK edits System mode");
	press(p, Dpad::Right); // auto -> first skin
	press(p, Dpad::Right); // -> second skin
	press(p, Dpad::Right); // -> minimal light red
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetSystemMode && a[0].text == "minimal.light.red", "confirming emits the selected mode id");
	press(p, Dpad::Left);
	Page q;
	q.open(c);
	gotoRow(q, RowId::SystemMode);
	press(q, Dpad::Ok);
	press(q, Dpad::Left); // wraps to the last option
	auto b = press(q, Dpad::Ok);
	check(b.size() == 1 && b[0].text == "minimal.dark.violet", "Left from the first option wraps to the last");

	// Minimal background row: disabled outside minimal modes, edits the active group inside.
	Page r;
	r.open(c);
	gotoRow(r, RowId::MinimalBackground);
	press(r, Dpad::Ok);
	check(!r.editing(), "background row does not edit outside a minimal mode");
	Context m = c;
	m.settings.systemMode = "minimal.dark.green";
	Page t;
	t.open(m);
	gotoRow(t, RowId::MinimalBackground);
	press(t, Dpad::Ok);
	check(t.editing(), "background row edits inside a minimal mode");
	press(t, Dpad::Right);
	auto d = press(t, Dpad::Ok);
	check(d.size() == 1 && d[0].kind == Action::Kind::SetMinimalBackground && d[0].dark && d[0].index == 1, "background edit emits the dark group's preset index");

	// Controller validation + persistence fields.
	installation::Controller ctl;
	installation::Request req;
	req.kind = installation::Request::Kind::SetSystemMode;
	req.text = "minimal.dark.red";
	check(ctl.submit(req).accepted && ctl.settings().systemMode == "minimal.dark.red", "controller accepts a valid mode id");
	req.text = "Bad Mode!";
	check(!ctl.submit(req).accepted && ctl.settings().systemMode == "minimal.dark.red", "controller rejects an invalid mode id");
	installation::Request bg;
	bg.kind = installation::Request::Kind::SetMinimalBackground;
	bg.flag = true;
	bg.steps = 2;
	check(ctl.submit(bg).accepted && ctl.settings().minimalBackgroundDark == 2 && ctl.settings().minimalBackgroundLight == 0, "background index stored per group");
	bg.steps = 99;
	check(!ctl.submit(bg).accepted, "controller rejects an out-of-range background index");
}

void test_button_labels() {
	Context c = makeContext(false);
	Page p;
	p.open(c);
	gotoRow(p, RowId::ButtonLabels);
	check(p.focusedRow() == RowId::ButtonLabels, "Button labels row is reachable");
	press(p, Dpad::Ok);
	check(p.editing(), "OK edits Button labels");
	press(p, Dpad::Right); // text -> icon
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetButtonLabels && a[0].text == "icon", "confirming emits the chosen label mode");
	Context both = c;
	both.settings.buttonLabels = "both";
	Page q;
	q.open(both);
	gotoRow(q, RowId::ButtonLabels);
	press(q, Dpad::Ok);
	press(q, Dpad::Right); // both -> wraps to text
	auto b = press(q, Dpad::Ok);
	check(b.size() == 1 && b[0].text == "text", "options wrap");
	installation::Controller ctl;
	installation::Request r;
	r.kind = installation::Request::Kind::SetButtonLabels;
	r.text = "icon";
	check(ctl.submit(r).accepted && ctl.settings().buttonLabels == "icon", "controller accepts a valid mode");
	r.text = "huge";
	check(!ctl.submit(r).accepted && ctl.settings().buttonLabels == "icon", "controller rejects an unknown mode");
}

void test_performance_profile() {
	Page p;
	p.open(makeContext(false));
	gotoRow(p, RowId::PerformanceProfile);
	check(p.focusedRow() == RowId::PerformanceProfile && p.tab() == Tab::Display, "Performance profile is reachable on the DISPLAY tab");
	auto value = [](Page& pg) { for (const auto& r : pg.rows()) if (r.id == RowId::PerformanceProfile) return r.value; return std::string(); };
	check(value(p) == "DYNAMIC", "defaults to DYNAMIC");
	press(p, Dpad::Ok);
	check(p.editing() && press(p, Dpad::Right).empty(), "stepping the dial emits no action");
	auto a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetPerformanceProfile && a[0].text == "original", "one step right from dynamic is original");
	press(p, Dpad::Ok);
	press(p, Dpad::Right, 3);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].text == "performance", "three steps right from dynamic is performance");
	press(p, Dpad::Ok);
	press(p, Dpad::Left);
	a = press(p, Dpad::Ok);
	check(a.size() == 1 && a[0].text == "performance", "options wrap");
	press(p, Dpad::Ok);
	press(p, Dpad::Left);
	check(press(p, Dpad::Back).empty() && !p.editing(), "Back abandons the dial edit");

	installation::Controller ctl;
	check(ctl.settings().performanceProfile == "dynamic", "controller default is dynamic");
	installation::Request r;
	r.kind = installation::Request::Kind::SetPerformanceProfile;
	for (const char* v : {"original", "balanced", "performance", "dynamic"}) {
		r.text = v;
		check(ctl.submit(r).accepted && ctl.settings().performanceProfile == v && ctl.takeSettingsChanged(), std::string("controller accepts ") + v);
	}
	r.text = "aggressive";
	check(!ctl.submit(r).accepted && ctl.settings().performanceProfile == "dynamic" && !ctl.takeSettingsChanged(), "controller rejects an unknown choice without a write");
	installation::Settings loaded;
	loaded.performanceProfile = "balanced";
	check(ctl.load(loaded).empty() && ctl.settings().performanceProfile == "balanced", "a saved choice survives load()");
	loaded.performanceProfile = "turbo";
	const auto rejected = ctl.load(loaded);
	check(rejected.size() == 1 && rejected[0] == "performanceProfile" && ctl.settings().performanceProfile == "dynamic", "an invalid saved choice falls back to dynamic");
}

void test_clock_service() {
	systemclock::Snapshot s;
	systemclock::SystemClockService::parseTimedatectlShow("Timezone=Europe/Madrid\nNTP=yes\nNTPSynchronized=no\nCanNTP=yes\n", s);
	check(s.timezone == "Europe/Madrid" && s.ntp == NtpState::On && s.ntpSynchronizedKnown && !s.ntpSynchronized, "parse timedatectl show");
	systemclock::SystemClockService::parseTimedatectlShow("Timezone=../../etc/passwd\nNTP=no\n", s);
	check(s.timezone == "Europe/Madrid" && s.ntp == NtpState::Off, "unsafe timezone string rejected, NTP=no parsed");
	check(systemclock::SystemClockService::zoneFromLocaltimeLink("/var/db/timezone/zoneinfo/America/Denver") == "America/Denver", "zone from /etc/localtime link");
	check(systemclock::SystemClockService::zoneFromLocaltimeLink("/etc/localtime-weird").empty(), "no zone from a non-zoneinfo link");

	std::vector<std::vector<std::string>> calls;
	int failOn = -1;
	systemclock::SystemClockService svc([&](const std::vector<std::string>& argv, std::string& out) {
		calls.push_back(argv);
		out = "Failed to set time: Automatic time synchronization is enabled";
		return int(calls.size()) - 1 == failOn ? 1 : 0;
	});
	svc.setWriteEnabledForTesting(false);
	auto r = svc.apply([] { systemclock::ClockChange c; c.timezone = "UTC"; return c; }());
	check(!r.ok && r.message.find("Requires platform setup") == 0 && calls.empty(), "writes refused without authorisation; nothing executed");

	svc.setWriteEnabledForTesting(true);
	systemclock::ClockChange c;
	c.ntp = false;
	c.timezone = "UTC";
	c.dateTime = systemclock::DateTime{2026, 10, 27, 9, 5};
	r = svc.apply(c);
	check(r.ok && calls.size() == 3, "three timedatectl calls");
	check(calls.size() == 3 && calls[0][1] == "--no-ask-password" && calls[0][2] == "set-ntp" && calls[0][3] == "false", "set-ntp first, never prompts");
	check(calls.size() == 3 && calls[1][2] == "set-timezone" && calls[1][3] == "UTC", "then set-timezone");
	check(calls.size() == 3 && calls[2][2] == "set-time" && calls[2][3] == "2026-10-27 09:05:00", "then set-time (after NTP off)");
	check(calls.size() == 3 && calls[0][0] == "/usr/bin/timedatectl", "absolute fixed argv, no shell");

	calls.clear();
	failOn = 0;
	r = svc.apply(c);
	check(!r.ok && r.message.find("FAILED") == 0 && calls.size() == 1, "first failure stops the sequence and is reported as FAILED");
	systemclock::ClockChange bad;
	bad.timezone = "Not/AZone";
	check(!svc.apply(bad).ok, "unknown timezone refused");
	systemclock::ClockChange badTime;
	badTime.dateTime = systemclock::DateTime{2026, 2, 30, 0, 0};
	check(!svc.apply(badTime).ok, "invalid date refused");
}

} // namespace

void test_brightness_row() {
	Page p;
	Context c = makeContext(false);
	c.settings.brightness = 0.63f; // arbitrary intermediate: the admin page shows the exact value
	p.open(c);
	gotoRow(p, RowId::Brightness);
	check(p.tab() == Tab::Display && p.focusedRow() == RowId::Brightness, "Brightness lives on the DISPLAY tab");
	std::string v;
	for (const auto& r : p.rows()) if (r.id == RowId::Brightness) v = r.value;
	check(v == "63%", "admin shows the exact percentage, not the nearest detent");
	press(p, Dpad::Ok);
	check(p.editing(), "OK begins editing");
	auto a = press(p, Dpad::Right);
	check(a.size() == 1 && a[0].kind == Action::Kind::SetBrightness && a[0].value > 0.639f && a[0].value < 0.641f, "Right = +1 %, applied live");
	a = press(p, Dpad::Left, 3);
	check(a.size() == 3 && a.back().value > 0.609f && a.back().value < 0.611f, "held Left emits one action per step (61 % after 3 more... from 64)");
	a = press(p, Dpad::Left, 100);
	check(a.back().value > 0.0999f && a.back().value < 0.1001f, "clamps at 10 %, never reaches 0");
	a = press(p, Dpad::Right, 200);
	check(a.back().value > 0.9999f && a.back().value <= 1.0001f, "clamps at 100 %, no wrap");
	// Esc abandons: restores the value editing began with.
	a = press(p, Dpad::Back);
	check(a.size() == 1 && a[0].value > 0.629f && a[0].value < 0.631f && !p.editing(), "Back restores the original value");
	// OK confirms and leaves the live value.
	press(p, Dpad::Ok); press(p, Dpad::Right, 2);
	a = press(p, Dpad::Ok);
	check(!p.editing() && a.size() == 1 && a[0].value > 0.649f && a[0].value < 0.651f, "OK confirms 65 %");
	// CANCEL slot restores.
	press(p, Dpad::Ok); press(p, Dpad::Left, 5); press(p, Dpad::Down);
	a = press(p, Dpad::Ok);
	check(!p.editing() && a.size() == 1 && a[0].value > 0.629f && a[0].value < 0.631f, "CANCEL slot restores the original value");
}

int main() {
	test_brightness_row();
	test_tabs();
	test_import_media_row();
	test_upload_media_row();
	test_focus_traversal();
	test_toggles_and_intervals();
	test_clock_staging_and_apply();
	test_datetime_editor_and_ntp_conflict();
	test_clock_format_and_labels();
	test_system_mode_and_minimal_theme();
	test_button_labels();
	test_performance_profile();
	test_clock_service();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
