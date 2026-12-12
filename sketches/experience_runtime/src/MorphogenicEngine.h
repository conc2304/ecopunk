#pragma once

// MorphogenicEngine — OF-free core of the Morphogenic Atlas scene (unit-tested without GL or video).
//
// A PERSISTENT binary space partition: internal nodes own a split axis, a reference ratio and an animated current
// ratio; leaves own an anchored source-UV rectangle and a destination rectangle. Both children of a node are derived
// from ONE shared boundary value, so the tree tiles its parent exactly (no gaps, no overlaps, no raster seams).
// Leaf bounds are never animated independently: only internal split ratios move.
//
// Three modes: Cellular Respiration, Territorial Competition, Specimen Archive. Metabolism scales motion rate and
// event cadence (time scale only); Complexity selects bounded partition density, applied only at safe
// reconstruction boundaries (neutral pose), never while a dial is moving. All telemetry is geometry-derived.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "MorphogenicTypes.h"
#include "MorphogenicMesh.h"

namespace morpho {


enum class ModeId { Respiration = 0, Competition = 1, Archive = 2, Flow = 3, Dislocation = 4, Mutation = 5,
					Membrane = 6, Growth = 7, Vascular = 8, Tectonic = 9, Lens = 10 };
constexpr int kModeCount = 11;
inline bool isMeshMode(ModeId m) { return m == ModeId::Membrane || m == ModeId::Growth || m == ModeId::Lens; }
struct ModeSpec { ModeId id; const char* key; const char* title; };
inline const ModeSpec& spec(ModeId m) {
	static const ModeSpec s[kModeCount] = {
		{ModeId::Respiration, "cellular_respiration", "Cellular Respiration"},
		{ModeId::Competition, "territorial_competition", "Territorial Competition"},
		{ModeId::Archive, "specimen_archive", "Specimen Archive"},
		{ModeId::Flow, "continuous_flow", "Continuous Flow"},
		{ModeId::Dislocation, "spatial_dislocation", "Spatial Dislocation"},
		{ModeId::Mutation, "chromatic_mutation", "Chromatic Mutation"},
		{ModeId::Membrane, "elastic_membrane", "Elastic Membrane"},
		{ModeId::Growth, "differential_growth", "Differential Growth"},
		{ModeId::Vascular, "vascular_flow", "Vascular Flow"},
		{ModeId::Tectonic, "tectonic_strain", "Tectonic Strain"},
		{ModeId::Lens, "morphogenic_lens", "Morphogenic Lens"}};
	return s[std::clamp(int(m), 0, kModeCount - 1)];
}

inline int widgetCap(Tier t) { return t == Tier::Normal ? 3 : t == Tier::Balanced ? 2 : 1; }
inline int contentLevelCap(Tier t) { return t == Tier::Normal ? 3 : 2; } // 3 = full labels, 2 = simplified
inline int maxTransitions(Tier t) { return t == Tier::Normal ? 3 : 1; }      // simultaneous topology transitions (Mitotic Division)
inline int maxRemapLeaves(Tier t) { return t == Tier::Normal ? 10 : t == Tier::Balanced ? 6 : 3; } // leaves with a custom source (Spatial Dislocation)
inline int maxFadeLeaves(Tier t) { return t == Tier::Normal ? 4 : t == Tier::Balanced ? 2 : 0; }    // far source jumps crossfaded in place
// Chromatic Mutation budgets (hard limits, every tier): at most 2 distinct non-desaturation effect slots (each slot is one canonical effect ID,
// fades included), no stacking in a cell, and the destination area of all cells with any non-desaturation contribution <= 25% of the canvas.
inline int mutationEffectCap(Tier t) { return t == Tier::Aggressive ? 1 : 2; }
inline int mutationCellCap(Tier t) { return t == Tier::Normal ? 6 : t == Tier::Balanced ? 3 : 2; }
inline int desatCellCap(Tier t) { return t == Tier::Normal ? 4 : t == Tier::Balanced ? 3 : 2; }
constexpr float kMutationAreaLimit = 0.25f;  // fraction of the canvas, counting each cell's full destination area once
constexpr float kMutationAdmitMargin = 1.5f; // predictive reservation: a candidate is admitted as if it could grow by 50%
constexpr float kMutationSoftGuard = 0.22f;  // above this, the newest mutation starts receding before the hard limit is ever reached
inline bool budgetAllows(double usedArea, double candidateArea, double canvasArea) { return usedArea + candidateArea <= double(kMutationAreaLimit) * canvasArea + 1e-6; }
enum class MutState { Dormant = 0, Emerging, Expressed, Receding, Recovery };
inline const char* mutStateName(MutState s) { static const char* n[] = {"DORMANT", "EMERGING", "EXPRESSED", "RECEDING", "RECOVERY"}; return n[int(s)]; }
inline float telemetryHz(Tier t) { return t == Tier::Normal ? 10.f : t == Tier::Balanced ? 6.f : 4.f; }
inline const char* tierId(Tier t) { return t == Tier::Normal ? "normal" : t == Tier::Balanced ? "balanced" : "aggressive"; }

// Complexity (0..1) -> curated leaf budget, before the quality cap.
inline int complexityBudget(float c) { return std::clamp(int(std::lround(6.f + std::clamp(c, 0.f, 1.f) * 26.f)), 4, kMaxLeaves); }
// Metabolism (0..1) -> time scale. 0.4 (default) = 1.0; 0 = 0.5x; 1 = ~2.8x. Never touches frame rate or decoding.
inline float metabolismSpeed(float m) { return std::clamp(std::pow(2.f, (std::clamp(m, 0.f, 1.f) - 0.4f) * 2.5f), 0.5f, 2.9f); }


enum class Phase { Hold, Drift, Return, Select, Expand, Dominate, Release, Recover, Flow, Register, Dislocate, Remap, Reconstruct, Mesh, Vascular, Tectonic };
inline const char* phaseName(Phase p) {
	static const char* n[] = {"HOLD", "DRIFT", "RETURN", "SELECT", "EXPAND", "DOMINATE", "RELEASE", "RECOVER", "FLOW", "REGISTER", "DISLOCATE", "REMAP", "RECONSTRUCT", "MEMBRANE", "VASCULAR", "TECTONIC"};
	return n[int(p)];
}

enum class PanelKind { None = 0, Solid, Allocation, Strain, Readout, Growth }; // Allocation/Strain/Readout/Growth = widget panels

struct Node {
	uint32_t id = 0;
	int parent = -1, child[2] = {-1, -1};
	int leaf = -1;      // index into leaves for a leaf node
	int axis = 0;       // 0: split x (children left|right), 1: split y (children top|bottom)
	int depth = 0;
	float refRatio = 0.5f, ratio = 0.5f, effRatio = 0.5f;
	// animation state
	float from = 0.5f, to = 0.5f, delay = 0, dur = 1, el = 0; bool animating = false;
	float nextAt = 0; bool driftActive = false; int boxStep = 0; float boxD = 0, boxSeg = 3.f;
	float flowAmp = 0, flowFreq = 0.04f, flowPhase = 0; // Continuous Flow: ratio = ref + env * amp * sin(2 pi f t + phase)
	float minW = kMinCell, minH = kMinCell; // feasible subtree minimum
	Rect rect;                               // current rect of this node's region
	bool used = false;                       // slot in the node pool is live (topology can change at runtime)
	uint32_t leafId = 0;                     // stable cell identity while this node is a leaf
	float seamAlpha = 1.f;                   // reveal of this node's partition line (Mitotic Division births / merges)
	bool merging = false;
	Rect refRect;                            // this node's region in the REFERENCE layout (set when the tree is finished)
	int plate = -1; bool plateEdge = false;  // Tectonic Strain: plate id of an interior node / true for a node that separates plates
	float base = 0;                          // Vascular Flow: reference extent along the animated axis (px)
	bool isLeaf() const { return child[0] < 0; }
};

struct Leaf {
	uint32_t id = 0;
	int node = -1;
	Rect ref, dest;
	UV anchored, registered, effective;
	PanelKind panel = PanelKind::None;
	int widgetRank = -1;   // order among widget panels (0 = first); effective only below the tier's widget cap
	int paletteToken = 0;  // 0 background, 1 primary, 2 secondary, 3 dark (scene resolves via the shared palette)
	int level = 0;         // hysteretic content level: 0 hidden, 1 solid, 2 simple, 3 full
	bool culled = false;   // panel suppressed to keep video coverage within bounds
	float prevAreaFrac = 0;
	char label[8] = {0};
	// Source assignment. By default a leaf samples its own reference rectangle (src == ref). Spatial Dislocation assigns an
	// independent, canvas-bounded source rectangle (canvas space; mapped through the SAME framing transform as ordinary video).
	Rect src, srcFrom, srcTo, srcB;
	bool srcCustom = false, srcMoving = false, fading = false;
	float srcT = 0, srcDur = 1, srcDelay = 0, mix = 0;
	UV effectiveB;           // crossfade overlay mapping (valid while fading)
	float age = 0, matureAt = 0; // Mitotic Division: scaled seconds since birth / maturation threshold
	int peek = 0; float peekAt = 0; // Mitotic lineage: 0 none, 1 daughter shifted to its own source, 2 settled back
	uint32_t parentId = 0;       // lineage: the cell this one divided from (0 = original)
	// Chromatic Mutation: at most one canonical effect slot per cell (no stacking); `desat` is the separate, uncounted default look.
	int mutSlot = -1; MutState mutState = MutState::Dormant;
	float mut = 0, mutFrom = 1, mutT = 0, mutDur = 1, mutHold = 6, desat = 0, desatTarget = 0;
	int mutOrder = 0; bool mutProp = false; float mutReserve = 0; // reserved destination area (grows with the cell, never shrinks while it mutates)
};

struct ModeTel {              // geometry-derived readouts of the Spatial Deformation modes (all normalised; definitions in MorphogenicMesh.h / the engine)
	float stretch = 0, areaStrain = 0, activity = 0, curvature = 0, balance = 0.5f, peakExpansion = 1;
	float lensX = 0, lensY = 0, lensR = 0, lensS = 0; int fields = 0;
	float directional = 0, aspectMax = 1, wave = 0;
	int plates = 0; float pressure = 0, interfaceCompression = 0, faultCoverage = 0;
	const char* sub = "";
};

struct Telemetry {
	ModeTel m;
	int leaves = 0;
	float dominance = 0;          // largest destination area / canvas area
	float strain = 0;             // area-weighted bounded |ln(aspect change)|
	float expansion = 0;          // area-weighted bounded |ln(area change)| (reported separately)
	float growth = 0;             // time-normalised change in leaf area fractions, 0..1
	float alignment = 0;          // 1 = effective UV mapping equals the registered mapping
	float visualAlignment = 0;    // alignment x video coverage (panels over video lower it)
	float fragmentation = 0;      // leaves / active tier cap
	float videoCoverage = 1;      // 1 - panel area share (weighted by panel opacity)
	float phaseProgress = 0;
	Phase phase = Phase::Hold;
	uint32_t focalId = 0;
	int widgetPanels = 0;
	int births = 0, merges = 0;   // cumulative Mitotic Division events (literal counts)
	float displacement = 0;       // area-weighted distance between source centre and destination centre / canvas diagonal
	float registeredArea = 0;     // area fraction of leaves within 1% of the window of exact registration
	int dislocated = 0;           // leaves with a custom source assignment
	float mutatedArea = 0;        // area fraction of cells with any non-desaturation effect contribution (hard limit 0.25)
	int affectedCells = 0, activeEffects = 0, hardDrops = 0;
	MutState mutState = MutState::Dormant; // most advanced state across cells
};

class Engine {
public:
	void configure(float canvasW, float canvasH, uint64_t seed, Tier tier = Tier::Normal) {
		W_ = canvasW; H_ = canvasH; seed_ = seed; tier_ = tier;
		framing_.set(W_, H_, vw_, vh_);
		rng_ = Rng(seed ^ 0xA5A5ULL);
		rebuild();
		hardReset();
	}

	// --- controls / lifecycle ------------------------------------------------------------------------------------
	ModeId mode() const { return mode_; }
	void setMode(ModeId m) {
		if (m == mode_) return;
		mode_ = m;
		if (wantKind() != builtKind_) urgent_ = true; // Vascular Flow / Tectonic Strain need their own partition; the others share the generic tree
		clearEvent();
		planPanels();
		beginReturn(true);
	}
	void setMetabolism(float m) { metabolism_ = std::clamp(m, 0.f, 1.f); }
	void setComplexity(float c) { complexity_ = std::clamp(c, 0.f, 1.f); }
	float metabolism() const { return metabolism_; }
	float complexity() const { return complexity_; }
	float speed() const { return metabolismSpeed(metabolism_); }

	void setTier(Tier t) {
		if (t == tier_) return;
		const bool downgrade = leafCount_ > leafCap(t);
		tier_ = t;
		if (downgrade) urgent_ = true; // prompt, bounded reconstruction; Mitotic Division merges down through valid topology instead
	}
	Tier tier() const { return tier_; }
	void reseed(uint64_t seed) { seed_ = seed; urgent_ = true; seedPending_ = true; }
	void setVideoSize(float vw, float vh) {
		if (vw == vw_ && vh == vh_) return;
		vw_ = vw; vh_ = vh; framing_.set(W_, H_, vw_, vh_);
		computeUV();
		if (mesh_.built()) mesh_.setFraming(framing_);
	}
	void setRegisterBlend(float b) { blend_ = std::clamp(b, 0.f, 1.f); computeUV(); }
	float registerBlend() const { return blend_; }

	// Fresh neutral pose in the current topology (activation / reset). Not used for ordinary transitions.
	void hardReset() {
		settleTransitions();
		for (int i = 0; i < nodeCount_; ++i) { Node& n = nodes_[i]; n.ratio = n.refRatio; n.animating = false; n.driftActive = false; }
		resetSources();
		clearEvent();
		mesh_.reset(); meshOn_ = false; meshRelax_ = false; vascEnv_ = 0; tectPressure_ = 0; tectT_ = 0;
		births_ = merges_ = 0; histPcount_ = 0; dislocCycle_ = 0; partialDone_ = false; reconPartial_ = false; ambientClk_ = 0; mutClock_ = 1.f; desatClock_ = 2.f; hardDrops_ = 0;
		eventCount_ = 0; panelAlpha_ = 0; histCount_ = 0; histHead_ = 0; histAccum_ = 0;
		enter(Phase::Hold, hold_());
		layout();
		for (auto& l : leaves_) l.prevAreaFrac = l.dest.area() / (W_ * H_);
		skipGrowth_ = true;
		telemetryTick_ = true;
	}

	// --- frame update --------------------------------------------------------------------------------------------
	void update(float dt) {
		dt = std::clamp(dt, 0.f, 0.1f);
		time_ += dt;
		const float sdt = dt * speed();
		phaseT_ += sdt;
		for (int i = 0; i < nodeCount_; ++i) stepNode(nodes_[i], sdt);
		stepTransitions(sdt);
		stepSources(sdt);
		for (int i = 0; i < leafCount_; ++i) leaves_[i].age += sdt;
		conduct(sdt);
		layout();
		if (phase_ == Phase::Mesh || (mesh_.built() && !mesh_.relaxed())) {
			mesh_.update(sdt, phase_ != Phase::Mesh || meshRelax_);
			meshOn_ = true; applyMeshToLeaves();
		} else meshOn_ = false;
		stepMutations(sdt);
		enforceMutationBudget();
		updatePanels(dt);
		computeMetrics(dt);
		telemetryClock_ += dt;
		telemetryTick_ = false;
		if (telemetryClock_ >= 1.f / telemetryHz(tier_)) {
			telemetryClock_ = 0; telemetryTick_ = true;
			if (meshOn_) meshStats_ = mesh_.stats();
			applyModeTelemetry();
			hist_[histHead_] = tel_.strain; histG_[histHead_] = tel_.growth; histP_[histHead_] = float(leafCount_); histD_[histHead_] = tel_.displacement; histM_[histHead_] = tel_.mutatedArea; histHead_ = (histHead_ + 1) % kHistory; histCount_ = std::min(histCount_ + 1, kHistory);
		}
	}

	// --- read access ---------------------------------------------------------------------------------------------
	float canvasW() const { return W_; }
	float canvasH() const { return H_; }
	int leafCount() const { return leafCount_; }
	const Leaf& leaf(int i) const { return leaves_[i]; }
	int nodeCount() const { return nodeCount_; }
	const Node& node(int i) const { return nodes_[i]; }
	int internalCount() const { return leafCount_ - 1; }
	// Seam i: the drawn partition line of the i-th internal node (a shared boundary, drawn once).
	struct Seam { float x0, y0, x1, y1; uint32_t id; float alpha; float weight; };
	Seam seam(int k) const {
		int seen = 0;
		for (int i = 0; i < nodeCount_; ++i) {
			const Node& n = nodes_[i];
			if (n.isLeaf()) continue;
			if (seen++ != k) continue;
			const Rect& c1 = nodes_[n.child[1]].rect;
			const float wt = mode_ == ModeId::Tectonic ? (n.plateEdge ? 3.2f : 1.0f) : 1.f;
				return n.axis == 0 ? Seam{c1.x, n.rect.y, c1.x, n.rect.bottom(), n.id, n.seamAlpha, wt} : Seam{n.rect.x, c1.y, n.rect.right(), c1.y, n.id, n.seamAlpha, wt};
		}
		return {0, 0, 0, 0, 0, 0, 1};
	}
	const Telemetry& telemetry() const { return tel_; }
	bool telemetryTick() const { return telemetryTick_; }
	int desiredLeaves() const { return std::clamp(std::min(complexityBudget(complexity_), leafCap(tier_)), 4, kMaxLeaves); }
	int effectiveLeafCap() const { return std::min(complexityBudget(complexity_), leafCap(tier_)); }
	float panelAlpha() const { return panelAlpha_; }
	uint64_t seed() const { return seed_; }
	uint32_t generation() const { return generation_; }
	int wantKind() const { return mode_ == ModeId::Vascular ? 1 : mode_ == ModeId::Tectonic ? 2 : 0; }
	bool rebuildPending() const { return (urgent_ || seedPending_ || desiredLeaves() != builtTarget_ || wantKind() != builtKind_); }
	const Framing& framing() const { return framing_; }
	// Spatial Deformation access
	bool meshActive() const { return meshOn_; }
	const DeformMesh& mesh() const { return mesh_; }
	int vascularOrientation() const { return vascOrient_; }
	int plateCount() const { return plateCount_; }
	// Strain history, oldest first (count <= kHistory).
	int historyCount() const { return histCount_; }
	float history(int i) const { return hist_[(histHead_ - histCount_ + i + kHistory * 2) % kHistory]; }
	float historyPopulation(int i) const { return histP_[(histHead_ - histCount_ + i + kHistory * 2) % kHistory]; }
	void setMutationAvailable(bool on) { mutationEnabled_ = on; } // false when the scene has no usable canonical effect
	float historyMutation(int i) const { return histM_[(histHead_ - histCount_ + i + kHistory * 2) % kHistory]; }
	bool slotActive(int s) const { for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot == s) return true; return false; }
	uint32_t slotEpoch(int s) const { return slotEpoch_[size_t(s & 1)]; }
	bool mutateForTesting(int leafIndex, int slot, float emerge = 1.f, float hold = 6.f) { return admitMutation(leafIndex, slot, emerge, hold); }
	float historyDisplacement(int i) const { return histD_[(histHead_ - histCount_ + i + kHistory * 2) % kHistory]; }
	uint32_t topologyVersion() const { return topo_; }
	int transitionsActive() const { return transN_; }
	// Verification hooks (unit tests drive topology events directly; the scheduler uses the same paths).
	bool divideForTesting(int leafIndex, int axis, float fraction, float dur = 1.f) { return divide(leafIndex, axis, fraction, dur); }
	bool mergeForTesting(int nodeIndex, float dur = 1.f) { return beginMerge(nodeIndex, dur); }
	bool assignSourceForTesting(int leafIndex, const Rect& to, float dur = 1.f) { assignSrc(leafIndex, to, dur, 0.f); return true; }
	float historyGrowth(int i) const { return histG_[(histHead_ - histCount_ + i + kHistory * 2) % kHistory]; }
	bool widgetVisible(const Leaf& l) const { return l.panel >= PanelKind::Allocation && l.widgetRank >= 0 && l.widgetRank < widgetCap(tier_); }
	// Reference and destination states are separately addressable.
	void refLayout(Rect* out) const { for (int i = 0; i < leafCount_; ++i) out[i] = leaves_[i].ref; }
	float refAspectSource(int i) const { return sourceAspect(leaves_[i].anchored); }

private:
	// ---- tree construction ---------------------------------------------------------------------------------------
	struct Cand { Rect r; int node; };

	bool buildTree(uint64_t seed, int target) {
		for (int attempt = 0; attempt < 24; ++attempt) {
			Rng r(seed * 31ULL + uint64_t(attempt) * 7919ULL + uint64_t(target));
			nodes_.fill(Node{}); nodeCount_ = 0; uint32_t nextId = 1;
			Node root; root.used = true; root.id = nextId++; root.rect = {0, 0, W_, H_}; root.refRatio = root.ratio = 0.5f;
			nodes_[nodeCount_++] = root;
			int leavesN = 1;
			std::array<bool, kMaxNodes> dead{}; // leaves proven unsplittable
			std::array<Rect, kMaxNodes> refRect{};
			refRect[0] = {0, 0, W_, H_};
			while (leavesN < target) {
				// weighted pick by area^1.4 among splittable leaves => several substantial regions survive
				float total = 0; std::array<float, kMaxNodes> wgt{};
				for (int i = 0; i < nodeCount_; ++i) {
					if (!nodes_[i].isLeaf() || dead[i]) continue;
					const Rect& q = refRect[i];
					if (q.w < 2 * kMinCell && q.h < 2 * kMinCell) { dead[i] = true; continue; }
					wgt[i] = std::pow(q.area(), 1.4f); total += wgt[i];
				}
				if (total <= 0) break;
				float pick = r.uniform() * total; int sel = -1;
				for (int i = 0; i < nodeCount_; ++i) { if (wgt[i] <= 0) continue; pick -= wgt[i]; sel = i; if (pick <= 0) break; }
				if (sel < 0) break;
				const Rect q = refRect[sel];
				const bool canX = q.w >= 2 * kMinCell, canY = q.h >= 2 * kMinCell;
				int axis;
				if (canX && canY) axis = (q.w >= q.h * 1.25f) ? (r.uniform() < 0.8f ? 0 : 1) : (q.h >= q.w * 1.25f) ? (r.uniform() < 0.8f ? 1 : 0) : r.below(2);
				else axis = canX ? 0 : 1;
				const float len = axis == 0 ? q.w : q.h;
				float ratio = r.uniform() < 0.2f ? r.range(0.44f, 0.56f) : r.range(0.24f, 0.42f);
				if (r.below(2)) ratio = 1.f - ratio;
				ratio = std::clamp(ratio, kMinCell / len, 1.f - kMinCell / len);
				Node& p = nodes_[sel];
				Node a, b; a.used = b.used = true; a.id = nextId++; b.id = nextId++; a.parent = b.parent = sel; a.depth = b.depth = p.depth + 1;
				const int ia = nodeCount_++, ib = nodeCount_++;
				nodes_[ia] = a; nodes_[ib] = b;
				Node& pp = nodes_[sel];
				pp.axis = axis; pp.refRatio = pp.ratio = ratio; pp.child[0] = ia; pp.child[1] = ib;
				const float e = axis == 0 ? q.x + ratio * q.w : q.y + ratio * q.h;
				refRect[ia] = axis == 0 ? Rect{q.x, q.y, e - q.x, q.h} : Rect{q.x, q.y, q.w, e - q.y};
				refRect[ib] = axis == 0 ? Rect{e, q.y, q.right() - e, q.h} : Rect{q.x, e, q.w, q.bottom() - e};
				++leavesN;
			}
			if (leavesN != target && attempt < 23) continue; // could not reach the density: retry another variant
			// "curated": need at least two substantial regions once there is room for them
			int big = 0; float largest = 0;
			for (int i = 0; i < nodeCount_; ++i) if (nodes_[i].isLeaf()) { const float f = refRect[i].area() / (W_ * H_); if (f >= 0.09f) ++big; largest = std::max(largest, f); }
			if (leavesN >= 6 && (big < 2 || largest < 0.16f) && attempt < 23) continue;
			nextId_ = nextId;
			finishTree();
			if (feasible()) { builtTarget_ = target; return true; }
		}
		// Fall back to the trivially valid one-split tree rather than ever producing a degenerate leaf.
		nodes_.fill(Node{}); nodeCount_ = 0; nextId_ = 4;
		Node root; root.used = true; root.id = 1; root.rect = {0, 0, W_, H_}; root.axis = 0; root.refRatio = root.ratio = 0.5f; root.child[0] = 1; root.child[1] = 2;
		Node a, b; a.used = b.used = true; a.id = 2; b.id = 3; a.parent = b.parent = 0; a.depth = b.depth = 1;
		nodes_[nodeCount_++] = root; nodes_[nodeCount_++] = a; nodes_[nodeCount_++] = b;
		finishTree();
		builtTarget_ = target;
		return true;
	}

	void finishTree() {
		for (int i = 0; i < nodeCount_; ++i) {
			Node& n = nodes_[i];
			n.leaf = -1; n.animating = false; n.driftActive = false; n.merging = false; n.seamAlpha = 1.f;
			if (n.used && n.isLeaf()) n.leafId = n.id; else if (!n.isLeaf()) n.leafId = 0;
		}
		computeMins(0);
		rebuildLeafList(true);
		layoutRef();
		for (int i = 0; i < nodeCount_; ++i) nodes_[i].refRect = nodes_[i].rect;
		for (int i = 0; i < leafCount_; ++i) leaves_[i].dest = leaves_[i].ref;
		for (int i = 0; i < nodeCount_; ++i) { nodes_[i].ratio = nodes_[i].refRatio; nodes_[i].effRatio = nodes_[i].refRatio; }
		transN_ = 0;
	}

	// Minimum feasible subtree dimensions, post-order (the pool no longer guarantees children > parent indices).
	void computeMins(int i) {
		Node& n = nodes_[i];
		if (n.isLeaf()) { n.minW = n.minH = kMinCell; return; }
		computeMins(n.child[0]); computeMins(n.child[1]);
		const Node& a = nodes_[n.child[0]]; const Node& b = nodes_[n.child[1]];
		if (n.axis == 0) { n.minW = a.minW + b.minW; n.minH = std::max(a.minH, b.minH); }
		else { n.minH = a.minH + b.minH; n.minW = std::max(a.minW, b.minW); }
	}
	int allocNode() {
		for (int i = 0; i < kMaxNodes; ++i) if (!nodes_[i].used) { nodes_[i] = Node{}; nodes_[i].used = true; nodeCount_ = std::max(nodeCount_, i + 1); return i; }
		return -1;
	}
	void freeNode(int i) { nodes_[i] = Node{}; }
	// Leaves in depth-first order. Per-leaf data follows the stable leaf ID (so cells survive topology events).
	void rebuildLeafList(bool fresh) {
		const std::array<Leaf, kMaxLeaves> old = leaves_; const int oldN = fresh ? 0 : leafCount_;
		leafCount_ = 0;
		collect(0, old, oldN);
	}
	void collect(int i, const std::array<Leaf, kMaxLeaves>& old, int oldN) {
		Node& n = nodes_[i];
		if (!n.isLeaf()) { n.leaf = -1; collect(n.child[0], old, oldN); collect(n.child[1], old, oldN); return; }
		if (leafCount_ >= kMaxLeaves) return;
		Leaf l; bool found = false;
		for (int j = 0; j < oldN; ++j) if (old[size_t(j)].id == n.leafId) { l = old[size_t(j)]; found = true; break; }
		if (!found) { l = Leaf{}; l.id = n.leafId; std::snprintf(l.label, sizeof(l.label), "C%02u", unsigned(n.leafId % 100)); }
		l.node = i; n.leaf = leafCount_; leaves_[size_t(leafCount_++)] = l;
	}

	bool feasible() const {
		if (nodes_[0].minW > W_ + 1e-3f || nodes_[0].minH > H_ + 1e-3f) return false;
		for (int i = 0; i < leafCount_; ++i) if (!(leaves_[i].ref.w >= kMinCell - 1e-3f && leaves_[i].ref.h >= kMinCell - 1e-3f)) return false;
		return true;
	}

	// ---- layout (the single place destination geometry is produced) -----------------------------------------------
	void layoutNode(int i, const Rect& r, bool ref) {
		Node& n = nodes_[i];
		n.rect = r;
		if (n.isLeaf()) { (ref ? leaves_[n.leaf].ref : leaves_[n.leaf].dest) = r; return; }
		const Node& a = nodes_[n.child[0]]; const Node& b = nodes_[n.child[1]];
		const float want = ref ? n.refRatio : n.ratio;
		Rect ra = r, rb = r;
		if (n.axis == 0) {
			float pos = want * r.w; const float lo = a.minW, hi = r.w - b.minW;
			pos = ref ? pos : lo <= hi ? std::clamp(pos, lo, hi) : r.w * a.minW / (a.minW + b.minW); // infeasible only by float noise: split in proportion to the minimums
			const float e = r.x + pos; // ONE shared boundary value for both children
			ra.w = e - r.x; rb.x = e; rb.w = r.right() - e;
			if (!ref) n.effRatio = r.w > 0 ? pos / r.w : 0.5f;
		} else {
			float pos = want * r.h; const float lo = a.minH, hi = r.h - b.minH;
			pos = ref ? pos : lo <= hi ? std::clamp(pos, lo, hi) : r.h * a.minH / (a.minH + b.minH);
			const float e = r.y + pos;
			ra.h = e - r.y; rb.y = e; rb.h = r.bottom() - e;
			if (!ref) n.effRatio = r.h > 0 ? pos / r.h : 0.5f;
		}
		layoutNode(n.child[0], ra, ref); layoutNode(n.child[1], rb, ref);
	}
	void layoutRef() { layoutNode(0, {0, 0, W_, H_}, true); }
	void layout() { layoutNode(0, {0, 0, W_, H_}, false); computeUV(); }
	static Rect srcOf(const Leaf& l) { return l.srcCustom ? l.src : l.ref; }
	void computeUV() {
		for (int i = 0; i < leafCount_; ++i) {
			Leaf& l = leaves_[i];
			l.anchored = framing_.map(srcOf(l));    // anchored: the leaf's source fragment (its own reference rect unless Spatial Dislocation reassigned it)
			l.registered = framing_.map(l.dest);    // registered: current destination through the common source transform
			const float b = blend_;
			l.effective = {l.anchored.u0 + (l.registered.u0 - l.anchored.u0) * b, l.anchored.v0 + (l.registered.v0 - l.anchored.v0) * b,
				l.anchored.u1 + (l.registered.u1 - l.anchored.u1) * b, l.anchored.v1 + (l.registered.v1 - l.anchored.v1) * b};
			if (l.fading) l.effectiveB = framing_.map(l.srcB);
		}
	}
	float sourceAspect(const UV& uv) const {
		const float vw = vw_ > 0 ? vw_ : W_, vh = vh_ > 0 ? vh_ : H_;
		return std::max(1e-3f, (uv.u1 - uv.u0) * vw) / std::max(1e-3f, (uv.v1 - uv.v0) * vh);
	}

	// ---- animation -------------------------------------------------------------------------------------------------
	static void stepNode(Node& n, float sdt) {
		if (!n.animating) return;
		n.el += sdt;
		if (n.el < n.delay) return;
		const float t = (n.el - n.delay) / std::max(0.05f, n.dur);
		if (t >= 1.f) { n.ratio = n.to; n.animating = false; return; }
		n.ratio = n.from + (n.to - n.from) * smoother(t);
	}
	static void retarget(Node& n, float to, float dur, float delay) {
		to = std::clamp(to, std::min(0.1f, n.refRatio), std::max(0.9f, n.refRatio));
		n.from = n.ratio; n.to = to; n.dur = dur; n.delay = delay; n.el = 0; n.animating = true;
	}
	bool anyAnimating() const { for (int i = 0; i < nodeCount_; ++i) if (nodes_[i].animating) return true; return false; }
	bool atReference() const { for (int i = 0; i < nodeCount_; ++i) if (!nodes_[i].isLeaf() && std::fabs(nodes_[i].ratio - nodes_[i].refRatio) > 1e-5f) return false; return true; }

	float hold_() { return mode_ == ModeId::Archive ? rng_.range(1.8f, 2.6f) : mode_ == ModeId::Respiration ? rng_.range(0.2f, 0.5f) : (mode_ == ModeId::Dislocation || mode_ == ModeId::Mutation || mode_ >= ModeId::Membrane) ? rng_.range(0.3f, 0.7f) : rng_.range(1.5f, 3.f); }
	void enter(Phase p, float dur) { phase_ = p; phaseDur_ = std::max(0.1f, dur); phaseT_ = 0; }

	// Safe boundary: the pose is neutral, so swapping topology is seamless for video cells.
	void atBoundary() {
		const bool want = rebuildPending();
		if (!want) return;
		// Upgrades and complexity changes wait out a cooldown (no thrash); downgrades and reseeds do not.
		const bool mustApply = urgent_ || leafCount_ > leafCap(tier_);
		if (!mustApply && time_ - lastRebuildAt_ < 8.f) return;
		rebuild();
	}

	void rebuild() {
		bool built = false;
		if (mode_ == ModeId::Vascular) built = buildVascular(seed_, desiredLeaves());
		else if (mode_ == ModeId::Tectonic) built = buildTectonic(seed_, desiredLeaves());
		if (!built) { buildTree(seed_, desiredLeaves()); builtKind_ = 0; }
		++generation_;
		urgent_ = false; seedPending_ = false; lastRebuildAt_ = time_;
		clearEvent(); recentFocal_.fill(0);
		planPanels();
		layout();
		for (int i = 0; i < leafCount_; ++i) leaves_[i].prevAreaFrac = leaves_[i].dest.area() / (W_ * H_);
		skipGrowth_ = true;
	}

	void beginReturn(bool fast) {
		for (int i = 0; i < nodeCount_; ++i) {
			Node& n = nodes_[i]; n.driftActive = false;
			if (n.isLeaf() || std::fabs(n.ratio - n.refRatio) < 1e-5f) { if (!n.isLeaf()) { n.ratio = n.refRatio; n.animating = false; } continue; }
			retarget(n, n.refRatio, fast ? rng_.range(1.0f, 1.6f) : rng_.range(2.2f, 3.2f), fast ? rng_.range(0.f, 0.3f) : rng_.range(0.f, 1.1f));
		}
		returnSources(fast);
		ambientClk_ = 0;
		enter(Phase::Return, fast ? 2.4f : 4.5f);
	}

	void clearEvent() { focal_ = -1; chain_ = 0; }

	void conduct(float sdt) {
		(void)sdt;
		const bool archive = mode_ == ModeId::Archive;
		switch (phase_) {
			case Phase::Hold:
				if (phaseT_ >= phaseDur_) {
					if (rebuildPending() && (urgent_ || seedPending_ || leafCount_ > leafCap(tier_) || time_ - lastRebuildAt_ >= 8.f)) atBoundary();
					if (mode_ == ModeId::Competition) beginSelect(); else if (mode_ == ModeId::Flow || mode_ == ModeId::Mutation) beginFlow(); else if (mode_ == ModeId::Dislocation) beginRegister(); else if (mode_ == ModeId::Vascular) beginVascular(); else if (mode_ == ModeId::Tectonic) beginTectonic(); else if (isMeshMode(mode_)) beginMesh(); else beginDrift();
				} else if (phaseT_ < 0.05f || (rebuildPending() && urgent_)) atBoundary();
				// Specimen Archive: each reconstruction re-plans the panels (new cells, kinds, colours) once the old ones have faded out
				if (archive && !replanned_ && panelAlpha_ < 0.02f) { ++planCounter_; planPanels(); replanned_ = true; }
				break;
			case Phase::Drift: {
				const float amp = (archive ? 0.85f : 1.f) * smooth(phaseT_ / 2.5f);
				for (int i = 0; i < nodeCount_; ++i) {
					Node& n = nodes_[i];
					if (!n.driftActive || n.animating || phaseT_ < n.nextAt) continue;
					if (mode_ == ModeId::Respiration) {
						// box breathing: inhale, hold, exhale, hold in equal segments; each region on its own phase so something is always moving
						if (n.boxStep == 0) { n.boxSeg = rng_.range(2.4f, 3.4f); n.boxD = rng_.range(0.10f, 0.26f) * amp * (rng_.below(2) ? -1.f : 1.f); retarget(n, n.refRatio + n.boxD, n.boxSeg, 0.f); }
						else if (n.boxStep == 2) retarget(n, n.refRatio, n.boxSeg, 0.f);
						n.nextAt = phaseT_ + n.boxSeg; n.boxStep = (n.boxStep + 1) & 3;
						continue;
					}
					float d = rng_.range(0.10f, 0.26f) * amp; if (rng_.below(2)) d = -d;
					float to = n.refRatio + d; if (std::fabs(to - n.ratio) < 0.04f) to = n.refRatio - d;
					const float dur = rng_.range(4.f, 9.f);
					retarget(n, to, dur, 0.f);
					n.nextAt = phaseT_ + dur + rng_.range(0.f, 0.6f); // next breath starts almost immediately
				}
				if (phaseT_ >= phaseDur_ || urgent_) beginReturn(urgent_);
				break;
			}
			case Phase::Return:
				if ((((!anyAnimating() && !sourcesBusy()) && (mesh_.relaxed() || !mesh_.built())) || phaseT_ >= phaseDur_) && phaseT_ > 0.05f) {
					for (int i = 0; i < nodeCount_; ++i) if (!nodes_[i].isLeaf()) { nodes_[i].ratio = nodes_[i].refRatio; nodes_[i].animating = false; }
					resetSources();
						enter(Phase::Hold, hold_());
					atBoundary();
					if (mode_ == ModeId::Flow || mode_ == ModeId::Mutation) beginFlow();
					else if (mode_ == ModeId::Vascular) beginVascular(); else if (mode_ == ModeId::Tectonic) beginTectonic(); else if (isMeshMode(mode_)) beginMesh();
				}
				break;
			case Phase::Mesh: meshStep(sdt); break;
			case Phase::Vascular: vascularStep(sdt); break;
			case Phase::Tectonic: tectonicStep(sdt); break;
			case Phase::Select:
				if (phaseT_ >= phaseDur_) beginExpand();
				break;
			case Phase::Expand:
				if ((!anyAnimating() || phaseT_ >= phaseDur_) && phaseT_ > 0.1f) enter(Phase::Dominate, rng_.range(2.5f, 6.f));
				if (urgent_) beginRelease(true);
				break;
			case Phase::Dominate:
				if (phaseT_ >= phaseDur_ || urgent_) beginRelease(urgent_);
				break;
			case Phase::Release:
				if ((!anyAnimating() || phaseT_ >= phaseDur_) && phaseT_ > 0.1f) {
					for (int i = 0; i < nodeCount_; ++i) if (!nodes_[i].isLeaf()) { nodes_[i].ratio = nodes_[i].refRatio; nodes_[i].animating = false; }
					++eventCount_;
					// every third event (or any pending rebuild) rests on the readable, fully reconstructed frame
					enter(Phase::Recover, (eventCount_ % 3 == 0 || rebuildPending()) ? rng_.range(2.5f, 3.5f) : rng_.range(0.8f, 1.8f));
					atBoundary();
				}
				break;
			case Phase::Recover:
				if (phaseT_ >= phaseDur_) { if (rebuildPending()) atBoundary(); beginSelect(); }
				break;
				break;
			case Phase::Register:
				if (phaseT_ >= phaseDur_) beginDislocate();
				else if (phaseT_ < 0.05f || (rebuildPending() && urgent_)) atBoundary();
				break;
			case Phase::Dislocate:
				ambientTick(sdt, true, 3, 0.05f, 0.13f, 5.f, 9.f);
				if (urgent_ || seedPending_) { beginReconstruct(false, true); break; }
				if ((phaseT_ >= 2.f && !sourcesBusy()) || phaseT_ >= phaseDur_) beginRemap(false);
				break;
			case Phase::Remap:
				ambientTick(sdt, true, 3, 0.05f, 0.13f, 5.f, 9.f);
				remapStep(sdt);
				if (urgent_ || seedPending_) { beginReconstruct(false, true); break; }
				if (phaseT_ >= phaseDur_) { const bool partial = (dislocCycle_ % 3) == 2 && !partialDone_; partialDone_ = partial; beginReconstruct(partial, false); }
				break;
			case Phase::Reconstruct:
				ambientClk_ = 0;
				if (((!anyAnimating() && !sourcesBusy()) || phaseT_ >= phaseDur_) && phaseT_ > 0.2f) {
					for (int i = 0; i < nodeCount_; ++i) if (nodes_[i].used && !nodes_[i].isLeaf()) { nodes_[i].ratio = nodes_[i].refRatio; nodes_[i].animating = false; }
					if (reconPartial_) beginRemap(true);
					else { resetSources(); beginRegister(); }
				}
				break;
			case Phase::Flow: {
				// constant slow movement, no hold points. A pending topology change eases the amplitude to zero (a neutral
				// pose), swaps, and eases back in; otherwise nothing ever rests.
				const bool swap = rebuildPending() && (urgent_ || seedPending_ || leafCount_ > leafCap(tier_) || time_ - lastRebuildAt_ >= 8.f);
				flowEnv_ += std::clamp((swap ? 0.f : 1.f) - flowEnv_, -sdt / 3.f, sdt / 3.f);
				if (swap && flowEnv_ <= 1e-3f) { flowEnv_ = 0; for (int i = 0; i < nodeCount_; ++i) nodes_[i].ratio = nodes_[i].refRatio; atBoundary(); setupFlow(); }
				for (int i = 0; i < nodeCount_; ++i) {
					Node& n = nodes_[i];
					if (n.isLeaf()) continue;
					n.ratio = std::clamp(n.refRatio + flowEnv_ * n.flowAmp * std::sin(6.2831853f * n.flowFreq * phaseT_ + n.flowPhase), std::min(0.1f, n.refRatio), std::max(0.9f, n.refRatio));
				}
				break;
			}
		}
	}

	void setupFlow() {
		for (int i = 0; i < nodeCount_; ++i) {
			Node& n = nodes_[i]; n.animating = false; n.driftActive = false;
			n.flowAmp = (!n.isLeaf() && rng_.uniform() < 0.85f) ? rng_.range(0.08f, 0.2f) : 0.f;
			n.flowFreq = rng_.range(0.03f, 0.07f); n.flowPhase = rng_.range(0.f, 6.2831853f);
		}
	}
	void beginFlow() { setupFlow(); flowEnv_ = 0; enter(Phase::Flow, 60.f); }

	void beginDrift() {
		const int internal = leafCount_ - 1;
		std::array<int, kMaxInternal> idx{}; int k = 0;
		for (int i = 0; i < nodeCount_; ++i) { nodes_[i].driftActive = false; if (!nodes_[i].isLeaf()) idx[k++] = i; }
		for (int i = k - 1; i > 0; --i) std::swap(idx[i], idx[rng_.below(i + 1)]);
		const float frac = mode_ == ModeId::Archive ? 0.55f : 0.7f; // several regions breathe at once
		const int count = std::max(1, int(std::lround(frac * float(internal))));
		for (int i = 0; i < std::min(count, k); ++i) { Node& n = nodes_[idx[i]]; n.driftActive = true; n.boxStep = 0; n.nextAt = mode_ == ModeId::Respiration ? rng_.range(0.f, 5.f) : rng_.range(0.f, 2.f); }
		replanned_ = false;
		enter(Phase::Drift, mode_ == ModeId::Archive ? rng_.range(12.f, 22.f) : rng_.range(16.f, 30.f));
	}

	void beginSelect() {
		// bounded, seeded focal choice; the last few focal leaves are excluded so territory rotates
		std::array<float, kMaxLeaves> w{}; float total = 0;
		for (int i = 0; i < leafCount_; ++i) {
			bool recent = false;
			if (leafCount_ > 4) for (int j = 0; j < 3; ++j) if (recentFocal_[j] == leaves_[i].id) recent = true;
			if (recent) continue;
			w[i] = 0.4f + std::sqrt(leaves_[i].ref.area() / (W_ * H_)); total += w[i];
		}
		focal_ = -1;
		if (total > 0) { float p = rng_.uniform() * total; for (int i = 0; i < leafCount_; ++i) { if (w[i] <= 0) continue; p -= w[i]; focal_ = i; if (p <= 0) break; } }
		if (focal_ < 0) focal_ = rng_.below(leafCount_);
		for (int j = 2; j > 0; --j) recentFocal_[j] = recentFocal_[j - 1];
		recentFocal_[0] = leaves_[focal_].id;
		chain_ = 0;
		for (int n = leaves_[focal_].node; nodes_[n].parent >= 0; n = nodes_[n].parent) {
			const int p = nodes_[n].parent;
			chainNode_[chain_] = p; chainSide_[chain_] = nodes_[p].child[0] == n ? 0 : 1; ++chain_;
		}
		enter(Phase::Select, rng_.range(0.6f, 1.4f));
	}

	void beginExpand() {
		if (chain_ <= 0) { enter(Phase::Dominate, 1.f); return; }
		float P0 = 1.f;
		std::array<float, kMaxNodes> share{};
		for (int i = 0; i < chain_; ++i) { const Node& p = nodes_[chainNode_[i]]; share[i] = chainSide_[i] == 0 ? p.refRatio : 1.f - p.refRatio; P0 *= share[i]; }
		const float D = std::min(0.6f, std::max(rng_.range(0.30f, 0.55f), P0 * 1.3f));
		const float cap = 0.88f;
		for (int pass = 0; pass < 3; ++pass) {
			float prod = 1; int open = 0;
			for (int i = 0; i < chain_; ++i) { prod *= share[i]; if (share[i] < cap - 1e-4f) ++open; }
			if (prod >= D * 0.99f || open == 0) break;
			const float g = std::pow(D / prod, 1.f / float(open));
			for (int i = 0; i < chain_; ++i) if (share[i] < cap - 1e-4f) share[i] = std::min(cap, share[i] * g);
		}
		for (int i = 0; i < chain_; ++i) {
			Node& p = nodes_[chainNode_[i]];
			const float to = chainSide_[i] == 0 ? share[i] : 1.f - share[i];
			retarget(p, to, rng_.range(3.5f, 5.5f), float(chain_ - 1 - i) * 0.3f + rng_.range(0.f, 0.4f)); // outer splits first
		}
		enter(Phase::Expand, 12.f);
	}

	void beginRelease(bool fast) {
		for (int i = 0; i < chain_; ++i) {
			Node& p = nodes_[chainNode_[i]];
			retarget(p, p.refRatio, fast ? rng_.range(1.2f, 1.8f) : rng_.range(3.f, 4.5f), fast ? 0.f : float(i) * 0.3f + rng_.range(0.f, 0.4f));
		}
		enter(Phase::Release, 10.f);
	}

	// ---- topology events: Mitotic Division ----------------------------------------------------------------------------------
	struct Trans { int node = -1; int kind = 0; float t = 0, dur = 1; bool retargeted = false; float delta = 0, f = 0.5f; }; // kind 0 = divide, 1 = merge

	bool inTrans(int node) const { for (int i = 0; i < transN_; ++i) if (trans_[i].node == node) return true; return false; }
	int pendingMerges() const { int c = 0; for (int i = 0; i < transN_; ++i) if (trans_[i].kind == 1) ++c; return c; }
	void trimNodeCount() { while (nodeCount_ > 0 && !nodes_[nodeCount_ - 1].used) --nodeCount_; }
	Leaf* leafById(uint32_t id) { for (int i = 0; i < leafCount_; ++i) if (leaves_[i].id == id) return &leaves_[i]; return nullptr; }

	// Split a leaf in two. The mother keeps its stable ID; the daughter is new. The pure fraction f of the parent's REFERENCE rectangle
	// defines both children, so with ratio == refRatio the children reproduce the parent's mapping exactly; the seam then fades in and
	// the boundary later eases away from f.
	bool divide(int li, int axis, float f, float dur, int motherSide = -1) {
		if (li < 0 || li >= leafCount_ || leafCount_ >= kMaxLeaves || transN_ >= 3) return false;
		const int pi = leaves_[li].node;
		if (nodes_[pi].merging || inTrans(pi)) return false;
		if (nodes_[pi].parent >= 0 && nodes_[nodes_[pi].parent].merging) return false;
		const Leaf L = leaves_[li];
		if (L.fading || L.srcCustom) return false;
		axis = axis ? 1 : 0; f = std::clamp(f, 0.2f, 0.8f);
		const float rlen = axis == 0 ? L.ref.w : L.ref.h, dlen = axis == 0 ? L.dest.w : L.dest.h;
		if (f * rlen < kMinCell || (1.f - f) * rlen < kMinCell || f * dlen < kMinCell || (1.f - f) * dlen < kMinCell) return false;
		const int ia = allocNode(), ib = allocNode();
		if (ia < 0 || ib < 0) { if (ia >= 0) freeNode(ia); if (ib >= 0) freeNode(ib); trimNodeCount(); return false; }
		const Node old = nodes_[pi]; const uint32_t savedId = nextId_;
		Node& a = nodes_[ia]; Node& b = nodes_[ib];
		a.id = nextId_++; b.id = nextId_++; a.parent = b.parent = pi; a.depth = b.depth = old.depth + 1;
		const int side = motherSide < 0 ? rng_.below(2) : (motherSide ? 1 : 0);
		Node& mom = side == 0 ? a : b; Node& dau = side == 0 ? b : a;
		mom.leafId = old.leafId; dau.leafId = nextId_++;
		Node& P = nodes_[pi];
		P.axis = axis; P.refRatio = P.ratio = P.effRatio = f; P.child[0] = ia; P.child[1] = ib; P.leaf = -1; P.leafId = 0;
		P.seamAlpha = 0; P.animating = false; P.driftActive = false;
		computeMins(0);
		bool ok = true; // ancestors must already be big enough: no layout clamp engages, so the division is visually continuous
		for (int n = pi; n >= 0; n = nodes_[n].parent) { const Node& q = nodes_[n]; if (q.rect.w + 1e-3f < q.minW || q.rect.h + 1e-3f < q.minH) ok = false; }
		if (!ok) {
			nodes_[pi] = old; freeNode(ia); freeNode(ib); trimNodeCount(); nextId_ = savedId; computeMins(0);
			return false;
		}
		const uint32_t momId = mom.leafId, dauId = dau.leafId;
		rebuildLeafList(false);
		layoutRef(); layout();
		if (Leaf* m = leafById(momId)) { m->age = 0; m->matureAt = rng_.range(2.f, 5.f); m->prevAreaFrac = m->dest.area() / (W_ * H_); }
		if (Leaf* d = leafById(dauId)) { d->age = 0; d->matureAt = rng_.range(2.f, 5.f); d->parentId = momId; d->prevAreaFrac = d->dest.area() / (W_ * H_); }
		Trans tr; tr.node = pi; tr.kind = 0; tr.dur = std::max(0.3f, dur); tr.f = f;
		tr.delta = rng_.range(0.18f, 0.32f) * (rng_.below(2) ? 1.f : -1.f);
		trans_[transN_++] = tr;
		++births_; ++topo_;
		return true;
	}

	// Merge two sibling leaves: the boundary eases back to the reference ratio (a coherent, undistorted mapping) while the seam fades;
	// completeMerge() then collapses the pair into one leaf that keeps the larger child's ID.
	bool beginMerge(int ni, float dur) {
		if (ni < 0 || ni >= nodeCount_ || !nodes_[ni].used || nodes_[ni].isLeaf() || transN_ >= 3) return false;
		Node& P = nodes_[ni];
		if (P.merging || inTrans(ni)) return false;
		const Node& c0 = nodes_[P.child[0]]; const Node& c1 = nodes_[P.child[1]];
		if (!c0.isLeaf() || !c1.isLeaf() || c0.leaf < 0 || c1.leaf < 0) return false;
		const Leaf& l0 = leaves_[c0.leaf]; const Leaf& l1 = leaves_[c1.leaf];
		if (l0.srcCustom || l1.srcCustom || l0.fading || l1.fading) return false;
		P.merging = true; P.driftActive = false;
		retarget(P, P.refRatio, std::max(0.3f, dur), 0.f);
		Trans tr; tr.node = ni; tr.kind = 1; tr.dur = std::max(0.3f, dur);
		trans_[transN_++] = tr;
		return true;
	}

	void completeMerge(int ni) {
		Node& P = nodes_[ni];
		const int i0 = P.child[0], i1 = P.child[1];
		const Leaf& l0 = leaves_[nodes_[i0].leaf]; const Leaf& l1 = leaves_[nodes_[i1].leaf];
		const uint32_t sid = l0.ref.area() >= l1.ref.area() ? nodes_[i0].leafId : nodes_[i1].leafId;
		freeNode(i0); freeNode(i1);
		P.child[0] = P.child[1] = -1; P.leafId = sid; P.merging = false; P.seamAlpha = 1.f; P.animating = false; P.ratio = P.refRatio; P.driftActive = false;
		trimNodeCount();
		computeMins(0);
		rebuildLeafList(false);
		layoutRef(); layout();
		if (Leaf* m = leafById(sid)) m->prevAreaFrac = m->dest.area() / (W_ * H_);
		++merges_; ++topo_;
	}

	void removeTrans(int i) { trans_[i] = trans_[transN_ - 1]; --transN_; }
	void stepTransitions(float sdt) {
		for (int i = transN_ - 1; i >= 0; --i) {
			Trans& tr = trans_[i];
			Node& P = nodes_[tr.node];
			tr.t += sdt;
			const float u = tr.t / tr.dur;
			if (tr.kind == 0) {
				P.seamAlpha = smooth(u);
				if (!tr.retargeted && u >= 0.3f) { tr.retargeted = true;  }
				if (u >= 1.f) { P.seamAlpha = 1.f; removeTrans(i); }
			} else {
				P.seamAlpha = 1.f - smooth(u);
				if (u >= 1.f) { const int ni = tr.node; removeTrans(i); P.ratio = P.refRatio; completeMerge(ni); }
			}
		}
	}
	// Complete everything immediately (activation / reset).
	void settleTransitions() {
		const int n = transN_; const std::array<Trans, 3> tmp = trans_; transN_ = 0;
		for (int i = 0; i < n; ++i) {
			const int ni = tmp[i].node;
			if (ni < 0 || !nodes_[ni].used) continue;
			if (tmp[i].kind == 0) nodes_[ni].seamAlpha = 1.f;
			else if (!nodes_[ni].isLeaf()) { nodes_[ni].ratio = nodes_[ni].refRatio; completeMerge(ni); }
		}
	}


	bool tryDivide(int cap) {
		if (leafCount_ >= cap) return false;
		for (int attempt = 0; attempt < 6; ++attempt) {
			std::array<float, kMaxLeaves> w{}; float total = 0;
			for (int i = 0; i < leafCount_; ++i) {
				const Leaf& l = leaves_[i];
				if (l.age < l.matureAt || l.srcCustom || l.fading) continue;
				if (std::max(l.dest.w, l.ref.w) < 2.f * kMinCell + 8.f && std::max(l.dest.h, l.ref.h) < 2.f * kMinCell + 8.f) continue;
				if (nodes_[l.node].parent >= 0 && (nodes_[nodes_[l.node].parent].merging || inTrans(nodes_[l.node].parent))) continue;
				w[i] = l.dest.area(); total += w[i];
			}
			if (total <= 0) return false;
			float p = rng_.uniform() * total; int sel = -1;
			for (int i = 0; i < leafCount_; ++i) { if (w[i] <= 0) continue; sel = i; p -= w[i]; if (p <= 0) break; }
			if (sel < 0) return false;
			const Leaf& l = leaves_[sel];
			const bool canX = std::min(l.dest.w, l.ref.w) >= 2.f * kMinCell + 8.f, canY = std::min(l.dest.h, l.ref.h) >= 2.f * kMinCell + 8.f;
			int axis;
			if (canX && canY) axis = (l.dest.w >= l.dest.h * 1.2f) ? (rng_.uniform() < 0.8f ? 0 : 1) : (l.dest.h >= l.dest.w * 1.2f) ? (rng_.uniform() < 0.8f ? 1 : 0) : rng_.below(2);
			else if (canX) axis = 0; else if (canY) axis = 1; else continue;
			if (divide(sel, axis, rng_.range(0.38f, 0.62f), rng_.range(0.7f, 2.0f))) return true;
		}
		return false;
	}
	bool tryMerge(bool force, int minPop) {
		if (leafCount_ - pendingMerges() <= std::max(4, minPop)) return false;
		std::array<int, kMaxInternal> cand{}; std::array<float, kMaxInternal> w{}; int n = 0; float total = 0;
		for (int i = 0; i < nodeCount_ && n < kMaxInternal; ++i) {
			const Node& P = nodes_[i];
			if (!P.used || P.isLeaf() || P.merging || inTrans(i)) continue;
			const Node& c0 = nodes_[P.child[0]]; const Node& c1 = nodes_[P.child[1]];
			if (!c0.isLeaf() || !c1.isLeaf() || c0.leaf < 0 || c1.leaf < 0) continue;
			const Leaf& l0 = leaves_[c0.leaf]; const Leaf& l1 = leaves_[c1.leaf];
			if (l0.srcCustom || l1.srcCustom || l0.fading || l1.fading) continue;
			if (!force && (l0.age < l0.matureAt || l1.age < l1.matureAt)) continue; // only mature siblings merge
			cand[n] = i; w[n] = 1.f / (0.05f + (l0.ref.area() + l1.ref.area()) / (W_ * H_)); total += w[n]; ++n;
		}
		if (n == 0) return false;
		float p = rng_.uniform() * total; int sel = n - 1;
		for (int k = 0; k < n; ++k) { p -= w[k]; if (p <= 0) { sel = k; break; } }
		return beginMerge(cand[sel], force ? rng_.range(0.6f, 1.0f) : rng_.range(0.7f, 2.0f));
	}

	// Wandering of existing boundaries (a few at a time), shared by Mitotic Division and the destination drift of Spatial Dislocation.
	void ambientTick(float sdt, bool flaggedOnly, int maxAnimating, float d0, float d1, float t0, float t1) {
		ambientClk_ -= sdt;
		if (ambientClk_ > 0) return;
		ambientClk_ = rng_.range(0.8f, 2.0f);
		int anim = 0; std::array<int, kMaxInternal> cand{}; int n = 0;
		for (int i = 0; i < nodeCount_; ++i) {
			const Node& q = nodes_[i];
			if (!q.used || q.isLeaf()) continue;
			if (q.animating) { ++anim; continue; }
			if (q.merging || inTrans(i) || (flaggedOnly && !q.driftActive) || n >= kMaxInternal) continue;
			cand[n++] = i;
		}
		if (anim >= maxAnimating || n == 0) return;
		Node& q = nodes_[cand[rng_.below(n)]];
		float sign = q.ratio > q.refRatio ? -1.f : 1.f; if (rng_.uniform() < 0.25f) sign = -sign;
		retarget(q, q.refRatio + sign * rng_.range(d0, d1), rng_.range(t0, t1), 0.f);
	}


	// ---- Spatial Deformation modes ----------------------------------------------------------------------------------------------
	// Mesh modes (Elastic Membrane / Differential Growth / Morphogenic Lens) keep the partition at its reference pose and move a conforming
	// deformation mesh (MorphogenicMesh.h). Vascular Flow and Tectonic Strain are rectangular: custom trees whose split ratios are driven
	// by traveling waves / a hierarchical pressure cycle.
	struct TreeBuild { std::array<Rect, kMaxNodes> rr{}; uint32_t nid = 1; };
	void tbReset(TreeBuild& tb) {
		nodes_.fill(Node{}); nodeCount_ = 0; tb.nid = 1;
		Node root; root.used = true; root.id = tb.nid++; root.rect = {0, 0, W_, H_}; root.refRatio = root.ratio = 0.5f;
		nodes_[nodeCount_++] = root; tb.rr[0] = {0, 0, W_, H_};
	}
	// Split node i; returns the index of child 0 (child 1 is the next index). Ratio is clamped so both children keep the minimum cell size.
	int tbSplit(TreeBuild& tb, int i, int axis, float ratio) {
		const Rect q = tb.rr[size_t(i)]; const float len = axis == 0 ? q.w : q.h;
		ratio = std::clamp(ratio, kMinCell / len, 1.f - kMinCell / len);
		Node a, b; a.used = b.used = true; a.id = tb.nid++; b.id = tb.nid++; a.parent = b.parent = i; a.depth = b.depth = nodes_[size_t(i)].depth + 1;
		const int ia = nodeCount_++, ib = nodeCount_++;
		nodes_[size_t(ia)] = a; nodes_[size_t(ib)] = b;
		Node& p = nodes_[size_t(i)]; p.axis = axis; p.refRatio = p.ratio = ratio; p.child[0] = ia; p.child[1] = ib;
		const float e = axis == 0 ? q.x + ratio * q.w : q.y + ratio * q.h;
		tb.rr[size_t(ia)] = axis == 0 ? Rect{q.x, q.y, e - q.x, q.h} : Rect{q.x, q.y, q.w, e - q.y};
		tb.rr[size_t(ib)] = axis == 0 ? Rect{e, q.y, q.right() - e, q.h} : Rect{q.x, e, q.w, q.bottom() - e};
		return ia;
	}
	static float extentOf(const Rect& r, int axis) { return axis == 0 ? r.w : r.h; }

	// Vascular Flow tree: channels along one axis (extreme aspect ratios), each subdivided into a chain of cells along the other axis.
	// The spine and each channel are caterpillar chains, so every width / height is one split ratio that the wave can animate.
	bool buildVascular(uint64_t seed, int target) {
		const int A = vascOrient_ ? 1 : 0, B = 1 - A; // A: axis across the channels (columns for A = 0)
		const float LA = A == 0 ? W_ : H_, LB = A == 0 ? H_ : W_;
		for (int attempt = 0; attempt < 20; ++attempt) {
			Rng r(seed * 131ULL + uint64_t(target) * 17ULL + uint64_t(attempt) * 7919ULL + uint64_t(vascOrient_) * 3ULL);
			TreeBuild tb; tbReset(tb);
			const int maxC = std::max(2, int(LA / (kMinCell + 6.f)));
			const int C = std::clamp(int(std::lround(float(target) / 3.4f)), 2, std::min(8, maxC));
			static const float kW[] = {0.30f, 0.45f, 0.70f, 1.0f, 1.5f, 2.3f, 3.4f, 5.0f};
			std::array<float, 8> w{};
			for (int i = 0; i < C; ++i) { w[size_t(i)] = kW[r.below(8)]; }
			const int bigI = r.below(C), ribbonI = (bigI + 1 + r.below(std::max(1, C - 1))) % C;
			w[size_t(bigI)] = r.range(3.2f, 5.f);                 // at least one large region of recognisable video
			w[size_t(ribbonI)] = r.range(0.26f, 0.42f);           // and one extreme ribbon
			std::array<float, 8> px{}; float fixedSum = 0, freeW = 0;
			for (int pass = 0; pass < 4; ++pass) {
				fixedSum = 0; freeW = 0;
				for (int i = 0; i < C; ++i) { if (px[size_t(i)] > 0) fixedSum += px[size_t(i)]; else freeW += w[size_t(i)]; }
				for (int i = 0; i < C; ++i) if (px[size_t(i)] <= 0) { const float v = freeW > 0 ? (LA - fixedSum) * w[size_t(i)] / freeW : LA / C; if (v < kMinCell + 4.f) px[size_t(i)] = kMinCell + 4.f; }
			}
			fixedSum = 0; freeW = 0;
			for (int i = 0; i < C; ++i) { if (px[size_t(i)] > 0) fixedSum += px[size_t(i)]; else freeW += w[size_t(i)]; }
			for (int i = 0; i < C; ++i) if (px[size_t(i)] <= 0) px[size_t(i)] = freeW > 0 ? (LA - fixedSum) * w[size_t(i)] / freeW : LA / C;
			// cells per channel
			std::array<int, 8> m{}; for (int i = 0; i < C; ++i) m[size_t(i)] = 1;
			const int perMax = std::max(1, int(LB / (kMinCell + 6.f)));
			for (int extra = target - C; extra > 0; --extra) {
				float tot = 0; for (int i = 0; i < C; ++i) if (m[size_t(i)] < std::min(perMax, 6)) tot += px[size_t(i)] + 120.f;
				if (tot <= 0) break;
				float pick = r.uniform() * tot; for (int i = 0; i < C; ++i) { if (m[size_t(i)] >= std::min(perMax, 6)) continue; pick -= px[size_t(i)] + 120.f; if (pick <= 0) { ++m[size_t(i)]; break; } }
			}
			int cur = 0; std::array<int, 8> chan{};
			for (int i = 0; i < C - 1; ++i) {
				const float rem = extentOf(tb.rr[size_t(cur)], A);
				const int ia = tbSplit(tb, cur, A, px[size_t(i)] / rem);
				chan[size_t(i)] = ia; cur = ia + 1;
			}
			chan[size_t(C - 1)] = cur; vascW_ = px; vascC_ = C;
			for (int i = 0; i < C; ++i) {
				int node = chan[size_t(i)];
				const int mi = m[size_t(i)]; if (mi <= 1) continue;
				static const float kH[] = {0.45f, 0.8f, 1.2f, 1.9f, 3.0f};
				std::array<float, 8> h{}; float hs = 0; for (int j = 0; j < mi; ++j) { h[size_t(j)] = kH[r.below(5)]; hs += h[size_t(j)]; }
				float ext = LB; float remW = hs;
				for (int j = 0; j < mi - 1; ++j) {
					const float want = ext * h[size_t(j)] / std::max(1e-3f, remW);
					const float rem = extentOf(tb.rr[size_t(node)], B);
					const int ia = tbSplit(tb, node, B, want / rem);
					nodes_[size_t(node)].base = want;
					ext -= want; remW -= h[size_t(j)]; node = ia + 1;
				}
				nodes_[size_t(node)].base = ext;
			}
			nextId_ = tb.nid;
			finishTree();
			if (feasible() && leafCount_ >= 3) { builtTarget_ = target; builtKind_ = 1; return true; }
		}
		return false;
	}

	// Tectonic Strain tree: 3-5 large plates (high-level branches), each a small treemap of territories.
	bool buildTectonic(uint64_t seed, int target) {
		for (int attempt = 0; attempt < 20; ++attempt) {
			Rng r(seed * 197ULL + uint64_t(target) * 29ULL + uint64_t(attempt) * 6271ULL);
			TreeBuild tb; tbReset(tb);
			int P = std::clamp(3 + (target >= 14 ? 1 : 0) + (target >= 24 ? 1 : 0), 2, 5);
			P = std::max(2, std::min(P, target / 2));
			struct PlateRef { int node; Rect rect; };
			std::array<PlateRef, 5> plates{}; int pn = 0;
			// plate layout: hierarchical splits of the canvas; the split nodes are the plate interfaces
			struct Job { int node; int count; };
			std::array<Job, 8> stack{}; int sp = 0; stack[size_t(sp++)] = {0, P};
			while (sp > 0) {
				const Job j = stack[size_t(--sp)];
				if (j.count == 1) { plates[size_t(pn++)] = {j.node, tb.rr[size_t(j.node)]}; continue; }
				const Rect q = tb.rr[size_t(j.node)];
				const int axis = (q.w >= q.h * 1.05f) ? (r.uniform() < 0.85f ? 0 : 1) : (r.uniform() < 0.85f ? 1 : 0);
				const int c1 = std::clamp(j.count / 2 + (j.count % 2 ? r.below(2) : 0), 1, j.count - 1);
				const float ratio = std::clamp(float(c1) / float(j.count) + r.range(-0.07f, 0.07f), 0.30f, 0.70f);
				const int ia = tbSplit(tb, j.node, axis, ratio);
				nodes_[size_t(j.node)].plateEdge = true;
				stack[size_t(sp++)] = {ia + 1, j.count - c1}; stack[size_t(sp++)] = {ia, c1};
			}
			// territories per plate (proportional to area, at least 2)
			std::array<int, 5> cnt{}; float totalA = 0; for (int i = 0; i < pn; ++i) totalA += plates[size_t(i)].rect.area();
			int assigned = 0; for (int i = 0; i < pn; ++i) { cnt[size_t(i)] = std::max(2, int(std::lround(float(target) * plates[size_t(i)].rect.area() / totalA))); assigned += cnt[size_t(i)]; }
			while (assigned > target) { int k = 0; for (int i = 1; i < pn; ++i) if (cnt[size_t(i)] > cnt[size_t(k)]) k = i; if (cnt[size_t(k)] <= 2) break; --cnt[size_t(k)]; --assigned; }
			while (assigned < target) { int k = 0; for (int i = 1; i < pn; ++i) if (plates[size_t(i)].rect.area() / float(cnt[size_t(i)]) > plates[size_t(k)].rect.area() / float(cnt[size_t(k)])) k = i; ++cnt[size_t(k)]; ++assigned; }
			for (int i = 0; i < pn; ++i) {
				std::array<Job, 40> st{}; int s2 = 0; st[size_t(s2++)] = {plates[size_t(i)].node, cnt[size_t(i)]};
				while (s2 > 0) {
					const Job j = st[size_t(--s2)];
					nodes_[size_t(j.node)].plate = i;
					if (j.count <= 1) continue;
					const Rect q = tb.rr[size_t(j.node)];
					const bool canX = q.w >= 2.f * kMinCell + 2.f, canY = q.h >= 2.f * kMinCell + 2.f;
					if (!canX && !canY) continue;
					int axis = (q.w >= q.h * 1.1f) ? 0 : (q.h >= q.w * 1.1f) ? 1 : r.below(2);
					if (r.uniform() < 0.15f) axis = 1 - axis;
					if (axis == 0 && !canX) axis = 1; if (axis == 1 && !canY) axis = 0;
					const int c1 = std::clamp(int(std::lround(float(j.count) * r.range(0.35f, 0.65f))), 1, j.count - 1);
					const int ia = tbSplit(tb, j.node, axis, float(c1) / float(j.count) + r.range(-0.08f, 0.08f));
					if (s2 + 2 <= int(st.size())) { st[size_t(s2++)] = {ia + 1, j.count - c1}; st[size_t(s2++)] = {ia, c1}; }
				}
			}
			nextId_ = tb.nid;
			finishTree();
			if (feasible() && leafCount_ >= 4) { builtTarget_ = target; builtKind_ = 2; plateCount_ = pn; return true; }
		}
		return false;
	}

	// ---- Vascular Flow ----------------------------------------------------------------------------------------------------------
	void beginVascular() {
		vascStage_ = 0; vascT_ = 0; vascDur_ = rng_.range(2.8f, 3.8f);
		vascOmega_ = rng_.range(0.50f, 0.72f); vascOmega2_ = rng_.range(0.40f, 0.62f);
		vascKA_ = rng_.range(1.0f, 1.6f); vascKB_ = rng_.range(1.0f, 1.8f);
		vascAmp_ = rng_.range(0.52f, 0.68f);
		enter(Phase::Vascular, 600.f);
	}
	void vascularStep(float sdt) {
		vascT_ += sdt;
		const bool force = urgent_ || seedPending_ || leafCount_ > leafCap(tier_);
		if (force && vascStage_ < 2) { vascStage_ = 2; vascT_ = 0; vascDur_ = 1.6f; vascFrom_ = vascEnv_; }
		switch (vascStage_) {
			case 0: vascEnv_ = smoother(vascT_ / vascDur_); if (vascT_ >= vascDur_) { vascStage_ = 1; vascT_ = 0; vascDur_ = rng_.range(15.f, 24.f); } break;
			case 1: vascEnv_ = 1.f; if (vascT_ >= vascDur_) { vascStage_ = 2; vascT_ = 0; vascDur_ = rng_.range(3.f, 4.f); vascFrom_ = 1.f; } break;
			default:
				vascEnv_ = vascFrom_ * (1.f - smoother(vascT_ / vascDur_));
				if (vascT_ >= vascDur_) { // relaxed, neutral pose: reconfigure at this deliberate boundary (the picture is unchanged; only the channels change)
					vascEnv_ = 0; vascOrient_ ^= 1; urgent_ = false; seedPending_ = false;
					rebuild();
					beginVascular();
					return;
				}
				break;
		}
		vascPhase_ += sdt * vascOmega_;
		applyVascular();
	}
	void applyVascular() {
		const int A = vascOrient_ ? 1 : 0, B = 1 - A;
		const float LA = A == 0 ? W_ : H_;
		const float minPx = kMinCell + 3.f, e = vascEnv_;
		// spine (channel widths)
		std::array<int, 10> spine{}; int sn = 0;
		for (int n = 0; n >= 0 && !nodes_[size_t(n)].isLeaf() && nodes_[size_t(n)].axis == A && sn < 9; n = nodes_[size_t(n)].child[1]) spine[size_t(sn++)] = n;
		const int C = sn + 1;
		std::array<float, 10> wd{}; float tot = 0;
		auto channelRoot = [&](int i) { return i < sn ? nodes_[size_t(spine[size_t(i)])].child[0] : nodes_[size_t(spine[size_t(sn - 1)])].child[1]; };
		for (int i = 0; i < C; ++i) {
			const float base = vascW_[size_t(i)] > 0 && vascC_ == C ? vascW_[size_t(i)] : LA / float(C);
			wd[size_t(i)] = std::max(minPx, base * (1.f + vascAmp_ * e * std::sin(vascPhase_ - 6.2831853f * vascKA_ * float(i) / float(C))));
			tot += wd[size_t(i)];
		}
		for (int i = 0; i < C; ++i) wd[size_t(i)] *= LA / tot;
		float remain = LA;
		for (int i = 0; i < sn; ++i) { Node& n = nodes_[size_t(spine[size_t(i)])]; n.ratio = std::clamp(wd[size_t(i)] / std::max(1.f, remain), 0.02f, 0.98f); n.animating = false; remain -= wd[size_t(i)]; }
		// channels (cell extents along the channel; the compression travels along each channel)
		const float LB = A == 0 ? H_ : W_;
		for (int i = 0; i < C; ++i) {
			std::array<int, 10> chain{}; int cn = 0;
			for (int n = channelRoot(i); n >= 0 && !nodes_[size_t(n)].isLeaf() && nodes_[size_t(n)].axis == B && cn < 9; n = nodes_[size_t(n)].child[1]) chain[size_t(cn++)] = n;
			if (cn == 0) continue;
			std::array<float, 10> hd{}; float ht = 0;
			for (int j = 0; j <= cn; ++j) {
				const int node = j < cn ? chain[size_t(j)] : nodes_[size_t(chain[size_t(cn - 1)])].child[1];
				const float base = nodes_[size_t(node)].base > 0 ? nodes_[size_t(node)].base : LB / float(cn + 1);
				hd[size_t(j)] = std::max(minPx, base * (1.f + 0.7f * vascAmp_ * e * std::sin(vascPhase_ * 0.85f - 6.2831853f * vascKB_ * float(j) / float(cn + 1) + 1.7f * float(i))));
				ht += hd[size_t(j)];
			}
			for (int j = 0; j <= cn; ++j) hd[size_t(j)] *= LB / ht;
			float rem = LB;
			for (int j = 0; j < cn; ++j) { Node& n = nodes_[size_t(chain[size_t(j)])]; n.ratio = std::clamp(hd[size_t(j)] / std::max(1.f, rem), 0.02f, 0.98f); n.animating = false; rem -= hd[size_t(j)]; }
		}
	}

	// ---- Tectonic Strain --------------------------------------------------------------------------------------------------------
	void beginTectonic() {
		tectT_ = 0; tectLen_ = 0; tectNewCycle();
		enter(Phase::Tectonic, 600.f);
	}
	void tectNewCycle() {
		int cands[8]; int nc = 0;
		for (int i = 0; i < nodeCount_ && nc < 8; ++i) if (nodes_[size_t(i)].used && !nodes_[size_t(i)].isLeaf() && nodes_[size_t(i)].plateEdge) cands[nc++] = i;
		tectIface_ = nc ? cands[(tectCycle_++ + int(seed_ % 7)) % nc] : 0;
		tectSign_ = rng_.below(2) ? 1.f : -1.f;
		tectTa_ = rng_.range(8.f, 12.f); tectTc_ = rng_.range(1.5f, 2.5f); tectTr_ = rng_.range(1.6f, 2.2f); tectTs_ = rng_.range(3.f, 4.f); tectTz_ = rng_.range(1.0f, 2.0f);
		tectLen_ = tectTa_ + tectTc_ + tectTr_ + tectTs_ + tectTz_; tectT_ = 0;
	}
	// c(t): 0 -> 1 (accumulate), 1 (compress), 1 -> -0.30 (release, slip overshoot), -0.30 -> 0 (settle), 0 (rest)
	float tectC(float t) const {
		if (t <= 0) return 0.f;
		if (t < tectTa_) return smoother(t / tectTa_);
		t -= tectTa_; if (t < tectTc_) return 1.f;
		t -= tectTc_; if (t < tectTr_) return 1.f - 1.30f * smoother(t / tectTr_);
		t -= tectTr_; if (t < tectTs_) return -0.30f * (1.f - smoother(t / tectTs_));
		return 0.f;
	}
	const char* tectStageName() const {
		float t = tectT_;
		if (t < tectTa_) return "ACCUMULATE"; t -= tectTa_;
		if (t < tectTc_) return "COMPRESS"; t -= tectTc_;
		if (t < tectTr_) return "RELEASE"; t -= tectTr_;
		if (t < tectTs_) return "SETTLE";
		return "REST";
	}
	void tectonicStep(float sdt) {
		const bool force = urgent_ || seedPending_ || leafCount_ > leafCap(tier_);
		tectT_ += sdt;
		if (tectT_ >= tectLen_) {
			if (force || rebuildPending()) { tectEnv_ = 0; for (int i = 0; i < nodeCount_; ++i) nodes_[size_t(i)].ratio = nodes_[size_t(i)].refRatio; atBoundary(); }
			tectNewCycle();
		}
		applyTectonic();
	}
	void applyTectonic() {
		for (int i = 0; i < nodeCount_; ++i) { Node& n = nodes_[size_t(i)]; if (n.used && !n.isLeaf()) { n.ratio = n.refRatio; n.animating = false; } }
		if (tectIface_ < 0 || tectIface_ >= nodeCount_ || !nodes_[size_t(tectIface_)].used || nodes_[size_t(tectIface_)].isLeaf()) return;
		Node& I = nodes_[size_t(tectIface_)];
		const int ax = I.axis;
		const float linePos = ax == 0 ? I.refRect.x + I.refRatio * I.refRect.w : I.refRect.y + I.refRatio * I.refRect.h;
		const float sigma = 0.24f * (ax == 0 ? W_ : H_);
		const float c0 = tectC(tectT_);
		tectPressure_ = std::clamp(c0, 0.f, 1.f);
		I.ratio = std::clamp(I.refRatio + tectSign_ * 0.085f * c0, 0.12f, 0.88f);
		for (int i = 0; i < nodeCount_; ++i) {
			Node& n = nodes_[size_t(i)];
			if (!n.used || n.isLeaf() || n.plate < 0 || n.axis != ax) continue;
			const float ext = ax == 0 ? n.refRect.w : n.refRect.h;
			const float pos = ax == 0 ? n.refRect.x + n.refRatio * n.refRect.w : n.refRect.y + n.refRatio * n.refRect.h;
			const float d = std::fabs(pos - linePos);
			if (d > 3.f * sigma) continue;
			const float prox = std::exp(-d / sigma);
			const float c = tectC(tectT_ - 1.1f * d / sigma); // staggered local recovery: far boundaries relax later
			const float toward = pos < linePos ? 1.f : -1.f;
			const float shift = 0.15f * (ax == 0 ? W_ : H_) * prox * c * (tectSign_ > 0 ? 1.f : 0.85f);
			n.ratio = std::clamp(n.refRatio + toward * shift / std::max(1.f, ext), 0.08f, 0.92f);
		}
	}

	// ---- mesh modes -------------------------------------------------------------------------------------------------------------
	DeformMesh::Kind meshKindOf(ModeId m) const { return m == ModeId::Membrane ? DeformMesh::Kind::Membrane : m == ModeId::Growth ? DeformMesh::Kind::Growth : DeformMesh::Kind::Lens; }
	void buildMesh() {
		std::array<Rect, kMaxLeaves> refs{}; for (int i = 0; i < leafCount_; ++i) refs[size_t(i)] = leaves_[size_t(i)].ref;
		mesh_.build(refs.data(), leafCount_, W_, H_, meshKindOf(mode_), tier_, seed_ ^ 0xD3F0ULL ^ uint64_t(generation_) * 977ULL);
		mesh_.setFraming(framing_);
		meshGen_ = generation_; meshTier_ = tier_; meshBuiltKind_ = mode_;
	}
	void beginMesh() { meshRelax_ = false; if (!mesh_.built() || meshBuiltKind_ != mode_ || meshGen_ != generation_ || meshTier_ != tier_) buildMesh(); enter(Phase::Mesh, 600.f); }
	void meshStep(float sdt) {
		if (!mesh_.built() || meshBuiltKind_ != mode_ || meshGen_ != generation_ || meshTier_ != tier_) buildMesh(); // quality switches rebuild only the sampling
		const bool swap = rebuildPending() && (urgent_ || seedPending_ || leafCount_ > leafCap(tier_) || time_ - lastRebuildAt_ >= 8.f);
		meshRelax_ = swap;
		if (swap && mesh_.relaxed()) { atBoundary(); if (generation_ != meshGen_) buildMesh(); }
		(void)sdt;
	}
	void applyMeshToLeaves() {
		for (int i = 0; i < leafCount_ && i < mesh_.cellCount(); ++i) {
			const DeformMesh::CellProxy p = mesh_.proxy(i);
			leaves_[size_t(i)].dest = {p.cx - p.w * 0.5f, p.cy - p.h * 0.5f, p.w, p.h};
		}
	}
	void applyModeTelemetry() {
		ModeTel& m = tel_.m; m = ModeTel{};
		if (meshOn_) {
			const MeshStats s = meshStats_;
			m.stretch = s.stretch; m.areaStrain = s.areaStrain; m.activity = s.activity; m.curvature = s.curvature; m.balance = s.balance; m.peakExpansion = s.peakExpansion;
			m.sub = mesh_.subPhase();
			if (mode_ == ModeId::Lens) { const LensField f = mesh_.field(0); m.lensX = f.x / W_; m.lensY = f.y / H_; m.lensR = f.rx / W_; m.lensS = f.strength; m.fields = mesh_.fieldCount(); }
			tel_.strain = s.stretch; tel_.expansion = s.areaStrain; tel_.growth = s.activity; tel_.alignment = std::clamp(1.f - s.activity, 0.f, 1.f);
			tel_.visualAlignment = tel_.alignment; tel_.videoCoverage = 1.f; tel_.phaseProgress = mesh_.cycleProgress();
		}
		if (mode_ == ModeId::Vascular) {
			double aMaj = 0, aMin = 0; float mx = 1;
			for (int i = 0; i < leafCount_; ++i) {
				const Rect& r = leaves_[size_t(i)].dest; const float asp = std::max(r.w, 1.f) / std::max(r.h, 1.f);
				const float along = vascOrient_ ? asp : 1.f / asp, across = 1.f / std::max(1e-3f, along);
				if (along >= 2.f) aMaj += double(r.area()); if (across >= 2.f) aMin += double(r.area());
				mx = std::max(mx, std::max(asp, 1.f / asp));
			}
			m.directional = (aMaj + aMin) > 0 ? float(std::fabs(aMaj - aMin) / (aMaj + aMin)) : 0.f;
			m.aspectMax = mx; m.wave = std::fmod(vascPhase_ / 6.2831853f, 1.f); if (m.wave < 0) m.wave += 1.f;
			static const char* nm[] = {"RISE", "RUN", "RELAX"}; m.sub = nm[std::clamp(vascStage_, 0, 2)];
			tel_.phaseProgress = std::clamp(vascT_ / std::max(0.1f, vascDur_), 0.f, 1.f);
			tel_.strain = std::clamp(std::log(mx) / std::log(24.f), 0.f, 1.f); tel_.growth = std::clamp(vascEnv_, 0.f, 1.f);
		}
		if (mode_ == ModeId::Tectonic) {
			m.plates = plateCount_; m.pressure = tectPressure_; m.sub = tectStageName(); m.faultCoverage = 0.f;
			float comp = 0; for (int i = 0; i < leafCount_; ++i) { const Leaf& l = leaves_[size_t(i)]; comp = std::max(comp, 1.f - std::min(l.dest.w / std::max(1.f, l.ref.w), l.dest.h / std::max(1.f, l.ref.h))); }
			m.interfaceCompression = std::clamp(comp / 0.5f, 0.f, 1.f);
			tel_.phaseProgress = std::clamp(tectT_ / std::max(0.1f, tectLen_), 0.f, 1.f); tel_.growth = std::max(tel_.growth, tectPressure_ * 0.5f);
		}
	}

	// ---- source assignment: Spatial Dislocation -------------------------------------------------------------------------------
	static Rect lerpRect(const Rect& a, const Rect& b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t}; }
	static float centerDist(const Rect& a, const Rect& b) { return std::hypot((a.x + a.w * 0.5f) - (b.x + b.w * 0.5f), (a.y + a.h * 0.5f) - (b.y + b.h * 0.5f)); }
	static bool nearRect(const Rect& a, const Rect& b, float e) { return std::fabs(a.x - b.x) < e && std::fabs(a.y - b.y) < e && std::fabs(a.w - b.w) < e && std::fabs(a.h - b.h) < e; }
	int fadeCount() const { int c = 0; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].fading) ++c; return c; }
	int customCount() const { int c = 0; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].srcCustom) ++c; return c; }
	bool sourcesBusy() const { for (int i = 0; i < leafCount_; ++i) if (leaves_[i].srcMoving || leaves_[i].fading) return true; return false; }

	void resetSources() {
		for (auto& l : leaves_) { l.srcCustom = l.srcMoving = l.fading = false; l.mix = 0; l.srcT = 0; }
		computeUV();
	}
	// Ease (or, for far jumps, briefly cross-fade in place) a leaf's source rectangle to `to` (canvas space; always inside the canvas).
	void assignSrc(int li, const Rect& to, float dur, float delay) {
		Leaf& l = leaves_[li];
		if (!l.srcCustom) { l.src = l.ref; l.srcCustom = true; }
		if (l.fading) { l.src = l.srcB; l.fading = false; l.mix = 0; }
		const float diag = std::hypot(W_, H_);
		const bool far = centerDist(l.src, to) / diag > 0.30f;
		l.srcT = 0; l.srcDelay = std::max(0.f, delay);
		if (far && fadeCount() < maxFadeLeaves(tier_)) {
			l.fading = true; l.srcMoving = false; l.srcB = to; l.mix = 0; l.srcDur = std::clamp(dur * 0.5f, 0.7f, 1.4f);
		} else {
			l.srcFrom = l.src; l.srcTo = to; l.srcMoving = true; l.srcDur = std::max(0.3f, dur);
		}
	}
	void stepSources(float sdt) {
		for (int i = 0; i < leafCount_; ++i) {
			Leaf& l = leaves_[i];
			if (!l.srcCustom || !(l.srcMoving || l.fading)) continue;
			l.srcT += sdt;
			const float u = (l.srcT - l.srcDelay) / l.srcDur;
			if (l.fading) {
				l.mix = u <= 0 ? 0.f : smooth(u);
				if (u >= 1.f) { l.src = l.srcB; l.fading = false; l.mix = 0; if (nearRect(l.src, l.ref, 0.5f)) l.srcCustom = false; }
			} else {
				if (u > 0) l.src = lerpRect(l.srcFrom, l.srcTo, smoother(u));
				if (u >= 1.f) { l.src = l.srcTo; l.srcMoving = false; if (nearRect(l.src, l.ref, 0.5f)) l.srcCustom = false; }
			}
		}
	}
	void returnSources(bool fast, bool onlyHalf = false) {
		for (int i = 0; i < leafCount_; ++i) {
			if (!leaves_[i].srcCustom) continue;
			if (onlyHalf && rng_.uniform() < 0.5f) continue;
			assignSrc(i, leaves_[i].ref, fast ? rng_.range(1.0f, 1.6f) : rng_.range(2.2f, 3.2f), fast ? rng_.range(0.f, 0.3f) : rng_.range(0.f, 1.1f));
		}
	}
	void retargetAllToRef(bool fast) {
		for (int i = 0; i < nodeCount_; ++i) {
			Node& n = nodes_[i]; n.driftActive = false;
			if (!n.used || n.isLeaf() || n.merging) continue;
			if (std::fabs(n.ratio - n.refRatio) < 1e-5f && !n.animating) { n.ratio = n.refRatio; continue; }
			retarget(n, n.refRatio, fast ? rng_.range(1.0f, 1.6f) : rng_.range(2.2f, 3.2f), fast ? rng_.range(0.f, 0.3f) : rng_.range(0.f, 1.1f));
		}
	}

	// Treatments for a destination cell's source: 0 crop (stretched), 1 narrow band, 2 translated crop.
	Rect makeSource(const Leaf& l, int kind) {
		Rect r;
		if (kind == 0) { r.w = W_ * rng_.range(0.20f, 0.55f); r.h = H_ * rng_.range(0.20f, 0.55f); r.x = rng_.range(0.f, W_ - r.w); r.y = rng_.range(0.f, H_ - r.h); }
		else if (kind == 1) {
			if (rng_.below(2)) { r.h = H_ * rng_.range(0.07f, 0.14f); r.w = W_ * rng_.range(0.40f, 0.90f); }
			else { r.w = W_ * rng_.range(0.05f, 0.10f); r.h = H_ * rng_.range(0.45f, 0.90f); }
			r.x = rng_.range(0.f, W_ - r.w); r.y = rng_.range(0.f, H_ - r.h);
		} else {
			r.w = std::min(l.ref.w, W_); r.h = std::min(l.ref.h, H_);
			const float ang = rng_.range(0.f, 6.2831853f), mag = std::hypot(W_, H_) * rng_.range(0.15f, 0.45f);
			r.x = std::clamp(l.ref.x + std::cos(ang) * mag, 0.f, W_ - r.w); r.y = std::clamp(l.ref.y + std::sin(ang) * mag, 0.f, H_ - r.h);
		}
		if (centerDist(r, l.ref) / std::hypot(W_, H_) < 0.06f) { r.x = std::clamp(W_ - r.w - r.x, 0.f, W_ - r.w); r.y = std::clamp(H_ - r.h - r.y, 0.f, H_ - r.h); }
		return r;
	}

	void enableDestDrift() {
		std::array<int, kMaxInternal> idx{}; int k = 0;
		for (int i = 0; i < nodeCount_; ++i) { nodes_[i].driftActive = false; if (nodes_[i].used && !nodes_[i].isLeaf() && k < kMaxInternal) idx[k++] = i; }
		for (int i = k - 1; i > 0; --i) std::swap(idx[i], idx[rng_.below(i + 1)]);
		const int count = k > 0 ? std::max(1, int(std::lround(0.3f * float(k)))) : 0; // ~30% of boundaries wander
		for (int i = 0; i < std::min(count, k); ++i) nodes_[idx[i]].driftActive = true;
	}
	void beginRegister() {
		for (int i = 0; i < nodeCount_; ++i) if (nodes_[i].used && !nodes_[i].isLeaf()) { nodes_[i].driftActive = false; }
		enter(Phase::Register, rng_.range(1.5f, 3.f));
	}
	void beginDislocate() {
		const int cycleNo = dislocCycle_++;
		const bool excursion = (cycleNo % 4) == 3;
		const float target = excursion ? rng_.range(0.50f, 0.62f) : rng_.range(0.20f, 0.40f);
		int largest = 0;
		for (int i = 1; i < leafCount_; ++i) if (leaves_[i].ref.area() > leaves_[largest].ref.area()) largest = i;
		std::array<std::pair<float, int>, kMaxLeaves> order{};
		for (int i = 0; i < leafCount_; ++i) { const float wgt = std::max(0.01f, std::pow(leaves_[i].ref.area() / (W_ * H_), 0.7f)); order[i] = {std::pow(std::max(1e-4f, rng_.uniform()), 1.f / wgt), i}; }
		std::sort(order.begin(), order.begin() + leafCount_, [](const auto& a, const auto& b) { return a.first > b.first; });
		std::array<bool, kMaxLeaves> used{};
		const int maxN = std::min(maxRemapLeaves(tier_), excursion ? leafCount_ : leafCount_ - 1);
		float acc = 0; int n = 0;
		const auto stagger = [&]() { return rng_.range(0.f, 1.2f); };
		for (int k = 0; k < leafCount_ && n < maxN && acc < target; ++k) {
			const int i = order[k].second;
			if (used[i] || (i == largest && !excursion)) continue;
			const float r = rng_.uniform();
			int kind = r < 0.30f ? 0 : r < 0.55f ? 1 : r < 0.85f ? 2 : 3; // 3 = exchange
			int partner = -1;
			if (kind == 3 && n + 2 <= maxN) for (int j = k + 1; j < leafCount_; ++j) { const int c = order[j].second; if (!used[c] && (c != largest || excursion)) { partner = c; break; } }
			if (kind == 3 && partner < 0) kind = 2;
			const float dur = rng_.range(1.8f, 3.4f), delay = stagger();
			if (kind == 3) {
				const Rect ra = leaves_[i].ref, rb = leaves_[partner].ref;
				assignSrc(i, rb, dur, delay); assignSrc(partner, ra, dur, delay);
				used[partner] = true; acc += leaves_[partner].dest.area() / (W_ * H_); n += 2;
			} else { assignSrc(i, makeSource(leaves_[i], kind), dur, delay); ++n; }
			used[i] = true; acc += leaves_[i].dest.area() / (W_ * H_);
		}
		if (n == 0 && leafCount_ > 1) { const int i = largest == 0 ? 1 : 0; assignSrc(i, makeSource(leaves_[i], 2), rng_.range(1.8f, 3.f), 0.f); }
		enableDestDrift();
		ambientClk_ = rng_.range(0.5f, 1.5f);
		enter(Phase::Dislocate, rng_.range(4.f, 7.f));
	}
	void beginRemap(bool secondHalf) {
		if (secondHalf) enableDestDrift();
		remapClock_ = rng_.range(2.5f, 5.f);
		enter(Phase::Remap, secondHalf ? rng_.range(5.f, 10.f) : rng_.range(8.f, 22.f));
	}
	void remapStep(float sdt) {
		// tier downgrade: hand surplus remapped cells back to their own mapping
		if (customCount() > maxRemapLeaves(tier_)) {
			for (int i = 0; i < leafCount_; ++i) if (leaves_[i].srcCustom && !leaves_[i].srcMoving && !leaves_[i].fading) { assignSrc(i, leaves_[i].ref, 1.6f, 0.f); break; }
		}
		remapClock_ -= sdt;
		if (remapClock_ > 0) return;
		remapClock_ = rng_.range(2.5f, 5.f);
		std::array<int, kMaxLeaves> idle{}; int n = 0;
		for (int i = 0; i < leafCount_; ++i) if (leaves_[i].srcCustom && !leaves_[i].srcMoving && !leaves_[i].fading) idle[n++] = i;
		for (int i = n - 1; i > 0; --i) std::swap(idle[i], idle[rng_.below(i + 1)]);
		const int count = std::min(n, 1 + rng_.below(2));
		for (int k = 0; k < count; ++k) assignSrc(idle[k], makeSource(leaves_[idle[k]], rng_.below(3)), rng_.range(2.0f, 3.6f), rng_.range(0.f, 0.6f));
	}
	void beginReconstruct(bool partial, bool fast) {
		retargetAllToRef(fast);
		returnSources(fast, partial);
		reconPartial_ = partial;
		enter(Phase::Reconstruct, fast ? 3.f : 7.f);
	}

		// ---- Chromatic Mutation: localized canonical-effect mutations under hard budgets ---------------------------------------------
	void mutationTotals(double& area, int& cells, int& mask) const {
		area = 0; cells = 0; mask = 0;
		for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0) { area += double(leaves_[i].dest.area()); ++cells; mask |= 1 << leaves_[i].mutSlot; }
	}
	double reservedArea() const { double r = 0; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0) r += double(std::max(leaves_[i].mutReserve, leaves_[i].dest.area())); return r; }
	static int popcount2(int m) { return (m & 1) + ((m >> 1) & 1); }
	bool admitMutation(int li, int slot, float emerge, float hold) {
		if (li < 0 || li >= leafCount_ || slot < 0 || slot > 1) return false;
		Leaf& l = leaves_[li];
		if (l.mutSlot >= 0 || l.mutState != MutState::Dormant) return false;
		double area; int cells, mask; mutationTotals(area, cells, mask);
		if (cells + 1 > mutationCellCap(tier_)) return false;
		if (popcount2(mask | (1 << slot)) > mutationEffectCap(tier_)) return false;
		if (!budgetAllows(reservedArea(), double(l.dest.area()) * double(kMutationAdmitMargin), double(W_) * double(H_))) return false; // predictive reservation
		if (!(mask & (1 << slot))) ++slotEpoch_[size_t(slot)];
		l.mutSlot = slot; l.mutState = MutState::Emerging; l.mutT = 0; l.mutDur = std::max(0.3f, emerge); l.mutHold = std::max(0.5f, hold);
		l.mutReserve = l.dest.area() * kMutationAdmitMargin; l.mut = 0; l.mutFrom = 1; l.mutOrder = ++mutCounter_; l.mutProp = false; l.desatTarget = 0;
		return true;
	}
	static void startReceding(Leaf& l, float dur) { if (l.mutState == MutState::Receding) return; l.mutFrom = l.mut; l.mutState = MutState::Receding; l.mutT = 0; l.mutDur = std::max(0.2f, dur); }
	void hardDrop(Leaf& l) { l.mut = 0; l.mutSlot = -1; l.mutState = MutState::Recovery; l.mutT = 0; l.mutDur = 2.f; l.mutFrom = 0; ++hardDrops_; }
	static bool adjacent(const Rect& a, const Rect& b) {
		const float tol = 2.f;
		const float ox = std::min(a.right(), b.right()) - std::max(a.x, b.x), oy = std::min(a.bottom(), b.bottom()) - std::max(a.y, b.y);
		if (std::fabs(a.right() - b.x) < tol || std::fabs(b.right() - a.x) < tol) return oy > 24.f;
		if (std::fabs(a.bottom() - b.y) < tol || std::fabs(b.bottom() - a.y) < tol) return ox > 24.f;
		return false;
	}
	void startEvent() {
		if (!mutationEnabled_) return;
		std::array<int, kMaxLeaves> cand{}; int n = 0;
		for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutState == MutState::Dormant && leaves_[i].mutSlot < 0) cand[n++] = i;
		if (n == 0) return;
		for (int i = n - 1; i > 0; --i) std::swap(cand[i], cand[rng_.below(i + 1)]);
		double area; int cells, mask; mutationTotals(area, cells, mask);
		const int distinct = popcount2(mask);
		for (int k = 0; k < std::min(n, 6); ++k) {
			int slot;
			if (distinct == 0) slot = rng_.below(2); // first mutation in an idle scene
			else if (distinct < mutationEffectCap(tier_) && rng_.uniform() < 0.5f) slot = (mask & 1) ? 1 : 0;
			else slot = (mask == 2) ? 1 : (mask == 1 ? 0 : rng_.below(2));
			if (admitMutation(cand[k], slot, rng_.range(0.8f, 2.0f), rng_.range(4.f, 12.f))) return;
		}
	}
	void propagateFrom(int li) {
		const int slot = leaves_[li].mutSlot; if (slot < 0) return;
		std::array<int, kMaxLeaves> nb{}; int n = 0;
		for (int j = 0; j < leafCount_; ++j) if (j != li && leaves_[j].mutState == MutState::Dormant && leaves_[j].mutSlot < 0 && adjacent(leaves_[li].dest, leaves_[j].dest)) nb[n++] = j;
		if (n == 0) return;
		admitMutation(nb[rng_.below(n)], slot, rng_.range(0.8f, 2.0f), rng_.range(4.f, 9.f));
	}
	void stepMutations(float sdt) {
		const bool active = mode_ == ModeId::Mutation;
		for (int i = 0; i < leafCount_; ++i) {
			Leaf& l = leaves_[i];
			if (!active) l.desatTarget = 0;
			if (l.desat != l.desatTarget) l.desat += std::clamp(l.desatTarget - l.desat, -sdt * 0.35f, sdt * 0.35f);
			switch (l.mutState) {
				case MutState::Dormant: break;
				case MutState::Emerging:
					l.mutT += sdt; l.mut = smooth(l.mutT / l.mutDur);
					if (!active) startReceding(l, 0.4f);
					else if (l.mutT >= l.mutDur) { l.mutState = MutState::Expressed; l.mutT = 0; l.mut = 1.f; }
					break;
				case MutState::Expressed:
					l.mutT += sdt;
					if (!l.mutProp && l.mutT >= 0.25f * l.mutHold) { l.mutProp = true; if (active && rng_.uniform() < 0.45f) propagateFrom(i); }
					if (l.mutT >= l.mutHold || !active) startReceding(l, active ? rng_.range(0.8f, 2.0f) : 0.4f);
					break;
				case MutState::Receding:
					l.mutT += sdt; l.mut = l.mutFrom * (1.f - smooth(l.mutT / l.mutDur));
					if (l.mutT >= l.mutDur) { l.mut = 0; l.mutSlot = -1; l.mutState = MutState::Recovery; l.mutT = 0; l.mutDur = rng_.range(2.f, 6.f); }
					break;
				case MutState::Recovery:
					l.mutT += sdt; if (l.mutT >= l.mutDur) l.mutState = MutState::Dormant;
					break;
			}
		}
		if (!active) return;
		mutClock_ -= sdt;
		if (mutClock_ <= 0) { mutClock_ = rng_.range(1.5f, 5.f); startEvent(); }
		desatClock_ -= sdt;
		if (desatClock_ <= 0) {
			desatClock_ = rng_.range(3.f, 8.f);
			int on = 0; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].desatTarget > 0.f) ++on;
			Leaf& l = leaves_[rng_.below(leafCount_)];
			if (l.desatTarget > 0.f) { if (rng_.uniform() < 0.6f) l.desatTarget = 0; }
			else if (on < desatCellCap(tier_) && l.mutSlot < 0) l.desatTarget = rng_.range(0.7f, 1.f);
		}
	}
	// Run after layout every frame. Deterministic deactivation: newest mutation first. The soft guard retreats before the limit; the
	// hard loop guarantees the budget even if geometry moved faster than the reservation anticipated (counted in hardDrops).
	void enforceMutationBudget() {
		const double A = double(W_) * double(H_);
		for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0) leaves_[i].mutReserve = std::max(leaves_[i].mutReserve, leaves_[i].dest.area());
		double area; int cells, mask; mutationTotals(area, cells, mask);
		double settled = 0; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0 && leaves_[i].mutState != MutState::Receding) settled += double(leaves_[i].dest.area());
		if (settled > double(kMutationSoftGuard) * A) {
			int newest = -1; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0 && leaves_[i].mutState != MutState::Receding && (newest < 0 || leaves_[i].mutOrder > leaves_[newest].mutOrder)) newest = i;
			if (newest >= 0) startReceding(leaves_[newest], 0.5f);
		}
		while (area > double(kMutationAreaLimit) * A + 1e-6 || cells > mutationCellCap(tier_) || popcount2(mask) > mutationEffectCap(tier_)) {
			int newest = -1; for (int i = 0; i < leafCount_; ++i) if (leaves_[i].mutSlot >= 0 && (newest < 0 || leaves_[i].mutOrder > leaves_[newest].mutOrder)) newest = i;
			if (newest < 0) break;
			hardDrop(leaves_[newest]);
			mutationTotals(area, cells, mask);
		}
		tel_.mutatedArea = float(area / A); tel_.affectedCells = cells; tel_.activeEffects = popcount2(mask); tel_.hardDrops = hardDrops_;
		MutState best = MutState::Dormant; int bestRank = -1;
		for (int i = 0; i < leafCount_; ++i) { const MutState m = leaves_[i].mutState; const int r = m == MutState::Expressed ? 4 : m == MutState::Emerging ? 3 : m == MutState::Receding ? 2 : m == MutState::Recovery ? 1 : 0; if (r > bestRank) { bestRank = r; best = m; } }
		tel_.mutState = best;
	}

	// ---- Specimen Archive panels ----------------------------------------------------------------------------------
	void planPanels() {
		for (int i = 0; i < leafCount_; ++i) { leaves_[i].panel = PanelKind::None; leaves_[i].widgetRank = -1; leaves_[i].culled = false; leaves_[i].level = 0; }
		if (mode_ != ModeId::Archive) return;
		std::array<int, kMaxLeaves> order{};
		for (int i = 0; i < leafCount_; ++i) order[i] = i;
		std::sort(order.begin(), order.begin() + leafCount_, [&](int a, int b) { return leaves_[a].ref.area() > leaves_[b].ref.area(); });
		Rng r(seed_ ^ 0xBEEFULL ^ uint64_t(generation_) * 977ULL ^ uint64_t(planCounter_) * 7919ULL);
		// the two largest leaves are live-video anchors, never panels
		std::array<int, kMaxLeaves> cand{}; int nc = 0;
		for (int k = 2; k < leafCount_; ++k) cand[nc++] = order[k];
		if (nc == 0) return;
		// Re-planned at every reconstruction: candidates are shuffled (seeded by the plan counter) so the panel cells, widget
		// types and colours rotate instead of always landing in the same sections.
		const float budget = 0.30f * W_ * H_;
		float used = 0; int widgets = 0;
		for (int k = nc - 1; k > 0; --k) std::swap(cand[k], cand[r.below(k + 1)]);
		PanelKind kinds[4] = {PanelKind::Allocation, PanelKind::Strain, PanelKind::Readout, PanelKind::Growth};
		for (int k = 3; k > 0; --k) std::swap(kinds[k], kinds[r.below(k + 1)]);
		for (int k = 0; k < nc && widgets < 3; ++k) {
			Leaf& l = leaves_[cand[k]];
			if (std::min(l.ref.w, l.ref.h) < 84.f || l.ref.area() < 9000.f || used + l.ref.area() > budget) continue;
			l.panel = kinds[widgets]; l.widgetRank = widgets++; l.paletteToken = 3; used += l.ref.area();
		}
		int solids = 0;
		for (int k = 0; k < nc && solids < 4; ++k) {
			Leaf& l = leaves_[cand[k]];
			if (l.panel != PanelKind::None || l.ref.area() < 2500.f || used + l.ref.area() > budget) continue;
			l.panel = PanelKind::Solid; l.paletteToken = 1 + r.below(2); used += l.ref.area(); ++solids;
		}
	}

	static int levelFor(PanelKind k, float minDim, int prev) {
		// hysteretic: rise above `up`, fall only below 0.85*up
		const float up3 = k == PanelKind::Solid ? 1e9f : 120.f, up2 = k == PanelKind::Solid ? 1e9f : 62.f, up1 = 20.f;
		const auto passes = [&](int lvl, float up) { return prev >= lvl ? minDim >= up * 0.85f : minDim >= up; };
		if (passes(3, up3)) return 3;
		if (passes(2, up2)) return 2;
		if (passes(1, up1)) return 1;
		return 0;
	}

	void updatePanels(float dt) {
		if (mode_ != ModeId::Archive) { panelAlpha_ = std::max(0.f, panelAlpha_ - dt * 2.f); if (panelAlpha_ <= 0.f) for (int i = 0; i < leafCount_; ++i) leaves_[i].level = 0; }
		else {
			// reconstruction: panel content fades out over its live video while the pose returns / rests, back in before drifting
			const bool reveal = (phase_ == Phase::Return && phaseT_ > 0.45f * phaseDur_) || (phase_ == Phase::Hold && phaseT_ < phaseDur_ - 0.9f);
			const float target = reveal ? 0.f : 1.f;
			panelAlpha_ += std::clamp(target - panelAlpha_, -dt * 1.4f, dt * 1.4f);
			const int cap = contentLevelCap(tier_);
			for (int i = 0; i < leafCount_; ++i) {
				Leaf& l = leaves_[i];
				if (l.panel == PanelKind::None || l.culled) { l.level = 0; continue; }
				int lvl = levelFor(l.panel, std::min(l.dest.w, l.dest.h), l.level);
				if (l.panel >= PanelKind::Allocation && !widgetVisible(l)) lvl = std::min(lvl, 1); // widgets beyond the tier budget degrade to a quiet block
				l.level = std::min(lvl, cap);
			}
			// coverage bound from ACTUAL destination area: cull the largest panels until panels hold <= 35% (re-admit below 30%)
			float share = 0;
			for (int i = 0; i < leafCount_; ++i) if (leaves_[i].panel != PanelKind::None && !leaves_[i].culled) share += leaves_[i].dest.area();
			share /= (W_ * H_);
			while (share > 0.35f) {
				int big = -1; float ba = 0;
				for (int i = 0; i < leafCount_; ++i) { const Leaf& l = leaves_[i]; if (l.panel != PanelKind::None && !l.culled && l.dest.area() > ba) { ba = l.dest.area(); big = i; } }
				if (big < 0) break;
				leaves_[big].culled = true; leaves_[big].level = 0; share -= ba / (W_ * H_);
			}
			for (int i = 0; i < leafCount_; ++i) { Leaf& l = leaves_[i]; if (l.panel != PanelKind::None && l.culled && share + l.dest.area() / (W_ * H_) < 0.30f) { l.culled = false; share += l.dest.area() / (W_ * H_); } }
		}
	}

	// ---- telemetry (geometry only; no image analysis) -------------------------------------------------------------
	void computeMetrics(float dt) {
		const float A = W_ * H_;
		const float ln4 = std::log(4.f);
		float dom = 0, strain = 0, expn = 0, growthSum = 0, dev = 0, cover = 0, disp = 0, reg = 0; int widgets = 0, dis = 0;
		const float diag = std::hypot(W_, H_);
		for (int i = 0; i < leafCount_; ++i) {
			Leaf& l = leaves_[i];
			const float a = l.dest.area() / A;
			dom = std::max(dom, a);
			const float srcAspect = sourceAspect(l.anchored), dstAspect = std::max(1e-3f, l.dest.w) / std::max(1e-3f, l.dest.h);
			strain += a * std::min(1.f, std::fabs(std::log(dstAspect / srcAspect)) / ln4);
			expn += a * std::min(1.f, std::fabs(std::log(std::max(1e-3f, l.dest.area()) / std::max(1e-3f, l.ref.area()))) / ln4);
			growthSum += std::fabs(a - l.prevAreaFrac); l.prevAreaFrac = a;
			const float du = std::max(std::fabs(l.effective.u0 - l.registered.u0), std::fabs(l.effective.u1 - l.registered.u1)) / std::max(1e-4f, framing_.x1 - framing_.x0);
			const float dv = std::max(std::fabs(l.effective.v0 - l.registered.v0), std::fabs(l.effective.v1 - l.registered.v1)) / std::max(1e-4f, framing_.y1 - framing_.y0);
			const float mdev = std::max(du, dv);
			dev += a * std::min(1.f, mdev / 0.25f);
			if (!l.fading && mdev < 0.01f) reg += a; // exact registration tolerance: 1% of the framing window
			{
				const Rect sr = srcOf(l); float sx = sr.x + sr.w * 0.5f, sy = sr.y + sr.h * 0.5f;
				if (l.fading) { sx += (l.srcB.x + l.srcB.w * 0.5f - sx) * l.mix; sy += (l.srcB.y + l.srcB.h * 0.5f - sy) * l.mix; }
				disp += a * std::hypot(sx - (l.dest.x + l.dest.w * 0.5f), sy - (l.dest.y + l.dest.h * 0.5f)) / diag;
			}
			if (l.srcCustom) ++dis;
			if (l.panel != PanelKind::None && l.level >= 1) cover += a;
			if (l.panel >= PanelKind::Allocation && l.level >= 1) ++widgets;
		}
		const float rate = (skipGrowth_ || dt <= 1e-5f) ? 0.f : growthSum / dt; // fraction of canvas reallocated per second
		skipGrowth_ = false;
		const float g = std::clamp(rate / 0.35f, 0.f, 1.f);
		growth_ += (g - growth_) * std::min(1.f, dt * 6.f);
		tel_.leaves = leafCount_; tel_.dominance = dom; tel_.strain = std::clamp(strain, 0.f, 1.f); tel_.expansion = std::clamp(expn, 0.f, 1.f);
		tel_.growth = growth_; tel_.alignment = std::clamp(1.f - dev, 0.f, 1.f);
		tel_.videoCoverage = std::clamp(1.f - cover * panelAlpha_, 0.f, 1.f);
		tel_.visualAlignment = tel_.alignment * tel_.videoCoverage;
		tel_.fragmentation = float(leafCount_) / float(std::max(1, leafCap(tier_)));
		tel_.phase = phase_; tel_.phaseProgress = phase_ == Phase::Flow ? std::fmod(phaseT_ / 60.f, 1.f) : std::clamp(phaseT_ / phaseDur_, 0.f, 1.f);
		tel_.focalId = (focal_ >= 0 && focal_ < leafCount_ && (phase_ == Phase::Expand || phase_ == Phase::Dominate || phase_ == Phase::Release || phase_ == Phase::Select)) ? leaves_[focal_].id : 0;
		tel_.widgetPanels = widgets;
		tel_.displacement = std::clamp(disp, 0.f, 1.f); tel_.registeredArea = std::clamp(reg, 0.f, 1.f); tel_.dislocated = dis;
		tel_.births = births_; tel_.merges = merges_;
	}

	// ---- state -----------------------------------------------------------------------------------------------------
	float W_ = 1280, H_ = 720, vw_ = 0, vh_ = 0;
	Framing framing_;
	uint64_t seed_ = 1; Rng rng_;
	Tier tier_ = Tier::Normal; ModeId mode_ = ModeId::Respiration;
	float metabolism_ = 0.40f, complexity_ = 0.45f, blend_ = 0.f;
	std::array<Node, kMaxNodes> nodes_{}; int nodeCount_ = 0;
	std::array<Leaf, kMaxLeaves> leaves_{}; int leafCount_ = 0;
	uint32_t generation_ = 0; int builtTarget_ = 0;
	bool urgent_ = false, seedPending_ = false, skipGrowth_ = true, telemetryTick_ = false;
	float time_ = 0, lastRebuildAt_ = -100.f, telemetryClock_ = 0, growth_ = 0, panelAlpha_ = 0, histAccum_ = 0;
	float flowEnv_ = 0; int planCounter_ = 0; bool replanned_ = false;
	Phase phase_ = Phase::Hold; float phaseT_ = 0, phaseDur_ = 3;
	int focal_ = -1, chain_ = 0, eventCount_ = 0;
	std::array<int, kMaxNodes> chainNode_{}, chainSide_{};
	std::array<uint32_t, 3> recentFocal_{};
	Telemetry tel_;
	std::array<float, kHistory> hist_{}, histG_{}, histP_{}, histD_{}, histM_{}; int histHead_ = 0, histCount_ = 0, histPcount_ = 0;
	std::array<Trans, 3> trans_{}; int transN_ = 0; uint32_t nextId_ = 1, topo_ = 0; int births_ = 0, merges_ = 0;
	bool mutationEnabled_ = true; float mutClock_ = 1.f, desatClock_ = 2.f; int mutCounter_ = 0, hardDrops_ = 0; std::array<uint32_t, 2> slotEpoch_{};
	DeformMesh mesh_; DeformMesh::Kind meshKind_ = DeformMesh::Kind::Membrane; ModeId meshBuiltKind_ = ModeId::Respiration; uint32_t meshGen_ = 0xFFFFFFFFu; Tier meshTier_ = Tier::Normal; bool meshOn_ = false, meshRelax_ = false; MeshStats meshStats_;
	int builtKind_ = 0, vascOrient_ = 0, vascC_ = 0, vascStage_ = 0, plateCount_ = 0, tectIface_ = 0, tectCycle_ = 0;
	std::array<float, 8> vascW_{}; float vascEnv_ = 0, vascFrom_ = 0, vascT_ = 0, vascDur_ = 3, vascPhase_ = 0, vascOmega_ = 0.6f, vascOmega2_ = 0.5f, vascKA_ = 1.2f, vascKB_ = 1.2f, vascAmp_ = 0.6f;
	float tectT_ = 0, tectLen_ = 1, tectTa_ = 9, tectTc_ = 2, tectTr_ = 2, tectTs_ = 3, tectTz_ = 1.5f, tectSign_ = 1, tectPressure_ = 0, tectEnv_ = 0;
	float ambientClk_ = 0, remapClock_ = 0; int dislocCycle_ = 0; bool reconPartial_ = false, partialDone_ = false;
};

} // namespace morpho
