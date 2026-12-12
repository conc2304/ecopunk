#pragma once

#include "ofColor.h"

// Re-hue a fixed design colour toward a HUD theme colour, keeping the original's saturation and brightness
// (its "balance") so a theme changes the hue of a scene's furniture without changing how loud it is.
// - Near-neutral originals (grays, whites) get a faint tint of the theme hue instead of staying dead gray.
// - A near-neutral theme source (no usable hue) returns the original untouched.
// Alpha is preserved from `original`.
namespace themetint {

inline ofColor rehue(const ofColor& original, const ofColor& themeSource, float neutralTint = 0.10f) {
	float h, s, b, th, ts, tb;
	original.getHsb(h, s, b);
	themeSource.getHsb(th, ts, tb);
	if (ts < 255.f * 0.05f) return original;
	const float floorS = 255.f * neutralTint;
	if (s < floorS) s = floorS;
	ofColor out = ofColor::fromHsb(th, s, b);
	out.a = original.a;
	return out;
}

} // namespace themetint
