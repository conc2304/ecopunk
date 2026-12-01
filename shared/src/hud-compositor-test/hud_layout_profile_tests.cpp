// HUD Layout Profiles Stage 1 — validator/serializer tests (OF-free).
#include "HudLayoutProfile.h"
#include <nlohmann/json.hpp>
#include <cmath>

#include <cstdio>
#include <fstream>
#include <sstream>

using namespace hudpresent;

static int g_run = 0, g_fail = 0;
#define CHECK(c) do { ++g_run; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char* kHead = "\"format\":\"ecopunk-hud-layout-profile\",\"version\":1,\"profileId\":\"t1\",\"logicalSurface\":{\"width\":1280,\"height\":720}";

static std::string doc(const std::string& placements, const std::string& extra = "") {
	return std::string("{") + kHead + extra + ",\"placements\":[" + placements + "]}";
}

static bool hasErr(const HudLayoutParseResult& r, const char* code) {
	for (auto& e : r.errors) if (e.find(code) != std::string::npos) return true;
	return false;
}

static void expectReject(const HudRegionCatalog& cat, const std::string& text, const char* code) {
	HudLayoutParseResult r = parseLayoutProfile(text, cat);
	CHECK(!r.ok);
	CHECK(r.profile.placements.empty());
	const bool found = hasErr(r, code);
	if (!found) std::printf("  expected %s; got %zu errors, first='%s'\n", code, r.errors.size(), r.errors.empty() ? "" : r.errors[0].c_str());
	CHECK(found);
}

int main() {
	HudRegionCatalog cat;
	CHECK(cat.all().size() == 14);

#ifdef BLUEPRINT_REGIONS_PATH
	{ // the catalog IS the published blueprint: same IDs, same geometry (0.01 px)
		std::ifstream in(BLUEPRINT_REGIONS_PATH);
		const nlohmann::json doc3 = nlohmann::json::parse(in, nullptr, false);
		CHECK(!doc3.is_discarded() && doc3.value("blueprintVersion", 0) == 3 && doc3["regions"].size() == cat.all().size());
		if (!doc3.is_discarded()) for (const auto& r : doc3["regions"]) {
			const HudRegionDescriptor* d = cat.find(r["id"].get<std::string>());
			CHECK(d != nullptr);
			if (!d) continue;
			const float got[4] = {d->bounds.x * 1280.0f, d->bounds.y * 720.0f, d->bounds.width * 1280.0f, d->bounds.height * 720.0f};
			for (int k = 0; k < 4; ++k) CHECK(std::fabs(got[k] - r["px"][k].get<float>()) < 0.01f);
		}
	}
#endif

	{ // canonical (no placements) and a valid move
		HudLayoutParseResult r = parseLayoutProfile(doc(""), cat);
		CHECK(r.ok && r.profile.isCanonical() && r.profile.shell == LayoutShellPolicy::None);
		r = parseLayoutProfile(doc("{\"regionId\":\"universal.scene_title\",\"x\":10.5,\"y\":20}"), cat);
		CHECK(r.ok && r.profile.placements.size() == 1);
		auto m = r.profile.placementMap();
		CHECK(m.at("universal.scene_title").first == 10.5f && m.at("universal.scene_title").second == 20.0f);
	}
	{ // shell policy
		CHECK(parseLayoutProfile(doc("", ",\"artwork\":{\"shell\":\"canonical\"}"), cat).profile.shell == LayoutShellPolicy::Canonical);
		expectReject(cat, doc("", ",\"artwork\":{\"shell\":\"fancy\"}"), "LAYOUT_BAD_ARTWORK");
	}
	expectReject(cat, "{ nope", "LAYOUT_CORRUPT_JSON");
	expectReject(cat, "[]", "LAYOUT_ROOT_NOT_OBJECT");
	expectReject(cat, "{\"format\":\"ecopunk-hud-layout-experiment\",\"version\":1}", "LAYOUT_BAD_FORMAT");
	expectReject(cat, "{\"format\":\"ecopunk-hud-layout-profile\",\"version\":2,\"profileId\":\"a\"}", "LAYOUT_BAD_VERSION");
	expectReject(cat, "{\"format\":\"ecopunk-hud-layout-profile\",\"version\":1,\"profileId\":\"Bad Id\",\"logicalSurface\":{\"width\":1280,\"height\":720},\"placements\":[]}", "LAYOUT_BAD_PROFILE_ID");
	expectReject(cat, "{\"format\":\"ecopunk-hud-layout-profile\",\"version\":1,\"profileId\":\"a\",\"logicalSurface\":{\"width\":1600,\"height\":900},\"placements\":[]}", "LAYOUT_UNSUPPORTED_SURFACE");
	expectReject(cat, "{\"format\":\"ecopunk-hud-layout-profile\",\"version\":1,\"profileId\":\"a\",\"placements\":[]}", "LAYOUT_MISSING_SURFACE");
	expectReject(cat, std::string("{") + kHead + "}", "LAYOUT_MISSING_PLACEMENTS");
	expectReject(cat, doc("{\"regionId\":\"ghost\",\"x\":1,\"y\":1}"), "LAYOUT_UNKNOWN_REGION");
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":1,\"y\":1},{\"regionId\":\"universal.timing\",\"x\":2,\"y\":2}"), "LAYOUT_DUPLICATE_REGION");
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":\"1\",\"y\":1}"), "LAYOUT_BAD_COORDINATE");
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":1}"), "LAYOUT_BAD_COORDINATE");
	expectReject(cat, doc("{\"x\":1,\"y\":1}"), "LAYOUT_BAD_PLACEMENT");
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":-1,\"y\":5}"), "LAYOUT_REGION_OFF_SURFACE");
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":900,\"y\":5}"), "LAYOUT_REGION_OFF_SURFACE"); // 900+409.6 > 1280
	expectReject(cat, doc("{\"regionId\":\"universal.timing\",\"x\":1e30,\"y\":5}"), "LAYOUT_REGION_OFF_SURFACE");
	// control may not overlap another region or control
	expectReject(cat, doc("{\"regionId\":\"controls.menu\",\"x\":641.6,\"y\":633.6}"), "LAYOUT_CONTROL_OVERLAP"); // onto fullscreen
	expectReject(cat, doc("{\"regionId\":\"controls.menu\",\"x\":300,\"y\":300}"), "LAYOUT_CONTROL_OVERLAP");     // onto media_viewport
	// non-control overlap is allowed (the canonical layout itself overlaps viewport/transition)
	CHECK(parseLayoutProfile(doc("{\"regionId\":\"universal.timing\",\"x\":300,\"y\":300}"), cat).ok);
	// a control moved to an empty spot is fine
	CHECK(parseLayoutProfile(doc("{\"regionId\":\"controls.menu\",\"x\":900,\"y\":640}"), cat).ok);

	{ // serialize -> parse round trip is exact
		HudLayoutProfile p;
		p.profileId = "rt";
		p.displayName = "Round trip";
		p.shell = LayoutShellPolicy::Canonical;
		p.placements = {{"universal.timing", 12.25f, 300.5f}, {"controls.menu", 900.0f, 640.0f}};
		const std::string a = serializeLayoutProfile(p);
		HudLayoutParseResult r = parseLayoutProfile(a, cat);
		CHECK(r.ok);
		CHECK(serializeLayoutProfile(r.profile) == a);
		CHECK(r.profile.displayName == "Round trip" && r.profile.shell == LayoutShellPolicy::Canonical);
	}
	CHECK(isValidLayoutProfileId("organic-1280") && !isValidLayoutProfileId("") && !isValidLayoutProfileId("-x") && !isValidLayoutProfileId("A"));

#ifdef LAYOUT_PROFILES_DIR
	for (const char* name : {"mirror-1280", "organic-1280"}) {
		std::ifstream in(std::string(LAYOUT_PROFILES_DIR) + "/" + name + ".json");
		std::stringstream ss;
		ss << in.rdbuf();
		HudLayoutParseResult r = parseLayoutProfile(ss.str(), cat);
		if (!r.ok) for (auto& e : r.errors) std::printf("  %s: %s\n", name, e.c_str());
		CHECK(r.ok && r.profile.placements.size() == 14 && r.profile.profileId == name);
	}
#endif

	std::printf("%d checks, %d failed\n", g_run, g_fail);
	return g_fail == 0 ? 0 : 1;
}
