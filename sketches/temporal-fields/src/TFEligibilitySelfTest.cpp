#include "TFEligibilitySelfTest.h"
#include "TFEffectPicker.h"
#include "EffectKnowledgeBase.h"
#include "EffectPresetId.h"
#include "ShaderLibrary.h"
#include "ofLog.h"
#include "ofUtils.h"
#include <cmath>
#include <set>
#include <string>

namespace videoeffects {

	namespace {

		int g_checks = 0;
		int g_failures = 0;

		void check(bool cond, const std::string & what) {
			g_checks++;
			if (!cond) {
				g_failures++;
				ofLogError("TFEligibilitySelfTest") << "FAIL: " << what;
			}
		}

		bool approxEqual(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

		// Fresh, uniquely-named scratch KB per test case (mirrors
		// KnowledgePackSelfTest's own run-id pattern) -- avoids any
		// possibility of one test case's seeded entries leaking into
		// another's via stale on-disk state across repeated launches.
		std::string scratchDir(const std::string & caseName) {
			return "eligibility_selftest/" + ofToString(ofGetSystemTimeMillis()) + "_" + caseName;
		}

		KnowledgeEntry makeEntry(
			const std::string & effect, const std::map<std::string, float> & snapshot, std::optional<std::string> presetId,
			std::optional<std::vector<std::string>> compatibleSceneIds) {
			KnowledgeEntry e;
			e.effect = effect;
			e.list = "whitelist";
			e.snapshot = snapshot;
			e.presetId = std::move(presetId);
			e.compatibleSceneIds = std::move(compatibleSceneIds);
			return e;
		}

		// Content-only -- blacklist exclusion (Production Selector /
		// Eligibility Increment 2) is a pure (effect, snapshot) content
		// match against EffectKnowledgeBase's existing blacklist storage,
		// same as pickNext()'s own pre-existing blacklist-avoidance check;
		// presetId/compatibleSceneIds are irrelevant to a blacklist entry.
		KnowledgeEntry makeBlacklistEntry(const std::string & effect, const std::map<std::string, float> & snapshot) {
			KnowledgeEntry e;
			e.effect = effect;
			e.list = "blacklist";
			e.snapshot = snapshot;
			return e;
		}

	} // namespace

	bool runEligibilitySelfTest(ShaderLibrary & sharedShaderLib) {
		g_checks = 0;
		g_failures = 0;

		// A picker whose knowledge is exactly `kb`, always using the whitelist
		// when it can (the 0.7 probability is unit-tested in
		// shared/src/video-effects/test/).
		const auto use = [&](TFEffectPicker & picker, const EffectKnowledgeBase & kb) {
			picker.setup(&sharedShaderLib);
			picker.setWhitelistProbabilityForTest(1.0f);
			picker.knowledgeBaseForTest() = kb;
		};

		// --- 1. A whitelist entry reaches the render path -------------------
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("applied"));
			kb.appendWhitelist(makeEntry("dither", { { "alpha", 0.5f }, { "maxPixelation", 5.0f } }, "preset.dither.selftest_applied", std::nullopt));
			use(picker, kb);
			picker.forceEffectForTest("dither");
			check(picker.lastPickUsedCanonicalPreset(), "case 1: whitelist entry applied");
			check(picker.lastAppliedPresetId() == std::optional<std::string>("preset.dither.selftest_applied"), "case 1: applied presetId reported");
			auto snap = picker.currentParamSnapshotForTest();
			// within the 5 % variation of the artistic ranges (0.15-0.85, 2-10)
			check(snap.count("alpha") == 1 && approxEqual(snap.at("alpha"), 0.5f, 0.036f), "case 1: alpha reaches the render path");
			check(snap.count("maxPixelation") == 1 && approxEqual(snap.at("maxPixelation"), 5.0f, 0.41f), "case 1: maxPixelation reaches the render path");
		}

		// --- 2. It applies whatever scenes the entry is tagged with (DEC-021)
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("tags_ignored"));
			kb.appendWhitelist(makeEntry("threshold", { { "threshold", 0.5f } }, "preset.threshold.selftest_tagged",
				std::vector<std::string>{ "blueprint_emergence" }));
			use(picker, kb);
			picker.forceEffectForTest("threshold");
			check(picker.lastPickUsedCanonicalPreset(), "case 2: scene tags do not restrict a whitelist entry");
		}

		// --- 3. An entry without a stable preset id is not used -------------
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("anonymous"));
			kb.appendWhitelist(makeEntry("threshold", { { "threshold", 0.42f } }, std::nullopt, std::nullopt));
			use(picker, kb);
			picker.forceEffectForTest("threshold");
			check(!picker.lastPickUsedCanonicalPreset(), "case 3: anonymous entry not used");
		}

		// --- 4. Blacklist beats whitelist, and random picks avoid it --------
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("blocked"));
			kb.appendWhitelist(makeEntry("channelshift", { { "shift", 0.005f } }, "preset.channelshift.selftest_blocked", std::nullopt));
			kb.appendBlacklist(makeBlacklistEntry("channelshift", { { "shift", 0.005f } }));
			use(picker, kb);
			bool used = false, near = false;
			for (int i = 0; i < 100; ++i) {
				picker.forceEffectForTest("channelshift");
				used = used || picker.lastPickUsedCanonicalPreset();
				// 5 % of the 0.002-0.01 range
				near = near || std::fabs(picker.currentParamSnapshotForTest().at("shift") - 0.005f) <= 0.0004f;
			}
			check(!used, "case 4: blocked entry never used");
			check(!near, "case 4: random picks never land near the blacklisted value");
		}

		// --- 5. A blacklist saved with the debugger's extra settings still blocks
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("dither_three_values"));
			kb.appendBlacklist(makeBlacklistEntry("dither", { { "alpha", 0.5f }, { "maxPixelation", 6.0f }, { "opacity", 1.0f } }));
			use(picker, kb);
			bool near = false;
			for (int i = 0; i < 300; ++i) {
				picker.forceEffectForTest("dither");
				auto snap = picker.currentParamSnapshotForTest();
				near = near || (std::fabs(snap.at("alpha") - 0.5f) <= 0.035f && std::fabs(snap.at("maxPixelation") - 6.0f) <= 0.4f);
			}
			check(!near, "case 5: random dither avoids a three-value blacklist entry");
		}

		// --- 6. Several entries: all unblocked ones are used ----------------
		{
			TFEffectPicker picker;
			EffectKnowledgeBase kb(scratchDir("several"));
			kb.appendWhitelist(makeEntry("channelshift", { { "shift", 0.003f } }, "preset.channelshift.selftest_a", std::nullopt));
			kb.appendWhitelist(makeEntry("channelshift", { { "shift", 0.008f } }, "preset.channelshift.selftest_b", std::nullopt));
			use(picker, kb);
			std::set<std::string> seen;
			for (int i = 0; i < 80; ++i) {
				picker.forceEffectForTest("channelshift");
				if (picker.lastAppliedPresetId()) seen.insert(*picker.lastAppliedPresetId());
			}
			check(seen.size() == 2, "case 6: both entries used");
		}

		// --- 7. No whitelist: random settings, as before --------------------
		{
			TFEffectPicker picker;
			use(picker, EffectKnowledgeBase(scratchDir("empty")));
			picker.forceEffectForTest("pixel_sorting");
			check(!picker.lastPickUsedCanonicalPreset(), "case 7: no whitelist, no preset");
			const float threshold = picker.currentParamSnapshotForTest().at("threshold");
			check(threshold >= 0.3f && threshold <= 0.8f, "case 7: this scene's own random range");
		}

		bool allPassed = (g_failures == 0);
		ofLogNotice("TFEligibilitySelfTest") << (allPassed ? "PASS" : "FAIL") << ": " << (g_checks - g_failures) << "/" << g_checks << " checks passed";
		return allPassed;
	}

} // namespace videoeffects
