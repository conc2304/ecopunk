// OC-005/OC-006: configurable Orbit observations — configuration model, editor state machine
// (preview / commit / cancel / navigation), editor geometry, and the data-truth rules the draw path
// applies (valid black vs missing, DOM/VIB unavailable, RAW-only binding: FX is never an Orbit source). OF-free.
#include "../hud-compositor/OrbitConsoleModel.h"
#include "../hud-compositor/OrbitObservationConfig.h"
#include <iostream>
#include <vector>
using namespace hudpresent;
static int T = 0, F = 0;
#define CHECK(c, w) do { T++; if (!(c)) { F++; std::cerr << "FAIL: " << (w) << " (" << __LINE__ << ")\n"; } } while (0)

using R = OrbitConfigEditor::Result;

static bool overlap(const OrbitEditRect& a, const OrbitEditRect& b) {
	return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
static bool inside(const OrbitEditRect& r, float w, float h) { return r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h && r.w > 0 && r.h > 0; }

static OrbitObservationConfig O(OrbitSource s, OrbitMetric m) { OrbitObservationConfig c; c.source = s; c.metric = m; return c; }
// What the draw path shows for an observation (mirrors orbitBoundSource / SparklineWidget::drawOrbit): RAW slot of the
// metric ONLY; the stored source is never consulted (OC-006).
enum class Shown { Measurement, NoData, NotAvailable };
static const OrbitSourceModel& rawSlot(const OrbitConsoleModel& m, OrbitMetric mt) { return m.slot(mt == OrbitMetric::Avg ? size_t(OrbitSource::Raw) : size_t(2) * size_t(mt) + size_t(OrbitSource::Raw)); }
static Shown shownFor(const OrbitObservationConfig& c, const OrbitConsoleModel& m) {
	const OrbitSourceModel& s = rawSlot(m, c.metric);
	if (!orbitMetricAlwaysPublished(c.metric) && !s.provided) return Shown::NotAvailable;
	return s.hasLatest ? Shown::Measurement : Shown::NoData;
}
static OrbitSample S(double t, float r, float g, float b, bool v = true) {
	OrbitSample s; s.t = t; s.r = r; s.g = g; s.b = b; s.luma = 0.2126f * r + 0.7152f * g + 0.0722f * b; s.valid = v; return s;
}
static OrbitSeriesView V(const std::vector<OrbitSample>& v, uint64_t rev, OrbitState st = OrbitState::Valid) {
	OrbitSeriesView s; s.state = st; s.generation = 1; s.revision = rev; s.samples = v.data(); s.count = uint32_t(v.size()); return s;
}
static OrbitConfigEditor::Result pickMetric(OrbitConfigEditor& e, OrbitObs o, OrbitMetric m) {
	e.open(o);
	const OrbitEditItem met = OrbitEditItem(int(OrbitEditItem::MetAvg) + int(m));
	while (e.cursor() != met) e.step(1);
	e.activate();
	while (e.cursor() != OrbitEditItem::Done) e.step(1);
	return e.activate();
}

int main() {
	{ // OC-006: fresh defaults A = VIB, B = DOM, both RAW
		OrbitConsoleConfig c;
		CHECK(c.a.source == OrbitSource::Raw && c.a.metric == OrbitMetric::Vib, "A defaults to VIB (RAW)");
		CHECK(c.b.source == OrbitSource::Raw && c.b.metric == OrbitMetric::Dom, "B defaults to DOM (RAW)");
		OrbitConfigEditor e;
		CHECK(!e.isOpen() && e.config() == c && e.revision() == 0, "editor starts closed on the defaults");
	}
	{ // labels: metric-only user-facing words
		CHECK(std::string(orbitMetricText(OrbitMetric::Avg)) == "AVG" && std::string(orbitMetricText(OrbitMetric::Dom)) == "DOM" && std::string(orbitMetricText(OrbitMetric::Vib)) == "VIB", "metric labels");
		CHECK(std::string(orbitMetricWord(OrbitMetric::Avg)) == "AVERAGE" && std::string(orbitMetricWord(OrbitMetric::Dom)) == "DOMINANT" && std::string(orbitMetricWord(OrbitMetric::Vib)) == "VIBRANT", "metric words");
		CHECK(orbitMetricAlwaysPublished(OrbitMetric::Avg) && !orbitMetricAlwaysPublished(OrbitMetric::Dom) && !orbitMetricAlwaysPublished(OrbitMetric::Vib), "only AVG is unconditionally published; DOM/VIB depend on the runtime");
	}
	{ // editor choices: exactly AVG, DOM, VIB, DONE (no source items exist)
		CHECK(kOrbitEditItemCount == 4, "editor has exactly 4 items");
		CHECK(int(OrbitEditItem::MetAvg) == 0 && int(OrbitEditItem::MetDom) == 1 && int(OrbitEditItem::MetVib) == 2 && int(OrbitEditItem::Done) == 3, "items are AVG, DOM, VIB, DONE");
		OrbitConfigEditor e;
		e.open(OrbitObs::A);
		int visited = 0; bool seenDone = false;
		for (int i = 0; i < kOrbitEditItemCount; ++i) { seenDone |= e.cursor() == OrbitEditItem::Done; e.step(1); ++visited; }
		CHECK(visited == 4 && seenDone, "a full lap visits only the 4 items");
	}
	{ // all 9 metric combinations of (A, B) are selectable through the editor, independent, and always RAW
		int combos = 0;
		for (int am = 0; am < 3; ++am) for (int bm = 0; bm < 3; ++bm) {
			OrbitConfigEditor e;
			CHECK(pickMetric(e, OrbitObs::A, OrbitMetric(am)) == R::Committed, "A commit");
			CHECK(pickMetric(e, OrbitObs::B, OrbitMetric(bm)) == R::Committed, "B commit");
			const OrbitConsoleConfig& c = e.config();
			CHECK(c.a.metric == OrbitMetric(am) && c.b.metric == OrbitMetric(bm), "A and B hold their own metric");
			CHECK(c.a.source == OrbitSource::Raw && c.b.source == OrbitSource::Raw, "source stays RAW");
			++combos;
		}
		CHECK(combos == 9, "9 combinations enumerated");
	}
	{ // identical A/B selections are legal and independent afterwards
		OrbitConfigEditor e;
		pickMetric(e, OrbitObs::B, OrbitMetric::Vib);   // B: DOM -> VIB (identical to A)
		CHECK(e.config().a == e.config().b, "identical A/B allowed");
		pickMetric(e, OrbitObs::A, OrbitMetric::Avg);
		CHECK(e.config().a.metric == OrbitMetric::Avg && e.config().b.metric == OrbitMetric::Vib, "editing A leaves B alone");
	}
	{ // editor occlusion: the edited observation stays visible, the OTHER region hosts the editor (radar lives in region A)
		OrbitConfigEditor e;
		e.open(OrbitObs::B);
		CHECK(e.overlayRegion() == OrbitObs::A, "editing B puts the editor in region A (the radar region: temporary, accepted occlusion)");
		e.cancel();
		e.open(OrbitObs::A);
		CHECK(e.overlayRegion() == OrbitObs::B, "editing A keeps region A (and its radar) visible");
	}
	{ // preview applies immediately; Done commits; the other observation never changes
		OrbitConfigEditor e;
		e.open(OrbitObs::A);
		CHECK(e.isOpen() && e.target() == OrbitObs::A && e.overlayRegion() == OrbitObs::B, "editing A -> overlay in region B");
		CHECK(e.cursor() == OrbitEditItem::MetVib, "cursor starts on the current metric (A = VIB)");
		const uint64_t r0 = e.revision();
		while (e.cursor() != OrbitEditItem::MetDom) e.step(1);
		CHECK(e.config().a.metric == OrbitMetric::Vib, "moving the cursor alone changes nothing");
		CHECK(e.activate() == R::Previewed && e.config().a.metric == OrbitMetric::Dom && e.revision() == r0 + 1, "select previews immediately");
		CHECK(e.activate() == R::Previewed && e.revision() == r0 + 1, "re-selecting the same option does not bump the revision");
		while (e.cursor() != OrbitEditItem::Done) e.step(1);
		CHECK(e.activate() == R::Committed && !e.isOpen(), "Done commits and closes");
		CHECK(e.config().a.metric == OrbitMetric::Dom && e.config().b == OrbitConsoleConfig{}.b, "commit keeps the selection; B untouched");
	}
	{ // cancel restores the prior configuration exactly
		OrbitConfigEditor e;
		e.open(OrbitObs::B);
		while (e.cursor() != OrbitEditItem::MetAvg) e.step(1);
		e.activate();
		CHECK(e.config().b.metric == OrbitMetric::Avg, "preview visible before cancel");
		const uint64_t r = e.revision();
		CHECK(e.cancel() == R::Cancelled && !e.isOpen(), "cancel closes");
		CHECK(e.config() == OrbitConsoleConfig{} && e.revision() == r + 1, "cancel restores the prior configuration");
		CHECK(e.cancel() == R::None && e.activate() == R::None, "no-ops when closed");
		e.step(1);
		CHECK(!e.isOpen(), "step when closed is inert");
	}
	{ // cancel after an earlier commit restores the COMMITTED value, not the defaults
		OrbitConfigEditor e;
		pickMetric(e, OrbitObs::A, OrbitMetric::Dom);
		e.open(OrbitObs::A); while (e.cursor() != OrbitEditItem::MetAvg) e.step(1); e.activate();
		CHECK(e.config().a.metric == OrbitMetric::Avg, "second edit previews");
		e.cancel();
		CHECK(e.config().a.metric == OrbitMetric::Dom, "cancel restores the committed DOM");
	}
	{ // open is not re-entrant; wrapping both ways
		OrbitConfigEditor e;
		e.open(OrbitObs::A); e.open(OrbitObs::B);
		CHECK(e.target() == OrbitObs::A, "a second open while editing is ignored");
		e.step(1);
		CHECK(e.cursor() == OrbitEditItem::Done, "step +1 from VIB goes to DONE");
		e.step(1);
		CHECK(e.cursor() == OrbitEditItem::MetAvg, "step +1 from DONE wraps to AVG");
		e.step(-1);
		CHECK(e.cursor() == OrbitEditItem::Done, "step -1 from the first item wraps to DONE");
		e.step(6);
		CHECK(e.cursor() == OrbitEditItem::MetDom, "multi-detent jog wraps (DONE + 6 = DOM)");
		e.step(0);
		CHECK(e.cursor() == OrbitEditItem::MetDom, "zero step is inert");
	}
	{ // editor geometry at the canonical 409.6 x 72 region: inside the region, no overlap, legible
		const float W = 409.6f, H = 72.0f;
		const OrbitEditorLayout L = orbitEditorLayout(W, H);
		for (int i = 0; i < kOrbitEditItemCount; ++i) CHECK(inside(L.item[size_t(i)], W, H), "item inside the region");
		for (int i = 0; i < kOrbitEditItemCount; ++i) for (int j = i + 1; j < kOrbitEditItemCount; ++j) CHECK(!overlap(L.item[size_t(i)], L.item[size_t(j)]), "items do not overlap");
		CHECK(inside(L.title, W, H) && inside(L.metricHeader, W, H), "headers inside the region");
		CHECK(!overlap(L.title, L.metricHeader), "headers do not overlap");
		CHECK(!overlap(L.metricHeader, L.item[size_t(OrbitEditItem::Done)]), "DONE does not cover the METRIC header");
		bool headerClear = true;
		for (int i = 0; i < kOrbitEditItemCount; ++i) {
			if (OrbitEditItem(i) == OrbitEditItem::Done) continue;
			headerClear &= !overlap(L.item[size_t(i)], L.title) && !overlap(L.item[size_t(i)], L.metricHeader);
		}
		CHECK(headerClear, "option cells clear of every header");
		CHECK(L.item[size_t(OrbitEditItem::MetAvg)].x < L.item[size_t(OrbitEditItem::MetDom)].x && L.item[size_t(OrbitEditItem::MetDom)].x < L.item[size_t(OrbitEditItem::MetVib)].x, "AVG, DOM, VIB left to right");
		CHECK(L.item[size_t(OrbitEditItem::MetAvg)].h >= 24.0f, "option cells are large enough to read");
		CHECK(L.item[size_t(OrbitEditItem::MetDom)].w >= 8.0f * 3, "metric labels fit their cells");
		CHECK(L.metricHeader.w >= 8.0f * 6 && L.title.w >= 8.0f * 6, "METRIC / EDIT X labels fit");
	}
	{ // data truth: valid black is a measurement; missing is not; DOM/VIB never show AVG; FX never stands in for RAW
		std::vector<OrbitSample> black = { S(0, 0, 0, 0), S(0.5, 0, 0, 0) };
		std::vector<OrbitSample> fx = { S(0, 0.2f, 0.4f, 0.6f), S(0.5, 0.2f, 0.4f, 0.6f) };
		OrbitConsoleModel m; OrbitLayout L;
		auto vfx = V(fx, 1);
		m.update(vfx, L, nullptr); // RAW missing, FX present
		CHECK(shownFor(O(OrbitSource::Raw, OrbitMetric::Avg), m) == Shown::NoData, "missing RAW is NO DATA, never the FX series");
		CHECK(shownFor(O(OrbitSource::Fx, OrbitMetric::Avg), m) == Shown::NoData, "a stored FX source does NOT bind FX: still RAW (missing)");
		CHECK(!m.raw().hasLatest && m.fx().hasLatest, "FX snapshot stays independent; RAW holds no FX-derived latest");
		for (OrbitSource s : { OrbitSource::Fx, OrbitSource::Raw }) for (OrbitMetric mt : { OrbitMetric::Dom, OrbitMetric::Vib })
			CHECK(shownFor(O(s, mt), m) == Shown::NotAvailable, "unprovided DOM/VIB is NOT AVAILABLE (no AVG, no FX substitution)");
		auto vb = V(black, 2);
		OrbitConsoleModel mb; mb.update(vfx, L, &vb);
		CHECK(shownFor(O(OrbitSource::Raw, OrbitMetric::Avg), mb) == Shown::Measurement, "valid black RAW is a measurement");
		CHECK(mb.raw().hasLatest && mb.raw().latest.r == 0.0f && mb.raw().latest.g == 0.0f && mb.raw().latest.b == 0.0f, "valid black reads 0,0,0 (not missing)");
		CHECK(mb.fx().latest.b == 0.6f, "FX untouched by RAW");
		std::vector<OrbitSample> invalid = { S(0, 0, 0, 0, false) };
		auto vi = V(invalid, 3);
		OrbitConsoleModel mi; mi.update(vfx, L, &vi);
		CHECK(shownFor(O(OrbitSource::Raw, OrbitMetric::Avg), mi) == Shown::NoData, "an all-invalid series is missing, not black");
	}
	{ // metric x availability: the shown state follows (metric, RAW data) only
		std::vector<OrbitSample> fx = { S(0, 0.2f, 0.4f, 0.6f) };
		OrbitConsoleModel m; OrbitLayout L; auto vfx = V(fx, 1); m.update(vfx, L, nullptr);
		int measurement = 0, nodata = 0, na = 0;
		for (int mt = 0; mt < 3; ++mt) {
			switch (shownFor(O(OrbitSource::Raw, OrbitMetric(mt)), m)) { case Shown::Measurement: ++measurement; break; case Shown::NoData: ++nodata; break; default: ++na; }
		}
		CHECK(measurement == 0 && nodata == 1 && na == 2, "with only FX published: RAW/AVG no data, DOM/VIB unavailable, nothing borrowed");
	}
	{ // persisted tokens: metric round-trips for all 3; written source is "raw"; legacy "fx" source accepted but ignored; unknown tokens refused
		for (int mt = 0; mt < 3; ++mt) {
			OrbitObservationConfig in = O(OrbitSource::Raw, OrbitMetric(mt)), out;
			CHECK(std::string(orbitSourceToken(in.source)) == "raw", "commits write source 'raw'");
			CHECK(orbitFromTokens(orbitSourceToken(in.source), orbitMetricToken(in.metric), out) && out == in, "token round-trip");
			OrbitObservationConfig legacy;
			CHECK(orbitFromTokens("fx", orbitMetricToken(OrbitMetric(mt)), legacy) && legacy.metric == OrbitMetric(mt) && legacy.source == OrbitSource::Raw, "legacy 'fx' keeps its metric and binds RAW");
		}
		OrbitObservationConfig keep = O(OrbitSource::Raw, OrbitMetric::Vib), x = keep;
		CHECK(!orbitFromTokens("banana", "avg", x) && x == keep, "unknown source refused, output untouched");
		CHECK(!orbitFromTokens("fx", "median", x) && x == keep, "unknown metric refused, output untouched");
		CHECK(!orbitFromTokens("FX", "avg", x) && !orbitFromTokens("", "", x), "tokens are exact, lower-case, non-empty");
	}
	{ // setCommitted: installs the persisted selection (legacy FX normalised to RAW in memory); never overwrites an open preview
		OrbitConfigEditor e;
		OrbitConsoleConfig c; c.a = O(OrbitSource::Raw, OrbitMetric::Avg); c.b = O(OrbitSource::Fx, OrbitMetric::Vib); // b is a legacy FX selection
		CHECK(e.setCommitted(c) && e.revision() == 1, "startup restore installs both observations");
		CHECK(e.config().a.metric == OrbitMetric::Avg && e.config().b.metric == OrbitMetric::Vib, "saved metrics preserved");
		CHECK(e.config().a.source == OrbitSource::Raw && e.config().b.source == OrbitSource::Raw, "legacy FX source normalised to RAW");
		CHECK(e.setCommitted(c) && e.revision() == 1, "same value: no revision bump");
		e.open(OrbitObs::A);
		while (e.cursor() != OrbitEditItem::MetDom) e.step(1);
		e.activate(); // preview A = DOM
		OrbitConsoleConfig other; // defaults
		CHECK(!e.setCommitted(other) && e.config().a.metric == OrbitMetric::Dom && e.config().b.metric == OrbitMetric::Vib, "an open preview is never overwritten from outside");
		e.cancel();
		CHECK(e.config().a.metric == OrbitMetric::Avg && e.config().b.metric == OrbitMetric::Vib, "cancel returns to the restored committed selection");
	}
	std::cout << (T - F) << "/" << T << " checks passed\n";
	return F ? 1 : 0;
}
