#include "HudRegionCatalog.h"

#include <algorithm>

namespace hudpresent {

namespace {

HudRegionDescriptor makeRegion(
	std::string id,
	HudRegionRole role,
	HudNormalizedBounds bounds,
	std::vector<HudWidgetType> accepted,
	int maxBindings,
	bool historyAllowed) {
	HudRegionDescriptor r;
	r.regionId = std::move(id);
	r.role = role;
	r.bounds = bounds;
	r.acceptedWidgetTypes = std::move(accepted);
	r.maxBindings = maxBindings;
	r.historyAllowed = historyAllowed;
	return r;
}

} // namespace

HudRegionCatalog::HudRegionCatalog() {
	using W = HudWidgetType;

	// -- Blueprint ecopunk-hud-blueprint / 4 (HUD art v6, "hud-layout-balanced-observatory-v6"; v5 was blueprint 3). Geometry authority:
	// docs/hud-art/blueprint-v6-reference/regions.json (checked by hud_layout_profile_tests); bounds are
	// 1280x720 px / canvas size. Right rail: scene block (title, mode), then the media block (title,
	// media title, activity, Color Observatory, runtime metrics). Bottom strip under the viewport: date/time
	// (left-aligned with the viewport), then BRIGHTNESS gauge, FULLSCREEN, MENU at the right end.
	//   scene_title    scene title + [EXP x/y]        media_title   "Mode: <name>   x/y"
	//   primary_state  media title + progress           timing        measured visual activity
	//   activity       scene primary-state badge        effect_summary scene status / effects / rows
	//   overlay.health      transition (+scene health)  overlay.transition  recent activity log
	// The accepted widget sets below were widened to allow exactly that.
	regions_.push_back(makeRegion("universal.scene_title", HudRegionRole::Universal,
		{0.66f, 0.03f, 0.32f, 0.06f}, {W::Label}, 1, false));

	regions_.push_back(makeRegion("universal.media_title", HudRegionRole::Universal,
		{0.66f, 0.10f, 0.32f, 0.05f}, {W::Label}, 1, false));

	regions_.push_back(makeRegion("universal.primary_state", HudRegionRole::Universal,
		{844.8f / 1280.0f, 230.4f / 720.0f, 409.6f / 1280.0f, 43.2f / 720.0f}, {W::Label, W::StatusBadge}, 1, false));

	regions_.push_back(makeRegion("universal.activity", HudRegionRole::Universal,
		{844.8f / 1280.0f, 115.2f / 720.0f, 409.6f / 1280.0f, 43.2f / 720.0f}, {W::NumericValue, W::ProgressBar, W::StatusBadge, W::SceneTelemetry, W::Label}, 1, false));
	// Label: a scene may replace the badge with one interactive selector row here (Shared Effects Gallery MOTION).
	// Region #4 (scene_primary_state): SceneTelemetry added to the accepted widgets (Blueprint v3
	// reference: this region is the scene-primary state/telemetry slot). Geometry, ID and
	// maxBindings are unchanged. A scene profile that binds a SceneTelemetry variant here
	// supersedes the universal primary-state badge (ScenePresentationProfile::supersedes).

	// maxBindings=2 (Architecture-Closure Session, DEC-015): the chips
	// binding (effects.active, dominance-derived) plus a StatusBadge
	// binding (effects.health, direct from the frozen EffectHealth enum)
	// stacked in the same region — same multi-binding-per-region slicing
	// HudWireframeRenderer::draw() already applies to overlay.transition,
	// reused here rather than inventing new geometry, per the closure
	// plan's "preserve canonical wireframe geometry" instruction.
	regions_.push_back(makeRegion("universal.effect_summary", HudRegionRole::Universal,
		{844.8f / 1280.0f, 165.6f / 720.0f, 409.6f / 1280.0f, 43.2f / 720.0f}, {W::EffectChips, W::StatusBadge, W::ProgressBar, W::NumericValue, W::ChannelStrip, W::Label}, 4, false));
	// maxBindings 3 -> 4 (CRT Phosphor three-selector rows): the universal effect-chips binding
	// always occupies one of the region's slots (hidden when a scene has no effects producer, so
	// it reserves no slice - see HudWireframeRenderer's visibilityAwareRegions), so a scene's
	// three stacked rows need four. Geometry, region IDs and every other scene's bindings are
	// unchanged. HUD Runtime review item.

	regions_.push_back(makeRegion("universal.timing", HudRegionRole::Universal,
		{844.8f / 1280.0f, 280.8f / 720.0f, 409.6f / 1280.0f, 36.0f / 720.0f}, {W::NumericValue, W::Label, W::EffectChips, W::ProgressBar}, 1, false));

	// Color Observatory (Orbit): one region for all frame metrics, three 72 px rows 7.2 px apart
	// (Vibrant, Dominant, Average with the frame thumbnail and "Now" breakdown).
	regions_.push_back(makeRegion("universal.activity_trace", HudRegionRole::Universal,
		{844.8f / 1280.0f, 325.0f / 720.0f, 409.6f / 1280.0f, 230.4f / 720.0f}, {W::Sparkline}, 1, true));

	// -- Controls: the two global utility buttons at the right end of the bottom strip. Scene, mode and
	// media are stepped on their own right-rail selectors.
	// v6: the global-brightness gauge cell, left of FULLSCREEN on the same baseline and height as the two buttons:
	// [icon 18][gauge panel 124x20][icon 18]. A focus stop with its own presentation (HudBrightnessGauge.h), not a
	// nav button: no widget binding (like media_viewport) and not a Controls-role region (no button face art).
	regions_.push_back(makeRegion("controls.brightness", HudRegionRole::Universal,
		{449.6f / 1280.0f, 633.6f / 720.0f, 184.0f / 1280.0f, 72.0f / 720.0f}, {}, 0, false));

	regions_.push_back(makeRegion("controls.fullscreen", HudRegionRole::Controls,
		{641.6f / 1280.0f, 633.6f / 720.0f, 72.0f / 1280.0f, 72.0f / 720.0f}, {W::Label}, 1, false));

	// -- Flexible scene-specific regions ---------------------------------
	// flexible.primary accepts the broadest set — it is where each scene's
	// single richest scene-specific widget lands (per this task's §13
	// "one flexible primary widget"). maxBindings=1 is the load-bearing
	// rule HudProfileCompiler's "mutually exclusive flexible-region
	// occupancy" check enforces.
	regions_.push_back(makeRegion("flexible.primary", HudRegionRole::Flexible,
		{844.8f / 1280.0f, 565.6f / 720.0f, 409.6f / 1280.0f, 57.6f / 720.0f},
		{W::MetadataCard, W::ChannelStrip, W::EffectChips, W::ProgressRing, W::Sparkline, W::Timeline, W::AmbientField},
		5, true));

	regions_.push_back(makeRegion("flexible.secondary_b", HudRegionRole::Flexible,
		{25.6f / 1280.0f, 648.0f / 720.0f, 192.0f / 1280.0f, 43.2f / 720.0f}, // v6: left-aligned with the media viewport
		{W::NumericValue, W::ProgressBar, W::ProgressRing, W::StatusBadge, W::Sparkline, W::AmbientField},
		1, true));

	// -- Media viewport (this task's §13 "canonical wireframe candidate")
	// The upper-left shaped viewport MediaViewportMesh clips into — see
	// MediaViewportMesh.h. Occupies the space the universal/controls/
	// flexible/overlay regions above and below don't: those already form
	// an L-shape (right-hand column + bottom row + top-left overlay
	// corner), leaving this rectangle as the natural "upper-left" slot.
	// Deliberately NOT a HudSlotBinding target — no widget type accepts
	// it (empty acceptedWidgetTypes list before the BindingPlaceholder
	// append below) — HudWireframeRenderer draws MediaViewportMesh into
	// this region directly, bypassing the binding/widget pipeline
	// entirely, since it isn't a semantic-slot value at all.
	regions_.push_back(makeRegion("media_viewport", HudRegionRole::Universal,
		{0.02f, 0.16f, 0.60f, 0.70f}, {}, 0, false));

	// -- Overlay regions ---------------------------------------------------
	regions_.push_back(makeRegion("overlay.health", HudRegionRole::Overlay,
		{0.02f, 0.03f, 0.20f, 0.06f}, {W::StatusBadge, W::Label, W::ProgressBar}, 2, false));

	// maxBindings=3: ProgressBar (progress) + 2 Labels (phase, message) —
	// see HudPresentationProfile.cpp's "overlay.transition.phase_label"/
	// "overlay.transition.message_label" bindings, added this session to
	// satisfy this task's "manager transition… phase/progress/message"
	// requirement (progress alone was Session 1's whole overlay).
	regions_.push_back(makeRegion("overlay.transition", HudRegionRole::Overlay,
		{0.02f, 0.10f, 0.20f, 0.08f}, {W::ProgressBar, W::Label}, 3, false));

	// MENU opens the Experience Settings page.
	regions_.push_back(makeRegion("controls.menu", HudRegionRole::Controls,
		{721.6f / 1280.0f, 633.6f / 720.0f, 72.0f / 1280.0f, 72.0f / 720.0f}, {W::Label}, 1, false));

	// Every region in this catalog is also a legal home for the
	// tooling-only BindingPlaceholder widget (Validation Studio's
	// "show visible binding-error placeholder" requirement, §6 of this
	// task) — appended here rather than repeated in every makeRegion()
	// call above.
	for (auto& region : regions_) {
		region.acceptedWidgetTypes.push_back(W::BindingPlaceholder);
	}
}

const HudRegionDescriptor* HudRegionCatalog::find(const std::string& regionId) const {
	auto it = std::find_if(regions_.begin(), regions_.end(),
		[&](const HudRegionDescriptor& r) { return r.regionId == regionId; });
	return it == regions_.end() ? nullptr : &(*it);
}

bool HudRegionCatalog::acceptsWidget(const std::string& regionId, HudWidgetType type) const {
	const auto* region = find(regionId);
	if (!region) return false;
	return std::find(region->acceptedWidgetTypes.begin(), region->acceptedWidgetTypes.end(), type)
		!= region->acceptedWidgetTypes.end();
}

} // namespace hudpresent
