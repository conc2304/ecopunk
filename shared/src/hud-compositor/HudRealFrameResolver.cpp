#include "HudRealFrameResolver.h"

#include <algorithm>

#include <algorithm>
#include <cstdio>

namespace hudpresent {

namespace {

const char* sceneHealthId(SceneHealth h) {
	switch (h) {
		case SceneHealth::Ready: return "ready";
		case SceneHealth::Loading: return "loading";
		case SceneHealth::Degraded: return "degraded";
		case SceneHealth::Failed: return "failed";
	}
	return "ready";
}

const char* mediaHealthId(VideoPlaybackHealth h) {
	switch (h) {
		case VideoPlaybackHealth::Unavailable: return "unavailable";
		case VideoPlaybackHealth::Loading: return "loading";
		case VideoPlaybackHealth::Ready: return "ready";
		case VideoPlaybackHealth::Degraded: return "degraded";
		case VideoPlaybackHealth::Failed: return "failed";
	}
	return "unavailable";
}

const char* effectHealthId(videoeffects::EffectHealth h) {
	switch (h) {
		case videoeffects::EffectHealth::Ready: return "ready";
		case videoeffects::EffectHealth::Degraded: return "degraded";
		case videoeffects::EffectHealth::Failed: return "failed";
	}
	return "ready";
}

const char* transitionPhaseId(SceneTransitionPhase p) {
	switch (p) {
		case SceneTransitionPhase::Idle: return "idle";
		case SceneTransitionPhase::FadingOut: return "fading_out";
		case SceneTransitionPhase::Loading: return "loading";
		case SceneTransitionPhase::FadingIn: return "fading_in";
		case SceneTransitionPhase::Failed: return "failed";
	}
	return "idle";
}

HudIdentifierList toIdentifierList(const std::vector<std::string>& ids) {
	HudIdentifierList list;
	for (const auto& id : ids) list.push(id);
	return list;
}

// Final Narrow Closure Patch — the COMPLETE active-effect-ID set from the
// frozen snapshot, per this task's Task 1: "effects.active -> complete
// active effect set from EffectActivityStatus::slots... do not use
// resolveDominantEffectIds() to build effects.active... do not apply
// dominance threshold or label cap... do not drop low-prominence active
// effects." Deduplicated by effectId (two slots running the same effect
// — e.g. two quadrants both on "recolor" — are ONE active effect, not
// two list entries; this is the same "group by effectId" step
// resolveDominantEffectIds() itself documents as its own step 2, reused
// here as plain grouping with NO ranking/threshold/cap applied on top),
// in first-seen slot order — slot order carries no dominance meaning
// (effects.dominant, resolved separately below via the canonical
// resolver, is the only ranked value) but is still a deterministic,
// reproducible order for a fixed input, which is all this needs to be.
// HudIdentifierList's own kMaxItems=8 capacity limit still applies (with
// its own honest `overflowed` flag) — a structural container limit, not
// a semantic dominance/prominence cut, so it does not violate "no
// dominance threshold or cap" above.
HudIdentifierList allActiveEffectIds(const videoeffects::EffectActivityStatus& status) {
	HudIdentifierList list;
	for (const auto& slot : status.slots) {
		bool alreadyPresent = false;
		for (size_t i = 0; i < list.count; ++i) {
			if (list.items[i] == slot.effectId) { alreadyPresent = true; break; }
		}
		if (!alreadyPresent) list.push(slot.effectId);
	}
	return list;
}

// Same three-tier fallback as HudSourceResolver.cpp's resolveMediaTitle()
// — see that function's header comment for the full rationale (titleId is
// vocabulary-resolvable Identifier text; fallbackDisplayTitle/mediaId are
// literal Text). Kept as a near-duplicate rather than shared code because
// the two frame types' `media` fields, while both real ::VideoPlaybackStatus
// now, live at different access paths (frame.media vs frame.media->...)
// and sharing a template/overload here would cost more clarity than the
// ~8 lines it would save.
HudResolvedValue resolveMediaTitle(const VideoPlaybackStatus& media, const HudVocabularyResolver* vocabulary,
	const std::string& sceneId) {
	// A synthesized titleId ("media.title.media.auto.<hash>") never has a
	// vocabulary entry until a curator authors one; with a vocabulary
	// attached, skip it in that case rather than letting the formatter's
	// stable-ID tier print the raw key.
	const bool titleResolves = media.titleId && !media.titleId->empty()
		&& (vocabulary == nullptr || vocabulary->resolvedThroughVocabulary(sceneId, *media.titleId));
	if (titleResolves) {
		return HudResolvedValue::identifier(*media.titleId);
	}
	if (media.fallbackDisplayTitle && !media.fallbackDisplayTitle->empty()) {
		return HudResolvedValue::text(*media.fallbackDisplayTitle);
	}
	if (media.mediaId && !media.mediaId->empty()) {
		return HudResolvedValue::text(*media.mediaId);
	}
	return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
}

} // namespace

std::optional<HudResolvedValue> HudRealFrameResolver::resolve(const std::string& sourceId, const HudFrameData& frame) const {
	if (auto v = resolveCanonical(sourceId, frame)) return v;
	if (HudSourceResolver::looksLikeSceneMetricId(sourceId)) return resolveSceneMetric(sourceId, frame);
	return std::nullopt;
}

std::optional<HudResolvedValue> HudRealFrameResolver::resolveCanonical(const std::string& sourceId, const HudFrameData& frame) const {
	if (!HudSourceResolver::isKnownCanonicalSource(sourceId)) return std::nullopt;

	const auto& scene = frame.scene;                 // SceneHudStatus
	const auto* semantic = scene.semantic ? &(*scene.semantic) : nullptr; // optional<SceneSemanticData>
	const auto& manager = frame.sceneManager;         // SceneManagerStatus
	const auto& runtime = frame.runtime;              // RuntimeTelemetry

	// -- Identity / health / message (SceneHudStatus — always present) --
	if (sourceId == "scene.id") return HudResolvedValue::identifier(scene.sceneId);
	if (sourceId == "scene.title") {
		// Engineering Session 2 finding: the REAL SceneHudStatus::displayName
		// is already-final TEXT (an operational-compatibility field
		// predating the semantic model), NOT a vocabulary ID like the fake
		// path's displayTitleId — see HudFormattingService.cpp's
		// VocabularyValue fix, which this depends on to render correctly.
		return HudResolvedValue::text(scene.displayName);
	}
	if (sourceId == "scene.health") return HudResolvedValue::identifier(sceneHealthId(scene.health));
	if (sourceId == "scene.message") {
		if (!scene.message) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		return HudResolvedValue::text(*scene.message);
	}

	// -- Semantic state/activity/timing (optional payload) --------------
	if (sourceId == "scene.state.primary") {
		if (!semantic) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return HudResolvedValue::identifier(semantic->state.primaryStateId);
	}
	if (sourceId == "scene.state.secondary") {
		if (!semantic || !semantic->state.secondaryStateId) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return HudResolvedValue::identifier(*semantic->state.secondaryStateId);
	}
	if (sourceId == "scene.state.progress") {
		// No real backing field (::SceneSemanticState has no `progress` —
		// see HudSourceResolver.cpp's canonicalTable() comment).
		return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
	}
	if (sourceId == "scene.activity.overall") {
		if (!semantic || !semantic->activity.overall) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->activity.overall, HudDataClass::Normalized);
	}
	if (sourceId == "scene.activity.motion") {
		if (!semantic || !semantic->activity.motion) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->activity.motion, HudDataClass::Normalized);
	}
	if (sourceId == "scene.activity.density") {
		if (!semantic || !semantic->activity.density) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->activity.density, HudDataClass::Normalized);
	}
	if (sourceId == "scene.activity.variation") {
		if (!semantic || !semantic->activity.variation) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->activity.variation, HudDataClass::Normalized);
	}
	if (sourceId == "scene.activity.transition") {
		if (!semantic || !semantic->activity.transition) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->activity.transition, HudDataClass::Normalized);
	}
	if (sourceId == "scene.time.active") {
		if (!semantic) return HudResolvedValue::missing(HudSourceValueType::DurationSeconds, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::DurationSeconds, semantic->timing.activeSeconds, HudDataClass::Literal);
	}
	if (sourceId == "scene.time.state_elapsed") {
		if (!semantic || !semantic->timing.stateElapsedSeconds) return HudResolvedValue::missing(HudSourceValueType::DurationSeconds, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::DurationSeconds, *semantic->timing.stateElapsedSeconds, HudDataClass::Literal);
	}
	if (sourceId == "scene.time.state_progress") {
		if (!semantic || !semantic->timing.stateProgress) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *semantic->timing.stateProgress, HudDataClass::Normalized);
	}
	if (sourceId == "scene.generation") {
		if (!semantic) return HudResolvedValue::missing(HudSourceValueType::Count, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::Count, static_cast<float>(semantic->timing.generation), HudDataClass::Literal);
	}

	// -- Manager (SceneManagerStatus — always present) -------------------
	if (sourceId == "manager.transition.phase") return HudResolvedValue::identifier(transitionPhaseId(manager.transitionPhase));
	if (sourceId == "manager.transition.progress") return HudResolvedValue::number(HudSourceValueType::Ratio, manager.transitionProgress, HudDataClass::Normalized);
	if (sourceId == "manager.message") {
		if (!manager.message) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		return HudResolvedValue::text(*manager.message);
	}

	// -- Media (optional VideoPlaybackStatus) ----------------------------
	if (sourceId == "media.id") {
		if (!frame.video || !frame.video->mediaId) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return HudResolvedValue::identifier(*frame.video->mediaId);
	}
	if (sourceId == "media.title") {
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return resolveMediaTitle(*frame.video, vocabulary_, frame.sceneManager.activeSceneId);
	}
	if (sourceId == "media.file_label") {
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		const std::string label = mediaFileLabel(*frame.video);
		if (!label.empty()) return HudResolvedValue::text(label);
		return resolveMediaTitle(*frame.video, vocabulary_, frame.sceneManager.activeSceneId); // no file identity: the title
	}
	if (sourceId == "media.sample_label") {
		const std::string label = frame.video ? mediaSampleLabel(*frame.video) : std::string();
		if (label.empty()) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		return HudResolvedValue::text(label);
	}
	if (sourceId == "media.playback.progress") {
		if (!frame.video || !frame.video->playbackProgress) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *frame.video->playbackProgress, HudDataClass::Normalized);
	}
	if (sourceId == "media.playback.time") {
		// "0:42 / 1:30" from canonical Shared Video position/duration (no
		// clock of its own). Unknown duration -> "0:42 / --:--"; no position
		// (nothing loaded) -> missing.
		if (!frame.video || !frame.video->positionSeconds) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		auto clock = [](float seconds) {
			const int s = std::max(0, static_cast<int>(seconds));
			char buf[16];
			if (s >= 3600) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
			else std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
			return std::string(buf);
		};
		const auto& d = frame.video->durationSeconds;
		const bool knownDuration = d && *d > 0.0f;
		return HudResolvedValue::text(clock(*frame.video->positionSeconds) + " / " + (knownDuration ? clock(*d) : std::string("--:--")));
	}
	if (sourceId == "media.hold.progress") {
		if (!frame.video || !frame.video->holdProgress) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, *frame.video->holdProgress, HudDataClass::Normalized);
	}
	if (sourceId == "media.hold.remaining") {
		if (!frame.video || !frame.video->holdRemainingSeconds) return HudResolvedValue::missing(HudSourceValueType::DurationSeconds, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::DurationSeconds, *frame.video->holdRemainingSeconds, HudDataClass::Literal);
	}
	if (sourceId == "media.selection.manual") {
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(
			frame.video->selectionOrigin == MediaSelectionOrigin::ManualPrevious ||
			frame.video->selectionOrigin == MediaSelectionOrigin::ManualNext);
	}
	if (sourceId == "media.health") {
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return HudResolvedValue::identifier(mediaHealthId(frame.video->health));
	}

	// -- Effects (Architecture-Closure Session, DEC-015/DEC-016): now a
	// real HudFrameData.effects sibling snapshot exists — see
	// resolveEffects() for the full absent/present-empty/present-active
	// handling and why SceneHudStatus::activeEffects is compatibility-
	// only, gated behind an explicit opt-in flag rather than a silent
	// production fallback.
	if (sourceId == "effects.active" || sourceId == "effects.dominant" ||
		sourceId == "effects.transition.progress" || sourceId == "effects.intensity" ||
		sourceId == "effects.health") {
		return resolveEffects(sourceId, frame);
	}

	// -- Runtime telemetry (RuntimeTelemetry — fps/frameTimeMs always
	// present per the real type; the rest optional) ----------------------
	if (sourceId == "runtime.fps") return HudResolvedValue::number(HudSourceValueType::Scalar, runtime.fps, HudDataClass::Literal);
	if (sourceId == "runtime.frame_time") return HudResolvedValue::number(HudSourceValueType::DurationSeconds, runtime.frameTimeMs, HudDataClass::Literal);
	if (sourceId == "runtime.memory") {
		if (!runtime.residentMemoryBytes) return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::Scalar, static_cast<float>(*runtime.residentMemoryBytes), HudDataClass::Literal);
	}
	if (sourceId == "runtime.temperature") {
		if (!runtime.cpuTemperatureC) return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
		return HudResolvedValue::number(HudSourceValueType::Scalar, *runtime.cpuTemperatureC, HudDataClass::Literal);
	}
	if (sourceId == "runtime.throttled") {
		if (!runtime.throttled) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(*runtime.throttled);
	}
	if (sourceId == "runtime.quality_profile" || sourceId == "runtime.health") {
		// No real field backs either — RuntimeTelemetry has no quality-
		// profile or health concept (see FakeHudSemanticTypes.h).
		auto staticType = HudSourceResolver::staticValueTypeOf(sourceId);
		return HudResolvedValue::missing(staticType ? *staticType : HudSourceValueType::Identifier, HudDataClass::Literal);
	}

	// -- Orbit Console v0.1: runtime.scene_color from the immutable HudFrameData::sceneColor. The scalar
	// is the newest VALID relative luminance (0..1) and exists only while the snapshot is Valid; an absent
	// snapshot, Unavailable or Stale state resolves MISSING (never 0). The Orbit draw path reads the whole
	// series itself (HudWireframeRenderer::updateOrbit); this value is the binding's presence key.
	// OC-003B: runtime.scene_color.raw - the same rules over HudFrameData::sceneColorRaw (the decoded-video
	// reference). Never falls back to the FX snapshot.
	if (sourceId == "runtime.scene_color" || sourceId == "runtime.scene_color.raw") {
		const auto* snap = sourceId == "runtime.scene_color" ? frame.sceneColor.get() : frame.sceneColorRaw.get();
		if (!snap || snap->state != scenecolor::State::Valid) return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
		for (uint32_t i = snap->count; i > 0; --i) {
			const auto& smp = snap->history[i - 1];
			if (smp.valid) return HudResolvedValue::number(HudSourceValueType::Scalar, smp.luma, HudDataClass::Literal);
		}
		return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
	}

	// -- OC-004: scene.visual.activity from the immutable HudFrameData::sceneVisualActivity. The value is
	// the UNSMOOTHED fixed-log level (0..1) and exists only while the snapshot is Valid. A null snapshot
	// (sampling disabled), Unavailable, Stale or Transition resolves MISSING - never 0, never a fallback to
	// scene.activity.overall. A genuine level of 0 is a present value ("no visual change"). Smoothing is
	// HUD-owned (HudVisualActivityBallistics), applied by the renderer, not here.
	if (sourceId == "scene.visual.activity") {
		const auto* snap = frame.sceneVisualActivity.get();
		if (!snap || snap->state != scenevisual::State::Valid) return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		return HudResolvedValue::number(HudSourceValueType::Ratio, std::clamp(snap->level, 0.0f, 1.0f), HudDataClass::Normalized);
	}

	// -- System Telemetry v1: runtime.vitals.<metric>[.stale] from the
	// immutable HudFrameData::systemVitals snapshot. A null snapshot or an
	// Unavailable metric is MISSING (never 0). A Stale metric's scalar is
	// MISSING too (so it is never shown as a live reading); its ".stale"
	// companion is true. A genuine 0 is a present value.
	if (sourceId.compare(0, 14, "runtime.vitals") == 0) {
		const auto* snap = frame.systemVitals.get();
		auto resolveSeries = [&](const char* name, auto SeriesSnapshotSelector) -> std::optional<HudResolvedValue> {
			const std::string base = std::string("runtime.vitals.") + name;
			const bool isStale = sourceId == base + ".stale";
			if (sourceId != base && !isStale) return std::nullopt;
			const auto type = isStale ? HudSourceValueType::Boolean : HudSourceValueType::Scalar;
			if (!snap) return HudResolvedValue::missing(type, HudDataClass::Literal);
			const auto st = SeriesSnapshotSelector(*snap);
			if (st.state == sysvitals::State::Unavailable || !st.hasLatest) return HudResolvedValue::missing(type, HudDataClass::Literal);
			if (isStale) return HudResolvedValue::boolean(st.state == sysvitals::State::Stale);
			if (st.state != sysvitals::State::Valid) return HudResolvedValue::missing(type, HudDataClass::Literal);
			return HudResolvedValue::number(HudSourceValueType::Scalar, st.latest, HudDataClass::Literal);
		};
		struct Brief { sysvitals::State state; bool hasLatest; float latest; };
		auto brief = [](const auto& s) { return Brief{s.state, s.hasLatest, s.latest}; };
		if (auto v = resolveSeries("fps", [&](const sysvitals::SystemVitalsSnapshot& s) { return brief(s.fps); })) return v;
		if (auto v = resolveSeries("frame_time_max", [&](const sysvitals::SystemVitalsSnapshot& s) { return brief(s.frameTimeMax); })) return v;
		if (auto v = resolveSeries("cpu", [&](const sysvitals::SystemVitalsSnapshot& s) { return brief(s.cpuBusy); })) return v;
		if (auto v = resolveSeries("gpu_temp", [&](const sysvitals::SystemVitalsSnapshot& s) { return brief(s.gpuTemp); })) return v;
		if (auto v = resolveSeries("rss", [&](const sysvitals::SystemVitalsSnapshot& s) { return brief(s.processRss); })) return v;
	}

	// -- HUD Clock v0.1: runtime-owned HudFrameData::wallClock. Both sources
	// derive from the same snapshot; an absent snapshot, or one whose instant/
	// offset could not be a real local time, resolves MISSING — never a
	// guessed time. local_seconds is time of day, never epoch seconds (float
	// would lose ~2 min of precision at today's epoch values).
	if (sourceId == "runtime.clock.local_seconds" || sourceId == "runtime.clock.local_label") {
		const bool isSeconds = sourceId == "runtime.clock.local_seconds";
		const HudSourceValueType type = isSeconds ? HudSourceValueType::DurationSeconds : HudSourceValueType::Text;
		if (!frame.wallClock || !hudclock::isValidInstant(frame.wallClock->unixSeconds, frame.wallClock->utcOffsetSeconds)) {
			return HudResolvedValue::missing(type, HudDataClass::Literal);
		}
		const WallClockStatus& clock = *frame.wallClock;
		if (isSeconds) {
			return HudResolvedValue::number(type,
				static_cast<float>(hudclock::localSecondsOfDay(clock.unixSeconds, clock.utcOffsetSeconds)), HudDataClass::Literal);
		}
		return HudResolvedValue::text(
			clockText_.label(clock.unixSeconds, clock.utcOffsetSeconds, clock.timezoneAbbreviation, clock.isDst));
	}

	// -- Controls: derived, never a real dedicated field (see this file's
	// header comment / this task's §5). Three-state distinction:
	//   - UNSUPPORTED (this task's "unsupported"): no real capability
	//     backs the control at all -> resolves MISSING (present=false),
	//     which (combined with the Hide missingPolicy every control
	//     binding uses) hides the control's label entirely — see
	//     widgets/LabelWidget.cpp's "enabled" role handling. Never shown,
	//     not even dimmed: showing an unusable button at all would be
	//     misleading.
	//   - DISABLED (this task's "supported but disabled"): a real
	//     capability exists but is not currently actionable -> resolves
	//     PRESENT + false. LabelWidget dims but still shows it.
	//   - ENABLED: PRESENT + true. LabelWidget shows it at full opacity.
	// -----------------------------------------------------------------
	if (sourceId == "control.scene.previous.available" || sourceId == "control.scene.next.available") {
		// SceneManager now publishes its registry size (Scene & Pattern
		// Navigation). One scene (or none): unsupported -> hidden. Two or
		// more: ENABLED while Idle; DISABLED during a transition, when
		// SceneManager rejects switch commands anyway.
		if (manager.availableSceneCount < 2) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(manager.transitionPhase == SceneTransitionPhase::Idle);
	}
	// Recent activity log: the last lines, newline-separated (the Label "log"
	// variant splits and truncates them). Missing while nothing was logged.
	if (sourceId == "runtime.log.recent") {
		if (frame.activityLog.empty()) return HudResolvedValue::missing(HudSourceValueType::Text, HudDataClass::Literal);
		std::string joined;
		for (const auto& line : frame.activityLog) {
			if (!joined.empty()) joined += '\n';
			joined += line;
		}
		return HudResolvedValue::text(joined, HudDataClass::Literal);
	}
	// HUD-006 v2 FULLSCREEN: available whenever the runtime publishes its
	// installation status; the label follows the OBSERVED window mode.
	if (sourceId == "control.runtime.fullscreen.available") {
		if (!frame.installation) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(true);
	}
	if (sourceId == "control.runtime.fullscreen.state") {
		if (!frame.installation) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
		return HudResolvedValue::identifier(frame.installation->fullscreen ? "control.runtime.fullscreen.state.on"
		                                                                   : "control.runtime.fullscreen.state.off");
	}
	// MENU (Experience Settings): runtime-owned UI, always available.
	if (sourceId == "control.runtime.menu.available") return HudResolvedValue::boolean(true);
	if (sourceId == "control.runtime.immersive.available") {
		// IMMERSIVE is runtime-owned presentation, available whenever a
		// scene owns the frame and no transition is running.
		return HudResolvedValue::boolean(!manager.activeSceneId.empty() && manager.transitionPhase == SceneTransitionPhase::Idle);
	}
	if (sourceId == "control.media.previous.available") {
		// No video service configured at all -> UNSUPPORTED (missing).
		// Video configured but at a catalog boundary (canSelectPrevious
		// == false) -> DISABLED (present, false) — a real, situational
		// signal from VideoPlaybackStatus, not a capability gap.
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(frame.video->canSelectPrevious);
	}
	if (sourceId == "control.media.next.available") {
		if (!frame.video) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(frame.video->canSelectNext);
	}
	if (sourceId == "control.scene.reseed.available") {
		bool supported = std::any_of(frame.capabilities.commands.begin(), frame.capabilities.commands.end(),
			[](const SceneCommandDescriptor& d) { return d.command == SceneCommand::Regenerate; });
		// Once advertised, Regenerate has no further "temporarily
		// disabled" concept in this contract — capability-advertised is
		// the whole signal, so this is a strict UNSUPPORTED-or-ENABLED
		// binary (never the DISABLED middle state).
		if (!supported) return HudResolvedValue::missing(HudSourceValueType::Boolean, HudDataClass::Literal);
		return HudResolvedValue::boolean(true);
	}

	// -- Scene & Pattern Navigation. Scene position comes from SceneManager's
	// own registry (SceneManagerStatus), mode position from the active
	// scene's SceneModeStatus — never counted or named here.
	if (sourceId == "scene.index" || sourceId == "scene.count" || sourceId == "scene.position") {
		const auto staticType = HudSourceResolver::staticValueTypeOf(sourceId);
		const bool valid = manager.activeSceneIndex && manager.availableSceneCount > 0
			&& *manager.activeSceneIndex >= 0 && *manager.activeSceneIndex < manager.availableSceneCount;
		if (!valid) return HudResolvedValue::missing(*staticType, HudDataClass::Literal);
		const int position = *manager.activeSceneIndex + 1;
		if (sourceId == "scene.index") return HudResolvedValue::number(HudSourceValueType::Count, static_cast<float>(position));
		if (sourceId == "scene.count") return HudResolvedValue::number(HudSourceValueType::Count, static_cast<float>(manager.availableSceneCount));
		return HudResolvedValue::text("[EXP " + std::to_string(position) + "/" + std::to_string(manager.availableSceneCount) + "]");
	}
	if (sourceId.rfind("scene.mode.", 0) == 0 || sourceId == "control.scene.next_mode.available") {
		const auto staticType = HudSourceResolver::staticValueTypeOf(sourceId);
		const SceneModeStatus* mode = scene.mode ? &(*scene.mode) : nullptr;
		const bool valid = mode && !mode->modeId.empty() && mode->count >= 1 && mode->index >= 0 && mode->index < mode->count;
		if (!valid) return HudResolvedValue::missing(*staticType, HudDataClass::Literal); // no mode model -> hidden
		if (sourceId == "control.scene.next_mode.available") {
			// Modes exist: ENABLED only when the scene advertises NextMode and
			// has somewhere to go; otherwise DISABLED (visible, refuses).
			const bool advertised = std::any_of(frame.capabilities.commands.begin(), frame.capabilities.commands.end(),
				[](const SceneCommandDescriptor& d) { return d.command == SceneCommand::NextMode; });
			return HudResolvedValue::boolean(advertised && mode->count >= 2);
		}
		if (sourceId == "scene.mode.id") return HudResolvedValue::identifier(mode->modeId);
		if (sourceId == "scene.mode.index") return HudResolvedValue::number(HudSourceValueType::Count, static_cast<float>(mode->index + 1));
		if (sourceId == "scene.mode.count") return HudResolvedValue::number(HudSourceValueType::Count, static_cast<float>(mode->count));
		if (sourceId == "scene.mode.position") {
			return HudResolvedValue::text(std::to_string(mode->index + 1) + "/" + std::to_string(mode->count));
		}
		// scene.mode.name: curated vocabulary text for the stable ID when the
		// vocabulary knows it (same order as media.title), else the scene's
		// own display name, else the ID itself.
		if (vocabulary_ && vocabulary_->resolvedThroughVocabulary(scene.sceneId, mode->modeId)) {
			return HudResolvedValue::text(vocabulary_->resolve(scene.sceneId, mode->modeId));
		}
		return HudResolvedValue::text(!mode->displayName.empty() ? mode->displayName : mode->modeId);
	}

	return std::nullopt;
}

// Architecture-Closure Session (DEC-015/DEC-016) — the canonical production
// effect-activity binding. `frame.effects` (std::optional<
// videoeffects::EffectActivityStatus>) is authoritative whenever present:
//   - std::nullopt            -> "no authoritative snapshot available this
//                                 frame" (NOT "zero effects" — every
//                                 effects.* slot resolves MISSING, per
//                                 HudFrameData.h's own header comment).
//   - present, slots.empty()  -> "present-empty": a fully valid, common
//                                 state (EffectActivityStatus.h's own
//                                 comment: "health==Ready with EMPTY slots
//                                 is a fully valid, common state"), never
//                                 downgraded to Failed/Degraded on that
//                                 basis alone.
//   - present, slots non-empty -> "present-active": canonical IDs/display
//                                 data via the shared, deterministic
//                                 resolveDominantEffectIds() — never this
//                                 file's own tie-breaker, never vector
//                                 order (see that function's own
//                                 "Dominance-resolution rules" comment).
std::optional<HudResolvedValue> HudRealFrameResolver::resolveEffects(const std::string& sourceId, const HudFrameData& frame) const {
	using videoeffects::EffectActivityStatus;
	using videoeffects::resolveDominantEffectIds;

	if (frame.effects) {
		const EffectActivityStatus& status = *frame.effects;

		// Final Narrow Closure Patch — effects.active and effects.dominant
		// are now DELIBERATELY independent computations, per Task 1/Task 2:
		// effects.active is the complete active set (allActiveEffectIds(),
		// no dominance filtering at all); effects.dominant alone uses the
		// canonical dominance resolver below (default DominanceConfig —
		// maxLabels=2, minProminenceToShow=0.05, annotateTransitioning=true
		// — this file does not override any of its fields). A widget MAY
		// still visually cap how many chips it draws (EffectChipsWidget's
		// own row-wrapping/space-limit logic) — that is presentation, not
		// this semantic value.
		if (sourceId == "effects.active") {
			return HudResolvedValue::list(allActiveEffectIds(status)); // present, possibly empty — present-empty is not missing
		}

		auto dominant = resolveDominantEffectIds(status);
		if (sourceId == "effects.dominant") {
			if (dominant.empty()) return HudResolvedValue::missing(HudSourceValueType::Identifier, HudDataClass::Literal);
			return HudResolvedValue::identifier(dominant.front().effectId);
		}
		if (sourceId == "effects.transition.progress") {
			// Only present when the dominant group is actually
			// transitioning — a steady-state dominant effect (transitioning
			// == false, transitionProgress01 defaulted to 1.0f) has no
			// meaningful "in-progress" value to show, so this resolves
			// missing rather than a misleading fixed 1.0.
			if (dominant.empty() || !dominant.front().transitioning) {
				return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
			}
			return HudResolvedValue::number(HudSourceValueType::Ratio, dominant.front().transitionProgress01, HudDataClass::Normalized);
		}
		if (sourceId == "effects.intensity") {
			// DEC-016, verbatim: "`prominence` is a dominance-ranking
			// value and is not `effects.intensity`; `effects.intensity`
			// may remain absent in v1." This stays missing regardless of
			// EffectActivityStatus.h's own inline comment suggesting
			// `prominence` as an approximation for this slot — that
			// comment predates DEC-016 and is superseded by it; see this
			// session's closure review, "Effect binding deviations," for
			// the discrepancy. prominence is never read here.
			return HudResolvedValue::missing(HudSourceValueType::Ratio, HudDataClass::Normalized);
		}
		if (sourceId == "effects.health") {
			// Direct from the frozen enum — never inferred from slot
			// count (EffectActivityStatus.h's own comment: a caller "must
			// never infer Failed/Degraded merely because slots is empty").
			return HudResolvedValue::identifier(effectHealthId(status.health));
		}
	}

	// No authoritative snapshot this frame. Every effects.* slot resolves
	// missing EXCEPT effects.active, which may optionally fall back to
	// the compatibility field — gated behind an explicit, off-by-default
	// flag (see this method's declaration comment) so production code
	// never silently substitutes compatibility data for an honestly-
	// missing authoritative snapshot; only an explicitly-opted-in
	// tooling/fixture caller (e.g. one deliberately-labeled Validation
	// Studio scenario) sees this path exercised at all.
	if (sourceId == "effects.active" && compatibilityFallbackEnabled_) {
		return HudResolvedValue::list(toIdentifierList(frame.scene.activeEffects));
	}
	auto staticType = HudSourceResolver::staticValueTypeOf(sourceId);
	return HudResolvedValue::missing(staticType ? *staticType : HudSourceValueType::Identifier, HudDataClass::Literal);
}

std::optional<HudResolvedValue> HudRealFrameResolver::resolveSceneMetric(const std::string& sourceId, const HudFrameData& frame) const {
	if (!frame.scene.semantic) {
		return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
	}
	for (const auto& metric : frame.scene.semantic->metrics) {
		if (metric.metricId != sourceId) continue;
		HudSourceValueType valueType = fromMetricValueType(metric.valueType);
		if (valueType == HudSourceValueType::Identifier) {
			if (!metric.valueId) return HudResolvedValue::missing(HudSourceValueType::Identifier, metric.dataClass);
			return HudResolvedValue::identifier(*metric.valueId, metric.dataClass);
		}
		// A Ratio metric may carry its 0..1 reading in `normalizedValue` instead of `value` (Blob's
		// occupied_area does); both are the same published reading, so fall back to it. Never for
		// other value types, and never invented: absent in both forms stays missing.
		std::optional<float> reading = metric.value;
		if (!reading && valueType == HudSourceValueType::Ratio) reading = metric.normalizedValue;
		if (!reading) return HudResolvedValue::missing(valueType, metric.dataClass);
		return HudResolvedValue::number(valueType, *reading, metric.dataClass);
	}
	return HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
}

} // namespace hudpresent
