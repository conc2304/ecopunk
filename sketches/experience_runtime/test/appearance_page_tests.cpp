// Appearance page model (../src/AppearancePage.h). Pure; no OF.
#include "AppearancePage.h"

#include <iostream>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
void check(bool ok, const char* what, int line) {
	++g_total;
	if (!ok) { ++g_failures; std::cout << "FAIL line " << line << ": " << what << "\n"; }
}
#define CHECK(e) check((e), #e, __LINE__)

using namespace appearance;
using D = Dpad;
using K = Ctl::Kind;

Theme skin(const std::string& id, bool light, bool dark) {
	Theme t; t.id = id; t.label = id; t.presentation = Presentation::Skins; t.light = light; t.dark = dark; t.previewPath = "/nonexistent/" + id + ".png"; return t;
}
Theme minimal(const std::string& group, const std::string& hue) {
	Theme t; t.id = "minimal." + group + "." + hue; t.label = hue; t.presentation = Presentation::Minimal; t.light = group == "light"; t.dark = group == "dark"; return t;
}

Context makeCtx() {
	Context c;
	c.themes = {skin("plywood-marble", true, false), skin("birch-lichen", true, false), skin("neon-noir", false, true)};
	for (const char* h : {"red", "orange", "yellow", "green", "blue", "indigo", "violet", "mono"}) { c.themes.push_back(minimal("light", h)); c.themes.push_back(minimal("dark", h)); }
	c.onScreenId = "neon-noir";
	c.nowMinute = 12 * 60;
	return c;
}
void press(Page& p, D d, int n = 1) { for (int i = 0; i < n; ++i) p.handle(d); }
std::vector<Action> okOn(Page& p) { return p.handle(D::Ok); }
void moveTo(Page& p, K kind, int index = 0) { // bounded D-pad search over the 2-D grid
	for (int guard = 0; guard < 80; ++guard) {
		const auto f = p.focusedControl();
		if (f && f->kind == kind && f->index == index) return;
		press(p, guard % 9 == 8 ? D::Down : D::Right);
	}
}
} // namespace

int main() {
	Context ctx = makeCtx();
	Page p;
	p.open(ctx);
	// Opens on the active presentation and period (on-screen theme is a dark skin).
	CHECK(p.presentation() == Presentation::Skins && p.period() == Period::Dark);
	CHECK(p.themeCount() == 1);
	// On-screen is a distinct flag from keyboard focus; the on-screen tile starts focused.
	{ const auto t = p.tiles(); CHECK(t.size() == 1 && t[0].onScreen && t[0].focused); }
	CHECK(p.onScreenLine().find("neon-noir") != std::string::npos);
	// Filters are independent.
	moveTo(p, K::FilterPeriod); okOn(p);
	CHECK(p.presentation() == Presentation::Skins && p.period() == Period::Light && p.themeCount() == 2);
	{ const auto t = p.tiles(); CHECK(t.size() == 2 && !t[0].onScreen && !t[1].onScreen); }
	moveTo(p, K::FilterType); okOn(p);
	CHECK(p.presentation() == Presentation::Minimal && p.period() == Period::Light && p.themeCount() == 8);
	// Missing preview (minimal themes have none here) still lists with name and is selectable.
	{ const auto t = p.tiles(); CHECK(t.size() == 6 && t[0].theme.previewPath.empty() && !t[0].theme.label.empty()); }
	// Three columns, two rows per page; paging reaches the last theme without stepping every tile.
	{ const auto t = p.tiles(); CHECK(t[2].col == 2 && t[3].col == 0 && t[3].row == 1); }
	CHECK(p.pageCount() == 2 && p.pageIndex() == 0);
	moveTo(p, K::Next); okOn(p);
	CHECK(p.pageIndex() == 1 && p.tiles().size() == 2);
	CHECK(p.focusedControl()->kind == K::Next); // focus stays on the pager
	CHECK(p.controls().end() != std::find_if(p.controls().begin(), p.controls().end(), [](const ControlView& c) { return c.ctl.kind == K::Next && c.disabled; }));
	CHECK(okOn(p).empty() && p.pageIndex() == 1); // last page: Next is a no-op
	moveTo(p, K::Prev); okOn(p);
	CHECK(p.pageIndex() == 0);
	// Open a tile -> detail -> Use now emits the stable id; Esc returns to the gallery on that tile.
	moveTo(p, K::Tile, 1); okOn(p);
	CHECK(p.inDetail() && p.detailTheme() && p.detailTheme()->id == "minimal.light.orange");
	{ const auto a = okOn(p); CHECK(a.size() == 1 && a[0].kind == Action::Kind::UseNow && a[0].themeId == "minimal.light.orange"); }
	p.handle(D::Back);
	CHECK(!p.inDetail() && p.focusedControl()->kind == K::Tile && p.focusedControl()->index == 1);
	// Detail: Back button also returns.
	okOn(p); press(p, D::Right); okOn(p);
	CHECK(!p.inDetail());
	// Resume is disabled unless a manual choice is holding.
	moveTo(p, K::Resume);
	CHECK(okOn(p).empty());
	ctx.held = true; p.setContext(ctx);
	{ const auto a = okOn(p); CHECK(a.size() == 1 && a[0].kind == Action::Kind::ResumeSchedule); }
	CHECK(p.holdLine().find("19:00") != std::string::npos);
	// Summary uses the configured times: change light/dark and the next-change text follows.
	ctx.held = false; ctx.lightStartMinute = 6 * 60 + 30; ctx.darkStartMinute = 21 * 60; ctx.nowMinute = 12 * 60; p.setContext(ctx);
	CHECK(p.nextChangeLine() == "NEXT CHANGE: Dark starts 21:00 (in 9 h 00 min)");
	ctx.nowMinute = 6 * 60 + 29; p.setContext(ctx);
	CHECK(p.nextChangeLine() == "NEXT CHANGE: Light starts 06:30 (in 1 min)");
	// --- schedule editing ---
	ctx = makeCtx(); p.open(ctx);
	moveTo(p, K::LightStart); okOn(p);
	CHECK(p.editing());
	press(p, D::Right, 2); // hour 07 -> 09
	press(p, D::Down); press(p, D::Right, 15); // minute 00 -> 15
	okOn(p);
	CHECK(!p.editing() && p.stagedLightMinute() == 9 * 60 + 15 && p.stagedDarkMinute() == 19 * 60);
	// Save emits both times together.
	moveTo(p, K::Save);
	{ const auto a = okOn(p); CHECK(a.size() == 1 && a[0].kind == Action::Kind::SaveSchedule && a[0].lightMinute == 9 * 60 + 15 && a[0].darkMinute == 19 * 60); }
	// Identical times are rejected with a reason and no action.
	p.open(ctx);
	moveTo(p, K::DarkStart); okOn(p);
	press(p, D::Left, 12); // dark 19:00 -> 07:00 == light
	okOn(p);
	CHECK(p.stagedDarkMinute() == p.stagedLightMinute() && !p.message().empty());
	moveTo(p, K::Save);
	CHECK(okOn(p).empty() && p.saveBlockedReason().find("different") != std::string::npos);
	// Dark spanning midnight is valid; CANCEL abandons an edit.
	p.open(ctx);
	moveTo(p, K::DarkStart); okOn(p); press(p, D::Right, 5); okOn(p); // dark 24h wrap: 19 -> 00
	CHECK(p.stagedDarkMinute() == 0 && HudSkinSchedule::validTimes(p.stagedLightMinute(), p.stagedDarkMinute()));
	p.open(ctx);
	moveTo(p, K::LightStart); okOn(p); press(p, D::Right, 3); press(p, D::Up); okOn(p); // slot CANCEL
	CHECK(!p.editing() && p.stagedLightMinute() == 7 * 60);
	// Esc in the gallery returns to the Settings page (Close); Esc while editing only cancels the edit.
	p.open(ctx);
	{ const auto a = p.handle(D::Back); CHECK(a.size() == 1 && a[0].kind == Action::Kind::Close); }
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
