#pragma once

// ============================================================================
// OrbitObservationConfig.h — OC-005 Stage 1: configurable Orbit observations (HUD Runtime).
//
// OF-free (standard library only). HUD-OWNED PRESENTATION STATE, deliberately separate from the
// telemetry snapshots: it only says WHICH measurement each of the two Orbit regions shows
//   Observation A = universal.activity_trace  (region #7, upper)
//   Observation B = universal.secondary_trace (region #8, lower)
// and never carries or alters a measurement. OC-006: Orbit is a decoded-video (RAW) colour instrument:
// both observations ALWAYS read RAW telemetry and the only choice is the metric AVG / DOM / VIB.
// Defaults: A = VIB, B = DOM. `source` is kept ONLY for backward-compatible storage (legacy installation
// settings may say "fx"); it is normalised to Raw everywhere it enters (defaults, tokens, setCommitted) and
// never selects data. FX stays an independent snapshot for diagnostics, not an Orbit option.
//
// Data truth: AVG is always a production measurement (the FX and RAW average RGB series). DOM and VIB
// (OC-003, opt-in) exist only when the runtime snapshot says it measures them (OrbitSourceModel::provided);
// otherwise they are an explicit NOT AVAILABLE state. Nothing is ever substituted from AVG or from the other
// source, and DOM/VIB are available independently of each other and of AVG.
//
// OrbitConfigEditor is the small modal state machine behind the editor overlay. It is
// device-neutral: the existing HUD focus input (step ±1 / activate) and the existing back event
// drive it, so keyboard, Tab, and the physical jog wheel all use one path.
//   - open(A|B)   : the other observation's region becomes the editor; a snapshot is taken
//   - step(±1)    : moves the cursor over AVG DOM VIB DONE (wraps)
//   - activate()  : on an option, selects it and PREVIEWS it immediately; on DONE, commits + closes
//   - cancel()    : restores the snapshot and closes
// ============================================================================

#include <array>
#include <cstdint>

namespace hudpresent {

enum class OrbitSource : uint8_t { Fx = 0, Raw = 1 };
enum class OrbitMetric : uint8_t { Avg = 0, Dom = 1, Vib = 2 };
enum class OrbitObs : uint8_t { A = 0, B = 1 };

struct OrbitObservationConfig {
	OrbitSource source = OrbitSource::Raw; // OC-006: always Raw (storage compatibility only)
	OrbitMetric metric = OrbitMetric::Avg;
	bool operator==(const OrbitObservationConfig& o) const { return source == o.source && metric == o.metric; }
	bool operator!=(const OrbitObservationConfig& o) const { return !(*this == o); }
};

struct OrbitConsoleConfig {
	OrbitObservationConfig a { OrbitSource::Raw, OrbitMetric::Vib };
	OrbitObservationConfig b { OrbitSource::Raw, OrbitMetric::Dom };
	const OrbitObservationConfig& at(OrbitObs o) const { return o == OrbitObs::A ? a : b; }
	OrbitObservationConfig& at(OrbitObs o) { return o == OrbitObs::A ? a : b; }
	bool operator==(const OrbitConsoleConfig& o) const { return a == o.a && b == o.b; }
	bool operator!=(const OrbitConsoleConfig& o) const { return !(*this == o); }
};

// AVG is unconditionally a published measurement; DOM/VIB depend on the runtime (see OrbitSourceModel::provided).
constexpr bool orbitMetricAlwaysPublished(OrbitMetric m) { return m == OrbitMetric::Avg; }

constexpr const char* orbitSourceText(OrbitSource s) { return s == OrbitSource::Fx ? "FX" : "RAW"; }
constexpr const char* orbitMetricText(OrbitMetric m) { return m == OrbitMetric::Avg ? "AVG" : m == OrbitMetric::Dom ? "DOM" : "VIB"; }
constexpr const char* orbitObsText(OrbitObs o) { return o == OrbitObs::A ? "A" : "B"; }
// OC-006 user-facing metric words (observation labels): "A VIBRANT", "B DOMINANT", "A AVERAGE".
constexpr const char* orbitMetricWord(OrbitMetric m) { return m == OrbitMetric::Avg ? "AVERAGE" : m == OrbitMetric::Dom ? "DOMINANT" : "VIBRANT"; }

// Persisted tokens (installation settings): source "fx"|"raw" (legacy-tolerant), metric "avg"|"dom"|"vib". The HUD maps
// them to its own enums so installation settings stay free of HUD types. OC-006: the source token is validated but IGNORED
// (a saved "fx" keeps its metric and binds RAW; nothing is rewritten here). Unknown token -> false (caller keeps default).
constexpr const char* orbitSourceToken(OrbitSource s) { return s == OrbitSource::Fx ? "fx" : "raw"; }
constexpr const char* orbitMetricToken(OrbitMetric m) { return m == OrbitMetric::Avg ? "avg" : m == OrbitMetric::Dom ? "dom" : "vib"; }
inline bool orbitFromTokens(const char* source, const char* metric, OrbitObservationConfig& out) {
	auto eq = [](const char* a, const char* b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; };
	OrbitObservationConfig c;
	if (!eq(source, "fx") && !eq(source, "raw")) return false; // legacy field: accepted, never used
	c.source = OrbitSource::Raw;
	if (eq(metric, "avg")) c.metric = OrbitMetric::Avg; else if (eq(metric, "dom")) c.metric = OrbitMetric::Dom;
	else if (eq(metric, "vib")) c.metric = OrbitMetric::Vib; else return false;
	out = c;
	return true;
}

// All metrics are now shown at once, so choosing a region's metric is switched off. The editor below is
// kept; setting this true restores the two focus stops and the editor entry (the widget's fixed rows would
// still need to read the configuration again).
constexpr bool kOrbitMetricSelectionEnabled = false;

// ---- editor ---------------------------------------------------------------------------------------
// OC-006: metric-only. No source items exist.
enum class OrbitEditItem : uint8_t { MetAvg = 0, MetDom, MetVib, Done };
constexpr int kOrbitEditItemCount = 4;

class OrbitConfigEditor {
public:
	enum class Result : uint8_t { None, Previewed, Committed, Cancelled };

	const OrbitConsoleConfig& config() const { return config_; } // effective (live preview while editing)
	bool isOpen() const { return open_; }
	OrbitObs target() const { return target_; }
	OrbitEditItem cursor() const { return cursor_; }
	// The observation whose region hosts the editor overlay (the one NOT being edited).
	OrbitObs overlayRegion() const { return target_ == OrbitObs::A ? OrbitObs::B : OrbitObs::A; }
	uint64_t revision() const { return revision_; } // bumps on every effective change of config()

	// Installs the committed (persisted) configuration, e.g. at startup. Ignored while an edit is open:
	// a preview is never overwritten from outside.
	// RAW is authoritative: a legacy FX source is normalised here (in memory only; nothing is persisted).
	bool setCommitted(const OrbitConsoleConfig& in) {
		if (open_) return false;
		OrbitConsoleConfig c = in;
		c.a.source = OrbitSource::Raw;
		c.b.source = OrbitSource::Raw;
		if (config_ != c) {
			config_ = c;
			++revision_;
		}
		return true;
	}

	void open(OrbitObs target) {
		if (open_) return;
		open_ = true;
		target_ = target;
		snapshot_ = config_;
		const OrbitMetric m = config_.at(target).metric;
		cursor_ = m == OrbitMetric::Avg ? OrbitEditItem::MetAvg : m == OrbitMetric::Dom ? OrbitEditItem::MetDom : OrbitEditItem::MetVib;
	}

	void step(int delta) {
		if (!open_ || delta == 0) return;
		int i = (int(cursor_) + delta) % kOrbitEditItemCount;
		if (i < 0) i += kOrbitEditItemCount;
		cursor_ = OrbitEditItem(i);
	}

	Result activate() {
		if (!open_) return Result::None;
		OrbitObservationConfig next = config_.at(target_);
		switch (cursor_) {
			case OrbitEditItem::MetAvg: next.metric = OrbitMetric::Avg; break;
			case OrbitEditItem::MetDom: next.metric = OrbitMetric::Dom; break;
			case OrbitEditItem::MetVib: next.metric = OrbitMetric::Vib; break;
			case OrbitEditItem::Done: open_ = false; return Result::Committed;
		}
		if (next != config_.at(target_)) {
			config_.at(target_) = next;
			++revision_;
		}
		return Result::Previewed;
	}

	Result cancel() {
		if (!open_) return Result::None;
		if (config_ != snapshot_) {
			config_ = snapshot_;
			++revision_;
		}
		open_ = false;
		return Result::Cancelled;
	}

	// Is this item the currently selected option of the edited observation?
	bool selected(OrbitEditItem it) const {
		const OrbitObservationConfig& c = config_.at(target_);
		switch (it) {
			case OrbitEditItem::MetAvg: return c.metric == OrbitMetric::Avg;
			case OrbitEditItem::MetDom: return c.metric == OrbitMetric::Dom;
			case OrbitEditItem::MetVib: return c.metric == OrbitMetric::Vib;
			case OrbitEditItem::Done: return false;
		}
		return false;
	}

private:
	OrbitConsoleConfig config_ {}, snapshot_ {};
	OrbitObs target_ = OrbitObs::A;
	OrbitEditItem cursor_ = OrbitEditItem::MetVib;
	bool open_ = false;
	uint64_t revision_ = 0;
};

// ---- editor geometry (section-local px; the overlay replaces the whole 409.6 x 72 region) ----------
struct OrbitEditRect {
	float x = 0, y = 0, w = 0, h = 0;
};
struct OrbitEditorLayout {
	OrbitEditRect title, metricHeader;
	std::array<OrbitEditRect, kOrbitEditItemCount> item {}; // indexed by OrbitEditItem; item[Done] = close action
};

inline OrbitEditorLayout orbitEditorLayout(float w, float h) {
	OrbitEditorLayout L;
	const float pad = 4.0f, gap = 4.0f;
	const float bandH = 14.0f;             // header band
	const float cellY = pad + bandH + 3.0f; // option row top
	const float cellH = h - cellY - pad;    // option row height
	const float doneW = 76.0f;
	L.title = { pad, pad, 60.0f, bandH };
	L.metricHeader = { pad + 62.0f, pad, w - pad - doneW - gap - (pad + 62.0f), bandH };
	const float metW = (w - 2.0f * pad - 2.0f * gap) / 3.0f; // AVG / DOM / VIB share the row
	for (int i = 0; i < 3; ++i) L.item[size_t(OrbitEditItem::MetAvg) + size_t(i)] = { pad + (metW + gap) * float(i), cellY, metW, cellH };
	L.item[size_t(OrbitEditItem::Done)] = { w - pad - doneW, pad, doneW, bandH };
	return L;
}

} // namespace hudpresent
