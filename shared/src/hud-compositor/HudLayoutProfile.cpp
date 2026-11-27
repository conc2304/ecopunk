#include "HudLayoutProfile.h"

#include "nlohmann/json.hpp"

#include <cmath>
#include <set>

namespace hudpresent {

namespace {

struct Rc {
	double x, y, w, h;
};

double overlapArea(const Rc& a, const Rc& b) {
	const double w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
	const double h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
	return (w <= 0.01 || h <= 0.01) ? 0.0 : w * h; // 0.01 px tolerance: float noise in normalized catalog bounds
}

} // namespace

bool isValidLayoutProfileId(const std::string& id) {
	if (id.empty() || id.size() > 64) return false;
	for (size_t i = 0; i < id.size(); ++i) {
		const char c = id[i];
		const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
		if (i == 0 ? !alnum : !(alnum || c == '.' || c == '_' || c == '-')) return false;
	}
	return true;
}

std::map<std::string, std::pair<float, float>> HudLayoutProfile::placementMap() const {
	std::map<std::string, std::pair<float, float>> m;
	for (const auto& p : placements) m[p.regionId] = {p.x, p.y};
	return m;
}

HudLayoutParseResult parseLayoutProfile(const std::string& text, const HudRegionCatalog& catalog) {
	using nlohmann::json;
	HudLayoutParseResult res;
	auto fail = [&](const std::string& m) { res.errors.push_back(m); };

	json root = json::parse(text, nullptr, /*allow_exceptions=*/false);
	if (root.is_discarded()) { fail("LAYOUT_CORRUPT_JSON: file could not be parsed"); return res; }
	if (!root.is_object()) { fail("LAYOUT_ROOT_NOT_OBJECT: root must be a JSON object"); return res; }

	if (!root.contains("format") || !root["format"].is_string() || root["format"].get<std::string>() != kLayoutProfileFormat)
		fail(std::string("LAYOUT_BAD_FORMAT: \"format\" must be \"") + kLayoutProfileFormat + "\"");
	if (!root.contains("version") || !root["version"].is_number_integer() || root["version"].get<long long>() != kLayoutProfileVersion)
		fail("LAYOUT_BAD_VERSION: \"version\" must be integer " + std::to_string(kLayoutProfileVersion));

	HudLayoutProfile p;
	if (!root.contains("profileId") || !root["profileId"].is_string() || !isValidLayoutProfileId(root["profileId"].get<std::string>()))
		fail("LAYOUT_BAD_PROFILE_ID: \"profileId\" must match [a-z0-9][a-z0-9._-]{0,63}");
	else p.profileId = root["profileId"].get<std::string>();

	if (root.contains("displayName")) {
		if (!root["displayName"].is_string() || root["displayName"].get<std::string>().size() > 64) fail("LAYOUT_BAD_DISPLAY_NAME: \"displayName\" must be a string of at most 64 characters");
		else p.displayName = root["displayName"].get<std::string>();
	}

	if (!root.contains("logicalSurface") || !root["logicalSurface"].is_object()) fail("LAYOUT_MISSING_SURFACE: \"logicalSurface\" object required");
	else {
		const json& s = root["logicalSurface"];
		if (!s.contains("width") || !s["width"].is_number_integer() || !s.contains("height") || !s["height"].is_number_integer())
			fail("LAYOUT_BAD_SURFACE: logicalSurface.width/height must be integers");
		else if (s["width"].get<long long>() != kLayoutSurfaceWidth || s["height"].get<long long>() != kLayoutSurfaceHeight)
			fail("LAYOUT_UNSUPPORTED_SURFACE: Stage 1 production layouts are fixed at " + std::to_string(kLayoutSurfaceWidth) + "x" + std::to_string(kLayoutSurfaceHeight) +
				" (got " + std::to_string(s["width"].get<long long>()) + "x" + std::to_string(s["height"].get<long long>()) + ")");
	}

	if (root.contains("artwork")) {
		const json& a = root["artwork"];
		if (!a.is_object() || (a.contains("shell") && !a["shell"].is_string())) fail("LAYOUT_BAD_ARTWORK: artwork.shell must be \"none\" or \"canonical\"");
		else if (a.contains("shell")) {
			const std::string s = a["shell"].get<std::string>();
			if (s == "none") p.shell = LayoutShellPolicy::None;
			else if (s == "canonical") p.shell = LayoutShellPolicy::Canonical;
			else fail("LAYOUT_BAD_ARTWORK: artwork.shell must be \"none\" or \"canonical\" (got \"" + s + "\")");
		}
	}

	std::map<std::string, Rc> effective; // every catalog region, canonical unless overridden
	for (const auto& r : catalog.all()) {
		effective[r.regionId] = {r.bounds.x * kLayoutSurfaceWidth, r.bounds.y * kLayoutSurfaceHeight, r.bounds.width * kLayoutSurfaceWidth,
			r.bounds.height * kLayoutSurfaceHeight};
	}

	if (!root.contains("placements") || !root["placements"].is_array()) fail("LAYOUT_MISSING_PLACEMENTS: \"placements\" array required");
	else {
		std::set<std::string> seen;
		size_t idx = 0;
		for (const auto& e : root["placements"]) {
			const std::string where = "placements[" + std::to_string(idx++) + "]";
			if (!e.is_object() || !e.contains("regionId") || !e["regionId"].is_string()) { fail("LAYOUT_BAD_PLACEMENT: " + where + " needs a string regionId"); continue; }
			const std::string id = e["regionId"].get<std::string>();
			if (!catalog.find(id)) { fail("LAYOUT_UNKNOWN_REGION: " + where + " \"" + id + "\" is not a catalog region (not remapped)"); continue; }
			if (!seen.insert(id).second) { fail("LAYOUT_DUPLICATE_REGION: " + where + " duplicates \"" + id + "\""); continue; }
			if (!e.contains("x") || !e["x"].is_number() || !e.contains("y") || !e["y"].is_number()) { fail("LAYOUT_BAD_COORDINATE: " + where + " (" + id + ") needs numeric x and y"); continue; }
			const double x = e["x"].get<double>(), y = e["y"].get<double>();
			if (!std::isfinite(x) || !std::isfinite(y)) { fail("LAYOUT_BAD_COORDINATE: " + where + " (" + id + ") is not finite"); continue; }
			Rc& rc = effective[id];
			if (x < 0.0 || y < 0.0 || x + rc.w > kLayoutSurfaceWidth + 0.01 || y + rc.h > kLayoutSurfaceHeight + 0.01) {
				fail("LAYOUT_REGION_OFF_SURFACE: " + where + " (" + id + ") at " + std::to_string(x) + "," + std::to_string(y) + " is not fully inside " +
					std::to_string(kLayoutSurfaceWidth) + "x" + std::to_string(kLayoutSurfaceHeight));
				continue;
			}
			rc.x = x;
			rc.y = y;
			p.placements.push_back({id, static_cast<float>(x), static_cast<float>(y)});
		}
	}

	if (res.errors.empty()) {
		// A control (navigation target) must never be covered by, or cover, another region.
		for (const auto& a : catalog.all()) {
			if (a.role != HudRegionRole::Controls) continue;
			for (const auto& b : catalog.all()) {
				if (a.regionId == b.regionId) continue;
				if (b.role == HudRegionRole::Controls && b.regionId < a.regionId) continue; // report a control pair once
				if (overlapArea(effective[a.regionId], effective[b.regionId]) > 0.0)
					fail("LAYOUT_CONTROL_OVERLAP: control " + a.regionId + " overlaps " + b.regionId);
			}
		}
	}

	if (!res.errors.empty()) return res;
	res.ok = true;
	res.profile = std::move(p);
	return res;
}

std::string serializeLayoutProfile(const HudLayoutProfile& p) {
	using nlohmann::json;
	json root;
	root["format"] = kLayoutProfileFormat;
	root["version"] = kLayoutProfileVersion;
	root["profileId"] = p.profileId;
	if (!p.displayName.empty()) root["displayName"] = p.displayName;
	root["logicalSurface"] = {{"width", p.surfaceW}, {"height", p.surfaceH}};
	root["artwork"] = {{"shell", p.shell == LayoutShellPolicy::Canonical ? "canonical" : "none"}};
	json arr = json::array();
	for (const auto& pl : p.placements) arr.push_back({{"regionId", pl.regionId}, {"x", static_cast<double>(pl.x)}, {"y", static_cast<double>(pl.y)}});
	root["placements"] = arr;
	return root.dump(2) + "\n";
}

} // namespace hudpresent
