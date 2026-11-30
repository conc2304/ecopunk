// Synthetic-telemetry tests for adaptive::SceneQualityRegistry,
// adaptive::AdaptiveQualityController and the SystemVitals adapter. Bare
// compiler: no openFrameworks, no GL, no scenes, no real /proc or /sys (the
// adapter tests drive the real SystemVitals through a fake ISystemSource).
// Time is simulated; every run is deterministic.
//
// Build/run: make -C test -f Makefile.tests adaptive-quality

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "../src/AdaptiveQualityController.h"
#include "../src/AdaptiveQualityRuntime.h"
#include "../src/AdaptiveTelemetryAdapter.h"
#include "../src/RenderScaleProfiles.h"
#include "../src/SceneQualityRegistry.h"

using namespace adaptive;

namespace {

int g_total = 0;
int g_failures = 0;

#define CHECK(expr) \
	do { \
		g_total++; \
		if (!(expr)) { g_failures++; std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " << #expr << "\n"; } \
	} while (0)

const std::optional<double> kNoSensor;

SceneQualityRegistry makeRegistry() {
	SceneQualityRegistry r;
	// Registered out of order on purpose.
	r.registerScene("synthetic", {{"low", 25, true}, {"high", 100, false}, {"mid", 60, true}});
	return r;
}

// Simulated runtime: 30 samples/s of frame time, temperature every 2 s, and a
// "scene" that acknowledges according to `mode`.
struct Sim {
	enum class AckMode { Succeed, Refuse, Silent };

	AdaptiveQualityController c;
	double now = 1000.0;
	double nextTemp = 1000.0;
	AckMode mode = AckMode::Succeed;
	std::vector<Intent> intents;
	std::vector<double> times;

	explicit Sim(Config cfg = Config()) : c(cfg) {}

	uint64_t activate(const std::string& ceiling = "high", const std::string& effective = "high",
					  const std::string& scene = "synthetic") {
		const auto e = c.beginActivation(makeRegistry().profilesFor(scene), ceiling, effective, now);
		CHECK(e.has_value());
		return e.value_or(0);
	}

	// frameMs <= 0: no frame samples.
	void run(double seconds, double frameMs, std::optional<double> tempC) {
		const double end = now + seconds;
		while (now < end - 1e-9) {
			now += 1.0 / 30.0;
			Metrics m;
			if (frameMs > 0.0) m.frameTimeMs = Reading{frameMs, now};
			if (tempC && now >= nextTemp) { m.tempC = Reading{*tempC, now}; nextTemp = now + 2.0; }
			c.sample(m, now);
			if (const auto i = c.evaluate(now)) {
				intents.push_back(*i);
				times.push_back(now);
				if (i->kind != IntentKind::Exhausted && mode != AckMode::Silent) {
					const bool ok = mode == AckMode::Succeed;
					CHECK(c.acknowledge(Ack{i->epoch, i->requestId, ok, ok ? i->toProfileId : i->fromProfileId}, now));
				}
			}
		}
	}

	int count(IntentKind k) const {
		int n = 0;
		for (const auto& i : intents) if (i.kind == k) n++;
		return n;
	}
	std::string effective() const { return c.status().effectiveProfileId; }
};

constexpr double kFast = 33.3, kSlow = 60.0, kCool = 55.0, kBand = 69.0, kHot = 74.0;

void testRegistry() {
	SceneQualityRegistry r = makeRegistry();
	const SceneProfiles p = r.profilesFor("synthetic");
	CHECK(p.ordered.size() == 3);
	CHECK(p.ordered[0].id == "high" && p.ordered[1].id == "mid" && p.ordered[2].id == "low");
	CHECK(r.hasAdaptiveProfiles("synthetic"));
	CHECK(!r.hasAdaptiveProfiles("raw-video"));
	const SceneProfiles d = r.profilesFor("phosphor-contours");
	CHECK(d.sceneId == "phosphor-contours");
	CHECK(d.ordered.size() == 1 && d.ordered[0].id == kDefaultProfileId && !d.ordered[0].requiresResourceRebuild);
	CHECK(!r.registerScene("synthetic", {{"a", 1, false}}));       // already registered
	CHECK(!r.registerScene("", {{"a", 1, false}}));
	CHECK(!r.registerScene("e", {}));
	CHECK(!r.registerScene("e", {{"", 1, false}}));
	CHECK(!r.registerScene("e", {{"a", 0, false}}));
	CHECK(!r.registerScene("e", {{"a", 2, false}, {"b", 2, false}})); // equal cost
	CHECK(!r.registerScene("e", {{"a", 3, false}, {"b", 2, false}, {"a", 1, false}}));
	CHECK(!r.hasAdaptiveProfiles("e"));
}

void testInvalidActivation() {
	AdaptiveQualityController c;
	const SceneProfiles p = makeRegistry().profilesFor("synthetic");
	CHECK(!c.beginActivation(p, "nope", "high", 1.0));
	CHECK(!c.beginActivation(p, "high", "nope", 1.0));
	CHECK(!c.beginActivation(p, "high", "high", std::numeric_limits<double>::quiet_NaN()));
	CHECK(!c.status().active);
	CHECK(c.beginActivation(p, "high", "mid", 10.0).has_value());
	CHECK(!c.beginActivation(p, "high", "high", 5.0)); // time went backwards
	Config tooBig;
	tooBig.recoverWindowSeconds = 1000.0;
	AdaptiveQualityController big(tooBig);
	CHECK(!big.beginActivation(p, "high", "high", 1.0));
}

void testIsolatedSpikes() {
	Sim s;
	s.activate();
	s.run(20, kFast, kCool);
	s.run(1.0 / 30.0, 1800.0, kCool); // one enormous frame
	s.run(20, kFast, kCool);
	s.run(4, kSlow, kCool);           // a burst shorter than the window share
	s.run(30, kFast, kCool);
	CHECK(s.intents.empty());
	for (int k = 0; k < 60; ++k) { s.run(0.5, kFast, kCool); s.run(1.0 / 30.0, 200.0, kCool); } // periodic spikes
	CHECK(s.intents.empty());
}

void testWarmupIgnored() {
	Sim s;
	s.activate();
	s.run(5, 500.0, kCool); // activation hitching
	s.run(40, kFast, kCool);
	CHECK(s.intents.empty());
}

void testSustainedLoad() {
	Sim s;
	const double start = s.now;
	s.activate();
	s.run(14, kSlow, kCool);
	CHECK(s.intents.empty()); // warm-up + a not-yet-full window
	s.run(3, kSlow, kCool);
	CHECK(s.intents.size() == 1);
	if (!s.intents.empty()) {
		const Intent& i = s.intents[0];
		CHECK(i.kind == IntentKind::StepDown && i.reason == Reason::FrameTime);
		CHECK(i.fromProfileId == "high" && i.toProfileId == "mid");
		CHECK(i.sceneId == "synthetic" && i.requiresResourceRebuild);
		CHECK(s.times[0] - start >= 15.0 - 1e-6);
	}
	CHECK(s.effective() == "mid");
	s.run(120, kSlow, kCool);
	CHECK(s.count(IntentKind::StepDown) == 2);
	CHECK(s.effective() == "low");
	CHECK(s.count(IntentKind::Exhausted) == 1); // once, not every frame
	if (s.times.size() >= 2) CHECK(s.times[1] - s.times[0] >= s.c.config().stepDownDwellSeconds - 1e-6);
}

void testDefaultOnlyScene() {
	Sim s;
	s.activate(kDefaultProfileId, kDefaultProfileId, "blob-region-prototype");
	s.run(120, kSlow, kHot);
	CHECK(s.intents.size() == 1);
	CHECK(!s.intents.empty() && s.intents[0].kind == IntentKind::Exhausted && s.intents[0].requestId == 0);
	CHECK(s.effective() == kDefaultProfileId);
}

void testThermalPressure() {
	Sim s;
	s.activate();
	s.run(20, kFast, kCool);
	s.run(8, kFast, kHot); // shorter than the sustain time
	s.run(6, kFast, kCool);
	CHECK(s.intents.empty());
	s.run(14, kFast, kHot);
	CHECK(s.intents.size() == 1);
	CHECK(!s.intents.empty() && s.intents[0].kind == IntentKind::StepDown && s.intents[0].reason == Reason::Thermal);
	CHECK(s.c.thermalState(s.now) == ThermalState::Hot);
}

void testThermalHysteresis() {
	Sim s;
	s.activate();
	s.run(20, kFast, kBand); // inside the band from below: no pressure, not latched
	CHECK(s.c.thermalState(s.now) == ThermalState::Band);
	CHECK(s.intents.empty());
	s.run(14, kFast, kHot);
	CHECK(s.effective() == "mid");
	s.run(300, kFast, kBand); // falling into the band: no further step down, no recovery
	CHECK(s.intents.size() == 1);
	CHECK(s.c.thermalState(s.now) == ThermalState::Hot);
	for (int k = 0; k < 60; ++k) { s.run(4, kFast, 73.0); s.run(4, kFast, 71.0); } // flapping at the entry threshold
	CHECK(s.intents.size() == 1);
}

void testRecovery() {
	Sim s;
	s.activate();
	s.run(14, kFast, kHot);
	CHECK(s.intents.empty());
	s.run(4, kFast, kHot);
	CHECK(s.effective() == "mid");
	const double down = s.times.empty() ? 0.0 : s.times[0];
	s.run(55, kFast, kCool);
	CHECK(s.effective() == "mid"); // dwell and cool time not yet met
	s.run(15, kFast, kCool);
	CHECK(s.effective() == "high");
	CHECK(s.count(IntentKind::StepUp) == 1);
	if (s.intents.size() == 2) {
		CHECK(s.intents[1].reason == Reason::Recovery);
		CHECK(s.times[1] - down >= s.c.config().stepUpDwellSeconds - 1e-6);
	}
	s.run(300, kFast, kCool);
	CHECK(s.intents.size() == 2); // never above the ceiling
}

void testRecoveryNeedsHealthyFrames() {
	Sim s;
	s.activate("high", "mid");
	s.run(200, 40.0, kCool); // neither slow nor recovered
	CHECK(s.intents.empty());
	s.run(40, kFast, kCool);
	CHECK(s.intents.size() == 1 && s.effective() == "high");
}

void testCeiling() {
	Sim s;
	s.activate("mid", "low");
	s.run(600, kFast, kCool);
	CHECK(s.intents.size() == 1 && s.effective() == "mid");
}

void testNoSensor() {
	Sim s;
	s.activate();
	s.run(20, kSlow, kNoSensor); // frame pressure still works without a sensor
	CHECK(s.effective() == "mid");
	CHECK(s.c.thermalState(s.now) == ThermalState::Unknown);
	s.run(400, kFast, kNoSensor);
	CHECK(s.effective() == "mid"); // but recovery is withheld

	Config cfg;
	cfg.allowRecoveryWithoutThermal = true;
	Sim t(cfg);
	t.activate("high", "mid");
	t.run(70, kFast, kNoSensor);
	CHECK(t.effective() == "high");
}

void testStaleSensor() {
	Sim s;
	s.activate();
	s.run(14, kFast, kCool);
	s.run(6, kFast, kHot);        // hot, then the sensor disappears
	s.run(60, kFast, kNoSensor);
	CHECK(s.intents.empty());     // an old hot sample never ages into pressure
	CHECK(s.c.thermalState(s.now) == ThermalState::Unknown);
	s.run(6, kFast, kHot);        // the gap broke continuity: sustain restarts
	CHECK(s.intents.empty());
	s.run(8, kFast, kHot);
	CHECK(s.intents.size() == 1);
	s.run(400, kFast, kNoSensor); // lost while latched hot: no recovery
	CHECK(s.intents.size() == 1);

	Config cfg;
	cfg.allowRecoveryWithoutThermal = true;
	Sim t(cfg);
	t.activate();
	t.run(18, kFast, kHot);
	t.run(400, kFast, kNoSensor);
	CHECK(t.effective() == "mid"); // the hot latch still blocks the opt-in
}

void testRepeatedAndInvalidSamples() {
	AdaptiveQualityController c;
	c.beginActivation(makeRegistry().profilesFor("synthetic"), "high", "high", 0.0);
	const Reading oneHot{80.0, 6.0};
	int intents = 0;
	for (double t = 6.0; t < 60.0; t += 0.1) {
		Metrics m;
		m.tempC = oneHot; // same sample offered repeatedly
		m.frameTimeMs = Reading{500.0, 6.0};
		c.sample(m, t);
		if (c.evaluate(t)) intents++;
	}
	CHECK(intents == 0);
	const double nan = std::numeric_limits<double>::quiet_NaN();
	for (double t = 60.0; t < 120.0; t += 0.1) {
		Metrics m;
		m.tempC = Reading{nan, t};
		m.frameTimeMs = Reading{-5.0, t};
		c.sample(m, t);
		Metrics future;
		future.tempC = Reading{90.0, t + 100.0};
		future.frameTimeMs = Reading{500.0, t + 100.0};
		c.sample(future, t);
		if (c.evaluate(t)) intents++;
	}
	CHECK(intents == 0);
	CHECK(c.thermalState(120.0) == ThermalState::Unknown);
	CHECK(!c.evaluate(1.0)); // backwards clock: ignored
}

void testFrameStall() {
	Sim s;
	s.activate();
	s.run(12, kSlow, kCool);
	s.run(30, 0.0, kCool); // frame telemetry stops before a window's coverage is reached
	CHECK(s.intents.empty());
	s.run(7, kSlow, kCool); // resumes: the gap is not counted as evidence
	CHECK(s.intents.empty());
	s.run(5, kSlow, kCool);
	CHECK(s.intents.size() == 1);
}

void testFailureAckBoundedRetry() {
	Sim s;
	s.activate();
	s.mode = Sim::AckMode::Refuse;
	s.run(300, kSlow, kCool);
	CHECK(s.count(IntentKind::StepDown) == s.c.config().maxApplyFailures);
	CHECK(s.count(IntentKind::Exhausted) == 1);
	CHECK(s.effective() == "high");
	CHECK(s.c.status().desiredProfileId == "high");
	CHECK(s.c.status().suspended);
	if (s.times.size() >= 2) CHECK(s.times[1] - s.times[0] >= s.c.config().retryDelaySeconds - 1e-6);
	s.activate(); // a new activation gets a fresh budget
	CHECK(!s.c.status().suspended && s.c.status().consecutiveFailures == 0);
	s.mode = Sim::AckMode::Succeed;
	s.run(20, kSlow, kCool);
	CHECK(s.effective() == "mid");
}

void testAckTimeoutAndDesiredEffective() {
	Sim s;
	s.activate();
	s.mode = Sim::AckMode::Silent;
	while (s.intents.empty() && s.now < 1100.0) s.run(1.0 / 30.0, kSlow, kCool);
	CHECK(s.intents.size() == 1);
	CHECK(s.c.status().pending);
	CHECK(s.c.status().desiredProfileId == "mid" && s.c.status().effectiveProfileId == "high");
	s.run(1.0, kSlow, kCool);
	CHECK(s.intents.size() == 1); // one outstanding request at a time
	s.run(2.0, kSlow, kCool);
	CHECK(!s.c.status().pending && s.c.status().consecutiveFailures == 1);
	CHECK(s.c.status().desiredProfileId == "high");
	if (!s.intents.empty()) {
		const Intent first = s.intents[0];
		// A late success corrects what is effective but does not erase the failure.
		CHECK(s.c.acknowledge(Ack{first.epoch, first.requestId, true, "mid"}, s.now));
		CHECK(s.effective() == "mid" && s.c.status().consecutiveFailures == 1);
		CHECK(!s.c.acknowledge(Ack{first.epoch, first.requestId, true, "mid"}, s.now)); // duplicate
	}
	s.run(300, kSlow, kCool);
	CHECK(s.c.status().suspended);
	CHECK(s.count(IntentKind::StepDown) == 2);
}

void testMismatchedAck() {
	Sim s;
	s.activate();
	s.mode = Sim::AckMode::Silent;
	while (s.intents.empty() && s.now < 1100.0) s.run(1.0 / 30.0, kSlow, kCool);
	if (s.intents.empty()) { CHECK(false); return; }
	const Intent i = s.intents[0];
	CHECK(!s.c.acknowledge(Ack{i.epoch, i.requestId + 1, true, "mid"}, s.now));
	// The scene fell back to something else: believe it, and count a failure.
	CHECK(s.c.acknowledge(Ack{i.epoch, i.requestId, true, "low"}, s.now));
	CHECK(s.effective() == "low" && s.c.status().consecutiveFailures == 1);

	Sim t;
	t.activate();
	t.mode = Sim::AckMode::Silent;
	while (t.intents.empty() && t.now < 1100.0) t.run(1.0 / 30.0, kSlow, kCool);
	if (t.intents.empty()) { CHECK(false); return; }
	CHECK(t.c.acknowledge(Ack{t.intents[0].epoch, t.intents[0].requestId, true, "bogus"}, t.now));
	CHECK(t.effective() == "high" && t.c.status().consecutiveFailures == 1);
}

void testReactivationEpoch() {
	Sim s;
	const uint64_t first = s.activate();
	s.mode = Sim::AckMode::Silent;
	while (s.intents.empty() && s.now < 1100.0) s.run(1.0 / 30.0, kSlow, kCool);
	if (s.intents.empty()) { CHECK(false); return; }
	const Intent old = s.intents[0];
	const uint64_t second = s.activate();
	CHECK(second > first);
	CHECK(!s.c.status().pending && s.effective() == "high");
	CHECK(!s.c.acknowledge(Ack{old.epoch, old.requestId, true, "mid"}, s.now));
	CHECK(s.effective() == "high");

	// Frame evidence does not carry over, and old-activation samples are rejected.
	Sim t;
	t.activate();
	t.run(14, kSlow, kCool);
	t.activate();
	t.run(14, kSlow, kCool);
	CHECK(t.intents.empty());
	t.run(3, kSlow, kCool);
	CHECK(t.intents.size() == 1 && t.intents[0].epoch == 2);

	t.c.endActivation();
	CHECK(!t.c.status().active);
	t.run(120, kSlow, kHot);
	CHECK(t.intents.size() == 1);
}

void testRateLimit() {
	Config cfg;
	cfg.stepDownDwellSeconds = 12.0;
	cfg.stepUpDwellSeconds = 32.0;
	cfg.thermalRecoverSeconds = 10.0;
	Sim s(cfg);
	s.activate();
	for (int k = 0; k < 6; ++k) { s.run(20, kSlow, kCool); s.run(40, kFast, kCool); } // 360 s of oscillating load
	int changes = s.count(IntentKind::StepDown) + s.count(IntentKind::StepUp);
	CHECK(changes <= cfg.maxTransitionsPerWindow);
	CHECK(s.count(IntentKind::StepUp) >= 1);
	// The budget survives reactivation: scene switching does not refund it.
	const size_t before = s.intents.size();
	s.activate("high", "mid");
	s.run(100, kFast, kCool);
	CHECK(s.intents.size() == before);
	// Any 600 s span holds at most the budget, over a long run.
	for (int k = 0; k < 30; ++k) { s.run(20, kSlow, kCool); s.run(40, kFast, kCool); }
	std::vector<double> t;
	for (size_t i = 0; i < s.intents.size(); ++i) if (s.intents[i].kind != IntentKind::Exhausted) t.push_back(s.times[i]);
	CHECK(t.size() > static_cast<size_t>(cfg.maxTransitionsPerWindow)); // the budget does refill
	for (size_t i = cfg.maxTransitionsPerWindow; i < t.size(); ++i) {
		CHECK(t[i] - t[i - cfg.maxTransitionsPerWindow] >= cfg.rateWindowSeconds - 1e-6);
	}
}

void testReservedStepDown() {
	Config cfg;
	cfg.maxTransitionsPerWindow = 2;
	Sim s(cfg);
	s.activate();
	s.run(20, kSlow, kCool); // down (1 of 2)
	s.run(200, kFast, kCool);
	CHECK(s.count(IntentKind::StepUp) == 0); // the last slot is kept for a step down
	s.run(30, kSlow, kCool);
	CHECK(s.count(IntentKind::StepDown) == 2);
	s.run(60, kSlow, kCool);
	CHECK(s.count(IntentKind::Exhausted) == 1);
}

void testDeterminism() {
	auto trace = [] {
		Sim s;
		s.activate();
		s.run(40, kSlow, kHot);
		s.run(200, kFast, kCool);
		std::string out;
		for (size_t i = 0; i < s.intents.size(); ++i) {
			out += std::to_string(static_cast<int>(s.intents[i].kind)) + s.intents[i].toProfileId + "@" + std::to_string(s.times[i]) + ";";
		}
		return out;
	};
	const std::string a = trace();
	CHECK(!a.empty());
	CHECK(a == trace());
}

// Zones: only "gpu-thermal" counts. findThermalZone() answers by name.
class FakeSource : public sysvitals::ISystemSource {
public:
	bool hasGpuZone = true;
	bool readable = true;
	int milliC = 74000;
	size_t readProcStat(char*, size_t) override { return 0; }
	size_t readSelfStatus(char*, size_t) override { return 0; }
	int findThermalZone(const char* wanted) override { return hasGpuZone && std::strcmp(wanted, "gpu-thermal") == 0 ? 1 : -1; }
	size_t readThermalType(int, char* b, size_t cap) override { return static_cast<size_t>(std::snprintf(b, cap, "gpu-thermal\n")); }
	size_t readThermalTemp(int, char* b, size_t cap) override {
		return readable ? static_cast<size_t>(std::snprintf(b, cap, "%d\n", milliC)) : 0;
	}
};

void testAdapter() {
	FakeSource src;
	sysvitals::SystemVitals vitals(&src);
	vitals.update(100.0, 30.0f, 33.3f);
	Metrics m = metricsFromVitals(vitals, 41.0, 100.0);
	CHECK(m.frameTimeMs && m.frameTimeMs->value == 41.0 && m.frameTimeMs->sampleTime == 100.0);
	CHECK(m.tempC && std::fabs(m.tempC->value - 74.0) < 1e-4 && m.tempC->sampleTime == 100.0);
	CHECK(!metricsFromVitals(vitals, 0.0, 100.0).frameTimeMs);

	// Sensor goes unreadable: the old reading keeps its old time and ages out.
	src.readable = false;
	for (double t = 100.5; t <= 120.0; t += 0.5) vitals.update(t, 30.0f, 33.3f);
	m = metricsFromVitals(vitals, 33.3, 120.0);
	CHECK(m.tempC && m.tempC->sampleTime == 100.0);
	AdaptiveQualityController c;
	c.beginActivation(makeRegistry().profilesFor("synthetic"), "high", "high", 120.0);
	c.sample(m, 120.0);
	CHECK(c.thermalState(120.0) == ThermalState::Unknown);

	// No GPU zone (CPU/SoC zones may exist): no temperature at all.
	FakeSource none;
	none.hasGpuZone = false;
	sysvitals::SystemVitals bare(&none);
	bare.update(100.0, 30.0f, 33.3f);
	CHECK(!metricsFromVitals(bare, 33.3, 100.0).tempC);

	// End to end: sustained hot readings through SystemVitals trigger once.
	FakeSource hot;
	sysvitals::SystemVitals v(&hot);
	AdaptiveQualityController e;
	e.beginActivation(makeRegistry().profilesFor("synthetic"), "high", "high", 200.0);
	int downs = 0;
	for (double t = 200.0; t < 220.0; t += 1.0 / 30.0) {
		v.update(t, 30.0f, 33.3f);
		e.sample(metricsFromVitals(v, 33.3, t), t);
		if (const auto i = e.evaluate(t)) {
			if (i->kind == IntentKind::StepDown && i->reason == Reason::Thermal) downs++;
			e.acknowledge(Ack{i->epoch, i->requestId, true, i->toProfileId}, t);
		}
	}
	CHECK(downs == 1);
}

// -- Ceiling ------------------------------------------------------------------

void testCeilingDownshift() {
	Sim s;
	s.activate("mid", "high"); // effective above the ceiling
	s.run(0.2, kFast, kNoSensor);
	CHECK(s.intents.size() == 1 && s.effective() == "mid"); // no warm-up, dwell, load or sensor needed
	CHECK(!s.intents.empty() && s.intents[0].reason == Reason::Ceiling && s.intents[0].kind == IntentKind::StepDown);
	s.run(200, kFast, kCool);
	CHECK(s.intents.size() == 1);

	CHECK(s.c.setCeiling("low", s.now));
	s.run(0.2, kFast, kCool);
	CHECK(s.effective() == "low" && s.intents.size() == 2);
	CHECK(!s.c.setCeiling("nope", s.now));

	const double raised = s.now;
	CHECK(s.c.setCeiling("high", s.now));
	s.run(59, kFast, kCool);
	CHECK(s.effective() == "low"); // raising never promotes immediately
	s.run(5, kFast, kCool);
	CHECK(s.effective() == "mid" && s.times.back() - raised >= s.c.config().stepUpDwellSeconds - 1e-6);

	Sim t; // without thermal evidence a raised ceiling promotes nothing
	t.activate("low", "low");
	t.run(100, kFast, kNoSensor);
	t.c.setCeiling("high", t.now);
	t.run(600, kFast, kNoSensor);
	CHECK(t.intents.empty());
}

void testCeilingDoesNotSpendBudget() {
	Config cfg;
	cfg.maxTransitionsPerWindow = 2;
	Sim s(cfg);
	s.activate("high", "high");
	for (int k = 0; k < 5; ++k) { // five forced downshifts (the ups are ordinary recoveries, never reached here)
		s.c.setCeiling("mid", s.now);
		s.run(0.2, kFast, kCool);
		s.activate("high", "high");
	}
	CHECK(s.count(IntentKind::StepDown) == 5);
	s.run(20, kSlow, kCool);
	CHECK(s.count(IntentKind::StepDown) == 6); // a load-driven step is still allowed
}

void testCeilingCancelsPendingAndBoundedFailure() {
	Sim s;
	s.activate("high", "mid");
	s.mode = Sim::AckMode::Silent;
	while (s.intents.empty() && s.now < 1200.0) s.run(1.0 / 30.0, kFast, kCool);
	if (s.intents.empty()) { CHECK(false); return; }
	const Intent up = s.intents[0];
	CHECK(up.kind == IntentKind::StepUp && s.c.isPending(up.epoch, up.requestId));
	s.c.setCeiling("mid", s.now);
	CHECK(!s.c.isPending(up.epoch, up.requestId) && !s.c.status().pending);
	CHECK(!s.c.acknowledge(Ack{up.epoch, up.requestId, true, "high"}, s.now));

	Sim f;
	f.activate("mid", "high");
	f.mode = Sim::AckMode::Refuse;
	f.run(200, kFast, kCool);
	CHECK(f.count(IntentKind::StepDown) == 2);
	CHECK(f.count(IntentKind::Exhausted) == 1 && f.intents.back().reason == Reason::Ceiling);
	CHECK(f.effective() == "high");
}

void testRetryBackoff() {
	Config cfg;
	cfg.maxApplyFailures = 4;
	Sim s(cfg);
	s.activate("mid", "high");
	s.mode = Sim::AckMode::Refuse;
	s.run(400, kFast, kCool);
	CHECK(s.count(IntentKind::StepDown) == 4);
	if (s.times.size() >= 4) {
		CHECK(std::fabs((s.times[1] - s.times[0]) - 20.0) < 0.1);
		CHECK(std::fabs((s.times[2] - s.times[1]) - 40.0) < 0.1);
		CHECK(std::fabs((s.times[3] - s.times[2]) - 80.0) < 0.1);
	}
}

// -- Runtime coordinator --------------------------------------------------------

struct FakeTarget : QualityTarget {
	std::string effective = "original";
	bool available = true;
	bool fail = false;
	int applies = 0;
	bool qualityTiersAvailable(std::string& why) const override { if (!available) why = "no tiers"; return available; }
	std::string effectiveQualityProfile() const override { return effective; }
	bool applyQualityProfile(const std::string& id) override { applies++; if (fail) return false; effective = id; return true; }
};

struct Run {
	FakeTarget target;
	std::vector<std::string> log;
	AdaptiveQualityRuntime r;
	double now = 100.0, nextTemp = 100.0;
	std::string scene = "phosphor-contours", setting = "dynamic";
	bool live = true;
	uint64_t serial = 1;

	static Config fast() {
		Config c = AdaptiveQualityRuntime::defaultRuntimeConfig();
		c.maxTransitionsPerWindow = 100;
		return c;
	}
	explicit Run(Config c = fast(), bool dynamicAllowed = true) : r(c, [this](bool, const std::string& m) { log.push_back(m); }, dynamicAllowed) {
		CHECK(r.registerScene("phosphor-contours", {{"original", 100, true}, {"balanced", 56, true}, {"performance", 25, true}},
			{{"original", "original"}, {"balanced", "balanced"}, {"performance", "performance"}}, &target));
	}
	void frame(double frameMs, std::optional<double> temp) {
		now += 1.0 / 30.0;
		r.beginFrame(scene, live, serial, setting, now);
		Metrics m;
		if (frameMs > 0) m.frameTimeMs = Reading{frameMs, now};
		if (temp && now >= nextTemp) { m.tempC = Reading{*temp, now}; nextTemp = now + 2.0; }
		r.endFrame(m, now);
	}
	void run(double seconds, double frameMs, std::optional<double> temp) {
		for (double end = now + seconds; now < end - 1e-9;) frame(frameMs, temp);
	}
	bool untilPending(double frameMs) {
		for (int i = 0; i < 30 * 200 && !r.snapshot().pending; ++i) frame(frameMs, kCool);
		return r.snapshot().pending;
	}
	bool logged(const std::string& s) const {
		for (const auto& m : log) if (m.find(s) != std::string::npos) return true;
		return false;
	}
};

void testRuntimeCycles() {
	Run t;
	for (int k = 0; k < 12; ++k) {
		t.run(20, kSlow, kCool);
		CHECK(t.target.effective == "balanced" && t.r.snapshot().effectiveProfileId == "balanced");
		t.run(75, kFast, kCool);
		CHECK(t.target.effective == "original");
	}
	CHECK(t.r.counters().applied == 24 && t.r.counters().failed == 0 && t.r.counters().invalidated == 0);
}

void testRuntimeRequestedVersusEffective() {
	Run t;
	CHECK(t.untilPending(kSlow));
	CHECK(t.r.snapshot().requestedProfileId == "balanced" && t.r.snapshot().effectiveProfileId == "original");
	CHECK(t.r.snapshot().ceilingProfileId == "original" && t.target.applies == 0); // not executed in the deciding frame
	t.frame(kSlow, kCool);
	CHECK(t.target.applies == 1 && !t.r.snapshot().pending && t.r.snapshot().effectiveProfileId == "balanced");
}

void testRuntimeDeactivationWhilePending() {
	Run t;
	CHECK(t.untilPending(kSlow));
	t.live = false;
	t.frame(kSlow, kCool);
	CHECK(t.target.applies == 0 && t.target.effective == "original" && t.r.counters().invalidated == 1);
	CHECK(t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Idle);

	Run u; // a new instance of the same scene never receives the old request
	CHECK(u.untilPending(kSlow));
	u.serial = 2;
	u.frame(kSlow, kCool);
	CHECK(u.target.applies == 0 && u.r.counters().invalidated == 1);

	Run v; // the scene becomes incompatible
	CHECK(v.untilPending(kSlow));
	v.target.available = false;
	v.frame(kSlow, kCool);
	CHECK(v.target.applies == 0 && v.r.counters().invalidated == 1);
	CHECK(v.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Disabled && v.r.snapshot().reason == "no tiers");

	Run w; // process exit
	CHECK(w.untilPending(kSlow));
	w.r.shutdown();
	CHECK(w.target.applies == 0 && w.r.counters().invalidated == 1);
}

void testRuntimeFixedSettings() {
	Run t;
	for (const char* v : {"balanced", "performance", "original"}) {
		t.setting = v;
		t.frame(kFast, kCool);
		CHECK(t.target.effective == v && t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Fixed); // applied at once
		const int applies = t.target.applies;
		t.run(200, kSlow, kHot);
		t.run(200, kFast, kCool);
		CHECK(t.target.effective == v && t.target.applies == applies); // load, heat and health change nothing
	}
	CHECK(t.r.counters().suppressedCooldown == 0);

	t.setting = "performance";
	t.serial = 2;
	t.frame(kFast, kCool);
	t.target.effective = "original"; // a new instance reporting another level is pinned again
	t.serial = 3;
	t.frame(kFast, kCool);
	CHECK(t.target.effective == "performance");

	t.setting = "turbo";
	const int applies = t.target.applies;
	t.run(5, kSlow, kHot);
	CHECK(t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Disabled && t.target.applies == applies);

	Run f; // a failing fixed choice is tried once, not every frame
	f.target.fail = true;
	f.setting = "balanced";
	f.run(60, kFast, kCool);
	CHECK(f.target.applies == 1 && f.r.counters().failed == 1 && f.r.snapshot().effectiveProfileId == "original");

	Run q; // a fixed choice drops a queued dynamic request
	CHECK(q.untilPending(kSlow));
	q.setting = "original";
	q.frame(kSlow, kCool);
	CHECK(q.target.applies == 0 && q.target.effective == "original" && q.r.counters().invalidated == 1);
}

void testRuntimeDynamicAfterFixed() {
	Run t;
	t.setting = "performance";
	t.frame(kFast, kNoSensor);
	t.setting = "dynamic";
	t.frame(kFast, kNoSensor);
	CHECK(t.target.effective == "original" && t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Active); // no sensor needed

	Run u; // pinned, then another scene, then dynamic: still starts at the top
	u.setting = "balanced";
	u.frame(kFast, kCool);
	u.scene = "raw-video";
	u.setting = "dynamic";
	u.frame(kFast, kCool);
	CHECK(u.target.effective == "balanced");
	u.scene = "phosphor-contours";
	u.serial = 2;
	u.frame(kFast, kCool);
	CHECK(u.target.effective == "original");

	Run v; // a level reached by dynamic itself is retained across reactivation
	v.run(20, kSlow, kCool);
	CHECK(v.target.effective == "balanced");
	v.serial = 2;
	v.run(1, kFast, kCool);
	CHECK(v.target.effective == "balanced");

	Run w; // sustained load walks down to the cheapest profile and back up
	w.run(60, kSlow, kCool);
	CHECK(w.target.effective == "performance" && w.r.counters().suppressedCooldown == 1);
	w.run(200, kFast, kCool);
	CHECK(w.target.effective == "original");

	Run x; // a level outside the eligible set is replaced by the top one, once
	x.target.effective = "custom";
	x.frame(kFast, kCool);
	CHECK(x.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Active && x.target.effective == "original" && x.target.applies == 1);
	Run y; // if that fails: unavailable, left as it is, not retried
	y.target.effective = "custom";
	y.target.fail = true;
	y.run(60, kSlow, kCool);
	CHECK(y.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Disabled && y.target.applies == 1 && y.target.effective == "custom");
	x.setting = "balanced";
	x.frame(kFast, kCool);
	CHECK(x.target.effective == "balanced");

	Run off(Run::fast(), false); // rollback: dynamic inert, fixed still applies
	off.run(120, kSlow, kHot);
	CHECK(off.target.applies == 0 && off.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Disabled);
	off.setting = "performance";
	off.frame(kFast, kCool);
	CHECK(off.target.effective == "performance");
}

void testRuntimeFailureBounded() {
	Run t;
	t.target.fail = true;
	t.run(600, kSlow, kCool);
	CHECK(t.target.applies == 2 && t.r.counters().failed == 2 && t.r.snapshot().suspended);
	CHECK(t.r.snapshot().effectiveProfileId == "original");
	CHECK(t.r.counters().suppressedCooldown == 1 && t.logged("cooldown SUPPRESSED"));
}

void testRuntimeDefaultOnlyScene() {
	Run t;
	t.scene = "raw-video";
	for (const char* s : {"original", "balanced", "performance"}) {
		t.setting = s;
		t.run(60, kFast, kCool);
		const auto& snap = t.r.snapshot();
		CHECK(snap.mode == AdaptiveQualityRuntime::Mode::Fixed && snap.effectiveProfileId == kDefaultProfileId);
		CHECK(snap.fallback == (std::string(s) != "original") && !snap.experimental);
	}
	CHECK(t.r.counters().fallbacks == 2 && t.logged("(fallback)"));
	t.setting = "dynamic";
	t.run(60, kFast, kCool);
	CHECK(t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Active);
	CHECK(t.r.snapshot().effectiveProfileId == kDefaultProfileId);
	t.run(60, kSlow, kHot);
	CHECK(t.target.applies == 0 && t.r.counters().requests == 0);
	CHECK(t.r.counters().suppressedCooldown == 1);
}

// The two exploratory ROCK Pi rates, held constant per profile: 19.07 FPS at 640x360,
// 20.76 FPS at 480x270. Policy behaviour only; says nothing about hardware.
void testRuntimeMeasuredRates() {
	Run t(AdaptiveQualityRuntime::defaultRuntimeConfig());
	for (int i = 0; i < 30000; ++i) {
		const double ms = t.target.effective == "original" ? 1000.0 / 19.07 : 1000.0 / 20.76;
		t.frame(ms, kCool);
	}
	CHECK(t.target.effective == "performance" && t.target.applies == 2); // 48.2 ms is still "slow": steps again, then stays
	CHECK(t.r.counters().suppressedCooldown == 1);
}

void testRuntimeMissingThermal() {
	Run t;
	t.run(20, kSlow, kNoSensor);
	CHECK(t.target.effective == "balanced");
	t.run(600, kFast, kNoSensor);
	CHECK(t.target.effective == "balanced"); // unknown is not cool
	t.run(75, kFast, kCool);
	CHECK(t.target.effective == "original");
}

// -- Mode-aware capabilities ----------------------------------------------------

void testRegistryCapabilities() {
	SceneQualityRegistry r;
	CHECK(!r.registerCapability("s", "a", {{"x", 1}})); // scene first
	CHECK(r.registerScene("s", {{"original", 100}}));
	CHECK(!r.registerCapability("s", "", {{"x", 1}}) && !r.registerCapability("s", "a", {}));
	CHECK(r.registerCapability("s", "a", {{"low", 50}, {"original", 100}, {"hidden", 10, false, false}}));
	CHECK(!r.registerCapability("s", "a", {{"x", 1}}));
	CHECK(r.profilesFor("s", "a").ordered.size() == 3 && r.profilesFor("s", "a").ordered.front().id == "original");
	CHECK(r.profilesFor("s", "a").eligibleOnly().ordered.size() == 2);
	CHECK(r.profilesFor("s", "other").ordered.size() == 1 && r.profilesFor("s").ordered.size() == 1);
	CHECK(r.hasAdaptiveProfiles("s", "a") && !r.hasAdaptiveProfiles("s", "other"));
}

void testResolveTier() {
	const std::map<std::string, std::string> map{{"original", "hi"}, {"balanced", "mid"}, {"performance", "low"}};
	auto check = [&](std::vector<QualityProfile> p, const char* want, const char* got, bool fallback) {
		const Resolution r = resolveTier(SceneProfiles{"s", std::move(p)}, map, want);
		CHECK(r.available && r.profileId == got && r.fallback == fallback);
	};
	check({{"hi", 3}, {"mid", 2}, {"low", 1}}, "balanced", "mid", false);
	check({{"hi", 3}, {"low", 1}}, "balanced", "low", true);     // next one below
	check({{"hi", 3}, {"mid", 2}}, "performance", "mid", true);  // nothing at or below: cheapest
	check({{"hi", 3}}, "performance", "hi", true);               // single tier
	check({{"mid", 2}, {"low", 1}}, "original", "mid", true);    // best below the request
	check({{"low", 1}}, "original", "low", true);
	CHECK(!resolveTier(SceneProfiles{"s", {}}, map, "original").available);
	CHECK(!resolveTier(SceneProfiles{"s", {{"hi", 3}}}, map, "turbo").available);
}

// Like Optical Lens: reduced profiles exist in some modes only.
struct ModeTarget : QualityTarget {
	std::string mode = "rich", requested = "original";
	bool fail = false;
	int applies = 0, refused = 0;
	bool supports() const { return mode == "rich" || mode == "rich2"; }
	bool qualityTiersAvailable(std::string&) const override { return true; }
	std::string qualityCapabilityKey() const override { return mode; }
	std::string effectiveQualityProfile() const override { return supports() ? requested : std::string("original"); }
	bool applyQualityProfile(const std::string& id) override {
		applies++;
		if (!supports() && id != "original") { refused++; return false; }
		if (fail) return false;
		requested = id;
		return true;
	}
};

struct ModeRun {
	ModeTarget target;
	std::vector<std::string> log;
	AdaptiveQualityRuntime r;
	double now = 100.0, nextTemp = 100.0;
	std::string setting = "dynamic";
	explicit ModeRun(bool eligible = true) : r(Run::fast(), [this](bool, const std::string& m) { log.push_back(m); }) {
		CHECK(r.registerScene("lens", {{"original", 100}}, {{"original", "original"}, {"balanced", "balanced"}, {"performance", "aggressive"}}, &target));
		for (const char* m : {"rich", "rich2"}) {
			CHECK(r.registerCapability("lens", m, {{"original", 100}, {"balanced", 75, false, eligible, true}, {"aggressive", 50, false, eligible, true}}));
		}
	}
	// `switchTo`: the scene changes mode inside its update, between beginFrame and the draw.
	void frame(double frameMs, std::optional<double> temp, const char* switchTo = nullptr) {
		now += 1.0 / 30.0;
		r.beginFrame("lens", true, 1, setting, now);
		if (switchTo) target.mode = switchTo;
		r.afterSceneUpdate(now);
		Metrics m;
		if (frameMs > 0) m.frameTimeMs = Reading{frameMs, now};
		if (temp && now >= nextTemp) { m.tempC = Reading{*temp, now}; nextTemp = now + 2.0; }
		r.endFrame(m, now);
	}
	void run(double seconds, double frameMs, std::optional<double> temp) {
		for (double end = now + seconds; now < end - 1e-9;) frame(frameMs, temp);
	}
};

void testModeFixed() {
	ModeRun t;
	t.setting = "performance";
	t.frame(kFast, kCool);
	CHECK(t.target.effectiveQualityProfile() == "aggressive" && !t.r.snapshot().fallback && t.r.snapshot().experimental);
	t.frame(kFast, kCool, "plain"); // reconciled before the draw of the same frame
	CHECK(t.r.snapshot().capability == "plain" && t.r.snapshot().effectiveProfileId == "original");
	CHECK(t.r.snapshot().fallback && t.r.snapshot().requestedProfileId == "original" && !t.r.snapshot().experimental);
	const int applies = t.target.applies;
	t.run(30, kSlow, kHot);
	CHECK(t.target.applies == applies && t.target.refused == 0 && t.r.counters().failed == 0 && t.r.counters().fallbacks == 1);
	CHECK(t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Fixed);
	t.frame(kFast, kCool, "rich");
	CHECK(t.r.snapshot().effectiveProfileId == "aggressive" && !t.r.snapshot().fallback);
	t.setting = "balanced";
	t.frame(kFast, kCool);
	CHECK(t.target.requested == "balanced");
	t.setting = "original";
	t.frame(kFast, kCool, "plain");
	t.frame(kFast, kCool, "rich2");
	CHECK(t.target.effectiveQualityProfile() == "original" && !t.r.snapshot().fallback);
}

void testModeDynamic() {
	ModeRun t;
	t.run(20, kSlow, kCool);
	CHECK(t.target.requested == "balanced");
	t.frame(kFast, kCool, "plain"); // single tier: still adapting, nothing applied, level retained
	const int applies = t.target.applies;
	t.run(60, kSlow, kHot);
	CHECK(t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Active && t.r.snapshot().effectiveProfileId == "original");
	CHECK(t.target.applies == applies && t.r.counters().failed == 0 && t.r.counters().suppressedCooldown >= 1);
	t.frame(kSlow, kHot, "rich");
	CHECK(t.r.snapshot().effectiveProfileId == "balanced");
	t.run(8, kSlow, kHot); // heat that built up elsewhere still counts after the 5 s warm-up
	CHECK(t.target.requested == "aggressive");
}

void testModeCancelsPending() {
	ModeRun t;
	for (int i = 0; i < 3000 && !t.r.snapshot().pending; ++i) t.frame(kSlow, kCool);
	CHECK(t.r.snapshot().pending);
	t.frame(kSlow, kCool, "plain"); // executes at beginFrame in the old mode...
	CHECK(t.target.requested == "balanced");
	ModeRun u; // ...unless the mode changed first
	for (int i = 0; i < 3000 && !u.r.snapshot().pending; ++i) u.frame(kSlow, kCool);
	u.target.mode = "rich2";
	u.frame(kSlow, kCool);
	CHECK(u.target.applies == 0 && u.r.counters().invalidated == 1 && !u.r.snapshot().pending);
	u.run(4, kSlow, kCool);
	CHECK(u.target.applies == 0); // fresh frame evidence and warm-up
	u.run(20, kSlow, kCool);
	CHECK(u.target.requested == "balanced");
}

void testModeFailureVersusUnsupported() {
	ModeRun t;
	t.target.fail = true;
	t.run(300, kSlow, kCool);
	CHECK(t.target.applies == 2 && t.r.snapshot().suspended && t.r.counters().failed == 2);
	t.frame(kSlow, kCool, "plain");
	t.frame(kSlow, kCool, "rich");
	t.run(120, kSlow, kCool);
	CHECK(t.target.applies == 2 && t.r.snapshot().suspended); // mode changes do not refund the budget
}

void testModeCandidatesNotEligible() {
	ModeRun t(false);
	t.setting = "performance";
	t.run(5, kSlow, kCool);
	CHECK(t.target.applies == 0 && t.r.snapshot().fallback && t.r.snapshot().effectiveProfileId == "original" && t.r.snapshot().eligibleProfiles == 1);
	t.setting = "dynamic";
	t.run(120, kSlow, kHot);
	CHECK(t.target.applies == 0 && t.r.snapshot().mode == AdaptiveQualityRuntime::Mode::Active);

	AdaptiveQualityRuntime none; // nothing eligible at all: unavailable, untouched
	ModeTarget target;
	CHECK(none.registerScene("lens", {{"original", 100, false, false, false}}, {{"original", "original"}}, &target));
	for (const char* s : {"dynamic", "original", "performance"}) {
		none.beginFrame("lens", true, 1, s, 1.0);
		CHECK(none.snapshot().mode == AdaptiveQualityRuntime::Mode::Disabled && none.snapshot().reason == "no eligible profile");
	}
	CHECK(target.applies == 0);
}

void testControllerCapabilityChange() {
	Config cfg;
	cfg.maxTransitionsPerWindow = 1;
	AdaptiveQualityController c(cfg);
	const SceneProfiles two{"s", {{"hi", 2}, {"lo", 1}}}, one{"s", {{"hi", 2}}};
	CHECK(c.changeCapability(two, "hi", "hi", 1.0).has_value()); // inactive: begins
	double now = 1.0;
	std::optional<Intent> intent;
	while (!intent && now < 60) { now += 0.5; c.sample(Metrics{std::nullopt, Reading{80.0, now}}, now); intent = c.evaluate(now); }
	CHECK(intent && intent->reason == Reason::Thermal);
	const auto epoch = c.changeCapability(one, "hi", "hi", now);
	CHECK(epoch && *epoch != intent->epoch && !c.status().pending && c.status().hotLatched);
	CHECK(!c.acknowledge(Ack{intent->epoch, intent->requestId, true, "lo"}, now));
	CHECK(!c.changeCapability(two, "hi", "unknown", now).has_value());
}

} // namespace

// Mosaic / Shred render-scale profiles: sizes, ordering, and the runtime with a scene-wide list keyed by mode.
void testRenderScaleProfiles() {
	const renderscale::Size native{1280, 720};
	CHECK(renderscale::sizeFor("original", native) == native);
	CHECK((renderscale::sizeFor("balanced", native) == renderscale::Size{960, 540}));
	CHECK((renderscale::sizeFor("performance", native) == renderscale::Size{640, 360}));
	CHECK(renderscale::sizeFor("aggressive", native).width == 0);
	CHECK(renderscale::profileFor({960, 540}, native) == "balanced");
	CHECK(renderscale::profileFor({800, 450}, native).empty());

	struct ModeTarget : FakeTarget {
		std::string key = "a";
		std::string qualityCapabilityKey() const override { return key; }
	} target;
	std::vector<std::string> log;
	AdaptiveQualityRuntime r(Run::fast(), [&](bool, const std::string& m) { log.push_back(m); });
	CHECK(r.registerScene("mosaic-assembly", renderscale::profiles(), renderscale::profileBySetting(), &target));
	double now = 100.0;
	for (const char* mode : {"a", "b"}) { // every mode gets the same three profiles without per-mode registration
		target.key = mode;
		for (const char* setting : {"performance", "balanced", "original"}) {
			r.beginFrame("mosaic-assembly", true, 1, setting, now += 1.0);
			const auto& n = r.snapshot();
			CHECK(n.mode == AdaptiveQualityRuntime::Mode::Fixed && n.effectiveProfileId == setting && !n.fallback);
			CHECK(n.eligibleProfiles == 3 && n.experimental && n.capability == mode);
		}
	}
	// A scene that was not registered (its opt-in is off) only ever reports the default profile.
	r.beginFrame("shred-reconstruction", true, 2, "performance", now += 1.0);
	CHECK(r.snapshot().effectiveProfileId == kDefaultProfileId && r.snapshot().fallback);
}

int main() {
	testRegistry();
	testInvalidActivation();
	testIsolatedSpikes();
	testWarmupIgnored();
	testSustainedLoad();
	testDefaultOnlyScene();
	testThermalPressure();
	testThermalHysteresis();
	testRecovery();
	testRecoveryNeedsHealthyFrames();
	testCeiling();
	testNoSensor();
	testStaleSensor();
	testRepeatedAndInvalidSamples();
	testFrameStall();
	testFailureAckBoundedRetry();
	testAckTimeoutAndDesiredEffective();
	testMismatchedAck();
	testReactivationEpoch();
	testRateLimit();
	testReservedStepDown();
	testDeterminism();
	testAdapter();
	testCeilingDownshift();
	testCeilingDoesNotSpendBudget();
	testCeilingCancelsPendingAndBoundedFailure();
	testRetryBackoff();
	testRuntimeCycles();
	testRuntimeRequestedVersusEffective();
	testRuntimeDeactivationWhilePending();
	testRuntimeFixedSettings();
	testRuntimeDynamicAfterFixed();
	testRuntimeFailureBounded();
	testRuntimeDefaultOnlyScene();
	testRuntimeMeasuredRates();
	testRuntimeMissingThermal();
	testRegistryCapabilities();
	testResolveTier();
	testModeFixed();
	testModeDynamic();
	testModeCancelsPending();
	testModeFailureVersusUnsupported();
	testModeCandidatesNotEligible();
	testControllerCapabilityChange();
	testRenderScaleProfiles();
	std::cout << "adaptive_quality_tests: " << (g_total - g_failures) << "/" << g_total << " checks passed.\n";
	return g_failures == 0 ? 0 : 1;
}
