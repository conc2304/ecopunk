// On-device Blob calibration: scoring parity with Python, and the live meter.
//
//   * Golden: blobcal.py's summarise/score/confidence on recorded runner output (fixtures/blob_calibration_golden.json,
//     made by tools/blob-calibration/make_golden.py) must come out the same from shared/src/BlobCalibrationScore.h.
//   * Meter: a live run fed at 30 fps measures like the fixed 60 Hz replay model, and an unchanged scene scores alike.
//
// OpenFrameworks-free. Run from this directory: make -f Makefile.tests blob_calibration_tests && ./blob_calibration_tests

#include "../../../shared/src/BlobCalibrationScore.h"
#include "../../../shared/src/BlobCalibrationSearch.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>

using nlohmann::json;
using namespace blobcal;

namespace {
int g_total = 0, g_failures = 0;
#define CHECK(cond, what) do { g_total++; if (!(cond)) { g_failures++; std::cerr << "FAIL: " << (what) << "  (" << __LINE__ << ")\n"; } } while (0)
bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol * std::max(1.0, std::fabs(b)); }

json readJson(const char * path) {
	std::ifstream f(path);
	if (!f) { std::cerr << "cannot open " << path << "\n"; std::exit(2); }
	return json::parse(f);
}

Quantiles q(const json & j) {
	Quantiles x;
	x.p05 = j.value("p05", 0.0); x.p25 = j.value("p25", 0.0); x.p50 = j.value("p50", 0.0);
	x.p75 = j.value("p75", 0.0); x.p95 = j.value("p95", 0.0); x.mean = j.value("mean", 0.0);
	return x;
}

Metrics metricsFrom(const json & m) {
	Metrics out;
	out.activeTracksPerTick = q(m["activeTracksPerTick"]);
	out.unionOccupancyFraction = q(m["unionOccupancyFraction"]);
	out.trackLifetimeSeconds = q(m["trackLifetimeSeconds"]);
	out.birthsPerMinute = m["birthsPerMinute"];
	out.longestZeroTrackRunSeconds = m["longestZeroTrackRunSeconds"];
	out.meanAbsTrackCountDeltaPerTick = m["meanAbsTrackCountDeltaPerTick"];
	out.zeroTrackTickFraction = m["zeroTrackTickFraction"];
	out.fractionAnalyzedAtMaxBlobs = m["fractionAnalyzedAtMaxBlobs"];
	out.seriesTracks = m["series"]["tracks"].get<std::vector<double>>();
	out.seriesOccupancy = m["series"]["occupancy"].get<std::vector<double>>();
	return out;
}

void goldenParity() {
	Envelope env;
	CHECK(env.load(readJson("../../../tools/blob-calibration/reference/corpus-reference.json")), "reference corpus loads");
	const json golden = readJson("fixtures/blob_calibration_golden.json");
	for (const json & c : golden["cases"]) {
		const std::string name = c["name"];
		const Summary s = summarise(metricsFrom(c["metrics"]), c["activityRaw"].get<std::vector<double>>());
		const json & es = c["expected"]["summary"];
		CHECK(near(s.tracksP50, es["tracksP50"]) && near(s.tracksP95, es["tracksP95"]) && near(s.occupancyP50, es["occupancyP50"]), name + ": band summary");
		CHECK(near(s.rhoTracks, es["rhoTracks"], 1e-9) && near(s.rhoOccupancy, es["rhoOccupancy"], 1e-9), name + ": spearman");
		CHECK(near(s.trackingRho, es["trackingRho"], 1e-9) && near(s.missedBusy, es["missedBusy"]), name + ": tracking summary");
		const Score sc = score(s, env);
		CHECK(near(sc.total, c["expected"]["total"].get<double>(), 1e-9), name + ": total " + std::to_string(sc.total) + " vs " + std::to_string(c["expected"]["total"].get<double>()));
		for (auto it = c["expected"]["excess"].begin(); it != c["expected"]["excess"].end(); ++it) {
			CHECK(sc.excess.count(it.key()) && near(sc.excess.at(it.key()), it.value().get<double>(), 1e-9), name + ": excess " + it.key());
		}
		CHECK(std::string(confidence(sc)) == c["expected"]["confidence"].get<std::string>(), name + ": confidence");
		CHECK(sc.inRange() == (std::string(confidence(sc)) == "high"), name + ": inRange agrees with high confidence");
	}
	CHECK(golden["cases"].size() >= 4, "golden has the recorded cases");
}

// One steady region (a quarter of the frame) for `seconds` of clip time, fed at `fps`.
Metrics steady(double fps, double seconds, double window) {
	Meter m;
	m.begin(window, 60.0);
	const std::vector<int> ids = { 1 };
	const std::vector<Rect> bounds = { { 0.25f, 0.25f, 0.5f, 0.5f } };
	const double dt = 1.0 / fps;
	for (double t = 0; t < seconds; t += dt) {
		m.analyzed(t, 3, 12, 1.0);
		m.advance(dt, t, ids, bounds);
	}
	return m.finish();
}

void liveMeter() {
	const Metrics a = steady(60.0, 6.0, 6.0), b = steady(30.0, 6.0, 6.0);
	CHECK(std::abs(a.ticks - 360) <= 2, "60 fps feed: ~360 ticks of the 60 Hz model, got " + std::to_string(a.ticks));
	CHECK(std::abs(b.ticks - 360) <= 2, "30 fps feed: the same ~360 ticks (held across frames), got " + std::to_string(b.ticks));
	CHECK(near(a.unionOccupancyFraction.p50, 0.25, 0.05) && near(b.unionOccupancyFraction.p50, a.unionOccupancyFraction.p50), "quarter-frame region -> 25% occupancy at both rates");
	CHECK(a.activeTracksPerTick.p50 == 1.0 && b.activeTracksPerTick.p50 == 1.0, "one steady track");
	CHECK(near(a.meanAbsTrackCountDeltaPerTick, 0.0) && near(b.meanAbsTrackCountDeltaPerTick, 0.0), "no flicker");
	CHECK(near(b.trackLifetimeSeconds.p50, a.trackLifetimeSeconds.p50, 0.02) && b.trackLifetimeSeconds.p50 > 5.5, "the track lives the whole window at either rate");

	// A hitch (one 2 s frame) is capped, so it cannot swamp the window.
	Meter m;
	m.begin(3.0, 60.0);
	m.advance(2.0, 0.0, {}, {});
	CHECK(m.ticks() <= 6, "a single long frame contributes at most 6 ticks, got " + std::to_string(m.ticks()));

	// The series ends with an unfinished bin; summarise(maxBins) leaves it out.
	CHECK(a.seriesTracks.size() == 61, "6 s window -> 61 series bins, got " + std::to_string(a.seriesTracks.size()));
}

// A synthetic detector: the threshold index decides everything. Below `lo` there are too many blobs, above `hi` none.
struct World {
	int lo, hi;
	void run(Search & s) const {
		const Candidate c = s.next();
		int ti = 0;
		for (int i = 0; i < 12; i++) if (space::kThreshold[i] == c.threshold) ti = i;
		Summary su;
		Score sc;
		if (ti >= lo && ti <= hi) {
			su.tracksP50 = 5; su.tracksP95 = 9; su.occupancyP50 = 0.2; su.trackingRho = 0.3;
			sc.total = 0.05;
			sc.excess = { { "tracksP50", 0 }, { "dead", 0 } };
		} else if (ti > hi) { // too tight: nothing
			su.tracksP50 = 0; su.tracksP95 = 0;
			sc.total = 8.0 + 0.1 * (ti - hi);
			sc.excess = { { "dead", 1.0 }, { "longestZeroRunS", 3.0 } };
		} else { // too loose: crowded
			su.tracksP50 = 40; su.tracksP95 = 60; su.occupancyP50 = 0.9; su.atMaxBlobsFraction = 0.9;
			sc.total = 4.0 + 0.1 * (lo - ti);
			sc.excess = { { "tracksP50", 0.5 }, { "occupancyP50", 0.4 }, { "dead", 0 } };
		}
		s.report(sc, su);
	}
};

void searchSteers() {
	// Default (threshold 40, index 8) already fine: one trial, done.
	{
		Search s;
		World{ 6, 10 }.run(s);
		CHECK(s.settledInRange() && s.trialsDone() == 1, "default in range settles after one trial");
		CHECK(s.best().threshold == 40, "and keeps the default");
	}
	// Needs a much lower threshold: bisects down, not 12 blind trials.
	for (int target = 0; target < 12; target++) {
		Search s;
		const World w{ target, target };
		while (!s.settled()) w.run(s);
		CHECK(s.settledInRange(), "single in-range threshold index " + std::to_string(target) + " is found");
		CHECK(s.trialsDone() <= 5, "index " + std::to_string(target) + " found in " + std::to_string(s.trialsDone()) + " trials (bisection, at most 5)");
	}
	// Nothing in range anywhere: stops at the budget with the best trial, flagged not in range.
	{
		Search s(6);
		const World w{ 99, 99 }; // every threshold reads as "too loose"
		while (!s.settled()) w.run(s);
		CHECK(!s.settledInRange() && s.trialsDone() <= 6, "budget stops a hopeless clip");
		CHECK(s.bestTrial() != nullptr, "and a best trial exists");
	}
	// A near-tie does not replace the best (noise margin).
	{
		Search s(4);
		Summary su; Score a; a.total = 3.0; a.excess = { { "dead", 1.0 } };
		s.report(a, su);
		Score b; b.total = 2.95; b.excess = { { "dead", 1.0 } };
		s.report(b, su);
		CHECK(s.bestTrial()->score == 3.0, "a 0.05 improvement is within the noise margin");
		Score c; c.total = 2.0; c.excess = { { "dead", 1.0 } };
		s.report(c, su);
		CHECK(s.bestTrial()->score == 2.0, "a clear improvement replaces the best");
	}
	// Persistence: a restart continues the same search.
	{
		Search a, b;
		const World w{ 2, 2 };
		w.run(a);
		w.run(a);
		CHECK(b.fromJson(a.toJson()), "state round-trips");
		CHECK(b.trialsDone() == a.trialsDone() && b.next().threshold == a.next().threshold, "restored next trial matches");
		while (!a.settled()) w.run(a);
		while (!b.settled()) w.run(b);
		CHECK(a.trialsDone() == b.trialsDone() && a.best().threshold == b.best().threshold, "restored search reaches the same result");
		Search bad;
		nlohmann::json j = a.toJson(); j["next"] = { 99, 0, 0, 0, 0 };
		CHECK(!bad.fromJson(j) && bad.trialsDone() == 0, "an out-of-range state is refused");
		CHECK(!bad.fromJson(nlohmann::json::object()), "an empty document is refused");
	}
	// Verdicts.
	{
		Summary su; Score sc;
		sc.excess = { { "dead", 1.0 } };
		CHECK(verdictOf(sc, su) == Verdict::Sparse, "dead -> sparse");
		sc.excess = { { "tracksP50", 0.3 } };
		CHECK(verdictOf(sc, su) == Verdict::Dense, "too many tracks -> dense");
		sc.excess = { { "birthsPerMinute", 0.2 } };
		CHECK(verdictOf(sc, su) == Verdict::Noisy, "churn -> noisy");
		sc.excess = { { "longestZeroRunS", 1.0 }, { "tracksP50", 0.3 } };
		CHECK(verdictOf(sc, su) == Verdict::Mixed, "gaps and crowding together -> mixed");
		sc.excess = { { "dead", 1.0 }, { "lifetimeP50", 0.3 }, { "birthsPerMinute", 0.2 } };
		CHECK(verdictOf(sc, su) == Verdict::Sparse, "dead stays sparse whatever else it implies");
		sc.excess = { { "trackingRho", 0.1 } };
		su.occupancyP50 = 0.6;
		CHECK(verdictOf(sc, su) == Verdict::Dense, "blobs ignoring motion while covering the frame -> dense");
	}
}
} // namespace

int main() {
	goldenParity();
	liveMeter();
	searchSteers();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
