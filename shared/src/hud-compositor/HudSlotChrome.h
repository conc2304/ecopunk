#pragma once

// HudSlotChrome — the ONE focus / blur look of every focusable HUD content slot (identity selectors,
// scene parameter group, Orbit observations). A slot decides its state with slotChromeState()
// (HudFocusEmphasis.h) and calls drawSlotChrome(); anything slot-specific (row bar, chevrons,
// edit tag) stays with the slot. Navigation buttons are not slots: they keep their skin faces and
// outer brackets, and dim to kNestedFocusNavEmphasis while a slot holds focus.
//
//   Blurred          faint corner ticks + marker dot (steady)
//   Focused          faint wash + framed halo'd corners + marker, pulsing; on arrival the corners start long
//                    and the wash bright, easing to rest in kFocusArriveSeconds
//   FocusedDisabled  the focused shape in the disabled colour, steady
//   Active           heavy frame + marker, pulsing (the slot is capturing input)
//
// Drawn strictly inside the slot's own bounds: no geometry, text or skin art moves.

#include "HudFocusEmphasis.h"
#include "HudInteractionStyle.h"

#include "ofGraphics.h"
#include "ofRectangle.h"

namespace hudpresent {

constexpr float kFocusArriveSeconds = 0.25f;

// sinceFocus: seconds since this slot gained focus (drives the arrival cue); large = at rest.
inline void drawSlotChrome(const ofRectangle& b, const HudInteractionStyle& st, HudSlotChromeState state,
	float elapsedSeconds, bool marker = true, float sinceFocus = 1.0e9f) {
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
		// Arrival cue: 0 = just focused, 1 = at rest (eased).
		const float t = state == HudSlotChromeState::Focused ? std::min(1.0f, std::max(0.0f, sinceFocus / kFocusArriveSeconds)) : 1.0f;
		const float away = (1.0f - t) * (1.0f - t); // 1 -> 0
		// Small slots (parameter rows) get proportionally lighter strokes.
		const float sc = std::min(1.0f, std::max(0.5f, b.height / 30.0f));
		const float frameW = std::max(1.0f, g.focusStroke * sc), cornerW = std::max(1.0f, g.focusCornerStroke * sc + away);
		const float haloExtra = 2.0f * sc;
		const float arm = std::min(g.focusArm * (1.0f + away), std::min(b.width, b.height) * 0.5f - 1.0f);
		// Contrast halo: dark under a light mark, light under a dark one, so the mark reads on any art.
		const bool lightMark = (0.2126f * strong.r + 0.7152f * strong.g + 0.0722f * strong.b) / 255.0f > 0.5f;
		const uint8_t hv = lightMark ? 0 : 255;
		const ofColor halo(hv, hv, hv, static_cast<unsigned char>(170.0f * pulse));
		// Faint wash over the whole slot: an area cue that survives busy art.
		ofFill();
		const HudRgba8 wash = strong;
		ofSetColor(wash.r, wash.g, wash.b, static_cast<unsigned char>(26.0f + 70.0f * away));
		ofDrawRectangle(b.x + 1.0f, b.y + 1.0f, b.width - 2.0f, b.height - 2.0f);
		ofNoFill();
		// 0.85, not fainter: at 0.55 the frame all but vanished on the light day skins.
		HudRgba8 faint = strong; faint.a = static_cast<uint8_t>(faint.a * 0.85f);
		// Strokes are centred on their path: inset by half the (halo'd) stroke so everything stays inside the slot.
		const float fh = (frameW + haloExtra) * 0.5f;
		const ofRectangle frame(b.x + fh, b.y + fh, b.width - 2.0f * fh, b.height - 2.0f * fh);
		ofSetColor(halo);
		ofSetLineWidth(frameW + haloExtra);
		ofDrawRectangle(frame);
		ofSetColor(col(faint));
		ofSetLineWidth(frameW);
		ofDrawRectangle(frame);
		const float ch = (cornerW + haloExtra) * 0.5f;
		const ofRectangle cornerBox(b.x + ch, b.y + ch, b.width - 2.0f * ch, b.height - 2.0f * ch);
		ofSetColor(halo);
		corners(cornerBox, arm, cornerW + haloExtra);
		ofSetColor(col(strong));
		corners(cornerBox, arm, cornerW);
	}
	if (marker) { // small "controls" dot (top-right, inside the slot)
		ofFill();
		ofSetColor(col(markerCol));
		ofDrawRectangle(b.getRight() - 6.0f, b.y + 3.0f, 3.0f, 3.0f);
	}
	ofPopStyle();
}

} // namespace hudpresent
