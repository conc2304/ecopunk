#pragma once

// HudSkinSchedule — runtime-owned day/night HUD skin selection.
//
// Configured by assets/hud/skins/skin-schedule.json (a runtime file next to
// the skin packages, NOT part of any skin.json — the HUD-004 manifest schema
// is unchanged). Each period lists skin package IDs (in switch order) and a
// text palette name ("day" = dark ink for light skins, "night" = light text
// for dark skins). Auto mode follows local time; the 'v' key cycles every
// skin manually and 'V' returns to the schedule.
//
// Plain C++17 (no OF), unit-tested in test/hud_skin_schedule_tests.cpp.

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <optional>
#include <string>
#include <vector>

struct HudSkinSchedule {
	enum class Period { Day, Night };

	struct Group {
		std::vector<std::string> skins;
		std::string palette;
	};

	// Day == "Light", Night == "Dark" in the Appearance page. Local minutes since midnight.
	// These are the installed defaults; installation settings override them (see ExperienceRuntime).
	static constexpr int kDefaultDayStartMinute = 7 * 60;
	static constexpr int kDefaultNightStartMinute = 19 * 60;
	int dayStartMinute = kDefaultDayStartMinute;
	int nightStartMinute = kDefaultNightStartMinute;
	Group day;
	Group night;

	bool valid() const { return !day.skins.empty() || !night.skins.empty(); }

	// "HH:MM" -> minutes since midnight; nullopt when malformed.
	static std::optional<int> parseClock(const std::string& hhmm) {
		const size_t colon = hhmm.find(':');
		if (colon == std::string::npos) return std::nullopt;
		try {
			const int h = std::stoi(hhmm.substr(0, colon));
			const int m = std::stoi(hhmm.substr(colon + 1));
			if (h < 0 || h > 23 || m < 0 || m > 59) return std::nullopt;
			return h * 60 + m;
		} catch (...) {
			return std::nullopt;
		}
	}

	// Day runs [dayStart, nightStart), wrapping past midnight if needed.
	Period periodAt(int localMinute) const {
		const int t = ((localMinute % 1440) + 1440) % 1440;
		const bool day = dayStartMinute <= nightStartMinute ? (t >= dayStartMinute && t < nightStartMinute)
		                                                    : (t >= dayStartMinute || t < nightStartMinute);
		return day ? Period::Day : Period::Night;
	}

	// A schedule pair is editable when both are minutes of a day and differ (equal times would leave
	// one period empty). The dark period may span midnight (e.g. dark 19:00, light 07:00).
	static bool validTimes(int lightStartMinute, int darkStartMinute) {
		return lightStartMinute >= 0 && lightStartMinute < 1440 && darkStartMinute >= 0 && darkStartMinute < 1440
			&& lightStartMinute != darkStartMinute;
	}

	// Minute of day of the next changeover strictly after localMinute (a boundary AT localMinute has
	// already happened: periodAt() reports the new period from that minute on).
	int nextChangeMinute(int localMinute) const {
		const int t = ((localMinute % 1440) + 1440) % 1440;
		auto until = [&](int boundary) { const int d = (boundary - t + 1440) % 1440; return d == 0 ? 1440 : d; };
		return (t + std::min(until(dayStartMinute), until(nightStartMinute))) % 1440;
	}
	// The period that starts at the next changeover.
	Period nextPeriod(int localMinute) const { return periodAt(localMinute) == Period::Day ? Period::Night : Period::Day; }
	int minutesUntilNextChange(int localMinute) const {
		const int t = ((localMinute % 1440) + 1440) % 1440;
		const int d = (nextChangeMinute(t) - t + 1440) % 1440;
		return d == 0 ? 1440 : d;
	}
	// Wall-clock instant of the next changeover after `now` (installation-local time; DST-safe via mktime).
	std::time_t nextChangeEpoch(std::time_t now) const {
		std::tm lt{};
		localtime_r(&now, &lt);
		const int cur = lt.tm_hour * 60 + lt.tm_min;
		const int next = nextChangeMinute(cur);
		std::tm target = lt;
		target.tm_hour = next / 60;
		target.tm_min = next % 60;
		target.tm_sec = 0;
		if (next <= cur) target.tm_mday += 1; // wraps past midnight
		target.tm_isdst = -1;
		return std::mktime(&target);
	}
	// Wall-clock instant the CURRENT period began (the most recent changeover at or before `now`).
	// The rotation stamps its pick with this, so one period == one draw.
	std::time_t periodStartEpoch(std::time_t now) const {
		std::tm lt{};
		localtime_r(&now, &lt);
		const int cur = lt.tm_hour * 60 + lt.tm_min;
		auto since = [&](int boundary) { return (cur - boundary + 1440) % 1440; }; // 0 == a boundary exactly now
		const int back = std::min(since(dayStartMinute), since(nightStartMinute));
		std::tm target = lt;
		target.tm_min -= back;
		target.tm_sec = 0;
		target.tm_isdst = -1;
		return std::mktime(&target);
	}
	static std::string formatClock(int minute) {
		char b[8];
		std::snprintf(b, sizeof(b), "%02d:%02d", ((minute % 1440) + 1440) % 1440 / 60, ((minute % 1440) + 1440) % 1440 % 60);
		return b;
	}

	const Group& group(Period p) const { return p == Period::Day ? day : night; }

	// The skin auto mode shows for a period: its first listed skin, else the
	// other period's first (so a one-sided schedule still shows a skin).
	std::string autoSkin(Period p) const {
		if (!group(p).skins.empty()) return group(p).skins.front();
		const Group& other = group(p == Period::Day ? Period::Night : Period::Day);
		return other.skins.empty() ? std::string() : other.skins.front();
	}

	// Manual cycle order: day skins then night skins.
	std::vector<std::string> allSkins() const {
		std::vector<std::string> all = day.skins;
		for (const auto& s : night.skins) if (std::find(all.begin(), all.end(), s) == all.end()) all.push_back(s);
		return all;
	}

	std::string nextSkin(const std::string& current) const {
		const auto all = allSkins();
		if (all.empty()) return std::string();
		auto it = std::find(all.begin(), all.end(), current);
		return (it == all.end() || std::next(it) == all.end()) ? all.front() : *std::next(it);
	}

	// Palette for a skin: the period that lists it (day wins if both),
	// else "night" (the HUD's default light text).
	std::string paletteFor(const std::string& skinId) const {
		if (std::find(day.skins.begin(), day.skins.end(), skinId) != day.skins.end()) return day.palette.empty() ? "day" : day.palette;
		if (std::find(night.skins.begin(), night.skins.end(), skinId) != night.skins.end()) return night.palette.empty() ? "night" : night.palette;
		return "night";
	}
};
