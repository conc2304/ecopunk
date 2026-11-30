#pragma once

// OrbitDraw.h — OF-dependent draw cache for Orbit Console v0.1. Owned by
// HudWireframeRenderer (one instance, shared by the two orbit bindings in
// universal.activity_trace / universal.secondary_trace), filled in its update
// path, read (never modified) by SparklineWidget's "orbit.upper" and
// "orbit.lower" variants. Polylines are rebuilt only when OrbitConsoleModel
// reports a geometry rebuild.

#include "OrbitConsoleModel.h"
#include "OrbitObservationConfig.h"
#include "OrbitPaletteStrip.h"

#include "ofMesh.h"
#include "ofPolyline.h"
#include "ofTexture.h"

#include <vector>

namespace hudpresent {

// Per-source draw geometry (FX = index 0, RAW = index 1). Built only when the model rebuilds.
struct OrbitSourceDraw {
	ofMesh ribbonMesh;                     // per-vertex colours: the actual average RGB of each bin
	std::vector<ofPolyline> rgbLines[3];   // R, G, B traces; one polyline per gap-free segment
	std::vector<OrbitPt> rgbDots[3];       // single-bin segments
	std::vector<ofPolyline> lumaLines;     // relative-luminance polyline over the ribbon
	std::vector<OrbitPt> lumaDots;
};

struct OrbitDrawData {
	OrbitConsoleModel model;
	OrbitSourceDraw src[kOrbitSlotCount]; // slot order: see orbitSlotOf()
	// OC-005: HUD-owned observation configuration + editor state (presentation state, never telemetry).
	// Observation A draws in the upper region, B in the lower; the draw path reads it only.
	OrbitConfigEditor ui;
	bool focusA = false, focusB = false; // HUD focus on an observation (set by the renderer's setFocusedControl)
	float upperW = 0, upperH = 0, lowerH = 0;
	float rowGap = 0; // vertical gap between the two regions, reused above the third (Average) row
	uint64_t linesBuiltAtRebuild = 0;
	uint64_t polylineRebuilds = 0;         // instrumentation
	// RAW palette stacks (empty meshes = no palette data: the rows fall back to the single-colour ribbon).
	OrbitPaletteStrip palette;
	ofMesh dominantStack, vibrantStack; // section-local, inside the ribbon rectangle
	uint64_t paletteRevision = 0;
	// Under the Average ribbon: the RAW frame thumbnail (left column) and that frame's palette (right group).
	ofTexture thumbnail;
	uint64_t thumbnailRevision = 0;  // 0 = no current frame
	float thumbnailAspect = 16.0f / 9.0f;
	OrbitNow now;
};

// TEMPORARY expanded layout: the Average row and its frame metrics draw below the lower Orbit region, so the
// regions under it are moved down (and the System Performance dials made a little shorter) when drawn. The
// region catalog is unchanged; these are canonical 720-px-canvas offsets on top of any layout profile.
// Set false once the Orbit has its own canonical space.
constexpr bool kOrbitExpandedLayout = true;
constexpr float kOrbitVitalsShiftY = 81.45f; // flexible.primary: 460.8 -> 542.25
constexpr float kOrbitVitalsHeight = 50.75f; // canonical 83.2 (tighter dial layout below 70; dial radius 21.75)
constexpr float kOrbitInfoShiftY = 32.8f;    // flexible.secondary_a / _b: 551.2 -> 584 (stays on the skin panel)

// The area below the Average ribbon, as a section-local rectangle spanning the given column.
inline OrbitRect orbitUnderAverageRect(const OrbitSectionLayout& s, const OrbitRect& column) {
	const float y = s.swatch.y + s.swatch.h + 3.0f;
	return { column.x, y, column.w, s.accent.y + s.accent.h - y - 2.0f };
}
// Which source model an observation binds to for its selected metric. nullptr when that metric has no
// production data (DOM/VIB): such an observation is an explicit unavailable state, never AVG, never the other
// source. Shared by the draw path and the verification harness so both resolve identically.
inline OrbitSourceId orbitSourceIdOf(OrbitSource s) { return s == OrbitSource::Fx ? OrbitSourceId::Fx : OrbitSourceId::Raw; }
// OC-003: model slot of a (source, metric): 0/1 AVG, 2/3 DOM, 4/5 VIB (FX first in each pair).
inline size_t orbitSlotOf(OrbitSource s, OrbitMetric m) { return m == OrbitMetric::Avg ? size_t(s) : size_t(2) * size_t(m) + size_t(s); }
// The model for an observation's (source, metric), or nullptr when the runtime does not measure it (NOT AVAILABLE).
inline const OrbitSourceModel* orbitBoundSource(const OrbitDrawData& d, OrbitObs o) {
	const OrbitObservationConfig& c = d.ui.config().at(o);
	// OC-006: RAW is authoritative. The stored source is never consulted; an observation can never bind an FX slot.
	const OrbitSourceModel& m = d.model.slot(orbitSlotOf(OrbitSource::Raw, c.metric));
	return (orbitMetricAlwaysPublished(c.metric) || m.provided) ? &m : nullptr;
}

} // namespace hudpresent
