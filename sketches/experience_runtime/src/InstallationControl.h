#pragma once

// ============================================================================
// InstallationControl.h — Installation Controls & ENERGY v0.1.
//
// The ONE authoritative installation-control model, owned by
// ExperienceRuntime. OF-free and header-only so test/installation_control_
// tests.cpp exercises it headless.
//
// It owns settings (validated), the scene auto-cycle schedule, the ENERGY
// target/smoothing, and a request interface. It never touches scenes,
// decoders or GL itself: ExperienceRuntime asks it what to do each frame and
// performs the work through the existing paths (RuntimeCommand::NextScene via
// SceneManager, Shared Video's automatic-advance policy, ofSetFullscreen).
//
// Threading: submit()/tick*() are runtime-thread only. enqueue() is the one
// thread-safe entry, for a future local REST server: requests are queued and
// applied by the runtime thread in drainQueue() — no other thread mutates
// runtime state.
// ============================================================================

#include "BrightnessModel.h"
#include "ThemeRotation.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace installation {

struct AutoCycle {
	bool enabled = false;
	float durationSeconds = 120.0f;
};

struct Settings {
	AutoCycle sceneAutoCycle{false, 120.0f}; // off by default: existing behavior
	AutoCycle mediaAutoCycle{true, 30.0f};   // = Shared Video's existing automatic dwell
	// Mode auto-cycle: the runtime (not the scenes) schedules NextMode on the active scene.
	// Default ON, 60 s: preserves the self-cycling the mode-rich scenes used to do on their own.
	AutoCycle modeAutoCycle{true, 60.0f};
	bool launchFullscreen = false;
	float energyTarget = 0.5f;
	// Global software brightness, the ONE user value (brightness::kMin..1). Not an ENERGY/scene parameter; zero is reserved for sleep.
	float brightness = brightness::kDefault;
	bool clock24Hour = true; // app-owned time display preference (Experience Settings page); never changes the OS clock
	// System Mode (Experience Settings page): "auto" (day/night skin schedule), a skin
	// package id, or "minimal.light.<hue>" / "minimal.dark.<hue>" (see MinimalTheme.h),
	// plus the selected background preset for each minimal group.
	std::string systemMode = "auto";
	int minimalBackgroundLight = 0;
	int minimalBackgroundDark = 0;
	// Light/Dark changeover times, local minutes since midnight. -1 = never saved: the runtime then seeds
	// both from the installed skin-schedule.json (07:00 / 19:00), so existing installations keep their times.
	int lightStartMinute = -1;
	int darkStartMinute = -1;
	// Manual look (Appearance > Use now) holds until this epoch second (the next changeover); 0 = no hold.
	long long manualHoldUntil = 0;
	// Rotation collections by stable theme id: Skins-Light, Skins-Dark, Minimal-Light, Minimal-Dark
	// (appearance::collectionIndex). Empty members == not seeded yet (the runtime seeds them once).
	rotation::CollectionState collections[rotation::kCollectionCount];
	// Interval shuffle: every N minutes inside a Light/Dark period the active collection draws its next member.
	// 0 = off (the default): only the Light/Dark changeover draws.
	int shuffleIntervalMinutes = 0;
	// Navigation-button labels: "text" (default), "icon" (icon only) or "both" (icon above text).
	std::string buttonLabels = "text";
	// Render quality (Experience Settings page): "dynamic" (default: adapts to frame time and temperature) or a
	// fixed "original" | "balanced" | "performance". Only scenes registered with AdaptiveQualityRuntime respond.
	// Stored as "renderQuality"; the earlier, never-connected "performanceProfile" key is ignored.
	std::string performanceProfile = "dynamic";
	// OC-005 Stage 2: the two committed Orbit observations (global to the installation). Stored as the
	// persisted tokens (source "fx"|"raw", metric "avg"|"dom"|"vib"); the HUD maps them to its own enums.
	// OC-006 defaults: A = RAW/VIB, B = RAW/DOM (the source is legacy storage only).
	struct OrbitSelection {
		std::string source;
		std::string metric = "avg";
		bool operator==(const OrbitSelection& o) const { return source == o.source && metric == o.metric; }
	};
	// OC-006: Orbit is RAW-only; defaults A = VIB, B = DOM. The `source` field is retained for backward-compatible storage:
	// legacy files may say "fx" (kept as saved, ignored by the HUD, never rewritten on load); new commits write "raw".
	OrbitSelection orbitA{"raw", "vib"};
	OrbitSelection orbitB{"raw", "dom"};
};
inline bool validOrbitSource(const std::string& v) { return v == "fx" || v == "raw"; }
inline bool validOrbitMetric(const std::string& v) { return v == "avg" || v == "dom" || v == "vib"; }
// "<source>.<metric>" (the Request payload), e.g. "raw.vib".
inline bool parseOrbitSelection(const std::string& text, Settings::OrbitSelection& out) {
	const size_t dot = text.find('.');
	if (dot == std::string::npos) return false;
	const std::string src = text.substr(0, dot), met = text.substr(dot + 1);
	if (!validOrbitSource(src) || !validOrbitMetric(met)) return false;
	out.source = src;
	out.metric = met;
	return true;
}
inline bool validButtonLabels(const std::string& v) { return v == "text" || v == "icon" || v == "both"; }
inline bool validPerformanceProfile(const std::string& v) { return v == "dynamic" || v == "original" || v == "balanced" || v == "performance"; }

constexpr int kMaxMinimalBackgrounds = 16;
inline bool validSystemModeId(const std::string& id) {
	if (id.empty() || id.size() > 64) return false;
	for (char c : id) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_')) return false;
	return true;
}
// A saved changeover pair: both minutes of a day and different from each other.
inline bool validScheduleMinutes(int light, int dark) { return light >= 0 && light < 1440 && dark >= 0 && dark < 1440 && light != dark; }
// A collection as stored: ids are well-formed mode ids, no duplicates, bounded size. `allowEmpty` is for the
// unseeded state read at load; a request must carry at least one member.
inline bool validCollection(const rotation::CollectionState& c, bool allowEmpty) {
	if ((!allowEmpty && c.members.empty()) || c.members.size() > rotation::kMaxMembers || c.bag.size() > rotation::kMaxMembers) return false;
	if (c.stamp < 0 || c.slot < 0) return false;
	for (size_t i = 0; i < c.members.size(); ++i) {
		if (!validSystemModeId(c.members[i])) return false;
		for (size_t j = 0; j < i; ++j) if (c.members[j] == c.members[i]) return false;
	}
	for (const auto& b : c.bag) if (!validSystemModeId(b)) return false;
	return c.pick.empty() || validSystemModeId(c.pick);
}
inline bool validShuffleInterval(int minutes) { return minutes == 0 || minutes == 15 || minutes == 30 || minutes == 60 || minutes == 120 || minutes == 240; }
inline bool validBackgroundIndex(int i) { return i >= 0 && i < kMaxMinimalBackgrounds; }

constexpr float kMinSceneCycleSeconds = 10.0f;
constexpr float kMaxSceneCycleSeconds = 3600.0f;
constexpr float kMinModeCycleSeconds = 10.0f;
constexpr float kMaxModeCycleSeconds = 3600.0f;
constexpr float kMinMediaCycleSeconds = 5.0f;
constexpr float kMaxMediaCycleSeconds = 3600.0f;
// A stalled frame contributes at most this much schedule time, so a long
// hitch never fires automation early or in bursts.
constexpr float kMaxScheduleStepSeconds = 1.0f;
constexpr float kEnergyStep = 0.05f;          // one encoder detent
constexpr float kEnergySmoothingTau = 0.5f;   // seconds, exponential approach

inline bool validSceneDuration(float s) { return std::isfinite(s) && s >= kMinSceneCycleSeconds && s <= kMaxSceneCycleSeconds; }
inline bool validModeDuration(float s) { return std::isfinite(s) && s >= kMinModeCycleSeconds && s <= kMaxModeCycleSeconds; }
inline bool validMediaDuration(float s) { return std::isfinite(s) && s >= kMinMediaCycleSeconds && s <= kMaxMediaCycleSeconds; }
inline bool validEnergy(float e) { return std::isfinite(e) && e >= 0.0f && e <= 1.0f; }

struct Request {
	enum class Kind {
		SetSceneAutoCycle, // flag (+ optional duration)
		SetMediaAutoCycle, // flag (+ optional duration)
		SetModeAutoCycle,  // flag (+ optional duration)
		SetLaunchFullscreen,
		SetClock24Hour,    // flag
		SetSystemMode,     // text = mode id
		SetMinimalBackground, // flag = dark group (else light), steps = preset index
		SetSchedule,       // lightMinute + darkMinute, saved together (must differ)
		SetManualHold,     // holdUntil epoch seconds (0 clears)
		SetShuffleInterval, // steps = minutes (0, 15, 30, 60, 120 or 240)
		SetCollection,     // collection + collectionState: members / scheduled pick / stamp / shuffle bag, saved together
		SetButtonLabels,   // text = "text" | "icon" | "both"
		SetPerformanceProfile, // text = "dynamic" | "original" | "balanced" | "performance"
		SetOrbitObservation, // flag = observation B (else A), text = "<source>.<metric>" (OC-005 Stage 2)
		ToggleFullscreen,
		SetEnergyTarget,   // value
		StepEnergy,        // steps (encoder detents, signed)
		SetBrightness,     // value in [brightness::kMin, 1] (admin: any value)
		StepBrightness,    // steps (sign only): next strictly higher/lower HUD detent from the actual value
		BeginEnergyAdjust,
		EndEnergyAdjust,
	};
	Kind kind = Kind::ToggleFullscreen;
	bool flag = false;
	float value = 0.0f;
	int steps = 0;
	int lightMinute = 0;
	int darkMinute = 0;
	long long holdUntil = 0;
	int collection = 0;
	rotation::CollectionState collectionState;
	std::string text;
	std::optional<float> durationSeconds;
};

struct Result {
	bool accepted = false;
	std::string code; // "ok", "invalid_duration", "invalid_energy", "invalid_brightness", "not_adjusting"
};

class Controller {
public:
	// Load-time validation: every invalid field keeps its default; returns
	// the names of rejected fields (for logging).
	std::vector<std::string> load(const Settings& candidate) {
		std::vector<std::string> rejected;
		Settings s;
		s.sceneAutoCycle.enabled = candidate.sceneAutoCycle.enabled;
		if (validSceneDuration(candidate.sceneAutoCycle.durationSeconds)) s.sceneAutoCycle.durationSeconds = candidate.sceneAutoCycle.durationSeconds;
		else rejected.push_back("sceneAutoCycle.durationSeconds");
		s.mediaAutoCycle.enabled = candidate.mediaAutoCycle.enabled;
		if (validMediaDuration(candidate.mediaAutoCycle.durationSeconds)) s.mediaAutoCycle.durationSeconds = candidate.mediaAutoCycle.durationSeconds;
		else rejected.push_back("mediaAutoCycle.durationSeconds");
		s.modeAutoCycle.enabled = candidate.modeAutoCycle.enabled;
		if (validModeDuration(candidate.modeAutoCycle.durationSeconds)) s.modeAutoCycle.durationSeconds = candidate.modeAutoCycle.durationSeconds;
		else rejected.push_back("modeAutoCycle.durationSeconds");
		s.launchFullscreen = candidate.launchFullscreen;
		s.clock24Hour = candidate.clock24Hour;
		if (validSystemModeId(candidate.systemMode)) s.systemMode = candidate.systemMode;
		else rejected.push_back("systemMode");
		if (validButtonLabels(candidate.buttonLabels)) s.buttonLabels = candidate.buttonLabels;
		else rejected.push_back("buttonLabels");
		if (validPerformanceProfile(candidate.performanceProfile)) s.performanceProfile = candidate.performanceProfile;
		else rejected.push_back("performanceProfile");
		if (validBackgroundIndex(candidate.minimalBackgroundLight)) s.minimalBackgroundLight = candidate.minimalBackgroundLight;
		else rejected.push_back("minimalBackground.light");
		if (validBackgroundIndex(candidate.minimalBackgroundDark)) s.minimalBackgroundDark = candidate.minimalBackgroundDark;
		else rejected.push_back("minimalBackground.dark");
		// Schedule: both unset (-1) is valid (seed from the installed schedule); a set pair must be valid together.
		if (candidate.lightStartMinute == -1 && candidate.darkStartMinute == -1) {}
		else if (validScheduleMinutes(candidate.lightStartMinute, candidate.darkStartMinute)) {
			s.lightStartMinute = candidate.lightStartMinute;
			s.darkStartMinute = candidate.darkStartMinute;
		} else rejected.push_back("schedule");
		s.manualHoldUntil = candidate.manualHoldUntil > 0 ? candidate.manualHoldUntil : 0;
		if (validShuffleInterval(candidate.shuffleIntervalMinutes)) s.shuffleIntervalMinutes = candidate.shuffleIntervalMinutes;
		else rejected.push_back("shuffleIntervalMinutes");
		for (int i = 0; i < rotation::kCollectionCount; ++i) { // each collection stands alone; a bad one is simply unseeded
			if (validCollection(candidate.collections[i], true)) s.collections[i] = candidate.collections[i];
			else rejected.push_back("collections." + std::to_string(i));
		}
		// Each invalid orbit field falls back to its documented default on its own.
		if (validOrbitSource(candidate.orbitA.source)) s.orbitA.source = candidate.orbitA.source;
		else rejected.push_back("orbitObservations.a.source");
		if (validOrbitMetric(candidate.orbitA.metric)) s.orbitA.metric = candidate.orbitA.metric;
		else rejected.push_back("orbitObservations.a.metric");
		if (validOrbitSource(candidate.orbitB.source)) s.orbitB.source = candidate.orbitB.source;
		else rejected.push_back("orbitObservations.b.source");
		if (validOrbitMetric(candidate.orbitB.metric)) s.orbitB.metric = candidate.orbitB.metric;
		else rejected.push_back("orbitObservations.b.metric");
		if (validEnergy(candidate.energyTarget)) s.energyTarget = candidate.energyTarget;
		else rejected.push_back("energy.target");
		if (brightness::valid(candidate.brightness)) s.brightness = candidate.brightness; // nonfinite/out of range -> 100 %
		else rejected.push_back("brightness");
		settings_ = s;
		energySmoothed_ = settings_.energyTarget;
		sceneElapsed_ = 0.0f;
		modeElapsed_ = 0.0f;
		return rejected;
	}

	// Runtime-thread request entry (keyboard, HUD, drained REST queue).
	Result submit(const Request& r) {
		using K = Request::Kind;
		switch (r.kind) {
			case K::SetSceneAutoCycle:
			case K::SetMediaAutoCycle: {
				const bool scene = r.kind == K::SetSceneAutoCycle;
				if (r.durationSeconds && !(scene ? validSceneDuration(*r.durationSeconds) : validMediaDuration(*r.durationSeconds))) {
					return {false, "invalid_duration"};
				}
				AutoCycle& c = scene ? settings_.sceneAutoCycle : settings_.mediaAutoCycle;
				c.enabled = r.flag;
				if (r.durationSeconds) c.durationSeconds = *r.durationSeconds;
				if (scene) sceneElapsed_ = 0.0f; // a new policy starts a fresh period
				settingsChanged_ = true;
				return {true, "ok"};
			}
			case K::SetModeAutoCycle: {
				if (r.durationSeconds && !validModeDuration(*r.durationSeconds)) return {false, "invalid_duration"};
				settings_.modeAutoCycle.enabled = r.flag;
				if (r.durationSeconds) settings_.modeAutoCycle.durationSeconds = *r.durationSeconds;
				modeElapsed_ = 0.0f; // a new policy starts a fresh period
				settingsChanged_ = true;
				return {true, "ok"};
			}
			case K::SetLaunchFullscreen:
				settings_.launchFullscreen = r.flag;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetClock24Hour:
				settings_.clock24Hour = r.flag;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetSystemMode:
				if (!validSystemModeId(r.text)) return {false, "invalid_mode"};
				settings_.systemMode = r.text;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetButtonLabels:
				if (!validButtonLabels(r.text)) return {false, "invalid_button_labels"};
				settings_.buttonLabels = r.text;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetPerformanceProfile:
				if (!validPerformanceProfile(r.text)) return {false, "invalid_performance_profile"};
				settings_.performanceProfile = r.text;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetOrbitObservation: {
				Settings::OrbitSelection sel;
				if (!parseOrbitSelection(r.text, sel)) return {false, "invalid_orbit_selection"};
				Settings::OrbitSelection& cur = r.flag ? settings_.orbitB : settings_.orbitA; // the other observation is untouched
				if (!(cur == sel)) { // no change -> no write
					cur = sel;
					settingsChanged_ = true;
				}
				return {true, "ok"};
			}
			case K::SetMinimalBackground:
				if (!validBackgroundIndex(r.steps)) return {false, "invalid_background"};
				(r.flag ? settings_.minimalBackgroundDark : settings_.minimalBackgroundLight) = r.steps;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetSchedule:
				if (!validScheduleMinutes(r.lightMinute, r.darkMinute)) return {false, "invalid_schedule"};
				settings_.lightStartMinute = r.lightMinute;
				settings_.darkStartMinute = r.darkMinute;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetShuffleInterval:
				if (!validShuffleInterval(r.steps)) return {false, "invalid_shuffle_interval"};
				if (settings_.shuffleIntervalMinutes != r.steps) { settings_.shuffleIntervalMinutes = r.steps; settingsChanged_ = true; }
				return {true, "ok"};
			case K::SetCollection:
				if (r.collection < 0 || r.collection >= rotation::kCollectionCount || !validCollection(r.collectionState, false)) return {false, "invalid_collection"};
				if (!(settings_.collections[r.collection] == r.collectionState)) { // no change -> no write
					settings_.collections[r.collection] = r.collectionState;
					settingsChanged_ = true;
				}
				return {true, "ok"};
			case K::SetManualHold:
				if (r.holdUntil < 0) return {false, "invalid_hold"};
				if (settings_.manualHoldUntil != r.holdUntil) { settings_.manualHoldUntil = r.holdUntil; settingsChanged_ = true; }
				return {true, "ok"};
			case K::ToggleFullscreen:
				fullscreenToggleRequested_ = true;
				return {true, "ok"};
			case K::SetEnergyTarget:
				if (!validEnergy(r.value)) return {false, "invalid_energy"};
				settings_.energyTarget = r.value;
				settingsChanged_ = true;
				return {true, "ok"};
			case K::StepEnergy:
				if (!energyAdjusting_) return {false, "not_adjusting"};
				settings_.energyTarget = std::clamp(settings_.energyTarget + kEnergyStep * static_cast<float>(r.steps), 0.0f, 1.0f);
				settingsChanged_ = true;
				return {true, "ok"};
			case K::SetBrightness:
				if (!brightness::valid(r.value)) return {false, "invalid_brightness"};
				setBrightness(brightness::clampToRange(r.value));
				return {true, "ok"};
			case K::StepBrightness:
				// Bounds clamp (no wrap): at a bound nothing changes and nothing is persisted.
				setBrightness(brightness::stepDetent(settings_.brightness, r.steps));
				return {true, "ok"};
			case K::BeginEnergyAdjust:
				energyAdjusting_ = true;
				return {true, "ok"};
			case K::EndEnergyAdjust:
				if (!energyAdjusting_) return {false, "not_adjusting"};
				energyAdjusting_ = false;
				return {true, "ok"};
		}
		return {false, "unknown"};
	}

	// Thread-safe: queue a request for the runtime thread.
	void enqueue(const Request& r) {
		std::lock_guard<std::mutex> lock(queueMutex_);
		queue_.push_back(r);
	}

	// Runtime thread, once per frame: apply queued requests in order.
	std::vector<Result> drainQueue() {
		std::vector<Request> pending;
		{
			std::lock_guard<std::mutex> lock(queueMutex_);
			pending.swap(queue_);
		}
		std::vector<Result> results;
		results.reserve(pending.size());
		for (const auto& r : pending) results.push_back(submit(r));
		return results;
	}

	// Scene auto-cycle. Counts only while the scene owner is idle (no
	// transition/loading), caps a stalled frame's contribution, and fires at
	// most once — the period restarts at zero, never carrying a remainder.
	bool tickSceneCycle(float dt, bool sceneIdle) {
		if (automationSuspended_ || !settings_.sceneAutoCycle.enabled || !sceneIdle) return false;
		sceneElapsed_ += std::clamp(dt, 0.0f, kMaxScheduleStepSeconds);
		if (sceneElapsed_ < settings_.sceneAutoCycle.durationSeconds) return false;
		sceneElapsed_ = 0.0f;
		return true;
	}

	// Mode auto-cycle: same discipline as the scene cycle (idle-only, capped
	// step, fires once and restarts at zero). `modeAvailable` = the active scene
	// advertises NextMode; with no such mode the period is held at zero.
	bool tickModeCycle(float dt, bool sceneIdle, bool modeAvailable) {
		if (automationSuspended_ || !settings_.modeAutoCycle.enabled || !sceneIdle || !modeAvailable) return false;
		modeElapsed_ += std::clamp(dt, 0.0f, kMaxScheduleStepSeconds);
		if (modeElapsed_ < settings_.modeAutoCycle.durationSeconds) return false;
		modeElapsed_ = 0.0f;
		return true;
	}
	// A completed mode change (manual or the cycle's own) restarts the mode period.
	void noteModeChanged() { modeElapsed_ = 0.0f; }
	// A fired NextMode the scene refused: try again in about a second instead of a full period.
	void retryModeSoon() { modeElapsed_ = std::max(0.0f, settings_.modeAutoCycle.durationSeconds - 1.0f); }

	// Any user interaction (input, navigation, scene/mode/media change, parameter or setting
	// change) restarts every automation period, so autoplay never cuts in mid-interaction.
	// Media's own dwell clock lives in Shared Video; the runtime restarts it alongside this call.
	void noteInteraction() { sceneElapsed_ = 0.0f; modeElapsed_ = 0.0f; }

	// Experience Settings page: while open, automatic scene cycling neither
	// counts nor fires; saved preferences are untouched. Resuming starts a
	// fresh period, so there is never a catch-up burst. (Shared Video's media
	// timer is gated by ExperienceRuntime::applyMediaCadence with the same flag.)
	void setAutomationSuspended(bool suspended) {
		if (automationSuspended_ && !suspended) { sceneElapsed_ = 0.0f; modeElapsed_ = 0.0f; }
		automationSuspended_ = suspended;
	}
	bool automationSuspended() const { return automationSuspended_; }

	// Any scene change (manual navigation or the cycle's own) restarts the
	// period, so automation never cuts a freshly chosen scene short.
	void noteSceneChanged() { sceneElapsed_ = 0.0f; }

	// Frame-rate-independent exponential smoothing toward the target.
	float tickEnergy(float dt) {
		const float a = 1.0f - std::exp(-std::max(0.0f, dt) / kEnergySmoothingTau);
		energySmoothed_ += (settings_.energyTarget - energySmoothed_) * a;
		return energySmoothed_;
	}

	bool takeFullscreenToggle() {
		const bool t = fullscreenToggleRequested_;
		fullscreenToggleRequested_ = false;
		return t;
	}
	bool takeSettingsChanged() {
		const bool c = settingsChanged_;
		settingsChanged_ = false;
		return c;
	}

	const Settings& settings() const { return settings_; }
	// True once after a brightness change: the runtime debounces its persistence (held input must not write per key repeat).
	bool takeBrightnessChanged() { const bool c = brightnessChanged_; brightnessChanged_ = false; return c; }
	float energySmoothed() const { return energySmoothed_; }
	bool energyAdjusting() const { return energyAdjusting_; }
	float sceneCycleElapsed() const { return sceneElapsed_; }
	float modeCycleElapsed() const { return modeElapsed_; }

private:
	Settings settings_;
	float sceneElapsed_ = 0.0f;
	float modeElapsed_ = 0.0f;
	float energySmoothed_ = 0.5f;
	bool energyAdjusting_ = false;
	bool fullscreenToggleRequested_ = false;
	bool settingsChanged_ = false;
	bool brightnessChanged_ = false;
	void setBrightness(float v) {
		if (brightness::toPermille(v) == brightness::toPermille(settings_.brightness)) return; // unchanged: no write
		settings_.brightness = v;
		brightnessChanged_ = true; // NOT settingsChanged_: persistence is debounced separately
	}
	bool automationSuspended_ = false;
	std::mutex queueMutex_;
	std::vector<Request> queue_;
};

} // namespace installation
