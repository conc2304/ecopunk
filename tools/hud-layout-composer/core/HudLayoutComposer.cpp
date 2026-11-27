#include "HudLayoutComposer.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace hudlayout {

namespace {

double round2(double v) { return std::round(v * 100.0) / 100.0; }

int gcdInt(int a, int b) {
	while (b != 0) {
		int t = a % b;
		a = b;
		b = t;
	}
	return a;
}

constexpr double kEps = 1e-6;
constexpr double kOverlapTol = 0.01; // px: absorbs float noise from normalized catalog bounds (e.g. 0.54+0.10 vs 0.64)

} // namespace

double intersectionArea(const Rect& a, const Rect& b) {
	const double w = std::min(a.right(), b.right()) - std::max(a.x, b.x);
	const double h = std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y);
	if (w <= kOverlapTol || h <= kOverlapTol) return 0.0;
	return w * h;
}

ParsedDimension parseDimension(const std::string& text, const std::string& label, const SurfaceLimits& limits) {
	ParsedDimension r;
	size_t b = text.find_first_not_of(' ');
	size_t e = text.find_last_not_of(' ');
	if (b == std::string::npos) {
		r.error = label + ": enter a whole number of pixels";
		return r;
	}
	const std::string t = text.substr(b, e - b + 1);
	if (t.size() > 6) {
		r.error = label + ": value too long (allowed " + std::to_string(limits.minDim) + ".." + std::to_string(limits.maxDim) + " px)";
		return r;
	}
	long long v = 0;
	for (char c : t) {
		if (c < '0' || c > '9') {
			r.error = label + ": \"" + t + "\" is not a positive whole number (pixels)";
			return r;
		}
		v = v * 10 + (c - '0');
	}
	if (v < limits.minDim || v > limits.maxDim) {
		r.error = label + ": " + std::to_string(v) + " px is outside the allowed range " + std::to_string(limits.minDim) + ".." + std::to_string(limits.maxDim);
		return r;
	}
	r.ok = true;
	r.value = static_cast<int>(v);
	return r;
}

std::string aspectRatioText(int w, int h) {
	if (w <= 0 || h <= 0) return "n/a";
	const int g = gcdInt(w, h);
	const int rw = w / g, rh = h / g;
	if (rw <= 32 && rh <= 32) return std::to_string(rw) + ":" + std::to_string(rh);
	char buf[48];
	std::snprintf(buf, sizeof(buf), "%.2f:1", static_cast<double>(w) / h);
	return buf;
}

const std::vector<Preset>& surfacePresets() {
	static const std::vector<Preset> p = {
		{"Canonical 1280x720", 1280, 720},
		{"1920x1080", 1920, 1080},
		{"Portrait 1080x1920", 1080, 1920},
		{"800x480", 800, 480},
	};
	return p;
}

// ---- ViewTransform ------------------------------------------------------------
void ViewTransform::fit(const Size& surface, const Rect& view, double margin) {
	const double availW = std::max(1.0, view.w - 2.0 * margin);
	const double availH = std::max(1.0, view.h - 2.0 * margin);
	scale_ = std::min(availW / surface.w, availH / surface.h);
	offX_ = view.x + (view.w - surface.w * scale_) * 0.5;
	offY_ = view.y + (view.h - surface.h * scale_) * 0.5;
}

void ViewTransform::zoomAt(double factor, double px, double py) {
	const double newScale = std::min(16.0, std::max(0.02, scale_ * factor));
	const auto s = toSurface(px, py);
	scale_ = newScale;
	offX_ = px - s.first * scale_;
	offY_ = py - s.second * scale_;
}

// ---- LayoutModel -----------------------------------------------------------------
void LayoutModel::setFootprints(std::vector<Footprint> footprints) {
	footprints_ = std::move(footprints);
	surface_ = Size{};
	overrides_.clear();
	undo_.clear();
	redo_.clear();
	inGesture_ = false;
}

const Footprint* LayoutModel::find(const std::string& id) const {
	for (const auto& f : footprints_)
		if (f.id == id) return &f;
	return nullptr;
}

bool LayoutModel::setSurface(int w, int h, const SurfaceLimits& limits, std::string* error) {
	if (w < limits.minDim || w > limits.maxDim || h < limits.minDim || h > limits.maxDim) {
		if (error) *error = "surface " + std::to_string(w) + "x" + std::to_string(h) + " outside " + std::to_string(limits.minDim) + ".." + std::to_string(limits.maxDim);
		return false;
	}
	if (surface_.w == w && surface_.h == h) return true;
	pushUndo();
	surface_ = Size{w, h};
	return true;
}

std::pair<double, double> LayoutModel::positionOf(const std::string& id) const {
	auto it = overrides_.find(id);
	if (it != overrides_.end()) return it->second;
	if (const Footprint* f = find(id)) return {f->canonX, f->canonY};
	return {0, 0};
}

Rect LayoutModel::rectOf(const std::string& id) const {
	const Footprint* f = find(id);
	if (!f) return {};
	const auto p = positionOf(id);
	return {p.first, p.second, f->w, f->h};
}

void LayoutModel::pushUndo() {
	if (inGesture_) return; // the gesture records one step on endGesture()
	undo_.push_back(snapshot());
	redo_.clear();
}

bool LayoutModel::setPosition(const std::string& id, double x, double y, std::string* error, bool recordUndo) {
	const Footprint* f = find(id);
	if (!f) {
		if (error) *error = "unknown region ID \"" + id + "\"";
		return false;
	}
	if (f->policy == Policy::Locked) {
		if (error) *error = "region \"" + id + "\" is locked";
		return false;
	}
	if (!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > kMaxCoordinate || std::fabs(y) > kMaxCoordinate) {
		if (error) *error = "coordinates must be finite and within +/-" + std::to_string(static_cast<int>(kMaxCoordinate));
		return false;
	}
	x = round2(x);
	y = round2(y);
	const auto cur = positionOf(id);
	if (cur.first == x && cur.second == y) return true;
	if (recordUndo) pushUndo();
	if (std::fabs(x - f->canonX) < kEps && std::fabs(y - f->canonY) < kEps)
		overrides_.erase(id);
	else
		overrides_[id] = {x, y};
	return true;
}

void LayoutModel::resetRegion(const std::string& id) {
	if (!overrides_.count(id)) return;
	pushUndo();
	overrides_.erase(id);
}

void LayoutModel::resetAllPlacements() {
	if (overrides_.empty()) return;
	pushUndo();
	overrides_.clear();
}

void LayoutModel::loadCanonical() {
	if (overrides_.empty() && surface_ == Size{}) return;
	pushUndo();
	overrides_.clear();
	surface_ = Size{};
}

void LayoutModel::beginGesture() {
	gestureStart_ = snapshot();
	inGesture_ = true;
}

void LayoutModel::endGesture() {
	if (!inGesture_) return;
	inGesture_ = false;
	if (!(snapshot() == gestureStart_)) {
		undo_.push_back(gestureStart_);
		redo_.clear();
	}
}

void LayoutModel::undo() {
	if (undo_.empty()) return;
	redo_.push_back(snapshot());
	const Snapshot s = undo_.back();
	undo_.pop_back();
	surface_ = s.surface;
	overrides_ = s.overrides;
}

void LayoutModel::redo() {
	if (redo_.empty()) return;
	undo_.push_back(snapshot());
	const Snapshot s = redo_.back();
	redo_.pop_back();
	surface_ = s.surface;
	overrides_ = s.overrides;
}

std::string LayoutModel::hitTest(double sx, double sy) const {
	const Footprint* best = nullptr;
	for (const auto& f : footprints_) {
		if (!rectOf(f.id).contains(sx, sy)) continue;
		if (!best || f.z > best->z) best = &f;
	}
	return best ? best->id : std::string();
}

std::vector<Issue> LayoutModel::validate(double safeMargin) const {
	std::vector<Issue> issues;
	const Rect surf{0, 0, static_cast<double>(surface_.w), static_cast<double>(surface_.h)};
	const Rect safe{safeMargin, safeMargin, surf.w - 2 * safeMargin, surf.h - 2 * safeMargin};

	for (const auto& f : footprints_) {
		const Rect r = rectOf(f.id);
		const bool ctrl = f.kind == Kind::Control;
		const double inside = intersectionArea(r, surf);
		if (inside <= kEps) {
			issues.push_back({IssueType::OffSurface, f.id, "", ctrl, false, f.label() + " is entirely outside the target surface"});
		} else if (inside < r.w * r.h - kEps) {
			issues.push_back({IssueType::PartiallyOffSurface, f.id, "", ctrl, false,
				f.label() + " extends past the target surface" + (ctrl ? " (control hit target clipped)" : "")});
		} else if (r.x < safe.x - kEps || r.y < safe.y - kEps || r.right() > safe.right() + kEps || r.bottom() > safe.bottom() + kEps) {
			issues.push_back({IssueType::SafeMargin, f.id, "", false, false,
				f.label() + " is inside the " + std::to_string(static_cast<int>(safeMargin)) + " px safe margin"});
		}
	}

	for (size_t i = 0; i < footprints_.size(); ++i) {
		for (size_t j = i + 1; j < footprints_.size(); ++j) {
			const auto& a = footprints_[i];
			const auto& b = footprints_[j];
			const Rect ca{a.canonX, a.canonY, a.w, a.h};
			const Rect cb{b.canonX, b.canonY, b.w, b.h};
			if (intersectionArea(rectOf(a.id), rectOf(b.id)) <= 0.0) continue;
			const bool ctrl = a.kind == Kind::Control || b.kind == Kind::Control;
			Issue is{IssueType::Collision, a.id, b.id, ctrl, intersectionArea(ca, cb) > 0.0, ""};
			is.message = a.label() + " overlaps " + b.label() + (is.preexisting ? " (canonical overlap)" : "") +
				(ctrl ? " - control hit target obscured" : "");
			issues.push_back(is);
		}
	}
	return issues;
}

// ---- blueprint reference ------------------------------------------------------------
BlueprintLoad parseBlueprintRegions(const std::string& text) {
	using nlohmann::json;
	BlueprintLoad out;
	auto fail = [&](const std::string& m) { out.errors.push_back(m); };
	json root = json::parse(text, nullptr, false);
	if (root.is_discarded() || !root.is_object()) { fail("blueprint regions: corrupt JSON"); return out; }
	if (!root.contains("blueprintId") || root["blueprintId"] != "ecopunk-hud-blueprint") fail("blueprintId must be \"ecopunk-hud-blueprint\"");
	if (!root.contains("canvas") || !root["canvas"].is_object() || root["canvas"].value("width", 0) != 1280 || root["canvas"].value("height", 0) != 720)
		fail("canvas must be 1280x720");
	if (!root.contains("regions") || !root["regions"].is_array()) { fail("missing \"regions\" array"); return out; }
	struct Row { int index; Footprint f; };
	std::vector<Row> rows;
	std::set<std::string> seen;
	size_t i = 0;
	for (const auto& r : root["regions"]) {
		const std::string where = "regions[" + std::to_string(i++) + "]";
		if (!r.is_object() || !r.contains("id") || !r["id"].is_string()) { fail(where + ": missing id"); continue; }
		const std::string id = r["id"].get<std::string>();
		if (!seen.insert(id).second) { fail(where + ": duplicate id " + id); continue; }
		if (!r.contains("px") || !r["px"].is_array() || r["px"].size() != 4) { fail(where + " (" + id + "): px must be [x,y,w,h]"); continue; }
		double v[4];
		bool good = true;
		for (int k = 0; k < 4; ++k) {
			if (!r["px"][k].is_number()) { good = false; break; }
			v[k] = r["px"][k].get<double>();
		}
		if (!good || !(v[2] > 0) || !(v[3] > 0) || !std::isfinite(v[0]) || !std::isfinite(v[1])) { fail(where + " (" + id + "): invalid px"); continue; }
		Footprint f;
		f.id = id;
		f.canonX = v[0]; f.canonY = v[1]; f.w = v[2]; f.h = v[3];
		const std::string role = r.value("role", std::string());
		f.kind = id == "media_viewport" ? Kind::Viewport : (role == "Controls" ? Kind::Control : Kind::Functional);
		f.conditional = !r.value("production", true);
		f.displayName = r.value("displayName", std::string());
		f.scope = r.value("scope", std::string());
		rows.push_back({r.value("index", static_cast<int>(rows.size()) + 1), std::move(f)});
	}
	if (!out.errors.empty()) return out;
	std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.index < b.index; });
	int z = 1;
	for (auto& row : rows) {
		row.f.z = row.f.kind == Kind::Viewport ? 0 : z++;
		out.footprints.push_back(std::move(row.f));
	}
	out.ok = !out.footprints.empty();
	if (!out.ok) fail("no regions");
	return out;
}

// ---- persistence ---------------------------------------------------------------------
std::string LayoutModel::toJson() const {
	using nlohmann::json;
	json root;
	root["format"] = kFormatId;
	root["version"] = kFormatVersion;
	root["profileName"] = profileName_;
	root["surface"] = {{"width", surface_.w}, {"height", surface_.h}};
	json placements = json::array();
	for (const auto& f : footprints_) { // catalog order -> deterministic output
		auto it = overrides_.find(f.id);
		if (it == overrides_.end()) continue;
		placements.push_back({{"regionId", f.id}, {"x", it->second.first}, {"y", it->second.second}});
	}
	root["placements"] = placements;
	return root.dump(2) + "\n";
}

LoadResult LayoutModel::loadJson(const std::string& text, const SurfaceLimits& limits) {
	using nlohmann::json;
	LoadResult res;
	auto fail = [&](const std::string& m) { res.errors.push_back(m); };

	json root = json::parse(text, nullptr, /*allow_exceptions=*/false);
	if (root.is_discarded()) {
		fail("corrupt JSON: file could not be parsed");
		return res;
	}
	if (!root.is_object()) {
		fail("root must be a JSON object");
		return res;
	}

	if (!root.contains("format") || !root["format"].is_string()) fail("missing required field \"format\"");
	else if (root["format"].get<std::string>() != kFormatId)
		fail("unrecognized format \"" + root["format"].get<std::string>() + "\" (expected \"" + kFormatId + "\")");

	if (!root.contains("version") || !root["version"].is_number_integer()) fail("missing required integer field \"version\"");
	else if (root["version"].get<long long>() != kFormatVersion)
		fail("unsupported version " + std::to_string(root["version"].get<long long>()) + " (this tool reads version " + std::to_string(kFormatVersion) + ")");

	std::string name;
	if (!root.contains("profileName") || !root["profileName"].is_string()) fail("missing required string field \"profileName\"");
	else {
		name = root["profileName"].get<std::string>();
		if (name.empty() || name.size() > 64) fail("\"profileName\" must be 1..64 characters");
	}

	Size surf;
	if (!root.contains("surface") || !root["surface"].is_object()) fail("missing required object field \"surface\"");
	else {
		const json& s = root["surface"];
		for (const char* key : {"width", "height"}) {
			if (!s.contains(key) || !s[key].is_number_integer()) {
				fail(std::string("surface.") + key + " must be an integer");
				continue;
			}
			const long long v = s[key].get<long long>();
			if (v < limits.minDim || v > limits.maxDim) {
				fail(std::string("surface.") + key + " " + std::to_string(v) + " outside " + std::to_string(limits.minDim) + ".." + std::to_string(limits.maxDim));
				continue;
			}
			(std::string(key) == "width" ? surf.w : surf.h) = static_cast<int>(v);
		}
	}

	std::map<std::string, std::pair<double, double>> ov;
	if (!root.contains("placements") || !root["placements"].is_array()) fail("missing required array field \"placements\"");
	else {
		std::set<std::string> seen;
		size_t idx = 0;
		for (const auto& p : root["placements"]) {
			const std::string where = "placements[" + std::to_string(idx++) + "]";
			if (!p.is_object()) { fail(where + " must be an object"); continue; }
			if (!p.contains("regionId") || !p["regionId"].is_string()) { fail(where + ": missing string \"regionId\""); continue; }
			const std::string id = p["regionId"].get<std::string>();
			const Footprint* f = find(id);
			if (!f) { fail(where + ": unknown region ID \"" + id + "\" (not remapped)"); continue; }
			if (!seen.insert(id).second) { fail(where + ": duplicate placement for \"" + id + "\""); continue; }
			if (f->policy == Policy::Locked) { fail(where + ": region \"" + id + "\" is locked"); continue; }
			bool coordsOk = true;
			double xy[2] = {0, 0};
			int k = 0;
			for (const char* key : {"x", "y"}) {
				if (!p.contains(key) || !p[key].is_number()) {
					fail(where + " (" + id + "): missing numeric \"" + key + "\"");
					coordsOk = false;
				} else {
					const double v = p[key].get<double>();
					if (!std::isfinite(v) || std::fabs(v) > kMaxCoordinate) {
						fail(where + " (" + id + "): \"" + key + "\" out of range");
						coordsOk = false;
					} else xy[k] = v;
				}
				++k;
			}
			if (!coordsOk) continue;
			if (std::fabs(xy[0] - f->canonX) < kEps && std::fabs(xy[1] - f->canonY) < kEps) continue; // equals canonical: no override
			ov[id] = {xy[0], xy[1]};
		}
	}

	if (!res.errors.empty()) return res;

	pushUndo();
	surface_ = surf;
	overrides_ = std::move(ov);
	profileName_ = name;
	res.ok = true;
	return res;
}

} // namespace hudlayout
