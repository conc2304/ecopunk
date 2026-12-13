#include "HudPresentationProfile.h"

#include <algorithm>

// ============================================================================
// Concrete compiled-C++ profiles.
//
// State/metric source IDs referenced below match
// docs/probes/hud-runtime-validation-studio-probe.md §11's six evidence
// maps and HUD-Semantic-Slot-Model-v1.md §18's six scene mappings (both
// already converge on the same IDs independently) — reused here as
// provisional IDs, per this task's own instruction not to freeze real
// semantic-slot IDs. The matching fake data lives in
// shared/src/hud-compositor/fake/ — see each Fake*Scenario.cpp.
// ============================================================================

namespace hudpresent {

namespace {

HudSlotBinding makeBinding(
	std::string id,
	std::string region,
	HudWidgetType type,
	HudMissingPolicy missingPolicy,
	HudFormatKind format = HudFormatKind::Automatic,
	std::optional<std::string> labelVocabularyId = std::nullopt) {
	HudSlotBinding b;
	b.bindingId = std::move(id);
	b.regionId = std::move(region);
	b.widgetType = type;
	b.missingPolicy = missingPolicy;
	b.format = format;
	b.labelVocabularyId = std::move(labelVocabularyId);
	return b;
}

ScenePresentationProfile buildUniversalProfile() {
	ScenePresentationProfile p;
	p.profileId = "universal";

	// -- Identity (required, per HUD-Semantic-Slot-Model-v1.md §12.1) ---
	{
		auto b = makeBinding("universal.scene_title.label", "universal.scene_title",
			HudWidgetType::Label, HudMissingPolicy::Placeholder, HudFormatKind::VocabularyValue);
		b.variantId = "title"; // 1.5x text, 10 px left padding
		b.addSource({"text", "scene.title", true});
		// Scene & Pattern Navigation: "  2/5" from SceneManager's registry.
		b.addSource({"suffix", "scene.position", false});
		p.bindings.push_back(b);
	}
	{
		// HUD & Scene Experience v0.3: the media slot shows the media title
		// plus playback progress (bar + "current / total") from canonical
		// Shared Video status. Automatic formatting resolves the title exactly
		// as VocabularyValue did (Identifier -> vocabulary, Text -> as-is).
		auto b = makeBinding("universal.media_title.label", "universal.primary_state",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.addSource({"text", "media.file_label", false});
		b.addSource({"progress", "media.playback.progress", false});
		b.addSource({"suffix", "media.playback.time", false});
		b.addSource({"sample", "media.sample_label", false});
		b.addSource({"hold", "media.hold.progress", false}); // present only in automatic mode
		p.bindings.push_back(b);
	}
	{
		// Scene mode on ONE line in universal.media_title: "Mode: <name>   x/y"
		// (informational; NEXT MODE is the controls.mode button).
		{
			auto m = makeBinding("universal.mode.line", "universal.media_title",
				HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic,
				std::string("slot.scene.mode.line.label"));
			m.variantId = "modeline";
			m.addSource({"text", "scene.mode.name", true});
			m.addSource({"suffix", "scene.mode.position", false});
			p.bindings.push_back(m);
		}
		auto b = makeBinding("universal.primary_state.badge", "universal.activity",
			HudWidgetType::StatusBadge, HudMissingPolicy::Placeholder);
		b.variantId = "frameless"; // region 4: no widget-drawn outline (Blueprint v3 reference review)
		b.addSource({"value", "scene.state.primary", true});
		// v0.3: the scene's secondary state (e.g. Quadrant's active
		// strategy/effect) and a phase icon keyed by the primary state ID.
		b.addSource({"detail", "scene.state.secondary", false});
		b.addSource({"icon", "scene.state.primary", false});
		p.bindings.push_back(b);
	}

	// -- Activity (OC-004): the segmented meter shows the runtime-measured visual activity
	// (scene.visual.activity: 64x36 frame difference, fixed-log level, HUD-smoothed), NOT the
	// scene-semantic scene.activity.overall. Placeholder policy: sampling disabled, Unavailable,
	// Stale or Transition render an explicit "--" with an empty bar - never a retained/dimmed old
	// value, never a "0%" that could pass for real zero activity, never a fallback source. --
	{
		auto b = makeBinding("universal.activity.bar", "universal.timing",
			HudWidgetType::ProgressBar, HudMissingPolicy::Placeholder, HudFormatKind::Percentage,
			std::string("slot.scene.activity.label"));
		b.addSource({"value", "scene.visual.activity", true});
		b.variantId = "segmented";
		p.bindings.push_back(b);
	}

	// -- Effect summary + timing (deferred from the first vertical slice
	// per this task's §13, still fully defined/compiled/testable here) --
	{
		// Active effects in universal.effect_summary (Orbit Console v0.1
		// reallocation: shares the region with the scene status), with the frozen
		// EffectActivityStatus::health (DEC-015/DEC-016: never derived from
		// slot count) as a right-aligned trailing "status" on the same row
		// instead of the old separate stacked badge. Hide: no authoritative
		// snapshot -> nothing; the optional status is simply not drawn.
		auto b = makeBinding("universal.effect_summary.chips", "universal.effect_summary",
			HudWidgetType::EffectChips, HudMissingPolicy::Hide);
		b.addSource({"value", "effects.active", true});
		b.addSource({"status", "effects.health", false});
		p.bindings.push_back(b);
	}
	// -- HUD Clock v0.1 (Architecture-approved): runtime-owned local wall
	// clock in the frozen flexible.secondary_b region (NumericValue is an
	// accepted widget there). value = local time of day -> "14:32"; the
	// contracted optional label role carries "THU 15 OCT 2026 CEST". Hide:
	// no valid snapshot -> the region stays recessed. Read-only — no
	// "enabled" role, so focus navigation never treats it as a control.
	{
		auto b = makeBinding("universal.clock.value", "flexible.secondary_b",
			HudWidgetType::NumericValue, HudMissingPolicy::Hide, HudFormatKind::ClockTime);
		b.variantId = "clock"; // large time left, two-line date/zone right
		b.addSource({"value", "runtime.clock.local_seconds", true});
		b.addSource({"label", "runtime.clock.local_label", false});
		p.bindings.push_back(b);
	}

	// -- System Telemetry v1 traces: five system-vitals sparklines in the two
	// trace regions (3 + 2), fed by HudFrameData::systemVitals (timestamped,
	// runtime-global 60 s / 5 min histories) — NOT by HudHistoryStore, so no
	// `history` request. These replace the earlier FullProfile-only
	// scene.activity.overall / .motion trace bindings (never drawn in
	// production). variantId "vitals" selects the history-fed layout.
	auto addVital = [&](const char* bindingId, const char* regionId, const char* sourceId, const char* labelId) {
		auto b = makeBinding(bindingId, regionId, HudWidgetType::Sparkline, HudMissingPolicy::Hide,
			HudFormatKind::Automatic, std::string(labelId));
		b.variantId = "vitals";
		b.addSource({"value", sourceId, true});
		p.bindings.push_back(b);
	};
	addVital("universal.vitals.fps", "flexible.primary", "runtime.vitals.fps", "slot.runtime.vitals.fps.label");
	addVital("universal.vitals.frame_time", "flexible.primary", "runtime.vitals.frame_time_max", "slot.runtime.vitals.frame_time.label");
	addVital("universal.vitals.cpu", "flexible.primary", "runtime.vitals.cpu", "slot.runtime.vitals.cpu.label");
	addVital("universal.vitals.gpu_temp", "flexible.primary", "runtime.vitals.gpu_temp", "slot.runtime.vitals.gpu_temp.label");
	addVital("universal.vitals.rss", "flexible.primary", "runtime.vitals.rss", "slot.runtime.vitals.rss.label");

	// -- Orbit Console v0.1: one coordinated instrument in the frame metrics
	// region. The binding keys off runtime.scene_color (the series itself is
	// read by the renderer's orbit cache, like the vitals traces); the widget
	// draws an honest NO DATA / STALE state, never zeros.
	auto addOrbit = [&](const char* bindingId, const char* regionId, const char* variant) {
		auto b = makeBinding(bindingId, regionId, HudWidgetType::Sparkline, HudMissingPolicy::Hide);
		b.variantId = variant;
		b.addSource({"value", "runtime.scene_color", true});
		p.bindings.push_back(b);
	};
	addOrbit("universal.orbit", "universal.activity_trace", "orbit");

	// -- Controls (nonfunctional visual states only — see this task's
	// frozen constraints; "enabled" governs dim/nonfunctional rendering,
	// never actual command dispatch) --------------------------------
	auto addControl = [&](const char* bindingId, const char* regionId, const char* vocabId, const char* availSource) {
		auto b = makeBinding(bindingId, regionId, HudWidgetType::Label, HudMissingPolicy::Hide,
			HudFormatKind::VocabularyValue, std::string(vocabId));
		b.addSource({"enabled", availSource, false});
		b.variantId = "button"; // label centred in its control
		p.bindings.push_back(b);
	};
	// HUD-006 v2: controls.reseed is retired (IMMERSIVE is keyboard 'i';
	// SceneCommand::Regenerate stays on key '2'). MODE (SceneCommand::NextMode, scene-advertised) and
	// FULLSCREEN, which enters IMMERSIVE: the scene fills the OF window
	// viewport (HUD-006 v2 decision D1 option (b)). Native window fullscreen
	// stays on key 'f'. Static caption — the HUD is hidden while immersive,
	// so there is no "on" state to show.
	{
		auto b = makeBinding("controls.fullscreen.label", "controls.fullscreen", HudWidgetType::Label, HudMissingPolicy::Hide,
			HudFormatKind::VocabularyValue, std::string("control.runtime.fullscreen.label"));
		b.addSource({"enabled", "control.runtime.immersive.available", false});
		b.variantId = "button";
		p.bindings.push_back(b);
	}
	// Seventh control: MENU opens the Experience Settings page.
	addControl("controls.menu.label", "controls.menu",
		"control.runtime.menu.label", "control.runtime.menu.available");

	return p;
}

// HUD content relocation (2026-10-23): overlay.health (profile id kept) now
// hosts the TRANSITION status — "TRANSITION x%" + bar, with the scene health
// ("READY", accent) merged right-aligned on the same caption line — and the
// phase label beneath. The old transition message ("NextScene accepted ...")
// is no longer drawn.
ScenePresentationProfile buildOverlayHealthProfile() {
	ScenePresentationProfile p;
	p.profileId = "overlay.health";
	// Automatic (not Percentage): the format kind applies to every role of a
	// binding, and the trailing "status" (scene health) is an identifier;
	// Automatic still renders the Ratio value as a percentage.
	auto b = makeBinding("overlay.transition.bar", "overlay.health",
		HudWidgetType::ProgressBar, HudMissingPolicy::RetainLastValid, HudFormatKind::Automatic,
		std::string("overlay.transition.label"));
	b.variantId = "centered"; // "TRANSITION x%" centred; the health stays right-aligned
	b.addSource({"value", "manager.transition.progress", true});
	b.addSource({"status", "scene.health", false});
	p.bindings.push_back(b);
	auto phaseLabel = makeBinding("overlay.transition.phase_label", "overlay.health",
		HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::VocabularyValue);
	phaseLabel.variantId = "centered"; // "IDLE" centred
	phaseLabel.addSource({"text", "manager.transition.phase", true});
	p.bindings.push_back(phaseLabel);
	return p;
}

// overlay.transition (profile id kept) now hosts the recent activity log: the
// last few console lines, truncated to the region (2-4 lines by text size).
ScenePresentationProfile buildOverlayTransitionProfile() {
	ScenePresentationProfile p;
	p.profileId = "overlay.transition";
	auto b = makeBinding("overlay.activity_log", "overlay.transition",
		HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
	b.variantId = "log";
	b.addSource({"text", "runtime.log.recent", true});
	p.bindings.push_back(b);
	return p;
}

ScenePresentationProfile buildBlobProfile() {
	ScenePresentationProfile p;
	p.profileId = "blob-region-prototype";
	// Scene-primary telemetry (region #4): coverage of the tracked regions, region/fragment counts and
	// the live detector state (analyzing / fragmenting / stable). Replaces the universal primary-state
	// badge and the two count rows that used to sit in universal.effect_summary (now parameters-only).
	// Placeholder: a missing coverage reading draws "--", never a retained value.
	auto b = makeBinding("blob.primary.field", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
	b.variantId = "schematic.v1";
	b.addSource({"value", "scene.blob.metric.schematic", true});
	p.bindings.push_back(b);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

ScenePresentationProfile buildContourProfile() {
	ScenePresentationProfile p;
	p.profileId = "contour-portrait";
	auto b = makeBinding("contour.status.breakup", "universal.effect_summary",
		HudWidgetType::NumericValue, HudMissingPolicy::Hide, HudFormatKind::Percentage,
		std::string("scene.contour.metric.breakup_progress.label"));
	b.variantId = "inline";
	b.addSource({"value", "scene.contour.metric.breakup_progress", true});
	p.bindings.push_back(b);
	return p;
}

ScenePresentationProfile buildTemporalProfile() {
	ScenePresentationProfile p;
	p.profileId = "temporal-fields";
	// Scene-primary telemetry (region #4): where the playheads sample the buffered history.
	// Replaces the universal primary-state badge (a bare "RUNNING" is not a useful state) and
	// retires the never-published field_activity binding. Placeholder: before the history has
	// frames the widget draws an empty track and "--", never a retained value.
	auto b = makeBinding("temporal.primary.depth", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic,
		std::string("scene.temporal.depth.label"));
	b.variantId = "temporal.depth_span";
	b.addSource({"value", "scene.temporal.metric.playhead_near", true});
	b.addSource({"b", "scene.temporal.metric.playhead_far", false});
	b.addSource({"c", "scene.temporal.metric.playhead_mean", false});
	p.bindings.push_back(b);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

ScenePresentationProfile buildFragmentProfile() {
	ScenePresentationProfile p;
	p.profileId = "fragment-trail";
	// Scene-primary telemetry (region #4): trail pool fill (bar), live fragment count and measured
	// spawn rate. Replaces the universal badge and the two rows in universal.effect_summary (count +
	// movement preset; the preset is pinned to one value in production, so it was a constant).
	// Placeholder: missing fill draws "--", never a retained value. (Crosshair energy is pegged near
	// 100% in production, so it is not the bar.)
	auto b = makeBinding("fragment.primary.energy", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic,
		std::string("scene.fragment.pool.label"));
	b.variantId = "fragment.trail_energy";
	b.addSource({"value", "scene.activity.density", true});
	b.addSource({"b", "scene.fragment.metric.fragment_count", false});
	b.addSource({"c", "scene.fragment.metric.spawn_cadence", false});
	p.bindings.push_back(b);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

ScenePresentationProfile buildQuadrantProfile() {
	ScenePresentationProfile p;
	p.profileId = "quadrant-crosshair";
	// Scene-primary telemetry (region #4): the active shader of each quadrant, the expansion
	// (state + progress, with the expanding cell highlighted) and motion energy. Replaces the universal
	// badge and the ChannelStrip grid in universal.effect_summary, whose "ONLINE" cells carried no
	// information. Uses only the scene's existing semantic IDs. Placeholder: missing motion draws "--".
	auto b = makeBinding("quadrant.primary.channels", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
	b.variantId = "schematic.v1";
	b.addSource({"value", "scene.quadrant.metric.schematic", true});
	p.bindings.push_back(b);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

ScenePresentationProfile buildCrtProfile() {
	ScenePresentationProfile p;
	p.profileId = "crt-phosphor";
	// Scene-primary telemetry (region #4): persistence time constant and one live bar (raster scan
	// position in Raster Excavation, decay length otherwise). Replaces the raw "scene.crt.state.online"
	// badge. Placeholder: missing bar draws "--".
	{
		auto t = makeBinding("crt.primary.phosphor", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic,
			std::string("scene.crt.persist.label"));
		t.variantId = "crt.phosphor_state";
		t.addSource({"value", "scene.crt.metric.bar", true});
		t.addSource({"b", "scene.crt.metric.persist_ms", false});
		t.addSource({"c", "scene.crt.metric.bar_kind", false});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	// One interactive selector group in universal.effect_summary: two compact option rows
	// (PIXELS / PALETTE), 21.6 px each while the effect chips are hidden. The composition MODE is
	// NOT repeated here: universal.media_title already presents it (scene.mode.*) and
	// controls.mode already steps it. Rows read scene metrics; the < > chevrons and the row
	// cursor are drawn from the interaction phase, not from this profile.
	auto row = [&p](const char* bindingId, const char* caption, const char* textSource, const char* positionSource) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic, std::string(caption));
		b.variantId = "selector";
		b.addSource({"text", textSource, true});
		b.addSource({"suffix", positionSource, false});
		p.bindings.push_back(b);
	};
	row("crt.selector.pixels", "scene.crt.row.pixels.label", "scene.crt.metric.structure", "scene.crt.metric.structure_pos");
	row("crt.selector.palette", "scene.crt.row.palette.label", "scene.crt.metric.palette", "scene.crt.metric.palette_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Shared Effects Gallery: up to TWO curated effect controls, in the same interactive selector group
// (universal.effect_summary) the CRT scene uses. Rows are data-driven: each reads its own caption,
// value and optional position from scene metrics ("caption" role = dynamic label), and hides when
// the active mode has no such control. The interactive declaration is the MAXIMUM row count.
ScenePresentationProfile buildFxGalleryProfile() {
	ScenePresentationProfile p;
	p.profileId = "shared-effects-gallery";
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("fx.control.0", "scene.fx.metric.c0_label", "scene.fx.metric.c0_value", "scene.fx.metric.c0_pos");
	row("fx.control.1", "scene.fx.metric.c1_label", "scene.fx.metric.c1_value", "scene.fx.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	// MOTION (off / drift / evolve / both) replaces the primary-state badge as its own one-row group.
	// Declared second, so its option axis follows the two control axes.
	{
		auto b = makeBinding("fx.motion", "universal.activity",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", "scene.fx.metric.motion_value", true});
		b.addSource({"suffix", "scene.fx.metric.motion_pos", false});
		b.addSource({"caption", "scene.fx.metric.motion_label", false});
		p.bindings.push_back(b);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	p.interactiveRegions.push_back({"universal.activity", HudInteractionKind::SelectorGroup, 1});
	return p;
}

// Phosphor Contours: two selector rows (DENSITY / DECAY) in the same interactive selector group, data-driven
// exactly like the Shared Effects Gallery (caption, value and position all come from scene metrics).
ScenePresentationProfile buildContoursProfile() {
	ScenePresentationProfile p;
	p.profileId = "phosphor-contours";
	// Scene-primary telemetry (region #4): the active look's contour level / relief line count and the
	// footage's measured tonal range. Replaces the raw "scene.contours.state.online" badge.
	{
		auto t = makeBinding("contours.primary.tone", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic,
			std::string("scene.contours.tone.label"));
		t.variantId = "contours.tone_range";
		t.addSource({"value", "scene.contours.metric.tone_span", true});
		t.addSource({"b", "scene.contours.metric.structure", false});
		t.addSource({"c", "scene.contours.metric.tone_kind", false});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("contours.control.0", "scene.contours.metric.c0_label", "scene.contours.metric.c0_value", "scene.contours.metric.c0_pos");
	row("contours.control.1", "scene.contours.metric.c1_label", "scene.contours.metric.c1_value", "scene.contours.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Raw Video: three selector rows (BRIGHTNESS / CONTRAST / SATURATION) in the same interactive selector group,
// data-driven exactly like Contours (caption, value and position all come from scene metrics).
ScenePresentationProfile buildRawVideoProfile() {
	ScenePresentationProfile p;
	p.profileId = "raw-video";
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("raw.control.0", "scene.raw.metric.c0_label", "scene.raw.metric.c0_value", "scene.raw.metric.c0_pos");
	row("raw.control.1", "scene.raw.metric.c1_label", "scene.raw.metric.c1_value", "scene.raw.metric.c1_pos");
	row("raw.control.2", "scene.raw.metric.c2_label", "scene.raw.metric.c2_value", "scene.raw.metric.c2_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 3});
	return p;
}

// Shred Reconstruction: two selector rows = the ACTIVE mode's two dials, in the same interactive selector group,
// data-driven exactly like Contours / FX Gallery (caption, value and position all come from scene metrics).
ScenePresentationProfile buildShredProfile() {
	ScenePresentationProfile p;
	p.profileId = "shred-reconstruction";
	// Scene-primary telemetry (region #4): the mode's phase word, active fragment count and composition
	// coherence. Replaces the universal badge's raw "scene.shred.state.online". Placeholder: "--" if missing.
	{
		auto t = makeBinding("shred.primary.coherence", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.shred.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("shred.control.0", "scene.shred.metric.c0_label", "scene.shred.metric.c0_value", "scene.shred.metric.c0_pos");
	row("shred.control.1", "scene.shred.metric.c1_label", "scene.shred.metric.c1_value", "scene.shred.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Mosaic Assembly: two selector rows = the ACTIVE mode's two dials, same interactive selector group and data-driven
// metric binding as Shred Reconstruction / Contours / FX Gallery. No new geometry or scene-specific shared-HUD branch.
ScenePresentationProfile buildMosaicProfile() {
	ScenePresentationProfile p;
	p.profileId = "mosaic-assembly";
	// Scene-primary telemetry (region #4): the mode's current phase word, how many tiles are moving and
	// how much of the grid is covered. Replaces the universal badge, which showed the raw
	// "scene.mosaic.state.online" id (there is no vocabulary entry, and "online" says nothing). The two
	// dial rows stay in universal.effect_summary. Placeholder: missing coverage draws "--".
	{
		auto t = makeBinding("mosaic.primary.grid", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.mosaic.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("mosaic.control.0", "scene.mosaic.metric.c0_label", "scene.mosaic.metric.c0_value", "scene.mosaic.metric.c0_pos");
	row("mosaic.control.1", "scene.mosaic.metric.c1_label", "scene.mosaic.metric.c1_value", "scene.mosaic.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Morphogenic Atlas: territory map as the scene-primary telemetry plus two selector rows (Metabolism, Complexity). Same
// data-only bindings and interactive selector group as Mosaic Assembly: no new geometry, slot ID or scene branch.
ScenePresentationProfile buildMorphogenicProfile() {
	ScenePresentationProfile p;
	p.profileId = "morphogenic-atlas";
	{
		auto t = makeBinding("morpho.primary.territory", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.morpho.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("morpho.control.0", "scene.morpho.metric.c0_label", "scene.morpho.metric.c0_value", "scene.morpho.metric.c0_pos");
	row("morpho.control.1", "scene.morpho.metric.c1_label", "scene.morpho.metric.c1_value", "scene.morpho.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Optical Lens: two selector rows = the ACTIVE mode's two dials, same interactive selector group and data-driven
// metric binding as Mosaic Assembly / Shred Reconstruction. No new geometry or scene-specific shared-HUD branch.
ScenePresentationProfile buildOpticalLensProfile() {
	ScenePresentationProfile p;
	p.profileId = "optical-lens";
	// Scene-primary telemetry (region #4): visible lens count and the share of the frame they cover.
	// Replaces the raw "scene.optical.state.online" badge. Placeholder: "--" if coverage is missing.
	{
		auto t = makeBinding("optical.primary.lenses", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.optical.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("optical.control.0", "scene.optical.metric.c0_label", "scene.optical.metric.c0_value", "scene.optical.metric.c0_pos");
	row("optical.control.1", "scene.optical.metric.c1_label", "scene.optical.metric.c1_value", "scene.optical.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Spatial Fragmentation: scene-primary telemetry is a live schematic of what the active mode is doing (the displacement field of a
// Grid mode, or the fragments - source -> destination, inverted regions - of an Echo / FX mode); the active mode's dials are up to
// five selector rows (a dial the mode does not have publishes nothing, so its row is hidden). Same interactive selector group and
// data-driven binding as Optical Lens; no scene-specific shared-HUD branch.
ScenePresentationProfile buildSpatialFragmentationProfile() {
	ScenePresentationProfile p;
	p.profileId = "spatial-fragmentation";
	{
		auto t = makeBinding("spatfrag.primary.schematic", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.spatfrag.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("spatfrag.control.0", "scene.spatfrag.metric.c0_label", "scene.spatfrag.metric.c0_value", "scene.spatfrag.metric.c0_pos");
	row("spatfrag.control.1", "scene.spatfrag.metric.c1_label", "scene.spatfrag.metric.c1_value", "scene.spatfrag.metric.c1_pos");
	row("spatfrag.control.2", "scene.spatfrag.metric.c2_label", "scene.spatfrag.metric.c2_value", "scene.spatfrag.metric.c2_pos");
	row("spatfrag.control.3", "scene.spatfrag.metric.c3_label", "scene.spatfrag.metric.c3_value", "scene.spatfrag.metric.c3_pos");
	row("spatfrag.control.4", "scene.spatfrag.metric.c4_label", "scene.spatfrag.metric.c4_value", "scene.spatfrag.metric.c4_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 5});
	return p;
}

// Symbiotic Optics: scene-primary telemetry is the generic read-only schematic of the composition being rendered;
// the active mode's two controls are two selector rows (a control that does not apply publishes nothing, so its
// row is hidden). Same interactive selector group and data-driven binding as Optical Lens.
ScenePresentationProfile buildSymbioticOpticsProfile() {
	ScenePresentationProfile p;
	p.profileId = "symbiotic-optics";
	{
		auto t = makeBinding("symbiotic.primary.schematic", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.v1";
		t.addSource({"value", "scene.symbiotic.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("symbiotic.control.0", "scene.symbiotic.metric.c0_label", "scene.symbiotic.metric.c0_value", "scene.symbiotic.metric.c0_pos");
	row("symbiotic.control.1", "scene.symbiotic.metric.c1_label", "scene.symbiotic.metric.c1_value", "scene.symbiotic.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Temporal Seismograph: two selector rows (SAMPLE / TIME) in the same interactive selector group (universal.effect_summary,
// region #5), data-driven exactly like Contours / Raw Video (caption, value and position all come from scene metrics).
ScenePresentationProfile buildSeismographProfile() {
	ScenePresentationProfile p;
	p.profileId = "temporal-seismograph";
	// Scene-primary telemetry (region #4): the scene's real state, events recorded and how full the history
	// window is. Replaces the raw "scene.seismograph.state.*" badge text.
	{
		auto t = makeBinding("seismograph.primary.history", "universal.activity",
			HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
		t.variantId = "schematic.wide.v1";
		t.addSource({"value", "scene.seismograph.metric.schematic", true});
		p.bindings.push_back(t);
		p.supersedes.push_back("universal.primary_state.badge");
	}
	auto row = [&p](const char* bindingId, const char* label, const char* value, const char* pos) {
		auto b = makeBinding(bindingId, "universal.effect_summary",
			HudWidgetType::Label, HudMissingPolicy::Hide, HudFormatKind::Automatic);
		b.variantId = "selector";
		b.addSource({"text", value, true});
		b.addSource({"suffix", pos, false});
		b.addSource({"caption", label, false});
		p.bindings.push_back(b);
	};
	row("seismograph.control.0", "scene.seismograph.metric.c0_label", "scene.seismograph.metric.c0_value", "scene.seismograph.metric.c0_pos");
	row("seismograph.control.1", "scene.seismograph.metric.c1_label", "scene.seismograph.metric.c1_value", "scene.seismograph.metric.c1_pos");
	p.interactiveRegions.push_back({"universal.effect_summary", HudInteractionKind::SelectorGroup, 2});
	return p;
}

// Novelty Atlas: scene-primary telemetry only (region #4) - the scene's real state, retained event / specimen
// count and their share of the cap. The scene has no parameter controls. Replaces the raw
// "scene.atlas.state.*" badge text (no vocabulary entries existed).
ScenePresentationProfile buildNoveltyAtlasProfile() {
	ScenePresentationProfile p;
	p.profileId = "novelty-atlas";
	auto t = makeBinding("atlas.primary.survey", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
	t.variantId = "schematic.v1";
	t.addSource({"value", "scene.atlas.metric.schematic", true});
	p.bindings.push_back(t);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

ScenePresentationProfile buildBlueprintProfile() {
	ScenePresentationProfile p;
	p.profileId = "blueprint_emergence";
	// Scene-primary telemetry (region #4): the drawing's phase (BLANK / PLACING / BUILDING /
	// DISSOLVING / HOLDING) with its progress bar - every phase has one, DISSOLVE's being the share of
	// scheduled fragments that have finished fading - plus the field fill and zone balance as text.
	// Replaces the universal badge and the old "CYCLE PROGRESS" bar (that value was per-phase, not
	// per-cycle) in universal.effect_summary. Placeholder: missing progress draws "--" and an empty
	// track, never a retained value.
	auto b = makeBinding("blueprint.primary.phase_field", "universal.activity",
		HudWidgetType::SceneTelemetry, HudMissingPolicy::Placeholder, HudFormatKind::Automatic);
	b.variantId = "schematic.wide.v1";
	b.addSource({"value", "scene.blueprint.metric.schematic", true});
	p.bindings.push_back(b);
	p.supersedes.push_back("universal.primary_state.badge");
	return p;
}

} // namespace

HudPresentationProfileRegistry::HudPresentationProfileRegistry() {
	universal_ = buildUniversalProfile();
	overlayHealth_ = buildOverlayHealthProfile();
	overlayTransition_ = buildOverlayTransitionProfile();

	flexibleProfiles_.push_back(buildBlobProfile());
	flexibleProfiles_.push_back(buildContourProfile());
	flexibleProfiles_.push_back(buildTemporalProfile());
	flexibleProfiles_.push_back(buildFragmentProfile());
	flexibleProfiles_.push_back(buildQuadrantProfile());
	flexibleProfiles_.push_back(buildBlueprintProfile());
	flexibleProfiles_.push_back(buildCrtProfile());
	flexibleProfiles_.push_back(buildFxGalleryProfile());
	flexibleProfiles_.push_back(buildContoursProfile());
	flexibleProfiles_.push_back(buildRawVideoProfile());
	flexibleProfiles_.push_back(buildShredProfile());
	flexibleProfiles_.push_back(buildMosaicProfile());
	flexibleProfiles_.push_back(buildMorphogenicProfile());
	flexibleProfiles_.push_back(buildOpticalLensProfile());
	flexibleProfiles_.push_back(buildSpatialFragmentationProfile());
	flexibleProfiles_.push_back(buildSymbioticOpticsProfile());
	flexibleProfiles_.push_back(buildSeismographProfile());
	flexibleProfiles_.push_back(buildNoveltyAtlasProfile());
}

const ScenePresentationProfile* HudPresentationProfileRegistry::flexibleProfileForScene(const std::string& sceneId) const {
	auto it = std::find_if(flexibleProfiles_.begin(), flexibleProfiles_.end(),
		[&](const ScenePresentationProfile& p) { return p.profileId == sceneId; });
	return it == flexibleProfiles_.end() ? nullptr : &(*it);
}

std::vector<std::string> HudPresentationProfileRegistry::knownSceneIds() const {
	std::vector<std::string> ids;
	ids.reserve(flexibleProfiles_.size());
	for (const auto& p : flexibleProfiles_) ids.push_back(p.profileId);
	return ids;
}

} // namespace hudpresent
