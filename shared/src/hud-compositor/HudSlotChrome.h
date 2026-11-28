#pragma once

// HudSlotChrome — the ONE focus / blur look of every focusable HUD content slot (identity selectors,
// scene parameter group, Orbit observations). A slot decides its state with slotChromeState()
// (HudFocusEmphasis.h) and calls drawSlotChrome(); anything slot-specific (row bar, chevrons,
// edit tag) stays with the slot. Navigation buttons are not slots: they keep their skin faces and
// outer brackets, and dim to kNestedFocusNavEmphasis while a slot holds focus.
//
//   Blurred          faint corner ticks + marker dot (steady)
//   Focused          faint full frame + heavier corners + marker, pulsing
//   FocusedDisabled  the focused shape in the disabled colour, steady
//   Active           heavy frame + marker, pulsing (the slot is capturing input)
//
// Drawn strictly inside the slot's own bounds: no geometry, text or skin art moves.

#include "HudFocusEmphasis.h"
#include "HudInteractionStyle.h"

#include "ofGraphics.h"
#include "ofRectangle.h"

namespace hudpresent {

inline void drawSlotChrome(const ofRectangle& b, const HudInteractionStyle& st, HudSlotChromeState state,
	float elapsedSeconds, bool marker = true) {
	if (state == HudSlotChromeState::None || b.width <= 0.0f || b.height <= 0.0f) return;
	const auto g = HudInteractionStyle::geometry();
	const bool pulses = state == HudSlotChromeState::Focused || state == HudSlotChromeState::Active;
	const float pulse = pulses ? focusPulse(elapsedSeconds) : 1.0f;
	auto col = [pulse](const HudRgba8& c) { return ofColor(c.r, c.g, c.b, scaleAlpha(c.a, pulse)); };
	ofPushStyle();
	ofEnableAlphaBlending();
	ofNoFill();
	auto corners = [](const ofRectangle& r, float arm, float stroke) {
		ofSetLineWidth(stroke);
		auto corner = [&](float x, float y, float dx, float dy) {
			ofDrawLine(x, y, x + dx * arm, y);
			ofDrawLine(x, y, x, y + dy * arm);
		};
		corner(r.x, r.y, 1, 1);
		corner(r.getRight(), r.y, -1, 1);
		corner(r.x, r.getBottom(), 1, -1);
		corner(r.getRight(), r.getBottom(), -1, -1);
	};
	const ofRectangle in(b.x + 0.5f, b.y + 0.5f, b.width - 1.0f, b.height - 1.0f);
	HudRgba8 markerCol = st.idle;
	if (state == HudSlotChromeState::Blurred) {
		ofSetColor(col(st.idle));
		corners(in, g.idleArm, g.idleStroke);
	} else if (state == HudSlotChromeState::Active) {
		markerCol = st.active;
		ofSetColor(col(st.active));
		ofSetLineWidth(g.activeStroke);
		ofDrawRectangle(b.x + 1.0f, b.y + 1.0f, b.width - 2.0f, b.height - 2.0f);
	} else { // Focused / FocusedDisabled
		const HudRgba8 strong = state == HudSlotChromeState::Focused ? st.focus : st.disabled;
		markerCol = strong;
		// 0.85, not fainter: at 0.55 the frame all but vanished on the light day skins.
		HudRgba8 faint = strong; faint.a = static_cast<uint8_t>(faint.a * 0.85f);
		ofSetColor(col(faint));
		ofSetLineWidth(g.focusStroke);
		ofDrawRectangle(in);
		ofSetColor(col(strong));
		// A 2 px stroke is centred on its path: inset by half the stroke so it stays inside the region
		// (measured against the Dark Moss shell rails: a 0.5 px inset spilled 1 px onto them).
		const float h = g.focusCornerStroke * 0.5f;
		corners(ofRectangle(b.x + h, b.y + h, b.width - 2.0f * h, b.height - 2.0f * h), g.focusArm, g.focusCornerStroke);
	}
	if (marker) { // small "controls" dot (top-right, inside the slot)
		ofFill();
		ofSetColor(col(markerCol));
		ofDrawRectangle(b.getRight() - 6.0f, b.y + 3.0f, 3.0f, 3.0f);
	}
	ofPopStyle();
}

} // namespace hudpresent
