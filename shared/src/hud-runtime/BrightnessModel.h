#pragma once

// ============================================================================
// BrightnessModel.h — Global software brightness: pure, OF-free rules.
//
// ONE runtime-owned normalized user brightness value in [kMin, 1] (installation::Settings::brightness).
// The HUD gauge shows it as a 7-slot detent count; the admin page edits it at 1 % resolution. Zero is
// reserved for a future sleep state and is never a valid user brightness. This header is only the
// arithmetic: ExperienceRuntime owns the value and the final screen-space attenuation.
// ============================================================================

#include <algorithm>
#include <cmath>

namespace brightness {

constexpr float kMin = 0.10f;
constexpr float kMax = 1.00f;
constexpr float kDefault = 1.00f; // absent / malformed setting = existing output, no overlay
constexpr int kDetentCount = 7;
// Provisional HUD detents, in permille so ties and comparisons are exact integers.
constexpr int kDetentPermille[kDetentCount] = {100, 250, 400, 550, 700, 850, 1000};
// Final-overlay transition: exponential approach, ~95 % of the way in 3 tau (~200 ms), snap when imperceptible.
constexpr float kTransitionTauSeconds = 0.065f;
constexpr float kSnapEpsilon = 0.002f;

inline bool valid(float v) { return std::isfinite(v) && v >= kMin - 1e-6f && v <= kMax + 1e-6f; }
inline int toPermille(float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 1000.0f)); }
inline float fromPermille(int p) { return static_cast<float>(p) / 1000.0f; }
inline int percent(float v) { return static_cast<int>(std::lround(v * 100.0f)); }
// Forces a (finite) request into the valid range. Callers that must REJECT bad input test valid() first.
inline float clampToRange(float v) { return std::clamp(v, kMin, kMax); }

// Lit slots 1..7 for a value: the nearest detent, ties toward the brighter one. Never 0 for a valid value.
inline int levelFor(float v) {
	const int p = toPermille(v);
	int best = 0;
	for (int i = 1; i < kDetentCount; ++i) {
		if (std::abs(kDetentPermille[i] - p) <= std::abs(kDetentPermille[best] - p)) best = i; // <= : tie -> brighter
	}
	return best + 1;
}

// Next STRICTLY higher (dir > 0) / lower (dir < 0) detent from the ACTUAL value; clamps at the bounds
// (returns the clamped current value, never wraps). dir == 0 returns the value unchanged.
inline float stepDetent(float v, int dir) {
	const int p = toPermille(v);
	if (dir > 0) {
		for (int i = 0; i < kDetentCount; ++i) if (kDetentPermille[i] > p) return fromPermille(kDetentPermille[i]);
		return kMax;
	}
	if (dir < 0) {
		for (int i = kDetentCount - 1; i >= 0; --i) if (kDetentPermille[i] < p) return fromPermille(kDetentPermille[i]);
		return kMin;
	}
	return v;
}

// Applied (displayed) brightness approaches the target without delaying command handling.
inline float easeToward(float applied, float target, float dt) {
	if (!(dt > 0.0f)) return applied;
	if (std::abs(target - applied) <= kSnapEpsilon) return target;
	const float a = 1.0f - std::exp(-dt / kTransitionTauSeconds);
	return applied + (target - applied) * a;
}

// Alpha of the final black overlay (0 = skip it entirely).
inline float overlayAlpha(float applied) { return std::clamp(1.0f - applied, 0.0f, 1.0f); }

} // namespace brightness
