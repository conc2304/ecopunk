#include "LayoutComposerView.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace hudlayout;
namespace fs = std::filesystem;

const char* LayoutComposerView::kShellRow = "__shell__";

namespace {

const ofColor kBg(14, 17, 16);
const ofColor kPanel(10, 12, 12);
const ofColor kText(222, 232, 226);
const ofColor kDim(130, 145, 138);
const ofColor kFunctional(70, 190, 160);
const ofColor kControl(235, 175, 70);
const ofColor kViewport(90, 140, 230);
const ofColor kWarn(255, 150, 40);
const ofColor kCritical(255, 70, 70);

std::string fmt(double v) {
	char b[32];
	std::snprintf(b, sizeof(b), "%.2f", v);
	std::string s = b;
	while (!s.empty() && s.back() == '0') s.pop_back();
	if (!s.empty() && s.back() == '.') s.pop_back();
	return s;
}

std::string sanitizeFileStem(const std::string& name) {
	std::string out;
	for (char c : name) {
		if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') out += c;
		else if (c == ' ') out += '-';
	}
	return out.empty() ? "untitled" : out;
}

const char* kindName(Kind k) {
	switch (k) {
		case Kind::Control: return "control";
		case Kind::Viewport: return "media viewport";
		default: return "functional";
	}
}

ofColor kindColor(Kind k) {
	switch (k) {
		case Kind::Control: return kControl;
		case Kind::Viewport: return kViewport;
		default: return kFunctional;
	}
}

} // namespace

void LayoutComposerView::setup(std::vector<Footprint> footprints, const std::string& sourceLabel) {
	sourceLabel_ = sourceLabel;
	model_.setFootprints(std::move(footprints));
	viewFitted_ = false;
	selected_.clear();
	refreshFileList();
}

// ---- persistence ----------------------------------------------------------------
std::string LayoutComposerView::experimentsDir() const {
	if (const char* env = std::getenv("HUD_COMPOSER_DIR")) return env;
	std::error_code ec;
	fs::path p = fs::absolute(ofFilePath::getCurrentExeDir(), ec);
	for (int i = 0; i < 12 && !p.empty(); ++i) {
		fs::path candidate = p / "tools" / "hud-layout-composer" / "experiments";
		if (fs::is_directory(candidate, ec)) return candidate.string();
		if (p == p.parent_path()) break;
		p = p.parent_path();
	}
	return "";
}

void LayoutComposerView::refreshFileList() {
	files_.clear();
	const std::string dir = experimentsDir();
	std::error_code ec;
	if (!dir.empty() && fs::is_directory(dir, ec)) {
		for (const auto& e : fs::directory_iterator(dir, ec)) {
			if (e.is_regular_file() && e.path().extension() == ".json") files_.push_back(e.path().filename().string());
		}
	}
	std::sort(files_.begin(), files_.end());
	if (fileIndex_ >= static_cast<int>(files_.size())) fileIndex_ = files_.empty() ? -1 : 0;
	if (fileIndex_ < 0 && !files_.empty()) fileIndex_ = 0;
}

bool LayoutComposerView::saveCurrent() {
	const std::string dir = experimentsDir();
	if (dir.empty()) {
		setMessage("Save failed: tools/hud-layout-composer/experiments/ not found (set HUD_COMPOSER_DIR)", true);
		return false;
	}
	const std::string name = sanitizeFileStem(model_.profileName()) + ".json";
	std::ofstream out(fs::path(dir) / name, std::ios::binary | std::ios::trunc);
	if (!out) {
		setMessage("Save failed: cannot write " + name, true);
		return false;
	}
	out << model_.toJson();
	out.close();
	std::ofstream last(fs::path(dir) / ".last-experiment", std::ios::trunc);
	last << name;
	refreshFileList();
	auto it = std::find(files_.begin(), files_.end(), name);
	if (it != files_.end()) fileIndex_ = static_cast<int>(it - files_.begin());
	setMessage("Saved " + name, false);
	return true;
}

bool LayoutComposerView::loadFile(const std::string& fileName) {
	const std::string dir = experimentsDir();
	if (dir.empty() || fileName.find('/') != std::string::npos || fileName.find("..") != std::string::npos) {
		setMessage("Load failed: invalid file name or experiments directory", true);
		return false;
	}
	std::ifstream in(fs::path(dir) / fileName, std::ios::binary);
	if (!in) {
		setMessage("Load failed: cannot read " + fileName, true);
		return false;
	}
	std::stringstream ss;
	ss << in.rdbuf();
	LoadResult r = model_.loadJson(ss.str(), limits_);
	if (!r.ok) {
		std::string m = "Load rejected (" + std::to_string(r.errors.size()) + " error" + (r.errors.size() == 1 ? "" : "s") + "): " + r.errors[0];
		setMessage(m, true);
		for (const auto& e : r.errors) ofLogWarning("LayoutComposer") << fileName << ": " << e;
		return false;
	}
	std::ofstream last(fs::path(dir) / ".last-experiment", std::ios::trunc);
	last << fileName;
	viewFitted_ = false;
	setMessage("Loaded " + fileName, false);
	return true;
}

bool LayoutComposerView::exportProductionProfile() {
	if (!catalog_) { setMessage("Export unavailable: no region catalog", true); return false; }
	const Size surf = model_.surface();
	if (surf.w != hudpresent::kLayoutSurfaceWidth || surf.h != hudpresent::kLayoutSurfaceHeight) {
		setMessage("Not exportable: Stage 1 production profiles are fixed at 1280x720 (this surface is " + std::to_string(surf.w) + "x" +
			std::to_string(surf.h) + "). Re-author on 1280x720.", true);
		return false;
	}
	hudpresent::HudLayoutProfile p;
	for (char c : model_.profileName()) {
		if (std::isalnum(static_cast<unsigned char>(c))) p.profileId += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		else if (c == '-' || c == '_' || c == '.' || c == ' ') p.profileId += (c == ' ' ? '-' : c);
	}
	while (!p.profileId.empty() && !std::isalnum(static_cast<unsigned char>(p.profileId[0]))) p.profileId.erase(0, 1);
	if (p.profileId.size() > 64) p.profileId.resize(64);
	p.displayName = model_.profileName().substr(0, 64);
	for (const auto& f : model_.footprints()) {
		if (!model_.isOverridden(f.id)) continue;
		const auto pos = model_.positionOf(f.id);
		p.placements.push_back({f.id, static_cast<float>(pos.first), static_cast<float>(pos.second)});
	}
	const std::string json = hudpresent::serializeLayoutProfile(p);
	const auto check = hudpresent::parseLayoutProfile(json, *catalog_); // the SAME validator production uses
	if (!check.ok) {
		for (const auto& e : check.errors) ofLogWarning("LayoutComposer") << "export rejected: " << e;
		setMessage("Not exportable (" + std::to_string(check.errors.size()) + "): " + check.errors[0], true);
		return false;
	}
	std::error_code ec;
	fs::path dir;
	fs::path d = fs::absolute(ofFilePath::getCurrentExeDir(), ec);
	for (int i = 0; i < 12 && !d.empty(); ++i) {
		if (fs::is_directory(d / "assets" / "hud", ec)) { dir = d / "assets" / "hud" / "layout-profiles"; break; }
		if (d == d.parent_path()) break;
		d = d.parent_path();
	}
	if (dir.empty()) { setMessage("Export failed: assets/hud not found", true); return false; }
	fs::create_directories(dir, ec);
	std::ofstream out(dir / (p.profileId + ".json"), std::ios::binary | std::ios::trunc);
	if (!out) { setMessage("Export failed: cannot write " + p.profileId + ".json", true); return false; }
	out << json;
	setMessage("Exported production profile " + p.profileId + ".json (" + std::to_string(p.placements.size()) + " placements)", false);
	return true;
}

void LayoutComposerView::restoreLastSession() {
	if (restored_) return;
	restored_ = true;
	const std::string dir = experimentsDir();
	if (dir.empty()) return;
	std::ifstream last(fs::path(dir) / ".last-experiment");
	std::string name;
	if (last && std::getline(last, name) && !name.empty()) loadFile(name);
}

std::string LayoutComposerView::screenshotFileName() const {
	return "captures/layout_composer_" + sanitizeFileStem(model_.profileName()) + "_" + std::to_string(model_.surface().w) + "x" +
		std::to_string(model_.surface().h) + ".png";
}

// ---- helpers --------------------------------------------------------------------------
void LayoutComposerView::setMessage(const std::string& m, bool error) {
	message_ = m;
	messageError_ = error;
}

void LayoutComposerView::fitView() {
	const ofRectangle v = viewRect();
	view_.fit(model_.surface(), Rect{v.x, v.y, v.width, v.height}, 24.0);
	fittedFor_ = model_.surface();
	viewFitted_ = true;
}

void LayoutComposerView::applySurface(int w, int h) {
	std::string err;
	if (!model_.setSurface(w, h, limits_, &err)) {
		setMessage(err, true);
		return;
	}
	fitView();
	setMessage("Surface set to " + std::to_string(w) + "x" + std::to_string(h) + " px (regions not moved or scaled)", false);
}

void LayoutComposerView::syncFields() {
	auto set = [&](FieldId id, const std::string& v) {
		if (focus_ != id) fieldText_[static_cast<int>(id)] = v;
	};
	set(FieldId::Profile, model_.profileName());
	set(FieldId::SurfW, std::to_string(model_.surface().w));
	set(FieldId::SurfH, std::to_string(model_.surface().h));
	const Footprint* f = model_.find(selected_);
	if (f) {
		const auto p = model_.positionOf(f->id);
		set(FieldId::PosX, fmt(p.first));
		set(FieldId::PosY, fmt(p.second));
	} else {
		set(FieldId::PosX, "");
		set(FieldId::PosY, "");
	}
}

void LayoutComposerView::commitField() {
	const FieldId id = focus_;
	const std::string text = fieldText_[static_cast<int>(id)];
	focus_ = FieldId::None;
	switch (id) {
		case FieldId::Profile: {
			if (text.empty() || text.size() > 64) {
				setMessage("Profile name must be 1..64 characters (kept previous name)", true);
				return;
			}
			model_.setProfileName(text);
			setMessage("Profile name set", false);
			return;
		}
		case FieldId::SurfW:
		case FieldId::SurfH: {
			const bool isW = id == FieldId::SurfW;
			ParsedDimension d = parseDimension(text, isW ? "Width" : "Height", limits_);
			if (!d.ok) {
				setMessage(d.error + " (kept " + std::to_string(isW ? model_.surface().w : model_.surface().h) + ")", true);
				return;
			}
			applySurface(isW ? d.value : model_.surface().w, isW ? model_.surface().h : d.value);
			return;
		}
		case FieldId::PosX:
		case FieldId::PosY: {
			const Footprint* f = model_.find(selected_);
			if (!f) return;
			char* end = nullptr;
			const double v = std::strtod(text.c_str(), &end);
			if (text.empty() || end == text.c_str() || *end != '\0' || !std::isfinite(v)) {
				setMessage("Position must be a finite number of pixels (kept previous value)", true);
				return;
			}
			const auto cur = model_.positionOf(f->id);
			std::string err;
			const bool isX = id == FieldId::PosX;
			if (!model_.setPosition(f->id, isX ? v : cur.first, isX ? cur.second : v, &err)) {
				setMessage(err, true);
				return;
			}
			setMessage(f->label() + " moved (size unchanged)", false);
			return;
		}
		default: return;
	}
}

void LayoutComposerView::cancelField() {
	focus_ = FieldId::None;
}

// ---- input --------------------------------------------------------------------------------
bool LayoutComposerView::mousePressed(int x, int y, int button) {
	lastMouseX_ = x;
	lastMouseY_ = y;
	if (focus_ != FieldId::None) {
		// clicking anywhere commits the active field first (invalid input is rejected without corrupting state)
		bool onSameField = false;
		for (auto& fh : fieldHits_) if (fh.first.inside(x, y) && fh.second == focus_) onSameField = true;
		if (!onSameField) commitField();
	}
	for (auto& fh : fieldHits_) {
		if (fh.first.inside(x, y)) {
			if ((fh.second == FieldId::PosX || fh.second == FieldId::PosY) && !model_.find(selected_)) return true;
			focus_ = fh.second;
			fieldFresh_ = true;
			return true;
		}
	}
	for (auto& b : buttons_) {
		if (b.enabled && b.rect.inside(x, y)) {
			b.action();
			return true;
		}
	}
	for (auto& rh : rowHits_) {
		if (rh.first.inside(x, y)) {
			selected_ = rh.second;
			return true;
		}
	}
	if (!viewRect().inside(x, y) && !issueRect().inside(x, y)) return true;
	if (!viewRect().inside(x, y)) return true;

	if (button == 1 || button == 2) {
		panning_ = true;
		return true;
	}
	const auto s = view_.toSurface(x, y);
	const std::string hit = model_.hitTest(s.first, s.second);
	selected_ = hit;
	if (!hit.empty()) {
		const Footprint* f = model_.find(hit);
		if (f && f->policy == Policy::Movable) {
			const Rect r = model_.rectOf(hit);
			grabDX_ = s.first - r.x; // pointer-to-surface conversion keeps the grab point fixed under any zoom
			grabDY_ = s.second - r.y;
			model_.beginGesture();
			dragging_ = true;
		}
	}
	return true;
}

bool LayoutComposerView::mouseDragged(int x, int y, int) {
	if (panning_) {
		view_.panBy(x - lastMouseX_, y - lastMouseY_);
	} else if (dragging_) {
		const auto s = view_.toSurface(x, y);
		model_.setPosition(selected_, s.first - grabDX_, s.second - grabDY_, nullptr, /*recordUndo=*/false);
	}
	lastMouseX_ = x;
	lastMouseY_ = y;
	return true;
}

bool LayoutComposerView::mouseReleased(int, int, int) {
	if (dragging_) model_.endGesture();
	dragging_ = false;
	panning_ = false;
	return true;
}

bool LayoutComposerView::mouseScrolled(int x, int y, float scrollY) {
	if (!viewRect().inside(x, y)) return false;
	view_.zoomAt(std::exp(scrollY * 0.08), x, y);
	return true;
}

bool LayoutComposerView::keyPressed(int key) {
	if (focus_ != FieldId::None) {
		std::string& t = fieldText_[static_cast<int>(focus_)];
		if (key == OF_KEY_RETURN || key == '\n') {
			commitField();
		} else if (key == OF_KEY_ESC) {
			cancelField();
			setMessage("Edit cancelled", false);
		} else if (key == OF_KEY_TAB) {
			const FieldId order[] = {FieldId::Profile, FieldId::SurfW, FieldId::SurfH, FieldId::PosX, FieldId::PosY};
			int i = 0;
			for (; i < 5; ++i) if (order[i] == focus_) break;
			commitField();
			FieldId next = order[(i + 1) % 5];
			if ((next == FieldId::PosX || next == FieldId::PosY) && !model_.find(selected_)) next = FieldId::Profile;
			focus_ = next;
			fieldFresh_ = true;
		} else if (key == OF_KEY_BACKSPACE || key == OF_KEY_DEL) {
			if (fieldFresh_) t.clear();
			else if (!t.empty()) t.pop_back();
			fieldFresh_ = false;
		} else if (key >= 32 && key <= 126) {
			const bool numeric = focus_ != FieldId::Profile;
			const bool allowed = numeric ? (std::isdigit(key) || key == '.' || key == '-' || key == '+' || key == 'e' || key == 'E')
				: (std::isalnum(key) || key == ' ' || key == '-' || key == '_' || key == '.');
			if (allowed && t.size() < 64) {
				if (fieldFresh_) t.clear();
				t += static_cast<char>(key);
				fieldFresh_ = false;
			}
		}
		return true;
	}

	const Footprint* f = model_.find(selected_);
	const bool shift = ofGetKeyPressed(OF_KEY_SHIFT);
	const double step = shift ? 10.0 : 1.0;
	auto nudge = [&](double dx, double dy) {
		if (!f || f->policy != Policy::Movable) return;
		const auto p = model_.positionOf(f->id);
		model_.setPosition(f->id, p.first + dx, p.second + dy);
	};
	switch (key) {
		case OF_KEY_LEFT: nudge(-step, 0); return true;
		case OF_KEY_RIGHT: nudge(step, 0); return true;
		case OF_KEY_UP: nudge(0, -step); return true;
		case OF_KEY_DOWN: nudge(0, step); return true;
		case 'u': model_.undo(); setMessage("Undo", false); return true;
		case 'y': model_.redo(); setMessage("Redo", false); return true;
		case '0': fitView(); return true;
		case OF_KEY_DEL:
		case OF_KEY_BACKSPACE:
			if (f) { model_.resetRegion(f->id); setMessage(f->label() + " reset to canonical", false); }
			return true;
		default: return true; // all other Studio shortcuts are inert while the composer is open
	}
}

// ---- drawing -----------------------------------------------------------------------------
void LayoutComposerView::addButton(const std::string& label, float x, float y, float w, std::function<void()> action, bool enabled) {
	Button b;
	b.label = label;
	b.rect = ofRectangle(x, y, w, 20);
	b.action = std::move(action);
	b.enabled = enabled;
	ofSetColor(enabled ? ofColor(38, 56, 50) : ofColor(24, 28, 27));
	ofDrawRectangle(b.rect);
	ofNoFill();
	ofSetColor(enabled ? ofColor(90, 150, 130) : ofColor(50, 56, 54));
	ofDrawRectangle(b.rect);
	ofFill();
	ofSetColor(enabled ? kText : kDim);
	ofDrawBitmapString(label, x + 6, y + 14);
	buttons_.push_back(std::move(b));
}

void LayoutComposerView::drawField(FieldId id, float x, float y, float w, const std::string& label) {
	ofDrawBitmapString(label, x, y + 14);
	const float lx = x + static_cast<float>(label.size()) * 8.0f + 6.0f;
	ofRectangle r(lx, y, w - (lx - x), 20);
	const bool focused = focus_ == id;
	ofSetColor(focused ? ofColor(30, 52, 60) : ofColor(20, 24, 23));
	ofDrawRectangle(r);
	ofNoFill();
	ofSetColor(focused ? ofColor(120, 210, 255) : ofColor(70, 85, 80));
	ofDrawRectangle(r);
	ofFill();
	ofSetColor(kText);
	std::string t = fieldText_[static_cast<int>(id)];
	if (focused && !fieldFresh_ && (ofGetFrameNum() / 30) % 2 == 0) t += "_";
	const size_t maxChars = static_cast<size_t>(r.width / 8.0f) - 1;
	if (t.size() > maxChars) t = t.substr(t.size() - maxChars);
	if (focused && fieldFresh_) {
		ofSetColor(60, 110, 150);
		ofDrawRectangle(r.x + 3, r.y + 3, std::min<float>(r.width - 6, t.size() * 8.0f + 2), 14);
		ofSetColor(kText);
	}
	ofDrawBitmapString(t, r.x + 4, r.y + 14);
	fieldHits_.push_back({r, id});
}

void LayoutComposerView::drawDashedRect(const ofRectangle& r, float dash) {
	auto seg = [&](float x0, float y0, float x1, float y1) {
		const float len = std::hypot(x1 - x0, y1 - y0);
		const int n = std::max(1, static_cast<int>(len / (dash * 2)));
		for (int i = 0; i < n; ++i) {
			const float a = (i * 2.0f * dash) / len, b = std::min(1.0f, (i * 2.0f * dash + dash) / len);
			ofDrawLine(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b, y0 + (y1 - y0) * b);
		}
	};
	seg(r.x, r.y, r.getRight(), r.y);
	seg(r.getRight(), r.y, r.getRight(), r.getBottom());
	seg(r.getRight(), r.getBottom(), r.x, r.getBottom());
	seg(r.x, r.getBottom(), r.x, r.y);
}

void LayoutComposerView::draw() {
	if (!viewFitted_ || !(fittedFor_ == model_.surface())) {
		// A surface size change re-fits the view (view-only transform); region coordinates are untouched.
		if (!viewFitted_ || !(fittedFor_ == model_.surface())) fitView();
	}
	syncFields();
	buttons_.clear();
	rowHits_.clear();
	fieldHits_.clear();
	const auto issues = model_.validate(kSafeMargin);

	ofPushStyle();
	ofEnableAlphaBlending();
	ofFill();
	ofSetColor(kBg);
	ofDrawRectangle(0, 0, 1280, 720);
	drawView(issues);
	// panels drawn after the view so any view overflow is masked (no scissor / GL state dependence)
	drawSidebar(issues);
	drawInspector(issues);
	drawIssueStrip(issues);
	ofSetColor(kBg);
	ofDrawRectangle(250, 0, 680, 24);
	ofSetColor(kText);
	char hdr[160];
	std::snprintf(hdr, sizeof(hdr), "LAYOUT COMPOSER (experimental) | %dx%d px (%s) | zoom %d%%",
		model_.surface().w, model_.surface().h, aspectRatioText(model_.surface().w, model_.surface().h).c_str(),
		static_cast<int>(view_.scale() * 100.0 + 0.5));
	ofDrawBitmapString(hdr, 256, 16);
	ofPopStyle();
}

void LayoutComposerView::drawView(const std::vector<Issue>& issues) {
	const Size surf = model_.surface();
	const auto tl = view_.toScreen(0, 0);
	const auto br = view_.toScreen(surf.w, surf.h);
	const ofRectangle sr(tl.first, tl.second, br.first - tl.first, br.second - tl.second);

	// target surface
	ofSetColor(24, 30, 29);
	ofDrawRectangle(sr);
	ofNoFill();
	ofSetLineWidth(2);
	ofSetColor(180, 200, 190);
	ofDrawRectangle(sr);
	ofSetLineWidth(1);
	// safe margin
	const auto m0 = view_.toScreen(kSafeMargin, kSafeMargin);
	const auto m1 = view_.toScreen(surf.w - kSafeMargin, surf.h - kSafeMargin);
	ofSetColor(90, 160, 220, 150);
	drawDashedRect(ofRectangle(m0.first, m0.second, m1.first - m0.first, m1.second - m0.second), 4);
	// canonical 1280x720 canvas / shell art outline (locked, never moves)
	{
		const auto c1 = view_.toScreen(1280, 720);
		ofSetColor(selected_ == kShellRow ? ofColor(255, 255, 255, 230) : ofColor(140, 140, 150, 130));
		drawDashedRect(ofRectangle(tl.first, tl.second, c1.first - tl.first, c1.second - tl.second), 6);
		ofFill();
		ofSetColor(140, 140, 150, 170);
		ofDrawBitmapString("canonical 1280x720 canvas / skin shell art (locked)", tl.first + 4, c1.second - 4);
		ofNoFill();
	}

	// issue lookup for outline colouring
	std::map<std::string, int> sev; // 0 none, 1 warning, 2 critical
	for (const auto& is : issues) {
		int s = is.critical ? 2 : 1;
		sev[is.regionId] = std::max(sev[is.regionId], s);
		if (!is.otherId.empty()) sev[is.otherId] = std::max(sev[is.otherId], s);
	}

	// regions in z order (viewport at the bottom, matching the production draw order)
	std::vector<const Footprint*> order;
	for (const auto& f : model_.footprints()) order.push_back(&f);
	std::stable_sort(order.begin(), order.end(), [](const Footprint* a, const Footprint* b) { return a->z < b->z; });
	for (const Footprint* f : order) {
		const Rect r = model_.rectOf(f->id);
		const auto a = view_.toScreen(r.x, r.y);
		const auto b = view_.toScreen(r.right(), r.bottom());
		const ofRectangle sr2(a.first, a.second, b.first - a.first, b.second - a.second);
		ofColor c = kindColor(f->kind);
		const bool sel = f->id == selected_;
		ofFill();
		ofSetColor(c.r, c.g, c.b, f->conditional ? 28 : 55);
		ofDrawRectangle(sr2);
		ofNoFill();
		const int s = sev.count(f->id) ? sev[f->id] : 0;
		ofSetLineWidth(sel ? 3 : 1.5f);
		if (s == 2) ofSetColor(kCritical);
		else if (s == 1) ofSetColor(kWarn);
		else ofSetColor(c.r, c.g, c.b, f->conditional ? 150 : 230);
		if (f->conditional && !sel && s == 0) drawDashedRect(sr2, 3);
		else ofDrawRectangle(sr2);
		if (sel) {
			ofSetColor(255);
			ofSetLineWidth(1);
			ofDrawRectangle(sr2.x - 3, sr2.y - 3, sr2.width + 6, sr2.height + 6);
		}
		ofSetLineWidth(1);
		ofFill();
		if (f->kind == Kind::Viewport) {
			// v3 mediaViewportMesh: 42 px bevel on the bottom-right corner (outline only; rounded corners not drawn)
			const float bv = 42.0f * static_cast<float>(view_.scale());
			ofSetColor(kBg);
			ofDrawTriangle(sr2.getRight(), sr2.getBottom() - bv, sr2.getRight(), sr2.getBottom(), sr2.getRight() - bv, sr2.getBottom());
			ofNoFill();
			ofSetColor(kViewport);
			ofDrawLine(sr2.getRight(), sr2.getBottom() - bv, sr2.getRight() - bv, sr2.getBottom());
			ofFill();
		}
		// label, clipped by character budget to the rectangle
		std::string label = f->label();
		const int chars = static_cast<int>(sr2.width / 8.0f) - 1;
		if (chars >= 3) {
			if (static_cast<int>(label.size()) > chars) label = label.substr(0, chars);
			ofSetColor(kText);
			ofDrawBitmapString(label, sr2.x + 3, sr2.y + 12);
			if (sr2.height > 30 && chars >= 8) {
				ofSetColor(kDim);
				ofDrawBitmapString(fmt(r.w) + "x" + fmt(r.h), sr2.x + 3, sr2.y + 25);
			}
		}
	}
	ofSetLineWidth(1);
	ofFill();
}

void LayoutComposerView::drawSidebar(const std::vector<Issue>& issues) {
	const ofRectangle sb = sidebarRect();
	ofSetColor(kPanel);
	ofDrawRectangle(sb);
	ofSetColor(kText);
	ofDrawBitmapString("REGIONS (" + std::to_string(model_.footprints().size()) + ") [M]ove [L]ock", 6, 16);

	std::map<std::string, int> sev;
	for (const auto& is : issues) {
		sev[is.regionId] = std::max(sev[is.regionId], is.critical ? 2 : 1);
		if (!is.otherId.empty()) sev[is.otherId] = std::max(sev[is.otherId], is.critical ? 2 : 1);
	}

	ofSetColor(kDim);
	ofDrawBitmapString("src: " + sourceLabel_.substr(0, 26), 6, 29);
	float y = 34;
	auto row = [&](const std::string& id, const std::string& text, const ofColor& col, int sv, bool moved) {
		ofRectangle r(0, y, sb.width, 16);
		if (id == selected_) {
			ofSetColor(40, 70, 64);
			ofDrawRectangle(r);
		}
		ofSetColor(col);
		ofDrawBitmapString(text, 6, y + 12);
		if (moved) { ofSetColor(120, 210, 255); ofDrawBitmapString("*", 236, y + 12); }
		if (sv) { ofSetColor(sv == 2 ? kCritical : kWarn); ofDrawBitmapString("!", 226, y + 12); }
		rowHits_.push_back({r, id});
		y += 16;
	};
	row(kShellRow, "[L] shell art (not a region)", kDim, 0, false);
	for (const auto& f : model_.footprints()) {
		std::string t = std::string(f.policy == Policy::Movable ? "[M] " : "[L] ") + f.label();
		if (t.size() > 27) t = t.substr(0, 27);
		ofColor c = kindColor(f.kind);
		if (f.conditional) c = ofColor(c.r * 0.6f, c.g * 0.6f, c.b * 0.6f);
		row(f.id, t, c, sev.count(f.id) ? sev[f.id] : 0, model_.isOverridden(f.id));
	}

	y += 8;
	ofSetColor(kDim);
	const char* help[] = {
		"teal=functional amber=control",
		"blue=viewport dashed=non-prod",
		"(blueprint v3: all 21 are prod)",
		"* moved   ! warning",
		"",
		"drag: move   wheel: zoom",
		"right/mid drag: pan  0: fit",
		"arrows: nudge 1px (shift 10)",
		"u undo  y redo  Del reset",
		"p screenshot  l close",
	};
	for (const char* h : help) {
		ofDrawBitmapString(h, 6, y + 12);
		y += 13;
	}
}

void LayoutComposerView::drawInspector(const std::vector<Issue>& issues) {
	const ofRectangle ip = inspectorRect();
	ofSetColor(kPanel);
	ofDrawRectangle(ip);
	const float x = ip.x + 10;
	const float w = ip.width - 20;
	float y = 8;
	ofSetColor(kText);
	ofDrawBitmapString("INSPECTOR", x, y + 10);
	y += 18;

	drawField(FieldId::Profile, x, y, w, "profile");
	y += 28;

	ofSetColor(kText);
	ofDrawBitmapString("TARGET SURFACE (px)", x, y + 10);
	y += 16;
	drawField(FieldId::SurfW, x, y, w / 2 - 4, "W");
	// second field needs its own x
	{
		const float x2 = x + w / 2 + 4;
		ofSetColor(kText);
		drawField(FieldId::SurfH, x2, y, w / 2 - 4, "H");
	}
	y += 26;
	{
		bool preset = false;
		for (const auto& p : surfacePresets()) if (p.w == model_.surface().w && p.h == model_.surface().h) preset = true;
		ofSetColor(kDim);
		ofDrawBitmapString("aspect " + aspectRatioText(model_.surface().w, model_.surface().h) + "  preset: " + (preset ? "yes" : "Custom") +
			"  limits " + std::to_string(limits_.minDim) + ".." + std::to_string(limits_.maxDim), x, y + 10);
	}
	y += 16;
	{
		float bx = x;
		int col = 0;
		for (const auto& p : surfacePresets()) {
			const float bw = w / 2 - 3;
			addButton(p.name, bx, y, bw, [this, p]() { applySurface(p.w, p.h); });
			col++;
			if (col % 2 == 0) { bx = x; y += 24; } else bx += bw + 6;
		}
		if (col % 2 == 1) y += 24;
	}

	ofSetColor(kText);
	y += 4;
	ofDrawBitmapString("SELECTED", x, y + 10);
	y += 16;
	const Footprint* f = model_.find(selected_);
	if (selected_ == kShellRow) {
		ofSetColor(kDim);
		ofDrawBitmapString("shell art: full-canvas 1280x720", x, y + 10); y += 13;
		ofDrawBitmapString("skin layer, not a region. LOCKED:", x, y + 10); y += 13;
		ofDrawBitmapString("not draggable, always at (0,0).", x, y + 10); y += 13;
	} else if (f) {
		ofSetColor(kText);
		ofDrawBitmapString(f->label(), x, y + 10); y += 14;
		ofSetColor(kDim);
		if (!f->displayName.empty()) { ofDrawBitmapString("id: " + f->id, x, y + 10); y += 13; }
		ofDrawBitmapString(std::string(kindName(f->kind)) + (f->conditional ? ", not in production" : ", production") +
			(f->policy == Policy::Locked ? ", LOCKED" : ", movable"), x, y + 10);
		y += 14;
		ofSetColor(kText);
		ofDrawBitmapString("W " + fmt(f->w) + "  H " + fmt(f->h) + " px  [locked]", x, y + 10);
		y += 16;
		drawField(FieldId::PosX, x, y, w / 2 - 4, "X");
		drawField(FieldId::PosY, x + w / 2 + 4, y, w / 2 - 4, "Y");
		y += 24;
		ofSetColor(kDim);
		ofDrawBitmapString("canonical x " + fmt(f->canonX) + "  y " + fmt(f->canonY), x, y + 10);
		y += 14;
		if (!f->note.empty()) {
			// wrap note at ~40 chars
			std::string n = f->note;
			while (!n.empty()) {
				std::string line = n.substr(0, 40);
				if (n.size() > 40) {
					const size_t sp = line.rfind(' ');
					if (sp != std::string::npos && sp > 10) line = line.substr(0, sp);
				}
				ofDrawBitmapString(line, x, y + 10);
				y += 12;
				n = n.substr(line.size());
				while (!n.empty() && n[0] == ' ') n.erase(0, 1);
			}
		}
		const std::string id = f->id;
		addButton("Reset selected", x, y + 2, w / 2 - 3, [this, id, name = f->label()]() { model_.resetRegion(id); setMessage(name + " reset to canonical", false); }, model_.isOverridden(id));
		y += 26;
	} else {
		ofSetColor(kDim);
		ofDrawBitmapString("click a region or a list row", x, y + 10);
		y += 16;
	}

	y = std::max(y, 392.0f);
	ofSetColor(kText);
	ofDrawBitmapString("LAYOUT", x, y + 10);
	y += 16;
	const float bw = w / 2 - 3;
	addButton("Reset all", x, y, bw, [this]() { model_.resetAllPlacements(); setMessage("All placements reset to canonical", false); }, model_.overrideCount() > 0);
	addButton("Load canonical", x + bw + 6, y, bw, [this]() { model_.loadCanonical(); fitView(); setMessage("Canonical 1280x720 arrangement loaded", false); });
	y += 24;
	addButton("Undo", x, y, bw, [this]() { model_.undo(); }, model_.canUndo());
	addButton("Redo", x + bw + 6, y, bw, [this]() { model_.redo(); }, model_.canRedo());
	y += 24;
	addButton("Fit view", x, y, bw, [this]() { fitView(); });
	addButton("Export profile", x + bw + 6, y, bw, [this]() { exportProductionProfile(); });
	y += 30;

	ofSetColor(kText);
	ofDrawBitmapString("EXPERIMENT FILES", x, y + 10);
	y += 16;
	ofSetColor(kDim);
	std::string fileLabel = fileIndex_ >= 0 && fileIndex_ < static_cast<int>(files_.size()) ? files_[fileIndex_] : "(none)";
	if (fileLabel.size() > 40) fileLabel = fileLabel.substr(0, 40);
	ofDrawBitmapString(fileLabel, x, y + 10);
	y += 16;
	addButton("<", x, y, 26, [this]() { refreshFileList(); if (!files_.empty()) fileIndex_ = (fileIndex_ + static_cast<int>(files_.size()) - 1) % static_cast<int>(files_.size()); });
	addButton(">", x + 30, y, 26, [this]() { refreshFileList(); if (!files_.empty()) fileIndex_ = (fileIndex_ + 1) % static_cast<int>(files_.size()); });
	addButton("Load", x + 62, y, 60, [this]() { if (fileIndex_ >= 0 && fileIndex_ < static_cast<int>(files_.size())) loadFile(files_[fileIndex_]); }, fileIndex_ >= 0);
	addButton("Save", x + 128, y, 60, [this]() { saveCurrent(); });
	y += 30;

	// status / message
	ofSetColor(messageError_ ? kCritical : ofColor(150, 220, 170));
	std::string m = message_;
	while (!m.empty() && y < 716) {
		std::string line = m.substr(0, 42);
		ofDrawBitmapString(line, x, y + 10);
		y += 12;
		m = m.substr(line.size());
	}
	(void)issues;
}

void LayoutComposerView::drawIssueStrip(const std::vector<Issue>& issues) {
	const ofRectangle r = issueRect();
	ofSetColor(kPanel);
	ofDrawRectangle(r);
	ofSetColor(kText);
	int crit = 0, warn = 0;
	for (const auto& i : issues) (i.critical ? crit : warn)++;
	ofDrawBitmapString("VALIDATION (non-blocking): " + std::to_string(crit) + " critical, " + std::to_string(warn) + " warning", r.x + 6, r.y + 14);
	float y = r.y + 28;
	int shown = 0;
	std::vector<const Issue*> sorted;
	for (const auto& i : issues) sorted.push_back(&i);
	std::stable_sort(sorted.begin(), sorted.end(), [](const Issue* a, const Issue* b) { return a->critical > b->critical; });
	for (const Issue* i : sorted) {
		if (shown >= 6) break;
		ofSetColor(i->critical ? kCritical : kWarn);
		std::string t = (i->critical ? "CRIT " : "WARN ") + i->message;
		if (t.size() > 82) t = t.substr(0, 82);
		ofDrawBitmapString(t, r.x + 6, y);
		y += 13;
		shown++;
	}
	if (static_cast<int>(sorted.size()) > shown) {
		ofSetColor(kDim);
		ofDrawBitmapString("... +" + std::to_string(sorted.size() - shown) + " more", r.x + 6, y);
	} else if (sorted.empty()) {
		ofSetColor(150, 220, 170);
		ofDrawBitmapString("no overflow, collisions, or safe-margin violations", r.x + 6, y);
	}
}
