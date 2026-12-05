#pragma once

// ============================================================================
// HudBrightnessGauge.h — presentation geometry + drawing of the global-brightness gauge (HUD art v6).
//
// The gauge lives in the catalog region "controls.brightness" (blueprint 4): a 184x72 cell left of FULLSCREEN with
// the same height/baseline as the buttons, laid out left to right as
//     [6 pad][18 dark icon][6][124x20 vent panel with 7 slots][6][18 bright icon][6 pad]
// HUD owns presentation ONLY: the lit-slot count arrives in HudFrameData::installation (the runtime computes it);
// nothing here knows about brightness values, detents or settings.
//
// v6 inverts the pipeline: THIS geometry is the contract the art is made to, so the slots are UNIFORM (the v5
// shells' slightly different recesses are gone) and everything is REGION-RELATIVE (the region rect comes from the
// catalog/layout, never absolute pixels). The panel is 124x20; slot i is 12x14 at x = 6 + i*(100/6), y = 3.
// The icon cells are 18x18 = the sun/moon icon of the date/time widget (NumericValueWidget iconSize).
// ============================================================================

#include "ofGraphics.h"
#include "ofRectangle.h"
#include "HudIconPath.h"
#include "widgets/HudIconDraw.h"
#include "widgets/HudWidgetBase.h"

#include <algorithm>
#include <cmath>

namespace hudpresent {
namespace brightnessgauge {

constexpr int kSlotCount = 7;

// Region-relative layout, canonical px (the region is 184x72).
constexpr float kRegionW = 184.0f, kRegionH = 72.0f;
constexpr float kIconSize = 18.0f;   // = date/time day/night icon
constexpr float kPad = 6.0f;
constexpr float kPanelW = 124.0f, kPanelH = 20.0f;
constexpr float kPanelOffsetX = kPad + kIconSize + kPad;   // 30
constexpr float kPanelOffsetY = (kRegionH - kPanelH) * 0.5f; // 26

// Slots, panel-relative px: x = 6 + i * 100/6, y = 3, 12 x 14 (uniform; 6 px side margins, 4.67 px gaps).
constexpr float kSlotW = 12.0f, kSlotH = 14.0f, kSlotY = 3.0f, kSlotMarginX = 6.0f;
constexpr float kSlotPitch = (kPanelW - 2.0f * kSlotMarginX - kSlotW) / (kSlotCount - 1);

// Icon cells: dark (hollow bulb) left, bright (solid bulb with rays) right. Drawn by drawIcons() in the theme primary
// from the embedded paths in HudIconPath.h (assets/hud/icons/brightness_*.svg).
inline ofRectangle darkIconRect(const ofRectangle& region) {
	return ofRectangle(region.x + kPad, region.y + (region.height - kIconSize) * 0.5f, kIconSize, kIconSize);
}
inline ofRectangle brightIconRect(const ofRectangle& region) {
	return ofRectangle(region.x + kPanelOffsetX + kPanelW + kPad, region.y + (region.height - kIconSize) * 0.5f, kIconSize, kIconSize);
}
inline ofRectangle panelRect(const ofRectangle& region) {
	return ofRectangle(region.x + kPanelOffsetX, region.y + (region.height - kPanelH) * 0.5f, kPanelW, kPanelH);
}
inline ofRectangle slotRect(const ofRectangle& panel, int i) {
	return ofRectangle(panel.x + kSlotMarginX + kSlotPitch * static_cast<float>(i), panel.y + kSlotY, kSlotW, kSlotH);
}

// Draws the two bulb icons into their cells in the theme primary. Paths are built once (needs a GL context only to draw).
inline void drawIcons(const ofRectangle& region, const HudWidgetColors& colors) {
	static ofPath low, high;
	static bool built = false;
	if (!built) {
		auto build = [](ofPath& path, const char* d) {
			std::vector<hudicon::Contour> contours;
			if (hudicon::parse(d, contours)) buildIconPath(path, contours);
		};
		build(low, hudicon::brightnessLowPath());
		build(high, hudicon::brightnessHighPath());
		built = true;
	}
	ofPushStyle();
	ofEnableBlendMode(OF_BLENDMODE_ALPHA);
	ofColor c = colors.primary;
	c.a = 255;
	drawIconPath(low, darkIconRect(region), c);
	drawIconPath(high, brightIconRect(region), c);
	ofPopStyle();
}

// Slot styling (canvas px). Every slot gets a full-bright theme outline; the fill sits inside it.
constexpr float kOutlineWidth = 1.0f;     // stroke, drawn inside the recess edge
constexpr float kOutlineRadius = 3.0f;    // corner radius of the outline
constexpr float kFillInset = 2.0f;        // gap between the outline's inner edge and the fill
constexpr float kOffFillAlpha = 0.33f;    // black fill of an unlit slot
constexpr unsigned char kOnFillAlpha = 235;

// Draws all seven slots over the shell's recesses: outline always (theme primary, full alpha); fill is the theme
// primary for slots [0, litCount) and 33 % black for the rest. Snapped to the pixel grid. Drawn after the shell,
// before widgets; the final brightness overlay later dims it together with everything else.
inline void drawLitSlots(const ofRectangle& panel, int litCount, const HudWidgetColors& colors) {
	ofPushStyle();
	ofEnableBlendMode(OF_BLENDMODE_ALPHA);
	// The slots sit in the shell's DARK recesses, so they use the theme's light-on-dark token (buttonText: = primary in
	// the night palettes, light cream in the day palette whose primary is dark ink for the cream panels).
	ofColor outline = colors.buttonText;
	outline.a = 255;
	ofColor on = colors.buttonText;
	on.a = kOnFillAlpha;
	const ofColor off(0, 0, 0, static_cast<unsigned char>(std::lround(kOffFillAlpha * 255.0f)));
	for (int i = 0; i < kSlotCount; ++i) {
		const ofRectangle r = slotRect(panel, i);
		// Snap to whole pixels: an edge covering more than ~15 % of a boundary pixel includes that pixel (the
		// measured skins differ by up to 0.3 px at the recess edge).
		const float x0 = std::floor(r.x + 0.15f), y0 = std::floor(r.y + 0.15f);
		const float w = std::ceil(r.getRight() - 0.15f) - x0, h = std::ceil(r.getBottom() - 0.15f) - y0;

		const float f = kOutlineWidth + kFillInset; // fill starts this far in from the recess edge
		ofFill();
		ofSetColor(i < litCount ? on : off);
		if (w > 2.0f * f && h > 2.0f * f) {
			ofDrawRectRounded(x0 + f, y0 + f, w - 2.0f * f, h - 2.0f * f, std::max(0.0f, kOutlineRadius - f) + 1.0f);
		}

		ofNoFill();
		ofSetLineWidth(kOutlineWidth);
		ofSetColor(outline);
		const float hw = kOutlineWidth * 0.5f; // stroke centred on the line: keep it inside the recess
		ofDrawRectRounded(x0 + hw, y0 + hw, w - kOutlineWidth, h - kOutlineWidth, kOutlineRadius);
	}
	ofPopStyle();
}

} // namespace brightnessgauge
} // namespace hudpresent
