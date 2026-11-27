#pragma once

// ============================================================================
// HudLayoutComposer.h — TOOLING-ONLY, experimental HUD Layout Composer core.
//
// Status: NOT a production schema, NOT a Blueprint, NOT a skin manifest.
// The saved format ("ecopunk-hud-layout-experiment", version 1) is a
// Validation Studio authoring artifact only. No runtime/production code reads
// it, and it never mutates HudRegionCatalog / HudWireframeRenderer / any
// frozen contract. Region footprints (width/height + canonical x/y) are
// SUPPLIED BY THE CALLER from the canonical catalog; this model only stores
// translation overrides keyed by existing region ID.
//
// Why under tools/ (not shared/src/): same reason as tools/hud-skin-manifest —
// no production sketch sweeps tools/, so nothing here can be pulled into the
// installation runtime by accident.
//
// openFrameworks-independent: plain C++17 + header-only nlohmann/json (already
// shipped in libs/json/include). Fully unit-testable without GL.
// ============================================================================

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hudlayout {

constexpr const char* kFormatId = "ecopunk-hud-layout-experiment";
constexpr int kFormatVersion = 1;
constexpr double kMaxCoordinate = 100000.0; // |x|,|y| sanity bound for stored placements

struct SurfaceLimits {
	int minDim = 64;
	int maxDim = 8192;
};

struct Size {
	int w = 1280;
	int h = 720;
	bool operator==(const Size& o) const { return w == o.w && h == o.h; }
};

struct Rect {
	double x = 0, y = 0, w = 0, h = 0;
	double right() const { return x + w; }
	double bottom() const { return y + h; }
	bool contains(double px, double py) const { return px >= x && px < right() && py >= y && py < bottom(); }
};

// Overlap area of two rectangles (0 when they only touch or are apart).
double intersectionArea(const Rect& a, const Rect& b);

enum class Policy { Movable, Locked };
enum class Kind { Functional, Control, Viewport };

struct Footprint {
	std::string id;
	Kind kind = Kind::Functional;
	Policy policy = Policy::Movable;
	bool conditional = false; // not drawn in the production MinimalSlice scope (hidden unless FullProfile)
	int z = 0;                 // hit-test / draw order, higher = on top
	double w = 0, h = 0;       // canonical, immutable in v1
	double canonX = 0, canonY = 0;
	std::string note;          // policy explanation shown in the inspector
	std::string displayName;   // blueprint display name (e.g. "scene_mode"), may be empty
	std::string scope;         // blueprint production scope text, may be empty
	const std::string& label() const { return displayName.empty() ? id : displayName; } // UI/message name
};

// Parse the HUD-006 blueprint reference (docs/hud-art/blueprint-v3-reference/regions.json) into
// canonical footprints. Reading order = "index"; media_viewport is z=0 (drawn first in production);
// conditional = !production. Never mutates anything; errors leave `footprints` empty.
struct BlueprintLoad {
	bool ok = false;
	std::vector<Footprint> footprints;
	std::vector<std::string> errors;
};
BlueprintLoad parseBlueprintRegions(const std::string& jsonText);

// ---- surface-size input ----------------------------------------------------
struct ParsedDimension {
	bool ok = false;
	int value = 0;
	std::string error;
};
// Accepts only a plain positive base-10 integer (optional surrounding spaces).
ParsedDimension parseDimension(const std::string& text, const std::string& label, const SurfaceLimits& limits);

// "16:9", "9:16", or "1.60:1" when the reduced ratio is not small.
std::string aspectRatioText(int w, int h);

struct Preset {
	std::string name;
	int w, h;
};
const std::vector<Preset>& surfacePresets();

// ---- view transform (view-only; never touches stored coordinates) -----------
class ViewTransform {
public:
	// Fit `surface` inside `view` (screen px) with `margin` px of padding.
	void fit(const Size& surface, const Rect& view, double margin);
	double scale() const { return scale_; }
	std::pair<double, double> toScreen(double sx, double sy) const { return {offX_ + sx * scale_, offY_ + sy * scale_}; }
	std::pair<double, double> toSurface(double px, double py) const { return {(px - offX_) / scale_, (py - offY_) / scale_}; }
	// Zoom keeping the surface point under the screen point (px,py) fixed.
	void zoomAt(double factor, double px, double py);
	void panBy(double dx, double dy) { offX_ += dx; offY_ += dy; }

private:
	double scale_ = 1.0, offX_ = 0.0, offY_ = 0.0;
};

// ---- validation -------------------------------------------------------------
enum class IssueType { OffSurface, PartiallyOffSurface, Collision, SafeMargin };
struct Issue {
	IssueType type = IssueType::Collision;
	std::string regionId;
	std::string otherId;     // Collision only
	bool critical = false;   // control legibility / hit target affected
	bool preexisting = false; // collision already present in the canonical layout
	std::string message;
};

struct LoadResult {
	bool ok = false;
	std::vector<std::string> errors;
};

class LayoutModel {
public:
	// Replace the canonical footprints (resets all placements; surface -> 1280x720).
	void setFootprints(std::vector<Footprint> footprints);
	const std::vector<Footprint>& footprints() const { return footprints_; }
	const Footprint* find(const std::string& id) const;

	const Size& surface() const { return surface_; }
	bool setSurface(int w, int h, const SurfaceLimits& limits, std::string* error = nullptr);

	const std::string& profileName() const { return profileName_; }
	void setProfileName(const std::string& name) { profileName_ = name; }

	std::pair<double, double> positionOf(const std::string& id) const; // canonical unless overridden
	Rect rectOf(const std::string& id) const;
	bool isOverridden(const std::string& id) const { return overrides_.count(id) != 0; }
	size_t overrideCount() const { return overrides_.size(); }

	// Translation only. Rounds to 0.01 px. Fails for unknown/locked IDs and non-finite/huge values.
	// recordUndo=false is for the middle of a drag gesture (see beginGesture()).
	bool setPosition(const std::string& id, double x, double y, std::string* error = nullptr, bool recordUndo = true);
	void resetRegion(const std::string& id);
	void resetAllPlacements();
	void loadCanonical(); // placements + surface (1280x720) back to canonical

	// Gesture coalescing: one undo step per drag.
	void beginGesture();
	void endGesture();

	bool canUndo() const { return !undo_.empty(); }
	bool canRedo() const { return !redo_.empty(); }
	void undo();
	void redo();

	// Topmost region containing the surface point, or "" (z-order: viewport lowest).
	std::string hitTest(double sx, double sy) const;

	std::vector<Issue> validate(double safeMargin) const;

	// Serialization (tooling format, see header comment).
	std::string toJson() const;
	// Atomic: on failure the model is left completely unchanged.
	LoadResult loadJson(const std::string& text, const SurfaceLimits& limits);

private:
	struct Snapshot {
		Size surface;
		std::map<std::string, std::pair<double, double>> overrides;
		bool operator==(const Snapshot& o) const { return surface == o.surface && overrides == o.overrides; }
	};
	Snapshot snapshot() const { return {surface_, overrides_}; }
	void pushUndo();

	std::vector<Footprint> footprints_;
	Size surface_;
	std::string profileName_ = "untitled";
	std::map<std::string, std::pair<double, double>> overrides_;
	std::vector<Snapshot> undo_, redo_;
	bool inGesture_ = false;
	Snapshot gestureStart_;
};

} // namespace hudlayout
