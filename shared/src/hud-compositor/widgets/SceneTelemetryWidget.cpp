#include "SceneTelemetryWidget.h"

#include "HudWidgetDrawUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace hudpresent {

namespace {

using VariantDraw = void (*)(const ofRectangle&, const HudWidgetColors&, const HudWidgetInput&, HudTextMetricsCache&);

// A role is "live" when it rendered a real measurement (not hidden, not an ambient stand-in and
// not the Placeholder policy's Ambient "--" value).
const HudWidgetRoleValue* liveRole(const HudWidgetInput& input, const char* role) {
	const auto* r = input.findRole(role);
	if (!r || !r->shouldRender || r->useAmbientFallback) return nullptr;
	if (r->value.dataClass == HudDataClass::Ambient) return nullptr;
	if (!std::isfinite(r->value.numberValue)) return nullptr;
	return r;
}

float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// -- temporal.depth_span ------------------------------------------------------------------------
// Temporal Fields: where the playheads sample the buffered history. Roles (all Ratio 0..1,
// 0 = live frame, 1 = as far back as the history allows):
//   value = nearest playhead, b = farthest playhead, c = mean playhead.
// Draws a track (LIVE at the left, PAST at the right), a filled band from nearest to farthest
// playhead and a bright tick at the mean. "SPREAD nn%" is the band's width.
void drawTemporalDepthSpan(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* near_ = liveRole(input, "value");
	const auto* far_ = liveRole(input, "b");
	const auto* mean_ = liveRole(input, "c");
	const bool live = near_ && far_;

	const float captionY = captionBaselineY(b, wu(b, 10.0f));
	if (!input.captionText.empty()) {
		ofSetColor(captionColor(colors, live ? near_ : nullptr));
		drawText(cache.truncateToWidth(input.captionText, b.width * 0.6f).text, b.x, captionY);
	}

	std::string right = "--";
	float lo = 0.0f, hi = 0.0f;
	if (live) {
		lo = clamp01(std::min(near_->value.numberValue, far_->value.numberValue));
		hi = clamp01(std::max(near_->value.numberValue, far_->value.numberValue));
		char buf[24];
		std::snprintf(buf, sizeof(buf), "SPREAD %d%%", static_cast<int>(std::lround((hi - lo) * 100.0f)));
		right = buf;
	}
	{
		const auto& t = cache.truncateToWidth(right, b.width * 0.4f);
		ofSetColor(live ? colors.primary : colors.caption);
		drawText(t.text, b.getRight() - hudTextWidth(t.text, t.widthLocal), captionY);
	}

	const float trackH = std::max(6.0f, wu(b, 8.0f));
	const float trackY = b.getBottom() - trackH - std::max(3.0f, wu(b, 4.0f));
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(b.x, trackY, b.width, trackH);
	if (!live) return; // honest empty track: no band, no tick

	// Band: never thinner than 3 px so a tight cluster of playheads stays visible.
	const float x0 = b.x + b.width * lo;
	const float w = std::max(3.0f, b.width * (hi - lo));
	ofFill();
	ofSetColor(scaledAlpha(colors.primary, 0.75f));
	ofDrawRectangle(std::min(x0, b.getRight() - w), trackY, w, trackH);
	if (mean_) {
		const float mx = b.x + b.width * clamp01(mean_->value.numberValue);
		ofSetColor(colors.accent);
		ofDrawRectangle(mx - 1.0f, trackY - 2.0f, 2.0f, trackH + 4.0f);
	}
}

const std::unordered_map<std::string, VariantDraw>& variantTable() {
	static const std::unordered_map<std::string, VariantDraw> table = {
		{"temporal.depth_span", &drawTemporalDepthSpan},
	};
	return table;
}

} // namespace

bool sceneTelemetryVariantRegistered(const std::string& variantId) {
	return variantTable().count(variantId) != 0;
}

void SceneTelemetryWidget::draw(const ofRectangle& bounds, const HudWidgetColors& colors, const HudWidgetInput& input) const {
	const auto it = variantTable().find(input.variantId);
	if (it == variantTable().end()) return; // unknown variant: draw nothing rather than guess
	ofPushStyle();
	ofEnableAlphaBlending();
	it->second(bounds, colors, input, textCache_);
	ofPopStyle();
}

} // namespace hudpresent
