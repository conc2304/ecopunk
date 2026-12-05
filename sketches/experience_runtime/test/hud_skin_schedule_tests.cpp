// Day/night HUD skin schedule (../src/HudSkinSchedule.h). Pure; no OF.
#include "HudSkinSchedule.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
void check(bool ok, const char* what, int line) {
	++g_total;
	if (!ok) { ++g_failures; std::cout << "FAIL line " << line << ": " << what << "\n"; }
}
#define CHECK(e) check((e), #e, __LINE__)
} // namespace

int main() {
	using P = HudSkinSchedule::Period;
	HudSkinSchedule s;
	s.day = {{"plywood-marble"}, "day"};
	s.night = {{"dark-moss-experimental", "abyssal-bioluminescence"}, "night"};
	CHECK(s.valid());
	// 07:00..19:00 day; boundaries.
	CHECK(s.periodAt(7 * 60) == P::Day && s.periodAt(18 * 60 + 59) == P::Day);
	CHECK(s.periodAt(19 * 60) == P::Night && s.periodAt(6 * 60 + 59) == P::Night && s.periodAt(0) == P::Night);
	CHECK(s.autoSkin(P::Day) == "plywood-marble" && s.autoSkin(P::Night) == "dark-moss-experimental");
	// Manual cycle: day skins then night skins, wrapping; unknown -> first.
	CHECK(s.nextSkin("plywood-marble") == "dark-moss-experimental");
	CHECK(s.nextSkin("dark-moss-experimental") == "abyssal-bioluminescence");
	CHECK(s.nextSkin("abyssal-bioluminescence") == "plywood-marble");
	CHECK(s.nextSkin("") == "plywood-marble");
	CHECK(s.paletteFor("plywood-marble") == "day" && s.paletteFor("abyssal-bioluminescence") == "night" && s.paletteFor("x") == "night");
	// Day window wrapping past midnight (e.g. 20:00 -> 06:00 "day").
	HudSkinSchedule w = s;
	w.dayStartMinute = 20 * 60;
	w.nightStartMinute = 6 * 60;
	CHECK(w.periodAt(23 * 60) == P::Day && w.periodAt(2 * 60) == P::Day && w.periodAt(12 * 60) == P::Night);
	// One-sided schedule still shows a skin in the empty period.
	HudSkinSchedule o;
	o.night = {{"abyssal-bioluminescence"}, "night"};
	CHECK(o.autoSkin(P::Day) == "abyssal-bioluminescence");
	CHECK(HudSkinSchedule::parseClock("07:30") == 450 && !HudSkinSchedule::parseClock("25:00") && !HudSkinSchedule::parseClock("x"));
	// --- Appearance page: one calculation for startup, changeover and the displayed next change ---
	{
		HudSkinSchedule a; // light 07:00, dark 19:00 (Dark spans midnight)
		a.dayStartMinute = 7 * 60; a.nightStartMinute = 19 * 60;
		// Immediately before, at, and after BOTH boundaries.
		CHECK(a.periodAt(6 * 60 + 59) == P::Night && a.periodAt(7 * 60) == P::Day && a.periodAt(7 * 60 + 1) == P::Day);
		CHECK(a.periodAt(18 * 60 + 59) == P::Day && a.periodAt(19 * 60) == P::Night && a.periodAt(19 * 60 + 1) == P::Night);
		// Next change is strictly after "now": a boundary minute has already happened.
		CHECK(a.nextChangeMinute(6 * 60 + 59) == 7 * 60 && a.minutesUntilNextChange(6 * 60 + 59) == 1);
		CHECK(a.nextChangeMinute(7 * 60) == 19 * 60 && a.minutesUntilNextChange(7 * 60) == 12 * 60);
		CHECK(a.nextChangeMinute(18 * 60 + 59) == 19 * 60 && a.minutesUntilNextChange(18 * 60 + 59) == 1);
		CHECK(a.nextChangeMinute(19 * 60) == 7 * 60 && a.minutesUntilNextChange(19 * 60) == 12 * 60);
		CHECK(a.nextChangeMinute(23 * 60 + 59) == 7 * 60 && a.minutesUntilNextChange(23 * 60 + 59) == 7 * 60 + 1); // across midnight
		CHECK(a.nextChangeMinute(0) == 7 * 60);
		CHECK(a.nextPeriod(6 * 60 + 59) == P::Day && a.nextPeriod(7 * 60) == P::Night);
		// Edited times: dark BEFORE light on the clock (light 20:00, dark 06:00 => Light spans midnight).
		HudSkinSchedule b; b.dayStartMinute = 20 * 60; b.nightStartMinute = 6 * 60;
		CHECK(b.periodAt(5 * 60 + 59) == P::Day && b.periodAt(6 * 60) == P::Night && b.periodAt(19 * 60 + 59) == P::Night && b.periodAt(20 * 60) == P::Day);
		CHECK(b.nextChangeMinute(5 * 60 + 59) == 6 * 60 && b.nextChangeMinute(23 * 60) == 6 * 60 && b.nextChangeMinute(12 * 60) == 20 * 60);
		// Validation: identical times and out-of-range minutes are rejected.
		CHECK(HudSkinSchedule::validTimes(420, 1140) && !HudSkinSchedule::validTimes(420, 420) && !HudSkinSchedule::validTimes(-1, 5) && !HudSkinSchedule::validTimes(0, 1440));
		CHECK(HudSkinSchedule::formatClock(0) == "00:00" && HudSkinSchedule::formatClock(19 * 60 + 5) == "19:05");
		// Epoch helper agrees with the minute helper (fixed zone for determinism).
		setenv("TZ", "UTC", 1); tzset();
		const std::time_t noon = 1700000000 - (1700000000 % 86400) + 12 * 3600; // some day, 12:00 UTC
		CHECK(a.nextChangeEpoch(noon) == noon + 7 * 3600);                       // 19:00 same day
		CHECK(a.nextChangeEpoch(noon + 7 * 3600) == noon + 19 * 3600);           // at 19:00 -> 07:00 next day
		CHECK(a.nextChangeEpoch(noon + 7 * 3600 - 60) == noon + 7 * 3600);       // 18:59 -> 19:00
		// Period start (the rotation stamp): constant inside a period, new exactly at the boundary.
		CHECK(a.periodStartEpoch(noon) == noon - 5 * 3600);                       // 12:00 -> light began 07:00
		CHECK(a.periodStartEpoch(noon + 7 * 3600 - 60) == noon - 5 * 3600);       // 18:59 still the same period
		CHECK(a.periodStartEpoch(noon + 7 * 3600) == noon + 7 * 3600);            // 19:00 -> a new period (dark) began now
		CHECK(a.periodStartEpoch(noon + 7 * 3600 + 3 * 3600) == noon + 7 * 3600); // 22:00 same dark period
		CHECK(a.periodStartEpoch(noon + 12 * 3600 + 30) == noon + 7 * 3600);      // 00:00:30 next day still dark (spans midnight)
		CHECK(a.periodStartEpoch(noon + 19 * 3600) == noon + 19 * 3600);          // 07:00 next day -> light began now
	}
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
