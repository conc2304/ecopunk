#include "SparklineWidget.h"

#include "HudWidgetDrawUtils.h"
#include "../HudVitalsDraw.h"
#include "../HudVitalsDial.h"
#include "../OrbitDraw.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>

#include <algorithm>

namespace hudpresent {

// System Performance "vitals" variant, "quiet dials": a small thin arc per metric (label top, arc, value +
// unit below). Everything is grey while the reading is healthy; colour appears only when the metric's health
// is OK (amber) or BAD (red), or the reading is stale. Fill length = the normalised measurement (HudVitalsDial.h).
// Reads only the renderer-cached HudVitalsTrace state/text — no history reads or allocation beyond a reused
// arc mesh.
void SparklineWidget::drawVitals(const ofRectangle& bounds, const HudWidgetColors& colors, const HudWidgetInput& input) const {
	const HudVitalsDrawData& d = *input.vitals;
	const auto state = d.trace.state();
	const bool valid = state == sysvitals::State::Valid && d.trace.hasLatest();
	const bool stale = state == sysvitals::State::Stale && d.trace.hasLatest();
	const VitalsDialSpec* dial = &vitalsDialSpec(d.metric);

	ofPushStyle();
	ofEnableAlphaBlending();

	constexpr float kRadius = 17.0f, kThickness = 2.0f;
	const float cx = bounds.x + bounds.width * 0.5f;
	const float labelBaseline = bounds.y + 6.0f + kBitmapCapHeight; // content sits 6 px below the region's top
	const float arcTop = labelBaseline + 6.0f;
	const float r = std::max(8.0f, std::min(kRadius, bounds.width * 0.5f - 8.0f));
	const float cy = arcTop + r;
	const float valueBaseline = cy + kBitmapCapHeight + 4.0f;
	// Label (top, centred, dimmed caption colour).
	ofSetColor(scaledAlpha(colors.caption, 0.7f));
	if (!input.captionText.empty()) {
		const auto& caption = textCache_.truncateToWidth(input.captionText, bounds.width - 2.0f * kVitalsPad);
		drawText(caption.text, cx - caption.widthLocal * 0.5f, labelBaseline);
	}

	// Arc (top half, 180 -> 360 degrees).
	constexpr int kSeg = 36;
	static ofMesh mesh;
	auto strip = [&](float frac, const ofColor& c) {
		const int n = std::max(1, static_cast<int>(std::ceil(kSeg * frac)));
		mesh.clear();
		mesh.setMode(OF_PRIMITIVE_TRIANGLE_STRIP);
		for (int i = 0; i <= n; ++i) {
			const float a = PI + PI * frac * (static_cast<float>(i) / static_cast<float>(n));
			const float ca = std::cos(a), sa = std::sin(a);
			mesh.addVertex({cx + ca * r, cy + sa * r, 0.0f});
			mesh.addVertex({cx + ca * (r - kThickness), cy + sa * (r - kThickness), 0.0f});
			mesh.addColor(c);
			mesh.addColor(c);
		}
		mesh.draw();
	};
	strip(1.0f, scaledAlpha(colors.muted, 0.35f)); // track
	ofColor valueColor = colors.muted;
	if ((valid || stale) && dial) {
		const float v = d.trace.latestValue();
		const float frac = vitalsDialFraction(*dial, v);
		static const ofColor kOk(0xE5, 0xB9, 0x6D), kBad(0xDF, 0x77, 0x6B);
		const VitalsHealth h = vitalsDialHealth(*dial, v);
		const bool alert = !stale && h != VitalsHealth::Good;
		const ofColor warn = h == VitalsHealth::Ok ? kOk : kBad;
		const ofColor arc = stale ? colors.muted : alert ? warn : scaledAlpha(colors.caption, 0.65f);
		if (frac > 0.0f) strip(frac, arc);
		valueColor = stale ? colors.muted : alert ? warn : scaledAlpha(colors.caption, 0.9f);
	}

	// Value + unit (below the arc); honest placeholders when there is no live reading.
	const char* text = d.trace.valueText();
	if (state == sysvitals::State::Unavailable) text = "--";
	if (stale) { text = "STALE"; valueColor = colors.warning; }
	const float tw = 8.0f * static_cast<float>(std::strlen(text));
	ofSetColor(valueColor);
	drawText(text, cx - tw * 0.5f, valueBaseline);
	ofPopStyle();
}


namespace {
ofColor measured(float r, float g, float b, float a = 1.0f) {
	auto c8 = [](float v) { return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
	return ofColor(c8(r), c8(g), c8(b), c8(a));
}
} // namespace

// Orbit Console: three fixed RAW colour rows in universal.activity_trace: Vibrant, Dominant, Average.
// Strokes pre-built geometry from OrbitDrawData (rebuilt in the renderer's update path by series
// revision/generation/layout) — no history reads, no geometry building, no GPU readback here.
// Unavailable draws an honest "NO DATA"; Stale dims every reading and says so.
void SparklineWidget::drawOrbitRow(const ofRectangle& bounds, const HudWidgetColors& colors, const OrbitDrawData& d, OrbitMetric metric,
	const ofColor& accent, bool showBars) const {
	const OrbitConsoleModel& m = d.model;
	const OrbitSectionLayout& Ls = m.section();
	const size_t slot = orbitSlotOf(OrbitSource::Raw, metric); // OC-006: RAW only; one model + draw slot per metric
	const OrbitSourceModel& S = m.slot(slot);
	const OrbitSourceDraw& D = d.src[slot];
	// AVG is always published; DOM/VIB only when the runtime measures them for this source (opt-in). Otherwise an
	// explicit NOT AVAILABLE state: never AVG, never the other source, never another metric.
	const bool metricLive = orbitMetricAlwaysPublished(metric) || S.provided;
	const bool valid = metricLive && S.state == OrbitState::Valid;
	const bool stale = metricLive && S.state == OrbitState::Stale;
	const bool unavailable = !metricLive || S.state == OrbitState::Unavailable || !S.hasLatest;
	const char* title = orbitMetricWord(metric);
	char noDataBuf[24];
	const char* noData = noDataBuf;
	if (!metricLive) std::snprintf(noDataBuf, sizeof(noDataBuf), "%s NOT AVAILABLE", orbitMetricText(metric));
	else if (metric != OrbitMetric::Avg) std::snprintf(noDataBuf, sizeof(noDataBuf), "NO %s COLOR", orbitMetricText(metric)); // measured, but no such colour right now
	else std::snprintf(noDataBuf, sizeof(noDataBuf), "%s", "NO RAW VIDEO");

	ofPushStyle();
	ofEnableAlphaBlending();
	ofPushMatrix();
	ofTranslate(bounds.x, bounds.y);
	ofNoFill();
	ofSetLineWidth(1.0f);
	const float k = (valid || !metricLive || !S.hasLatest) ? 1.0f : 0.45f; // stale readings never look live
	const OrbitSample L = metricLive ? S.latest : OrbitSample {};
	char buf[32];
	const ofColor markCol[3] = {colors.warning, colors.dataA, colors.dataB};

	// -- Colour swatch, labelled with the metric.
	{
		const OrbitRect sw = Ls.swatch;
		if (!unavailable) {
			ofFill();
			ofSetColor(measured(L.r, L.g, L.b, k));
			ofDrawRectangle(sw.x, sw.y, sw.w, sw.h);
			ofSetColor(L.luma > 0.5f ? ofColor(10, 12, 10) : ofColor(235, 240, 230));
			drawText(title, sw.x + 4.0f, sw.y + 11.0f);
		} else {
			ofSetColor(colors.muted);
			drawText(title, sw.x + 4.0f, sw.y + 11.0f);
		}
		ofNoFill();
		ofSetColor(scaledAlpha(accent, 0.9f * k));
		ofDrawRectangle(sw.x, sw.y, sw.w, sw.h);
	}

	// -- RGB bars with numeric readings (display-encoded, [0,1]).
	if (showBars) {
		const OrbitRect br = Ls.bars;
		const char* names[3] = {"R", "G", "B"};
		const float vals[3] = {L.r, L.g, L.b};
		const float barX = br.x + 10.0f, barW = 34.0f;
		for (int i = 0; i < 3; ++i) {
			const float ry = br.y + 13.0f * i;
			ofNoFill();
			ofSetColor(scaledAlpha(colors.caption, k));
			drawText(names[i], br.x, ry + 10.5f);
			ofSetColor(scaledAlpha(colors.muted, 0.9f));
			ofDrawRectangle(barX, ry + 2.5f, barW, 7.0f);
			if (!unavailable) {
				ofFill();
				ofSetColor(markCol[i].r, markCol[i].g, markCol[i].b, static_cast<int>(255 * k));
				ofDrawRectangle(barX, ry + 2.5f, barW * std::clamp(vals[i], 0.0f, 1.0f), 7.0f);
				std::snprintf(buf, sizeof(buf), "%.2f", vals[i]);
				ofSetColor(valid ? colors.primary : colors.muted);
			} else {
				std::snprintf(buf, sizeof(buf), "--");
				ofSetColor(colors.muted);
			}
			drawText(buf, barX + barW + 4.0f, ry + 10.5f);
		}
	}

	// The Average row is compact: only a ribbon the swatch's height, no time-series chart. The cached
	// geometry is built for the full-size rows, so the ribbon is mapped into the smaller rectangle here.
	const bool compact = metric == OrbitMetric::Avg;
	OrbitRect rb = Ls.ribbon;
	const OrbitRect rg = Ls.rgb;
	if (compact) {
		rb.y = Ls.swatch.y;
		rb.h = Ls.swatch.h;
	}

	// -- Source accent stripe.
	ofFill();
	ofSetColor(scaledAlpha(accent, 0.9f * k));
	ofDrawRectangle(Ls.accent.x, compact ? rb.y : Ls.accent.y, Ls.accent.w, compact ? rb.h : Ls.accent.h);

	// -- Colour ribbon: each bin is filled with the ACTUAL average RGB (never the accent), with the
	// relative-luminance polyline overlaid on a dark halo for contrast on bright and dark bins.
	ofPushMatrix();
	ofTranslate(0.0f, rb.y);
	ofScale(1.0f, rb.h / Ls.ribbon.h);
	ofTranslate(0.0f, -Ls.ribbon.y);
	ofFill();
	ofSetColor(255, 255, 255, 255); // vertex colours carry the measurement
	// Vibrant and Dominant show their palette stack when palette data exists; it replaces the single-colour
	// ribbon and its luminance line.
	const ofMesh* stack = metric == OrbitMetric::Vib ? &d.vibrantStack : metric == OrbitMetric::Dom ? &d.dominantStack : nullptr;
	const bool stacked = metricLive && stack && stack->getNumVertices() > 0;
	if (stacked) stack->draw();
	else if (metricLive && D.ribbonMesh.getNumVertices() > 0) D.ribbonMesh.draw(); // never draw an empty mesh: stale GL vertex state paints grey slabs
	const bool lumaOn = metricLive && !stacked;
	if (stale) { ofSetColor(0, 0, 0, 150); ofDrawRectangle(Ls.ribbon.x, Ls.ribbon.y, Ls.ribbon.w, Ls.ribbon.h); }
	ofNoFill();
	ofSetLineWidth(3.4f);
	ofSetColor(0, 0, 0, static_cast<int>(210 * k));
	if (lumaOn) for (const auto& line : D.lumaLines) line.draw();
	ofSetLineWidth(1.3f);
	ofSetColor(255, 255, 255, static_cast<int>(255 * k));
	if (lumaOn) for (const auto& line : D.lumaLines) line.draw();
	ofFill();
	if (lumaOn) for (const auto& dot : D.lumaDots) {
		ofSetColor(0, 0, 0, static_cast<int>(210 * k)); ofDrawCircle(dot.x, dot.y, 2.2f);
		ofSetColor(255, 255, 255, static_cast<int>(255 * k)); ofDrawCircle(dot.x, dot.y, 1.2f);
	}
	ofPopMatrix();
	ofNoFill();
	ofSetLineWidth(1.0f);
	ofSetColor(scaledAlpha(colors.muted, 0.9f));
	ofDrawRectangle(rb.x, rb.y, rb.w, rb.h);
	if (unavailable && !stacked) { ofSetColor(colors.muted); drawText(noData, rb.x + 6.0f, rb.y + rb.h * 0.5f + 4.5f); }
	else if (stale) { ofSetColor(colors.warning); drawText("RAW STALE", rb.x + 6.0f, rb.y + rb.h * 0.5f + 4.5f); }

	if (!compact) {
		// -- Compact R/G/B time series directly below: same x as the ribbon, same bins.
		ofNoFill();
		ofSetColor(scaledAlpha(colors.muted, 0.9f));
		ofDrawRectangle(rg.x, rg.y, rg.w, rg.h);
		ofSetColor(scaledAlpha(colors.muted, 0.3f));
		ofDrawLine(rg.x, rg.y + rg.h * 0.5f, rg.x + rg.w, rg.y + rg.h * 0.5f);
		ofSetLineWidth(1.2f);
		for (int c = 0; c < 3; ++c) {
			ofSetColor(markCol[c].r, markCol[c].g, markCol[c].b, static_cast<int>(230 * k));
			if (metricLive) for (const auto& line : D.rgbLines[c]) line.draw();
		}
		ofFill();
		for (int c = 0; c < 3; ++c) {
			ofSetColor(markCol[c].r, markCol[c].g, markCol[c].b, static_cast<int>(230 * k));
			if (metricLive) for (const auto& dot : D.rgbDots[c]) ofDrawCircle(dot.x, dot.y, 1.0f);
		}
	}

	if (compact) {
		// -- Thumbnail of the RAW frame behind the newest sample (empty outline when there is none), fitted to the
		// source aspect; and that frame's palette ("Now" breakdown).
		const OrbitRect tb = orbitUnderAverageRect(Ls, Ls.swatch), nr = orbitUnderAverageRect(Ls, Ls.ribbon);
		float tw = tb.w, th = tw / d.thumbnailAspect;
		if (th > tb.h) { th = tb.h; tw = th * d.thumbnailAspect; }
		const float tx = tb.x + (tb.w - tw) * 0.5f, ty = tb.y;
		if (metricLive && d.thumbnailRevision != 0 && d.thumbnail.isAllocated()) {
			ofFill();
			ofSetColor(255, 255, 255, 255);
			d.thumbnail.draw(tx, ty, tw, th);
			if (stale) { ofSetColor(0, 0, 0, 150); ofDrawRectangle(tx, ty, tw, th); }
		}
		ofNoFill();
		ofSetColor(scaledAlpha(colors.muted, 0.9f));
		ofDrawRectangle(tx, ty, tw, th);

		// Dominant coverage as one bar (slot order, "Other" last) with percentages under the segments wide
		// enough to hold them, then the four accent slots (outline = unused).
		const float barH = 14.0f;
		if (metricLive && d.now.valid) {
			float x = nr.x;
			auto segment = [&](float share, const ofColor& fill) {
				const float w = std::min(nr.w * share, nr.x + nr.w - x);
				if (w <= 0.0f) return;
				ofFill();
				ofSetColor(fill);
				ofDrawRectangle(x, nr.y, w, barH);
				std::snprintf(buf, sizeof(buf), "%d%%", int(share * 100.0f + 0.5f));
				const float textW = 8.0f * float(std::strlen(buf));
				if (w >= textW + 2.0f) {
					ofSetColor(valid ? colors.primary : colors.muted);
					drawText(buf, x + (w - textW) * 0.5f, nr.y + barH + 12.0f);
				}
				x += w;
			};
			for (const scenepalette::Entry& e : d.now.dominant)
				if (e.used) segment(e.coverage, measured(srgbEncode(e.r), srgbEncode(e.g), srgbEncode(e.b), k));
			segment(d.now.other, scaledAlpha(colors.muted, 0.45f));
		}
		ofNoFill();
		ofSetColor(scaledAlpha(colors.muted, 0.9f));
		ofDrawRectangle(nr.x, nr.y, nr.w, barH);
		const float ay = nr.y + nr.h - 12.0f;
		ofSetColor(colors.caption);
		drawText("ACCENTS", nr.x, ay + 10.0f);
		for (size_t j = 0; j < scenepalette::kSlots; ++j) {
			const float ax = nr.x + 64.0f + 18.0f * float(j);
			const scenepalette::Entry& e = d.now.vibrant[j];
			if (metricLive && d.now.valid && e.used) {
				ofFill();
				ofSetColor(measured(srgbEncode(e.r), srgbEncode(e.g), srgbEncode(e.b), k));
				ofDrawRectangle(ax, ay, 14.0f, 11.0f);
			}
			ofNoFill();
			ofSetColor(scaledAlpha(colors.muted, 0.9f));
			ofDrawRectangle(ax, ay, 14.0f, 11.0f);
		}
	}

	ofPopMatrix();
	ofPopStyle();
}

void SparklineWidget::drawOrbit(const ofRectangle& bounds, const HudWidgetColors& colors, const HudWidgetInput& input) const {
	const OrbitDrawData& d = *input.orbit;
	if (std::fabs(bounds.width - d.upperW) > 0.5f || std::fabs(bounds.height - d.regionH) > 0.5f) return; // layout not yet built for this size

	// While one observation is edited the editor replaces the other's rows
	// (unreachable while kOrbitMetricSelectionEnabled is false).
	const float lowerY = d.upperH + d.rowGap;
	const ofRectangle upperRect(bounds.x, bounds.y, bounds.width, d.upperH), lowerRect(bounds.x, bounds.y + lowerY, bounds.width, d.lowerH);
	const bool editorUp = d.ui.isOpen() && d.ui.overlayRegion() == OrbitObs::A;
	const bool editorLow = d.ui.isOpen() && d.ui.overlayRegion() == OrbitObs::B;

	if (editorUp) drawOrbitEditor(upperRect, colors, d, d.ui.target());
	else drawOrbitRow(upperRect, colors, d, OrbitMetric::Vib, colors.dataA, true);
	if (editorLow) drawOrbitEditor(lowerRect, colors, d, d.ui.target());
	else {
		drawOrbitRow(ofRectangle(bounds.x, lowerRect.y, bounds.width, d.upperH), colors, d, OrbitMetric::Dom, colors.dataB, true);
		drawOrbitRow(ofRectangle(bounds.x, lowerRect.y + d.upperH + d.rowGap, bounds.width, d.upperH), colors, d, OrbitMetric::Avg,
			colors.secondary, false);
	}

	ofPushStyle();
	ofEnableAlphaBlending();
	ofPushMatrix();
	ofTranslate(bounds.x, bounds.y);
	// -- OC-005 focus / edit indication: a frame around the observation's rows + a short tag. The
	// observation stays fully visible; the frame is HUD focus, not data.
	for (const bool upper : {true, false}) {
		const OrbitObs obs = upper ? OrbitObs::A : OrbitObs::B;
		const bool focused = upper ? d.focusA : d.focusB;
		const bool editing = d.ui.isOpen() && d.ui.target() == obs;
		if (!focused && !editing) continue;
		const float top = upper ? 0.0f : lowerY, height = upper ? d.upperH : d.lowerH;
		if (editing) { // the focused frame is the renderer's shared slot chrome (HudSlotChrome.h)
			ofNoFill();
			ofSetLineWidth(2.0f);
			ofSetColor(colors.warning);
			ofDrawRectangle(0.5f, top + 0.5f, bounds.width - 1.0f, height - 1.0f);
		}
		ofSetLineWidth(1.0f);
		const char* tag = editing ? "EDITING" : "ENTER=EDIT";
		ofFill();
		ofSetColor(0, 0, 0, 170);
		ofDrawRectangle(bounds.width - 8.0f * float(std::strlen(tag)) - 8.0f, top, 8.0f * float(std::strlen(tag)) + 8.0f, 13.0f);
		ofSetColor(editing ? colors.warning : colors.accent);
		drawText(tag, bounds.width - 8.0f * float(std::strlen(tag)) - 4.0f, top + 10.5f);
	}

	ofPopMatrix();
	ofPopStyle();
}

// OC-005 editor overlay: replaces the WHOLE region of the observation that is NOT being edited (so it can
// never overlap the clock, navigation controls or any other HUD region). Left: source FX / RAW; right: metric
// AVG / DOM / VIB; DONE closes and commits. The cursor is a bright frame; the selected option is filled.
void SparklineWidget::drawOrbitEditor(const ofRectangle& bounds, const HudWidgetColors& colors, const OrbitDrawData& d, OrbitObs edited) const {
	const OrbitConfigEditor& ui = d.ui;
	const OrbitEditorLayout lay = orbitEditorLayout(bounds.width, bounds.height);
	ofPushStyle();
	ofEnableAlphaBlending();
	ofPushMatrix();
	ofTranslate(bounds.x, bounds.y);
	ofFill();
	ofSetColor(0, 0, 0, 205);
	ofDrawRectangle(0.0f, 0.0f, bounds.width, bounds.height);
	ofNoFill();
	ofSetLineWidth(1.0f);
	ofSetColor(colors.warning);
	ofDrawRectangle(0.5f, 0.5f, bounds.width - 1.0f, bounds.height - 1.0f);

	char buf[16];
	std::snprintf(buf, sizeof(buf), "EDIT %s", orbitObsText(edited));
	ofSetColor(colors.warning);
	drawText(buf, lay.title.x, lay.title.y + 10.5f);
	ofSetColor(colors.caption);
	drawText("METRIC", lay.metricHeader.x, lay.metricHeader.y + 10.5f);

	static const char* const kLabel[kOrbitEditItemCount] = {"AVG", "DOM", "VIB", "DONE"};
	for (int i = 0; i < kOrbitEditItemCount; ++i) {
		const OrbitEditItem it = OrbitEditItem(i);
		const OrbitEditRect& r = lay.item[size_t(i)];
		const bool sel = ui.selected(it);
		const bool cur = ui.cursor() == it;
		if (sel) {
			ofFill();
			ofSetColor(colors.accent.r, colors.accent.g, colors.accent.b, 70);
			ofDrawRectangle(r.x, r.y, r.w, r.h);
		}
		ofNoFill();
		ofSetLineWidth(cur ? 2.4f : 1.0f);
		ofSetColor(cur ? colors.accent : colors.muted);
		ofDrawRectangle(r.x, r.y, r.w, r.h);
		ofSetLineWidth(1.0f);
		const float tw = 8.0f * float(std::strlen(kLabel[i]));
		ofSetColor(sel || cur ? colors.primary : colors.caption);
		const bool done = it == OrbitEditItem::Done;
		drawText(kLabel[i], r.x + (r.w - tw) * 0.5f, r.y + (done ? 10.5f : r.h * 0.5f + 4.0f));
	}
	ofPopMatrix();
	ofPopStyle();
}

void SparklineWidget::draw(const ofRectangle& bounds, const HudWidgetColors& colors, const HudWidgetInput& input) const {
	if (input.orbit) {
		// Diagnostic only (EXPERIENCE_RUNTIME_ORBIT_DRAW=0, default on): skip the Orbit draw so HUD draw
		// cost can be compared with/without it. Model/snapshot work and every other widget are unchanged.
		static const bool orbitDrawOn = [] { const char* e = std::getenv("EXPERIENCE_RUNTIME_ORBIT_DRAW"); return !(e && e[0] == '0'); }();
		if (orbitDrawOn) drawOrbit(bounds, colors, input);
		return;
	}
	if (input.vitals) { drawVitals(bounds, colors, input); return; }
	if (input.historySamples.empty()) return; // nothing tracked yet — not an error, just no data

	ofPushStyle();
	ofEnableAlphaBlending();
	ofNoFill();

	if (!input.captionText.empty()) {
		ofFill();
		ofSetColor(scaledAlpha(captionColor(colors, input.findRole("value")), 1.0f));
		// Fixed native pixel-space budget (see HudWidgetDrawUtils.h's v1
		// typography strategy comment) — not scale-adjusted.
		const auto& caption = textCache_.truncateToWidth(input.captionText, bounds.width);
		drawText(caption.text, bounds.x, bounds.y + wu(bounds, 10.0f));
		ofNoFill();
	}

	float minV = input.historyStats.hasData ? input.historyStats.minValue : 0.0f;
	float maxV = input.historyStats.hasData ? input.historyStats.maxValue : 1.0f;
	float range = std::max(1e-6f, maxV - minV);

	float plotTop = bounds.y + wu(bounds, 14.0f);
	float plotHeight = std::max(1.0f, bounds.height - wu(bounds, 18.0f));

	ofPolyline line;
	bool building = false;
	size_t n = input.historySamples.size();
	for (size_t i = 0; i < n; ++i) {
		const auto& sample = input.historySamples[i];
		float u = (n > 1) ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
		float x = bounds.x + u * bounds.width;
		if (sample.gap) {
			// A gap breaks the polyline into a separate segment rather
			// than interpolating across it or drawing a fabricated 0 —
			// "never insert zero into a history for a missing source"
			// applies to what's DRAWN here too, not just what's stored.
			if (building && line.size() > 1) {
				ofSetColor(scaledAlpha(colors.secondary, 0.85f));
				ofSetLineWidth(std::max(1.0f, wu(bounds, 1.2f)));
				line.draw();
			}
			line.clear();
			building = false;
			continue;
		}
		float normalized = (sample.value - minV) / range;
		float y = plotTop + (1.0f - std::clamp(normalized, 0.0f, 1.0f)) * plotHeight;
		line.addVertex(x, y);
		building = true;
	}
	if (building && line.size() > 1) {
		ofSetColor(scaledAlpha(colors.secondary, 0.85f));
		ofSetLineWidth(std::max(1.0f, wu(bounds, 1.2f)));
		line.draw();
	}

	if (input.historyStats.hasData && input.historyStats.eventPulse) {
		ofFill();
		ofSetColor(scaledAlpha(colors.accent, 0.9f));
		float x = bounds.x + bounds.width;
		float y = plotTop + (1.0f - std::clamp((input.historySamples.back().value - minV) / range, 0.0f, 1.0f)) * plotHeight;
		ofDrawCircle(x, y, wu(bounds, 2.5f));
	}

	ofPopStyle();
}

} // namespace hudpresent
