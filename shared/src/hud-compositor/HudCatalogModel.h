#pragma once

// HudCatalogModel — HUD-007 Stage 2. State of the one visual catalog overlay (Scene / Mode / Media):
// highlight, grid movement, paging, pending/rejected feedback and the tile layout. OF-free, covered
// by test/hud_focus_navigator_tests.cpp.
//
// It is NOT an authority: items (and which one is current) are handed in by the host from the owning
// runtime service every frame, activate() only returns the highlighted ID for the host to dispatch,
// and a pending request is "done" only when the owner's refreshed items say that ID is current.

#include "HudSelectorModel.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace hudpresent {

struct HudCatalogItem {
	std::string id;           // the owner's stable ID
	std::string title;        // the owner's display title
	std::string thumbnailKey; // see thumbnailKey()
	bool selectable = true;
	bool current = false;     // what the owner reports as selected now
};

// Thumbnail identity -> relative path stem, from stable IDs only (never titles). The offline tooling
// (tools/thumbnails) applies the same character rule.
inline std::string thumbnailSafeId(const std::string& id) {
	std::string s = id;
	for (char& c : s) {
		if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '_' && c != '-') c = '_';
	}
	if (!s.empty() && s[0] == '.') s[0] = '_';
	return s;
}
inline std::string sceneThumbnailKey(const std::string& sceneId) { return "scenes/" + thumbnailSafeId(sceneId); }
inline std::string modeThumbnailKey(const std::string& sceneId, const std::string& modeId) {
	return "modes/" + thumbnailSafeId(sceneId) + "/" + thumbnailSafeId(modeId);
}
inline std::string mediaThumbnailKey(const std::string& mediaId) { return "media/" + thumbnailSafeId(mediaId); }

// Tile grid inside a viewport of the given canonical size. Four 16:9 tiles per row; whole rows only,
// so nothing is ever drawn outside the viewport.
struct HudCatalogLayout {
	static constexpr float kPadding = 12.0f;
	static constexpr float kGap = 10.0f;
	static constexpr float kHeader = 24.0f;
	static constexpr float kTitle = 18.0f; // title line under the thumbnail
	static constexpr int kColumns = 4;

	int columns = kColumns;
	int rows = 1;
	float thumbWidth = 0.0f, thumbHeight = 0.0f;

	static HudCatalogLayout forViewport(float width, float height) {
		HudCatalogLayout l;
		const float innerW = width - 2.0f * kPadding;
		const float innerH = height - 2.0f * kPadding - kHeader;
		l.thumbWidth = std::max(0.0f, (innerW - kGap * (kColumns - 1)) / kColumns);
		l.thumbHeight = l.thumbWidth * 9.0f / 16.0f;
		const float tile = l.thumbHeight + kTitle;
		l.rows = tile > 0.0f ? std::max(1, static_cast<int>((innerH + kGap) / (tile + kGap))) : 1;
		// A short viewport: shrink the single row rather than overflow.
		if (tile > innerH && innerH > kTitle) {
			l.thumbHeight = innerH - kTitle;
			l.thumbWidth = l.thumbHeight * 16.0f / 9.0f;
		}
		return l;
	}
};

class HudCatalogModel {
public:
	static constexpr double kPendingTimeoutSeconds = 6.0;

	bool isOpen() const { return open_; }
	HudSelectorKind kind() const { return kind_; }
	const std::vector<HudCatalogItem>& items() const { return items_; }
	int highlight() const { return highlight_; }
	int firstVisibleRow() const { return firstRow_; }
	int columns() const { return columns_; }
	int rows() const { return rows_; }
	int rowCount() const { return (static_cast<int>(items_.size()) + columns_ - 1) / columns_; }
	const std::string& pendingId() const { return pendingId_; }
	bool pending() const { return !pendingId_.empty(); }
	const std::string& message() const { return message_; } // rejection feedback; empty = none

	void setGrid(int columns, int rows) {
		columns_ = std::max(1, columns);
		rows_ = std::max(1, rows);
		scrollToHighlight();
	}

	// Refuses an empty list (nothing is ever fabricated). Highlight starts on the current item.
	bool open(HudSelectorKind kind, std::vector<HudCatalogItem> items) {
		if (items.empty()) return false;
		open_ = true;
		kind_ = kind;
		items_ = std::move(items);
		highlight_ = std::max(0, currentIndex());
		firstRow_ = 0;
		pendingId_.clear();
		message_.clear();
		scrollToHighlight();
		return true;
	}

	void close() {
		open_ = false;
		items_.clear();
		pendingId_.clear();
		message_.clear();
		highlight_ = firstRow_ = 0;
	}

	// The owner's latest list. The highlight follows its ID; if that item vanished it stays at the same
	// position (clamped). An emptied list closes the catalog. Returns true when a pending selection is
	// now confirmed by the owner (the catalog is then closed).
	bool refresh(std::vector<HudCatalogItem> items) {
		if (!open_) return false;
		if (items.empty()) { close(); return false; }
		const std::string id = highlightedId();
		items_ = std::move(items);
		const int at = indexOf(id);
		highlight_ = at >= 0 ? at : std::min(highlight_, static_cast<int>(items_.size()) - 1);
		scrollToHighlight();
		if (pending()) {
			const int p = indexOf(pendingId_);
			if (p >= 0 && items_[p].current) { close(); return true; }
		}
		return false;
	}

	// Left/Right step through the list (wrapping); Up/Down move one row and stop at the edges, a short
	// last row taking its last item. Nothing but the highlight changes.
	void moveHorizontal(int delta) {
		if (!open_) return;
		const int n = static_cast<int>(items_.size());
		highlight_ = ((highlight_ + delta) % n + n) % n;
		message_.clear();
		scrollToHighlight();
	}
	void moveVertical(int delta) {
		if (!open_) return;
		const int n = static_cast<int>(items_.size());
		const int row = highlight_ / columns_ + delta;
		if (row < 0 || row >= rowCount()) return;
		highlight_ = std::min(highlight_ + delta * columns_, n - 1);
		message_.clear();
		scrollToHighlight();
	}

	enum class Activation { None, Close, Dispatch, Unavailable };

	// Enter. Close: the highlighted item is already current (nothing to send). Dispatch: send `id` to
	// its owner, then report accepted() or rejected(). A pending request blocks further ones.
	Activation activate(std::string& id) {
		if (!open_ || pending()) return Activation::None;
		const HudCatalogItem& item = items_[highlight_];
		if (item.current) return Activation::Close;
		if (!item.selectable) { message_ = "NOT AVAILABLE"; return Activation::Unavailable; }
		id = item.id;
		return Activation::Dispatch;
	}
	void accepted(const std::string& id, double now) { pendingId_ = id; pendingSince_ = now; message_.clear(); }
	void rejected() { pendingId_.clear(); message_ = "SELECTION REJECTED"; }
	void tick(double now) {
		if (pending() && now - pendingSince_ > kPendingTimeoutSeconds) {
			pendingId_.clear();
			message_ = "NOT CONFIRMED";
		}
	}

	std::string highlightedId() const {
		return open_ && highlight_ < static_cast<int>(items_.size()) ? items_[highlight_].id : std::string();
	}
	int indexOf(const std::string& id) const {
		for (size_t i = 0; i < items_.size(); ++i) if (items_[i].id == id) return static_cast<int>(i);
		return -1;
	}
	int currentIndex() const {
		for (size_t i = 0; i < items_.size(); ++i) if (items_[i].current) return static_cast<int>(i);
		return -1;
	}

private:
	void scrollToHighlight() {
		if (!open_) return;
		const int row = highlight_ / columns_;
		if (row < firstRow_) firstRow_ = row;
		if (row >= firstRow_ + rows_) firstRow_ = row - rows_ + 1;
		firstRow_ = std::max(0, std::min(firstRow_, std::max(0, rowCount() - rows_)));
	}

	bool open_ = false;
	HudSelectorKind kind_ = HudSelectorKind::Scene;
	std::vector<HudCatalogItem> items_;
	int highlight_ = 0, firstRow_ = 0, columns_ = HudCatalogLayout::kColumns, rows_ = 3;
	std::string pendingId_, message_;
	double pendingSince_ = 0.0;
};

} // namespace hudpresent
