// DEC-021 whitelist/blacklist rules: selectEffectSettings().
#include "EffectSettingsSelector.h"

#include <cmath>
#include <cstdio>
#include <set>

using namespace videoeffects;

static int g_checks = 0, g_failures = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static VideoEffectParameterSchema param(const char * id, VideoEffectParameterType type, float lo, float hi, bool randomizable = true) {
	VideoEffectParameterSchema p;
	p.id = id;
	p.type = type;
	p.randomizable = randomizable;
	p.hardMin = p.artisticMin = lo;
	p.hardMax = p.artisticMax = hi;
	p.defaultValue = lo;
	return p;
}

// amount: float 0..10 (5 % = 0.5), mode: int 0..3, fixed: not randomizable.
static VideoEffectDefinition definition() {
	VideoEffectDefinition d;
	d.id = "fx";
	d.params = { param("amount", VideoEffectParameterType::Float, 0, 10), param("mode", VideoEffectParameterType::Int, 0, 3),
		param("fixed", VideoEffectParameterType::Float, 0, 1, false) };
	return d;
}

static KnowledgeEntry entry(std::map<std::string, float> snapshot, const char * id = nullptr) {
	KnowledgeEntry e;
	e.effect = "fx";
	e.snapshot = std::move(snapshot);
	if (id) e.presetId = std::string("preset.fx.") + id;
	return e;
}

static SettingsRequest seeded(uint32_t seed) {
	SettingsRequest r;
	r.seed = seed;
	return r;
}

int main() {
	const VideoEffectDefinition d = definition();
	const std::vector<KnowledgeEntry> white = { entry({ { "amount", 2 }, { "mode", 1 }, { "fixed", 0.25f } }, "a"),
		entry({ { "amount", 8 }, { "mode", 2 }, { "fixed", 0.75f } }, "b") };

	{ // whitelist used about 70 % of the time, as whole entries with <= 5 % variation
		int fromWhite = 0;
		std::set<std::string> ids;
		bool whole = true;
		const int n = 4000;
		for (int i = 0; i < n; ++i) {
			const auto s = selectEffectSettings(d, white, {}, nullptr, seeded(i + 1));
			if (s.source != SettingsSource::Whitelist) {
				CHECK(s.source == SettingsSource::Random);
				continue;
			}
			++fromWhite;
			ids.insert(*s.presetId);
			const bool a = *s.presetId == "preset.fx.a";
			whole = whole && std::fabs(s.params.getFloat("amount") - (a ? 2.0f : 8.0f)) <= 0.5001f
				&& s.params.getInt("mode") == (a ? 1 : 2) && s.params.getFloat("fixed") == (a ? 0.25f : 0.75f);
		}
		CHECK(fromWhite > n * 0.66 && fromWhite < n * 0.74);
		CHECK(ids.size() == 2);
		CHECK(whole);
	}
	{ // random draws leave non-randomizable settings alone and stay in range
		for (int i = 0; i < 200; ++i) {
			const auto s = selectEffectSettings(d, {}, {}, nullptr, seeded(i + 1));
			CHECK(s.source == SettingsSource::Random && !s.params.has("fixed") && !s.presetId);
			CHECK(s.params.getFloat("amount") >= 0 && s.params.getFloat("amount") <= 10 && s.params.getInt("mode", -1) >= 0 && s.params.getInt("mode") <= 3);
		}
	}
	{ // a fixed-look scene keeps its look without a whitelist
		SettingsRequest r = seeded(3);
		r.randomWithoutWhitelist = false;
		const auto s = selectEffectSettings(d, {}, {}, nullptr, r);
		CHECK(s.source == SettingsSource::SceneDefault && s.params.all().empty());
	}
	{ // blacklist: combination match, float within 5 %, whole numbers equal
		const std::vector<KnowledgeEntry> black = { entry({ { "amount", 5 }, { "mode", 1 } }) };
		CHECK(matchesBlacklist(d, { { "amount", 5.4f }, { "mode", 1 } }, black));
		CHECK(!matchesBlacklist(d, { { "amount", 5.6f }, { "mode", 1 } }, black));
		CHECK(!matchesBlacklist(d, { { "amount", 5.0f }, { "mode", 2 } }, black));
		// settings the candidate leaves out count at their defaults (mode 0, fixed 0)
		CHECK(!matchesBlacklist(d, { { "amount", 5.0f } }, black));
		CHECK(!matchesBlacklist(d, { { "amount", 5.0f }, { "mode", 1 }, { "fixed", 0.2f } }, { entry({ { "amount", 5 }, { "mode", 1 }, { "fixed", 0.9f } }) }));
		CHECK(matchesBlacklist(d, { { "amount", 5.0f } }, { entry({ { "amount", 5 }, { "mode", 0 }, { "fixed", 0.0f } }) }));
		// a never-randomized setting that differs keeps a good combination usable
		CHECK(!matchesBlacklist(d, { { "amount", 5.0f }, { "fixed", 0.8f } }, { entry({ { "amount", 5 }, { "fixed", 0.0f } }) }));
		CHECK(!matchesBlacklist(d, { { "fixed", 0.9f } }, black)); // no shared randomizable setting
		CHECK(!matchesBlacklist(d, {}, black));
		KnowledgeEntry ranged = entry({});
		ranged.forbiddenRanges["amount"] = { 9, 10 };
		CHECK(matchesBlacklist(d, { { "amount", 9.5f } }, { ranged }));
	}
	{ // random draws never land in the blacklist
		std::vector<KnowledgeEntry> black;
		for (int m = 0; m <= 3; ++m) {
			KnowledgeEntry e = entry({});
			e.forbiddenRanges["amount"] = { 0, 8 };
			black.push_back(e);
		}
		for (int i = 0; i < 300; ++i) {
			SettingsRequest r = seeded(i + 1);
			r.maxRetries = 200;
			const auto s = selectEffectSettings(d, {}, black, nullptr, r);
			CHECK(s.source == SettingsSource::Random && s.params.getFloat("amount") > 8);
		}
	}
	{ // blacklist beats whitelist; variation never drifts into it
		const std::vector<KnowledgeEntry> black = { entry({ { "amount", 8.7f }, { "mode", 2 } }) }; // 0.7 from b: b is usable
		for (int i = 0; i < 500; ++i) {
			const auto s = selectEffectSettings(d, white, black, nullptr, seeded(i + 1));
			CHECK(!matchesBlacklist(d, toSnapshot(s.params), black));
		}
		const std::vector<KnowledgeEntry> blocksB = { entry({ { "amount", 8.2f }, { "mode", 2 } }) };
		for (int i = 0; i < 200; ++i) {
			const auto s = selectEffectSettings(d, white, blocksB, nullptr, seeded(i + 1));
			CHECK(s.presetId.value_or("") != "preset.fx.b");
		}
	}
	{ // every random draw rejected: usable whitelist entry, else nothing
		KnowledgeEntry all = entry({});
		all.forbiddenRanges["mode"] = { 0, 3 };
		const auto none = selectEffectSettings(d, {}, { all }, nullptr, seeded(1));
		CHECK(none.source == SettingsSource::Fallback && none.params.all().empty());
		KnowledgeEntry range = entry({});
		range.forbiddenRanges["amount"] = { 3, 10 };
		SettingsRequest r = seeded(1);
		r.whitelistProbability = 0.0f;
		r.randomGenerator = [](std::mt19937 &) { VideoEffectParameters p; p.set("amount", 5.0f); return p; };
		const auto s = selectEffectSettings(d, white, { range }, nullptr, r);
		CHECK(s.source == SettingsSource::Whitelist && *s.presetId == "preset.fx.a");
	}
	{ // a scene's own generator supplies the random look
		SettingsRequest r = seeded(1);
		r.randomGenerator = [](std::mt19937 &) { VideoEffectParameters p; p.set("amount", 1.25f); return p; };
		const auto s = selectEffectSettings(d, {}, {}, nullptr, r);
		CHECK(s.source == SettingsSource::Random && s.params.getFloat("amount") == 1.25f && !s.params.has("mode"));
	}
	{ // scene compatibility no longer gates; presets without a stable id are not used; piSafe still excludes
		KnowledgeEntry tagged = white[0];
		tagged.compatibleSceneIds = std::vector<std::string> {};
		SettingsRequest r = seeded(1);
		r.whitelistProbability = 1.0f;
		CHECK(selectEffectSettings(d, { tagged }, {}, nullptr, r).source == SettingsSource::Whitelist);
		r.randomWithoutWhitelist = false;
		CHECK(selectEffectSettings(d, { entry({ { "amount", 2 } }) }, {}, nullptr, r).source == SettingsSource::SceneDefault);
		KnowledgeEntry unsafe = white[0];
		unsafe.piSafe = false;
		CHECK(selectEffectSettings(d, { unsafe }, {}, nullptr, r).source == SettingsSource::Whitelist);
		r.piTarget = true;
		CHECK(selectEffectSettings(d, { unsafe }, {}, nullptr, r).source == SettingsSource::SceneDefault);
	}
	std::printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
