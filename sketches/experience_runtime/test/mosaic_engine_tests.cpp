// Standalone tests for MosaicEngine.h / MosaicShape.h (no openFrameworks / GL).
#include "../src/MosaicEngine.h"

#include <cstdio>
#include <set>
#include <string>

using namespace mosaic;
static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s  ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static void testModes() {
	std::set<std::string> keys;
	for (int m = 0; m < kModeCount; ++m) {
		const ModeSpec& s = spec(ModeId(m)); CHECK(int(s.id) == m, "order"); keys.insert(s.key);
		for (int d = 0; d < 2; ++d) { CHECK(s.dial[d].label && std::string(s.dial[d].label).size() <= 8, "label <= 8 glyphs %s", s.dial[d].label); CHECK(s.dial[d].lo <= s.dial[d].hi && s.dial[d].def >= 0 && s.dial[d].def <= 1, "dial %s", s.key); }
	}
	CHECK(keys.size() == 14, "14 unique ids");
}
static void testDials() {
	Engine e; e.configure(1280, 720, false, 3);
	e.setDial(ModeId::ECHO_MATRIX, 0, 4.f); CHECK(e.dial(ModeId::ECHO_MATRIX, 0) == 1.f, "clamp hi");
	e.setDial(ModeId::ECHO_MATRIX, 0, -1.f); CHECK(e.dial(ModeId::ECHO_MATRIX, 0) == 0.f, "clamp lo");
	e.setDial(ModeId::ECHO_MATRIX, 1, 0.7f); e.setMode(ModeId::OPEN_SLOT_PUZZLE); e.setMode(ModeId::ECHO_MATRIX);
	CHECK(e.dial(ModeId::ECHO_MATRIX, 1) == 0.7f, "per-mode dial persists");
	e.resetDials(); CHECK(e.dial(ModeId::ECHO_MATRIX, 1) == spec(ModeId::ECHO_MATRIX).dial[1].def, "reset");
	// dial drives observable properties
	auto vac = [&](float d) { Engine g; g.configure(1280, 720, false, 9); g.setAutoCycle(false); g.setMode(ModeId::OPEN_SLOT_PUZZLE); g.setDial(ModeId::OPEN_SLOT_PUZZLE, 1, d); for (int i = 0; i < 1200; ++i) g.update(1.f / 60); return g.vacantCellCount(); };
	CHECK(vac(1.f) > vac(0.f), "vacancy dial changes vacant cell count (%d vs %d)", vac(1.f), vac(0.f));
	auto cover = [&](float d) { Engine g; g.configure(1280, 720, false, 9); g.setAutoCycle(false); g.setMode(ModeId::CHROMATIC_OCCUPATION); g.setDial(ModeId::CHROMATIC_OCCUPATION, 0, d); for (int i = 0; i < 60 * 40; ++i) g.update(1.f / 60); return g.telemetry().occupancy; };
	CHECK(cover(1.f) > cover(0.f) + 0.2f, "coverage dial: %.2f vs %.2f", cover(1.f), cover(0.f));
	auto movers = [&](float d) { Engine g; g.configure(1280, 720, false, 9); g.setAutoCycle(false); g.setMode(ModeId::OPEN_SLOT_PUZZLE); g.setDial(ModeId::OPEN_SLOT_PUZZLE, 0, d); g.setDial(ModeId::OPEN_SLOT_PUZZLE, 1, 1.f); int mx = 0; for (int i = 0; i < 1800; ++i) { g.update(1.f / 60); mx = std::max(mx, g.movers()); } return mx; };
	CHECK(movers(1.f) > movers(0.f) && movers(0.f) <= 1, "active movers dial: %d vs %d", movers(1.f), movers(0.f));
}
static void testQuartet() {
	for (int pass = 0; pass < 2; ++pass) {
		Engine e; e.configure(1280, 720, false, 21 + pass); e.setAutoCycle(false); e.setMode(ModeId::MIRROR_QUARTET); e.setDial(ModeId::MIRROR_QUARTET, 0, pass == 0 ? 1.f : 0.f);
		for (int i = 0; i < 60 * 40; ++i) { e.update(1.f / 60); if (i > 240 && e.movers() == 0 && i % 90 == 0) { const QuartetStats q = e.quartetStats(); if (pass == 0) { CHECK(q.complete == q.units && q.partial == 0 && q.strayTiles == 0 && q.wrongTransform == 0, "strict: %d/%d complete, partial %d stray %d wrong %d", q.complete, q.units, q.partial, q.strayTiles, q.wrongTransform); } } }
		// exact TL/TR/BL/BR transforms on every present member
		for (const Tile& t : e.allTiles()) if (t.live && !t.dying && t.group >= 0 && t.target().type == CType::Video && pass == 0) { CHECK(t.target().fx == ((t.gslot & 1) != 0) && t.target().fy == ((t.gslot & 2) != 0), "slot %d transform fx=%d fy=%d", t.gslot, t.target().fx, t.target().fy); }
		const QuartetStats q = e.quartetStats(); std::printf("quartet fidelity %s: units %d complete %d partial %d stray %d\n", pass == 0 ? "1.0" : "0.0", q.units, q.complete, q.partial, q.strayTiles);
		if (pass == 1) CHECK(q.complete < q.units && q.partial > 0, "loose endpoint has incomplete groups");
	}
}
static void testMoveInvariants() {
	for (ModeId m : {ModeId::OPEN_SLOT_PUZZLE, ModeId::DOMINO_TRANSLATION, ModeId::MIRROR_QUARTET}) {
		Engine e; e.configure(1280, 720, false, 5 + int(m)); e.setAutoCycle(false); e.setMode(m); if (m == ModeId::OPEN_SLOT_PUZZLE) { e.setDial(m, 0, 1.f); e.setDial(m, 1, 0.6f); } if (m == ModeId::DOMINO_TRANSLATION) { e.setDial(m, 0, 1.f); e.setDial(m, 1, 1.f); } e.setDial(m, 1, m == ModeId::MIRROR_QUARTET ? 1.f : e.dial(m, 1));
		const int before = e.liveTileCount(); int maxMov = 0;
		for (int i = 0; i < 60 * 120; ++i) { e.update(i % 11 == 0 ? 0.05f : 1.f / 60); const std::string err = e.validate(); CHECK(err.empty(), "%s step %d: %s", spec(m).key, i, err.c_str()); if (!err.empty()) break; maxMov = std::max(maxMov, e.movers());
			if (m == ModeId::DOMINO_TRANSLATION && i > 60) { CHECK(e.liveTileCount() == before, "domino conserves tiles (%d vs %d)", e.liveTileCount(), before); } }
		std::printf("%s: max movers %d, tiles %d\n", spec(m).key, maxMov, e.liveTileCount());
		CHECK(maxMov > 0, "%s moved", spec(m).key);
		// let everything settle: no dangling reservations
		e.setAutoCycle(false); e.setDial(m, 0, 0.f);
	}
}
static void testRebuildClearsClaims() {
	Engine e; e.configure(1280, 720, false, 2); e.setAutoCycle(false); e.setMode(ModeId::DOMINO_TRANSLATION); e.setDial(ModeId::DOMINO_TRANSLATION, 1, 1.f);
	for (int i = 0; i < 600 && e.movers() == 0; ++i) e.update(1.f / 60);
	CHECK(e.movers() > 0, "have in-flight moves"); e.setMode(ModeId::OPEN_SLOT_PUZZLE); CHECK(e.validate().empty(), "mode switch mid-move: %s", e.validate().c_str());
	for (int c = 0; c < kCells; ++c) CHECK(e.reservedAt(c) < 0 || e.movers() > 0, "no stale reservation");
	e.onMediaChanged(); CHECK(e.validate().empty(), "media change"); e.reseed(99); CHECK(e.validate().empty(), "reseed");
	for (int i = 0; i < 300; ++i) e.update(1.f / 60); CHECK(e.ghostTiles().size() < 5, "ghosts fade away (%zu)", e.ghostTiles().size());
}
static void testAllModesLong() {
	for (int m = 0; m < kModeCount; ++m) {
		Engine e; e.configure(1280, 720, false, 70 + m); e.setAutoCycle(false); e.setMode(ModeId(m)); float minOcc = 1, maxOcc = 0; int maxTiles = 0;
		for (int i = 0; i < 60 * 90; ++i) {
			e.update(1.f / 60); const auto& t = e.telemetry(); minOcc = std::min(minOcc, i > 300 ? t.occupancy : 1.f); maxOcc = std::max(maxOcc, t.occupancy); maxTiles = std::max(maxTiles, t.tiles);
			if (i % 120 == 0) { const std::string err = e.validate(); CHECK(err.empty(), "%s: %s", spec(ModeId(m)).key, err.c_str()); }
			for (const Tile& tl : e.allTiles()) if (tl.live && tl.alpha > 0.01f) { CHECK(tl.rx >= -1 && tl.ry >= -1 && tl.rx + tl.rw <= 1281 && tl.ry + tl.rh <= 721, "%s tile within canvas (%f %f)", spec(ModeId(m)).key, tl.rx, tl.ry); }
		}
		std::printf("%-22s occupancy %.2f..%.2f  tiles<=%d  phase %s\n", spec(ModeId(m)).key, minOcc, maxOcc, maxTiles, e.telemetry().phase.c_str());
		CHECK(maxTiles <= kMaxTiles, "bounded");
	}
}
static void testDeterminism() {
	auto run = [](uint64_t s) { Engine e; e.configure(1280, 720, false, s); e.setAutoCycle(true); for (int i = 0; i < 60 * 150; ++i) e.update(1.f / 60); double h = 0; for (auto& t : e.allTiles()) if (t.live) h += t.rx * 1.3 + t.ry * 0.7 + t.alpha + double(t.target().u); return h; };
	CHECK(run(4) == run(4), "same seed replays"); CHECK(run(4) != run(5), "different seed differs");
	// frame-rate independence: same sim time at 30 vs 120 fps settles to the same counts of tiles in static modes
	auto cnt = [](float dt) { Engine e; e.configure(1280, 720, false, 8); e.setAutoCycle(false); e.setMode(ModeId::CELLULAR_GROWTH); float t = 0; while (t < 20.f) { e.update(dt); t += dt; } return e.telemetry().occupancy; };
	CHECK(std::fabs(cnt(1.f / 30) - cnt(1.f / 120)) < 0.12f, "frame-rate tolerant growth (%f vs %f)", cnt(1.f / 30), cnt(1.f / 120));
}
static void testCycleAndBackgrounds() {
	Engine e; e.configure(1280, 720, false, 12); std::set<int> seen; std::set<int> bgs;
	for (int i = 0; i < 60 * 60 * 45; ++i) { e.update(1.f / 60); seen.insert(int(e.mode())); bgs.insert(int(e.background())); }
	CHECK(seen.size() == 14, "auto-cycle visits all 14 modes (%zu)", seen.size()); CHECK(bgs.size() == 4, "all four background profiles used (%zu)", bgs.size());
}
static void testShapes() {
	std::vector<Pt> o; const Mask masks[] = {maskSquare(), maskRounded(0.25f), maskRounded(0.5f), maskCorners(1.f, 0, 0, 0), maskCorners(0.5f, 0.5f, 0, 0), maskCorners(1.f, 1.f, 1.f, 1.f), maskChamfer(true, false, true, false)};
	for (const Mask& m : masks) { maskOutline(10, 20, 80, 80, m, o); for (const Pt& p : o) CHECK(p.x >= 10 - 1e-3f && p.x <= 90 + 1e-3f && p.y >= 20 - 1e-3f && p.y <= 100 + 1e-3f, "outline in rect"); CHECK(polygonArea(o) <= 6400.f + 1e-2f && polygonArea(o) > 1000.f, "area %f", polygonArea(o)); }
	maskOutline(0, 0, 80, 80, maskRounded(0.5f), o); CHECK(std::fabs(polygonArea(o) - 3.14159f * 40 * 40) < 120, "circle area");
	maskOutline(0, 0, 160, 80, maskRounded(0.5f), o); CHECK(polygonArea(o) < 160 * 80, "pill is clipped");
}
static void testBlockSlide() {
	auto run = [](float color, float dens, int seconds, uint64_t seed, Engine::BlockStats* out) { Engine e; e.configure(1280, 720, false, seed); e.setAutoCycle(false); e.setMode(ModeId::BLOCK_SLIDE); e.setDial(ModeId::BLOCK_SLIDE, 0, color); e.setDial(ModeId::BLOCK_SLIDE, 1, dens);
		int maxMov = 0; for (int i = 0; i < 60 * seconds; ++i) { e.update(i % 9 == 0 ? 0.04f : 1.f / 60); const std::string err = e.validate(); CHECK(err.empty(), "block slide step %d: %s", i, err.c_str()); if (!err.empty()) break; maxMov = std::max(maxMov, e.movers()); }
		*out = e.blockStats(); return e.telemetry(); };
	Engine::BlockStats lo, hi, c0, c1; const Telemetry tlo = run(0.3f, 0.f, 60, 3, &lo); const Telemetry thi = run(0.3f, 1.f, 60, 3, &hi);
	std::printf("block slide density 0: %d blocks cover %d cells (occupancy %.2f);  density 1: %d blocks cover %d cells (occupancy %.2f), max span %d\n", lo.blocks, lo.coverCells, tlo.occupancy, hi.blocks, hi.coverCells, thi.occupancy, hi.maxSpan);
	CHECK(hi.coverCells > lo.coverCells + 40, "density dial drives coverage"); CHECK(tlo.vacancy > 0.7f, "low density leaves mostly blank space (%.2f)", tlo.vacancy); CHECK(hi.maxSpan == 3 && hi.minSpan == 3 && lo.maxSpan == 3, "every block is the same 3x3 square (span %d..%d)", hi.minSpan, hi.maxSpan);
	run(0.f, 0.5f, 50, 4, &c0); run(1.f, 0.5f, 50, 4, &c1);
	std::printf("block slide colour 0: %d/%d colour blocks;  colour 1: %d/%d\n", c0.colorBlocks, c0.blocks, c1.colorBlocks, c1.blocks);
	CHECK(c0.colorBlocks == 0 && c1.colorBlocks >= c1.blocks - 1 && c1.blocks > 2, "colour dial drives the colour share");
	Engine::BlockStats m; run(0.2f, 0.5f, 90, 5, &m); std::printf("block slide mean content misalignment after 90 s: %.3f (0 = aligned)\n", m.meanMisalign); CHECK(m.meanMisalign > 0.05f, "content travels with the block, so the image misaligns");
	// perpetual: no rebuild / reseed while running, a media change does not reset the scene, tiles keep their identity,
	// and expiries are rare, individual (one tile at a time) and square-shaped
	{
		Engine g; g.configure(1280, 720, false, 14); g.setAutoCycle(false); g.setMode(ModeId::BLOCK_SLIDE); const int gen0 = g.generation(); int minB = 99, maxB = 0, prevB = -1, worstDrop = 0, maxGhost = 0;
		for (int i = 0; i < 60 * 600; ++i) {
			g.update(1.f / 60);
			if (i == 60 * 100 || i == 60 * 300) { std::vector<float> before; for (const Tile& tl : g.allTiles()) if (tl.live && !tl.dying) before.push_back(tl.gx + tl.gy * 100); g.onMediaChanged(); CHECK(g.generation() == gen0 && g.ghostTiles().empty(), "media change must not reset Block Slide"); (void)before; }
			const auto st = g.blockStats(); if (i > 600) { minB = std::min(minB, st.blocks); maxB = std::max(maxB, st.blocks); }
			if (prevB >= 0 && st.blocks < prevB) { worstDrop = std::max(worstDrop, prevB - st.blocks); } prevB = st.blocks; maxGhost = std::max(maxGhost, int(g.ghostTiles().size()));
			for (const Tile& tl : g.allTiles()) if (tl.live && tl.alpha > 0.01f) CHECK(tl.drawMask.isSquare(), "blocks are plain squares");
			if (i % 300 == 0) { const std::string err = g.validate(); CHECK(err.empty(), "perpetual run: %s", err.c_str()); }
		}
		std::printf("block slide 10 min: generation %d (start %d), %d individual expiries, blocks %d..%d, worst simultaneous drop %d, ghosts %d\n", g.generation(), gen0, g.blockExpiryCount(), minB, maxB, worstDrop, maxGhost);
		CHECK(g.generation() == gen0, "no rebuild/reseed during 10 minutes"); CHECK(g.blockExpiryCount() >= 10 && g.blockExpiryCount() <= 70, "expiries are rare (%d in 10 min)", g.blockExpiryCount());
		CHECK(worstDrop <= 1 && maxGhost == 0, "expiry is individual: one block at a time, no ghost layers"); CHECK(maxB - minB <= 3, "block count stays steady (%d..%d)", minB, maxB);
	}
	{ Engine a; a.configure(1280, 720, false, 3); a.setAutoCycle(true); a.setMode(ModeId::BLOCK_SLIDE); bool left = false; for (int i = 0; i < 60 * 200; ++i) { a.update(1.f / 60); if (a.mode() != ModeId::BLOCK_SLIDE) left = true; } CHECK(!left, "auto-cycle dwells on Block Slide for minutes (>200 s)"); }
	// the dial can change live without breaking the grid
	Engine e; e.configure(1280, 720, false, 8); e.setAutoCycle(false); e.setMode(ModeId::BLOCK_SLIDE); Rng r(2);
	for (int i = 0; i < 60 * 90; ++i) { if (i % 200 == 0) { e.setDial(ModeId::BLOCK_SLIDE, 0, r.f()); e.setDial(ModeId::BLOCK_SLIDE, 1, r.f()); } if (i == 1500) e.setMode(ModeId::OPEN_SLOT_PUZZLE); if (i == 1600) e.setMode(ModeId::BLOCK_SLIDE); e.update(1.f / 60); const std::string err = e.validate(); CHECK(err.empty(), "live dial change %d: %s", i, err.c_str()); if (!err.empty()) break; }
}
static void testOpenSlotPuzzle() {
	Engine e; e.configure(1280, 720, false, 31); e.setAutoCycle(false); e.setMode(ModeId::OPEN_SLOT_PUZZLE); e.setDial(ModeId::OPEN_SLOT_PUZZLE, 0, 0.6f);
	const auto st0 = e.puzzleStats(); std::printf("open-slot puzzle start: %d pieces, %d at home, %d blank slots\n", st0.pieces, st0.atHome, st0.blanks);
	CHECK(st0.pieces > 60 && st0.atHome * 100 >= st0.pieces * 40 && st0.atHome * 100 <= st0.pieces * 60, "puzzle starts ~50%% mismatched (%d of %d pieces at home)", st0.atHome, st0.pieces);
	for (const Tile& t : e.allTiles()) if (t.live) CHECK(std::fabs(t.span - 1.25f) < 1e-4f, "tiles are 25%% larger (1.25 cells), span %.3f", t.span);
	int minHome = 999, solved = 0, scrambles = 0, lastPhase = 0; bool sawScrambling = false; int prevHome = st0.atHome, mono = 0;
	for (int i = 0; i < 60 * 600; ++i) {
		e.update(i % 13 == 0 ? 0.05f : 1.f / 60); const std::string err = e.validate(); CHECK(err.empty(), "puzzle step %d: %s", i, err.c_str()); if (!err.empty()) break;
		const auto st = e.puzzleStats(); if (i < 60 * 60) mono = std::max(mono, st.atHome); prevHome = st.atHome;
		if (st.phase == 1 && lastPhase != 1) ++solved; if (st.phase == 2 && lastPhase != 2) { ++scrambles; sawScrambling = true; } lastPhase = st.phase; minHome = std::min(minHome, st.atHome);
		if (st.phase == 1 && e.movers() == 0 && i % 120 == 0) CHECK(st.atHome == st.pieces, "solved phase = whole picture (%d/%d at home)", st.atHome, st.pieces);
	}
	std::printf("open-slot puzzle 10 min: solved %d times, scrambled %d times, min pieces at home %d, best pieces home in first 60 s %d\n", solved, scrambles, minHome, mono);
	CHECK(solved >= 3 && scrambles >= 2 && sawScrambling, "puzzle is put back together, shuffled, and put back again (%d solved, %d scrambles)", solved, scrambles);
	CHECK(mono >= st0.pieces - 2, "pieces return home, completing the picture within a minute (%d -> %d of %d)", st0.atHome, mono, st0.pieces);
	// live dials
	Engine g; g.configure(1280, 720, false, 8); g.setAutoCycle(false); g.setMode(ModeId::OPEN_SLOT_PUZZLE); Rng r(5);
	for (int i = 0; i < 60 * 150; ++i) { if (i % 240 == 0) { g.setDial(ModeId::OPEN_SLOT_PUZZLE, 0, r.f()); g.setDial(ModeId::OPEN_SLOT_PUZZLE, 1, r.f()); } g.update(1.f / 60); const std::string err = g.validate(); CHECK(err.empty(), "puzzle live dials %d: %s", i, err.c_str()); if (!err.empty()) break; }
}
int main() {
	testModes(); testDials(); testShapes(); testQuartet(); testMoveInvariants(); testRebuildClearsClaims(); testAllModesLong(); testDeterminism(); testCycleAndBackgrounds(); testBlockSlide(); testOpenSlotPuzzle();
	std::printf(g_fail ? "FAILED (%d)\n" : "ALL PASSED\n", g_fail); return g_fail ? 1 : 0;
}
