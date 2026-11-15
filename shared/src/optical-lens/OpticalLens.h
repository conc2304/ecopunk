#pragma once
// OpticalLens - plain data model for one floating glass shape. No GL, no HUD,
// no video selection. Consumed by OpticalLensRenderer; animated by a scene-owned
// director (see sketches/optical-lens/src/LensDirector.h).
//
// COORDINATE CONVENTION (resolution independent):
//   center     : normalized canvas coords, (0,0) = top-left, (1,1) = bottom-right.
//   radius     : in units of canvas HEIGHT (0.15 = 15% of canvas height). Isotropic,
//                so a "circle" is a circle on any aspect ratio.
//   halfLength : capsule centerline half-length, also units of canvas height.
//                0 => circle. Total capsule length = 2*halfLength + 2*radius.
//   rotation   : radians, clockwise on screen (y-down), about the center.
// The renderer converts to canvas pixels (logical window size) once per frame.
// Effect strengths in OpticalLensParams are specified in pixels at a 720px-tall
// canvas and scaled by height/720, so the look is stable across resolutions.
#include <array>

namespace optlens {

constexpr int kMaxLenses = 32; // uniform budget: 3 x vec4 per lens (96 vec4). Pill Rows uses 30; Bubbles 12; Bounce 8; Metaballs 7; Drift 4.

// Extensible: only Circle and Capsule are implemented in v1. Circle is exactly a
// capsule with halfLength == 0; the enum exists for future shapes (ellipse, ring...).
enum class Shape : int { Circle = 0, Capsule = 1 };

struct OpticalLens {
	Shape shape = Shape::Circle;
	float cx = 0.5f, cy = 0.5f;   // normalized center
	float radius = 0.15f;         // x canvas height
	float halfLength = 0.f;       // x canvas height (capsule only)
	float rotation = 0.f;         // radians
	float presence = 0.f;         // 0..1 visibility/mask strength (fade in/out)
	float magnification = 1.6f;   // per-lens, >=1 enlarges inside
	float refraction = 1.f;       // per-lens multiplier of global refraction
	float smear = 0.f;            // 0..1 horizontal streak amount (capsule-weighted)
	float hue = 0.f;              // 0..1 rim/tint hue selector (cyan->magenta->amber)
	float phase = 0.f;            // per-lens wobble phase offset (radians)
};

// Global tuning (developer GUI / director defaults). Pixel values @720p reference.
struct OpticalLensParams {
	float refraction = 1.0f;      // overall displacement scale (0 = no refraction)
	float magnification = 1.0f;   // multiplier on per-lens magnification excess (1 = as authored)
	float dispersion = 0.45f;     // chromatic split, strongest at rim
	float rimWidth = 14.f;        // px @720p
	float rimIntensity = 0.55f;
	float wobble = 0.5f;          // liquid interior perturbation
	float tint = 0.25f;           // glass body tint
	float smear = 1.0f;           // global multiplier of capsule horizontal smear
	float specular = 0.35f;
	float edgeSoftness = 1.0f;    // AA band in px (floor)
	int debugView = 0;            // 0 off, 1 mask/SDF, 2 normal, 3 coverage owner
	// Metaball merge (single shape): when true the lens SDFs are combined with an exponential smooth-min instead of
	// winner-takes-all, so nearby lenses fuse into one blob. Lengths in canvas-HEIGHT units.
	bool merge = false;
	float mergeBlend = 0.08f;     // smooth-min softness (bigger = gooier)
	float mergeDepth = 0.12f;     // inside distance at which the surface profile reaches its centre
};

using LensArray = std::array<OpticalLens, kMaxLenses>;

} // namespace optlens
