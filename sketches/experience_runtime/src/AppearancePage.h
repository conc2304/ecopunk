#pragma once

// ============================================================================
// AppearancePage.h — Admin > Appearance: the theme gallery page MODEL (OF-free,
// header-only, covered by test/appearance_page_tests.cpp). ExperienceRuntime
// owns the one instance; AppearancePageView only draws what it exposes.
//
// Layout (one 2-D focus grid, five-way D-pad / keyboard arrows + Enter + Esc):
//   row 0   << Return | Type: SKINS/MINIMAL | Mode: LIGHT/DARK | Resume schedule
//   row 1   Light starts HH:MM | Dark starts HH:MM | Save schedule
//   rows    the gallery: 3 columns x 2 rows per page (6 themes), filtered by Type + Mode
//   last    < Prev page | Next page >      (so the last theme never needs N steps)
// Up/Down change row (keeping the column where the row is long enough), Left/Right
// move within a row. Disabled controls stay focusable so their reason can be read.
//
// A tile is a theme with a STABLE id (skin package id, or "minimal.<light|dark>.<hue>"):
// OK opens a larger preview with "Use now" and "Back". Keyboard focus (a bright
// outline) is deliberately distinct from the theme that is ON SCREEN (a text badge).
//
// The page owns no settings, clock or persistence: it returns Actions that
// ExperienceRuntime performs through the installation controller, and the one
// schedule calculation (HudSkinSchedule) supplies the summary and next-change text.
// ============================================================================

#include "DpadInput.h"
#include "HudSkinSchedule.h"
#include "ThemeRotation.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace appearance {

using Dpad = DpadInput;

enum class Presentation { Skins, Minimal };
enum class Period { Light, Dark }; // Light == HudSkinSchedule::Period::Day

// Offered interval-shuffle steps, in cycling order (0 = off, the default).
inline const std::vector<int>& shuffleSteps() { static const std::vector<int> v = {0, 15, 30, 60, 120, 240}; return v; }
inline int nextShuffleStep(int current) {
	const auto& v = shuffleSteps();
	for (size_t i = 0; i < v.size(); ++i) if (v[i] == current) return v[(i + 1) % v.size()];
	return v.front();
}
inline std::string shuffleText(int minutes) {
	if (minutes <= 0) return "OFF";
	char b[24];
	if (minutes % 60 == 0) std::snprintf(b, sizeof(b), "%d h", minutes / 60); else std::snprintf(b, sizeof(b), "%d min", minutes);
	return b;
}
constexpr int kColumns = 3;
constexpr int kTileRows = 2;
constexpr int kPageSize = kColumns * kTileRows;

inline const char* presentationName(Presentation p) { return p == Presentation::Skins ? "SKINS" : "MINIMAL"; }
inline const char* periodName(Period p) { return p == Period::Light ? "LIGHT" : "DARK"; }
// Stable collection numbering shared with ThemeRotation / installation settings:
// 0 Skins-Light, 1 Skins-Dark, 2 Minimal-Light, 3 Minimal-Dark.
inline int collectionIndex(Presentation p, Period q) { return (p == Presentation::Skins ? 0 : 2) + (q == Period::Light ? 0 : 1); }
inline const char* collectionName(int c) {
	static const char* n[] = {"Skins-Light", "Skins-Dark", "Minimal-Light", "Minimal-Dark"};
	return n[c < 0 || c > 3 ? 0 : c];
}
inline Period toPeriod(HudSkinSchedule::Period p) { return p == HudSkinSchedule::Period::Day ? Period::Light : Period::Dark; }

struct Theme {
	std::string id;    // stable: skin package id, or "minimal.<light|dark>.<hue>"
	std::string label;
	Presentation presentation = Presentation::Skins;
	bool light = false; // eligible in the Light collection
	bool dark = false;  // eligible in the Dark collection
	std::string previewPath; // thumbnail PNG ("" or missing file => fallback tile: name only)
	std::string largePath;   // larger preview shown in the detail view
};

struct Context {
	std::vector<Theme> themes;           // the installed inventory
	std::string onScreenId;              // "" when no inventory theme is showing (plain wireframe)
	Presentation presentation = Presentation::Skins; // the active presentation (used when onScreenId is empty)
	int nowMinute = 0;                   // installation-local minute of day
	int lightStartMinute = HudSkinSchedule::kDefaultDayStartMinute;  // saved schedule
	int darkStartMinute = HudSkinSchedule::kDefaultNightStartMinute;
	std::vector<std::string> collections[4]; // rotation members by theme id (see collectionIndex)
	int shuffleMinutes = 0;              // interval shuffle: 0 = off
	int nextShuffleMinutes = -1;         // minutes to the next interval pick inside this period; -1 = none (off, held, or the changeover comes first)
	bool held = false;                   // a manual choice is holding until the next changeover
	std::string status;                  // last runtime outcome ("Applied ...", "REJECTED (...)")
	bool statusFailed = false;
};

struct Action {
	enum class Kind { Close, UseNow, ResumeSchedule, SaveSchedule, ToggleRotation, SetShuffle };
	Kind kind = Kind::Close;
	std::string themeId; // UseNow / ToggleRotation
	int collection = 0;  // ToggleRotation: collectionIndex()
	bool include = false; // ToggleRotation: true = add to the collection, false = remove
	int minutes = 0;      // SetShuffle: 0 = off
	int lightMinute = 0; // SaveSchedule
	int darkMinute = 0;
};

struct Ctl {
	enum class Kind { Return, FilterType, FilterPeriod, Resume, Shuffle, LightStart, DarkStart, Save, Tile, Prev, Next, UseNow, Rotation, Back };
	Kind kind = Kind::Return;
	int index = 0; // Tile: index within the filtered list
	bool operator==(const Ctl& o) const { return kind == o.kind && index == o.index; }
};

struct ControlView {
	Ctl ctl;
	std::string label;
	std::string value;
	bool focused = false;
	bool editing = false;
	bool disabled = false;
};

struct TileView {
	Theme theme;
	int index = 0;     // within the filtered list
	int col = 0, row = 0; // position on the page
	bool focused = false;
	bool onScreen = false;
	bool member = false; // in the rotation of the collection being browsed; independent of focus and onScreen
};

inline std::string clockText(int minute) { return HudSkinSchedule::formatClock(minute); }

class Page {
public:
	bool isOpen() const { return open_; }
	bool inDetail() const { return detail_; }
	bool editing() const { return editing_; }
	const Context& context() const { return ctx_; }

	void open(const Context& c) {
		ctx_ = c;
		open_ = true;
		editing_ = false;
		detail_ = false;
		message_.clear();
		dirty_ = false;
		lightMin_ = c.lightStartMinute;
		darkMin_ = c.darkStartMinute;
		// Land on the active presentation and period, on the page holding the theme that is on screen.
		presentation_ = c.presentation;
		period_ = scheduleNow() ;
		page_ = 0;
		row_ = 2;
		col_ = 0;
		if (const Theme* t = find(c.onScreenId)) {
			presentation_ = t->presentation;
			if (t->light != t->dark) period_ = t->light ? Period::Light : Period::Dark;
			else if (!t->light) period_ = scheduleNow();
			const auto list = filtered();
			for (size_t i = 0; i < list.size(); ++i) {
				if (list[i]->id == t->id) { page_ = int(i) / kPageSize; focusTile(int(i)); break; }
			}
		}
		clampFocus();
	}
	void close() { open_ = false; editing_ = false; detail_ = false; }

	void setContext(const Context& c) {
		ctx_ = c;
		if (!dirty_ && !editing_) { lightMin_ = c.lightStartMinute; darkMin_ = c.darkStartMinute; }
		if (open_) clampFocus();
	}

	Presentation presentation() const { return presentation_; }
	Period period() const { return period_; }
	int pageIndex() const { return page_; }
	int pageCount() const { return std::max(1, (int(filtered().size()) + kPageSize - 1) / kPageSize); }
	int themeCount() const { return int(filtered().size()); }
	int stagedLightMinute() const { return lightMin_; }
	int stagedDarkMinute() const { return darkMin_; }
	const std::string& message() const { return message_; }
	int currentCollection() const { return collectionIndex(presentation_, period_); }
	bool isMember(const std::string& id) const { return rotation::contains(ctx_.collections[currentCollection()], id); }
	// How many themes of the browsed collection are in its rotation (installed members only).
	int rotationCount() const { int n = 0; for (const Theme* t : filtered()) if (isMember(t->id)) ++n; return n; }
	// Why the rotation action cannot remove the focused theme ("" when it can / when adding).
	std::string rotationBlockedReason() const {
		const auto t = detailTheme();
		if (!t || !isMember(t->id)) return std::string();
		return rotationCount() <= 1 ? "At least one theme must stay in the rotation." : std::string();
	}
	std::string rotationLabel() const {
		const auto t = detailTheme();
		const char* p = period_ == Period::Light ? "Light" : "Dark";
		return t && isMember(t->id) ? std::string("Remove from ") + p + " rotation" : std::string("Include in ") + p + " rotation";
	}

	// -- summary (uses the one schedule calculation) -------------------------------------------
	HudSkinSchedule schedule() const {
		HudSkinSchedule s;
		s.dayStartMinute = ctx_.lightStartMinute;
		s.nightStartMinute = ctx_.darkStartMinute;
		return s;
	}
	Period scheduleNow() const { return toPeriod(schedule().periodAt(ctx_.nowMinute)); }
	std::string onScreenLine() const {
		if (const Theme* t = find(ctx_.onScreenId)) {
			return "ON SCREEN: " + t->label + "  (" + presentationName(t->presentation) + ")";
		}
		return std::string("ON SCREEN: (no gallery theme - plain HUD)");
	}
	std::string nextChangeLine() const {
		const HudSkinSchedule s = schedule();
		const int in = s.minutesUntilNextChange(ctx_.nowMinute);
		char b[96];
		const Period next = toPeriod(s.nextPeriod(ctx_.nowMinute));
		std::snprintf(b, sizeof(b), "NEXT CHANGE: %s starts %s (in %s)", next == Period::Light ? "Light" : "Dark",
			clockText(s.nextChangeMinute(ctx_.nowMinute)).c_str(), untilText(in).c_str());
		return b;
	}
	std::string holdLine() const {
		if (!ctx_.held) return "Following the schedule (now " + std::string(periodName(scheduleNow())) + ")";
		return "Manual choice - holds until " + clockText(schedule().nextChangeMinute(ctx_.nowMinute)) + " (Resume schedule ends it earlier)";
	}
	static std::string untilText(int minutes) {
		char b[32];
		if (minutes >= 60) std::snprintf(b, sizeof(b), "%d h %02d min", minutes / 60, minutes % 60);
		else std::snprintf(b, sizeof(b), "%d min", minutes);
		return b;
	}

	std::string shuffleLine() const {
		if (ctx_.shuffleMinutes <= 0) return "Interval shuffle: off";
		if (ctx_.held) return "Interval shuffle: every " + shuffleText(ctx_.shuffleMinutes) + " (paused while a manual choice holds)";
		if (ctx_.nextShuffleMinutes < 0) return "Interval shuffle: every " + shuffleText(ctx_.shuffleMinutes) + " (next pick after the changeover)";
		return "Interval shuffle: every " + shuffleText(ctx_.shuffleMinutes) + ", next pick in " + untilText(std::max(1, ctx_.nextShuffleMinutes));
	}

	// Why Save cannot run right now; empty when it can.
	std::string saveBlockedReason() const {
		if (!HudSkinSchedule::validTimes(lightMin_, darkMin_)) {
			return lightMin_ == darkMin_ ? "Light and Dark start times must be different." : "Invalid start time.";
		}
		if (!dirty_) return "No schedule changes to save.";
		return std::string();
	}

	// -- views ------------------------------------------------------------------------------
	std::vector<TileView> tiles() const {
		std::vector<TileView> v;
		const auto list = filtered();
		const int first = page_ * kPageSize;
		for (int i = first; i < std::min(int(list.size()), first + kPageSize); ++i) {
			TileView t;
			t.theme = *list[size_t(i)];
			t.index = i;
			t.col = (i - first) % kColumns;
			t.row = (i - first) / kColumns;
			t.onScreen = t.theme.id == ctx_.onScreenId;
			t.member = isMember(t.theme.id);
			t.focused = !detail_ && !editing_ && focus() == Ctl{Ctl::Kind::Tile, i};
			v.push_back(std::move(t));
		}
		return v;
	}
	std::vector<ControlView> controls() const {
		std::vector<ControlView> v;
		const Ctl f = focus();
		for (const auto& row : layout()) {
			for (const Ctl& c : row) {
				if (c.kind == Ctl::Kind::Tile) continue;
				ControlView cv = describe(c);
				cv.focused = f == c;
				cv.editing = cv.focused && editing_;
				if (cv.editing) cv.value = editingValue(c.kind);
				v.push_back(std::move(cv));
			}
		}
		return v;
	}
	// The theme shown in the detail view (valid while inDetail()).
	std::optional<Theme> detailTheme() const {
		const auto list = filtered();
		if (!detail_ || detailIndex_ < 0 || detailIndex_ >= int(list.size())) return std::nullopt;
		return *list[size_t(detailIndex_)];
	}
	bool detailOnScreen() const { const auto t = detailTheme(); return t && t->id == ctx_.onScreenId; }
	std::optional<Ctl> focusedControl() const { return focus(); }
	// One-line help for the focused control (also the reason a disabled control is disabled).
	std::string note() const {
		const Ctl f = focus();
		switch (f.kind) {
			case Ctl::Kind::Return: return "Back to Experience Settings.";
			case Ctl::Kind::FilterType: return "OK switches the gallery between Skins and Minimal themes.";
			case Ctl::Kind::FilterPeriod: return "OK switches the gallery between the Light and Dark collections.";
			case Ctl::Kind::Resume: return ctx_.held ? "OK ends the manual choice now and applies the scheduled theme." : "Nothing to resume: the schedule is already in control.";
			case Ctl::Kind::Shuffle: return "OK cycles Off / 15 min / 30 min / 1 h / 2 h / 4 h. When on, the active rotation picks its next member every interval inside a period. Off by default.";
			case Ctl::Kind::LightStart: return "OK edits when the Light period starts (installation-local time). Left/Right adjust.";
			case Ctl::Kind::DarkStart: return "OK edits when the Dark period starts (may fall after midnight). Left/Right adjust.";
			case Ctl::Kind::Save: { const std::string r = saveBlockedReason(); return r.empty() ? "OK saves both times together." : r; }
			case Ctl::Kind::Prev: return page_ > 0 ? "OK shows the previous page." : "This is the first page.";
			case Ctl::Kind::Next: return page_ + 1 < pageCount() ? "OK shows the next page." : "This is the last page.";
			case Ctl::Kind::Tile: return "OK opens a larger preview with Use now.";
			case Ctl::Kind::UseNow: return "OK applies this theme now. It holds until the next changeover.";
			case Ctl::Kind::Rotation: {
				const std::string r = rotationBlockedReason();
				if (!r.empty()) return r;
				return std::string("OK saves at once. The ") + collectionName(currentCollection()) + " rotation picks a member at each changeover; the look on screen is unchanged.";
			}
			case Ctl::Kind::Back: return "Back to the gallery.";
		}
		return std::string();
	}
	std::string hint() const {
		if (editing_) return "Left/Right: change     Up/Down: hour / minute / CANCEL     OK: confirm     Esc: cancel";
		if (detail_) return "Left/Right: Use now / rotation / Back     OK: select     Esc: back to gallery";
		return "Arrows: move     OK: open / toggle / edit     Esc: back to Experience Settings";
	}
	std::string editSlotName() const { return editing_ ? (slot_ == 0 ? "HOUR" : slot_ == 1 ? "MINUTE" : "CANCEL") : std::string(); }

	// -- input ------------------------------------------------------------------------------
	std::vector<Action> handle(Dpad d) {
		std::vector<Action> out;
		if (!open_) return out;
		message_.clear();
		if (editing_) { handleEditing(d); return out; }
		if (d == Dpad::Back) {
			if (detail_) { detail_ = false; focusTile(resumeTile_); return out; }
			Action a; a.kind = Action::Kind::Close; out.push_back(a);
			return out;
		}
		const auto rows = layout();
		switch (d) {
			case Dpad::Up: row_ = (row_ - 1 + int(rows.size())) % int(rows.size()); col_ = std::min(wantCol_, int(rows[size_t(row_)].size()) - 1); break;
			case Dpad::Down: row_ = (row_ + 1) % int(rows.size()); col_ = std::min(wantCol_, int(rows[size_t(row_)].size()) - 1); break;
			case Dpad::Left: { const int n = int(rows[size_t(row_)].size()); col_ = (col_ - 1 + n) % n; wantCol_ = col_; break; }
			case Dpad::Right: { const int n = int(rows[size_t(row_)].size()); col_ = (col_ + 1) % n; wantCol_ = col_; break; }
			case Dpad::Ok: activate(out); break;
			case Dpad::Back: break;
		}
		return out;
	}

private:
	Context ctx_;
	bool open_ = false;
	Presentation presentation_ = Presentation::Skins;
	Period period_ = Period::Light;
	int page_ = 0;
	int row_ = 0, col_ = 0, wantCol_ = 0;
	bool detail_ = false;
	int detailIndex_ = -1;
	bool editing_ = false;
	int slot_ = 0;      // 0 hour, 1 minute, 2 cancel
	int pendingMin_ = 0;
	Ctl::Kind editKind_ = Ctl::Kind::LightStart;
	bool dirty_ = false;
	int lightMin_ = HudSkinSchedule::kDefaultDayStartMinute;
	int darkMin_ = HudSkinSchedule::kDefaultNightStartMinute;
	std::string message_;

	const Theme* find(const std::string& id) const {
		if (id.empty()) return nullptr;
		for (const auto& t : ctx_.themes) if (t.id == id) return &t;
		return nullptr;
	}
	std::vector<const Theme*> filtered() const {
		std::vector<const Theme*> v;
		for (const auto& t : ctx_.themes) {
			if (t.presentation == presentation_ && (period_ == Period::Light ? t.light : t.dark)) v.push_back(&t);
		}
		return v;
	}

	std::vector<std::vector<Ctl>> layout() const {
		using K = Ctl::Kind;
		std::vector<std::vector<Ctl>> rows;
		if (detail_) {
			rows.push_back({{K::UseNow, 0}, {K::Rotation, 0}, {K::Back, 0}});
			return rows;
		}
		rows.push_back({{K::Return, 0}, {K::FilterType, 0}, {K::FilterPeriod, 0}, {K::Resume, 0}, {K::Shuffle, 0}});
		rows.push_back({{K::LightStart, 0}, {K::DarkStart, 0}, {K::Save, 0}});
		const int total = int(filtered().size());
		const int first = page_ * kPageSize;
		const int count = std::max(0, std::min(total - first, kPageSize));
		for (int r = 0; r * kColumns < count; ++r) {
			std::vector<Ctl> line;
			for (int c = 0; c < kColumns && r * kColumns + c < count; ++c) line.push_back({K::Tile, first + r * kColumns + c});
			rows.push_back(std::move(line));
		}
		rows.push_back({{K::Prev, 0}, {K::Next, 0}});
		return rows;
	}
	Ctl focus() const {
		const auto rows = layout();
		const int r = std::clamp(row_, 0, int(rows.size()) - 1);
		const int c = std::clamp(col_, 0, int(rows[size_t(r)].size()) - 1);
		return rows[size_t(r)][size_t(c)];
	}
	void clampFocus() {
		const auto rows = layout();
		row_ = std::clamp(row_, 0, int(rows.size()) - 1);
		col_ = std::clamp(col_, 0, int(rows[size_t(row_)].size()) - 1);
	}
	void focusKind(Ctl::Kind k) {
		const auto rows = layout();
		for (size_t r = 0; r < rows.size(); ++r)
			for (size_t c = 0; c < rows[r].size(); ++c)
				if (rows[r][c].kind == k) { row_ = int(r); col_ = int(c); wantCol_ = col_; return; }
	}
	void focusTile(int index) {
		const auto rows = layout();
		for (size_t r = 0; r < rows.size(); ++r)
			for (size_t c = 0; c < rows[r].size(); ++c)
				if (rows[r][c].kind == Ctl::Kind::Tile && rows[r][c].index == index) { row_ = int(r); col_ = int(c); wantCol_ = col_; return; }
	}

	void activate(std::vector<Action>& out) {
		using K = Ctl::Kind;
		const Ctl f = focus();
		switch (f.kind) {
			case K::Return: { Action a; a.kind = Action::Kind::Close; out.push_back(a); break; }
			case K::FilterType:
				presentation_ = presentation_ == Presentation::Skins ? Presentation::Minimal : Presentation::Skins;
				page_ = 0; clampFocus();
				break;
			case K::FilterPeriod:
				period_ = period_ == Period::Light ? Period::Dark : Period::Light;
				page_ = 0; clampFocus();
				break;
			case K::Resume:
				if (ctx_.held) { Action a; a.kind = Action::Kind::ResumeSchedule; out.push_back(a); }
				break;
			case K::Shuffle: { Action a; a.kind = Action::Kind::SetShuffle; a.minutes = nextShuffleStep(ctx_.shuffleMinutes); out.push_back(a); break; }
			case K::LightStart: beginEdit(K::LightStart, lightMin_); break;
			case K::DarkStart: beginEdit(K::DarkStart, darkMin_); break;
			case K::Save:
				if (saveBlockedReason().empty()) {
					Action a; a.kind = Action::Kind::SaveSchedule; a.lightMinute = lightMin_; a.darkMinute = darkMin_;
					out.push_back(a);
					dirty_ = false;
				} else {
					message_ = saveBlockedReason();
				}
				break;
			case K::Prev:
				if (page_ > 0) { --page_; focusKind(K::Prev); }
				break;
			case K::Next:
				if (page_ + 1 < pageCount()) { ++page_; focusKind(K::Next); }
				break;
			case K::Tile:
				detail_ = true;
				detailIndex_ = f.index;
				row_ = 0; col_ = 0; wantCol_ = 0; // Use now
				resumeTile_ = f.index;
				break;
			case K::UseNow:
				if (const auto t = detailTheme()) { Action a; a.kind = Action::Kind::UseNow; a.themeId = t->id; out.push_back(a); }
				break;
			case K::Rotation:
				if (const auto t = detailTheme()) {
					const std::string why = rotationBlockedReason();
					if (!why.empty()) { message_ = why; break; }
					Action a; a.kind = Action::Kind::ToggleRotation; a.themeId = t->id; a.collection = currentCollection(); a.include = !isMember(t->id);
					out.push_back(a);
				}
				break;
			case K::Back:
				detail_ = false;
				focusTile(resumeTile_);
				break;
		}
	}
	int resumeTile_ = 0;

	void beginEdit(Ctl::Kind k, int minute) {
		editing_ = true;
		editKind_ = k;
		slot_ = 0;
		pendingMin_ = minute;
	}
	void handleEditing(Dpad d) {
		switch (d) {
			case Dpad::Back: editing_ = false; break;
			case Dpad::Up: slot_ = (slot_ + 2) % 3; break;
			case Dpad::Down: slot_ = (slot_ + 1) % 3; break;
			case Dpad::Left: adjust(-1); break;
			case Dpad::Right: adjust(+1); break;
			case Dpad::Ok:
				if (slot_ == 2) { editing_ = false; break; }
				(editKind_ == Ctl::Kind::LightStart ? lightMin_ : darkMin_) = pendingMin_;
				dirty_ = lightMin_ != ctx_.lightStartMinute || darkMin_ != ctx_.darkStartMinute;
				editing_ = false;
				if (lightMin_ == darkMin_) message_ = "Light and Dark start times must be different.";
				break;
		}
	}
	void adjust(int dir) {
		int h = pendingMin_ / 60, m = pendingMin_ % 60;
		if (slot_ == 0) h = (h + dir + 24) % 24;
		else if (slot_ == 1) m = (m + dir + 60) % 60;
		else return;
		pendingMin_ = h * 60 + m;
	}

	ControlView describe(const Ctl& c) const {
		using K = Ctl::Kind;
		ControlView v;
		v.ctl = c;
		switch (c.kind) {
			case K::Return: v.label = "<< Return"; break;
			case K::FilterType: v.label = "Type"; v.value = presentationName(presentation_); break;
			case K::FilterPeriod: v.label = "Mode"; v.value = periodName(period_); break;
			case K::Resume: v.label = "Resume schedule"; v.disabled = !ctx_.held; v.value = ctx_.held ? "READY" : "(not held)"; break;
			case K::Shuffle: v.label = "Shuffle"; v.value = shuffleText(ctx_.shuffleMinutes); break;
			case K::LightStart: v.label = "Light starts"; v.value = clockText(lightMin_) + (dirty_ && lightMin_ != ctx_.lightStartMinute ? " *" : ""); break;
			case K::DarkStart: v.label = "Dark starts"; v.value = clockText(darkMin_) + (dirty_ && darkMin_ != ctx_.darkStartMinute ? " *" : ""); break;
			case K::Save: v.label = "Save schedule"; v.disabled = !saveBlockedReason().empty(); v.value = v.disabled ? "(disabled)" : "READY"; break;
			case K::Prev: v.label = "< Prev page"; v.disabled = page_ <= 0; break;
			case K::Next: v.label = "Next page >"; v.disabled = page_ + 1 >= pageCount(); break;
			case K::UseNow: v.label = "Use now"; break;
			case K::Rotation: v.label = rotationLabel(); v.disabled = !rotationBlockedReason().empty(); break;
			case K::Back: v.label = "Back"; break;
			case K::Tile: break;
		}
		return v;
	}
	std::string editingValue(Ctl::Kind) const {
		char hh[8], mm[8];
		std::snprintf(hh, sizeof(hh), "%02d", pendingMin_ / 60);
		std::snprintf(mm, sizeof(mm), "%02d", pendingMin_ % 60);
		auto br = [](bool on, const std::string& t) { return on ? "[" + t + "]" : t; };
		return br(slot_ == 0, hh) + ":" + br(slot_ == 1, mm) + (slot_ == 2 ? "  [CANCEL]" : "  CANCEL");
	}
};

} // namespace appearance
