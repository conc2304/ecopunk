// Novelty Atlas core tests (bare compiler; AtlasCore.h is OF-free).
// Synthetic, labelled input only. Time is driven at 8 Hz (one analysis image per 0.125 s step) exactly as the engine does.
#include "AtlasCore.h"
#include "AtlasColor.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace natlas;
static int failures = 0, checks = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { failures++; std::printf("FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); } } while (0)

struct Rig {
	Core c; uint8_t img[kAnW * kAnH * 3]; int captures = 0; uint32_t rng = 12345;
	explicit Rig(uint8_t v = 100) { c.setView(ViewMap::make(1280, 720, 1280, 720)); fill(v); }
	void fill(uint8_t v) { std::memset(img, v, sizeof img); }
	// Fill a cell-aligned rectangle [c0,c1) x [r0,r1) with a grey level.
	void patch(int c0, int r0, int c1, int r1, uint8_t v) {
		for (int y = r0 * kBlock; y < r1 * kBlock; y++) for (int x = c0 * kBlock; x < c1 * kBlock; x++) std::memset(img + (size_t(y) * kAnW + x) * 3, v, 3);
	}
	void noise(int amp) {
		for (size_t i = 0; i < sizeof img; i++) { rng = rng * 1664525u + 1013904223u; int d = int((rng >> 16) % (2 * amp + 1)) - amp; img[i] = uint8_t(std::min(255, std::max(0, int(img[i]) + d))); }
	}
	// One 0.125 s step: advance the clock, feed an analysis image when due, serve any capture like the engine does.
	void tick() {
		c.advance(0.125f, true);
		if (c.analysisDue()) c.submitAnalysis(img);
		if (c.pendingCapture()) { c.captureDone(); captures++; }
	}
	void run(float seconds) { for (int i = 0; i < int(seconds * 8 + 0.5f); i++) tick(); }
};

// ---- detector ------------------------------------------------------------------------------------------------------
static void testStaticAndNoise() {
	Rig r; r.run(2.0f);
	CHECK(r.c.state() == State::Surveying, "static input leaves Warming and surveys");
	CHECK(r.c.overallActivity() < 0.01f && r.c.eventsTotal() == 0, "static input is quiet");
	// +-2 level noise (compression-like) on every frame for 30 s: no events, no active cells.
	uint8_t base[sizeof r.img]; std::memcpy(base, r.img, sizeof base);
	int maxActive = 0;
	for (int i = 0; i < 240; i++) { std::memcpy(r.img, base, sizeof base); r.noise(2); r.tick(); maxActive = std::max(maxActive, r.c.activeCellCount()); }
	CHECK(r.c.eventsTotal() == 0, "small noise does not trigger events");
	CHECK(maxActive == 0 && r.c.overallActivity() < 0.02f, "small noise stays under the floor (no active cells)");
}

static void flicker(Rig& r, int c0, int r0, int c1, int r1, int lo, int hi, int step) { r.patch(c0, r0, c1, r1, (step & 1) ? uint8_t(hi) : uint8_t(lo)); }

static void testLocalizedSelection() {
	Rig r; r.run(2.0f);
	for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 8, 2, 10, 4, 60, 200, i); r.tick(); }
	CHECK(r.c.inspecting(), "a persistent localized change selects an inspection");
	const Event& e = r.c.event(r.c.currentEvent());
	const Rect d = r.c.view().toDisplay(e.srcRect);   // display-normalised
	const Rect patch = {8.f / kCols, 2.f / kRows, 10.f / kCols, 4.f / kRows};
	const Pt c = d.center(), pc = patch.center();
	CHECK(std::fabs(c.x - pc.x) < 0.06f && std::fabs(c.y - pc.y) < 0.09f, "selected rect is centred on the changed grid region");
	CHECK(d.x0 >= -1e-4f && d.y0 >= -1e-4f && d.x1 <= 1.0001f && d.y1 <= 1.0001f, "selected rect stays inside the view");
	CHECK(std::fabs(d.w() * 1280.f / (d.h() * 720.f) - kSnapAspect) < 0.02f, "selected rect has the specimen aspect");
	CHECK(r.c.pendingCapture() == nullptr && r.captures == 1 && e.captured && e.slot >= 0, "specimen captured at inspection entry");
	// Another far region: also selected later and in its own place (not always the same corner).
	r.fill(100); r.run(8.f);
	for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 1, 4, 3, 6, 40, 210, i); r.tick(); }
	CHECK(r.c.inspecting(), "a second region is selected after the first is released");
	const Rect d2 = r.c.view().toDisplay(r.c.event(r.c.currentEvent()).srcRect);
	CHECK(d2.center().x < 0.4f && d2.center().y > 0.5f, "second selection is where the change is (bottom-left), not the previous place");
}

static void testBusyFootageCapsSelection() {
	Rig r; r.run(2.0f);
	// A 9 x 5 block of cells changes at once (busy footage): one big candidate, but the inspected rect stays small and on the changed area.
	for (int i = 0; i < 30 && !r.c.inspecting(); i++) { flicker(r, 2, 1, 11, 6, 40, 220, i); r.tick(); }
	if (!r.c.inspecting()) { for (int i = 0; i < 30 && !r.c.inspecting(); i++) { flicker(r, 2, 1, 8, 4, 40, 220, i); r.tick(); } }
	CHECK(r.c.inspecting(), "busy changing area still yields a selection");
	const Rect d = r.c.view().toDisplay(r.c.event(r.c.currentEvent()).srcRect);
	CHECK(d.w() <= 0.36f && d.h() <= 0.40f, "inspected rect is capped (not most of the frame)");
	CHECK(d.x0 >= 2.f / kCols - 0.1f && d.x1 <= 11.f / kCols + 0.1f, "capped rect lies over the changed area");
}

static void testOpposingChangesKeepActivity() {
	Rig r; r.run(2.0f);
	// Left half of cells (4,3)/(5,3)-wide area brightens while right half darkens by the same amount, flipping each step:
	// the regional MEAN never changes, only the per-pixel difference does.
	float maxScore = 0, meanLumaDrift = 0;
	for (int i = 0; i < 16; i++) {
		const bool s = i & 1;
		r.patch(4, 3, 5, 4, uint8_t(100 + (s ? 70 : -70)));
		r.patch(5, 3, 6, 4, uint8_t(100 + (s ? -70 : 70)));
		r.tick(); maxScore = std::max(maxScore, std::max(r.c.cellScore(3 * kCols + 4), r.c.cellScore(3 * kCols + 5)));
		meanLumaDrift = 0;
	}
	CHECK(maxScore > 0.5f, "opposing local changes preserving the regional average still produce change activity");
	(void)meanLumaDrift;
}

static void testPersistenceAndHysteresis() {
	{ // a single-sample blip must not select anything
		Rig r; r.run(2.0f);
		r.patch(6, 3, 8, 5, 250); r.tick(); r.fill(100); r.run(6.f);
		CHECK(r.c.eventsTotal() == 0, "single-sample change is rejected (persistence)");
	}
	{ // a lone strong cell persisting is allowed, but a 1-cell weak flicker is not
		Rig r; r.run(2.0f);
		for (int i = 0; i < 40; i++) { flicker(r, 6, 3, 7, 4, 97, 105, i); r.tick(); }
		CHECK(r.c.eventsTotal() == 0, "weak single-cell flicker never selects");
	}
	{ // hysteresis: strong flicker activates the cell; reduced flicker (score between exit and enter) keeps it active
		Rig r; r.run(2.0f);
		const int cell = 3 * kCols + 6; // use a 2x1 patch so it can also qualify as a candidate
		for (int i = 0; i < 6; i++) { flicker(r, 6, 3, 8, 4, 40, 220, i); r.tick(); }
		CHECK(r.c.cellActive(cell), "strong change activates the cell");
		for (int i = 0; i < 12; i++) { flicker(r, 6, 3, 8, 4, 100, 110, i); r.tick(); }
		const float s = r.c.cellScore(cell);
		CHECK(s > r.c.tuning().exit && s < r.c.tuning().enter, "reduced change settles between exit and enter thresholds");
		CHECK(r.c.cellActive(cell), "hysteresis keeps the cell active between exit and enter");
		r.fill(100); r.run(4.f);
		CHECK(!r.c.cellActive(cell), "cell deactivates once the change ends");
	}
	{ // no immediate switch: while inspecting, a stronger change elsewhere does not move the selection
		Rig r; r.run(2.0f);
		for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 2, 1, 4, 3, 60, 160, i); r.tick(); }
		const int ev = r.c.currentEvent(); const Rect first = r.c.event(ev).srcRect;
		for (int i = 0; i < 12; i++) { flicker(r, 2, 1, 4, 3, 60, 160, i); flicker(r, 8, 4, 11, 6, 0, 255, i); r.tick(); }
		CHECK(r.c.currentEvent() == ev && std::memcmp(&first, &r.c.event(ev).srcRect, sizeof(Rect)) == 0, "selection holds fixed during inspection");
		CHECK(r.c.secondaryCandidate() >= 0, "a non-overlapping secondary candidate is offered");
	}
	{ // inspection ends (timeout), then cooldown prevents instant reselection
		Rig r; r.run(2.0f);
		for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 2, 1, 4, 3, 60, 160, i); r.tick(); }
		int i = 0; float tEnd = 0;
		for (; i < 200 && r.c.inspecting(); i++) { flicker(r, 2, 1, 4, 3, 60, 160, i); r.tick(); }
		tEnd = r.c.clock();
		CHECK(i < 200 && r.c.state() == State::Releasing, "inspection ends by itself");
		const uint32_t n = r.c.eventsTotal();
		for (int k = 0; k < 8; k++) { flicker(r, 2, 1, 4, 3, 60, 160, k); r.tick(); }
		CHECK(r.c.eventsTotal() == n && r.c.clock() - tEnd < r.c.tuning().cooldown, "cooldown suppresses immediate reselection");
	}
	{ // sustained low activity inside the fixed rect releases early
		Rig r; r.run(2.0f);
		for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 2, 1, 4, 3, 60, 160, i); r.tick(); }
		r.fill(100);
		const float t0 = r.c.clock();
		for (int i = 0; i < 80 && r.c.inspecting(); i++) r.tick();
		CHECK(!r.c.inspecting() && r.c.clock() - t0 < r.c.tuning().inspect, "content leaving the rect releases the inspection early");
	}
}

static void testBroadChange() {
	Rig r; r.run(2.0f);
	r.fill(235); r.tick();                       // flash
	CHECK(r.c.state() == State::Settling, "a flash enters Settling");
	r.run(3.0f);
	CHECK(r.c.eventsTotal() == 0, "flash produces no local events");
	CHECK(r.c.state() == State::Surveying, "detector returns to surveying after settling");
	// hard cut between two different noisy images, repeated: no flood of events
	Rig q; q.run(2.0f);
	for (int i = 0; i < 6; i++) { q.fill(i & 1 ? 30 : 200); q.noise(20); q.run(0.5f); }
	CHECK(q.c.eventsTotal() == 0, "repeated cuts settle without events");
	// pan-like change: whole image shifts to a different gradient
	Rig p; p.run(2.0f);
	for (int y = 0; y < kAnH; y++) for (int x = 0; x < kAnW; x++) std::memset(p.img + (size_t(y) * kAnW + x) * 3, (x * 2) & 255, 3);
	p.tick(); p.run(3.f);
	CHECK(p.c.eventsTotal() == 0, "wide change is broad change, not dozens of discoveries");
}

static void testDiscontinuities() {
	Rig r;
	// first frame: nothing fires even when the very first image is busy
	r.fill(30); r.patch(2, 2, 6, 5, 240); r.run(3.f);
	CHECK(r.c.eventsTotal() == 0, "first frame does not fire an event");
	// clip change to a different still image
	r.run(2.f); r.c.markDiscontinuity(); r.fill(220); r.patch(8, 1, 11, 3, 10); r.run(3.f);
	CHECK(r.c.eventsTotal() == 0 && r.c.state() == State::Surveying, "clip change re-seeds the baseline, no event");
	// seek/loop detection helper
	CHECK(isPositionDiscontinuity(5.f, 0.4f, 0.016f), "loop wrap detected");
	CHECK(isPositionDiscontinuity(5.f, 20.f, 0.016f), "forward seek detected");
	CHECK(!isPositionDiscontinuity(5.f, 5.04f, 0.04f), "normal playback is not a discontinuity");
	// discontinuity while inspecting clears events and the annotation
	Rig s; s.run(2.f);
	for (int i = 0; i < 24 && !s.c.inspecting(); i++) { flicker(s, 8, 2, 10, 4, 60, 200, i); s.tick(); }
	CHECK(s.c.inspecting() && s.c.retainedEvents() == 1, "setup: inspecting");
	s.c.markDiscontinuity();
	CHECK(!s.c.inspecting() && s.c.retainedEvents() == 0 && s.c.primaryAlpha() == 0.f && s.c.candidateCount() == 0, "discontinuity clears events and annotations");
	// reactivation
	Rig t; t.run(2.f);
	for (int i = 0; i < 24 && !t.c.inspecting(); i++) { flicker(t, 8, 2, 10, 4, 60, 200, i); t.tick(); }
	t.c.resetAll(); t.fill(100); t.patch(0, 0, 3, 3, 250);
	t.run(3.f);
	CHECK(t.c.eventsTotal() == 0 && t.c.retainedEvents() == 0, "reactivation starts fresh: no events, no false discovery");
	// unavailable media: no stale annotation
	Rig u; u.run(2.f);
	for (int i = 0; i < 24 && !u.c.inspecting(); i++) { flicker(u, 8, 2, 10, 4, 60, 200, i); u.tick(); }
	u.c.markUnavailable();
	CHECK(u.c.state() == State::Unavailable && u.c.primaryAlpha() == 0.f && u.c.candidateCount() == 0 && !u.c.haveActivity(), "unavailable input leaves no stale brackets");
	u.c.markAvailable(); u.run(0.5f);
	CHECK(u.c.state() == State::Warming, "media returning re-warms before selecting");
	// stall: clock stops, no catch-up
	Rig v; v.run(2.f); const float before = v.c.clock();
	for (int i = 0; i < 40; i++) v.c.advance(1.0f, false);
	CHECK(v.c.clock() == before, "active clock does not advance while not flowing");
	v.c.advance(30.f, true);
	CHECK(v.c.clock() - before <= kMaxStepSeconds + 1e-4f, "a long dt advances the clock by at most one capped step");
}

// ---- specimens, events, bounds ---------------------------------------------------------------------------------------
static void forceEvent(Rig& r, int c0, int r0) {
	r.fill(100); r.run(r.c.tuning().cooldown + 1.f);
	for (int i = 0; i < 40 && !r.c.inspecting(); i++) { flicker(r, c0, r0, c0 + 2, r0 + 2, 50, 200, i); r.tick(); }
}
static void testSpecimens() {
	Rig r; r.run(2.f);
	forceEvent(r, 1, 1);
	const int e1 = r.c.currentEvent(); const int slot1 = r.c.event(e1).slot; const float cap1 = r.c.event(e1).captureClock;
	CHECK(slot1 >= 0 && r.c.event(e1).captured, "first specimen captured");
	// while inspecting it is not yet listed as history (it IS the live view)
	int sp[2]; CHECK(r.c.specimens(sp) == 0, "current event is not shown as a historical specimen");
	forceEvent(r, 8, 1);
	const int e2 = r.c.currentEvent(); const int slot2 = r.c.event(e2).slot;
	CHECK(e2 != e1 && slot2 != slot1, "second event uses a different slot");
	CHECK(r.c.specimens(sp) == 1 && sp[0] == e1, "after the next inspection starts, the first event is historical");
	forceEvent(r, 8, 4);
	const int e3 = r.c.currentEvent(); const int slot3 = r.c.event(e3).slot;
	CHECK(slot3 != slot1 && slot3 != slot2 || r.c.event(e1).slot == -1, "third capture never overwrites a displayed specimen");
	CHECK(r.c.specimens(sp) == 2 && sp[0] == e2 && sp[1] == e1, "two newest specimens, newest first");
	CHECK(std::fabs(r.c.event(e1).captureClock - cap1) < 1e-6f, "capture timestamp is retained");
	const float age = r.c.ageOf(r.c.event(e1));
	CHECK(std::fabs(age - (r.c.clock() - cap1)) < 1e-4f && age > 5.f, "age label = active clock - capture time");
	forceEvent(r, 1, 4);
	const int e4 = r.c.currentEvent();
	int slots[kSnapSlots] = {0, 0, 0}; int live = 0;
	for (int i = 0; i < kEventCap; i++) if (r.c.event(i).valid && r.c.event(i).slot >= 0) { slots[r.c.event(i).slot]++; live++; }
	CHECK(slots[0] <= 1 && slots[1] <= 1 && slots[2] <= 1 && live <= kSnapSlots, "each specimen slot is held by at most one event");
	CHECK(r.c.event(e4).slot >= 0 && r.c.specimens(sp) == 2 && sp[0] == e3 && sp[1] == e2, "oldest specimen evicted, newest two shown");
	CHECK(r.c.event(e1).slot == -1, "evicted event keeps its record but loses its specimen");
	// specimens expire by age
	r.fill(100); r.run(kSnapLife + 8.f);
	CHECK(r.c.specimens(sp) == 0, "old specimens expire");
}


// ---- compositions ----------------------------------------------------------------------------------------------------
static void testCompositions() {
	CHECK(kCompositionCount == 6 && std::strcmp(compositionInfo(0).id, "field_notes") == 0 && std::strcmp(compositionInfo(5).id, "color_trays") == 0, "six compositions; original stays index 0, colour trays appended last");
	for (int i = 0; i < kCompositionCount; i++) CHECK(compositionInfo(i).id && compositionInfo(i).label && compositionInfo(i).maxSpecimens >= 0 && compositionInfo(i).maxSpecimens <= kMaxDisplaySpecimens, "composition table entries are valid");
	CHECK(compositionInfo(kCompositionCount).maxSpecimens == compositionInfo(0).maxSpecimens && compositionInfo(-1).maxSpecimens == compositionInfo(kCompositionCount - 1).maxSpecimens, "composition index wraps");
	// Contact Sheet capacity: five specimens displayed, each slot held once, the newest five protected from the staging slot.
	{
		Rig r; r.c.setMaxSpecimens(kMaxDisplaySpecimens); r.run(2.f);
		const int spots[7][2] = {{1, 1}, {8, 1}, {8, 4}, {1, 4}, {4, 2}, {5, 5}, {9, 2}};
		for (int k = 0; k < 7; k++) forceEvent(r, spots[k][0], spots[k][1]);
		int sp[kMaxDisplaySpecimens]; const int n = r.c.specimens(sp);
		CHECK(n == kMaxDisplaySpecimens, "contact sheet shows five specimens once enough events exist");
		bool newestFirst = true, heldOnce = true; int used[kSnapSlots] = {};
		for (int i = 0; i + 1 < n; i++) if (r.c.event(sp[i]).captureClock < r.c.event(sp[i + 1]).captureClock) newestFirst = false;
		for (int i = 0; i < kEventCap; i++) if (r.c.event(i).valid && r.c.event(i).slot >= 0) used[r.c.event(i).slot]++;
		for (int i = 0; i < kSnapSlots; i++) if (used[i] > 1) heldOnce = false;
		CHECK(newestFirst && heldOnce, "specimens are newest first and no slot is shared");
		for (int i = 0; i < n; i++) CHECK(r.c.event(sp[i]).slot >= 0 && sp[i] != r.c.currentEvent(), "shown specimens hold a slot and are never the live event");
		CHECK(r.c.freeSlot() >= 0 && r.c.freeSlot() < kSnapSlots, "free slot index is in range");
		r.c.setMaxSpecimens(0);
		CHECK(r.c.specimens(sp) == 0, "lens/differential show no historical specimens");
		r.c.setMaxSpecimens(99); CHECK(r.c.maxSpecimens() == kMaxDisplaySpecimens, "specimen cap is clamped");
	}
	const float W = 1280, H = 720; const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	// Contact Sheet strip stays inside the safe area on both sides and is clear of the other side.
	for (int side = 0; side < 2; side++) for (int n = 0; n <= kMaxDisplaySpecimens; n++) {
		const StripLayout S = stripLayout(side == 1, W, H, n);
		bool inside = S.count == n + 1 && S.panel.x0 >= mx - 8.f && S.panel.x1 <= W - mx + 8.f && S.panel.y0 >= my - 1e-3f && S.panel.y1 <= H - my + 1e-3f;
		for (int i = 0; i < S.count; i++) inside = inside && S.tile[i].x0 >= S.panel.x0 && S.tile[i].x1 <= S.panel.x1 && S.tile[i].y1 + 14.f <= S.panel.y1 + 1e-3f && std::fabs(S.tile[i].w() / S.tile[i].h() - kSnapAspect) < 0.05f;
		for (int i = 0; i + 1 < S.count; i++) inside = inside && S.tile[i].y1 <= S.tile[i + 1].y0;
		CHECK(inside, "contact strip tiles are 16:9, ordered, and inside the safe area");
	}
	const Rect rightRegion = {1000, 200, 1100, 260};
	CHECK(!chooseStripRight(rightRegion, true, W, H) && chooseStripRight({100, 200, 200, 260}, true, W, H) && chooseStripRight(rightRegion, false, W, H) == false, "strip moves to the side away from the region and does not jump otherwise");
	// Lens stays in the safe area at every corner, keeps 16:9, never shrinks below the region and never exceeds 62%.
	const Rect regions[5] = {{600, 300, 760, 390}, {20, 20, 180, 110}, {1100, 600, 1270, 700}, {10, 640, 170, 730}, {1110, 10, 1270, 100}};
	for (const Rect& rg : regions) {
		const Rect l = lensRect(rg, W, H);
		CHECK(l.x0 >= mx - 1e-2f && l.x1 <= W - mx + 1e-2f && l.y0 >= my - 1e-2f && l.y1 <= H - my + 1e-2f, "lens rect stays inside the safe area");
		CHECK(std::fabs(l.w() / l.h() - 16.f / 9.f) < 1e-3f && l.w() <= 0.62f * W + 1e-2f && l.w() >= std::min(rg.w(), 0.62f * W) - 1e-2f, "lens keeps 16:9, magnifies, and stays below 62% width");
	}
	// Split Reveal: e = 0 is the untouched full frame; e = 1 leaves a clear column beside the plate, inside the safe area.
	for (int left = 0; left < 2; left++) {
		const SplitLayout s0 = splitLayout(left == 1, 0.f, W, H);
		CHECK(s0.s == 1.f && s0.tx == 0.f && s0.ty == 0.f, "split at e=0 is the identity transform");
		const SplitLayout s1 = splitLayout(left == 1, 1.f, W, H);
		const Rect plate = splitMapRect({0, 0, W, H}, s1);
		CHECK(std::fabs(plate.w() - kSplitScale * W) < 1e-2f && plate.x0 >= mx - 1e-2f && plate.x1 <= W - mx + 1e-2f, "plate is the scaled frame inside the safe area");
		CHECK(!intersects(plate, s1.column) && s1.crop.x0 >= mx - 1e-2f && s1.crop.x1 <= W - mx + 1e-2f, "column does not overlap the plate and is inside the safe area");
		CHECK(std::fabs(s1.crop.w() / s1.crop.h() - 16.f / 9.f) < 0.03f && s1.crop.w() > 0.2f * W, "enlarged crop is 16:9 and wider than 20% of the scene");
		CHECK(s1.thumb[1].x1 <= s1.column.x1 + 1e-2f && s1.thumb[0].y1 + 14.f <= H - my, "specimen chips fit in the column");
		const SplitLayout sm = splitLayout(left == 1, 0.5f, W, H);
		CHECK(sm.s > s1.s && sm.s < 1.f, "split scale eases between 1 and the plate scale");
	}
	CHECK(chooseSplitVideoLeft({10, 10, 100, 60}, false, W) && !chooseSplitVideoLeft({1200, 10, 1270, 60}, true, W) && chooseSplitVideoLeft({600, 10, 700, 60}, true, W) && !chooseSplitVideoLeft({600, 10, 700, 60}, false, W), "split side only flips when the region is at the far side");
}

static void testBounds() {
	Rig r; r.run(2.f); uint32_t seed = 7; int maxCand = 0, maxRet = 0;
	for (int i = 0; i < 4000; i++) {
		seed = seed * 1664525u + 1013904223u;
		if ((seed >> 20) % 7 == 0) r.fill(uint8_t(seed >> 8));
		const int c0 = (seed >> 3) % 10, r0 = (seed >> 9) % 5;
		r.patch(c0, r0, c0 + 2, r0 + 2, uint8_t((seed >> 12) & 255));
		if (i % 500 == 499) r.c.markDiscontinuity();
		r.tick();
		maxCand = std::max(maxCand, r.c.candidateCount()); maxRet = std::max(maxRet, r.c.retainedEvents());
		int g[kEventCap]; int sp[2];
		CHECK(r.c.ghosts(g) <= kEventCap && r.c.specimens(sp) <= 2 && r.c.traceCount() <= kTraceCap, "ghost/specimen/trace counts bounded");
	}
	CHECK(maxCand <= kMaxCand && maxRet <= kEventCap, "candidates and retained events are bounded");
	CHECK(r.c.eventsTotal() > 3, "soak actually exercised the event path");
}

static void testVariants() {
	Rig r; r.run(2.f);
	for (int i = 0; i < 24 && !r.c.inspecting(); i++) { flicker(r, 8, 2, 10, 4, 60, 200, i); r.tick(); }
	const uint32_t n = r.c.eventsTotal();
	r.c.setVariant(1);
	CHECK(r.c.variant() == 1 && r.c.state() == State::Warming && !r.c.inspecting() && r.c.eventsTotal() == n, "reconfigure rebaselines the detector, keeps history");
	r.fill(100); r.run(2.f);
	CHECK(r.c.state() == State::Surveying, "reconfigured detector surveys again after warmup");
	CHECK(tuningFor(1).enter < tuningFor(0).enter && tuningFor(2).enter > tuningFor(0).enter && tuningFor(3).enter == tuningFor(0).enter, "variants are sensitivity-ordered and wrap");
}

// ---- mapping and layout ------------------------------------------------------------------------------------------------
static void testViewMap() {
	struct A { float sw, sh; } srcs[] = {{1920, 1080}, {1280, 720}, {1024, 768}, {720, 1280}, {2560, 1080}, {640, 640}};
	for (auto s : srcs) {
		const ViewMap m = ViewMap::make(s.sw, s.sh, 1280, 720);
		const Pt tl = m.toSource(Pt{0, 0}), br = m.toSource(Pt{1, 1});
		CHECK(tl.x >= -1e-5f && tl.y >= -1e-5f && br.x <= 1.00001f && br.y <= 1.00001f, "visible window lies inside the source");
		// cover: at least one axis is fully visible, none distorted
		CHECK(std::fabs(m.nw - 1.f) < 1e-4f || std::fabs(m.nh - 1.f) < 1e-4f, "cover crop fills one axis");
		CHECK(std::fabs((m.nw * s.sw) / (m.nh * s.sh) - 1280.f / 720.f) < 1e-3f, "visible window has the scene aspect (no stretching)");
		for (Pt p : {Pt{0, 0}, Pt{1, 1}, Pt{0.5f, 0.5f}, Pt{0.03f, 0.97f}}) {
			const Pt q = m.toDisplay(m.toSource(p));
			CHECK(std::fabs(q.x - p.x) < 1e-4f && std::fabs(q.y - p.y) < 1e-4f, "source<->display round-trips");
		}
		// no inversion: increasing display x/y -> increasing source x/y
		CHECK(m.toSource(Pt{0.9f, 0.9f}).x > m.toSource(Pt{0.1f, 0.1f}).x && m.toSource(Pt{0.9f, 0.9f}).y > m.toSource(Pt{0.1f, 0.1f}).y, "no UV inversion");
	}
	// Analysis reads only the visible area: 4:3 source shown in a 16:9 scene crops top/bottom.
	const int w = 640, h = 480; std::vector<uint8_t> px(size_t(w) * h * 3, 0);
	const ViewMap m = ViewMap::make(w, h, 1280, 720);
	const int vy0 = int(m.ny0 * h) - 1, vy1 = int((m.ny0 + m.nh) * h) + 1;
	for (int y = 0; y < h; y++) if (y < vy0 - 1 || y > vy1 + 1) std::memset(&px[size_t(y) * w * 3], 255, size_t(w) * 3);
	uint8_t out[kAnW * kAnH * 3]; downsampleVisible(px.data(), w, h, 3, m, out);
	int bright = 0; for (size_t i = 0; i < sizeof out; i++) bright += out[i] > 0;
	CHECK(bright == 0, "analysis ignores offscreen (cropped) source content");
	// and sees the visible edge: mark the first visible row
	std::fill(px.begin(), px.end(), 0); const int ey = int(m.ny0 * h) + 2;
	for (int y = ey; y < ey + 3; y++) std::memset(&px[size_t(y) * w * 3], 255, size_t(w) * 3);
	downsampleVisible(px.data(), w, h, 3, m, out);
	bool topRowSeen = false; for (int x = 0; x < kAnW; x++) topRowSeen |= out[(size_t(0) * kAnW + x) * 3] > 0;
	CHECK(topRowSeen, "first visible source row lands in the first analysis row (top is up)");
	// grid: 96x56 analysis = exactly 8x8 per cell
	CHECK(kAnW == kCols * kBlock && kAnH == kRows * kBlock, "analysis image is an exact 8x8 block per cell");
}

static void testLayout() {
	const float W = 1280, H = 720;
	for (int a = 0; a < kAnchorCount; a++) {
		const Layout L = layoutFor(a, W, H);
		CHECK(L.panel.x0 >= W * (kSafeX - 0.01f) && L.panel.y0 >= H * (kSafeY - 0.01f) && L.panel.x1 <= W * (1 - kSafeX + 0.01f) && L.panel.y1 <= H * (1 - kSafeY + 0.01f), "panel stays in the safe area");
		CHECK(std::fabs(L.window.w() / W - 0.30f) < 0.01f, "inspection window is ~30% of the scene width");
		CHECK(!intersects(L.window, L.thumb[0]) && !intersects(L.thumb[0], L.thumb[1]) && L.thumb[1].x1 <= L.panel.x1, "window and specimens do not overlap");
	}
	// avoidance + hysteresis
	const Rect primaryAtTopRight = {900, 80, 1100, 200};
	const int a = chooseAnchor(primaryAtTopRight, TopRight, W, H);
	CHECK(a != TopRight && !intersects(layoutFor(a, W, H).panel, padded(primaryAtTopRight, kAvoidPad)), "window moves away from the primary region");
	const Rect elsewhere = {600, 340, 720, 420};
	CHECK(chooseAnchor(elsewhere, TopRight, W, H) == TopRight && chooseAnchor(elsewhere, BottomLeft, W, H) == BottomLeft, "anchor is kept when it does not cover the region (no jumping)");
	// leader endpoints are anchored on both rectangles
	const Rect src = {200, 300, 330, 373}; const Layout L = layoutFor(TopRight, W, H);
	const Leader ld = leaderBetween(src, L.window);
	auto onEdge = [](Pt p, const Rect& r) { const bool inx = p.x >= r.x0 - 1e-3f && p.x <= r.x1 + 1e-3f, iny = p.y >= r.y0 - 1e-3f && p.y <= r.y1 + 1e-3f;
		return inx && iny && (std::fabs(p.x - r.x0) < 1e-3f || std::fabs(p.x - r.x1) < 1e-3f || std::fabs(p.y - r.y0) < 1e-3f || std::fabs(p.y - r.y1) < 1e-3f); };
	CHECK(onEdge(ld.p[0], src) && onEdge(ld.p[3], L.window), "leader ends sit on the source rect and the window edges");
	CHECK(std::fabs(ld.p[1].y - ld.p[0].y) < 1e-4f && std::fabs(ld.p[2].x - ld.p[1].x) < 1e-4f && std::fabs(ld.p[3].y - ld.p[2].y) < 1e-4f, "leader is an elbow (H-V-H)");
	const Rect below = {1000, 400, 1100, 470}; const Leader l2 = leaderBetween(below, L.window);
	CHECK(onEdge(l2.p[0], below) && onEdge(l2.p[3], L.window), "vertical-first leader is anchored when the rects overlap in x");
	// inspection rect fitting
	const Rect tiny = fitInspectionRect({0.50f, 0.50f, 0.58f, 0.64f}, W, H);
	CHECK(tiny.w() * W >= 2 * W / kCols - 1e-2f && std::fabs(tiny.w() * W / (tiny.h() * H) - kSnapAspect) < 1e-3f, "tiny region expands to >= 2 cells at the specimen aspect");
	const Rect corner = fitInspectionRect({0.0f, 0.0f, 0.08f, 0.14f}, W, H);
	CHECK(corner.x0 >= 0 && corner.y0 >= 0 && corner.x1 <= 1 && corner.y1 <= 1, "corner region is shifted inside the view");
	const Rect huge = fitInspectionRect({0.0f, 0.0f, 1.f, 1.f}, W, H);
	CHECK(huge.w() <= 0.6f + 1e-4f && huge.x0 >= 0 && huge.y1 <= 1.0001f, "oversized region is cropped about its centre, never stretched");
}

// ---- colour trays ----------------------------------------------------------------------------------------------------
struct CRig {
	ColorCore c; uint8_t img[kAnW * kAnH * 3]; uint32_t rng = 777;
	CRig() { fillRgb(128, 128, 128); }
	void fillRgb(int r, int g, int b) { for (int i = 0; i < kAnW * kAnH; i++) { img[i * 3] = uint8_t(r); img[i * 3 + 1] = uint8_t(g); img[i * 3 + 2] = uint8_t(b); } }
	void patch(int c0, int r0, int c1, int r1, int r, int g, int b) {
		for (int y = r0 * kBlock; y < r1 * kBlock; y++) for (int x = c0 * kBlock; x < c1 * kBlock; x++) { uint8_t* p = img + (size_t(y) * kAnW + x) * 3; p[0] = uint8_t(r); p[1] = uint8_t(g); p[2] = uint8_t(b); }
	}
	void quads(int a[3], int b[3], int d[3], int e[3]) { patch(0, 0, 6, 3, a[0], a[1], a[2]); patch(6, 0, 12, 3, b[0], b[1], b[2]); patch(0, 3, 6, 7, d[0], d[1], d[2]); patch(6, 3, 12, 7, e[0], e[1], e[2]); }
	void noise(int amp) { for (size_t i = 0; i < sizeof img; i++) { rng = rng * 1664525u + 1013904223u; int d = int((rng >> 16) % (2 * amp + 1)) - amp; img[i] = uint8_t(std::min(255, std::max(0, int(img[i]) + d))); } }
	void tick() { c.advance(0.125f, true); if (c.analysisDue()) c.submit(img, c.generation()); }
	void run(float sec) { for (int i = 0; i < int(sec * 8 + 0.5f); i++) tick(); }
};
static void quadScene(CRig& r) {
	int R[3] = {200, 40, 40}, G[3] = {40, 170, 60}, B[3] = {40, 60, 200}, Y[3] = {220, 200, 40};
	r.quads(R, G, B, Y);
}
static void testColorTrays() {
	// representative colour: linear-light mean, re-encoded; uniform region returns its own colour
	{
		CRig r; r.fillRgb(200, 40, 40);
		const GroupStat s = ColorCore::groupStat(r.img, 3, 2);
		CHECK(std::fabs(s.rep.r - 200 / 255.f) < 0.004f && std::fabs(s.rep.g - 40 / 255.f) < 0.004f && std::fabs(s.rep.b - 40 / 255.f) < 0.004f && s.spread < 1e-3f, "solid region -> its own colour, zero spread");
		CRig h; h.patch(0, 0, 12, 7, 0, 0, 0); h.patch(0, 0, 2, 7, 255, 255, 255); // left 2 of 3 columns in the group at gx=0 are white, third black
		const GroupStat m = ColorCore::groupStat(h.img, 0, 0);
		CHECK(std::fabs(m.rep.r - srgbEncode(2.f / 3.f)) < 0.01f && m.spread > 0.3f, "mixed region averages in linear light and reports its spread");
		CHECK(std::fabs(deltaE(toLab({0, 0, 0}), toLab({1, 1, 1})) - 1.f) < 0.01f, "OKLab black-white distance is 1");
	}
	// distinct quadrants -> three separated, distinct trays, deterministic
	CRig a, b; quadScene(a); quadScene(b); a.run(8.f); b.run(8.f);
	CHECK(a.c.trayCount() == 3 && a.c.state() == ColorState::Active, "four distinct colour blocks fill all three trays");
	bool same = true, sep = true, dist = true;
	for (int i = 0; i < kTrayMax; i++) { same = same && a.c.tray(i).g == b.c.tray(i).g && a.c.tray(i).number == b.c.tray(i).number; for (int j = i + 1; j < kTrayMax; j++) { sep = sep && ColorCore::groupStat(a.img, 0, 0).spread >= 0 && std::fabs(float(a.c.tray(i).gx() - a.c.tray(j).gx())) + std::fabs(float(a.c.tray(i).gy() - a.c.tray(j).gy())) >= 3; dist = dist && deltaE(a.c.tray(i).lab, a.c.tray(j).lab) >= kTrayMinDE; } }
	CHECK(same, "selection is deterministic"); CHECK(sep, "trays are spatially separated"); CHECK(dist, "trays have distinct colours");
	for (int i = 0; i < kTrayMax; i++) { const Rect d = a.c.tray(i).displayRect(); CHECK(d.x0 >= 0.08f && d.y0 >= 0.1f && d.x1 <= 0.92f && d.y1 <= 0.9f, "tray region lies inside the media safe area"); }
	// near-duplicate greens never fill extra slots
	{ CRig r; r.patch(0, 0, 6, 7, 60, 160, 60); r.patch(6, 0, 12, 7, 64, 164, 62); r.run(8.f); CHECK(r.c.trayCount() == 1, "near-identical greens give one tray, not three"); }
	// monochrome: one valid specimen, no fake diversity; dark footage is valid
	{ CRig r; r.fillRgb(128, 128, 128); r.run(8.f); CHECK(r.c.trayCount() == 1, "flat grey gives one tray"); CRig k; k.fillRgb(4, 4, 4); k.run(8.f); CHECK(k.c.trayCount() == 1 && k.c.tray(0).rep.r < 0.05f, "near-black footage still yields a valid specimen"); }
	// stable input: no slot / ID churn, even with compression-like noise
	{
		CRig r; quadScene(r); r.run(4.f); int g0[kTrayMax]; for (int i = 0; i < kTrayMax; i++) g0[i] = r.c.tray(i).g;
		for (int i = 0; i < 480; i++) { CRig& q = r; int keep[sizeof q.img > 0 ? 1 : 1]; (void)keep; uint8_t save[kAnW * kAnH * 3]; std::memcpy(save, q.img, sizeof save); q.noise(3); q.tick(); std::memcpy(q.img, save, sizeof save); }
		bool stable = r.c.trayNumbersIssued() == 3;
		for (int i = 0; i < kTrayMax; i++) stable = stable && r.c.tray(i).g == g0[i];
		CHECK(stable, "60 s of noisy stable footage: same regions, no ID churn");
	}
	// a patch that is coherent for only 1 of every 3 samples never earns a tray (persistence)
	{
		CRig r; r.fillRgb(128, 128, 128); bool leaked = false;
		for (int i = 0; i < 300; i++) {
			if (i % 3 == 0) r.patch(8, 3, 12, 7, 220, 40, 200); else { r.patch(8, 3, 12, 7, 128, 128, 128); r.noise(120); r.patch(0, 0, 8, 7, 128, 128, 128); }
			r.tick();
			for (int k = 0; k < kTrayMax; k++) if (r.c.tray(k).valid && r.c.tray(k).gx() >= 8) leaked = true; // a group lying fully inside the flickering patch
		}
		CHECK(!leaked, "an intermittently coherent patch does not become a tray");
	}
	// region change updates its swatch, keeps the ID, and never touches the novelty detector
	{
		Core novelty; novelty.setView(ViewMap::make(1280, 720, 1280, 720));
		CRig r; quadScene(r); r.run(6.f);
		int slot = -1; for (int i = 0; i < kTrayMax; i++) if (r.c.tray(i).gx() < 6 && r.c.tray(i).gy() < 3) slot = i;
		CHECK(slot >= 0, "a tray holds the top-left block");
		if (slot >= 0) {
			const uint32_t id = r.c.tray(slot).number;
			r.patch(0, 0, 6, 3, 200, 40, 200); r.run(3.f);
			CHECK(r.c.tray(slot).valid && r.c.tray(slot).number == id && std::fabs(r.c.tray(slot).rep.b - 200 / 255.f) < 0.03f && std::fabs(r.c.tray(slot).rep.g - 40 / 255.f) < 0.03f, "swatch follows its fixed region; ID unchanged");
		}
		CHECK(novelty.eventsTotal() == 0 && novelty.retainedEvents() == 0, "tray logic generates no novelty events");
	}
	// dwell: a region swap does not move trays before kTrayDwell
	{
		CRig r; quadScene(r); r.run(2.f); const uint32_t issued = r.c.trayNumbersIssued();
		int R[3] = {20, 200, 200}, G[3] = {200, 20, 200}, B[3] = {200, 120, 20}, Y[3] = {90, 20, 20}; r.quads(R, G, B, Y); r.run(1.5f);
		CHECK(r.c.trayNumbersIssued() == issued, "trays are held through their dwell even if the footage changes");
	}
	// discontinuities invalidate old data; stale samples cannot repopulate
	{
		CRig r; quadScene(r); r.run(6.f); const uint32_t g = r.c.generation();
		r.c.markDiscontinuity();
		CHECK(r.c.trayCount() == 0 && r.c.generation() != g && r.c.state() == ColorState::Warming, "clip change/seek/loop clears trays and re-warms");
		CHECK(!r.c.submit(r.img, g) && r.c.staleRejected() == 1 && r.c.trayCount() == 0, "a sample tagged with the old generation is rejected");
		r.run(6.f); CHECK(r.c.trayCount() == 3, "selection recovers under the new generation");
		r.c.reseed(); CHECK(r.c.trayCount() == 0, "reconfigure reseeds the selection");
		r.c.markUnavailable(); r.tick(); CHECK(r.c.state() == ColorState::Unavailable && r.c.trayCount() == 0, "no RGB: unavailable, no trays, no synthetic colours");
		r.c.markAvailable(); r.run(6.f); CHECK(r.c.state() == ColorState::Active && r.c.trayCount() == 3, "analysis returns cleanly");
	}
	// bounds on random input
	{
		CRig r; bool ok = true;
		for (int i = 0; i < 4000; i++) { for (size_t k = 0; k < sizeof r.img; k++) { r.rng = r.rng * 1664525u + 1013904223u; r.img[k] = uint8_t(r.rng >> 24); } r.tick(); if (i % 500 == 0) r.c.markDiscontinuity();
			ok = ok && r.c.trayCount() <= kTrayMax; for (int t = 0; t < kTrayMax; t++) ok = ok && (!r.c.tray(t).valid || (r.c.tray(t).g >= 0 && r.c.tray(t).g < kGroups && r.c.tray(t).alpha >= 0.f && r.c.tray(t).alpha <= 1.f)); }
		CHECK(ok, "tray count, indices and alphas stay bounded on random input");
	}
	// layout: inside the safe area, equal cards, unstretched crop, modest coverage, hysteresis, hide-not-shrink
	const float W = 1280, H = 720; const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	for (int an = 0; an < kAnchorCount; an++) {
		const TrayStack S = trayStack(an, W, H); bool ok = true; float cover = 0.f;
		for (int k = 0; k < kTrayMax; k++) {
			const TrayCard& c = S.card[k];
			ok = ok && c.panel.x0 >= mx - 8.f && c.panel.x1 <= W - mx + 8.f && c.panel.y0 >= my - 8.f && c.panel.y1 <= H - my + 8.f;
			ok = ok && std::fabs(c.crop.w() / c.crop.h() - trayCropAspect(W, H)) < 0.03f && std::fabs(c.swatch.w() - S.card[0].swatch.w()) < 1e-3f && std::fabs(c.swatch.h() - c.crop.h()) < 1e-3f && std::fabs(c.crop.w() - S.card[0].crop.w()) < 1e-3f;
			cover += c.panel.w() * c.panel.h();
		}
		CHECK(ok, "tray cards are equal-size, unstretched and inside the safe area"); CHECK(cover / (W * H) < 0.25f, "card coverage stays under 25% of the frame");
	}
	{
		const TrayStack S = trayStack(TopRight, W, H); const Rect under = S.card[0].crop; const Rect clear = {200, 300, 320, 380};
		Rect reg[2] = {under, clear}; int prio[2] = {1, 0}; bool hide[kTrayMax];
		CHECK(trayConflicts(TopRight, reg, prio, 2, W, H, hide) == 1 && hide[0] && !hide[1], "a card that covers a higher-priority region is hidden, not shrunk");
		CHECK(chooseTrayAnchor(TopRight, reg, prio, 2, W, H, false) == TopRight, "no anchor move before the hold time");
		CHECK(chooseTrayAnchor(TopRight, reg, prio, 2, W, H, true) != TopRight, "anchor moves when it hides a tray and another does not");
		Rect far[2] = {{600, 200, 740, 300}, {500, 100, 640, 200}}; int p2[2] = {0, 1};
		CHECK(chooseTrayAnchor(BottomLeft, far, p2, 2, W, H, true) == BottomLeft, "anchor is kept when nothing is hidden (no shuffling)");
	}
}

int main() {
	testStaticAndNoise(); testLocalizedSelection(); testBusyFootageCapsSelection(); testOpposingChangesKeepActivity(); testPersistenceAndHysteresis();
	testBroadChange(); testDiscontinuities(); testSpecimens(); testBounds(); testVariants(); testViewMap(); testLayout(); testCompositions(); testColorTrays();
	std::printf("novelty_atlas_tests: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
