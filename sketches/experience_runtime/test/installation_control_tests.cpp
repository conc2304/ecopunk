// Installation Controls & ENERGY v0.1 — installation::Controller (OF-free).

#include "InstallationControl.h"

#include <cmath>
#include <iostream>
#include <string>
#include <thread>

using namespace installation;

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

Request req(Request::Kind k) { Request r; r.kind = k; return r; }

void test_defaults_and_load_validation() {
	Controller c;
	check(!c.settings().sceneAutoCycle.enabled && c.settings().mediaAutoCycle.enabled, "defaults: scene cycle off, media cycle on");
	check(c.settings().energyTarget == 0.5f && c.energySmoothed() == 0.5f, "default ENERGY 0.5");

	Settings bad;
	bad.sceneAutoCycle = {true, 2.0f};         // below minimum
	bad.mediaAutoCycle = {false, NAN};         // not finite
	bad.energyTarget = 1.5f;                   // out of range
	bad.launchFullscreen = true;
	auto rejected = c.load(bad);
	check(rejected.size() == 3, "load rejects 3 invalid fields");
	check(c.settings().sceneAutoCycle.enabled && c.settings().sceneAutoCycle.durationSeconds == 120.0f,
		"invalid scene duration keeps default, enabled flag kept");
	check(!c.settings().mediaAutoCycle.enabled && c.settings().mediaAutoCycle.durationSeconds == 30.0f, "invalid media duration keeps default");
	check(c.settings().energyTarget == 0.5f && c.settings().launchFullscreen, "invalid energy keeps default; launchFullscreen loaded");
}

void test_runtime_updates_validated() {
	Controller c;
	Request r = req(Request::Kind::SetSceneAutoCycle);
	r.flag = true; r.durationSeconds = 5.0f;
	check(!c.submit(r).accepted && !c.settings().sceneAutoCycle.enabled, "scene duration below 10 s rejected, nothing applied");
	r.durationSeconds = 45.0f;
	check(c.submit(r).accepted && c.settings().sceneAutoCycle.enabled && c.settings().sceneAutoCycle.durationSeconds == 45.0f,
		"valid scene cycle applied");
	check(c.takeSettingsChanged() && !c.takeSettingsChanged(), "settings-changed flag set once for persistence");
	Request m = req(Request::Kind::SetMediaAutoCycle);
	m.flag = false;
	check(c.submit(m).accepted && !c.settings().mediaAutoCycle.enabled && c.settings().sceneAutoCycle.enabled,
		"media automation independent of scene automation");
	Request e = req(Request::Kind::SetEnergyTarget);
	e.value = -0.1f;
	check(!c.submit(e).accepted, "ENERGY outside [0,1] rejected");
}

void test_scene_cycle_schedule() {
	Controller c;
	Request r = req(Request::Kind::SetSceneAutoCycle);
	r.flag = true; r.durationSeconds = 10.0f;
	c.submit(r);
	int fires = 0;
	for (int i = 0; i < 599; ++i) fires += c.tickSceneCycle(1.0f / 60.0f, true);
	check(fires == 0, "no switch before the period elapses");
	fires += c.tickSceneCycle(1.0f / 60.0f, true);
	check(fires == 1, "exactly one switch at 10 s");

	// Not idle (transition/loading): time does not accrue, nothing fires.
	for (int i = 0; i < 2000; ++i) fires += c.tickSceneCycle(1.0f / 60.0f, false);
	check(fires == 1 && c.sceneCycleElapsed() == 0.0f, "no accrual or switch during transitions");

	// Long frame: capped contribution, never a burst.
	fires = 0;
	fires += c.tickSceneCycle(30.0f, true);
	check(fires == 0 && c.sceneCycleElapsed() == kMaxScheduleStepSeconds, "a 30 s stall counts as 1 s, no immediate switch");
	for (int i = 0; i < 9; ++i) fires += c.tickSceneCycle(1.0f, true);
	check(fires == 1 && c.sceneCycleElapsed() == 0.0f, "period completes once, restarts at zero (no catch-up remainder)");

	// Manual navigation restarts the period.
	for (int i = 0; i < 8; ++i) c.tickSceneCycle(1.0f, true);
	c.noteSceneChanged();
	fires = 0;
	for (int i = 0; i < 9; ++i) fires += c.tickSceneCycle(1.0f, true);
	check(fires == 0, "manual scene change resets the cadence");

	// Disabled: never fires.
	r.flag = false; r.durationSeconds.reset();
	c.submit(r);
	fires = 0;
	for (int i = 0; i < 100; ++i) fires += c.tickSceneCycle(1.0f, true);
	check(fires == 0, "disabled scene automation never switches");
}

void test_energy_smoothing_and_encoder() {
	Controller c;
	check(!c.submit(req(Request::Kind::StepEnergy)).accepted, "encoder steps refused outside ENERGY adjustment");
	c.submit(req(Request::Kind::BeginEnergyAdjust));
	Request s = req(Request::Kind::StepEnergy);
	s.steps = 40; // far past the top
	c.submit(s);
	check(c.settings().energyTarget == 1.0f, "steps clamp at 1.0");
	s.steps = -3;
	c.submit(s);
	check(std::fabs(c.settings().energyTarget - 0.85f) < 1e-5f, "three detents down = -0.15");
	check(c.submit(req(Request::Kind::EndEnergyAdjust)).accepted && !c.energyAdjusting(), "exit adjustment");

	// Frame-rate independence: 1 s at 30 fps vs 1 s at 144 fps.
	Controller a, b;
	Request t = req(Request::Kind::SetEnergyTarget);
	t.value = 1.0f;
	a.submit(t); b.submit(t);
	for (int i = 0; i < 30; ++i) a.tickEnergy(1.0f / 30.0f);
	for (int i = 0; i < 144; ++i) b.tickEnergy(1.0f / 144.0f);
	check(std::fabs(a.energySmoothed() - b.energySmoothed()) < 1e-4f, "smoothing is frame-rate independent");
	const float expected = 1.0f - 0.5f * std::exp(-1.0f / kEnergySmoothingTau);
	check(std::fabs(a.energySmoothed() - expected) < 1e-4f, "exponential approach with tau 0.5 s");
	for (int i = 0; i < 600; ++i) a.tickEnergy(1.0f / 60.0f);
	check(a.energySmoothed() <= 1.0f && a.energySmoothed() > 0.999f, "converges to target, never overshoots");
	a.tickEnergy(-5.0f);
	check(a.energySmoothed() <= 1.0f, "negative dt ignored");
}

void test_queue_from_other_thread() {
	Controller c;
	std::thread producer([&c] {
		Request r; r.kind = Request::Kind::SetEnergyTarget; r.value = 0.2f;
		c.enqueue(r);
		Request bad; bad.kind = Request::Kind::SetEnergyTarget; bad.value = 7.0f;
		c.enqueue(bad);
		Request f; f.kind = Request::Kind::ToggleFullscreen;
		c.enqueue(f);
	});
	producer.join();
	check(c.settings().energyTarget == 0.5f, "queued requests do not apply until the runtime thread drains");
	auto results = c.drainQueue();
	check(results.size() == 3 && results[0].accepted && !results[1].accepted && results[1].code == "invalid_energy" && results[2].accepted,
		"drained in order with per-request validation");
	check(c.settings().energyTarget == 0.2f, "valid queued ENERGY applied");
	check(c.takeFullscreenToggle() && !c.takeFullscreenToggle(), "fullscreen toggle is a one-shot request");
	check(!c.settings().launchFullscreen, "one-shot toggle never changes the persistent launch preference");
}

} // namespace

void test_automation_suspension() {
	Controller c;
	Settings s;
	s.sceneAutoCycle = {true, 10.0f};
	c.load(s);
	for (int i = 0; i < 8; ++i) c.tickSceneCycle(1.0f, true);
	check(c.sceneCycleElapsed() > 7.0f, "scene period accrues normally");
	c.setAutomationSuspended(true);
	bool fired = false;
	for (int i = 0; i < 60; ++i) fired = c.tickSceneCycle(1.0f, true) || fired;
	check(!fired && c.automationSuspended(), "suspended: a minute of ticks never fires the scene cycle");
	c.setAutomationSuspended(false);
	check(c.sceneCycleElapsed() == 0.0f, "resume starts a fresh period (no catch-up)");
	check(!c.tickSceneCycle(1.0f, true), "first tick after resume does not fire");
	Request r = req(Request::Kind::SetClock24Hour);
	r.flag = false;
	check(c.submit(r).accepted && !c.settings().clock24Hour && c.takeSettingsChanged(), "SetClock24Hour is a validated, persisted setting");
	Settings loaded;
	loaded.clock24Hour = false;
	c.load(loaded);
	check(!c.settings().clock24Hour, "clock24Hour survives load()");
}

// OC-005 Stage 2: committed Orbit observations in the installation settings.
static void test_orbit_observations() {
	Controller c;
	check(c.settings().orbitA == Settings::OrbitSelection{"raw", "vib"} && c.settings().orbitB == Settings::OrbitSelection{"raw", "dom"}, "OC-006 defaults: A = raw/vib, B = raw/dom");
	{ // load: valid values survive; nothing rejected
		Settings s;
		s.orbitA = {"raw", "vib"};
		s.orbitB = {"fx", "dom"};
		check(c.load(s).empty() && c.settings().orbitA == Settings::OrbitSelection{"raw", "vib"} && c.settings().orbitB == Settings::OrbitSelection{"fx", "dom"}, "valid saved selection restores both observations");
	}
	{ // invalid saved fields fall back to the documented defaults, per field, and are reported
		Settings s;
		s.orbitA = {"banana", "vib"};
		s.orbitB = {"fx", "median"};
		const auto rejected = c.load(s);
		check(rejected.size() == 2 && rejected[0] == "orbitObservations.a.source" && rejected[1] == "orbitObservations.b.metric", "invalid orbit fields are reported by name");
		check(c.settings().orbitA == Settings::OrbitSelection{"raw", "vib"}, "A: bad source -> default raw, valid metric kept");
		check(c.settings().orbitB == Settings::OrbitSelection{"fx", "dom"}, "B: valid (legacy fx) source kept as saved, bad metric -> default dom");
		Settings empty; empty.orbitA = {"", ""}; empty.orbitB = {"", ""};
		check(c.load(empty).size() == 4 && c.settings().orbitA == Settings::OrbitSelection{"raw", "vib"} && c.settings().orbitB == Settings::OrbitSelection{"raw", "dom"}, "empty values fall back to the defaults");
	}
	c.load(Settings{});
	c.takeSettingsChanged();
	{ // committing one observation leaves the other alone and marks the settings changed (one write)
		Request r = req(Request::Kind::SetOrbitObservation);
		r.text = "raw.avg";
		check(c.submit(r).accepted && c.settings().orbitA == Settings::OrbitSelection{"raw", "avg"} && c.takeSettingsChanged(), "commit A");
		check(c.settings().orbitB == Settings::OrbitSelection{"raw", "dom"}, "B untouched by an A commit");
		r.flag = true;
		r.text = "fx.dom";
		check(c.submit(r).accepted && c.settings().orbitB == Settings::OrbitSelection{"fx", "dom"} && c.takeSettingsChanged(), "commit B");
		check(c.settings().orbitA == Settings::OrbitSelection{"raw", "avg"}, "A untouched by a B commit");
	}
	{ // re-committing the same value is accepted but writes nothing
		Request r = req(Request::Kind::SetOrbitObservation);
		r.text = "raw.avg";
		check(c.submit(r).accepted && !c.takeSettingsChanged(), "unchanged commit: no settings change, no disk write");
	}
	{ // invalid requests are rejected and change nothing
		for (const char* bad : {"", "fx", "fx.", ".avg", "xx.avg", "fx.median", "FX.AVG", "fx.avg.extra"}) {
			Request r = req(Request::Kind::SetOrbitObservation);
			r.text = bad;
			check(!c.submit(r).accepted && !c.takeSettingsChanged(), std::string("rejected: '") + bad + "'");
		}
		check(c.settings().orbitA == Settings::OrbitSelection{"raw", "avg"} && c.settings().orbitB == Settings::OrbitSelection{"fx", "dom"}, "rejected requests leave both observations as committed");
	}
	{ // unrelated settings are untouched by orbit commits
		Controller d;
		Settings s; s.clock24Hour = false; s.systemMode = "auto"; s.energyTarget = 0.75f;
		d.load(s);
		Request r = req(Request::Kind::SetOrbitObservation);
		r.text = "raw.dom";
		d.submit(r);
		check(!d.settings().clock24Hour && d.settings().energyTarget == 0.75f && d.settings().systemMode == "auto", "orbit commit leaves unrelated installation settings unchanged");
	}
}

void test_mode_cycle_and_interaction() {
	Controller c;
	check(c.settings().modeAutoCycle.enabled && c.settings().modeAutoCycle.durationSeconds == 60.0f, "default: mode cycle on, 60 s");
	Request r = req(Request::Kind::SetModeAutoCycle);
	r.flag = true; r.durationSeconds = 5.0f;
	check(!c.submit(r).accepted && c.settings().modeAutoCycle.durationSeconds == 60.0f, "mode duration below 10 s rejected");
	r.durationSeconds = 10.0f;
	check(c.submit(r).accepted && c.takeSettingsChanged(), "valid mode cycle applied and flagged for persistence");
	Request sc = req(Request::Kind::SetSceneAutoCycle); sc.flag = false;
	c.submit(sc);
	check(c.settings().modeAutoCycle.enabled && !c.settings().sceneAutoCycle.enabled, "mode policy independent of scene policy");

	int fires = 0;
	for (int i = 0; i < 599; ++i) fires += c.tickModeCycle(1.0f / 60.0f, true, true);
	check(fires == 0, "no mode step before 10 s");
	fires += c.tickModeCycle(1.0f / 60.0f, true, true);
	check(fires == 1, "exactly one mode step at 10 s");
	for (int i = 0; i < 2000; ++i) fires += c.tickModeCycle(1.0f / 60.0f, true, false);
	check(fires == 1 && c.modeCycleElapsed() == 0.0f, "scene without NextMode: period held, never fires");
	for (int i = 0; i < 2000; ++i) fires += c.tickModeCycle(1.0f / 60.0f, false, true);
	check(fires == 1, "scene not idle: never fires");

	// Interaction restarts mode and scene periods.
	Request on = req(Request::Kind::SetSceneAutoCycle); on.flag = true; on.durationSeconds = 10.0f;
	c.submit(on);
	for (int i = 0; i < 540; ++i) { c.tickModeCycle(1.0f / 60.0f, true, true); c.tickSceneCycle(1.0f / 60.0f, true); }
	c.noteInteraction();
	check(c.modeCycleElapsed() == 0.0f && c.sceneCycleElapsed() == 0.0f, "interaction restarts scene and mode periods");
	int f2 = 0;
	for (int i = 0; i < 300; ++i) f2 += c.tickModeCycle(1.0f / 60.0f, true, true) + c.tickSceneCycle(1.0f / 60.0f, true);
	check(f2 == 0, "nothing fires 5 s after an interaction");

	// Disabled = frozen; retry after a refused step is ~1 s.
	Request off = req(Request::Kind::SetModeAutoCycle); off.flag = false;
	c.submit(off);
	int f3 = 0;
	for (int i = 0; i < 4000; ++i) f3 += c.tickModeCycle(1.0f / 60.0f, true, true);
	check(f3 == 0, "mode cycle OFF freezes the mode");
	off.flag = true; c.submit(off);
	c.retryModeSoon();
	int f4 = 0;
	for (int i = 0; i < 59; ++i) f4 += c.tickModeCycle(1.0f / 60.0f, true, true);
	check(f4 == 0, "retry does not fire before ~1 s");
	for (int i = 0; i < 3; ++i) f4 += c.tickModeCycle(1.0f / 60.0f, true, true);
	check(f4 == 1, "retry fires after ~1 s");

	// Suspension (Settings page) also restarts the mode period on resume.
	c.setAutomationSuspended(true);
	for (int i = 0; i < 3000; ++i) f4 += c.tickModeCycle(1.0f / 60.0f, true, true);
	c.setAutomationSuspended(false);
	check(f4 == 1 && c.modeCycleElapsed() == 0.0f, "suspended: no firing; resume starts a fresh mode period");

	Controller d;
	Settings bad; bad.modeAutoCycle.durationSeconds = 1.0f;
	check(d.load(bad).size() == 1 && d.settings().modeAutoCycle.durationSeconds == 60.0f, "load rejects invalid mode duration, keeps default");
}

void test_brightness_controller() {
	Controller c;
	check(c.settings().brightness == 1.0f, "default brightness 100 % (absent setting preserves output)");
	// Load validation: nonfinite / out-of-range / zero are rejected and keep the default; valid arbitrary values are kept.
	for (float bad : {NAN, INFINITY, -INFINITY, 0.0f, 0.05f, 1.5f, -1.0f}) {
		Settings s; s.brightness = bad;
		auto rej = c.load(s);
		check(rej.size() == 1 && rej[0] == "brightness" && c.settings().brightness == 1.0f, "load rejects invalid brightness -> 100 %");
	}
	Settings ok; ok.brightness = 0.37f;
	check(c.load(ok).empty() && c.settings().brightness == 0.37f, "load keeps an arbitrary valid intermediate (not quantized)");

	// SetBrightness: any value 10..100 %, rejects bad input without changing state.
	Request r = req(Request::Kind::SetBrightness);
	r.value = NAN; check(!c.submit(r).accepted && c.settings().brightness == 0.37f, "SetBrightness NaN rejected");
	r.value = 0.0f; check(!c.submit(r).accepted && c.settings().brightness == 0.37f, "SetBrightness 0 rejected (reserved for sleep)");
	r.value = 1.01f; check(!c.submit(r).accepted, "SetBrightness > 1 rejected");
	r.value = 0.10f; check(c.submit(r).accepted && c.settings().brightness == 0.10f && c.takeBrightnessChanged(), "SetBrightness min accepted");
	check(!c.takeBrightnessChanged(), "takeBrightnessChanged is one-shot");
	r.value = 0.10f; c.submit(r); check(!c.takeBrightnessChanged(), "same value: no change flagged, no write");

	// StepBrightness from an off-detent value: next strictly higher / lower detent, clamped, no wrap.
	Controller d; Settings m; m.brightness = 0.47f; d.load(m);
	Request up = req(Request::Kind::StepBrightness); up.steps = +1;
	Request dn = req(Request::Kind::StepBrightness); dn.steps = -1;
	d.submit(up); check(d.settings().brightness == 0.55f, "0.47 + step -> 0.55");
	d.submit(dn); check(d.settings().brightness == 0.40f, "0.55 - step -> 0.40");
	Settings m2; m2.brightness = 0.55f; d.load(m2);
	d.submit(dn); check(d.settings().brightness == 0.40f, "on-detent down goes to the previous detent");
	for (int i = 0; i < 10; ++i) d.submit(up);
	check(d.settings().brightness == 1.0f, "ten ups clamp at 100 % (no wrap)");
	d.takeBrightnessChanged();
	d.submit(up); check(!d.takeBrightnessChanged() && d.settings().brightness == 1.0f, "step at max: accepted, unchanged, nothing persisted");
	for (int i = 0; i < 10; ++i) d.submit(dn);
	check(d.settings().brightness == 0.10f, "ten downs clamp at 10 % (no wrap, never 0)");
	check(!d.takeSettingsChanged(), "brightness does not use the immediate-save flag (persistence is debounced by the runtime)");
}

void test_appearance_schedule_and_hold() {
	Controller c;
	// Existing installations: unset (-1) until saved; the runtime seeds from the installed schedule.
	check(c.settings().lightStartMinute == -1 && c.settings().darkStartMinute == -1 && c.settings().manualHoldUntil == 0, "schedule unset by default");
	Settings s;
	check(c.load(s).empty(), "unset schedule is valid at load");
	// Saved together; identical or out-of-range pairs are rejected and change nothing.
	Request r = req(Request::Kind::SetSchedule);
	r.lightMinute = 6 * 60 + 30; r.darkMinute = 21 * 60;
	check(c.submit(r).accepted && c.takeSettingsChanged(), "valid schedule accepted + persisted flag");
	check(c.settings().lightStartMinute == 390 && c.settings().darkStartMinute == 1260, "both minutes stored");
	r.lightMinute = 600; r.darkMinute = 600;
	check(!c.submit(r).accepted && c.submit(r).code == "invalid_schedule" && c.settings().lightStartMinute == 390, "identical times rejected, old pair kept");
	r.lightMinute = 1440; r.darkMinute = 5;
	check(!c.submit(r).accepted, "out-of-range minute rejected");
	r.lightMinute = 7 * 60; r.darkMinute = 0; // Dark starts exactly at midnight (spans nothing, but legal)
	check(c.submit(r).accepted, "midnight dark start accepted");
	// Load validation: a half-set or identical saved pair is rejected as a pair.
	Settings bad; bad.lightStartMinute = 420; bad.darkStartMinute = 420;
	Controller c2;
	check(!c2.load(bad).empty() && c2.settings().lightStartMinute == -1, "identical saved pair rejected at load");
	Settings good; good.lightStartMinute = 360; good.darkStartMinute = 1200; good.manualHoldUntil = 1700000000;
	check(c2.load(good).empty() && c2.settings().darkStartMinute == 1200 && c2.settings().manualHoldUntil == 1700000000, "saved pair + hold survive load");
	// Collections: stored by stable id; a request needs >= 1 member; bad ids / duplicates rejected; unchanged -> no write.
	{
		Controller c3;
		check(c3.load(Settings()).empty() && c3.settings().collections[1].members.empty(), "collections start unseeded");
		Request r3 = req(Request::Kind::SetCollection);
		r3.collection = 1;
		r3.collectionState.members = {"neon-noir", "slime-containment"};
		r3.collectionState.pick = "neon-noir";
		r3.collectionState.stamp = 1700000000;
		r3.collectionState.bag = {"slime-containment"};
		check(c3.submit(r3).accepted && c3.takeSettingsChanged() && c3.settings().collections[1].members.size() == 2, "collection saved");
		check(c3.submit(r3).accepted && !c3.takeSettingsChanged(), "identical collection writes nothing");
		Request bad3 = r3; bad3.collectionState.members.clear();
		check(!c3.submit(bad3).accepted, "empty collection rejected (last member cannot be removed)");
		bad3 = r3; bad3.collectionState.members = {"a", "a"};
		check(!c3.submit(bad3).accepted, "duplicate member rejected");
		bad3 = r3; bad3.collectionState.members = {"Bad Id!"};
		check(!c3.submit(bad3).accepted, "malformed id rejected");
		bad3 = r3; bad3.collection = 4;
		check(!c3.submit(bad3).accepted && c3.settings().collections[1].members.size() == 2, "out-of-range collection rejected; stored one kept");
		Settings withBad;
		withBad.collections[0].members = {"ok-skin"};
		withBad.collections[2].members = {"x", "x"};
		Controller c4;
		const auto rej = c4.load(withBad);
		check(rej.size() == 1 && c4.settings().collections[0].members.size() == 1 && c4.settings().collections[2].members.empty(), "invalid collection at load falls back to unseeded, others kept");
	}
	// Interval shuffle: off by default; only the offered steps are accepted; unchanged -> no write.
	{
		Controller c5;
		check(c5.load(Settings()).empty() && c5.settings().shuffleIntervalMinutes == 0, "interval shuffle is off by default");
		Request r5 = req(Request::Kind::SetShuffleInterval);
		r5.steps = 30;
		check(c5.submit(r5).accepted && c5.takeSettingsChanged() && c5.settings().shuffleIntervalMinutes == 30, "interval 30 min accepted and persisted");
		check(c5.submit(r5).accepted && !c5.takeSettingsChanged(), "same interval writes nothing");
		r5.steps = 7;
		check(!c5.submit(r5).accepted && c5.settings().shuffleIntervalMinutes == 30, "unsupported interval rejected, old one kept");
		r5.steps = 0;
		check(c5.submit(r5).accepted && c5.settings().shuffleIntervalMinutes == 0, "interval can be switched back off");
		Settings badInterval; badInterval.shuffleIntervalMinutes = 45;
		Controller c6;
		check(!c6.load(badInterval).empty() && c6.settings().shuffleIntervalMinutes == 0, "invalid saved interval falls back to off");
		Request neg = req(Request::Kind::SetCollection);
		neg.collection = 0; neg.collectionState.members = {"a"}; neg.collectionState.slot = -1;
		check(!c6.submit(neg).accepted, "negative slot rejected");
	}
	// Hold set / clear.
	Request h = req(Request::Kind::SetManualHold);
	h.holdUntil = 1800000000;
	check(c2.submit(h).accepted && c2.settings().manualHoldUntil == 1800000000, "hold set");
	h.holdUntil = 0;
	check(c2.submit(h).accepted && c2.settings().manualHoldUntil == 0, "hold cleared");
}

int main() {
	test_brightness_controller();
	test_mode_cycle_and_interaction();
	test_orbit_observations();
	test_automation_suspension();
	test_defaults_and_load_validation();
	test_runtime_updates_validated();
	test_scene_cycle_schedule();
	test_energy_smoothing_and_encoder();
	test_queue_from_other_thread();
	test_appearance_schedule_and_hold();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed.\n";
	return g_failures == 0 ? 0 : 1;
}
