// Spatial Fragmentation geometry/dial tests (bare compiler, no OF/GL).
#include "SpatialFragmentationParams.h"
#include <cmath>
#include <cstdio>
using namespace spatfrag;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
int main() {
	// Square cells: one integer edge for both axes; cols/rows cover the viewport with partial edge cells.
	for (auto wh : {std::pair<int,int>{1280,720}, {720,1280}, {1920,1080}, {800,800}, {1366,768}}) {
		for (float d : {0.f, 0.4f, 1.f}) {
			const GridGeometry g = computeGrid(wh.first, wh.second, tileFraction(d));
			CHECK(g.cellPx >= 4);
			CHECK((g.cols - 1) * g.cellPx + g.partialW == wh.first);
			CHECK((g.rows - 1) * g.cellPx + g.partialH == wh.second);
			CHECK(g.partialW > 0 && g.partialW <= g.cellPx && g.partialH > 0 && g.partialH <= g.cellPx);
		}
	}
	// Same dial gives the same cell in landscape and portrait (shorter side drives it).
	CHECK(computeGrid(1280, 720, 0.1f).cellPx == computeGrid(720, 1280, 0.1f).cellPx);
	// Resolution aware: doubling the render size doubles the cell.
	CHECK(computeGrid(2560, 1440, 0.1f).cellPx == 2 * computeGrid(1280, 720, 0.1f).cellPx);
	CHECK(computeGrid(0, 720, 0.1f).cols == 0);
	// Zero strength dial is exact identity; monotone above it.
	CHECK(strengthCells(0.f) == 0.f);
	CHECK(strengthCells(0.5f) < strengthCells(1.f));
	// Defaults per brief: coherent noise, black boundary.
	Dials d; CHECK(d.pattern == int(Pattern::CoherentNoise)); CHECK(d.boundary == int(Boundary::Black));
	// CPU displacement mirror (HUD schematic only): finite, zero-pattern sanity, deterministic, bounded for every pattern
	for (int pat = 0; pat < kPatterns; ++pat) {
		cpu::Field F; F.gridX = 20.f; F.gridY = 11.f; F.freq = frequency(0.4f); F.rate = rate(0.4f); F.seedA = 12.3f; F.seedB = 45.6f; F.dirX = 0.7071f; F.dirY = 0.7071f;
		float maxMag = 0.f;
		for (float t : {0.f, 1.7f, 9.3f}) for (int y = 0; y < 11; ++y) for (int x = 0; x < 20; ++x) {
			float ox, oy, ox2, oy2; cpu::displacement(pat, float(x), float(y), t, F, ox, oy); cpu::displacement(pat, float(x), float(y), t, F, ox2, oy2);
			CHECK(std::isfinite(ox) && std::isfinite(oy)); CHECK(ox == ox2 && oy == oy2);
			maxMag = std::max(maxMag, std::sqrt(ox * ox + oy * oy));
		}
		CHECK(maxMag > 0.1f && maxMag < 3.0f); // every pattern moves, none explodes
	}
	std::printf(fails ? "FAILED\n" : "spatial_fragmentation_tests: all passed\n");
	return fails ? 1 : 0;
}
