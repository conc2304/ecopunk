#pragma once

// HudCatalogOverlay — HUD-007 Stages 2/3. Draws HudCatalogModel inside the media viewport and owns
// the bounded thumbnail texture cache. Thumbnails are generated offline (tools/thumbnails); this only
// LOADS existing PNGs, at most kLoadsPerFrame per frame and only for visible tiles. Missing or
// unreadable files show a placeholder and are not retried until the catalog is opened again.

#include "HudCatalogModel.h"
#include "widgets/HudWidgetBase.h"

#include "ofFileUtils.h"
#include "ofGraphics.h"
#include "ofImage.h"
#include "ofRectangle.h"
#include "ofTexture.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace hudpresent {

class HudThumbnailCache {
public:
	static constexpr size_t kCapacity = 64; // 320x180 RGB each: about 11 MB at most
	static constexpr int kLoadsPerFrame = 2;

	void setRoot(const std::string& root) { root_ = root; clear(); }
	// Second tree searched when root_ has no image (device-local clips: assets/local/thumbnails).
	void setFallbackRoot(const std::string& root) { fallbackRoot_ = root; clear(); }
	void clear() { entries_.clear(); }
	// A new catalog opening: files that were missing are looked for again.
	void forgetMissing() {
		for (auto it = entries_.begin(); it != entries_.end();) it = it->second.texture ? std::next(it) : entries_.erase(it);
	}
	void beginFrame() { budget_ = kLoadsPerFrame; ++frame_; }

	// nullptr: missing, unreadable, or not loaded yet.
	const ofTexture* get(const std::string& key) {
		auto it = entries_.find(key);
		if (it == entries_.end()) {
			if (budget_ <= 0 || root_.empty()) return nullptr;
			--budget_;
			Entry e;
			std::string path = root_ + "/" + key + ".png";
			if (!ofFile::doesFileExist(path, false) && !fallbackRoot_.empty()) path = fallbackRoot_ + "/" + key + ".png";
			if (ofFile::doesFileExist(path, false)) {
				ofPixels pixels;
				if (ofLoadImage(pixels, path) && pixels.getWidth() > 0 && pixels.getWidth() <= 1024 && pixels.getHeight() <= 1024) {
					e.texture = std::make_unique<ofTexture>();
					e.texture->loadData(pixels);
					++loads_;
				}
			}
			it = entries_.emplace(key, std::move(e)).first;
			it->second.lastUsed = frame_;
			evict();
			it = entries_.find(key);
			if (it == entries_.end()) return nullptr;
		}
		it->second.lastUsed = frame_;
		return it->second.texture.get();
	}

	uint64_t loadCount() const { return loads_; }
	size_t textureCount() const {
		size_t n = 0;
		for (const auto& e : entries_) if (e.second.texture) ++n;
		return n;
	}
	size_t textureBytes() const {
		size_t n = 0;
		for (const auto& e : entries_) {
			if (e.second.texture) n += static_cast<size_t>(e.second.texture->getWidth() * e.second.texture->getHeight()) * 4u;
		}
		return n;
	}

private:
	struct Entry {
		std::unique_ptr<ofTexture> texture;
		uint64_t lastUsed = 0;
	};
	void evict() {
		while (entries_.size() > kCapacity) {
			auto oldest = entries_.begin();
			for (auto it = entries_.begin(); it != entries_.end(); ++it) {
				if (it->second.lastUsed < oldest->second.lastUsed) oldest = it;
			}
			entries_.erase(oldest);
		}
	}
	std::map<std::string, Entry> entries_;
	std::string root_;
	std::string fallbackRoot_;
	int budget_ = kLoadsPerFrame;
	uint64_t frame_ = 0, loads_ = 0;
};

inline std::string catalogText(const std::string& s, float width) {
	const size_t max = width > 0.0f ? static_cast<size_t>(width / 8.0f) : 0; // 8 px bitmap glyphs
	if (s.size() <= max) return s;
	return max > 2 ? s.substr(0, max - 2) + ".." : s.substr(0, max);
}

// Every colour comes from the active HUD palette: the backdrop is the theme's panel surface, which its
// text tokens are made to read on, so skins and minimal themes (dark or light) carry through.
inline void drawCatalogOverlay(const HudCatalogModel& model, const ofRectangle& viewport, const HudWidgetColors& colors,
	HudThumbnailCache& cache, float elapsedSeconds) {
	if (!model.isOpen() || viewport.width <= 0.0f || viewport.height <= 0.0f) return;
	using L = HudCatalogLayout;
	const HudCatalogLayout layout = HudCatalogLayout::forViewport(viewport.width, viewport.height);

	ofColor text = colors.primary;
	text.a = 255;
	const ofColor backing(colors.surface, 236.0f); // the scene stays faintly visible beneath
	ofColor accent = colors.accent;
	accent.a = 255;

	ofPushStyle();
	ofEnableAlphaBlending();
	ofFill();
	ofSetColor(backing);
	ofDrawRectangle(viewport);

	const float left = viewport.x + L::kPadding;
	const float right = viewport.getRight() - L::kPadding;
	const char* title = model.kind() == HudSelectorKind::Scene ? "SELECT SCENE"
		: model.kind() == HudSelectorKind::Mode ? "SELECT MODE" : "SELECT MEDIA";
	const float headerBaseline = viewport.y + L::kPadding + 12.0f;
	ofSetColor(text);
	ofDrawBitmapString(title, left, headerBaseline);
	const std::string count = std::to_string(model.highlight() + 1) + "/" + std::to_string(model.items().size());
	ofDrawBitmapString(count, right - 8.0f * count.size(), headerBaseline);
	const std::string status = model.pending() ? "SWITCHING..." : model.message();
	if (!status.empty()) {
		ofColor c = model.pending() ? accent : colors.warning;
		c.a = 255;
		ofSetColor(c);
		ofDrawBitmapString(status, left + 8.0f * 15.0f, headerBaseline);
	} else {
		ofColor hint = text;
		hint.a = 160;
		ofSetColor(hint);
		ofDrawBitmapString(catalogText("ENTER SELECT  ESC CLOSE", right - left - 8.0f * 24.0f), left + 8.0f * 15.0f, headerBaseline);
	}

	const float tileH = layout.thumbHeight + L::kTitle;
	const float gridW = layout.columns * layout.thumbWidth + (layout.columns - 1) * L::kGap;
	const float x0 = viewport.x + (viewport.width - gridW) * 0.5f;
	const float y0 = viewport.y + L::kPadding + L::kHeader;
	const int first = model.firstVisibleRow() * layout.columns;
	const int last = std::min(static_cast<int>(model.items().size()), first + layout.rows * layout.columns);
	for (int i = first; i < last; ++i) {
		const HudCatalogItem& item = model.items()[i];
		const int cell = i - first;
		const ofRectangle thumb(x0 + (cell % layout.columns) * (layout.thumbWidth + L::kGap),
			y0 + (cell / layout.columns) * (tileH + L::kGap), layout.thumbWidth, layout.thumbHeight);
		const ofTexture* texture = cache.get(item.thumbnailKey);
		ofFill();
		if (texture) {
			ofSetColor(255, item.selectable || item.current ? 255 : 70); // the active item is never greyed
			texture->draw(thumb.x, thumb.y, thumb.width, thumb.height);
		} else { // standard placeholder
			ofColor fill = colors.muted;
			fill.a = 40;
			ofSetColor(fill);
			ofDrawRectangle(thumb);
			ofColor mark = text;
			mark.a = 90;
			ofSetColor(mark);
			ofDrawLine(thumb.x, thumb.y, thumb.getRight(), thumb.getBottom());
			ofDrawLine(thumb.getRight(), thumb.y, thumb.x, thumb.getBottom());
			ofSetColor(backing);
			ofDrawRectangle(thumb.getCenter().x - 44.0f, thumb.getCenter().y - 9.0f, 88.0f, 16.0f);
			ofSetColor(mark.r, mark.g, mark.b, 200);
			ofDrawBitmapString("NO IMAGE", thumb.getCenter().x - 32.0f, thumb.getCenter().y + 3.0f);
		}
		ofNoFill();
		ofSetLineWidth(1.0f);
		ofColor edge = colors.muted;
		edge.a = 150;
		ofSetColor(edge);
		ofDrawRectangle(thumb);
		ofFill();

		auto badge = [&](const std::string& label, const ofColor& color, float y) {
			ofSetColor(backing);
			ofDrawRectangle(thumb.x + 4.0f, y, 8.0f * label.size() + 8.0f, 16.0f);
			ofSetColor(color);
			ofDrawBitmapString(label, thumb.x + 8.0f, y + 12.0f);
		};
		if (item.current) badge("ACTIVE", accent, thumb.y + 4.0f);
		if (!item.selectable && !item.current) badge("UNAVAILABLE", ofColor(text, 220), thumb.getBottom() - 20.0f);
		if (model.pendingId() == item.id) badge("SWITCHING", accent, thumb.getBottom() - 20.0f);

		const bool highlighted = i == model.highlight();
		ofSetColor(item.current ? accent : ofColor(text, item.selectable ? (highlighted ? 255 : 190) : 110));
		ofDrawBitmapString(catalogText(item.title, layout.thumbWidth), thumb.x, thumb.getBottom() + 13.0f);
		if (highlighted) {
			const float pulse = 0.65f + 0.35f * std::sin(elapsedSeconds * 4.0f);
			ofNoFill();
			ofSetLineWidth(3.0f);
			ofSetColor(accent, static_cast<int>(255.0f * pulse));
			ofDrawRectangle(thumb.x - 3.0f, thumb.y - 3.0f, thumb.width + 6.0f, tileH + 4.0f);
			ofSetLineWidth(1.0f);
			ofFill();
		}
	}
	// Paging cue: more rows above / below.
	ofSetColor(text);
	if (model.firstVisibleRow() > 0) ofDrawBitmapString("^", right - 8.0f, y0 + 8.0f);
	if (model.firstVisibleRow() + layout.rows < model.rowCount()) ofDrawBitmapString("v", right - 8.0f, viewport.getBottom() - 6.0f);
	ofPopStyle();
}

} // namespace hudpresent
