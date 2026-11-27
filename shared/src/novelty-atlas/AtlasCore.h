#pragma once
// AtlasCore - pure, OpenFrameworks-free logic of the Novelty Atlas scene.
// Shared by the standalone sketch, the production adapter (via AtlasEngine.h) and the bare-compiler unit tests
// (sketches/experience_runtime/test/novelty_atlas_tests.cpp).
//
// WHAT IT MEASURES: regional VISUAL change in a 12 x 7 grid over the visible (cover-cropped) source area, using a
// 96 x 56 RGB analysis image (exactly 8 x 8 analysis pixels per cell) sampled at 8 Hz. It selects changed image
// AREAS. It does not recognise, track or segment objects, does no optical flow and cannot tell camera motion from
// object motion (broad change is only labelled "broad visual change").
//
// CLOCK ("active time"): the sum of per-update dt (each capped at kMaxStepSeconds) over updates in which valid media
// was FLOWING. It stops while media is unavailable/stalled. Event capture times, specimen ages, persistence,
// cooldowns, inspection length and baseline adaptation are all measured on this one clock, so displayed ages stay
// truthful and a stall never fast-forwards the state machine.
//
// PER-CELL SIGNAL (all fixed, bounded mappings; nothing is rescaled per window, so still footage stays near 0):
//   dev   = max(|meanLuma - baselineLuma|, mean |meanRGB - baselineRGB|)      deviation from slow baseline
//   diff  = mean over the cell's 64 pixels of |luma_t - luma_{t-1}|            short-term change; survives
//                                                                              opposing changes that cancel in the mean
//   inst  = max(map(dev, kDevFloor, kDevFull), map(diff, kDiffFloor, kDiffFull))   0..1, scored against the PREVIOUS
//                                                                              baseline, which is updated afterwards
//   smooth= time-based attack/release smoothing of inst (kAttackTau / kReleaseTau)
// Baseline: exponential moving average, time constant Tuning::baselineTau (2-4 s depending on variant).
// Hysteresis: a cell becomes ACTIVE at smooth >= enter and stays so until smooth < exit.
// Candidates: 4-connected components of active cells; a cell is MATURE once active for >= persistSeconds. A candidate
// needs >= 2 mature cells (or 1 mature cell with a strong score), at most kMaxCandCells cells; at most kMaxCand are
// kept, ranked by score, concentration and a recency penalty against recent events' locations.
// Broad change (cut/flash/pan): if >= broadFrac of cells have inst >= enter in ONE sample, the detector enters
// Settling: baseline is re-seeded from the current image every sample until the picture has been calm for
// kSettleSeconds; no candidates and no events are created meanwhile.
// Discontinuities (first frame, clip change, seek, loop wrap, reactivation, stall): next image only seeds the baseline.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace natlas {

constexpr int kCols = 12, kRows = 7, kCells = kCols * kRows;
constexpr int kAnW = 96, kAnH = 56, kBlock = 8;            // 96/12 == 56/7 == 8 analysis pixels per cell edge
constexpr float kAnalysisInterval = 1.f / 8.f;
constexpr float kMaxStepSeconds = 0.25f;
constexpr float kStaleAnalysisSeconds = 1.0f;               // gap between analysis images beyond which diffs are not trusted
constexpr int kMaxCand = 6;
constexpr int kMaxSelCols = 3, kMaxSelRows = 2;             // selected/inspected region never exceeds 3 x 2 cells (busy footage -> window on the strongest cells)
constexpr int kMaxCandCells = 30;                           // ~36% of the grid; larger = not a "region"
constexpr int kEventCap = 8;                                // retained events (ghost brackets + specimens)
constexpr int kMaxDisplaySpecimens = 5;                     // Contact Sheet shows up to 5 frozen specimens (other compositions fewer)
constexpr int kSnapSlots = kMaxDisplaySpecimens + 1;        // displayed + 1 staging
constexpr int kSnapW = 256, kSnapH = 144;                   // 16:9 specimens, no stretching, no letterbox needed
constexpr int kTraceCap = 64;                               // 8 s of local-change samples at 8 Hz
constexpr float kSnapAspect = float(kSnapW) / float(kSnapH);

// ---- fixed score mappings ------------------------------------------------------------------------------------
constexpr float kDevFloor = 0.025f, kDevFull = 0.22f;       // ~6 / 56 levels of 255 (compression noise sits below the floor)
constexpr float kDiffFloor = 0.012f, kDiffFull = 0.10f;
constexpr float kAttackTau = 0.15f, kReleaseTau = 0.50f;
constexpr float kWarmupSeconds = 1.0f;                      // after any (re)seed before candidates may form
constexpr float kSettleSeconds = 1.5f;                      // calm needed after broad change
constexpr float kReleaseFadeSeconds = 0.6f;
constexpr float kMinInspectSeconds = 1.5f, kLowReleaseSeconds = 1.2f;
constexpr float kGhostLife = 10.f, kSnapLife = 30.f;        // active seconds
constexpr float kRecencyWindow = 6.f;
constexpr float kFullActivityMean = 0.25f;                  // mean smooth score that reads as overall activity 1.0
constexpr float kSelectMinRank = 0.22f;
// SAFE AREA: the runtime cover-crops the 1280x720 scene into a ~1.5:1 rounded/beveled media viewport (about 7% of the
// width is cut at each side, plus corner radii and a bottom-right bevel), so labels keep 9.5% / 8% insets.
constexpr float kSafeX = 0.095f, kSafeY = 0.08f;
constexpr float kAvoidPad = 30.f;                           // px clearance kept between the inspection stack and the primary region (its ID label sits here)

inline float mapLinear(float x, float lo, float hi) { return std::min(1.f, std::max(0.f, (x - lo) / (hi - lo))); }

// ---- curated variants (RECONFIGURE cycles these; raw thresholds are never exposed) ------------------------------
struct Tuning {
	const char* id; const char* label;
	float enter, exit, persist, inspect, cooldown, baselineTau, broadFrac;
};
constexpr int kVariantCount = 3;
inline const Tuning& tuningFor(int v) {
	static const Tuning t[kVariantCount] = {
		{"standard",  "STANDARD",  0.40f, 0.20f, 0.40f, 4.0f, 2.0f, 3.0f, 0.50f},
		{"sensitive", "SENSITIVE", 0.30f, 0.15f, 0.30f, 3.0f, 1.5f, 2.0f, 0.55f},
		{"calm",      "CALM",      0.50f, 0.28f, 0.50f, 5.0f, 3.0f, 4.0f, 0.45f},
	};
	return t[((v % kVariantCount) + kVariantCount) % kVariantCount];
}

// ---- geometry ----------------------------------------------------------------------------------------------------
struct Pt { float x = 0, y = 0; };
struct Rect {
	float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	float w() const { return x1 - x0; }
	float h() const { return y1 - y0; }
	Pt center() const { return {(x0 + x1) * 0.5f, (y0 + y1) * 0.5f}; }
};
inline bool intersects(const Rect& a, const Rect& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
inline float overlapArea(const Rect& a, const Rect& b) {
	const float w = std::min(a.x1, b.x1) - std::max(a.x0, b.x0), h = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
	return (w > 0 && h > 0) ? w * h : 0.f;
}
inline Rect padded(const Rect& r, float p) { return {r.x0 - p, r.y0 - p, r.x1 + p, r.y1 + p}; }

// The ONE source<->display transform. Display (scene) coordinates are normalised (u,v) in [0,1], origin top-left.
// Source coordinates are normalised to the FULL decoded frame ([0,1], origin top-left). The display shows an
// aspect-preserving COVER crop: scale s = max(W/sw, H/sh); the visible source window is centred and may cut one
// axis. Grid cells, brackets, leaders, the analysis image and the inspection UVs all go through this map.
struct ViewMap {
	float sw = 16, sh = 9, W = 16, H = 9;
	float nx0 = 0, ny0 = 0, nw = 1, nh = 1; // visible window in source-normalised coordinates
	static ViewMap make(float srcW, float srcH, float sceneW, float sceneH) {
		ViewMap m; m.sw = std::max(1.f, srcW); m.sh = std::max(1.f, srcH); m.W = std::max(1.f, sceneW); m.H = std::max(1.f, sceneH);
		const float s = std::max(m.W / m.sw, m.H / m.sh);
		m.nw = std::min(1.f, (m.W / s) / m.sw); m.nh = std::min(1.f, (m.H / s) / m.sh);
		m.nx0 = (1.f - m.nw) * 0.5f; m.ny0 = (1.f - m.nh) * 0.5f;
		return m;
	}
	Pt toSource(Pt d) const { return {nx0 + d.x * nw, ny0 + d.y * nh}; }
	Pt toDisplay(Pt s) const { return {(s.x - nx0) / nw, (s.y - ny0) / nh}; }
	Rect toSource(const Rect& r) const { Pt a = toSource(Pt{r.x0, r.y0}), b = toSource(Pt{r.x1, r.y1}); return {a.x, a.y, b.x, b.y}; }
	Rect toDisplay(const Rect& r) const { Pt a = toDisplay(Pt{r.x0, r.y0}), b = toDisplay(Pt{r.x1, r.y1}); return {a.x, a.y, b.x, b.y}; }
	bool sameAs(const ViewMap& o) const { return std::fabs(sw - o.sw) + std::fabs(sh - o.sh) + std::fabs(W - o.W) + std::fabs(H - o.H) < 1e-3f; }
};

// Downsample the VISIBLE source window of an interleaved 8-bit image (1, 3 or 4 channels) to kAnW x kAnH RGB using a
// 2 x 2 tap per analysis pixel. Reads only the visible crop, so detection never sees offscreen content.
inline void downsampleVisible(const uint8_t* px, int w, int h, int channels, const ViewMap& vm, uint8_t* out /*kAnW*kAnH*3*/) {
	for (int y = 0; y < kAnH; y++) {
		for (int x = 0; x < kAnW; x++) {
			int acc[3] = {0, 0, 0};
			for (int ty = 0; ty < 2; ty++) {
				for (int tx = 0; tx < 2; tx++) {
					const float u = (x + 0.25f + 0.5f * tx) / kAnW, v = (y + 0.25f + 0.5f * ty) / kAnH;
					const int sx = std::min(w - 1, std::max(0, int((vm.nx0 + u * vm.nw) * w)));
					const int sy = std::min(h - 1, std::max(0, int((vm.ny0 + v * vm.nh) * h)));
					const uint8_t* p = px + (size_t(sy) * w + sx) * channels;
					if (channels >= 3) { acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2]; }
					else { acc[0] += p[0]; acc[1] += p[0]; acc[2] += p[0]; }
				}
			}
			uint8_t* o = out + (size_t(y) * kAnW + x) * 3;
			o[0] = uint8_t(acc[0] >> 2); o[1] = uint8_t(acc[1] >> 2); o[2] = uint8_t(acc[2] >> 2);
		}
	}
}

// Playback-position discontinuity (loop wrap or seek). elapsed = active time since prevPos was read.
inline bool isPositionDiscontinuity(float prevPos, float pos, float elapsed) {
	if (pos < prevPos - 0.25f) return true;
	if (pos > prevPos + elapsed * 2.f + 1.0f) return true;
	return false;
}

// ---- layout (OF-free so it is unit-tested) -------------------------------------------------------------------------
// Stable predefined anchors for the inspection stack (window + two specimen thumbs), in display-normalised units of
// a W x H scene. Inset from the edges (safe area) to clear the rounded/beveled viewport corners.
struct Layout {
	Rect window, thumb[2], panel;
	int anchor = 0;
};
enum Anchor { TopRight = 0, TopLeft = 1, BottomRight = 2, BottomLeft = 3 };
constexpr int kAnchorCount = 4;
inline Layout layoutFor(int anchor, float W, float H) {
	const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	const float ww = std::floor(W * 0.30f), wh = std::floor(ww * 9.f / 16.f);
	const float capH = 16.f, gap = 10.f, tw = std::floor(W * 0.115f), th = std::floor(tw * 9.f / 16.f), tCap = 14.f;
	const float stackH = capH + wh + gap + th + tCap;
	Layout L; L.anchor = anchor;
	const bool right = (anchor == TopRight || anchor == BottomRight), top = (anchor == TopRight || anchor == TopLeft);
	const float x = right ? W - mx - ww : mx, y = top ? my : H - my - stackH;
	L.window = {x, y + capH, x + ww, y + capH + wh};
	const float ty = L.window.y1 + gap;
	L.thumb[0] = {x, ty, x + tw, ty + th};
	L.thumb[1] = {x + tw + 8.f, ty, x + 2 * tw + 8.f, ty + th};
	L.panel = {x, y, x + ww, y + stackH};
	return L;
}
// Choose the anchor for a new inspection: keep prev if it does not cover the (padded) primary rect; otherwise the
// first clear anchor in fixed preference order; otherwise the least-overlapping one. Pure function of its inputs.
inline int chooseAnchor(const Rect& primaryPx, int prev, float W, float H) {
	const Rect pr = padded(primaryPx, kAvoidPad);
	if (!intersects(layoutFor(prev, W, H).panel, pr)) return prev;
	static const int order[kAnchorCount] = {TopRight, TopLeft, BottomRight, BottomLeft};
	int best = prev; float bestA = 1e30f;
	for (int a : order) {
		if (a == prev) continue;
		const float o = overlapArea(layoutFor(a, W, H).panel, pr);
		if (o <= 0.f) return a;
		if (o < bestA) { bestA = o; best = a; }
	}
	return best;
}
// Fine elbow leader from the source rect to the window. Both ends sit exactly on the two rectangles' edges
// (midpoints of facing sides). Horizontal-first when the rects are separated in x, vertical-first otherwise.
struct Leader { Pt p[4]; };
inline Leader leaderBetween(const Rect& src, const Rect& win) {
	Leader L; const Pt sc = src.center(), wc = win.center();
	if (win.x0 >= src.x1 || win.x1 <= src.x0) {
		const bool toRight = wc.x > sc.x;
		const Pt a = {toRight ? src.x1 : src.x0, sc.y}, b = {toRight ? win.x0 : win.x1, wc.y};
		const float xm = (a.x + b.x) * 0.5f;
		L.p[0] = a; L.p[1] = {xm, a.y}; L.p[2] = {xm, b.y}; L.p[3] = b;
	} else {
		const bool down = wc.y > sc.y;
		const Pt a = {sc.x, down ? src.y1 : src.y0}, b = {wc.x, down ? win.y0 : win.y1};
		const float ym = (a.y + b.y) * 0.5f;
		L.p[0] = a; L.p[1] = {a.x, ym}; L.p[2] = {b.x, ym}; L.p[3] = b;
	}
	return L;
}
// Fit a display-normalised rect to the specimen aspect (16:9 in PIXELS), at least 2 cells wide and at most 60% of the
// scene width (an oversized region is documented to be cropped about its centre), shifted to stay inside [0,1].
inline Rect fitInspectionRect(const Rect& r, float W, float H) {
	float w = r.w() * W, h = r.h() * H;
	const Pt c = r.center();
	if (w / std::max(1e-3f, h) < kSnapAspect) w = h * kSnapAspect; else h = w / kSnapAspect;
	const float minW = 2.f * W / kCols, maxW = 0.6f * W;
	if (w < minW) { w = minW; h = w / kSnapAspect; }
	if (w > maxW) { w = maxW; h = w / kSnapAspect; }
	if (h > H) { h = H; w = h * kSnapAspect; }
	Rect o = {c.x - w / (2 * W), c.y - h / (2 * H), c.x + w / (2 * W), c.y + h / (2 * H)};
	float dx = 0, dy = 0;
	if (o.x0 < 0) dx = -o.x0; else if (o.x1 > 1) dx = 1 - o.x1;
	if (o.y0 < 0) dy = -o.y0; else if (o.y1 > 1) dy = 1 - o.y1;
	return {o.x0 + dx, o.y0 + dy, o.x1 + dx, o.y1 + dy};
}


// ---- compositions --------------------------------------------------------------------------------------------------
// The detector, state machine and event records are identical in every composition. A composition only decides how a
// selected region is PRESENTED (layout, which specimens are shown, which shared effect is applied). NextMode steps it.
enum class Composition { FieldNotes = 0, ContactSheet, Lens, SplitReveal, Differential, ColorTrays };
constexpr int kCompositionCount = 6;
struct CompositionInfo { const char* id; const char* label; int maxSpecimens; };
inline const CompositionInfo& compositionInfo(int c) {
	static const CompositionInfo t[kCompositionCount] = {
		{"field_notes",   "FIELD NOTES",   2},
		{"contact_sheet", "CONTACT SHEET", kMaxDisplaySpecimens},
		{"lens",          "LENS",          0},
		{"split_reveal",  "SPLIT REVEAL",  2},
		{"differential",  "DIFFERENTIAL",  0},
		{"color_trays",   "COLOR TRAYS",   0},   // colour inspection, not change: see AtlasColor.h
	};
	return t[((c % kCompositionCount) + kCompositionCount) % kCompositionCount];
}

// Contact Sheet: a vertical proof strip along the left or right safe edge. tile[0] is the live sample, tile[1..n] the
// frozen specimens (newest first). `right` picks the side; the strip never overlaps the inset safe area.
struct StripLayout { Rect panel; Rect tile[kMaxDisplaySpecimens + 1]; int count = 0; bool right = true; };
inline StripLayout stripLayout(bool right, float W, float H, int specimens) {
	StripLayout L; L.right = right;
	const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	const float cap = 14.f, gap = 6.f;
	L.count = 1 + std::max(0, std::min(specimens, kMaxDisplaySpecimens));
	// Tiles shrink just enough that the whole strip (live tile + specimens + captions) fits between the vertical insets.
	const float th = std::min(std::floor(W * 0.115f * 9.f / 16.f), std::floor((H - 2 * my - 16.f) / L.count) - cap - gap);
	const float tw = std::floor(th * 16.f / 9.f);
	const float x = right ? W - mx - tw : mx;
	float y = my + 16.f;
	for (int i = 0; i < L.count; i++) { L.tile[i] = {x, y, x + tw, y + th}; y += th + cap + gap; }
	L.panel = {x - 6.f, my, x + tw + 6.f, y};
	return L;
}
// Which side of the screen the strip takes: right unless the primary region would sit under it.
inline bool chooseStripRight(const Rect& primaryPx, bool prevRight, float W, float H) {
	const Rect pr = padded(primaryPx, kAvoidPad);
	if (!intersects(stripLayout(prevRight, W, H, kMaxDisplaySpecimens).panel, pr)) return prevRight;
	return !prevRight;
}

// Lens: the selected rect magnified IN PLACE about its centre, kept 16:9, inside the safe area and below 62% of the scene.
inline Rect lensRect(const Rect& primaryPx, float W, float H, float scale = 1.6f) {
	const float mx = std::floor(W * kSafeX), my = std::floor(H * kSafeY);
	float w = primaryPx.w() * scale, h = w * 9.f / 16.f;
	w = std::min(w, std::min(0.62f * W, W - 2 * mx)); h = w * 9.f / 16.f;
	if (h > H - 2 * my) { h = H - 2 * my; w = h * 16.f / 9.f; }
	const Pt c = primaryPx.center();
	Rect r = {c.x - w / 2, c.y - h / 2, c.x + w / 2, c.y + h / 2};
	float dx = 0, dy = 0;
	if (r.x0 < mx) dx = mx - r.x0; else if (r.x1 > W - mx) dx = (W - mx) - r.x1;
	if (r.y0 < my) dy = my - r.y0; else if (r.y1 > H - my) dy = (H - my) - r.y1;
	return {r.x0 + dx, r.y0 + dy, r.x1 + dx, r.y1 + dy};
}

// Split Reveal: the frame is pushed to one side and scaled (affine: px' = tx + s*px), and the live sample is enlarged
// into a column on the other side. e = eased 0..1 (0 = full-frame, 1 = fully split). Sides mirror when the region lies
// on the column's side so the column never covers the region.
struct SplitLayout { float s = 1.f, tx = 0.f, ty = 0.f; Rect column, crop, thumb[2]; bool videoLeft = true; };
constexpr float kSplitScale = 0.56f;
inline bool chooseSplitVideoLeft(const Rect& primaryPx, bool prevLeft, float W) {
	// Region centre in the unscaled frame; keep the video where the region already is to minimise travel.
	const float cx = primaryPx.center().x / std::max(1.f, W);
	if (prevLeft && cx > 0.72f) return false;
	if (!prevLeft && cx < 0.28f) return true;
	return prevLeft;
}
inline SplitLayout splitLayout(bool videoLeft, float e, float W, float H) {
	SplitLayout L; L.videoLeft = videoLeft;
	const float mx = std::floor(W * kSafeX);
	const float s1 = kSplitScale, vw = W * s1, vh = H * s1;
	const float tx1 = videoLeft ? mx : W - mx - vw, ty1 = (H - vh) * 0.5f;
	L.s = 1.f + (s1 - 1.f) * e; L.tx = tx1 * e; L.ty = ty1 * e;
	const float colX0 = videoLeft ? tx1 + vw + 18.f : mx, colX1 = videoLeft ? W - mx : tx1 - 18.f;
	const float cw = colX1 - colX0, ch = std::floor(cw * 9.f / 16.f);
	L.column = {colX0, ty1, colX1, ty1 + vh};
	L.crop = {colX0, ty1 + 18.f, colX1, ty1 + 18.f + ch};
	const float tw = std::floor((cw - 8.f) * 0.5f), th = std::floor(tw * 9.f / 16.f), ty = L.crop.y1 + 40.f;
	L.thumb[0] = {colX0, ty, colX0 + tw, ty + th};
	L.thumb[1] = {colX0 + tw + 8.f, ty, colX0 + 2 * tw + 8.f, ty + th};
	return L;
}
inline Rect splitMapRect(const Rect& r, const SplitLayout& L) { return {L.tx + L.s * r.x0, L.ty + L.s * r.y0, L.tx + L.s * r.x1, L.ty + L.s * r.y1}; }

// Differential: window geometry is the Field Notes stack; "entry" and "now" chips replace the specimen thumbs.

// ---- records -----------------------------------------------------------------------------------------------------
enum class State { Unavailable, Warming, Surveying, Inspecting, Releasing, Settling };

struct Candidate {
	Rect cells;            // inclusive-exclusive grid rect in CELL units (c0, r0, c1, r1)
	int count = 0, mature = 0;
	float mean = 0, peak = 0, rank = 0;
};
struct Event {
	bool valid = false, captured = false;
	uint32_t number = 0;       // shown as EV-nnn
	uint32_t gen = 0;          // media generation the event belongs to
	Rect srcRect;              // source-normalised (full frame) - FIXED for the event's life
	float startClock = 0, captureClock = 0, score = 0;
	int slot = -1;             // specimen texture slot, -1 = none (never captured / evicted)
};
struct CaptureJob { int slot = -1; int event = -1; Rect srcRect; uint32_t gen = 0; };

class Core {
public:
	Core() { resetAll(); }

	// ---- configuration / lifecycle ---------------------------------------------------------------------------------
	void setView(const ViewMap& vm) { view_ = vm; }
	const ViewMap& view() const { return view_; }
	int variant() const { return variant_; }
	// How many frozen specimens the active composition displays (0..kMaxDisplaySpecimens). Slot protection follows it.
	void setMaxSpecimens(int n) { maxSpec_ = std::max(0, std::min(n, kMaxDisplaySpecimens)); }
	int maxSpecimens() const { return maxSpec_; }
	// RECONFIGURE: pick a curated variant and rebaseline the detector. Events/specimens stay (same media).
	void setVariant(int v) { variant_ = ((v % kVariantCount) + kVariantCount) % kVariantCount; t_ = tuningFor(variant_); resetDetector(); }
	// Scene (re)activation / shutdown: nothing from a previous visit may persist.
	void resetAll() {
		clock_ = 0.f; animClock_ = 0.f; mediaGen_++; eventCounter_ = 0;
		clearEvents(); setVariantKeepingNothing(variant_); resetDetector(); available_ = true; flowing_ = false;
	}
	// Media change / seek / loop wrap: the next image only seeds the baseline, and annotations referring to the old
	// content are dropped (events, specimens, ghosts, inspection, pending capture).
	void markDiscontinuity() { mediaGen_++; clearEvents(); resetDetector(); }
	// Long stall of the same media: rebaseline only (the clip is unchanged, so events remain truthful).
	void markStall() { resetDetector(); }
	void markUnavailable() { if (state_ != State::Unavailable) { resetDetector(); state_ = State::Unavailable; } available_ = false; }
	void markAvailable() { if (!available_) { available_ = true; resetDetector(); } }

	// ---- timeline ---------------------------------------------------------------------------------------------------
	void advance(float dt, bool flowing) {
		flowing_ = flowing;
		animClock_ += std::min(std::max(dt, 0.f), kMaxStepSeconds);
		if (!flowing || !available_) return;
		const float step = std::min(std::max(dt, 0.f), kMaxStepSeconds);
		clock_ += step; sinceAnalysis_ += step;
		tickState();
	}
	bool analysisDue() const { return flowing_ && available_ && sinceAnalysis_ >= kAnalysisInterval - 1e-4f; }

	// One new decoded image (kAnW x kAnH RGB). Never call for a repeated frame.
	void submitAnalysis(const uint8_t* rgb) {
		const float dt = std::min(sinceAnalysis_, 0.5f);
		sinceAnalysis_ = 0.f;
		if (!available_) return;
		if (state_ == State::Unavailable) state_ = State::Warming;
		if (!haveBase_ || (haveLast_ && (clock_ - lastSubmitClock_) > kStaleAnalysisSeconds)) {
			seedFrom(rgb); lastSubmitClock_ = clock_; return;
		}
		lastSubmitClock_ = clock_;
		measure(rgb, dt);
	}

	// ---- results -----------------------------------------------------------------------------------------------------
	State state() const { return state_; }
	float clock() const { return clock_; }
	float animClock() const { return animClock_; }
	uint32_t mediaGeneration() const { return mediaGen_; }
	const Tuning& tuning() const { return t_; }
	float cellScore(int c) const { return smooth_[c]; }
	bool cellActive(int c) const { return active_[c]; }
	bool haveActivity() const { return state_ != State::Unavailable && state_ != State::Warming && haveBase_; }
	float overallActivity() const {
		float s = 0; for (int i = 0; i < kCells; i++) s += smooth_[i];
		return std::min(1.f, (s / kCells) / kFullActivityMean);
	}
	int candidateCount() const { return nCand_; }
	const Candidate& candidate(int i) const { return cand_[i]; }
	int activeCellCount() const { int n = 0; for (int i = 0; i < kCells; i++) n += active_[i] ? 1 : 0; return n; }

	bool inspecting() const { return state_ == State::Inspecting; }
	int currentEvent() const { return (state_ == State::Inspecting || state_ == State::Releasing) ? curEvent_ : -1; }
	float inspectProgress() const { return state_ == State::Inspecting ? std::min(1.f, (clock_ - events_[curEvent_].startClock) / t_.inspect) : 0.f; }
	// Opacity of the primary annotation: eases in on selection, fades while releasing, 0 otherwise.
	float primaryAlpha() const {
		if (state_ == State::Inspecting) return std::min(1.f, (clock_ - events_[curEvent_].startClock) / 0.25f);
		if (state_ == State::Releasing) return std::max(0.f, 1.f - (clock_ - releaseStart_) / kReleaseFadeSeconds);
		return 0.f;
	}
	float selectedStrength() const { return selStrength_; }
	int anchor() const { return anchor_; }
	// Best other candidate that does not overlap the primary rect (or best overall while surveying).
	int secondaryCandidate() const { return secondary_; }
	int traceCount() const { return traceN_; }
	float traceAt(int i) const { return trace_[(traceHead_ - traceN_ + i + kTraceCap * 2) % kTraceCap]; } // oldest first

	// Events: kEventCap retained, ring-overwritten oldest first.
	const Event& event(int i) const { return events_[i]; }
	int eventSlots() const { return kEventCap; }
	int retainedEvents() const { int n = 0; for (auto& e : events_) n += e.valid ? 1 : 0; return n; }
	uint32_t eventsTotal() const { return eventCounter_; }
	float ageOf(const Event& e) const { return clock_ - e.captureClock; }
	// Ghost brackets: recent, same-media events other than the current one. Writes indices; returns count (<= kEventCap).
	int ghosts(int* out) const {
		int n = 0;
		for (int i = 0; i < kEventCap; i++) {
			const Event& e = events_[i];
			if (!e.valid || e.gen != mediaGen_ || i == currentEvent()) continue;
			if (clock_ - e.startClock < kGhostLife) out[n++] = i;
		}
		return n;
	}
	// Displayed specimens: newest two captured, non-expired, same-media events other than the one being inspected.
	int specimens(int* out /*[kMaxDisplaySpecimens]*/) const {
		int idx[kEventCap], n = 0;
		for (int i = 0; i < kEventCap; i++) if (specimenEligible(i)) idx[n++] = i;
		std::sort(idx, idx + n, [this](int a, int b) { return events_[a].captureClock > events_[b].captureClock; });
		const int m = std::min(maxSpec_, n);
		for (int i = 0; i < m; i++) out[i] = idx[i];
		return m;
	}

	// ---- specimen capture hand-shake (GL work stays in the engine) -------------------------------------------------
	const CaptureJob* pendingCapture() const { return job_.event >= 0 ? &job_ : nullptr; }
	void captureDone() {
		if (job_.event < 0) return;
		for (auto& e : events_) if (e.valid && e.slot == job_.slot) e.slot = -1; // evict the holder (never a displayed one)
		Event& e = events_[job_.event];
		if (e.valid && e.gen == job_.gen) { e.slot = job_.slot; e.captured = true; e.captureClock = clock_; }
		job_ = CaptureJob();
	}
	void captureFailed() { job_ = CaptureJob(); }

	// Slots in use by specimens that are (or will be) displayed, excluding the event being captured.
	int freeSlot() const {
		bool used[kSnapSlots] = {};
		int idx[kEventCap], n = 0;
		for (int i = 0; i < kEventCap; i++) if (specimenEligible(i, true)) idx[n++] = i;
		std::sort(idx, idx + n, [this](int a, int b) { return events_[a].captureClock > events_[b].captureClock; });
		for (int i = 0; i < n && i < maxSpec_; i++) used[events_[idx[i]].slot] = true;
		for (int s = 0; s < kSnapSlots; s++) if (!used[s]) return s;
		return 0;
	}

private:
	void setVariantKeepingNothing(int v) { variant_ = v; t_ = tuningFor(v); }
	bool specimenEligible(int i, bool includeCurrent = false) const {
		const Event& e = events_[i];
		if (!e.valid || !e.captured || e.slot < 0 || e.gen != mediaGen_) return false;
		if (!includeCurrent && i == currentEvent()) return false;
		return (clock_ - e.captureClock) < kSnapLife;
	}
	void clearEvents() {
		for (auto& e : events_) e = Event();
		job_ = CaptureJob(); curEvent_ = -1; traceN_ = 0; traceHead_ = 0; selStrength_ = 0; secondary_ = -1;
	}
	void resetDetector() {
		haveBase_ = false; haveLast_ = false; sinceAnalysis_ = 0.f; lastSubmitClock_ = clock_;
		std::fill(std::begin(smooth_), std::end(smooth_), 0.f);
		std::fill(std::begin(active_), std::end(active_), false);
		std::fill(std::begin(activeSince_), std::end(activeSince_), 0.f);
		std::fill(std::begin(run_), std::end(run_), 0.f); std::fill(std::begin(gap_), std::end(gap_), 0);
		nCand_ = 0; secondary_ = -1; selStrength_ = 0;
		if (state_ == State::Inspecting || state_ == State::Releasing) { curEvent_ = -1; job_ = CaptureJob(); }
		state_ = State::Warming; warmUntil_ = 0.f; settleUntil_ = 0.f; cooldownUntil_ = 0.f;
		if (!available_) state_ = State::Unavailable;
	}

	struct CellStat { float rgb[3]; float luma; };
	static float lumaOf(const uint8_t* p) { return (77.f * p[0] + 150.f * p[1] + 29.f * p[2]) / (256.f * 255.f); }
	void cellStats(const uint8_t* img, CellStat* out) const {
		for (int cy = 0; cy < kRows; cy++) for (int cx = 0; cx < kCols; cx++) {
			float r = 0, g = 0, b = 0, l = 0;
			for (int y = 0; y < kBlock; y++) for (int x = 0; x < kBlock; x++) {
				const uint8_t* p = img + (size_t(cy * kBlock + y) * kAnW + cx * kBlock + x) * 3;
				r += p[0]; g += p[1]; b += p[2]; l += lumaOf(p);
			}
			CellStat& s = out[cy * kCols + cx];
			const float k = 1.f / (kBlock * kBlock);
			s.rgb[0] = r * k / 255.f; s.rgb[1] = g * k / 255.f; s.rgb[2] = b * k / 255.f; s.luma = l * k;
		}
	}
	void seedFrom(const uint8_t* rgb) {
		cellStats(rgb, base_);
		std::memcpy(prev_, rgb, sizeof prev_);
		haveBase_ = true; haveLast_ = true;
		std::fill(std::begin(smooth_), std::end(smooth_), 0.f);
		std::fill(std::begin(run_), std::end(run_), 0.f); std::fill(std::begin(gap_), std::end(gap_), 0);
		std::fill(std::begin(active_), std::end(active_), false);
		nCand_ = 0; secondary_ = -1;
		if (state_ == State::Inspecting || state_ == State::Releasing) { curEvent_ = -1; job_ = CaptureJob(); }
		if (state_ != State::Settling) { state_ = State::Warming; warmUntil_ = clock_ + kWarmupSeconds; }
	}

	void measure(const uint8_t* rgb, float dt) {
		CellStat cur[kCells];
		cellStats(rgb, cur);
		float inst[kCells]; int strong = 0;
		for (int cy = 0; cy < kRows; cy++) for (int cx = 0; cx < kCols; cx++) {
			const int c = cy * kCols + cx;
			float diff = 0;
			for (int y = 0; y < kBlock; y++) for (int x = 0; x < kBlock; x++) {
				const size_t o = (size_t(cy * kBlock + y) * kAnW + cx * kBlock + x) * 3;
				diff += std::fabs(lumaOf(rgb + o) - lumaOf(prev_ + o));
			}
			diff /= float(kBlock * kBlock);
			const CellStat& b = base_[c]; const CellStat& n = cur[c];
			const float dl = std::fabs(n.luma - b.luma);
			const float dc = (std::fabs(n.rgb[0] - b.rgb[0]) + std::fabs(n.rgb[1] - b.rgb[1]) + std::fabs(n.rgb[2] - b.rgb[2])) / 3.f;
			inst[c] = std::max(mapLinear(std::max(dl, dc), kDevFloor, kDevFull), mapLinear(diff, kDiffFloor, kDiffFull));
			if (inst[c] >= t_.enter) strong++;
		}
		std::memcpy(prev_, rgb, sizeof prev_);
		// Baseline updates AFTER scoring (scores above used the previous baseline).
		const float a = 1.f - std::exp(-dt / t_.baselineTau);
		for (int c = 0; c < kCells; c++) {
			base_[c].luma += (cur[c].luma - base_[c].luma) * a;
			for (int k = 0; k < 3; k++) base_[c].rgb[k] += (cur[c].rgb[k] - base_[c].rgb[k]) * a;
		}
		const bool broad = float(strong) / kCells >= t_.broadFrac;
		if (broad) { enterSettling(cur); return; }
		if (state_ == State::Settling) {
			for (int c = 0; c < kCells; c++) base_[c] = cur[c]; // keep re-seeding while the picture settles
			if (clock_ >= settleUntil_) { state_ = State::Warming; warmUntil_ = clock_ + 0.25f; }
			return;
		}
		// time-based smoothing + hysteresis
		for (int c = 0; c < kCells; c++) {
			// Persistence is judged on the RAW per-sample score (a smoothed blip would otherwise outlive its cause):
			// a cell's run grows while inst >= exit and survives a single missed sample.
			if (inst[c] >= t_.exit) { run_[c] += dt; gap_[c] = 0; } else if (++gap_[c] > 1) run_[c] = 0.f;
			const float tau = inst[c] > smooth_[c] ? kAttackTau : kReleaseTau;
			smooth_[c] += (inst[c] - smooth_[c]) * (1.f - std::exp(-dt / tau));
			const bool was = active_[c];
			if (!was && smooth_[c] >= t_.enter) { active_[c] = true; activeSince_[c] = clock_; }
			else if (was && smooth_[c] < t_.exit) active_[c] = false;
		}
		if (state_ == State::Warming && clock_ >= warmUntil_) state_ = State::Surveying;
		buildCandidates();
		if (state_ == State::Inspecting) updateInspection();
		else if (state_ == State::Surveying && clock_ >= cooldownUntil_ && nCand_ > 0 && cand_[0].rank >= kSelectMinRank && cand_[0].mature > 0)
			startInspection(cand_[0]);
		pickSecondary();
	}

	void enterSettling(const CellStat* cur) {
		if (state_ == State::Inspecting || state_ == State::Releasing) beginRelease(true);
		state_ = State::Settling; settleUntil_ = clock_ + kSettleSeconds;
		for (int c = 0; c < kCells; c++) { base_[c] = cur[c]; smooth_[c] = 0.f; active_[c] = false; run_[c] = 0.f; gap_[c] = 0; }
		nCand_ = 0; secondary_ = -1; selStrength_ = 0;
	}

	void buildCandidates() {
		nCand_ = 0;
		if (state_ != State::Surveying && state_ != State::Inspecting) return;
		bool seen[kCells] = {false};
		Candidate all[kCells]; int n = 0;
		for (int s = 0; s < kCells; s++) {
			if (!active_[s] || seen[s]) continue;
			int stack[kCells], sp = 0; stack[sp++] = s; seen[s] = true;
			Candidate c; c.cells = {1e9f, 1e9f, -1e9f, -1e9f};
			float sum = 0;
			while (sp) {
				const int i = stack[--sp]; const int cx = i % kCols, cy = i / kCols;
				c.count++; sum += smooth_[i]; c.peak = std::max(c.peak, smooth_[i]);
				if (run_[i] >= t_.persist) c.mature++;
				c.cells.x0 = std::min(c.cells.x0, float(cx)); c.cells.y0 = std::min(c.cells.y0, float(cy));
				c.cells.x1 = std::max(c.cells.x1, float(cx + 1)); c.cells.y1 = std::max(c.cells.y1, float(cy + 1));
				const int nb[4][2] = {{cx - 1, cy}, {cx + 1, cy}, {cx, cy - 1}, {cx, cy + 1}};
				for (auto& q : nb) {
					if (q[0] < 0 || q[0] >= kCols || q[1] < 0 || q[1] >= kRows) continue;
					const int j = q[1] * kCols + q[0];
					if (active_[j] && !seen[j]) { seen[j] = true; stack[sp++] = j; }
				}
			}
			c.mean = sum / c.count;
			if (c.count > kMaxCandCells) continue;                               // not a region
			const bool ok = c.mature >= 2 || (c.mature >= 1 && c.count == 1 && c.peak >= 0.6f);
			if (!ok) continue;
			const float area = (c.cells.x1 - c.cells.x0) * (c.cells.y1 - c.cells.y0);
			const float concentration = c.count / std::max(1.f, area);
			c.rank = 0.55f * c.mean + 0.30f * c.peak + 0.15f * concentration - recencyPenalty(c);
			all[n++] = c;
		}
		std::sort(all, all + n, [](const Candidate& a, const Candidate& b) { return a.rank > b.rank; });
		nCand_ = std::min(n, kMaxCand);
		for (int i = 0; i < nCand_; i++) cand_[i] = all[i];
	}
	Rect candidateDisplayRect(const Candidate& c) const { return {c.cells.x0 / kCols, c.cells.y0 / kRows, c.cells.x1 / kCols, c.cells.y1 / kRows}; }
	// Recent events near the same spot lower the rank so the detector does not fixate on one place.
	float recencyPenalty(const Candidate& c) const {
		const Rect d = candidateDisplayRect(c);
		float pen = 0;
		for (int i = 0; i < kEventCap; i++) {
			const Event& e = events_[i];
			if (!e.valid || e.gen != mediaGen_) continue;
			const float age = clock_ - e.startClock;
			if (age >= kRecencyWindow) continue;
			const Rect er = view_.toDisplay(e.srcRect);
			const float ov = overlapArea(d, er) / std::max(1e-4f, std::min((d.x1 - d.x0) * (d.y1 - d.y0), (er.x1 - er.x0) * (er.y1 - er.y0)));
			pen = std::max(pen, 0.4f * std::min(1.f, ov * 2.f) * (1.f - age / kRecencyWindow));
		}
		return pen;
	}
	void pickSecondary() {
		secondary_ = -1;
		if (state_ == State::Inspecting) {
			const Rect pr = view_.toDisplay(events_[curEvent_].srcRect);
			for (int i = 0; i < nCand_; i++) if (!intersects(candidateDisplayRect(cand_[i]), pr)) { secondary_ = i; return; }
		} else if (state_ == State::Surveying && nCand_ > 0) secondary_ = 0;
	}

	// Cell rect actually inspected. A candidate larger than kMaxSelCols x kMaxSelRows (busy footage merges into one
	// component) is reduced to the window of that size holding the most active score - still a changed AREA, not an object.
	Rect selectionCells(const Candidate& c) const {
		const int bx = int(c.cells.x0), by = int(c.cells.y0), bw = int(c.cells.x1) - bx, bh = int(c.cells.y1) - by;
		const int ww = std::min(bw, kMaxSelCols), wh = std::min(bh, kMaxSelRows);
		if (ww == bw && wh == bh) return c.cells;
		float best = -1.f; int bwx = bx, bwy = by;
		for (int y = by; y + wh <= by + bh; y++) for (int x = bx; x + ww <= bx + bw; x++) {
			float sum = 0;
			for (int j = y; j < y + wh; j++) for (int i = x; i < x + ww; i++) if (active_[j * kCols + i]) sum += smooth_[j * kCols + i];
			if (sum > best) { best = sum; bwx = x; bwy = y; }
		}
		return {float(bwx), float(bwy), float(bwx + ww), float(bwy + wh)};
	}

	void startInspection(const Candidate& c) {
		// Reuse the oldest/invalid ring slot; the displayed history is protected by the specimen slot logic, not the ring.
		int slot = -1; float oldest = 1e30f;
		for (int i = 0; i < kEventCap; i++) {
			if (!events_[i].valid) { slot = i; break; }
			if (events_[i].startClock < oldest) { oldest = events_[i].startClock; slot = i; }
		}
		Event e; e.valid = true; e.number = ++eventCounter_; e.gen = mediaGen_; e.startClock = clock_; e.captureClock = clock_;
		e.score = c.mean;
		const Rect sc = selectionCells(c);
		const float pad = 0.15f;
		Rect d = {(sc.x0 - pad) / kCols, (sc.y0 - pad) / kRows, (sc.x1 + pad) / kCols, (sc.y1 + pad) / kRows};
		d.x0 = std::max(0.f, d.x0); d.y0 = std::max(0.f, d.y0); d.x1 = std::min(1.f, d.x1); d.y1 = std::min(1.f, d.y1);
		d = fitInspectionRect(d, view_.W, view_.H);
		e.srcRect = view_.toSource(d);
		events_[slot] = e;
		curEvent_ = slot;
		job_ = CaptureJob(); job_.event = slot; job_.slot = freeSlot(); job_.srcRect = e.srcRect; job_.gen = e.gen;
		anchor_ = chooseAnchor({d.x0 * view_.W, d.y0 * view_.H, d.x1 * view_.W, d.y1 * view_.H}, anchor_, view_.W, view_.H);
		traceN_ = 0; traceHead_ = 0; lowSince_ = -1.f; selStrength_ = c.mean;
		state_ = State::Inspecting;
	}
	// Strength of the fixed selected rect = mean smoothed score of the cells whose centres lie inside it.
	float rectStrength(const Rect& d) const {
		float s = 0; int n = 0;
		for (int c = 0; c < kCells; c++) {
			const float cx = ((c % kCols) + 0.5f) / kCols, cy = ((c / kCols) + 0.5f) / kRows;
			if (cx >= d.x0 && cx < d.x1 && cy >= d.y0 && cy < d.y1) { s += smooth_[c]; n++; }
		}
		return n ? s / n : 0.f;
	}
	void updateInspection() {
		const Event& e = events_[curEvent_];
		selStrength_ = rectStrength(view_.toDisplay(e.srcRect));
		trace_[traceHead_] = selStrength_; traceHead_ = (traceHead_ + 1) % kTraceCap; traceN_ = std::min(kTraceCap, traceN_ + 1);
		if (selStrength_ < t_.exit) { if (lowSince_ < 0) lowSince_ = clock_; } else lowSince_ = -1.f;
		if (clock_ - e.startClock >= kMinInspectSeconds && lowSince_ >= 0 && clock_ - lowSince_ >= kLowReleaseSeconds) beginRelease(false);
	}
	void beginRelease(bool abrupt) {
		if (state_ != State::Inspecting && state_ != State::Releasing) return;
		if (state_ == State::Releasing && !abrupt) return;
		releaseStart_ = abrupt ? clock_ - kReleaseFadeSeconds : clock_;
		state_ = State::Releasing; cooldownUntil_ = clock_ + t_.cooldown;
		selStrength_ = 0.f; secondary_ = -1;
	}
	void tickState() {
		if (state_ == State::Inspecting && clock_ - events_[curEvent_].startClock >= t_.inspect) beginRelease(false);
		if (state_ == State::Releasing && clock_ - releaseStart_ >= kReleaseFadeSeconds) { curEvent_ = -1; state_ = State::Surveying; }
		if (state_ == State::Warming && haveBase_ && clock_ >= warmUntil_ && warmUntil_ > 0.f) state_ = State::Surveying;
	}

	ViewMap view_;
	Tuning t_ = tuningFor(0);
	int variant_ = 0;
	State state_ = State::Warming;
	bool available_ = true, flowing_ = false, haveBase_ = false, haveLast_ = false;
	float clock_ = 0, animClock_ = 0, sinceAnalysis_ = 0, lastSubmitClock_ = 0, warmUntil_ = 0, settleUntil_ = 0, cooldownUntil_ = 0, releaseStart_ = 0, lowSince_ = -1.f, selStrength_ = 0;
	uint32_t mediaGen_ = 0, eventCounter_ = 0;
	CellStat base_[kCells];
	uint8_t prev_[kAnW * kAnH * 3];
	float smooth_[kCells], activeSince_[kCells], run_[kCells];
	int gap_[kCells];
	bool active_[kCells];
	Candidate cand_[kMaxCand]; int nCand_ = 0, secondary_ = -1;
	Event events_[kEventCap]; int curEvent_ = -1; CaptureJob job_;
	float trace_[kTraceCap]; int traceN_ = 0, traceHead_ = 0;
	int anchor_ = TopRight;
	int maxSpec_ = 2;
};

} // namespace natlas
