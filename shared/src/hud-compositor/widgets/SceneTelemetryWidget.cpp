#include "SceneTelemetryWidget.h"

#include "HudWidgetDrawUtils.h"
#include "HudSchematic.h"

#include <algorithm>
#include <cmath>
#include <cctype>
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

// -- blob.field_coverage ------------------------------------------------------------------------
// Specimen Track (Blob): what the detector is doing right now. Roles:
//   value = occupied_area (Ratio 0..1, fraction of the frame the tracked regions cover),
//   b = fragment_count, c = region_count (Counts), d = primary state identifier (already resolved
//   to display text, e.g. ANALYZING / FRAGMENTING / STABLE - a state that really changes).
// Row 1: the state word (left) and "n REGIONS  m FRAGS" (right). Row 2: "COVERAGE nn%" and a
// coverage track. Zero regions is a real reading (empty track, 0%), not "--"; "--" is only for a
// missing coverage value.
void drawBlobFieldCoverage(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* area = liveRole(input, "value");
	const auto* frags = liveRole(input, "b");
	const auto* regions = liveRole(input, "c");
	const auto* state = input.findRole("d");
	const bool haveState = state && state->shouldRender && !state->useAmbientFallback && state->value.dataClass != HudDataClass::Ambient && !state->formattedText.empty();

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	float rightW = 0.0f;
	if (regions || frags) {
		char buf[48];
		const int nr = regions ? static_cast<int>(std::lround(regions->value.numberValue)) : 0;
		const int nf = frags ? static_cast<int>(std::lround(frags->value.numberValue)) : 0;
		const char* rWord = nr == 1 ? "REGION" : "REGIONS";
		const char* fWord = nf == 1 ? "FRAG" : "FRAGS";
		if (regions && frags) std::snprintf(buf, sizeof(buf), "%d %s  %d %s", nr, rWord, nf, fWord);
		else if (regions) std::snprintf(buf, sizeof(buf), "%d %s", nr, rWord);
		else std::snprintf(buf, sizeof(buf), "%d %s", nf, fWord);
		const auto& t = cache.truncateToWidth(buf, b.width * 0.6f);
		rightW = hudTextWidth(t.text, t.widthLocal);
		ofSetColor(colors.caption);
		drawText(t.text, b.getRight() - rightW, topY);
	}
	if (haveState) {
		const auto& t = cache.truncateToWidth(state->formattedText, std::max(0.0f, b.width - rightW - 10.0f));
		ofSetColor(colors.primary); // primary, not accent: the accent is too pale on the light skins
		drawText(t.text, b.x, topY);
	}

	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	std::string pct = "--";
	if (area) {
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(clamp01(area->value.numberValue) * 100.0f)));
		pct = buf;
	}
	const std::string label = (input.captionText.empty() ? std::string("COVERAGE") : input.captionText) + " " + pct;
	// Reserve the width of the longest label ("COVERAGE 100%") so the track does not resize as the text changes.
	const std::string widest = (input.captionText.empty() ? std::string("COVERAGE") : input.captionText) + " 100%";
	const float reserve = hudTextWidth(widest, cache.truncateToWidth(widest, b.width).widthLocal);
	ofSetColor(area ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(label, reserve + 1.0f).text, b.x, baseline);

	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (area) {
		ofFill();
		ofSetColor(scaledAlpha(colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * clamp01(area->value.numberValue), trackH);
	}
}

// -- blueprint.phase_field -----------------------------------------------------------------------
// Blueprint Emergence: where the drawing is in its blank -> place -> build -> dissolve -> hold
// cycle. Roles: value = phase progress (Ratio; every phase now has one - timer-based, and for
// DISSOLVE the share of scheduled fragments that have finished fading), b = field fill (Ratio:
// visible fragments / the composition's own cap; saturates at 100% once the drawing is full, so it
// is secondary text, not the bar), c = zone balance (Ratio: share of fragments in zone A),
// d = primary state identifier (resolved text, e.g. BUILDING).
// Row 1: the state word (left); "FIELD nn%  A nn B nn" (right, parts omitted when missing).
// Row 2: "PHASE nn%" + progress track; "--" and an empty track when the phase has no progress.
void drawBlueprintPhaseField(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* progress = liveRole(input, "value");
	const auto* fill = liveRole(input, "b");
	const auto* balance = liveRole(input, "c");
	const auto* state = input.findRole("d");
	const bool haveState = state && state->shouldRender && !state->useAmbientFallback && state->value.dataClass != HudDataClass::Ambient && !state->formattedText.empty();

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	float rightW = 0.0f;
	{
		std::string right;
		char buf[24];
		if (fill) {
			std::snprintf(buf, sizeof(buf), "FIELD %d%%", static_cast<int>(std::lround(clamp01(fill->value.numberValue) * 100.0f)));
			right = buf;
		}
		if (balance) {
			const int a = static_cast<int>(std::lround(clamp01(balance->value.numberValue) * 100.0f));
			std::snprintf(buf, sizeof(buf), "A %d  B %d", a, 100 - a);
			right += (right.empty() ? "" : "   ");
			right += buf;
		}
		if (!right.empty()) {
			const auto& t = cache.truncateToWidth(right, b.width * 0.6f);
			rightW = hudTextWidth(t.text, t.widthLocal);
			ofSetColor(colors.caption);
			drawText(t.text, b.getRight() - rightW, topY);
		}
	}
	if (haveState) {
		const auto& t = cache.truncateToWidth(state->formattedText, std::max(0.0f, b.width - rightW - 10.0f));
		ofSetColor(colors.primary);
		drawText(t.text, b.x, topY);
	}

	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	std::string pct = "--";
	if (progress) {
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(clamp01(progress->value.numberValue) * 100.0f)));
		pct = buf;
	}
	const std::string cap = input.captionText.empty() ? std::string("PHASE") : input.captionText;
	const float reserve = hudTextWidth(cap + " 100%", cache.truncateToWidth(cap + " 100%", b.width).widthLocal);
	ofSetColor(progress ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(cap + " " + pct, reserve + 1.0f).text, b.x, baseline);

	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (progress) {
		ofFill();
		ofSetColor(scaledAlpha(colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * clamp01(progress->value.numberValue), trackH);
	}
}

// -- fragment.trail_energy -----------------------------------------------------------------------
// Drift Trace (Fragment): how full the trail is and how fast it is being fed. Roles:
// value = pool fill (Ratio 0..1: live fragments / the pool's cap), b = live fragment count (Count),
// c = measured spawn rate (Scalar, spawns/second).
// Row 1: "n FRAGMENTS" (left) and "SPAWN x.x/s" (right). Row 2: "POOL nn%" + fill track.
// Neither the movement preset (pinned to one value in production) nor the crosshair energy (pegged
// near 100% while hunting) is shown: both would read as constants.
void drawFragmentTrailEnergy(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* energy = liveRole(input, "value"); // pool fill
	const auto* frags = liveRole(input, "b");
	const auto* spawn = liveRole(input, "c");

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	float rightW = 0.0f;
	if (spawn) {
		char buf[24];
		std::snprintf(buf, sizeof(buf), "SPAWN %.1f/s", std::max(0.0f, spawn->value.numberValue));
		const auto& t = cache.truncateToWidth(buf, b.width * 0.5f);
		rightW = hudTextWidth(t.text, t.widthLocal);
		ofSetColor(colors.caption);
		drawText(t.text, b.getRight() - rightW, topY);
	}
	if (frags) {
		const int n = static_cast<int>(std::lround(frags->value.numberValue));
		char buf[24];
		std::snprintf(buf, sizeof(buf), "%d %s", n, n == 1 ? "FRAGMENT" : "FRAGMENTS");
		const auto& t = cache.truncateToWidth(buf, std::max(0.0f, b.width - rightW - 10.0f));
		ofSetColor(colors.primary);
		drawText(t.text, b.x, topY);
	}

	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	std::string pct = "--";
	if (energy) {
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(clamp01(energy->value.numberValue) * 100.0f)));
		pct = buf;
	}
	const std::string cap = input.captionText.empty() ? std::string("POOL") : input.captionText;
	const float reserve = hudTextWidth(cap + " 100%", cache.truncateToWidth(cap + " 100%", b.width).widthLocal);
	ofSetColor(energy ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(cap + " " + pct, reserve + 1.0f).text, b.x, baseline);

	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (energy) {
		ofFill();
		ofSetColor(scaledAlpha(colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * clamp01(energy->value.numberValue), trackH);
	}
}

// -- quadrant.channels ---------------------------------------------------------------------------
// Field Survey (Quadrant): what each of the four quadrants is doing and whether one is expanding.
// Roles: value/b/c/d = the active shader of quadrant 1..4 (Identifier; absent while a quadrant is
// idle), e = expansion state (Identifier: idle / travel_out / hold / travel_back), f = expansion
// progress (Ratio, travel-out and hold only), g = the expanding quadrant's active shader (the
// scene's secondary state, used to find the expanding cell), h = motion energy (Ratio).
// Row 1: four cells "n NAME" (the expanding cell in the primary colour, the rest in the caption
// colour). Row 2: a track - expansion progress while expanding, otherwise motion energy.
std::string prettyEffectName(std::string id) {
	// Short forms for the longer shared-effect ids so a quadrant cell never truncates mid-word.
	static const std::unordered_map<std::string, const char*> kShort = {
		{"bioluminescence", "BIOLUM"}, {"chromatic_aberration", "CHROMA AB"}, {"water_refraction", "WATER REFR"},
		{"ascii_solarpunk", "ASCII"}, {"pixel_sorting", "PX SORT"}, {"pixel_drift", "PX DRIFT"},
		{"channelshift", "CH SHIFT"}, {"ink_outlines", "INK LINES"}, {"motion_effect", "MOTION FX"},
		{"hue_rotate", "HUE ROT"}, {"desaturate", "DESAT"},
	};
	if (const auto it = kShort.find(id); it != kShort.end()) return it->second;
	for (char& ch : id) ch = ch == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
	return id;
}

void drawQuadrantChannels(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	static const char* const kCellRoles[4] = {"value", "b", "c", "d"};

	const auto* stateRole = input.findRole("e");
	const std::string expState = (stateRole && stateRole->shouldRender && !stateRole->useAmbientFallback) ? stateRole->value.textValue : std::string();
	const bool expanding = expState == "travel_out" || expState == "hold";
	const bool contracting = expState == "travel_back";
	const auto* progress = liveRole(input, "f");
	const auto* motion = liveRole(input, "h");
	const auto* target = input.findRole("g");
	const std::string targetName = (target && target->shouldRender && !target->useAmbientFallback) ? target->value.textValue : std::string();

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	const float cellW = b.width / 4.0f;
	for (int i = 0; i < 4; ++i) {
		const auto* r = input.findRole(kCellRoles[i]);
		const bool has = r && r->shouldRender && !r->useAmbientFallback && r->value.dataClass != HudDataClass::Ambient && !r->formattedText.empty();
		const bool isTarget = has && expanding && !targetName.empty() && r->value.textValue == targetName;
		std::string text = std::to_string(i + 1) + " " + (has ? prettyEffectName(r->value.textValue) : std::string("--"));
		const float x = b.x + cellW * static_cast<float>(i);
		ofSetColor(isTarget ? colors.primary : (has ? colors.caption : scaledAlpha(colors.caption, 0.6f)));
		drawText(cache.truncateToWidth(text, cellW - 6.0f).text, x, topY);
	}

	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	const bool showProgress = expanding && progress;
	// While contracting there is no published progress (travel-back is internal to the scene), so show
	// the label alone: a motion % beside "CONTRACTING" would read as contraction progress.
	const auto* level = showProgress ? progress : (contracting ? nullptr : motion);
	std::string label = expanding ? "EXPANDING" : contracting ? "CONTRACTING" : "MOTION";
	char buf[16];
	std::snprintf(buf, sizeof(buf), " %d%%", level ? static_cast<int>(std::lround(clamp01(level->value.numberValue) * 100.0f)) : 0);
	const std::string widest = "CONTRACTING 100%";
	const float reserve = hudTextWidth(widest, cache.truncateToWidth(widest, b.width).widthLocal);
	ofSetColor(level ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(label + (level ? std::string(buf) : (contracting ? std::string() : std::string(" --"))), reserve + 1.0f).text, b.x, baseline);

	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (level) {
		ofFill();
		ofSetColor(scaledAlpha(showProgress ? colors.accent : colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * clamp01(level->value.numberValue), trackH);
	}
}

// -- mosaic.grid_state ---------------------------------------------------------------------------
// Mosaic Assembly: what the tile grid is doing right now. Roles: value = occupancy (Scalar 0..1,
// share of the grid covered by tiles), b = movers (Scalar: tiles moving or about to move), c = the
// mode's current phase word (Identifier, e.g. SOLVING / EXCAVATING / SLIDING - it changes as the
// mode plays). Row 1: the phase (left) and "n MOVING" (right). Row 2: "COVERED nn%" + occupancy track.
void drawPhaseCountBar(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache,
					   const char* countFmt, const char* defaultCaption, bool countOnLeft = false, bool captionFromPhase = false) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* occ = liveRole(input, "value");
	const auto* movers = liveRole(input, "b");
	const auto* phase = input.findRole("c");
	const bool havePhase = phase && phase->shouldRender && !phase->useAmbientFallback && phase->value.dataClass != HudDataClass::Ambient && !phase->formattedText.empty();

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	float rightW = 0.0f;
	if (movers && countOnLeft && !countFmt) { // left text is the role's own identifier text (e.g. "16 LEVELS")
		ofSetColor(colors.primary);
		drawText(cache.truncateToWidth(movers->formattedText, b.width).text, b.x, topY);
	} else if (movers && countOnLeft) {
		char buf[24];
		const int n = static_cast<int>(std::lround(std::max(0.0f, movers->value.numberValue)));
		std::snprintf(buf, sizeof(buf), countFmt, n, n == 1 ? "" : "ES");
		ofSetColor(colors.primary);
		drawText(cache.truncateToWidth(buf, b.width).text, b.x, topY);
	} else if (movers) {
		char buf[24];
		const int n = static_cast<int>(std::lround(std::max(0.0f, movers->value.numberValue)));
		std::snprintf(buf, sizeof(buf), countFmt, n, n == 1 ? "" : "ES");
		const auto& t = cache.truncateToWidth(buf, b.width * 0.4f);
		rightW = hudTextWidth(t.text, t.widthLocal);
		ofSetColor(colors.caption);
		drawText(t.text, b.getRight() - rightW, topY);
	}
	if (havePhase && !countOnLeft && !captionFromPhase) {
		const auto& t = cache.truncateToWidth(phase->formattedText, std::max(0.0f, b.width - rightW - 10.0f));
		ofSetColor(colors.primary);
		drawText(t.text, b.x, topY);
	}

	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	std::string pct = "--";
	if (occ) {
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(clamp01(occ->value.numberValue) * 100.0f)));
		pct = buf;
	}
	std::string cap = input.captionText.empty() ? std::string(defaultCaption) : input.captionText;
	if (captionFromPhase && havePhase) cap = phase->formattedText;
	const float reserve = hudTextWidth(cap + " 100%", cache.truncateToWidth(cap + " 100%", b.width).widthLocal);
	ofSetColor(occ ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(cap + " " + pct, reserve + 1.0f).text, b.x, baseline);

	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (occ) {
		ofFill();
		ofSetColor(scaledAlpha(colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * clamp01(occ->value.numberValue), trackH);
	}
}

void drawMosaicGridState(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, "%d MOVING", "COVERED");
}

// -- shred.coherence -----------------------------------------------------------------------------
// Shred Reconstruction: value = composition coherence (0..1), b = active fragment count, c = the mode's
// current phase word (CHAOS / SORTING / NEAR IMAGE / INTERRUPTION ...). Same layout as the Mosaic grid.
void drawShredCoherence(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, "%d FRAGS", "COHERENCE");
}

// -- optical.lens_field --------------------------------------------------------------------------
// Optical Lens: value = share of the frame the visible lenses cover (0..1), b = visible lens count.
// Row 1: "n LENSES". Row 2: "COVERAGE nn%" + track. Both move as lenses fade, drift and resize.
void drawOpticalLensField(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, "%d LENS%s", "COVERAGE", true);
}

// -- schematic.v1 --------------------------------------------------------------------------------
// A scene-published vector diagram of what it is rendering (see HudSchematic.h). value = the payload
// (Identifier). Left: the diagram in a 16:9 box as tall as the slot. Right: its two text lines.
void drawSchematicImpl(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache, bool wide) {
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* payload = liveRole(input, "value");
	// One parsed copy, rebuilt only when the payload changes (the draw layer is single-threaded).
	static std::string parsedFrom;
	static HudSchematic parsed;
	if (payload && payload->value.textValue != parsedFrom) {
		parsedFrom = payload->value.textValue;
		parseSchematic(parsedFrom, parsed);
	}
	const bool live = payload && parsed.valid;
	const float boxH = std::max(0.0f, b.height - 2.0f), boxW = wide ? b.width * 0.62f : std::min(boxH * 16.0f / 9.0f, b.width * 0.4f);
	const ofRectangle box(b.x, b.y + 1.0f, boxW, boxH);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.5f));
	ofDrawRectangle(box);
	if (!live) { // honest empty box: no retained picture
		ofSetColor(colors.caption);
		drawText("--", box.getRight() + 8.0f, bottomBaselineY(b, wu(b, 6.0f)));
		return;
	}
	for (const auto& shape : parsed.shapes) {
		const ofColor base = shape.role == 2 ? colors.accent : shape.role == 1 ? colors.primary : colors.muted;
		ofSetColor(scaledAlpha(base, shape.alpha));
		auto at = [&](int i) {
			const size_t k = static_cast<size_t>(shape.first + i * 2);
			return glm::vec2(box.x + box.width * parsed.points[k], box.y + box.height * parsed.points[k + 1]);
		};
		if (shape.kind == 'F' || shape.kind == 'O') {
			if (shape.kind == 'F') ofFill(); else ofNoFill();
			ofBeginShape();
			for (int i = 0; i < shape.count; ++i) { const auto p = at(i); ofVertex(p.x, p.y); }
			ofEndShape(true);
		} else {
			for (int i = 0; i + 1 < shape.count; ++i) ofDrawLine(at(i), at(i + 1));
			if (shape.kind == 'A') {
				const glm::vec2 tip = at(shape.count - 1), from = at(shape.count - 2);
				const float len = glm::length(tip - from);
				if (len > 0.5f) {
					const glm::vec2 u = (tip - from) / len, n(-u.y, u.x);
					const float h = std::min(len, 4.0f);
					ofFill();
					ofDrawTriangle(tip, tip - u * h + n * (h * 0.6f), tip - u * h - n * (h * 0.6f));
				}
			}
		}
	}
	const float textX = box.getRight() + 8.0f, textW = std::max(0.0f, b.getRight() - textX);
	ofSetColor(colors.primary);
	drawText(cache.truncateToWidth(parsed.line1, textW).text, textX, captionBaselineY(b, wu(b, 10.0f)));
	ofSetColor(colors.caption);
	drawText(cache.truncateToWidth(parsed.line2, textW).text, textX, bottomBaselineY(b, wu(b, 6.0f)));
}

// Wide variant: the same payload in a strip about 62% of the slot wide (for traces and timelines); the two text
// lines sit in the remaining width. Scenes publish x,y as 0..1 across the strip (Schematic::addNorm).
void drawSchematic(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawSchematicImpl(outer, colors, input, cache, false);
}
void drawSchematicWide(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawSchematicImpl(outer, colors, input, cache, true);
}

// -- crt.phosphor_state --------------------------------------------------------------------------
// CRT Phosphor: value = bar fraction (raster scan position in Raster Excavation, else decay length share),
// b = persistence time constant (ms), c = bar caption word (SWEEP / DECAY).
void drawCrtPhosphorState(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, "PERSIST %d MS%.0s", "DECAY", true, true);
}

// -- contours.tone_range -------------------------------------------------------------------------
// Phosphor Contours: value = clip tonal range span (0..1, measured from the footage), b = identifier text of
// the active look's structure count ("16 LEVELS" / "52 LINES"), c = bar caption word (TONE).
void drawContoursToneRange(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, nullptr, "TONE", true, true);
}

// -- seismograph.history_state -------------------------------------------------------------------
// Temporal Seismograph: value = history window fill (0..1: how much of the recording window is filled),
// b = events recorded so far (Count), c = the scene's real state word (RECORDING / WARMING / STALLED / NO INPUT).
void drawSeismographHistoryState(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	drawPhaseCountBar(outer, colors, input, cache, "%d EVENTS%.0s", "HISTORY");
}

// -- atlas.survey_state --------------------------------------------------------------------------
// Novelty Atlas: value = retained novelty events (Count, cap 8), b = colour specimens in the tray (Count, cap 3;
// published only in the Colour Trays composition), c = the scene's real state word (SURVEYING / INSPECTING / ...).
// Row 1: state word (left) and "n EVENTS" / "n SPECIMENS" (right). Row 2: "RETAINED nn%" + track of the
// retained share of the cap. Whichever count is not published is simply absent; neither published -> "--".
void drawAtlasSurveyState(const ofRectangle& outer, const HudWidgetColors& colors, const HudWidgetInput& input, HudTextMetricsCache& cache) {
	constexpr float kEventCap = 8.0f, kTrayCap = 3.0f;
	const float pad = containerPad(outer);
	const ofRectangle b(outer.x + pad, outer.y, std::max(0.0f, outer.width - pad * 2.0f), outer.height);
	const auto* events = liveRole(input, "value");
	const auto* specimens = liveRole(input, "b");
	const auto* state = input.findRole("c");
	const bool haveState = state && state->shouldRender && !state->useAmbientFallback && state->value.dataClass != HudDataClass::Ambient && !state->formattedText.empty();
	const auto* count = events ? events : specimens;
	const float cap = events ? kEventCap : kTrayCap;

	const float topY = captionBaselineY(b, wu(b, 10.0f));
	float rightW = 0.0f;
	if (count) {
		const int n = static_cast<int>(std::lround(std::max(0.0f, count->value.numberValue)));
		char buf[24];
		std::snprintf(buf, sizeof(buf), events ? (n == 1 ? "%d EVENT" : "%d EVENTS") : (n == 1 ? "%d SPECIMEN" : "%d SPECIMENS"), n);
		const auto& t = cache.truncateToWidth(buf, b.width * 0.45f);
		rightW = hudTextWidth(t.text, t.widthLocal);
		ofSetColor(colors.caption);
		drawText(t.text, b.getRight() - rightW, topY);
	}
	if (haveState) {
		const auto& t = cache.truncateToWidth(state->formattedText, std::max(0.0f, b.width - rightW - 10.0f));
		ofSetColor(colors.primary);
		drawText(t.text, b.x, topY);
	}

	const float frac = count ? clamp01(count->value.numberValue / cap) : 0.0f;
	const float baseline = bottomBaselineY(b, wu(b, 6.0f));
	std::string pct = "--";
	if (count) {
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::lround(frac * 100.0f)));
		pct = buf;
	}
	const std::string cap2 = input.captionText.empty() ? std::string("RETAINED") : input.captionText;
	const float reserve = hudTextWidth(cap2 + " 100%", cache.truncateToWidth(cap2 + " 100%", b.width).widthLocal);
	ofSetColor(count ? colors.primary : colors.caption);
	drawText(cache.truncateToWidth(cap2 + " " + pct, reserve + 1.0f).text, b.x, baseline);
	const float trackX = b.x + reserve + 8.0f;
	const float trackH = kBitmapCapHeight - 1.0f;
	const float trackY = baseline - kBitmapCapHeight + 0.5f;
	const float trackW = std::max(0.0f, b.getRight() - trackX);
	ofNoFill();
	ofSetColor(scaledAlpha(colors.muted, 0.8f));
	ofDrawRectangle(trackX, trackY, trackW, trackH);
	if (count) {
		ofFill();
		ofSetColor(scaledAlpha(colors.primary, 0.75f));
		ofDrawRectangle(trackX, trackY, trackW * frac, trackH);
	}
}

const std::unordered_map<std::string, VariantDraw>& variantTable() {
	static const std::unordered_map<std::string, VariantDraw> table = {
		{"temporal.depth_span", &drawTemporalDepthSpan},
		{"mosaic.grid_state", &drawMosaicGridState},
		{"shred.coherence", &drawShredCoherence},
		{"optical.lens_field", &drawOpticalLensField},
		{"schematic.v1", &drawSchematic},
		{"schematic.wide.v1", &drawSchematicWide},
		{"crt.phosphor_state", &drawCrtPhosphorState},
		{"contours.tone_range", &drawContoursToneRange},
		{"atlas.survey_state", &drawAtlasSurveyState},
		{"seismograph.history_state", &drawSeismographHistoryState},
		{"quadrant.channels", &drawQuadrantChannels},
		{"fragment.trail_energy", &drawFragmentTrailEnergy},
		{"blueprint.phase_field", &drawBlueprintPhaseField},
		{"blob.field_coverage", &drawBlobFieldCoverage},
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
