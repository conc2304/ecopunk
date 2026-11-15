#pragma once

#include "HudWidgetBase.h"
#include "HudTextMetricsCache.h"

namespace hudpresent {

// SceneTelemetryWidget - the scene-primary telemetry widget for universal.activity (region #4,
// "scene_primary_state"). One widget TYPE; each scene's profile selects a profile-authored
// VARIANT (HudSlotBinding::variantId, e.g. "temporal.depth_span") that draws the scene-native
// visualization inside the slot bounds. Variants are registered in SceneTelemetryWidget.cpp's
// variant table - a data-keyed dispatch, exactly like the existing "frameless" / "grid" /
// "segmented" variants. No variant ever sees a scene ID or a scene object: it reads only the
// already-resolved roles of its binding (value, b, c, d; see HudWidgetContract.cpp) plus
// captionText and elapsedSeconds, so HudFrameData stays read-only and the renderer stays
// scene-agnostic.
//
// A variant must draw an honest state for missing / unavailable / zero data (an empty track and
// "--"), never a retained value and never a flat "running" / "online" label.
class SceneTelemetryWidget : public IHudWidget {
public:
	HudWidgetType widgetType() const override { return HudWidgetType::SceneTelemetry; }
	void draw(const ofRectangle& bounds, const HudWidgetColors& colors, const HudWidgetInput& input) const override;

private:
	mutable HudTextMetricsCache textCache_;
};

// True when `variantId` names a registered SceneTelemetry variant. Used by tests and the
// profile compiler's optional check; unknown variants draw nothing.
bool sceneTelemetryVariantRegistered(const std::string& variantId);

} // namespace hudpresent
