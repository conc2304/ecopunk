// Temporal Seismograph core tests (bare compiler; SeismographCore.h is OF-free).
// Synthetic, labelled input only: ordering/wraparound/age/activity/event/reset behaviour is proven numerically.
#include "SeismographCore.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace tseis;
static int failures = 0, checks = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { failures++; std::printf("FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); } } while (0)

// Drive the timeline like the engine: advance(dt), and write "labelled" columns (label = column serial) into a
// mirror ring so we can verify what the renderer would show at each rank.
struct Mirror {
	Core core; std::vector<int> ring; int serial = 0;
	explicit Mirror(int cols = 256, float win = 12.f) { core.configure(cols, win); ring.assign(cols, -1); }
	void step(float dt, bool flowing = true) {
		core.advance(dt, flowing);
		if (core.captureDue()) { ring[core.writeIndex()] = ++serial; core.commitColumn(); }
	}
	int atRank(int k) const { return ring[core.rankToIndex(k)]; }
};

static void fillImage(uint8_t* img, uint8_t v) { std::memset(img, v, kAnW * kAnH); }

static void testOrderingAndWrap() {
	Mirror m(16, 1.6f); // interval 0.1 s
	for (int i = 0; i < 10; i++) m.step(0.1f);
	CHECK(m.core.validColumns() == 10, "startup: only valid columns counted");
	CHECK(m.atRank(0) == 10 && m.atRank(9) == 1, "newest at rank 0, oldest at rank valid-1 before wrap");
	CHECK(!m.core.full(), "not full before 16 columns");
	for (int i = 0; i < 6; i++) m.step(0.1f);
	CHECK(m.core.full() && m.core.validColumns() == 16, "full at N");
	for (int i = 0; i < 5; i++) m.step(0.1f); // wrap: write index now 5
	CHECK(m.core.writeIndex() == 5, "write index wrapped");
	for (int k = 0; k < 16; k++) CHECK(m.atRank(k) == m.serial - k, "after wrap every rank k holds serial newest-k (monotone, no seam)");
	// the oldest sits at ring index w (about to be overwritten), newest at w-1
	CHECK(m.core.rankToIndex(15) == m.core.writeIndex(), "oldest column is the one next overwritten");
}

static void testAgesAndStartupHonesty() {
	Mirror m(256, 12.f);
	for (int i = 0; i < 64; i++) m.step(1.f / 60.f); // ~1.07 s
	CHECK(m.core.validColumns() > 15 && m.core.validColumns() < 30, "~1 s of footage -> ~21 columns, not 256");
	CHECK(m.core.validSeconds() < 1.3f && m.core.validSeconds() > 0.9f, "validSeconds reports real recorded time, not window");
	CHECK(m.core.fill() < 0.15f, "fill fraction small at startup");
	CHECK(m.core.newestAge() < 0.06f, "newest age ~0");
	CHECK(std::fabs(m.core.oldestAge() - (m.core.clock() - 0.0469f)) < 0.08f, "oldest age ~ elapsed active time");
}

static void testStallPolicy() {
	Mirror m(256, 12.f);
	for (int i = 0; i < 30; i++) m.step(1.f / 30.f);
	const int before = m.core.validColumns(); const float clk = m.core.clock();
	m.step(5.0f); // a 5 s render stall: at most ONE column, clock advances at most kMaxStepSeconds
	CHECK(m.core.validColumns() == before + 1, "stall adds at most one column (no catch-up fabrication)");
	CHECK(m.core.clock() - clk <= kMaxStepSeconds + 1e-4f, "clock bounded after stall");
	const int c = m.core.validColumns(); const float clk2 = m.core.clock();
	for (int i = 0; i < 100; i++) m.step(1.f / 60.f, false); // media unavailable
	CHECK(m.core.validColumns() == c && m.core.clock() == clk2, "no samples and no clock while media is not flowing");
	CHECK(m.core.rankForTime(m.core.clock() - m.core.oldestAge()) >= 0.f, "timestamp lookup stays inside history");
	CHECK(m.core.rankForTime(clk) >= m.core.rankForTime(clk - 0.5f) - 1e9f && m.core.rankForTime(clk) < m.core.rankForTime(clk - 0.5f), "older time -> larger rank");
	CHECK(m.core.rankForTime(m.core.clock() + 10.f) < 0.f, "future time not in history");
	CHECK(m.core.rankForTime(-5.f) < 0.f, "too-old time not in history");
}

static void testReconfigureReset() {
	Mirror m(256, 12.f);
	for (int i = 0; i < 200; i++) m.step(1.f / 60.f);
	m.core.configure(256, 24.f);
	CHECK(m.core.validColumns() == 0 && m.core.columnInterval() > 0.09f, "reconfigure empties history, new cadence");
	CHECK(m.core.eventsTotal() == 0 && m.core.traceCount() == 0, "reconfigure clears traces/events");
}

static void testActivity() {
	Core c; c.configure(256, 12.f);
	uint8_t a[kAnW * kAnH], b[kAnW * kAnH];
	fillImage(a, 100);
	float t = 0;
	auto feed = [&](const uint8_t* img) { c.advance(0.125f, true); t += 0.125f; c.submitAnalysis(img); };
	for (int i = 0; i < 20; i++) feed(a);
	CHECK(c.overallActivity() < 0.01f, "constant input -> near-zero activity");
	CHECK(c.eventsTotal() == 0, "constant input -> no events");
	// localized change: flicker region 2 (x 48..71) between 100 and 220
	for (int i = 0; i < 12; i++) {
		fillImage(b, 100);
		if (i % 2 == 0) for (int y = 0; y < kAnH; y++) for (int x = 48; x < 72; x++) b[y * kAnW + x] = 220;
		feed(b);
	}
	CHECK(c.regionActivity(2) > 0.6f, "changed region responds strongly");
	CHECK(c.regionActivity(0) < 0.05f && c.regionActivity(1) < 0.05f && c.regionActivity(3) < 0.05f, "other regions stay quiet");
	CHECK(c.eventsTotal() >= 1, "meaningful localized change produces an event");
	CHECK(c.event(c.eventsVisible() - 1).region == 2, "event attributed to the changed region");
	// opposing changes in one region must not cancel (brightness mean unchanged)
	Core d; d.configure(256, 12.f);
	uint8_t p[kAnW * kAnH], q[kAnW * kAnH];
	for (int y = 0; y < kAnH; y++) for (int x = 0; x < kAnW; x++) { p[y * kAnW + x] = (x % 2) ? 50 : 200; q[y * kAnW + x] = (x % 2) ? 200 : 50; }
	for (int i = 0; i < 6; i++) { d.advance(0.125f, true); d.submitAnalysis(i % 2 ? p : q); }
	CHECK(d.regionActivity(0) > 0.5f, "opposing changes in a region do not cancel (mean abs diff, not diff of means)");
}

static void testEventHysteresisCooldownAndBaseline() {
	Core c; c.configure(256, 12.f);
	uint8_t a[kAnW * kAnH], b[kAnW * kAnH];
	fillImage(a, 30); fillImage(b, 230);
	// first frame after reset is a baseline only; even a violent second frame can't fire inside warm-up
	c.advance(0.125f, true); c.submitAnalysis(a);
	c.advance(0.125f, true); c.submitAnalysis(b);
	c.advance(0.125f, true); c.submitAnalysis(a);
	CHECK(c.eventsTotal() == 0, "baseline/warm-up diffs cannot create events");
	// sustained flicker: events limited by cooldown (1.5 s) and hysteresis
	for (int i = 0; i < 80; i++) { c.advance(0.125f, true); c.submitAnalysis(i % 2 ? a : b); } // 10 s
	CHECK(c.eventsTotal() >= 1 && c.eventsTotal() <= 7, "flicker yields a bounded number of events (cooldown)");
	// stale gap -> baseline again (no spurious diff)
	const uint32_t ev = c.eventsTotal();
	c.advance(0.25f, true); c.advance(0.25f, true); c.advance(0.25f, true); c.advance(0.25f, true); c.advance(0.25f, true);
	c.submitAnalysis(b);
	CHECK(c.eventsTotal() == ev, "image after a stale gap is a fresh baseline, not a change");
}

static void testDiscontinuityReset() {
	Core c; c.configure(256, 12.f);
	uint8_t a[kAnW * kAnH], b[kAnW * kAnH]; fillImage(a, 30); fillImage(b, 230);
	for (int i = 0; i < 30; i++) { c.advance(0.05f, true); if (c.captureDue()) c.commitColumn(); }
	for (int i = 0; i < 8; i++) { c.advance(0.125f, true); c.submitAnalysis(i % 2 ? a : b); }
	CHECK(c.validColumns() > 0 && c.traceCount() > 0, "precondition: content exists");
	const float clk = c.clock();
	c.resetAll(); // media switch / seek / loop
	CHECK(c.validColumns() == 0 && c.traceCount() == 0 && c.eventsVisible() == 0, "reset clears history/traces/events");
	CHECK(c.clock() == clk, "clock stays monotonic across reset");
	const uint32_t evBefore = c.eventsTotal();
	c.advance(0.125f, true); c.submitAnalysis(b); // wildly different first image after discontinuity
	c.advance(0.125f, true); c.submitAnalysis(a);
	CHECK(c.eventsTotal() == evBefore, "discontinuity is not interpreted as activity");
	CHECK(isPositionDiscontinuity(11.9f, 0.1f, 0.016f), "loop wrap detected");
	CHECK(isPositionDiscontinuity(2.0f, 9.0f, 0.016f), "forward seek detected");
	CHECK(!isPositionDiscontinuity(2.0f, 2.017f, 0.016f), "normal playback is not a discontinuity");
}

static void testDownsample() {
	std::vector<uint8_t> img(192 * 108 * 3, 0);
	for (int y = 0; y < 108; y++) for (int x = 0; x < 192; x++) { // left half red, right half blue
		uint8_t* p = &img[(y * 192 + x) * 3]; if (x < 96) p[0] = 255; else p[2] = 255; }
	uint8_t out[kAnW * kAnH];
	downsampleLuma(img.data(), 192, 108, 3, out);
	CHECK(out[10 * kAnW + 5] > 60 && out[10 * kAnW + 5] < 90, "red luma ~ 77/255*255");
	CHECK(out[10 * kAnW + 90] < 40, "blue luma low, orientation left->right preserved");
	std::vector<uint8_t> gray(64 * 36, 128); downsampleLuma(gray.data(), 64, 36, 1, out);
	CHECK(out[0] == 128 && out[kAnW * kAnH - 1] == 128, "single-channel path");
}

static void srcPt(const Crop& c, Pt p, float& x, float& y) { x = c.x0 + p.u * c.vw; y = c.y0 + p.v * c.vh; }

static void testCropAndPaths() {
	for (int m = 0; m < kModeCount; m++) for (float sw : {1920.f, 1280.f, 640.f, 1080.f}) for (float sh : {1080.f, 720.f, 360.f, 1920.f}) for (float f : {0.f, 0.32f, 0.5f, 0.68f, 1.f}) {
		const Mode mode = Mode(m);
		float rw = 410, rh = 720;
		if (mode == Mode::Horizontal) { rw = 1280; rh = 230; }
		if (mode == Mode::Dual) { rw = 256; rh = 720; }
		if (mode == Mode::Radial) { rw = 288; rh = 288; }
		const Crop c = computeCrop(mode, sw, sh, rw, rh, f);
		CHECK(c.x0 >= -1e-3f && c.x0 + c.vw <= sw + 1e-3f && c.y0 >= -1e-3f && c.y0 + c.vh <= sh + 1e-3f, "crop inside source");
		CHECK(std::fabs(c.vw / c.vh - rw / rh) < 0.02f * rw / rh || c.vw >= sw - 1e-3f || c.vh >= sh - 1e-3f, "aspect preserved (cover crop, no squeeze)");
		for (int which = 0; which < 2; which++) {
			Pt pts[kMaxPath]; const int n = samplePath(mode, which, pts);
			CHECK(n >= 2 && n <= kMaxPath, "path size bounded");
			const Crop cc = (mode == Mode::Dual && which == 1) ? computeCropMirror(sw, sh, rw, rh, f) : c;
			for (int i = 0; i < n; i++) {
				float x, y; srcPt(cc, pts[i], x, y);
				CHECK(x >= -1e-3f && x <= sw + 1e-3f && y >= -1e-3f && y <= sh + 1e-3f, "gate path stays inside the source");
			}
		}
	}
	// Line: the gate (strip right edge) IS the recorded column; centre variant records the centre column.
	Crop c = computeCrop(Mode::Line, 1920, 1080, 410, 720, 0.5f);
	Pt pts[kMaxPath]; samplePath(Mode::Line, 0, pts);
	float x, y; srcPt(c, pts[0], x, y);
	CHECK(std::fabs(x - 960.f) < 1.f, "Line: gate column = centre of the source for CENTER");
	CHECK(std::fabs(pts[0].u - pts[1].u) < 1e-6f, "Line path is vertical");
	// Horizontal: the gate (band bottom edge) is the recorded row.
	c = computeCrop(Mode::Horizontal, 1920, 1080, 1280, 230, 0.5f);
	samplePath(Mode::Horizontal, 0, pts); srcPt(c, pts[0], x, y);
	CHECK(std::fabs(y - 540.f) < 1.f && std::fabs(pts[0].v - pts[1].v) < 1e-6f, "Horizontal: gate row = centre row, path horizontal");
	// Radial: closed loop
	const int n = samplePath(Mode::Radial, 0, pts);
	CHECK(std::fabs(pts[0].u - pts[n - 1].u) < 1e-4f && std::fabs(pts[0].v - pts[n - 1].v) < 1e-4f, "Radial path is closed (no seam)");
	// Zigzag really zigzags
	samplePath(Mode::Zigzag, 0, pts);
	CHECK(pts[0].u > pts[1].u && pts[1].u < pts[2].u, "Zigzag alternates");
	// Dual: two distinct gates
	Pt b[kMaxPath]; samplePath(Mode::Dual, 0, pts); samplePath(Mode::Dual, 1, b);
	CHECK(pts[0].u == 1.f && b[0].u == 0.f, "Dual: gate A on the right edge of the left strip, gate B on the left edge of the right strip");
	{ // the two gates record different source columns and mirror each other
		const Crop a = computeCrop(Mode::Dual, 1920, 1080, 256, 720, 0.32f), m = computeCropMirror(1920, 1080, 256, 720, 0.68f);
		float xa, ya, xb, yb; srcPt(a, pts[0], xa, ya); srcPt(m, b[0], xb, yb);
		CHECK(std::fabs(xa - 0.32f * 1920) < 1.f && std::fabs(xb - 0.68f * 1920) < 1.f && xa < xb, "Dual: left gate records the 32% column, right gate the 68% column");
	}
}

static void testContinuity() {
	Mirror m(256, 12.f);
	for (int i = 0; i < 400; i++) m.step(1.f / 60.f);
	const int valid = m.core.validColumns(); const uint32_t resets = m.core.resets(); const int traces = m.core.traceCount();
	m.core.markDiscontinuity(); // media change / loop
	CHECK(m.core.validColumns() == valid && m.core.resets() == resets, "media change does not reset history");
	m.core.setWindow(24.f);
	CHECK(m.core.validColumns() == valid && m.core.columnInterval() > 0.09f, "TIME change keeps history, changes cadence");
	CHECK(m.core.traceCount() == traces, "traces kept");
	// the cut is not read as activity
	uint8_t a[kAnW * kAnH], b[kAnW * kAnH]; fillImage(a, 20); fillImage(b, 240);
	for (int i = 0; i < 6; i++) { m.core.advance(0.125f, true); m.core.submitAnalysis(a); }
	const uint32_t ev = m.core.eventsTotal();
	m.core.markDiscontinuity();
	m.core.advance(0.125f, true); m.core.submitAnalysis(b);
	m.core.advance(0.125f, true); m.core.submitAnalysis(b);
	CHECK(m.core.eventsTotal() == ev, "discontinuity baseline is re-taken, no spurious event");
}

int main() {
	testOrderingAndWrap(); testAgesAndStartupHonesty(); testStallPolicy(); testReconfigureReset();
	testActivity(); testEventHysteresisCooldownAndBaseline(); testDiscontinuityReset(); testDownsample(); testCropAndPaths(); testContinuity();
	std::printf("temporal_seismograph_tests: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
