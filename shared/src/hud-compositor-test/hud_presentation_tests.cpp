// Standalone, dependency-free tests for the HUD presentation-model
// foundation (shared/src/hud-compositor/). Deliberately does NOT link any
// part of openFrameworks — every header this file includes is itself
// OF-independent (see HudDataTypes.h's header comment). Follows the exact
// convention already established by
// sketches/temporal-fields/test/tf_timeline_tests.cpp: a bare `c++
// -std=c++17` compile, hand-rolled assertions, one plain main(), build via
// Makefile.tests in this directory.
//
// Lives in shared/src/hud-compositor-test/ — a SIBLING of
// shared/src/hud-compositor/, not a subdirectory of it. openFrameworks'
// Makefile system recursively sweeps every subdirectory under a
// PROJECT_EXTERNAL_SOURCE_PATHS entry into an app's build (see
// shared/src/hud/README.md); a test/ subdirectory nested inside
// hud-compositor/ would get swept into any sketch that points at
// hud-compositor/ (e.g. the hud_validation_studio app) and collide with
// its own main() at link time — the exact failure tf_timeline_tests.cpp's
// own header comment already documents happening once before in this
// repo. Kept as a sibling instead, matching that precedent.
//
// All time advancement is via explicit sample(t)/update(dt) calls with
// fixed values — never wall-clock sleeps — so results are fully
// deterministic.

#include <algorithm>
#include <cmath>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../hud-compositor/FakeHudSemanticTypes.h"
#include "../hud-compositor/HudClockFormat.h"
#include "../hud-compositor/HudDataTypes.h"
#include "../hud-compositor/HudFormattingService.h"
#include "../hud-compositor/HudHistoryStore.h"
#include "../hud-compositor/HudMissingDataController.h"
#include "../hud-compositor/HudPresentationProfile.h"
#include "../hud-compositor/HudPresentationTypes.h"
#include "../hud-compositor/HudProfileCompiler.h"
#include "../hud-compositor/HudRegionCatalog.h"
#include "../hud-compositor/HudSourceResolver.h"
#include "../hud-compositor/HudVocabularyResolver.h"
#include "../hud-compositor/HudWidgetContract.h"
#include "../hud-compositor/HudWidgetTypes.h"
#include "../hud-compositor/widgets/HudTextMetricsCache.h"
#include "../hud-compositor/fake/FakeHudScenarioBase.h"
#include "../hud-compositor/fake/FakeHudScenarioRegistry.h"

using namespace hudpresent;

namespace {

int g_total = 0;
int g_failures = 0;

void reportFailure(const char* file, int line, const std::string& expr) {
	g_failures++;
	std::cerr << "FAIL " << file << ":" << line << ": " << expr << "\n";
}

} // namespace

#define HUD_CHECK(cond) \
	do { \
		g_total++; \
		if (!(cond)) reportFailure(__FILE__, __LINE__, #cond); \
	} while (0)

#define HUD_CHECK_NEAR(a, b, eps) \
	do { \
		g_total++; \
		double _a = static_cast<double>(a); \
		double _b = static_cast<double>(b); \
		if (std::abs(_a - _b) > (eps)) { \
			std::ostringstream _oss; \
			_oss << #a << " (" << _a << ") != " << #b << " (" << _b << ") within " << (eps); \
			reportFailure(__FILE__, __LINE__, _oss.str()); \
		} \
	} while (0)

#define HUD_CHECK_EQ_STR(a, b) \
	do { \
		g_total++; \
		std::string _a = (a); \
		std::string _b = (b); \
		if (_a != _b) { \
			std::ostringstream _oss; \
			_oss << #a << " (\"" << _a << "\") != " << #b << " (\"" << _b << "\")"; \
			reportFailure(__FILE__, __LINE__, _oss.str()); \
		} \
	} while (0)

namespace {

// ---------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------

FakeHudFrameData makeMinimalFrame() {
	FakeHudFrameData f;
	f.scene.sceneId = "blob-region-prototype";
	f.scene.displayTitleId = "scene.blob-region-prototype.title";
	SceneSemanticData semantic;
	semantic.state.primaryStateId = "scene.blob.state.analyzing";
	semantic.timing.activeSeconds = 12.5f;
	semantic.timing.generation = 3;
	f.scene.semantic = semantic;
	return f;
}

HudSlotBinding makeSimpleBinding(std::string id, std::string region, HudWidgetType type) {
	HudSlotBinding b;
	b.bindingId = std::move(id);
	b.regionId = std::move(region);
	b.widgetType = type;
	return b;
}

// ---------------------------------------------------------------------
// "missing versus zero"
// ---------------------------------------------------------------------
void test_missing_vs_zero() {
	HudSourceResolver resolver;

	FakeHudFrameData zeroFrame = makeMinimalFrame();
	zeroFrame.scene.semantic->activity.overall = 0.0f; // present, exactly zero

	FakeHudFrameData missingFrame = makeMinimalFrame();
	// activity.overall left as std::nullopt (default)

	auto zeroResult = resolver.resolve("scene.activity.overall", zeroFrame);
	auto missingResult = resolver.resolve("scene.activity.overall", missingFrame);

	HUD_CHECK(zeroResult.has_value());
	HUD_CHECK(zeroResult->present == true);
	HUD_CHECK_NEAR(zeroResult->numberValue, 0.0f, 1e-6);

	HUD_CHECK(missingResult.has_value()); // known source, just unpopulated
	HUD_CHECK(missingResult->present == false);
}

// ---------------------------------------------------------------------
// "missing versus empty list"
//
// Engineering Session 2 reconciliation finding: the real contract has no
// separate, optional "effects snapshot" a scene can omit entirely —
// SceneHudStatus::activeEffects is a plain, always-present
// std::vector<string> (confirmed: shared/src/scene/SceneContract.h; no
// HudFrameData.effects field exists at all — see
// HudSourceResolver.cpp's canonicalTable() comment). So "effects.active"
// itself can never be "missing" the way, say, "scene.state.primary" can
// (whose whole containing `semantic` payload IS optional) — it is always
// present, and its only two states are "present, empty" and "present,
// populated." This test now verifies exactly that: emptiness is
// preserved as a real, distinct, non-missing state, and — the part that
// actually exercises the "missing" side of the distinction — that
// activeEffectIds stays present-and-resolvable even when the surrounding
// `scene.semantic` payload is entirely absent (Loading-shaped frame),
// since activeEffects structurally lives OUTSIDE `semantic`.
// ---------------------------------------------------------------------
void test_missing_vs_empty_list() {
	HudSourceResolver resolver;

	FakeHudFrameData emptyListFrame = makeMinimalFrame();
	// activeEffectIds left as its default-constructed empty vector.

	auto emptyResult = resolver.resolve("effects.active", emptyListFrame);
	HUD_CHECK(emptyResult.has_value());
	HUD_CHECK(emptyResult->present == true);
	HUD_CHECK(emptyResult->listValue.empty());
	HUD_CHECK(emptyResult->isEmptyList());

	FakeHudFrameData noSemanticFrame = makeMinimalFrame();
	noSemanticFrame.scene.semantic = std::nullopt; // Loading-shaped: no semantic payload at all
	auto stillResolvable = resolver.resolve("effects.active", noSemanticFrame);
	HUD_CHECK(stillResolvable.has_value());
	HUD_CHECK(stillResolvable->present == true); // activeEffects is NOT inside `semantic` — unaffected by its absence
	HUD_CHECK(stillResolvable->isEmptyList());

	FakeHudFrameData populatedFrame = makeMinimalFrame();
	populatedFrame.scene.activeEffectIds = {"Edge Glow"};
	auto populatedResult = resolver.resolve("effects.active", populatedFrame);
	HUD_CHECK(populatedResult.has_value());
	HUD_CHECK(populatedResult->present == true);
	HUD_CHECK(!populatedResult->isEmptyList());

	// A genuinely "missing" (not just empty) value still exists elsewhere
	// in this same frame — scene.state.primary, whose containing
	// `semantic` payload IS optional — preserving the missing-vs-empty
	// distinction as a real, tested behavior in this domain, just not via
	// effects.active specifically anymore.
	auto missingState = resolver.resolve("scene.state.primary", noSemanticFrame);
	HUD_CHECK(missingState.has_value());
	HUD_CHECK(missingState->present == false);
}

// ---------------------------------------------------------------------
// "source lookup"
// ---------------------------------------------------------------------
void test_source_lookup() {
	HudSourceResolver resolver;
	FakeHudFrameData frame = makeMinimalFrame();
	frame.runtime.fps = 29.5f;
	frame.controls.reseed = true;
	frame.controls.sceneNext = false;

	auto scene = resolver.resolve("scene.id", frame);
	HUD_CHECK(scene && scene->present && scene->textValue == "blob-region-prototype");

	auto fps = resolver.resolve("runtime.fps", frame);
	HUD_CHECK(fps && fps->present);
	HUD_CHECK_NEAR(fps->numberValue, 29.5f, 1e-6);

	auto reseed = resolver.resolve("control.scene.reseed.available", frame);
	HUD_CHECK(reseed && reseed->present && reseed->boolValue == true);

	auto sceneNext = resolver.resolve("control.scene.next.available", frame);
	HUD_CHECK(sceneNext && sceneNext->present && sceneNext->boolValue == false);

	// Every documented canonical ID must at least resolve to *something*
	// (present or missing, never nullopt) against a default-constructed
	// frame — a cheap exhaustiveness check against the task's own list.
	FakeHudFrameData blank;
	for (const auto& id : HudSourceResolver::allCanonicalSourceIds()) {
		auto v = resolver.resolve(id, blank);
		HUD_CHECK(v.has_value());
	}
}

// ---------------------------------------------------------------------
// "metric lookup"
// ---------------------------------------------------------------------
void test_metric_lookup() {
	HudSourceResolver resolver;
	FakeHudFrameData frame = makeMinimalFrame();

	SceneMetric m;
	m.metricId = "scene.blob.metric.region_count";
	m.valueType = HudMetricValueType::Count;
	m.dataClass = HudDataClass::Literal;
	m.value = 7.0f;
	frame.scene.semantic->metrics.push_back(m);

	auto found = resolver.resolve("scene.blob.metric.region_count", frame);
	HUD_CHECK(found && found->present);
	HUD_CHECK_NEAR(found->numberValue, 7.0f, 1e-6);

	// Metric-shaped but not present in this snapshot: "missing", not "unknown".
	auto notPresentButShaped = resolver.resolve("scene.blob.metric.fragment_count", frame);
	HUD_CHECK(notPresentButShaped.has_value());
	HUD_CHECK(notPresentButShaped->present == false);

	HUD_CHECK(HudSourceResolver::looksLikeSceneMetricId("scene.blob.metric.region_count"));
	HUD_CHECK(!HudSourceResolver::looksLikeSceneMetricId("scene.activity.overall"));
}

// ---------------------------------------------------------------------
// "unknown source"
// ---------------------------------------------------------------------
void test_unknown_source() {
	HudSourceResolver resolver;
	FakeHudFrameData frame = makeMinimalFrame();

	auto result = resolver.resolve("scene.activity.bogus_signal", frame); // not canonical, not metric-shaped
	HUD_CHECK(!result.has_value());

	HUD_CHECK(!HudSourceResolver::isKnownCanonicalSource("scene.activity.bogus_signal"));
	HUD_CHECK(!HudSourceResolver::staticValueTypeOf("scene.activity.bogus_signal").has_value());
}

// ---------------------------------------------------------------------
// "widget/source type compatibility"
// ---------------------------------------------------------------------
void test_widget_source_type_compatibility() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);

	// ProgressBar's "value" role requires Ratio; scene.state.primary is
	// Identifier — a deliberate mismatch.
	auto b = makeSimpleBinding("test.mismatch", "universal.activity", HudWidgetType::ProgressBar);
	b.addSource({"value", "scene.state.primary", true});

	auto compiled = compiler.compileBindings("blob-region-prototype", {b});
	HUD_CHECK(compiled.hasErrors());
	HUD_CHECK(!compiled.bindings.empty() && compiled.bindings.front().valid == false);

	bool foundMismatch = false;
	for (const auto& issue : compiled.issues) {
		if (issue.kind == HudProfileIssueKind::SourceValueTypeMismatch) foundMismatch = true;
	}
	HUD_CHECK(foundMismatch);
}

// ---------------------------------------------------------------------
// "unknown region"
// ---------------------------------------------------------------------
void test_unknown_region() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);

	auto b = makeSimpleBinding("test.unknown_region", "no.such.region", HudWidgetType::Label);
	b.labelVocabularyId = "control.scene.reseed.label"; // give Label a valid caption so this is the ONLY error

	auto compiled = compiler.compileBindings("blob-region-prototype", {b});
	HUD_CHECK(compiled.hasErrors());
	HUD_CHECK(compiled.bindings.front().valid == false);

	bool foundUnknownRegion = false;
	for (const auto& issue : compiled.issues) {
		if (issue.kind == HudProfileIssueKind::UnknownRegion) foundUnknownRegion = true;
	}
	HUD_CHECK(foundUnknownRegion);
}

// ---------------------------------------------------------------------
// "invalid widget for region"
// ---------------------------------------------------------------------
void test_invalid_widget_for_region() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);

	// controls.scene_previous only accepts Label/BindingPlaceholder.
	auto b = makeSimpleBinding("test.bad_widget", "controls.scene_previous", HudWidgetType::Sparkline);
	b.addSource({"value", "scene.activity.overall", true});

	auto compiled = compiler.compileBindings("blob-region-prototype", {b});
	HUD_CHECK(compiled.hasErrors());
	bool foundNotAllowed = false;
	for (const auto& issue : compiled.issues) {
		if (issue.kind == HudProfileIssueKind::WidgetNotAllowedInRegion) foundNotAllowed = true;
	}
	HUD_CHECK(foundNotAllowed);
}

// ---------------------------------------------------------------------
// "required source role missing"
// ---------------------------------------------------------------------
void test_required_source_role_missing() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);

	// NumericValue requires role "value" — deliberately not bound.
	auto b = makeSimpleBinding("test.missing_role", "universal.timing", HudWidgetType::NumericValue);

	auto compiled = compiler.compileBindings("blob-region-prototype", {b});
	HUD_CHECK(compiled.hasErrors());
	bool foundMissingRole = false;
	for (const auto& issue : compiled.issues) {
		if (issue.kind == HudProfileIssueKind::RequiredSourceRoleMissing) foundMissingRole = true;
	}
	HUD_CHECK(foundMissingRole);
}

// ---------------------------------------------------------------------
// "flexible-region occupancy conflict"
// ---------------------------------------------------------------------
void test_flexible_region_occupancy_conflict() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);

	// flexible.primary now hosts five System Performance bindings (Orbit Console v0.1
	// reallocation); flexible.secondary_a is a maxBindings = 1 flexible region.
	auto first = makeSimpleBinding("test.occ_first", "flexible.secondary_a", HudWidgetType::AmbientField);
	auto second = makeSimpleBinding("test.occ_second", "flexible.secondary_a", HudWidgetType::AmbientField);

	auto compiled = compiler.compileBindings("blob-region-prototype", {first, second});
	HUD_CHECK(compiled.hasErrors());
	HUD_CHECK(compiled.bindings.size() == 2);
	HUD_CHECK(compiled.bindings[0].valid == true);  // first claimant keeps the region
	HUD_CHECK(compiled.bindings[1].valid == false); // second is the conflict

	bool foundConflict = false;
	for (const auto& issue : compiled.issues) {
		if (issue.kind == HudProfileIssueKind::FlexibleRegionOccupancyConflict) foundConflict = true;
	}
	HUD_CHECK(foundConflict);
}

// ---------------------------------------------------------------------
// "invalid flexible bindings must not remove universal HUD content"
// (bonus, directly tied to the occupancy/unknown-scene tests above)
// ---------------------------------------------------------------------
void test_invalid_flexible_does_not_remove_universal() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudPresentationProfileRegistry registry;
	HudProfileCompiler compiler(regions, vocab);

	auto validCompiled = compiler.compile("blob-region-prototype", registry);
	auto unknownSceneCompiled = compiler.compile("totally-unrecognized-scene-id", registry);

	size_t universalPlusOverlayCount =
		registry.universalProfile().bindings.size() +
		registry.overlayHealthProfile().bindings.size() +
		registry.overlayTransitionProfile().bindings.size();

	HUD_CHECK(!unknownSceneCompiled.hasErrors());
	HUD_CHECK(unknownSceneCompiled.bindings.size() == universalPlusOverlayCount);
	// Has flexible content too. Blob's scene-primary binding supersedes one universal binding, so the
	// count alone no longer proves it; check the scene binding is present.
	bool hasSceneBinding = false;
	for (const auto& cb : validCompiled.bindings) hasSceneBinding = hasSceneBinding || cb.binding.bindingId == "blob.primary.field";
	HUD_CHECK(hasSceneBinding);
}

// ---------------------------------------------------------------------
// "vocabulary fallback"
// ---------------------------------------------------------------------
void test_vocabulary_fallback() {
	HudVocabularyResolver vocab;

	// Deliberately unregistered key.
	HUD_CHECK_EQ_STR(vocab.resolve("", "totally.unregistered.key"), "totally.unregistered.key");
	HUD_CHECK(!vocab.resolvedThroughVocabulary("", "totally.unregistered.key"));

	// A real, in-use key deliberately left out of the canonical table
	// (see HudVocabularyResolver.cpp's comment) — the fake Contour
	// scenario's "reforming" state.
	HUD_CHECK_EQ_STR(vocab.resolve("contour-portrait", "scene.contour.state.reforming"), "scene.contour.state.reforming");
	HUD_CHECK(!vocab.resolvedThroughVocabulary("contour-portrait", "scene.contour.state.reforming"));

	// A registered key resolves through vocabulary, not to itself.
	HUD_CHECK_EQ_STR(vocab.resolve("", "ready"), "READY");
	HUD_CHECK(vocab.resolvedThroughVocabulary("", "ready"));
}

// ---------------------------------------------------------------------
// "scene override"
// ---------------------------------------------------------------------
void test_scene_override() {
	HudVocabularyResolver vocab;

	// Canonical default, no override.
	HUD_CHECK_EQ_STR(vocab.resolve("temporal-fields", "control.scene.reseed.label"), "RESEED");

	// Blob has a scene override registered in HudVocabularyResolver's
	// constructor — must win over canonical.
	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "control.scene.reseed.label"), "GENERATE VARIANT");

	// Scene override must also win over a selected pack that ALSO
	// defines this key (resolution order: scene override highest).
	vocab.selectPack("alt-pack");
	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "control.scene.reseed.label"), "GENERATE VARIANT");
	// A scene with no override falls through to the pack instead.
	HUD_CHECK_EQ_STR(vocab.resolve("temporal-fields", "control.scene.reseed.label"), "RECONFIGURE");
	vocab.selectPack("");
}

// ---------------------------------------------------------------------
// "temporal pattern vocabulary" — HUD Temporal pattern-vocabulary
// completion task. Covers the complete production TFPatternType
// inventory (sketches/temporal-fields/src/TFPatternType.h), each ID
// exactly as sketches/experience_runtime/src/TemporalProductionScene.cpp's
// patternSemanticId() emits it (bare key, unprefixed — see
// HudVocabularyResolver.cpp's own comment on this section).
// ---------------------------------------------------------------------
void test_temporal_pattern_vocabulary() {
	HudVocabularyResolver vocab;

	const std::vector<std::pair<std::string, std::string>> patterns = {
		{"bsp", "BSP FIELD"},
		{"blob_grid", "BLOB GRID"},
		{"bands", "BANDS"},
		{"column_grid", "COLUMN GRID"},
		{"telescoping_frames", "TELESCOPING FRAMES"},
		{"particle_field", "PARTICLE FIELD"},
		{"ecological_succession", "ECOLOGICAL SUCCESSION"},
		{"network_growth", "NETWORK GROWTH"},
		{"temporal_tides", "TEMPORAL TIDES"},
	};
	for (const auto& [id, expected] : patterns) {
		HUD_CHECK_EQ_STR(vocab.resolve("temporal-fields", id), expected);
		HUD_CHECK(vocab.resolvedThroughVocabulary("temporal-fields", id));
	}

	// Longest label fits the canonical 1280x720 flexible.primary bounds —
	// same catalog/canvas-size convention
	// test_region_bounds_within_canvas_and_no_same_role_overlap() already
	// uses. scene.temporal.metric.pattern is not currently bound to any
	// widget by buildTemporalProfile() (HudPresentationProfile.cpp), so
	// there is no existing Validation Studio scenario exercising this
	// specific label on-screen; this reuses the already-linked
	// HudTextMetricsCache/HudRegionCatalog directly rather than standing up
	// a new harness, per this task's instruction not to create one solely
	// for this check.
	{
		constexpr float kCanvasW = 1280.0f;
		HudTextMetricsCache metrics;
		HudRegionCatalog catalog;
		const auto* flexiblePrimary = catalog.find("flexible.primary");
		HUD_CHECK(flexiblePrimary != nullptr);
		if (flexiblePrimary) {
			float budgetPx = flexiblePrimary->bounds.width * kCanvasW;
			std::string longest = "ECOLOGICAL SUCCESSION"; // longest of the 9 labels above
			for (const auto& [id, expected] : patterns) {
				HUD_CHECK(metrics.widthOf(expected) <= metrics.widthOf(longest) + 1e-4f);
			}
			HUD_CHECK(metrics.widthOf(longest) <= budgetPx);
		}
	}

	// Unknown Temporal pattern ID: the accepted fallback chain (scene
	// override -> selected pack -> canonical default -> stable ID) must
	// still return the ID itself, unresolved through vocabulary — same
	// behavior test_vocabulary_fallback() already proves generically,
	// exercised here specifically against a Temporal pattern-shaped key so
	// a future accidental narrowing of the fallback to only certain key
	// shapes would be caught.
	HUD_CHECK_EQ_STR(vocab.resolve("temporal-fields", "unknown_future_pattern"), "unknown_future_pattern");
	HUD_CHECK(!vocab.resolvedThroughVocabulary("temporal-fields", "unknown_future_pattern"));
}

// ---------------------------------------------------------------------
// "blob vocabulary non-regression" — proves this task's Temporal-only
// vocabulary addition left Blob's resolved output unchanged: title,
// primary-state labels, and flexible metric/card label.
// ---------------------------------------------------------------------
void test_blob_vocabulary_unchanged() {
	HudVocabularyResolver vocab;

	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob-region-prototype.title"), "REGION FIELD STUDY");

	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob.state.analyzing"), "ANALYZING");
	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob.state.fragmenting"), "FRAGMENTING");
	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob.state.stable"), "STABLE");
	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob.state.degraded"), "SIGNAL DEGRADED");

	HUD_CHECK_EQ_STR(vocab.resolve("blob-region-prototype", "scene.blob.card.label"), "REGION FIELD");
}

// ---------------------------------------------------------------------
// "missing-data policy"
// ---------------------------------------------------------------------
void test_missing_data_policy() {
	HudMissingDataController controller;

	HudCompiledBinding hideBinding;
	hideBinding.binding.widgetType = HudWidgetType::EffectChips;
	hideBinding.binding.missingPolicy = HudMissingPolicy::Hide;

	auto missing = HudResolvedValue::missing(HudSourceValueType::IdentifierList, HudDataClass::Literal);

	// Hide: missing -> shouldRender=false.
	{
		auto outcome = controller.decide(hideBinding, missing, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcome.shouldRender == false);
	}

	// Placeholder: missing -> shouldRender=true, an Ambient-classed stand-in.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::Placeholder;
		auto outcome = controller.decide(b, missing, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcome.shouldRender == true);
		HUD_CHECK(outcome.valueToShow.dataClass == HudDataClass::Ambient);
	}

	// RetainLastValid: missing + no lastValid -> hidden; missing + lastValid -> shown.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::RetainLastValid;
		auto outcomeNoLast = controller.decide(b, missing, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcomeNoLast.shouldRender == false);

		auto lastValid = HudResolvedValue::list(HudIdentifierList{}, HudDataClass::Literal);
		auto outcomeWithLast = controller.decide(b, missing, lastValid, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcomeWithLast.shouldRender == true);
		HUD_CHECK(outcomeWithLast.dimmed == false);
	}

	// DimLastValid: same as above but always dimmed.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::DimLastValid;
		auto lastValid = HudResolvedValue::list(HudIdentifierList{}, HudDataClass::Literal);
		auto outcome = controller.decide(b, missing, lastValid, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcome.shouldRender == true);
		HUD_CHECK(outcome.dimmed == true);
	}

	// UseFallbackSource: missing + no fallback -> hidden; missing + fallback -> shown.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::UseFallbackSource;
		auto outcomeNoFallback = controller.decide(b, missing, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcomeNoFallback.shouldRender == false);

		auto fallback = HudResolvedValue::identifier("fallback-value");
		auto outcomeWithFallback = controller.decide(b, missing, std::nullopt, FakeSceneHealth::Ready, fallback);
		HUD_CHECK(outcomeWithFallback.shouldRender == true);
		HUD_CHECK_EQ_STR(outcomeWithFallback.valueToShow.textValue, "fallback-value");
	}

	// UseAmbientFallback: always renders via the ambient path.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::UseAmbientFallback;
		auto outcome = controller.decide(b, missing, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcome.shouldRender == true);
		HUD_CHECK(outcome.useAmbientFallback == true);
	}

	// Unknown source (std::nullopt from the resolver) is always hidden,
	// regardless of policy.
	{
		HudCompiledBinding b = hideBinding;
		b.binding.missingPolicy = HudMissingPolicy::Placeholder;
		auto outcome = controller.decide(b, std::nullopt, std::nullopt, FakeSceneHealth::Ready, std::nullopt);
		HUD_CHECK(outcome.shouldRender == false);
	}

	// Failure suppresses live Sparkline traces regardless of policy.
	{
		HudCompiledBinding b;
		b.binding.widgetType = HudWidgetType::Sparkline;
		b.binding.missingPolicy = HudMissingPolicy::RetainLastValid;
		auto present = HudResolvedValue::number(HudSourceValueType::Ratio, 0.5f, HudDataClass::Normalized);
		auto outcome = controller.decide(b, present, std::nullopt, FakeSceneHealth::Failed, std::nullopt);
		HUD_CHECK(outcome.shouldRender == false);
	}

	// Loading dims an otherwise-present value.
	{
		HudCompiledBinding b;
		b.binding.widgetType = HudWidgetType::NumericValue;
		b.binding.missingPolicy = HudMissingPolicy::Hide;
		auto present = HudResolvedValue::number(HudSourceValueType::Scalar, 3.0f, HudDataClass::Literal);
		auto outcome = controller.decide(b, present, std::nullopt, FakeSceneHealth::Loading, std::nullopt);
		HUD_CHECK(outcome.shouldRender == true);
		HUD_CHECK(outcome.dimmed == true);
	}

	// Region-level ambient fallback: only when EVERY binding in the region failed.
	{
		HudMissingDataController::Outcome allHidden;
		allHidden.shouldRender = false;
		HudMissingDataController::Outcome oneShown;
		oneShown.shouldRender = true;

		HUD_CHECK(HudMissingDataController::regionNeedsAmbientFallback({allHidden, allHidden}) == true);
		HUD_CHECK(HudMissingDataController::regionNeedsAmbientFallback({allHidden, oneShown}) == false);
		HUD_CHECK(HudMissingDataController::regionNeedsAmbientFallback({}) == false); // unbound region, not this domain's concern
	}
}

// ---------------------------------------------------------------------
// "history sample cadence"
// ---------------------------------------------------------------------
void test_history_sample_cadence() {
	HudHistoryStore store;
	HUD_CHECK(store.track("scene.activity.overall", HudHistoryRequest{16, 2.0f})); // 2 Hz -> 0.5s interval

	// 1.0 simulated second at dt=0.1 -> exactly 2 samples should land
	// (at accumSeconds crossing 0.5 and 1.0).
	for (int i = 0; i < 10; ++i) {
		store.update(0.1f);
		store.pushSample("scene.activity.overall", 0.5f);
	}

	auto samples = store.samplesOldestToNewest("scene.activity.overall");
	HUD_CHECK(samples.size() == 2);

	// A second track() call for an already-tracked source is a no-op
	// (returns false), and capacity is respected.
	HUD_CHECK(store.track("scene.activity.overall", HudHistoryRequest{16, 2.0f}) == false);
	HUD_CHECK(store.trackedSignalCount() == 1);

	// Fill kMaxTrackedSignals to confirm capacity is actually enforced
	// (fixed-size, no growth).
	HudHistoryStore capStore;
	for (size_t i = 0; i < HudHistoryStore::kMaxTrackedSignals; ++i) {
		HUD_CHECK(capStore.track("signal_" + std::to_string(i), HudHistoryRequest{8, 4.0f}));
	}
	HUD_CHECK(capStore.track("one_too_many", HudHistoryRequest{8, 4.0f}) == false);
	HUD_CHECK(capStore.trackedSignalCount() == HudHistoryStore::kMaxTrackedSignals);
}

// ---------------------------------------------------------------------
// "history reset on scene epoch"
// ---------------------------------------------------------------------
void test_history_reset_on_scene_epoch() {
	HudHistoryStore store;
	store.track("scene.activity.motion", HudHistoryRequest{8, 10.0f}); // 0.1s interval
	for (int i = 0; i < 5; ++i) {
		store.update(0.1f);
		store.pushSample("scene.activity.motion", 0.25f * static_cast<float>(i));
	}
	HUD_CHECK(store.stats("scene.activity.motion").hasData == true);

	store.resetForSceneEpoch(42);
	HUD_CHECK(store.currentEpoch() == 42);
	HUD_CHECK(store.isTracked("scene.activity.motion") == true); // still tracked, just cleared
	HUD_CHECK(store.stats("scene.activity.motion").hasData == false);
	HUD_CHECK(store.samplesOldestToNewest("scene.activity.motion").empty());

	// Gap markers: pushing std::nullopt never inserts a fabricated zero.
	HudHistoryStore gapStore;
	gapStore.track("x", HudHistoryRequest{4, 10.0f});
	gapStore.update(1.0f);
	gapStore.pushSample("x", std::nullopt);
	auto gapSamples = gapStore.samplesOldestToNewest("x");
	HUD_CHECK(gapSamples.size() == 1);
	HUD_CHECK(gapSamples[0].gap == true);

	// Paused sampling freezes the trace entirely (no gap-fill either).
	HudHistoryStore pausedStore;
	pausedStore.track("y", HudHistoryRequest{4, 10.0f});
	pausedStore.pause("y", true);
	for (int i = 0; i < 5; ++i) {
		pausedStore.update(1.0f);
		pausedStore.pushSample("y", 1.0f);
	}
	HUD_CHECK(pausedStore.samplesOldestToNewest("y").empty());

	// Generation-change marker.
	HudHistoryStore eventStore;
	eventStore.track("z", HudHistoryRequest{4, 10.0f});
	eventStore.markGenerationChange("z");
	eventStore.update(1.0f);
	eventStore.pushSample("z", 5.0f);
	HUD_CHECK(eventStore.stats("z").eventPulse == true);
	eventStore.update(1.0f);
	eventStore.pushSample("z", 6.0f);
	HUD_CHECK(eventStore.stats("z").eventPulse == false); // only the marked write is flagged
}

// ---------------------------------------------------------------------
// "deterministic fake output"
// ---------------------------------------------------------------------
void test_deterministic_fake_output() {
	FakeHudScenarioRegistry registry;

	for (const auto& sceneId : registry.sceneIds()) {
		auto a = registry.create(sceneId);
		auto b = registry.create(sceneId);
		HUD_CHECK(a != nullptr);
		HUD_CHECK(b != nullptr);
		if (!a || !b) continue;

		a->reset(1234);
		b->reset(1234);

		for (float t : {0.0f, 3.7f, 12.25f, 40.1f, 55.999f}) {
			auto frameA = a->sample(t);
			auto frameB = b->sample(t);

			HUD_CHECK_EQ_STR(frameA.scene.sceneId, frameB.scene.sceneId);
			HUD_CHECK(frameA.scene.semantic.has_value() == frameB.scene.semantic.has_value());
			if (frameA.scene.semantic && frameB.scene.semantic) {
				HUD_CHECK_EQ_STR(frameA.scene.semantic->state.primaryStateId, frameB.scene.semantic->state.primaryStateId);
				HUD_CHECK(frameA.scene.semantic->metrics.size() == frameB.scene.semantic->metrics.size());
				HUD_CHECK_NEAR(frameA.scene.semantic->timing.activeSeconds, frameB.scene.semantic->timing.activeSeconds, 1e-6);
				if (frameA.scene.semantic->activity.overall && frameB.scene.semantic->activity.overall) {
					HUD_CHECK_NEAR(*frameA.scene.semantic->activity.overall, *frameB.scene.semantic->activity.overall, 1e-6);
				} else {
					HUD_CHECK(frameA.scene.semantic->activity.overall.has_value() == frameB.scene.semantic->activity.overall.has_value());
				}
			}
			if (frameA.runtime.fps && frameB.runtime.fps) {
				HUD_CHECK_NEAR(*frameA.runtime.fps, *frameB.runtime.fps, 1e-6);
			}
		}

		// A different seed must be able to produce a different result
		// somewhere in the Nominal window (sanity check that this isn't
		// trivially constant regardless of seed).
		auto c = registry.create(sceneId);
		c->reset(9999);
		auto frameNominalA = a->sample(1.0f);
		auto frameNominalC = c->sample(1.0f);
		bool anyDifference =
			(frameNominalA.scene.semantic && frameNominalC.scene.semantic &&
				frameNominalA.scene.semantic->activity.overall != frameNominalC.scene.semantic->activity.overall) ||
			(frameNominalA.scene.semantic && frameNominalC.scene.semantic &&
				frameNominalA.scene.semantic->state.primaryStateId != frameNominalC.scene.semantic->state.primaryStateId);
		HUD_CHECK(anyDifference);
	}

	// Every required case phase must be reachable and itself deterministic.
	auto blob = registry.create("blob-region-prototype");
	blob->reset(7);
	for (int i = 0; i < static_cast<int>(FakeCasePhase::kCount); ++i) {
		auto phase = static_cast<FakeCasePhase>(i);
		float t = FakeHudScenarioBase::elapsedSecondsForPhase(phase, 1.0f);
		HUD_CHECK(FakeHudScenarioBase::phaseForElapsed(t) == phase);

		auto frame1 = blob->sample(t);
		auto frame2 = blob->sample(t);
		HUD_CHECK(frame1.scene.semantic.has_value() == frame2.scene.semantic.has_value());
		if (frame1.scene.semantic && frame2.scene.semantic) {
			HUD_CHECK_EQ_STR(frame1.scene.semantic->state.primaryStateId, frame2.scene.semantic->state.primaryStateId);
		}
		HUD_CHECK(frame1.scene.health == frame2.scene.health);
	}

	// Spot-check a few of the required cases actually produce the
	// documented shape, not just "runs without crashing".
	auto quadrant = registry.create("quadrant-crosshair");
	quadrant->reset(3);

	auto loadingFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::Loading, 1.0f));
	HUD_CHECK(loadingFrame.scene.health == FakeSceneHealth::Loading);
	HUD_CHECK(!loadingFrame.media.has_value());
	HUD_CHECK(!loadingFrame.scene.semantic.has_value()); // Loading = no semantic payload at all

	auto failedFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::Failed, 1.0f));
	HUD_CHECK(failedFrame.scene.health == FakeSceneHealth::Failed);
	HUD_CHECK(failedFrame.scene.messageId.has_value());

	auto maxMetricFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::MaxMetricCount, 1.0f));
	HUD_CHECK(maxMetricFrame.scene.semantic.has_value());
	HUD_CHECK(maxMetricFrame.scene.semantic->metrics.size() == kMaxSceneMetrics);

	auto maxEffectFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::MaxEffectList, 1.0f));
	HUD_CHECK(maxEffectFrame.scene.activeEffectIds.size() == kMaxActiveEffectIds);

	auto emptyFlexFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::EmptyFlexible, 1.0f));
	HUD_CHECK(emptyFlexFrame.scene.semantic.has_value());
	HUD_CHECK(emptyFlexFrame.scene.semantic->metrics.empty());

	auto longStringsFrame = quadrant->sample(FakeHudScenarioBase::elapsedSecondsForPhase(FakeCasePhase::LongestStrings, 1.0f));
	HUD_CHECK(longStringsFrame.scene.displayTitleId.size() > 40);

	// registry.create() rejects an unrecognized scene ID cleanly.
	HUD_CHECK(registry.create("not-a-real-scene") == nullptr);
}

// ---------------------------------------------------------------------
// "no scene ID passed to widget implementations"
//
// The widget layer itself (shared/src/hud-compositor/widgets/) is
// openFrameworks-dependent and therefore not part of this dependency-free
// binary — this is enforced structurally there: IHudWidget's draw()/
// update() methods (HudWidgetBase.h) take no scene-identifying parameter
// at all, only a resolved HudBoundValue/HudResolvedValue. What IS
// verifiable here, in the dependency-free logic layer, is the other half
// of the guarantee: that scene ID is consumed at exactly one boundary
// (HudProfileCompiler::compile()'s sceneId parameter, which selects a
// profile and threads scene context through to vocabulary resolution)
// and never leaks into the compiled, scene-agnostic HudSlotBinding/
// HudCompiledBinding values a widget would actually receive.
// ---------------------------------------------------------------------
void test_no_scene_id_leaks_into_compiled_bindings() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudPresentationProfileRegistry registry;
	HudProfileCompiler compiler(regions, vocab);

	auto blobCompiled = compiler.compile("blob-region-prototype", registry);
	auto temporalCompiled = compiler.compile("temporal-fields", registry);

	// The universal bindings' bindingId/regionId/sourceId strings must be
	// byte-identical across scenes — nothing scene-specific leaked into
	// them during compilation (only resolvedLabelText, a vocabulary
	// OUTPUT, is allowed to differ per scene, and only via the compiler's
	// single sceneId parameter, never inside the binding shape itself).
	// A scene profile may declare (data-only) that it supersedes a universal binding; that binding
	// is then intentionally absent for that scene (checked in test_scene_primary_telemetry_supersedes_badge).
	const auto* temporalProfile = registry.flexibleProfileForScene("temporal-fields");
	for (const auto& universalBinding : registry.universalProfile().bindings) {
		if (temporalProfile && std::find(temporalProfile->supersedes.begin(), temporalProfile->supersedes.end(), universalBinding.bindingId) != temporalProfile->supersedes.end()) continue;
		auto findIn = [&](const HudCompiledProfile& profile) -> const HudCompiledBinding* {
			for (const auto& cb : profile.bindings) {
				if (cb.binding.bindingId == universalBinding.bindingId) return &cb;
			}
			return nullptr;
		};
		const auto* inBlob = findIn(blobCompiled);
		const auto* inTemporal = findIn(temporalCompiled);
		HUD_CHECK(inBlob != nullptr);
		HUD_CHECK(inTemporal != nullptr);
		if (inBlob && inTemporal) {
			HUD_CHECK_EQ_STR(inBlob->binding.regionId, inTemporal->binding.regionId);
			HUD_CHECK(inBlob->binding.sourceCount == inTemporal->binding.sourceCount);
			for (size_t i = 0; i < inBlob->binding.sourceCount; ++i) {
				HUD_CHECK_EQ_STR(inBlob->binding.sources[i].sourceId, inTemporal->binding.sources[i].sourceId);
			}
		}
	}
}

// ---------------------------------------------------------------------
// Formatting spot-checks (supports several of the above; not one of the
// task's explicitly-named list items on its own, kept small).
// ---------------------------------------------------------------------
// Architecture-Closure Session — programmatic bounds/safe-margin
// validation (closure plan §7.2), computed at the canonical 1280x720
// canvas. Two checks: (1) every region stays fully within the canvas
// itself (no region defined partly or fully off-canvas), and (2) no two
// regions of the SAME role overlap each other — Universal-vs-Universal,
// Controls-vs-Controls, Flexible-vs-Flexible. Overlay-role regions are
// deliberately EXEMPT from the cross-region check: they are designed to
// sit ON TOP of media_viewport (a Universal region) by definition — an
// "overlay" that never overlapped anything would be a contradiction, not
// a safety property — see docs/reviews/hud-wireframe-bounds-v1.md for the
// full per-region table and this exemption's own note.
void test_region_bounds_within_canvas_and_no_same_role_overlap() {
	constexpr float kCanvasW = 1280.0f;
	constexpr float kCanvasH = 720.0f;

	struct PixelRect {
		float x, y, w, h;
		bool overlaps(const PixelRect& o) const {
			return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
		}
	};

	HudRegionCatalog catalog;
	for (const auto& region : catalog.all()) {
		PixelRect r{region.bounds.x * kCanvasW, region.bounds.y * kCanvasH,
			region.bounds.width * kCanvasW, region.bounds.height * kCanvasH};
		bool withinCanvas = r.x >= 0.0f && r.y >= 0.0f
			&& (r.x + r.w) <= kCanvasW && (r.y + r.h) <= kCanvasH;
		HUD_CHECK(withinCanvas);
	}

	const auto& regions = catalog.all();
	for (size_t i = 0; i < regions.size(); ++i) {
		for (size_t j = i + 1; j < regions.size(); ++j) {
			if (regions[i].role != regions[j].role) continue;
			if (regions[i].role == HudRegionRole::Overlay) continue; // see this test's own header comment
			PixelRect a{regions[i].bounds.x * kCanvasW, regions[i].bounds.y * kCanvasH,
				regions[i].bounds.width * kCanvasW, regions[i].bounds.height * kCanvasH};
			PixelRect b{regions[j].bounds.x * kCanvasW, regions[j].bounds.y * kCanvasH,
				regions[j].bounds.width * kCanvasW, regions[j].bounds.height * kCanvasH};
			bool overlaps = a.overlaps(b);
			if (overlaps) {
				std::cerr << "  (same-role overlap: " << regions[i].regionId << " / " << regions[j].regionId << ")\n";
			}
			HUD_CHECK(!overlaps);
		}
	}
}

// HUD content relocation (2026-10-23): which binding lives in which region,
// that every placement is legal for the region's accepted widget set, and
// that the retired message binding is gone.
void test_content_relocation_bindings() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);
	HudPresentationProfileRegistry registry;
	auto compiled = compiler.compile("blob-region-prototype", registry);
	auto regionOf = [&](const std::string& bindingId) -> std::string {
		for (const auto& c : compiled.bindings) if (c.binding.bindingId == bindingId) return c.binding.regionId;
		return "(absent)";
	};
	HUD_CHECK(regionOf("universal.scene_title.label") == "universal.scene_title");
	HUD_CHECK(regionOf("universal.mode.line") == "universal.media_title");
	HUD_CHECK(regionOf("universal.media_title.label") == "universal.primary_state");
	{ // scenes that do not supersede it keep the universal primary-state badge in region #4
		auto quad = compiler.compile("raw-video", registry);
		std::string badgeRegion = "(absent)";
		for (const auto& c : quad.bindings) if (c.binding.bindingId == "universal.primary_state.badge") badgeRegion = c.binding.regionId;
		HUD_CHECK(badgeRegion == "universal.activity");
	}
	// Orbit Console v0.1 reallocation: gauge -> #6, chips -> #5 (shared with the scene status),
	// Orbit over #7/#8, System Performance (5 vitals) in flexible.primary (#15).
	HUD_CHECK(regionOf("universal.activity.bar") == "universal.timing");
	// OC-004: region #6's segmented gauge reads the measured scene.visual.activity (Placeholder when missing),
	// never scene.activity.overall and with no fallback source.
	for (const auto& c : compiled.bindings) {
		if (c.binding.bindingId != "universal.activity.bar") continue;
		const auto* v = c.binding.findSource("value");
		HUD_CHECK(v && v->sourceId == "scene.visual.activity");
		HUD_CHECK(c.binding.variantId == "segmented");
		HUD_CHECK(c.binding.missingPolicy == HudMissingPolicy::Placeholder);
		HUD_CHECK(!c.binding.fallbackSourceId.has_value());
		HUD_CHECK(c.binding.findSource("fallback") == nullptr);
		HUD_CHECK(c.valid);
	}
	HUD_CHECK(regionOf("universal.effect_summary.chips") == "universal.effect_summary");
	HUD_CHECK(regionOf("universal.orbit.upper") == "universal.activity_trace");
	HUD_CHECK(regionOf("universal.orbit.lower") == "universal.secondary_trace");
	HUD_CHECK(regionOf("universal.vitals.fps") == "flexible.primary");
	HUD_CHECK(regionOf("universal.vitals.rss") == "flexible.primary");
	HUD_CHECK(regionOf("blob.primary.field") == "universal.activity"); // Blob scene-primary telemetry (region #4)
	HUD_CHECK(regionOf("universal.timing.value") == "flexible.secondary_a");
	HUD_CHECK(regionOf("universal.clock.value") == "flexible.secondary_b");
	HUD_CHECK(regionOf("overlay.transition.bar") == "overlay.health");
	HUD_CHECK(regionOf("overlay.transition.phase_label") == "overlay.health");
	HUD_CHECK(regionOf("overlay.activity_log") == "overlay.transition");
	// Merged / retired: no separate health badge, effects-health badge or message.
	HUD_CHECK(regionOf("overlay.health.badge") == "(absent)");
	HUD_CHECK(regionOf("universal.effect_summary.health") == "(absent)");
	HUD_CHECK(regionOf("overlay.transition.message_label") == "(absent)");
	for (const auto& c : compiled.bindings) {
		HUD_CHECK(c.valid);
		if (c.binding.bindingId == "overlay.transition.bar") HUD_CHECK(c.binding.findSource("status") != nullptr);
		if (c.binding.bindingId == "universal.effect_summary.chips") HUD_CHECK(c.binding.findSource("status") != nullptr);
		if (c.binding.bindingId == "overlay.activity_log") {
			const auto* t = c.binding.findSource("text");
			HUD_CHECK(t != nullptr && t->sourceId == "runtime.log.recent");
		}
	}
	for (const auto& issue : compiled.issues) HUD_CHECK(issue.severity != HudProfileIssueSeverity::Error);
}

// Final Narrow Closure Patch, Task 5 — flexible.secondary_a/b's own exact
// bounds/adjacency, tested by name (not just swept generically by the
// same-role check above): confirms their documented pixel bounds
// (hud-wireframe-bounds-v1.md §1), confirms they do NOT overlap each
// other, and confirms neither overlaps flexible.primary — the three
// Flexible-role regions must partition space cleanly, per this task's
// "no adjacent-region overlap" requirement.
void test_flexible_secondary_regions_exact_bounds_and_no_overlap() {
	constexpr float kCanvasW = 1280.0f;
	constexpr float kCanvasH = 720.0f;

	HudRegionCatalog catalog;
	const auto* secondaryA = catalog.find("flexible.secondary_a");
	const auto* secondaryB = catalog.find("flexible.secondary_b");
	const auto* primary = catalog.find("flexible.primary");
	HUD_CHECK(secondaryA != nullptr);
	HUD_CHECK(secondaryB != nullptr);
	HUD_CHECK(primary != nullptr);
	if (!secondaryA || !secondaryB || !primary) return;

	// Exact documented bounds (hud-wireframe-bounds-v1.md §1).
	auto approxEq = [](float a, float b) { return std::abs(a - b) < 0.01f; };
	HUD_CHECK(approxEq(secondaryA->bounds.x * kCanvasW, 844.8f));
	HUD_CHECK(approxEq(secondaryA->bounds.y * kCanvasH, 583.2f));
	HUD_CHECK(approxEq(secondaryA->bounds.width * kCanvasW, 192.0f));
	HUD_CHECK(approxEq(secondaryA->bounds.height * kCanvasH, 43.2f));
	HUD_CHECK(approxEq(secondaryB->bounds.x * kCanvasW, 1062.4f));
	HUD_CHECK(approxEq(secondaryB->bounds.y * kCanvasH, 583.2f));
	HUD_CHECK(approxEq(secondaryB->bounds.width * kCanvasW, 192.0f));
	HUD_CHECK(approxEq(secondaryB->bounds.height * kCanvasH, 43.2f));

	struct PixelRect {
		float x, y, w, h;
		bool overlaps(const PixelRect& o) const {
			return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
		}
	};
	PixelRect rA{secondaryA->bounds.x * kCanvasW, secondaryA->bounds.y * kCanvasH,
		secondaryA->bounds.width * kCanvasW, secondaryA->bounds.height * kCanvasH};
	PixelRect rB{secondaryB->bounds.x * kCanvasW, secondaryB->bounds.y * kCanvasH,
		secondaryB->bounds.width * kCanvasW, secondaryB->bounds.height * kCanvasH};
	PixelRect rPrimary{primary->bounds.x * kCanvasW, primary->bounds.y * kCanvasH,
		primary->bounds.width * kCanvasW, primary->bounds.height * kCanvasH};

	HUD_CHECK(!rA.overlaps(rB));
	HUD_CHECK(!rA.overlaps(rPrimary));
	HUD_CHECK(!rB.overlaps(rPrimary));

	// Both stay fully within the canvas.
	HUD_CHECK(rA.x >= 0.0f && rA.y >= 0.0f && (rA.x + rA.w) <= kCanvasW && (rA.y + rA.h) <= kCanvasH);
	HUD_CHECK(rB.x >= 0.0f && rB.y >= 0.0f && (rB.x + rB.w) <= kCanvasW && (rB.y + rB.h) <= kCanvasH);
}

// HudTextMetricsCache::truncateToWidth()'s own core invariant, fuzzed
// across a battery of representative (text, budget) pairs — the
// structural proof behind "text measured bounds ⊆ text live bounds"
// (closure plan §7.2). This is dependency-free (no OF headers needed —
// HudTextMetricsCache lives in widgets/ but has no OF dependency, see
// that file's own header comment) even though it's declared alongside
// region-catalog checks here rather than in the OF-touching test tier.
void test_truncation_never_exceeds_budget() {
	HudTextMetricsCache cache;
	const std::vector<std::string> strings = {
		"", "A", "READY", "An Extremely Long Scene Display Name That Cannot Possibly Fit Its Region",
		"A Deliberately Overlong Media Title Used Only To Exercise Deterministic Ellipsis Truncation",
		"heatmap_recolor", "scene.blob.state.analyzing_region_boundaries_carefully",
	};
	const std::vector<float> budgets = {0.0f, 1.0f, 8.0f, 23.0f, 24.0f, 25.0f, 50.0f, 99.52f, 253.12f, 406.72f, 1000.0f};

	for (const auto& text : strings) {
		for (float budget : budgets) {
			const auto& result = cache.truncateToWidth(text, budget);
			HUD_CHECK(result.widthLocal <= budget + 1e-4f);
		}
	}
}

void test_formatting_spot_checks() {
	HudVocabularyResolver vocab;

	auto ratio = HudResolvedValue::number(HudSourceValueType::Ratio, 0.5f, HudDataClass::Normalized);
	HUD_CHECK_EQ_STR(HudFormattingService::format(ratio, HudFormatKind::Percentage, "", vocab), "50%");

	auto duration = HudResolvedValue::number(HudSourceValueType::DurationSeconds, 75.0f, HudDataClass::Literal);
	HUD_CHECK_EQ_STR(HudFormattingService::format(duration, HudFormatKind::Duration, "", vocab), "1:15");

	auto missingValue = HudResolvedValue::missing(HudSourceValueType::Scalar, HudDataClass::Literal);
	HUD_CHECK_EQ_STR(HudFormattingService::format(missingValue, HudFormatKind::Automatic, "", vocab), "");

	auto id = HudResolvedValue::identifier("ready");
	HUD_CHECK_EQ_STR(HudFormattingService::format(id, HudFormatKind::VocabularyValue, "", vocab), "READY");
}

} // namespace

// ---------------------------------------------------------------------
// HUD Clock v0.1 — pure formatting (HudClockFormat.h). Every instant below
// is fixed; nothing reads the live system clock or depends on TZ.
// ---------------------------------------------------------------------
namespace clockfx {
constexpr int64_t kNyFallBackAt = 1793512800;      // 2026-11-01T06:00:00Z
constexpr int64_t kNySpringForwardAt = 1772953200; // 2026-03-08T07:00:00Z
constexpr int64_t kLeapDayLastSecondUtc = 1835481599; // 2028-02-29T23:59:59Z
constexpr int64_t kYearLastSecondUtc = 1798761599;    // 2026-12-31T23:59:59Z
constexpr int64_t kStJohnsNoonUtc = 1768478400;       // 2026-01-15T12:00:00Z
} // namespace clockfx

void test_clock_midnight_and_date_rollover() {
	using namespace hudclock;
	// 23:59:59 local -> 00:00:00 local the next day (CEST, +2 h).
	const int64_t lastSecond = 1792101599; // 2026-10-15T21:59:59Z = 23:59:59 CEST
	HUD_CHECK(localSecondsOfDay(lastSecond, 7200) == 86399);
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(lastSecond, 7200)), "23:59");
	HUD_CHECK_EQ_STR(labelText(lastSecond, 7200, "CEST"), "THU 15 OCT 2026 CEST");
	HUD_CHECK(localSecondsOfDay(lastSecond + 1, 7200) == 0); // exactly midnight
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(lastSecond + 1, 7200)), "00:00");
	HUD_CHECK_EQ_STR(labelText(lastSecond + 1, 7200, "CEST"), "FRI 16 OCT 2026 CEST");
	// The epoch itself, and a pre-1970 instant (floor, not truncation).
	HUD_CHECK_EQ_STR(labelText(0, 0, "UTC"), "THU 01 JAN 1970 UTC");
	HUD_CHECK_EQ_STR(labelText(-1, 0, "UTC"), "WED 31 DEC 1969 UTC");
	HUD_CHECK(localSecondsOfDay(-1, 0) == 86399);
}

void test_clock_leap_day_and_year_rollover() {
	using namespace hudclock;
	HUD_CHECK_EQ_STR(labelText(clockfx::kLeapDayLastSecondUtc, 0, "UTC"), "TUE 29 FEB 2028 UTC");
	HUD_CHECK_EQ_STR(labelText(clockfx::kLeapDayLastSecondUtc + 1, 0, "UTC"), "WED 01 MAR 2028 UTC");
	HUD_CHECK_EQ_STR(labelText(clockfx::kYearLastSecondUtc, 0, "UTC"), "THU 31 DEC 2026 UTC");
	HUD_CHECK_EQ_STR(labelText(clockfx::kYearLastSecondUtc + 1, 0, "UTC"), "FRI 01 JAN 2027 UTC");
	// 2100 is not a leap year: 28 Feb -> 1 Mar.
	const int64_t feb28of2100 = 4107456000; // 2100-02-28T00:00:00Z
	HUD_CHECK_EQ_STR(labelText(feb28of2100 + 86400, 0, "UTC"), "MON 01 MAR 2100 UTC");
}

void test_clock_offsets_positive_negative_fractional() {
	using namespace hudclock;
	const int64_t noonUtc = clockfx::kStJohnsNoonUtc;
	// Negative fractional (St. John's NST -03:30): 08:30 local.
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(noonUtc, -12600)), "08:30");
	HUD_CHECK_EQ_STR(labelText(noonUtc, -12600, "NST"), "THU 15 JAN 2026 NST");
	// Positive fractional (+05:30, +05:45).
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(noonUtc, 19800)), "17:30");
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(noonUtc, 20700)), "17:45");
	// Far offsets cross the date line in opposite directions.
	HUD_CHECK_EQ_STR(labelText(noonUtc, 14 * 3600, "+14"), "FRI 16 JAN 2026 +14");
	HUD_CHECK_EQ_STR(labelText(noonUtc - 6 * 3600, -12 * 3600, "-12"), "WED 14 JAN 2026 -12");
	// Numeric fallback when the OS supplies no usable abbreviation.
	HUD_CHECK_EQ_STR(offsetText(19800), "+0530");
	HUD_CHECK_EQ_STR(offsetText(-12600), "-0330");
	HUD_CHECK_EQ_STR(offsetText(0), "+00");
	HUD_CHECK_EQ_STR(offsetText(-18000), "-05");
	HUD_CHECK_EQ_STR(zoneText("", 20700), "+0545");
	HUD_CHECK_EQ_STR(zoneText("TOOLONGZ", 3600), "+01");      // > 6 glyphs
	HUD_CHECK_EQ_STR(zoneText("C\xC3\x89T", 3600), "+01");     // non-ASCII (bitmap font is ASCII-only)
	HUD_CHECK_EQ_STR(zoneText("A B", 3600), "+01");           // embedded space
	// Worst case still inside the 23-glyph budget of flexible.secondary_b.
	HUD_CHECK(labelText(noonUtc, 20700, "").size() <= 23);
	HUD_CHECK(labelText(noonUtc, 0, "ABCDEF").size() <= 23);
}

void test_clock_dst_transitions_formatting() {
	using namespace hudclock;
	// Values exactly as the OS reports them (TZ=America/New_York `date -r`).
	// Spring forward: 01:59:59 EST -> 03:00:00 EDT.
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(clockfx::kNySpringForwardAt - 1, -18000)), "01:59");
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(clockfx::kNySpringForwardAt, -14400)), "03:00");
	HUD_CHECK_EQ_STR(labelText(clockfx::kNySpringForwardAt, -14400, "EDT"), "SUN 08 MAR 2026 EDT");
	// Fall back: 01:59:59 EDT -> 01:00:00 EST (local time repeats; offset differs).
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(clockfx::kNyFallBackAt - 1, -14400)), "01:59");
	HUD_CHECK_EQ_STR(timeText(localSecondsOfDay(clockfx::kNyFallBackAt, -18000)), "01:00");
	HUD_CHECK_EQ_STR(labelText(clockfx::kNyFallBackAt, -18000, "EST"), "SUN 01 NOV 2026 EST");
}

void test_clock_invalid_instants() {
	using namespace hudclock;
	HUD_CHECK(isValidInstant(0, 0));
	HUD_CHECK(isValidInstant(kMaxUnixSeconds, kMaxAbsUtcOffsetSeconds));
	HUD_CHECK(!isValidInstant(kMaxUnixSeconds + 1, 0));
	HUD_CHECK(!isValidInstant(kMinUnixSeconds - 1, 0));
	HUD_CHECK(!isValidInstant(0, 86400));
	HUD_CHECK(!isValidInstant(0, -86400));
	HUD_CHECK(!isValidInstant(INT64_MAX, 0));
	HUD_CHECK_EQ_STR(labelText(kMinUnixSeconds, 0, "UTC"), "MON 01 JAN 0001 UTC");
	HUD_CHECK_EQ_STR(labelText(kMaxUnixSeconds, 0, "UTC"), "FRI 31 DEC 9999 UTC");
}

void test_clock_cache_invalidation() {
	using namespace hudclock;
	ClockTextCache cache;
	const int64_t t = 1792065600; // 2026-10-15T12:00:00Z

	// Time text: rebuilt only on a new displayed minute.
	HUD_CHECK_EQ_STR(cache.time(localSecondsOfDay(t, 7200)), "14:00");
	HUD_CHECK_EQ_STR(cache.time(localSecondsOfDay(t + 59, 7200)), "14:00");
	HUD_CHECK(cache.timeBuilds() == 1);
	HUD_CHECK_EQ_STR(cache.time(localSecondsOfDay(t + 60, 7200)), "14:01");
	HUD_CHECK(cache.timeBuilds() == 2);

	// Label: same date/zone -> no rebuild across many seconds.
	HUD_CHECK_EQ_STR(cache.label(t, 7200, "CEST", true), "THU 15 OCT 2026 CEST");
	cache.label(t + 3600, 7200, "CEST", true);
	HUD_CHECK(cache.labelBuilds() == 1);

	// Wall-clock correction backward across midnight -> new date, rebuilt.
	HUD_CHECK_EQ_STR(cache.label(t - 15 * 3600, 7200, "CEST", true), "WED 14 OCT 2026 CEST"); // 14:00 -> 23:00 the day before
	HUD_CHECK(cache.labelBuilds() == 2);
	// Correction back again, within the same displayed minute as before.
	cache.time(localSecondsOfDay(t + 60, 7200));
	HUD_CHECK(cache.timeBuilds() == 2);

	// Timezone change (same instant): offset + abbreviation -> rebuilt.
	HUD_CHECK_EQ_STR(cache.label(t, 19800, "IST", false), "THU 15 OCT 2026 IST");
	HUD_CHECK(cache.labelBuilds() == 3);
	HUD_CHECK_EQ_STR(cache.time(localSecondsOfDay(t, 19800)), "17:30");
	// Abbreviation-only change (same offset), and DST-flag-only change.
	cache.label(t, 19800, "+0530", false);
	HUD_CHECK(cache.labelBuilds() == 4);
	cache.label(t, 19800, "+0530", std::nullopt);
	HUD_CHECK(cache.labelBuilds() == 5);
	// Fall back: identical local wall time, different offset/abbreviation.
	cache.label(clockfx::kNyFallBackAt - 1, -14400, "EDT", true);
	const uint64_t before = cache.labelBuilds();
	HUD_CHECK_EQ_STR(cache.label(clockfx::kNyFallBackAt, -18000, "EST", false), "SUN 01 NOV 2026 EST");
	HUD_CHECK(cache.labelBuilds() == before + 1);
}

void test_clock_format_kind() {
	HudVocabularyResolver vocab;
	HUD_CHECK_EQ_STR(HudFormattingService::format(HudResolvedValue::number(HudSourceValueType::DurationSeconds, 52320.0f),
		HudFormatKind::ClockTime, "blob-region-prototype", vocab), "14:32");
	HUD_CHECK_EQ_STR(HudFormattingService::format(HudResolvedValue::number(HudSourceValueType::DurationSeconds, 0.0f),
		HudFormatKind::ClockTime, "blob-region-prototype", vocab), "00:00");
	HUD_CHECK_EQ_STR(HudFormattingService::format(HudResolvedValue::number(HudSourceValueType::DurationSeconds, 86399.0f),
		HudFormatKind::ClockTime, "blob-region-prototype", vocab), "23:59");
	// The label role shares the binding's format and must pass through untouched.
	HUD_CHECK_EQ_STR(HudFormattingService::format(HudResolvedValue::text("THU 15 OCT 2026 CEST"),
		HudFormatKind::ClockTime, "blob-region-prototype", vocab), "THU 15 OCT 2026 CEST");
	HUD_CHECK_EQ_STR(HudFormattingService::format(HudResolvedValue::missing(HudSourceValueType::DurationSeconds, HudDataClass::Literal),
		HudFormatKind::ClockTime, "blob-region-prototype", vocab), "");
}

// The clock binding compiles valid, identically, for every scene (and for
// no known scene): it is universal, scene-independent, read-only, and sits
// in the frozen flexible.secondary_b region without displacing anything.
void test_clock_binding_scene_independent() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);
	HudPresentationProfileRegistry registry;

	std::vector<std::string> sceneIds = registry.knownSceneIds();
	sceneIds.push_back("unknown-scene");
	for (const auto& sceneId : sceneIds) {
		auto compiled = compiler.compile(sceneId, registry);
		int clockBindings = 0;
		int secondaryBOccupants = 0;
		for (const auto& c : compiled.bindings) {
			if (c.binding.regionId == "flexible.secondary_b") secondaryBOccupants++;
			if (c.binding.bindingId != "universal.clock.value") continue;
			clockBindings++;
			HUD_CHECK(c.valid);
			HUD_CHECK(c.binding.widgetType == HudWidgetType::NumericValue);
			HUD_CHECK(c.binding.format == HudFormatKind::ClockTime);
			HUD_CHECK(c.binding.missingPolicy == HudMissingPolicy::Hide);
			HUD_CHECK(c.binding.findSource("enabled") == nullptr); // never a focusable control
			const auto* value = c.binding.findSource("value");
			const auto* label = c.binding.findSource("label");
			HUD_CHECK(value != nullptr && value->sourceId == "runtime.clock.local_seconds");
			HUD_CHECK(label != nullptr && label->sourceId == "runtime.clock.local_label");
		}
		HUD_CHECK(clockBindings == 1);
		HUD_CHECK(secondaryBOccupants == 1);
		for (const auto& issue : compiled.issues) {
			HUD_CHECK(issue.bindingId != "universal.clock.value");
		}
	}

	// Static source typing, and the fake (Validation Studio) path never
	// invents a clock: both sources resolve missing there.
	HUD_CHECK(HudSourceResolver::staticValueTypeOf("runtime.clock.local_seconds") == HudSourceValueType::DurationSeconds);
	HUD_CHECK(HudSourceResolver::staticValueTypeOf("runtime.clock.local_label") == HudSourceValueType::Text);
	HudSourceResolver fakeResolver;
	FakeHudFrameData fake;
	auto secs = fakeResolver.resolve("runtime.clock.local_seconds", fake);
	auto label = fakeResolver.resolve("runtime.clock.local_label", fake);
	HUD_CHECK(secs && !secs->present);
	HUD_CHECK(label && !label->present);
}

// Scene & Pattern Navigation bindings compile valid for every scene: the
// mode panel in flexible.secondary_a (Text value, position label, enabled
// role) and the scene title's position suffix — no compile issues.
void test_navigation_bindings_compile() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudProfileCompiler compiler(regions, vocab);
	HudPresentationProfileRegistry registry;

	std::vector<std::string> sceneIds = registry.knownSceneIds();
	sceneIds.push_back("unknown-scene");
	for (const auto& sceneId : sceneIds) {
		auto compiled = compiler.compile(sceneId, registry);
		int modeBindings = 0;
		bool titleHasSuffix = false;
		for (const auto& c : compiled.bindings) {
			if (c.binding.bindingId == "universal.mode.line") {
				modeBindings++;
				HUD_CHECK(c.valid);
				// Content relocation: the mode line lives in universal.media_title
				// as ONE Label line "Mode: <name>   x/y" (informational).
				HUD_CHECK(c.binding.regionId == "universal.media_title");
				HUD_CHECK(c.binding.widgetType == HudWidgetType::Label);
				HUD_CHECK(c.binding.variantId == "modeline");
				HUD_CHECK_EQ_STR(c.resolvedLabelText, "Mode:");
				const auto* value = c.binding.findSource("text");
				const auto* position = c.binding.findSource("suffix");
				HUD_CHECK(value != nullptr && value->sourceId == "scene.mode.name");
				HUD_CHECK(position != nullptr && position->sourceId == "scene.mode.position");
				HUD_CHECK(c.binding.findSource("enabled") == nullptr); // no focus role
			}
			if (c.binding.bindingId == "controls.mode.label") {
				const auto* enabled = c.binding.findSource("enabled");
				HUD_CHECK(c.valid && c.binding.regionId == "controls.mode");
				HUD_CHECK(enabled != nullptr && enabled->sourceId == "control.scene.next_mode.available");
			}
			if (c.binding.bindingId == "controls.fullscreen.label") {
				const auto* text = c.binding.findSource("text");
				const auto* enabled = c.binding.findSource("enabled");
				HUD_CHECK(c.valid && c.binding.regionId == "controls.fullscreen");
				// FULLSCREEN = IMMERSIVE (scene fills the window), not host
				// fullscreen: static "FULL SCREEN" caption, immersive availability.
				HUD_CHECK(text == nullptr);
				HUD_CHECK_EQ_STR(c.resolvedLabelText, "FULL SCREEN");
				HUD_CHECK(enabled != nullptr && enabled->sourceId == "control.runtime.immersive.available");
			}
			if (c.binding.bindingId == "universal.scene_title.label") {
				HUD_CHECK(c.valid);
				const auto* suffix = c.binding.findSource("suffix");
				titleHasSuffix = suffix != nullptr && suffix->sourceId == "scene.position";
			}
		}
		HUD_CHECK(modeBindings == 1);
		HUD_CHECK(titleHasSuffix);
		for (const auto& issue : compiled.issues) {
			HUD_CHECK(issue.bindingId != "universal.mode.line" && issue.bindingId != "universal.scene_title.label");
		}
	}

	// Static typing of the new sources, and the fake path never invents
	// registry or mode data.
	HUD_CHECK(HudSourceResolver::staticValueTypeOf("scene.index") == HudSourceValueType::Count);
	HUD_CHECK(HudSourceResolver::staticValueTypeOf("scene.mode.name") == HudSourceValueType::Text);
	HUD_CHECK(HudSourceResolver::staticValueTypeOf("control.scene.next_mode.available") == HudSourceValueType::Boolean);
	HudSourceResolver fakeResolver;
	FakeHudFrameData fake;
	for (const char* id : {"scene.index", "scene.count", "scene.position", "scene.mode.id", "scene.mode.name",
			"scene.mode.index", "scene.mode.count", "scene.mode.position", "control.scene.next_mode.available"}) {
		auto v = fakeResolver.resolve(id, fake);
		HUD_CHECK(v && !v->present);
	}
}

// Scene-primary telemetry (region #4): a scene that binds a SceneTelemetry variant in
// universal.activity supersedes the universal primary-state badge for that scene only; every other
// scene keeps the badge; the compiled profile has no errors and no occupancy conflict.
void test_scene_primary_telemetry_supersedes_badge() {
	HudRegionCatalog regions;
	HudVocabularyResolver vocab;
	HudPresentationProfileRegistry registry;
	HudProfileCompiler compiler(regions, vocab);

	auto countIn = [&](const HudCompiledProfile& p, const char* id) {
		int n = 0;
		for (const auto& cb : p.bindings) if (cb.binding.bindingId == id) ++n;
		return n;
	};

	auto temporal = compiler.compile("temporal-fields", registry);
	HUD_CHECK(!temporal.hasErrors());
	HUD_CHECK(countIn(temporal, "universal.primary_state.badge") == 0);
	HUD_CHECK(countIn(temporal, "temporal.primary.depth") == 1);
	const HudCompiledBinding* depth = nullptr;
	for (const auto& cb : temporal.bindings) if (cb.binding.bindingId == "temporal.primary.depth") depth = &cb;
	HUD_CHECK(depth && depth->valid);
	if (depth) {
		HUD_CHECK_EQ_STR(depth->binding.regionId, "universal.activity");
		HUD_CHECK(depth->binding.widgetType == HudWidgetType::SceneTelemetry);
		HUD_CHECK_EQ_STR(depth->binding.variantId, "temporal.depth_span");
		HUD_CHECK_EQ_STR(depth->resolvedLabelText, "TEMPORAL DEPTH");
	}

	// The protected activity meter (universal.timing) is untouched for every scene.
	for (const char* sceneId : {"temporal-fields", "blob-region-prototype"}) {
		auto c = compiler.compile(sceneId, registry);
		int bars = 0;
		for (const auto& cb : c.bindings) {
			if (cb.binding.bindingId == "universal.activity.bar") {
				++bars;
				HUD_CHECK_EQ_STR(cb.binding.regionId, "universal.timing");
				HUD_CHECK(cb.binding.sourceCount == 1 && cb.binding.sources[0].sourceId == "scene.visual.activity");
				HUD_CHECK(cb.valid);
			}
		}
		HUD_CHECK(bars == 1);
	}

	// Blueprint: phase-field variant in region #4, valid, with the four roles bound.
	{
		auto bp = compiler.compile("blueprint_emergence", registry);
		HUD_CHECK(!bp.hasErrors());
		HUD_CHECK(countIn(bp, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* pf = nullptr;
		for (const auto& cb : bp.bindings) if (cb.binding.bindingId == "blueprint.primary.phase_field") pf = &cb;
		HUD_CHECK(pf && pf->valid);
		if (pf) {
			HUD_CHECK_EQ_STR(pf->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(pf->binding.variantId, "blueprint.phase_field");
			HUD_CHECK(pf->binding.sourceCount == 4);
		}
	}

	// Fragment: energy variant in region #4, valid, three roles bound.
	{
		auto fr = compiler.compile("fragment-trail", registry);
		HUD_CHECK(!fr.hasErrors());
		HUD_CHECK(countIn(fr, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* fe = nullptr;
		for (const auto& cb : fr.bindings) if (cb.binding.bindingId == "fragment.primary.energy") fe = &cb;
		HUD_CHECK(fe && fe->valid);
		if (fe) {
			HUD_CHECK_EQ_STR(fe->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(fe->binding.variantId, "fragment.trail_energy");
			HUD_CHECK(fe->binding.sourceCount == 3 && fe->binding.sources[0].sourceId == "scene.activity.density");
		}
	}

	// Mosaic: grid-state variant in region #4 (dials stay in #5), valid, three roles bound.
	{
		auto mo = compiler.compile("mosaic-assembly", registry);
		HUD_CHECK(!mo.hasErrors());
		HUD_CHECK(countIn(mo, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* mg = nullptr;
		int dialRows = 0;
		for (const auto& cb : mo.bindings) {
			if (cb.binding.bindingId == "mosaic.primary.grid") mg = &cb;
			if (cb.binding.regionId == "universal.effect_summary" && cb.binding.variantId == "selector") ++dialRows;
		}
		HUD_CHECK(mg && mg->valid);
		HUD_CHECK(dialRows == 2);
		if (mg) {
			HUD_CHECK_EQ_STR(mg->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(mg->binding.variantId, "mosaic.grid_state");
			HUD_CHECK(mg->binding.sourceCount == 3);
		}
	}

	// Shred: coherence variant in region #4 (dials stay in #5).
	{
		auto sh = compiler.compile("shred-reconstruction", registry);
		HUD_CHECK(!sh.hasErrors());
		HUD_CHECK(countIn(sh, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* sb = nullptr;
		int dialRows = 0;
		for (const auto& cb : sh.bindings) {
			if (cb.binding.bindingId == "shred.primary.coherence") sb = &cb;
			if (cb.binding.regionId == "universal.effect_summary" && cb.binding.variantId == "selector") ++dialRows;
		}
		HUD_CHECK(sb && sb->valid);
		HUD_CHECK(dialRows == 2);
		if (sb) {
			HUD_CHECK_EQ_STR(sb->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(sb->binding.variantId, "shred.coherence");
			HUD_CHECK(sb->binding.sourceCount == 3);
		}
	}

	// Optical Lens: lens-field variant in region #4 (dials stay in #5).
	{
		auto ol = compiler.compile("optical-lens", registry);
		HUD_CHECK(!ol.hasErrors());
		HUD_CHECK(countIn(ol, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* ob = nullptr;
		int dialRows = 0;
		for (const auto& cb : ol.bindings) {
			if (cb.binding.bindingId == "optical.primary.lenses") ob = &cb;
			if (cb.binding.regionId == "universal.effect_summary" && cb.binding.variantId == "selector") ++dialRows;
		}
		HUD_CHECK(ob && ob->valid);
		HUD_CHECK(dialRows == 2);
		if (ob) {
			HUD_CHECK_EQ_STR(ob->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(ob->binding.variantId, "optical.lens_field");
			HUD_CHECK(ob->binding.sourceCount == 2);
		}
	}

	// CRT Phosphor: phosphor-state variant in region #4 (selector rows stay in #5).
	{
		auto crt = compiler.compile("crt-phosphor", registry);
		HUD_CHECK(!crt.hasErrors());
		HUD_CHECK(countIn(crt, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* cb2 = nullptr;
		for (const auto& cb : crt.bindings) if (cb.binding.bindingId == "crt.primary.phosphor") cb2 = &cb;
		HUD_CHECK(cb2 && cb2->valid);
		if (cb2) {
			HUD_CHECK_EQ_STR(cb2->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(cb2->binding.variantId, "crt.phosphor_state");
			HUD_CHECK(cb2->binding.sourceCount == 3);
		}
	}

	// Phosphor Contours: tone-range variant in region #4 (selector rows stay in #5).
	{
		auto pc = compiler.compile("phosphor-contours", registry);
		HUD_CHECK(!pc.hasErrors());
		HUD_CHECK(countIn(pc, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* pb = nullptr;
		for (const auto& cb : pc.bindings) if (cb.binding.bindingId == "contours.primary.tone") pb = &cb;
		HUD_CHECK(pb && pb->valid);
		if (pb) {
			HUD_CHECK_EQ_STR(pb->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(pb->binding.variantId, "contours.tone_range");
			HUD_CHECK(pb->binding.sourceCount == 3);
		}
	}

	// Novelty Atlas: survey-state variant in region #4, no parameter rows, valid.
	{
		auto na = compiler.compile("novelty-atlas", registry);
		HUD_CHECK(!na.hasErrors());
		HUD_CHECK(countIn(na, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* nb = nullptr;
		for (const auto& cb : na.bindings) if (cb.binding.bindingId == "atlas.primary.survey") nb = &cb;
		HUD_CHECK(nb && nb->valid);
		if (nb) {
			HUD_CHECK_EQ_STR(nb->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(nb->binding.variantId, "atlas.survey_state");
			HUD_CHECK(nb->binding.sourceCount == 3);
		}
	}

	// Temporal Seismograph: history-state variant in region #4 (SAMPLE / TIME rows stay in #5).
	{
		auto ts = compiler.compile("temporal-seismograph", registry);
		HUD_CHECK(!ts.hasErrors());
		HUD_CHECK(countIn(ts, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* tb = nullptr;
		int rows = 0;
		for (const auto& cb : ts.bindings) {
			if (cb.binding.bindingId == "seismograph.primary.history") tb = &cb;
			if (cb.binding.regionId == "universal.effect_summary" && cb.binding.variantId == "selector") ++rows;
		}
		HUD_CHECK(tb && tb->valid);
		HUD_CHECK(rows == 2);
		if (tb) {
			HUD_CHECK_EQ_STR(tb->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(tb->binding.variantId, "seismograph.history_state");
			HUD_CHECK(tb->binding.sourceCount == 3);
		}
	}

	// A scene that does not supersede keeps the badge (raw-video still shows it).
	auto crt = compiler.compile("raw-video", registry);
	HUD_CHECK(countIn(crt, "universal.primary_state.badge") == 1);
	{ // Quadrant: channels variant in region #4, valid, all eight roles bound.
		auto quad = compiler.compile("quadrant-crosshair", registry);
		HUD_CHECK(!quad.hasErrors());
		HUD_CHECK(countIn(quad, "universal.primary_state.badge") == 0);
		const HudCompiledBinding* qb = nullptr;
		for (const auto& cb : quad.bindings) if (cb.binding.bindingId == "quadrant.primary.channels") qb = &cb;
		HUD_CHECK(qb && qb->valid);
		if (qb) {
			HUD_CHECK_EQ_STR(qb->binding.regionId, "universal.activity");
			HUD_CHECK_EQ_STR(qb->binding.variantId, "quadrant.channels");
			HUD_CHECK(qb->binding.sourceCount == 8);
		}
	}
	auto blob = compiler.compile("blob-region-prototype", registry);
	HUD_CHECK(!blob.hasErrors() && countIn(blob, "universal.primary_state.badge") == 0 && countIn(blob, "blob.primary.field") == 1);
}

int main() {
	test_navigation_bindings_compile();
	test_clock_midnight_and_date_rollover();
	test_clock_leap_day_and_year_rollover();
	test_clock_offsets_positive_negative_fractional();
	test_clock_dst_transitions_formatting();
	test_clock_invalid_instants();
	test_clock_cache_invalidation();
	test_clock_format_kind();
	test_clock_binding_scene_independent();
	test_missing_vs_zero();
	test_missing_vs_empty_list();
	test_source_lookup();
	test_metric_lookup();
	test_unknown_source();
	test_widget_source_type_compatibility();
	test_unknown_region();
	test_invalid_widget_for_region();
	test_required_source_role_missing();
	test_flexible_region_occupancy_conflict();
	test_invalid_flexible_does_not_remove_universal();
	test_vocabulary_fallback();
	test_scene_override();
	test_temporal_pattern_vocabulary();
	test_blob_vocabulary_unchanged();
	test_missing_data_policy();
	test_history_sample_cadence();
	test_history_reset_on_scene_epoch();
	test_deterministic_fake_output();
	test_no_scene_id_leaks_into_compiled_bindings();
	test_scene_primary_telemetry_supersedes_badge();
	test_region_bounds_within_canvas_and_no_same_role_overlap();
	test_flexible_secondary_regions_exact_bounds_and_no_overlap();
	test_content_relocation_bindings();
	test_truncation_never_exceeds_budget();
	test_formatting_spot_checks();

	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed.\n";
	if (g_failures > 0) {
		std::cerr << g_failures << " FAILURE(S)\n";
		return 1;
	}
	return 0;
}
