// Standalone, openFrameworks-free tests for tools/hud-layout-composer/core.
#include "HudLayoutComposer.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace hudlayout;

static int g_fail = 0, g_run = 0;
#define CHECK(c) do { ++g_run; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static LayoutModel makeModel() {
	std::vector<Footprint> f;
	auto add = [&](const char* id, Kind k, double x, double y, double w, double h, int z) {
		Footprint fp; fp.id = id; fp.kind = k; fp.canonX = x; fp.canonY = y; fp.w = w; fp.h = h; fp.z = z;
		f.push_back(fp);
	};
	add("media_viewport", Kind::Viewport, 25.6, 115.2, 768, 504, 0);
	add("universal.scene_title", Kind::Functional, 844.8, 21.6, 409.6, 43.2, 1);
	add("controls.scene_next", Kind::Control, 110.4, 633.6, 72, 72, 2);
	add("controls.mode", Kind::Control, 195.2, 633.6, 72, 72, 3);
	LayoutModel m;
	m.setFootprints(f);
	return m;
}

static void testDimensions() {
	SurfaceLimits lim;
	CHECK(parseDimension("1920", "w", lim).ok);
	CHECK(parseDimension("  1080 ", "h", lim).value == 1080);
	CHECK(!parseDimension("", "w", lim).ok);
	CHECK(!parseDimension("abc", "w", lim).ok);
	CHECK(!parseDimension("-5", "w", lim).ok);
	CHECK(!parseDimension("12.5", "w", lim).ok);
	CHECK(!parseDimension("1e3", "w", lim).ok);
	CHECK(!parseDimension("0", "w", lim).ok);
	CHECK(!parseDimension("63", "w", lim).ok);
	CHECK(!parseDimension("8193", "w", lim).ok);
	CHECK(!parseDimension("99999999999999999999", "w", lim).ok);
	CHECK(!parseDimension("x", "w", lim).error.empty());
	CHECK(aspectRatioText(1280, 720) == "16:9");
	CHECK(aspectRatioText(1080, 1920) == "9:16");
	CHECK(aspectRatioText(800, 480) == "5:3");
	CHECK(aspectRatioText(1281, 720).find(":1") != std::string::npos);
}

static void testSurfaceDoesNotMoveRegions() {
	LayoutModel m = makeModel();
	SurfaceLimits lim;
	const Rect before = m.rectOf("media_viewport");
	std::string err;
	CHECK(m.setSurface(1080, 1920, lim, &err));
	const Rect after = m.rectOf("media_viewport");
	CHECK(before.x == after.x && before.y == after.y && before.w == after.w && before.h == after.h);
	CHECK(!m.setSurface(10, 1920, lim, &err));
	CHECK(m.surface().w == 1080 && m.surface().h == 1920); // last valid state preserved
}

static void testViewTransform() {
	ViewTransform v;
	v.fit(Size{1920, 1080}, Rect{100, 50, 700, 500}, 10);
	// round trip
	auto s = v.toSurface(333.0, 222.0);
	auto p = v.toScreen(s.first, s.second);
	CHECK(std::fabs(p.first - 333.0) < 1e-9 && std::fabs(p.second - 222.0) < 1e-9);
	// whole surface fits
	auto br = v.toScreen(1920, 1080);
	CHECK(br.first <= 800 - 10 + 1e-6 && br.second <= 550 - 10 + 1e-6);
	// zoom keeps the anchor fixed, and surface point accuracy at non-1.0 zoom
	auto before = v.toSurface(400, 300);
	v.zoomAt(2.7, 400, 300);
	auto after = v.toSurface(400, 300);
	CHECK(std::fabs(before.first - after.first) < 1e-9 && std::fabs(before.second - after.second) < 1e-9);
	CHECK(std::fabs(v.scale() - 1.0) > 1e-3);
	// drag by a screen delta moves surface coords by delta/scale
	LayoutModel m = makeModel();
	const auto start = v.toSurface(500, 400);
	const auto end = v.toSurface(560, 430);
	const auto orig = m.positionOf("universal.scene_title");
	m.setPosition("universal.scene_title", orig.first + (end.first - start.first), orig.second + (end.second - start.second));
	const auto np = m.positionOf("universal.scene_title");
	CHECK(std::fabs((np.first - orig.first) * v.scale() - 60.0) < 0.01 * v.scale() + 1e-9);
	CHECK(std::fabs((np.second - orig.second) * v.scale() - 30.0) < 0.01 * v.scale() + 1e-9);
}

static void testMoveResetUndo() {
	LayoutModel m = makeModel();
	std::string err;
	CHECK(m.setPosition("controls.mode", 300.126, 40, &err));
	CHECK(m.positionOf("controls.mode").first == 300.13);
	CHECK(m.rectOf("controls.mode").w == 72 && m.rectOf("controls.mode").h == 72); // size untouched
	CHECK(m.positionOf("controls.scene_next").first == 110.4);                   // others untouched
	CHECK(m.isOverridden("controls.mode") && m.overrideCount() == 1);
	CHECK(!m.setPosition("nope", 1, 1, &err));
	CHECK(!m.setPosition("controls.mode", NAN, 1, &err));
	CHECK(!m.setPosition("controls.mode", INFINITY, 1, &err));
	CHECK(!m.setPosition("controls.mode", 1e9, 1, &err));
	m.resetRegion("controls.mode");
	CHECK(m.positionOf("controls.mode").first == 195.2 && !m.isOverridden("controls.mode"));
	m.undo();
	CHECK(m.positionOf("controls.mode").first == 300.13);
	m.redo();
	CHECK(!m.isOverridden("controls.mode"));
	// setting back to canonical removes the override
	m.setPosition("controls.mode", 5, 5);
	m.setPosition("controls.mode", 195.2, 633.6);
	CHECK(m.overrideCount() == 0);
	// reset all
	m.setPosition("controls.mode", 5, 5);
	m.setPosition("media_viewport", 0, 0);
	m.resetAllPlacements();
	CHECK(m.overrideCount() == 0);
	m.undo();
	CHECK(m.overrideCount() == 2);
	// gesture coalescing: one undo step for a whole drag
	m.resetAllPlacements();
	LayoutModel g = makeModel();
	g.beginGesture();
	for (int i = 1; i <= 10; ++i) g.setPosition("controls.mode", 195.2 + i, 633.6, nullptr, false);
	g.endGesture();
	CHECK(g.positionOf("controls.mode").first == 205.2);
	g.undo();
	CHECK(!g.isOverridden("controls.mode") && !g.canUndo());
	// gesture with no change records nothing
	g.beginGesture(); g.endGesture();
	CHECK(!g.canUndo());
}

static void testHitTestZOrder() {
	LayoutModel m = makeModel();
	m.setPosition("universal.scene_title", 100, 200); // on top of the viewport
	CHECK(m.hitTest(110, 210) == "universal.scene_title");
	CHECK(m.hitTest(30, 120) == "media_viewport");
	CHECK(m.hitTest(5000, 5000).empty());
}

static void testValidation() {
	LayoutModel m = makeModel();
	auto issues = m.validate(12);
	CHECK(issues.empty());
	m.setPosition("controls.mode", 110.4, 633.6); // exactly over scene_next
	issues = m.validate(12);
	bool collision = false, critical = false;
	for (auto& i : issues) if (i.type == IssueType::Collision) { collision = true; critical = i.critical; CHECK(!i.preexisting); }
	CHECK(collision && critical);
	m.resetAllPlacements();
	// edges: touching is not a collision
	m.setPosition("controls.mode", 110.4 + 72, 633.6);
	CHECK(m.validate(12).empty());
	// portrait: 1080x1920 keeps title on-surface? title right edge 1254.4 > 1080 -> partial overflow
	SurfaceLimits lim;
	m.resetAllPlacements();
	m.setSurface(1080, 1920, lim);
	bool partial = false;
	for (auto& i : m.validate(12)) if (i.type == IssueType::PartiallyOffSurface && i.regionId == "universal.scene_title") partial = true;
	CHECK(partial);
	// entirely off
	m.setPosition("controls.mode", 5000, 5000);
	bool off = false;
	for (auto& i : m.validate(12)) if (i.type == IssueType::OffSurface && i.regionId == "controls.mode") { off = true; CHECK(i.critical); }
	CHECK(off);
	// safe margin
	LayoutModel s = makeModel();
	s.setPosition("controls.mode", 4, 4);
	bool safe = false;
	for (auto& i : s.validate(12)) if (i.type == IssueType::SafeMargin) safe = true;
	CHECK(safe);
}

static void testPersistence() {
	SurfaceLimits lim;
	LayoutModel m = makeModel();
	m.setProfileName("round trip");
	m.setSurface(1080, 1920, lim);
	m.setPosition("controls.mode", 123.45, 678.9);
	m.setPosition("universal.scene_title", 10, 20);
	const std::string a = m.toJson();
	LayoutModel n = makeModel();
	LoadResult r = n.loadJson(a, lim);
	CHECK(r.ok);
	CHECK(n.surface() == m.surface());
	CHECK(n.profileName() == "round trip");
	CHECK(n.positionOf("controls.mode") == m.positionOf("controls.mode"));
	CHECK(n.positionOf("universal.scene_title") == m.positionOf("universal.scene_title"));
	CHECK(n.toJson() == a); // byte-exact round trip
	// canonical canon values unchanged by load
	CHECK(n.find("controls.mode")->canonX == 195.2);

	// failures leave state untouched
	auto bad = [&](const std::string& text, const char* expectSub) {
		LayoutModel t = makeModel();
		t.setPosition("controls.mode", 7, 8);
		const std::string before = t.toJson();
		LoadResult lr = t.loadJson(text, lim);
		CHECK(!lr.ok);
		CHECK(t.toJson() == before);
		bool found = false;
		for (auto& e : lr.errors) if (e.find(expectSub) != std::string::npos) found = true;
		if (!found) std::printf("  (expected error containing '%s'; got %zu errors, first='%s')\n", expectSub, lr.errors.size(), lr.errors.empty() ? "" : lr.errors[0].c_str());
		CHECK(found);
	};
	const std::string head = "\"format\":\"ecopunk-hud-layout-experiment\",\"version\":1,\"profileName\":\"p\",\"surface\":{\"width\":1280,\"height\":720},";
	bad("{ not json", "corrupt JSON");
	bad("[]", "root must");
	bad("{}", "missing required field \"format\"");
	bad("{\"format\":\"other\"}", "unrecognized format");
	bad("{" + head + "\"placements\":[{\"regionId\":\"ghost\",\"x\":1,\"y\":2}]}", "unknown region ID");
	bad("{" + head + "\"placements\":[{\"regionId\":\"controls.mode\",\"x\":1,\"y\":2},{\"regionId\":\"controls.mode\",\"x\":3,\"y\":4}]}", "duplicate");
	bad("{" + head + "\"placements\":[{\"regionId\":\"controls.mode\",\"x\":1}]}", "missing numeric \"y\"");
	bad("{" + head + "\"placements\":[{\"regionId\":\"controls.mode\",\"x\":\"1\",\"y\":2}]}", "missing numeric \"x\"");
	bad("{" + head + "\"placements\":[{\"regionId\":\"controls.mode\",\"x\":1e30,\"y\":2}]}", "out of range");
	bad("{" + head + "\"placements\":[{\"x\":1,\"y\":2}]}", "regionId");
	bad("{\"format\":\"ecopunk-hud-layout-experiment\",\"version\":2,\"profileName\":\"p\",\"surface\":{\"width\":1280,\"height\":720},\"placements\":[]}", "unsupported version");
	bad("{\"format\":\"ecopunk-hud-layout-experiment\",\"version\":1,\"profileName\":\"p\",\"surface\":{\"width\":99999,\"height\":720},\"placements\":[]}", "surface.width");
	bad("{\"format\":\"ecopunk-hud-layout-experiment\",\"version\":1,\"profileName\":\"p\",\"surface\":{\"width\":1280.5,\"height\":720},\"placements\":[]}", "surface.width");
	bad("{\"format\":\"ecopunk-hud-layout-experiment\",\"version\":1,\"surface\":{\"width\":1280,\"height\":720},\"placements\":[]}", "profileName");
}

static void testBlueprint() {
	const std::string ok = R"({"blueprintId":"ecopunk-hud-blueprint","canvas":{"width":1280,"height":720},"regions":[
	 {"id":"media_viewport","index":2,"px":[25.6,115.2,768,504],"role":"Universal","production":true},
	 {"id":"controls.mode","index":1,"px":[195.2,633.6,72,72],"role":"Controls","production":false,"displayName":"m"}]})";
	BlueprintLoad b = parseBlueprintRegions(ok);
	CHECK(b.ok && b.footprints.size() == 2);
	CHECK(b.footprints[0].id == "controls.mode" && b.footprints[0].kind == Kind::Control && b.footprints[0].conditional);
	CHECK(b.footprints[1].kind == Kind::Viewport && b.footprints[1].z == 0 && b.footprints[0].z == 1);
	CHECK(!parseBlueprintRegions("{nope").ok);
	CHECK(!parseBlueprintRegions(R"({"blueprintId":"x","canvas":{"width":1280,"height":720},"regions":[]})").ok);
	CHECK(!parseBlueprintRegions(R"({"blueprintId":"ecopunk-hud-blueprint","canvas":{"width":1280,"height":720},"regions":[{"id":"a","px":[0,0,0,5]}]})").ok);
	CHECK(!parseBlueprintRegions(R"({"blueprintId":"ecopunk-hud-blueprint","canvas":{"width":1280,"height":720},"regions":[{"id":"a","px":[0,0,5,5]},{"id":"a","px":[0,0,5,5]}]})").ok);
#ifdef BLUEPRINT_V3_PATH
	std::ifstream in(BLUEPRINT_V3_PATH);
	std::stringstream ss; ss << in.rdbuf();
	BlueprintLoad real = parseBlueprintRegions(ss.str());
	CHECK(real.ok && real.footprints.size() == 15);
	int cond = 0; for (auto& f : real.footprints) cond += f.conditional;
	CHECK(cond == 0);
#endif
}

int main() {
	testBlueprint();
	testDimensions();
	testSurfaceDoesNotMoveRegions();
	testViewTransform();
	testMoveResetUndo();
	testHitTestZOrder();
	testValidation();
	testPersistence();
	std::printf("%d checks, %d failed\n", g_run, g_fail);
	return g_fail == 0 ? 0 : 1;
}
