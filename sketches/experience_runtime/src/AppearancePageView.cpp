#include "AppearancePageView.h"

#include "ofGraphics.h"
#include "ofImage.h"

#include <filesystem>
#include <map>
#include <memory>
#include <set>

namespace {

constexpr float kScale = 1.4f;

void text(const std::string& s, float x, float y, float scale = kScale) {
	ofPushMatrix();
	ofTranslate(x, y);
	ofScale(scale, scale);
	ofDrawBitmapString(s, 0, 8);
	ofPopMatrix();
}
std::string fit(const std::string& s, size_t maxChars) {
	return s.size() <= maxChars ? s : s.substr(0, maxChars - 2) + "..";
}

// Preview textures: loaded on first use for a visible tile, evicted when no longer visible.
// A path that does not exist (or fails to decode) is remembered as missing, so a theme without
// artwork costs one stat() and then draws its name-only fallback tile.
struct Preview {
	std::unique_ptr<ofImage> image; // null => missing
};
std::map<std::string, Preview>& cache() {
	static std::map<std::string, Preview> c;
	return c;
}
const ofImage* previewFor(const std::string& path) {
	if (path.empty()) return nullptr;
	auto& c = cache();
	auto it = c.find(path);
	if (it == c.end()) {
		Preview p;
		std::error_code ec;
		if (std::filesystem::exists(path, ec)) {
			auto img = std::make_unique<ofImage>();
			if (img->load(path)) p.image = std::move(img);
		}
		it = c.emplace(path, std::move(p)).first;
	}
	return it->second.image.get();
}
void keepOnly(const std::set<std::string>& visible) {
	auto& c = cache();
	for (auto it = c.begin(); it != c.end();) it = visible.count(it->first) ? std::next(it) : c.erase(it);
}

void button(const appearance::ControlView& c, float x, float y, float w) {
	ofFill();
	ofSetColor(c.focused ? (c.editing ? 70 : 38) : 22, c.focused ? (c.editing ? 78 : 56) : 28, c.focused ? 40 : 22, 255);
	ofDrawRectangle(x, y, w, 26);
	ofNoFill();
	ofSetLineWidth(c.focused ? 3.0f : 1.0f);
	ofSetColor(c.focused ? 255 : 120, c.focused ? 245 : 118, c.focused ? 200 : 105);
	ofDrawRectangle(x, y, w, 26);
	ofSetColor(c.disabled ? 150 : 240, c.disabled ? 148 : 235, c.disabled ? 130 : 210);
	std::string s = std::string(c.focused ? (c.editing ? "* " : "> ") : "  ") + c.label;
	if (!c.value.empty()) s += ": " + c.value;
	text(fit(s, size_t(w / (8.0f * kScale)) - 1), x + 6, y + 6);
}

// Where each non-tile control sits.
bool slot(appearance::Ctl::Kind k, float& x, float& y, float& w) {
	using K = appearance::Ctl::Kind;
	switch (k) {
		case K::Return: x = 40; y = 122; w = 150; return true;
		case K::FilterType: x = 206; y = 122; w = 230; return true;
		case K::FilterPeriod: x = 452; y = 122; w = 200; return true;
		case K::Resume: x = 668; y = 122; w = 336; return true;
		case K::Shuffle: x = 1020; y = 122; w = 220; return true;
		case K::LightStart: x = 40; y = 154; w = 300; return true;
		case K::DarkStart: x = 356; y = 154; w = 300; return true;
		case K::Save: x = 672; y = 154; w = 568; return true;
		case K::Prev: x = 40; y = 640; w = 300; return true;
		case K::Next: x = 940; y = 640; w = 300; return true;
		default: return false;
	}
}

void drawStatus(const appearance::Page& page, float y) {
	const auto& ctx = page.context();
	std::string msg = !page.message().empty() ? page.message() : ctx.status;
	if (msg.empty()) return;
	const bool failed = !page.message().empty() || ctx.statusFailed;
	ofSetColor(failed ? 255 : 225, failed ? 170 : 218, failed ? 140 : 190);
	text(fit((failed ? "!! " : "") + msg, 100), 40, y, 1.3f);
}

void drawFallback(float x, float y, float w, float h, const std::string& name) {
	ofFill();
	ofSetColor(30, 34, 30);
	ofDrawRectangle(x, y, w, h);
	ofNoFill();
	ofSetLineWidth(1.0f);
	ofSetColor(110, 108, 95);
	ofDrawRectangle(x, y, w, h);
	ofDrawLine(x, y, x + w, y + h);
	ofDrawLine(x + w, y, x, y + h);
	ofFill();
	ofSetColor(30, 34, 30);
	ofDrawRectangle(x + w / 2 - 70, y + h / 2 - 22, 140, 44);
	ofSetColor(235, 230, 205);
	text("NO PREVIEW", x + w / 2 - 44, y + h / 2 - 14, 1.3f);
	text(fit(name, 16), x + w / 2 - float(std::min<size_t>(name.size(), 16)) * 5.0f, y + h / 2 + 4, 1.3f);
}

void drawGallery(const appearance::Page& page) {
	const auto& ctx = page.context();
	ofSetColor(235, 230, 205);
	text("APPEARANCE", 40, 20, 2.0f);
	text(page.onScreenLine(), 40, 52, 1.5f);
	text(page.nextChangeLine(), 40, 74, 1.5f);
	ofSetColor(190, 184, 160);
	text(page.holdLine(), 40, 98, 1.2f);
	text("Installation-local time " + appearance::clockText(ctx.nowMinute), 940, 52, 1.2f);
	text(page.shuffleLine(), 720, 99, 1.0f);

	for (const auto& c : page.controls()) {
		float x, y, w;
		if (slot(c.ctl.kind, x, y, w)) button(c, x, y, w);
	}

	// Gallery grid: 3 columns x 2 rows.
	constexpr float kTileW = 384, kTileH = 214, kGap = 24, kRowGap = 8, kTop = 192;
	const auto tiles = page.tiles();
	std::set<std::string> visible;
	for (const auto& t : tiles) if (!t.theme.previewPath.empty()) visible.insert(t.theme.previewPath);
	keepOnly(visible);
	for (const auto& t : tiles) {
		const float x = 40 + t.col * (kTileW + kGap);
		const float y = kTop + t.row * (kTileH + kRowGap);
		ofFill();
		ofSetColor(t.focused ? 38 : 20, t.focused ? 56 : 24, t.focused ? 38 : 20);
		ofDrawRectangle(x, y, kTileW, kTileH);
		const float px = x + 24, py = y + 5, pw = 336, ph = 189;
		if (const ofImage* img = previewFor(t.theme.previewPath)) {
			ofSetColor(255);
			img->draw(px, py, pw, ph);
		} else {
			drawFallback(px, py, pw, ph, t.theme.label);
		}
		if (t.onScreen) { // text badge, not colour alone
			ofFill();
			ofSetColor(255, 245, 200);
			ofDrawRectangle(px, py, 108, 18);
			ofSetColor(10, 12, 10);
			text("ON SCREEN", px + 6, py + 4, 1.2f);
		}
		if (t.member) { // collection membership: bottom-right badge, independent of ON SCREEN (top-left) and the focus outline
			ofFill();
			ofSetColor(10, 12, 10, 235);
			ofDrawRectangle(px + pw - 118, py + ph - 20, 118, 20);
			ofNoFill();
			ofSetLineWidth(2.0f);
			ofSetColor(190, 235, 190);
			ofDrawRectangle(px + pw - 118, py + ph - 20, 118, 20);
			text("+ IN ROTATION", px + pw - 112, py + ph - 15, 1.1f);
		}
		ofNoFill();
		ofSetLineWidth(t.focused ? 4.0f : (t.onScreen ? 2.0f : 1.0f));
		ofSetColor(t.focused ? 255 : (t.onScreen ? 170 : 90), t.focused ? 245 : (t.onScreen ? 220 : 88), t.focused ? 200 : (t.onScreen ? 150 : 78));
		ofDrawRectangle(x, y, kTileW, kTileH);
		ofSetColor(240, 235, 210);
		text(std::string(t.focused ? "> " : "  ") + fit(t.theme.label, 30), x + 8, y + kTileH - 20, 1.4f);
	}
	if (tiles.empty()) {
		ofSetColor(190, 184, 160);
		text("No themes in this collection.", 40, 300, 1.6f);
	}
	// Pager text between the two pager buttons.
	ofSetColor(235, 230, 205);
	text("Page " + std::to_string(page.pageIndex() + 1) + " of " + std::to_string(page.pageCount()) + "   ("
		+ std::to_string(page.themeCount()) + " themes)", 540, 640, 1.4f);
	ofSetColor(190, 235, 190);
	text(std::string(appearance::collectionName(page.currentCollection())) + " rotation: " + std::to_string(page.rotationCount()) + " in", 540, 656, 1.1f);
	ofSetColor(190, 184, 160);
	text(fit(page.note(), 110), 40, 670, 1.2f);
	drawStatus(page, 684);
}

void drawDetail(const appearance::Page& page) {
	const auto t = page.detailTheme();
	if (!t) return;
	ofSetColor(235, 230, 205);
	text("APPEARANCE  >  " + t->label, 40, 20, 2.0f);
	text(page.onScreenLine(), 40, 56, 1.5f);
	// Larger preview (falls back to the tile thumbnail, then to the name-only panel).
	std::set<std::string> visible{t->largePath, t->previewPath};
	keepOnly(visible);
	const ofImage* img = previewFor(t->largePath);
	if (!img) img = previewFor(t->previewPath);
	if (img) { ofSetColor(255); img->draw(40, 100, 640, 360); }
	else drawFallback(40, 100, 640, 360, t->label);
	ofNoFill();
	ofSetLineWidth(1.0f);
	ofSetColor(120, 118, 105);
	ofDrawRectangle(40, 100, 640, 360);

	ofSetColor(240, 235, 210);
	text(t->label, 710, 100, 2.0f);
	text(std::string("Type: ") + appearance::presentationName(t->presentation), 710, 134);
	text(std::string("Eligible: ") + (t->light ? "LIGHT " : "") + (t->dark ? "DARK" : ""), 710, 158);
	text(page.detailOnScreen() ? "Status: ON SCREEN now" : "Status: not on screen", 710, 182);
	text(std::string(appearance::collectionName(page.currentCollection())) + " rotation: " + (page.isMember(t->id) ? "IN ROTATION" : "not in rotation"), 710, 200);
	ofSetColor(190, 184, 160);
	text("Use now applies it immediately and holds it until", 710, 232, 1.2f);
	text("the next changeover. Resume schedule ends it earlier.", 710, 250, 1.2f);
	text(fit(page.holdLine(), 62), 710, 274, 1.2f);
	text(page.nextChangeLine(), 710, 298, 1.2f);

	float y = 340;
	for (const auto& c : page.controls()) {
		button(c, 710, y, 380);
		y += 36;
	}
	ofSetColor(190, 184, 160);
	text(fit(page.note(), 130), 40, 670, 1.2f);
	drawStatus(page, 684);
}

} // namespace

void releaseAppearancePreviews() { cache().clear(); }

void drawAppearancePage(const appearance::Page& page) {
	ofPushStyle();
	ofEnableAlphaBlending();
	ofFill();
	ofSetColor(10, 12, 10, 255);
	ofDrawRectangle(0, 0, 1280, 720);
	ofNoFill();
	ofSetLineWidth(2.0f);
	ofSetColor(225, 218, 190);
	ofDrawRectangle(16, 8, 1248, 704);
	if (page.inDetail()) drawDetail(page); else drawGallery(page);
	// Footer hint is the same line in both views; the status line sits above it.
	ofSetColor(235, 230, 205);
	text(page.hint(), 40, 699, 1.2f);
	ofPopStyle();
}
