// Global software brightness — detent / clamp / easing rules (OF-free).
#include "BrightnessModel.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

using namespace brightness;

namespace {
int g_total = 0, g_failures = 0;
void check(bool cond, const std::string& what) {
	g_total++;
	if (!cond) { g_failures++; std::cerr << "FAIL: " << what << "\n"; }
}
bool near(float a, float b) { return std::abs(a - b) < 1e-4f; }

void test_validity() {
	check(valid(0.10f) && valid(1.0f) && valid(0.55f), "range endpoints and interior valid");
	check(!valid(0.0f) && !valid(0.09f) && !valid(1.01f) && !valid(-0.5f), "zero, below min and above max invalid");
	check(!valid(std::numeric_limits<float>::quiet_NaN()) && !valid(std::numeric_limits<float>::infinity()), "nonfinite invalid");
	check(near(clampToRange(5.0f), 1.0f) && near(clampToRange(0.01f), 0.10f), "clampToRange");
}

void test_level_for() {
	const float exact[] = {0.10f, 0.25f, 0.40f, 0.55f, 0.70f, 0.85f, 1.00f};
	for (int i = 0; i < 7; ++i) check(levelFor(exact[i]) == i + 1, "exact detent " + std::to_string(i + 1));
	check(levelFor(0.10f) == 1 && levelFor(0.16f) == 1, "just below the 10/25 midpoint -> 1");
	check(levelFor(0.175f) == 2, "tie at the 10/25 midpoint rounds toward the brighter detent");
	check(levelFor(0.325f) == 3 && levelFor(0.475f) == 4 && levelFor(0.625f) == 5 && levelFor(0.775f) == 6 && levelFor(0.925f) == 7, "every midpoint tie goes brighter");
	check(levelFor(0.174f) == 1 && levelFor(0.176f) == 2, "either side of a tie");
	check(levelFor(0.63f) == 5 && levelFor(0.37f) == 3, "arbitrary admin values -> nearest detent");
	for (int pct = 10; pct <= 100; ++pct) { const int l = levelFor(pct / 100.0f); if (l < 1 || l > 7) check(false, "level out of 1..7 at " + std::to_string(pct)); }
	check(true, "all admin percentages 10..100 map to 1..7");
	check(levelFor(0.10f) >= 1, "minimum still lights one slot (never zero)");
}

void test_step() {
	check(near(stepDetent(1.0f, +1), 1.0f), "up at max clamps");
	check(near(stepDetent(0.10f, -1), 0.10f), "down at min clamps");
	check(near(stepDetent(0.55f, +1), 0.70f) && near(stepDetent(0.55f, -1), 0.40f), "from a detent: neighbour");
	check(near(stepDetent(0.47f, +1), 0.55f) && near(stepDetent(0.47f, -1), 0.40f), "between detents: next strictly higher/lower from the ACTUAL value");
	check(near(stepDetent(0.51f, -1), 0.40f), "0.51 (displays 4 slots) down -> 0.40, not 0.55");
	check(near(stepDetent(0.99f, +1), 1.0f) && near(stepDetent(0.12f, -1), 0.10f), "near bounds");
	check(near(stepDetent(0.50f, 0), 0.50f), "dir 0 unchanged");
	float v = 0.10f; int n = 0;
	while (v < 1.0f && n < 20) { v = stepDetent(v, +1); ++n; }
	check(n == 6, "six steps traverse min -> max");
	float w = 1.0f; n = 0;
	while (w > 0.10f && n < 20) { w = stepDetent(w, -1); ++n; }
	check(n == 6, "six steps traverse max -> min");
}

void test_easing_and_overlay() {
	check(near(overlayAlpha(1.0f), 0.0f), "100 % -> no overlay");
	check(near(overlayAlpha(0.10f), 0.90f), "10 % -> 90 % black");
	check(overlayAlpha(2.0f) == 0.0f && overlayAlpha(-1.0f) == 1.0f, "overlay alpha clamps");
	check(easeToward(0.5f, 0.5f, 0.016f) == 0.5f, "at target: stays");
	check(easeToward(0.5f, 1.0f, 0.0f) == 0.5f, "dt 0: no motion");
	float v = 1.0f; double t = 0.0;
	while (v != 0.10f && t < 2.0) { v = easeToward(v, 0.10f, 1.0f / 60.0f); t += 1.0 / 60.0; }
	check(v == 0.10f && t > 0.15 && t < 0.45, "full-range transition settles in a short interval (~0.2-0.4 s)");
	const float a = easeToward(1.0f, 0.1f, 1.0f / 60.0f);
	check(a < 1.0f && a > 0.7f, "first frame moves only part of the way (smooth, no jump)");
	check(near(easeToward(0.30f, 0.30f + 0.001f, 0.016f), 0.301f), "sub-epsilon gap snaps to target");
}
} // namespace

int main() {
	test_validity();
	test_level_for();
	test_step();
	test_easing_and_overlay();
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed.\n";
	return g_failures == 0 ? 0 : 1;
}
