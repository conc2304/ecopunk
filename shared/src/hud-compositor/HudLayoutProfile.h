#pragma once

// ============================================================================
// HudLayoutProfile.h — HUD Layout Profiles, Stage 1 (production placement
// profiles). Architecture: ACCEPT WITH CHANGES, Tier C authorized.
//
// A layout profile is an optional set of per-region TRANSLATION overrides on
// the canonical 1280x720 logical HUD canvas. It never changes region IDs,
// dimensions, default positions, draw order, bindings or visibility policy
// (all catalog-owned). Absent profile == canonical layout, byte-identical.
//
// Production format "ecopunk-hud-layout-profile" v1 — deliberately distinct
// from the tooling-only "ecopunk-hud-layout-experiment" format the Validation
// Studio Layout Composer saves; an experiment becomes a profile only through
// the validated conversion (Composer "Export profile" -> this parser).
//
//   {
//     "format": "ecopunk-hud-layout-profile", "version": 1,
//     "profileId": "organic-1280",           // [a-z0-9][a-z0-9._-]{0,63}
//     "displayName": "Organic (1280x720)",   // optional, <= 64 chars
//     "logicalSurface": {"width":1280,"height":720},   // Stage 1: exactly this
//     "artwork": {"shell": "none"},          // "none" (default) | "canonical"
//     "placements": [{"regionId":"controls.mode","x":12.5,"y":600}, ...]
//   }
//
// Artwork policy: skin shell art is baked at canonical positions, so it is
// NOT drawn under a non-canonical profile unless the profile explicitly
// declares "shell":"canonical" (an acknowledgement that the art still suits
// the arrangement). Button faces/pressed sprites follow the regions and are
// unaffected. Skins never influence placement.
//
// OpenFrameworks-independent: plain C++17 + header-only nlohmann/json.
// ============================================================================

#include "HudRegionCatalog.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hudpresent {

constexpr const char* kLayoutProfileFormat = "ecopunk-hud-layout-profile";
constexpr int kLayoutProfileVersion = 1;
constexpr int kLayoutSurfaceWidth = 1280;  // Stage 1: fixed logical surface
constexpr int kLayoutSurfaceHeight = 720;

enum class LayoutShellPolicy { None, Canonical };

struct HudLayoutPlacement {
	std::string regionId;
	float x = 0.0f;
	float y = 0.0f;
};

struct HudLayoutProfile {
	std::string profileId;
	std::string displayName;
	int surfaceW = kLayoutSurfaceWidth;
	int surfaceH = kLayoutSurfaceHeight;
	LayoutShellPolicy shell = LayoutShellPolicy::None;
	std::vector<HudLayoutPlacement> placements;

	// region ID -> top-left px, ready for HudWireframeRenderer::setPlacementOverrides().
	std::map<std::string, std::pair<float, float>> placementMap() const;
	// True when the profile moves nothing (canonical arrangement).
	bool isCanonical() const { return placements.empty(); }
};

struct HudLayoutParseResult {
	bool ok = false;
	HudLayoutProfile profile;
	std::vector<std::string> errors; // every problem found, not just the first
};

// Validates and parses. Atomic: on failure `profile` is empty and ok == false.
// Rejects: corrupt JSON, wrong format/version, bad profileId, logicalSurface != 1280x720,
// unknown/duplicate region IDs (never remapped), non-finite/non-numeric coordinates,
// any region not fully inside the surface, and any control region overlapping another region.
HudLayoutParseResult parseLayoutProfile(const std::string& json, const HudRegionCatalog& catalog);

// Deterministic serialization (placements in catalog order is the caller's job).
std::string serializeLayoutProfile(const HudLayoutProfile& profile);

bool isValidLayoutProfileId(const std::string& id);

} // namespace hudpresent
