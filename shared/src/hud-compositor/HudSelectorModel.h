#pragma once

// HudSelectorModel — HUD-007 Phase 1. The three indexed identity regions (scene, mode, media) as
// previous/next selectors. OF-free, covered by test/hud_focus_navigator_tests.cpp.
//
// Pure presentation: it derives, from facts ALREADY in HudFrameData, what each chevron shows and
// whether the region is a focus stop. It holds no selection index and dispatches nothing — the
// owning runtime service (SceneManager / the active scene / Shared Video) accepts or rejects every
// command, and the label shown is always that service's published item.

#include <cstdint>
#include <string>

namespace hudpresent {

// Region IDs are catalog IDs and read oddly: "universal.media_title" hosts the MODE line and
// "universal.primary_state" hosts the media label (HUD content relocation; IDs are frozen).
inline constexpr const char* kSceneSelectorRegionId = "universal.scene_title";
inline constexpr const char* kModeSelectorRegionId = "universal.media_title";
inline constexpr const char* kMediaSelectorRegionId = "universal.primary_state";

enum class HudSelectorKind { Scene, Mode, Media };

// None: this direction is not possible here (one item, or no command) — nothing is drawn.
// Dim: possible for this category but not right now (transition, history boundary).
// Active: the owner is expected to accept it.
enum class HudChevron : uint8_t { None, Dim, Active };

inline int selectorIndex(HudSelectorKind k) { return static_cast<int>(k); }

inline bool selectorKindForRegion(const std::string& regionId, HudSelectorKind& out) {
	if (regionId == kSceneSelectorRegionId) { out = HudSelectorKind::Scene; return true; }
	if (regionId == kModeSelectorRegionId) { out = HudSelectorKind::Mode; return true; }
	if (regionId == kMediaSelectorRegionId) { out = HudSelectorKind::Media; return true; }
	return false;
}

inline bool isSelectorRegionId(const std::string& regionId) {
	HudSelectorKind k;
	return selectorKindForRegion(regionId, k);
}

struct HudSelectorState {
	bool present = false; // false: hidden from focus traversal, no chevrons
	HudChevron previous = HudChevron::None;
	HudChevron next = HudChevron::None;
	HudChevron toward(int delta) const { return delta < 0 ? previous : next; }
	bool navigable() const { return previous == HudChevron::Active || next == HudChevron::Active; }
};

// SceneManager accepts a scene switch only while Idle.
inline HudSelectorState sceneSelectorState(int sceneCount, bool managerIdle) {
	HudSelectorState s;
	s.present = sceneCount >= 1;
	if (sceneCount >= 2) s.previous = s.next = managerIdle ? HudChevron::Active : HudChevron::Dim;
	return s;
}

// `handoff` = a transition phase in which SceneManager rejects scene commands (FadingOut, Loading,
// Failed). The region stays a (disabled) stop then, so focus survives the switch even while no mode
// is published. Each direction is Active only when the scene advertises its command; a scene with
// NextMode but no PreviousMode keeps a visible DIM left chevron.
inline HudSelectorState modeSelectorState(bool hasMode, int modeCount, bool previousAdvertised, bool nextAdvertised,
	bool handoff) {
	HudSelectorState s;
	s.present = hasMode || handoff;
	if (handoff) {
		if (!hasMode || modeCount >= 2) s.next = HudChevron::Dim;
	} else if (hasMode && modeCount >= 2) {
		if (previousAdvertised) s.previous = HudChevron::Active;
		if (nextAdvertised) s.next = HudChevron::Active;
	}
	if (s.next != HudChevron::None && s.previous == HudChevron::None) s.previous = HudChevron::Dim;
	return s;
}

// Availability per direction is Shared Video's own canSelectPrevious / canSelectNext.
inline HudSelectorState mediaSelectorState(bool hasItem, int itemCount, bool canPrevious, bool canNext,
	bool previousAdvertised, bool nextAdvertised, bool handoff) {
	HudSelectorState s;
	s.present = hasItem;
	if (!hasItem || itemCount == 1) return s;
	auto chevron = [handoff](bool advertised, bool can) {
		if (handoff) return HudChevron::Dim;
		if (!advertised) return HudChevron::None;
		return can ? HudChevron::Active : HudChevron::Dim;
	};
	s.previous = chevron(previousAdvertised, canPrevious);
	s.next = chevron(nextAdvertised, canNext);
	return s;
}

// -- Parameter rows (a scene's interactive region) --------------------------------------------------
// Each rendered row is its own focus stop with the same chevrons and focus frame as the selectors:
// Up/Down move between rows, Left/Right step the focused row's value. There is no editing mode.
inline constexpr int kParameterRegions = 2;  // declarations a scene profile may make
inline constexpr int kParameterRows = 4;     // focus stops reserved per declaration
// region = declaration index. IDs: "interactive.region#<row>", "interactive.region.2#<row>".
inline std::string parameterRowFocusId(int region, int row) {
	return std::string(region == 0 ? "interactive.region" : "interactive.region.2") + "#" + std::to_string(row);
}
inline bool parameterRowForFocusId(const std::string& id, int& region, int& row) {
	for (int r = 0; r < kParameterRegions; ++r) {
		for (int i = 0; i < kParameterRows; ++i) {
			if (id == parameterRowFocusId(r, i)) { region = r; row = i; return true; }
		}
	}
	return false;
}

// -- Geometry inside the region's own bounds (canonical pixels) -------------------------------

// Column reserved at EACH end of a selector region (padding + one 8 px glyph + gap). Reserved
// whether or not a chevron is drawn, so the label never shifts when availability changes.
inline constexpr float kSelectorChevronColumn = 16.0f;

// Label start, measured from the narrowed bounds: the scene title's 10 px padding, shared by all three.
inline constexpr float kSelectorTextInset = 10.0f;

} // namespace hudpresent
