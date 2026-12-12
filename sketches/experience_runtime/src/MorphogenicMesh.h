#pragma once

// MorphogenicMesh — OF-free deformation mesh for the Morphogenic Atlas "material" modes
// (Elastic Membrane, Differential Growth, Morphogenic Lens). Unit-tested without GL or video.
//
// Geometry strategy: a GLOBALLY CONFORMING reference tessellation of the BSP partition is built once per partition / quality tier.
//   * Every cell polygon includes all T-junction vertices lying on its edges, so neighbouring cells share the SAME vertices
//     along a shared edge (global vertex table, de-duplicated by position). Shared edges are therefore identical by construction:
//     no cracks at T-junctions even at peak strain.
//   * Each edge segment is subdivided into `segs` samples; each cell has `rings` homothetic inner rings and a centre vertex
//     (triangle bands + a fan). One continuous deformation function maps reference positions to destination positions.
//   * Texture coordinates are the ANCHORED source mapping of the REFERENCE position (framing(ref)), constant for the whole
//     deformation episode: moving vertices therefore STRETCH the video instead of revealing new source pixels.
//   * Membrane: only the junction vertices are displaced; every other vertex is derived (straight edges, angular corners).
//     Growth / Lens: every vertex is displaced by a smooth field, so edges and interiors curve together.
//   * The outer boundary is anchored. Each frame the candidate deformation is validated (positive triangle orientation,
//     bounded cell area ratio); an invalid candidate is reduced toward the reference pose (lambda) until it is valid.
//
// Buffers are sized at build() and reused; update() allocates nothing.

#include "MorphogenicTypes.h"

#include <array>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace morpho {

struct MeshStats {
	float stretch = 0;        // area-weighted mean |ln(sigma_max / sigma_min)| of the local Jacobian, normalised by ln 3 (0..1)
	float areaStrain = 0;     // area-weighted mean |ln det J| normalised by ln 3 (0..1)
	float activity = 0;       // rms vertex displacement / (8% of the canvas diagonal), 0..1
	float curvature = 0;      // mean absolute turning angle at interior boundary vertices / 0.35 rad, 0..1
	float balance = 0.5f;     // area-weighted fraction of the reference that expanded (det J > 1); 0.5 = balanced
	float peakExpansion = 1;  // largest cell area ratio (destination / reference)
	float minArea = 1;        // smallest cell area ratio
	float lambda = 1;         // validity scale actually applied (1 = full requested deformation)
};

struct LensField { float x = 0, y = 0, rx = 1, ry = 1, strength = 0; };

class DeformMesh {
public:
	enum class Kind { Membrane = 0, Growth = 1, Lens = 2 };

	static int segsFor(Kind k, Tier t) { return k == Kind::Membrane ? 1 : t == Tier::Normal ? 8 : t == Tier::Balanced ? 4 : 3; }
	static int ringsFor(Kind k, Tier t) { return k == Kind::Membrane ? 0 : t == Tier::Normal ? 2 : 1; }
	static int fieldsFor(Tier t) { return t == Tier::Normal ? 2 : 1; }
	// Global vertex budget (enforced in build): beyond it the sampling is reduced before curvature is abandoned.
	static constexpr int kVertexBudget = 9000;

	// ---- topology (rebuilt only when the partition, tier or kind changes) --------------------------------------------------
	void build(const Rect* refs, int n, float W, float H, Kind kind, Tier tier, uint64_t seed) {
		W_ = W; H_ = H; kind_ = kind; tier_ = tier; n_ = std::clamp(n, 0, kMaxLeaves); seed_ = seed;
		segs_ = segsFor(kind, tier); rings_ = ringsFor(kind, tier);
		for (int attempt = 0; attempt < 6; ++attempt) {
			buildTopology(refs);
			if (int(rx_.size()) <= kVertexBudget) break;
			if (rings_ > 0) --rings_; else if (segs_ > 2) --segs_; else break; // reduce subdivision density first
		}
		cellParams(); computeBorderMask(); buildInfluence();
		dx_ = rx_; dy_ = ry_; shade_.assign(rx_.size(), 1.f);
		for (auto& c : cell_) { c.cx = c.rcx; c.cy = c.rcy; c.area = c.rarea; }
		++version_; uvDirty_ = true;
		if (!stateInit_ || stateKind_ != kind) { initState(); stateInit_ = true; stateKind_ = kind; }
		fields_ = fieldsFor(tier);
	}
	void setFraming(const Framing& f) {
		f_ = f; uvDirty_ = true;
		const size_t N = rx_.size(); u_.resize(N); v_.resize(N);
		for (size_t i = 0; i < N; ++i) { u_[i] = f.x0 + (rx_[i] / W_) * (f.x1 - f.x0); v_[i] = f.y0 + (ry_[i] / H_) * (f.y1 - f.y0); }
		++uvVersion_;
	}

	// ---- per-frame ------------------------------------------------------------------------------------------------------------
	// sdt = scaled seconds (metabolism applied by the caller). relax = ease the deformation to rest (partition swap / mode exit).
	void update(float sdt, bool relax) {
		if (n_ == 0 || rx_.empty()) return;
		time_ += sdt;
		relax_ = relax;
		stepState(sdt);
		const float amp = env_ * env_ * (3.f - 2.f * env_); // smoothstep of the envelope
		float lam = std::min(lamCap_, 1.f);
		bool ok = false;
		for (int tries = 0; tries < 9 && !ok; ++tries) {
			evaluate(amp * lam);
			ok = validate();
			if (!ok) { lam *= 0.78f; lamCap_ = lam; if (lam < 0.02f) { lam = 0; } }
		}
		if (!ok) { evaluate(0.f); lam = 0; lamCap_ = 0.f; }
		lambda_ = lam;
		lamCap_ = std::min(1.f, lamCap_ + sdt * 0.30f); // the cap relaxes upward slowly, so a limit never flickers
		cellProxies();
		computeShade();
		lastAmp_ = amp;
	}

	// ---- read access ----------------------------------------------------------------------------------------------------------
	bool built() const { return !rx_.empty(); }
	Kind kind() const { return kind_; }
	Tier tier() const { return tier_; }
	int cellCount() const { return n_; }
	int vertexCount() const { return int(rx_.size()); }
	int triangleCount() const { return int(tri_.size() / 3); }
	const float* destX() const { return dx_.data(); }
	const float* destY() const { return dy_.data(); }
	const float* refX() const { return rx_.data(); }
	const float* refY() const { return ry_.data(); }
	const float* texU() const { return u_.data(); }
	const float* texV() const { return v_.data(); }
	const float* shade() const { return shade_.data(); } // 0.6..1 per vertex (compressed material darkens)
	const uint32_t* indices() const { return tri_.data(); }
	uint32_t version() const { return version_; }       // topology version (indices / vertex count)
	uint32_t uvVersion() const { return uvVersion_; }
	int segmentCount() const { return int(seg_.size() / 2); }
	// Drawn partition segments (shared boundaries, each once; canvas-border segments excluded).
	const uint32_t* segments() const { return seg_.data(); }
	float envelope() const { return env_; }
	bool relaxed() const { return env_ < 0.002f; }
	float lambda() const { return lambda_; }
	int segsPerEdge() const { return segs_; }
	int ringsPerCell() const { return rings_; }
	// Per-cell deformed proxy (centroid, area, reference-aspect rectangle of equal area) for labels / panels / schematic.
	struct CellProxy { float cx, cy, area, w, h; };
	CellProxy proxy(int i) const { const Cell& c = cell_[size_t(i)]; const float asp = c.raspect; return {c.cx, c.cy, c.area, std::sqrt(std::max(1e-3f, c.area * asp)), std::sqrt(std::max(1e-3f, c.area / asp))}; }
	float cellAreaRatio(int i) const { const Cell& c = cell_[size_t(i)]; return c.rarea > 0 ? c.area / c.rarea : 1.f; }
	int fieldCount() const { return fields_; }
	LensField field(int i) const { return lens_[size_t(std::clamp(i, 0, 1))]; }
	const char* subPhase() const {
		if (kind_ == Kind::Membrane) { static const char* n[] = {"REST", "STRAIN", "HOLD", "RELAX"}; return n[stage_]; }
		if (kind_ == Kind::Lens) return (lens_[0].strength > 0.05f && travel_[0] ? "TRAVEL" : "DWELL");
		return "GROW";
	}
	float cycleProgress() const { return kind_ == Kind::Membrane ? std::clamp(stageT_ / std::max(0.1f, stageDur_), 0.f, 1.f) : std::fmod(time_ / 40.f, 1.f); }

	// Telemetry from the geometry already computed this frame (call at the telemetry rate, not per frame).
	MeshStats stats() {
		MeshStats s; s.lambda = lambda_;
		if (tri_.empty()) return s;
		double wsum = 0, aniso = 0, astr = 0, exp = 0;
		const float ln3 = std::log(3.f);
		for (size_t t = 0; t < tri_.size(); t += 3) {
			const uint32_t a = tri_[t], b = tri_[t + 1], c = tri_[t + 2];
			const float e1x = rx_[b] - rx_[a], e1y = ry_[b] - ry_[a], e2x = rx_[c] - rx_[a], e2y = ry_[c] - ry_[a];
			const float f1x = dx_[b] - dx_[a], f1y = dy_[b] - dy_[a], f2x = dx_[c] - dx_[a], f2y = dy_[c] - dy_[a];
			const float rdet = e1x * e2y - e2x * e1y; if (std::fabs(rdet) < 1e-6f) continue;
			// J = F * R^-1
			const float i00 = e2y / rdet, i01 = -e2x / rdet, i10 = -e1y / rdet, i11 = e1x / rdet;
			const float j00 = f1x * i00 + f2x * i10, j01 = f1x * i01 + f2x * i11, j10 = f1y * i00 + f2y * i10, j11 = f1y * i01 + f2y * i11;
			const float det = j00 * j11 - j01 * j10, S = j00 * j00 + j01 * j01 + j10 * j10 + j11 * j11;
			const float disc = std::sqrt(std::max(0.f, S * S - 4.f * det * det));
			const float smax = std::sqrt(std::max(1e-8f, 0.5f * (S + disc))), smin = std::sqrt(std::max(1e-8f, 0.5f * (S - disc)));
			const double w = double(std::fabs(rdet));
			wsum += w; aniso += w * std::min(1.f, std::log(smax / smin) / ln3);
			astr += w * std::min(1.f, std::fabs(std::log(std::max(1e-4f, det))) / ln3);
			if (det > 1.f) exp += w;
		}
		if (wsum > 0) { s.stretch = float(aniso / wsum); s.areaStrain = float(astr / wsum); s.balance = float(exp / wsum); }
		double d2 = 0; for (size_t i = 0; i < rx_.size(); ++i) { const double ddx = double(dx_[i] - rx_[i]), ddy = double(dy_[i] - ry_[i]); d2 += ddx * ddx + ddy * ddy; }
		s.activity = std::clamp(float(std::sqrt(d2 / double(rx_.size())) / (0.08 * std::hypot(double(W_), double(H_)))), 0.f, 1.f);
		float mx = 0, mn = 1e9f; for (const auto& c : cell_) { const float r = c.rarea > 0 ? c.area / c.rarea : 1.f; mx = std::max(mx, r); mn = std::min(mn, r); }
		s.peakExpansion = mx; s.minArea = n_ ? mn : 1.f;
		// curvature: turning angle at boundary vertices that are not on the canvas border
		double turn = 0; int cnt = 0;
		for (const auto& c : cell_) {
			const int B = int(c.bnd.size());
			for (int k = 0; k < B; ++k) {
				const uint32_t p = c.bnd[size_t((k + B - 1) % B)], q = c.bnd[size_t(k)], r = c.bnd[size_t((k + 1) % B)];
				if (border_[q] || kind_v_[q] == 0) continue; // junction corners turn by construction; only bending along an edge counts
				const float ax = dx_[q] - dx_[p], ay = dy_[q] - dy_[p], bx = dx_[r] - dx_[q], by = dy_[r] - dy_[q];
				const float la = std::hypot(ax, ay), lb = std::hypot(bx, by); if (la < 1e-3f || lb < 1e-3f) continue;
				const float cs = std::clamp((ax * bx + ay * by) / (la * lb), -1.f, 1.f);
				// a straight run (collinear samples) has zero turning; a rectangle corner contributes 90 degrees only in Membrane's angular case
				turn += double(std::acos(cs)); ++cnt;
			}
		}
		s.curvature = cnt ? std::clamp(float(turn / cnt) / 0.35f, 0.f, 1.f) : 0.f;
		return s;
	}

	// Verification hook: the geometry must be valid right now (finite, positive orientation, bounded cells).
	bool validNow() const { return validate(); }
	double coverage() const { // sum of deformed triangle areas / canvas area (1 when the tessellation tiles the canvas)
		double a = 0; for (size_t t = 0; t < tri_.size(); t += 3) a += triArea(dx_.data(), dy_.data(), tri_[t], tri_[t + 1], tri_[t + 2]);
		return a / (double(W_) * double(H_));
	}
	// Back to the undeformed pose immediately (activation / hard reset).
	void reset() { env_ = 0; stage_ = 0; stageT_ = 0; stageDur_ = 0.5f; lamCap_ = 1.f; lambda_ = 1.f; for (auto& f : lens_) f.strength = 0; if (!rx_.empty()) { dx_ = rx_; dy_ = ry_; for (auto& c : cell_) { c.cx = c.rcx; c.cy = c.rcy; c.area = c.rarea; } } }
	// Episode controls (deterministic for a given seed; the scene's reseed re-seeds through build()).
	void reseed(uint64_t s) { seed_ = s; stateInit_ = false; initState(); stateInit_ = true; }

private:
	struct Cell {
		std::vector<uint32_t> bnd;      // boundary ring (global vertex indices), clockwise on screen
		uint32_t centre = 0;
		float rcx = 0, rcy = 0, rarea = 1, raspect = 1;
		float cx = 0, cy = 0, area = 1;
		float g = 0, f = 0, ph = 0, rho = 100, swirl = 0.4f;  // Growth: current growth, frequency, phase, influence radius
	};

	static double triArea(const float* x, const float* y, uint32_t a, uint32_t b, uint32_t c) {
		return 0.5 * (double(x[b] - x[a]) * double(y[c] - y[a]) - double(x[c] - x[a]) * double(y[b] - y[a]));
	}

	// ---- topology construction --------------------------------------------------------------------------------------------
	uint32_t addVertex(float x, float y, uint8_t kind) {
		const int64_t kx = int64_t(std::lround(x * 16.f)), ky = int64_t(std::lround(y * 16.f));
		const uint64_t key = (uint64_t(kx + 100000) << 24) ^ uint64_t(ky + 100000);
		auto it = map_.find(key);
		if (it != map_.end()) { if (kind < kind_v_[it->second]) kind_v_[it->second] = kind; return it->second; }
		const uint32_t i = uint32_t(rx_.size());
		rx_.push_back(x); ry_.push_back(y); kind_v_.push_back(kind);
		map_.emplace(key, i);
		return i;
	}
	uint32_t addPrivate(float x, float y, uint8_t kind) { const uint32_t i = uint32_t(rx_.size()); rx_.push_back(x); ry_.push_back(y); kind_v_.push_back(kind); return i; }

	void buildTopology(const Rect* refs) {
		rx_.clear(); ry_.clear(); kind_v_.clear(); tri_.clear(); seg_.clear(); map_.clear(); cell_.assign(size_t(n_), Cell{});
		// junction vertices: every cell corner
		std::vector<float> jx, jy;
		auto addJ = [&](float x, float y) { for (size_t k = 0; k < jx.size(); ++k) if (std::fabs(jx[k] - x) < 0.05f && std::fabs(jy[k] - y) < 0.05f) return; jx.push_back(x); jy.push_back(y); };
		for (int i = 0; i < n_; ++i) { const Rect& r = refs[i]; addJ(r.x, r.y); addJ(r.right(), r.y); addJ(r.right(), r.bottom()); addJ(r.x, r.bottom()); }
		const float tol = 0.06f;
		struct P { float x, y; };
		std::vector<P> poly; std::vector<std::pair<float, int>> on;
		std::unordered_map<uint64_t, bool> segSeen;
		for (int ci = 0; ci < n_; ++ci) {
			const Rect& r = refs[ci]; Cell& cell = cell_[size_t(ci)];
			poly.clear();
			auto edge = [&](int side) { // collect junctions on one edge, ordered clockwise (top L->R, right T->B, bottom R->L, left B->T), start corner included
				on.clear();
				for (size_t k = 0; k < jx.size(); ++k) {
					const float x = jx[k], y = jy[k]; float t = -1;
					if (side == 0 && std::fabs(y - r.y) < tol && x >= r.x - tol && x < r.right() - tol) t = x - r.x;
					else if (side == 1 && std::fabs(x - r.right()) < tol && y >= r.y - tol && y < r.bottom() - tol) t = y - r.y;
					else if (side == 2 && std::fabs(y - r.bottom()) < tol && x <= r.right() + tol && x > r.x + tol) t = r.right() - x;
					else if (side == 3 && std::fabs(x - r.x) < tol && y <= r.bottom() + tol && y > r.y + tol) t = r.bottom() - y;
					if (t >= -tol) on.push_back({t, int(k)});
				}
				std::sort(on.begin(), on.end());
				for (auto& o : on) poly.push_back({jx[size_t(o.second)], jy[size_t(o.second)]});
			};
			for (int s = 0; s < 4; ++s) edge(s);
			const int PN = int(poly.size());
			// boundary ring with `segs_` samples per polygon edge
			for (int a = 0; a < PN; ++a) {
				const P& p0 = poly[size_t(a)]; const P& p1 = poly[size_t((a + 1) % PN)];
				for (int j = 0; j < segs_; ++j) {
					const float t = float(j) / float(segs_);
					cell.bnd.push_back(j == 0 ? addVertex(p0.x, p0.y, 0) : addVertex(p0.x + (p1.x - p0.x) * t, p0.y + (p1.y - p0.y) * t, 1));
				}
			}
			cell.rcx = r.x + r.w * 0.5f; cell.rcy = r.y + r.h * 0.5f; cell.rarea = r.area(); cell.raspect = r.w / std::max(1e-3f, r.h);
			const int B = int(cell.bnd.size());
			// drawn segments (deduplicated; border segments excluded)
			for (int k = 0; k < B; ++k) {
				uint32_t a = cell.bnd[size_t(k)], b = cell.bnd[size_t((k + 1) % B)];
				if (a > b) std::swap(a, b);
				const uint64_t key = (uint64_t(a) << 32) | uint64_t(b);
				if (segSeen.emplace(key, true).second) { seg_.push_back(a); seg_.push_back(b); }
			}
			// inner rings and centre
			std::vector<uint32_t> prev = cell.bnd, cur;
			for (int ring = 1; ring <= rings_; ++ring) {
				const float s = 1.f - float(ring) / float(rings_ + 1);
				cur.clear();
				for (int k = 0; k < B; ++k) { const uint32_t b = cell.bnd[size_t(k)]; cur.push_back(addPrivate(cell.rcx + (rx_[b] - cell.rcx) * s, cell.rcy + (ry_[b] - cell.rcy) * s, 2)); }
				for (int k = 0; k < B; ++k) { // band between `prev` (outer) and `cur` (inner)
					const int k1 = (k + 1) % B;
					tri_.push_back(prev[size_t(k)]); tri_.push_back(prev[size_t(k1)]); tri_.push_back(cur[size_t(k1)]);
					tri_.push_back(prev[size_t(k)]); tri_.push_back(cur[size_t(k1)]); tri_.push_back(cur[size_t(k)]);
				}
				prev = cur;
			}
			cell.centre = addPrivate(cell.rcx, cell.rcy, 2);
			for (int k = 0; k < B; ++k) { tri_.push_back(cell.centre); tri_.push_back(prev[size_t(k)]); tri_.push_back(prev[size_t((k + 1) % B)]); }
		}
		// border flags (a vertex on the canvas edge is anchored); segments lying along the border are not drawn
		free_.assign(rx_.size(), 1e9f);
		for (const Cell& cc : cell_) {
			const int B = int(cc.bnd.size());
			for (int k = 0; k < B; k += segs_) {
				const uint32_t a = cc.bnd[size_t(k)], b = cc.bnd[size_t((k + segs_) % B)];
				const float d = std::hypot(rx_[a] - rx_[b], ry_[a] - ry_[b]);
				free_[a] = std::min(free_[a], 0.38f * d); free_[b] = std::min(free_[b], 0.38f * d);
			}
		}
		border_.assign(rx_.size(), 0);
		for (size_t i = 0; i < rx_.size(); ++i) border_[i] = (rx_[i] < 0.06f || rx_[i] > W_ - 0.06f || ry_[i] < 0.06f || ry_[i] > H_ - 0.06f) ? 1 : 0;
		std::vector<uint32_t> keep; keep.reserve(seg_.size());
		for (size_t k = 0; k + 1 < seg_.size(); k += 2) {
			const uint32_t a = seg_[k], b = seg_[k + 1];
			const bool alongBorder = (rx_[a] < 0.06f && rx_[b] < 0.06f) || (rx_[a] > W_ - 0.06f && rx_[b] > W_ - 0.06f) || (ry_[a] < 0.06f && ry_[b] < 0.06f) || (ry_[a] > H_ - 0.06f && ry_[b] > H_ - 0.06f);
			if (!alongBorder) { keep.push_back(a); keep.push_back(b); }
		}
		seg_ = keep;
		valence_.assign(rx_.size(), 0); for (size_t t = 0; t < tri_.size(); ++t) ++valence_[tri_[t]];
		triRef_.resize(tri_.size() / 3);
		for (size_t t = 0; t < tri_.size(); t += 3) triRef_[t / 3] = float(triArea(rx_.data(), ry_.data(), tri_[t], tri_[t + 1], tri_[t + 2]));
		map_.clear();
	}

	void cellParams() {
		Rng r(seed_ * 7919ULL + 17ULL);
		for (int i = 0; i < n_; ++i) {
			Cell& c = cell_[size_t(i)];
			c.f = r.range(0.045f, 0.12f); c.ph = r.range(0.f, 6.2831853f); c.swirl = r.range(0.30f, 0.65f) * (r.below(2) ? 1.f : -1.f);
			c.rho = 0.80f * std::hypot(std::sqrt(c.rarea * c.raspect), std::sqrt(c.rarea / std::max(1e-3f, c.raspect)));
			c.rho = std::max(c.rho, 70.f);
		}
	}
	void computeBorderMask() {
		const size_t N = rx_.size(); mask_.resize(N);
		const float margin = 0.07f * std::min(W_, H_);
		for (size_t i = 0; i < N; ++i) {
			const float d = std::min(std::min(rx_[i], W_ - rx_[i]), std::min(ry_[i], H_ - ry_[i]));
			const float t = std::clamp(d / margin, 0.f, 1.f); mask_[i] = border_[i] ? 0.f : t * t * (3.f - 2.f * t);
		}
	}
	// Growth: the cells whose influence disc reaches a vertex.
	void buildInfluence() {
		const size_t N = rx_.size(); inflOff_.assign(N + 1, 0); infl_.clear();
		if (kind_ != Kind::Growth) return;
		for (size_t i = 0; i < N; ++i) {
			inflOff_[i] = uint32_t(infl_.size());
			for (int c = 0; c < n_; ++c) {
				const Cell& cc = cell_[size_t(c)];
				const float ddx = rx_[i] - cc.rcx, ddy = ry_[i] - cc.rcy;
				if (std::fabs(ddx) < cc.rho && std::fabs(ddy) < cc.rho && ddx * ddx + ddy * ddy < cc.rho * cc.rho) infl_.push_back(uint16_t(c));
			}
		}
		inflOff_[N] = uint32_t(infl_.size());
	}

	// ---- episode state ---------------------------------------------------------------------------------------------------
	void initState() {
		rng_ = Rng(seed_ * 2654435761ULL + 99ULL);
		env_ = 0; lamCap_ = 1.f; lambda_ = 1.f; stage_ = 0; stageT_ = 0; stageDur_ = rng_.range(0.4f, 0.9f); time_ = 0;
		newMembraneEpisode();
		fields_ = fieldsFor(tier_);
		for (int i = 0; i < 2; ++i) { lens_[size_t(i)] = LensField{}; travel_[i] = false; lensT_[i] = 0; lensDur_[i] = 0.5f; lensFrom_[i] = lensTo_[i] = {W_ * 0.5f, H_ * 0.5f}; lensPow_[i] = 0; }
		for (int i = 0; i < 2; ++i) newLensTarget(i, true);
		qT_ = 0; qDur_ = 1;
		qFrom_ = {rng_.range(0.2f, 0.8f) * W_, rng_.range(0.2f, 0.8f) * H_}; qTo_ = qFrom_;
	}

	struct V2 { float x = 0, y = 0; };

	void newMembraneEpisode() {
		const float diag = std::hypot(W_, H_);
		const float cellSide = std::sqrt(W_ * H_ / float(std::max(2, n_))); // mean cell side: strain scales with the partition so it stays valid at every density
		for (int k = 0; k < 3; ++k) {
			Wave& w = wave_[k];
			const float th = rng_.range(0.f, 6.2831853f);
			w.nx = std::cos(th); w.ny = std::sin(th);
			w.k = 6.2831853f / (rng_.range(0.34f, 0.80f) * diag);
			w.omega = rng_.range(0.35f, 0.80f) * (rng_.below(2) ? 1.f : -1.f);
			w.phase = rng_.range(0.f, 6.2831853f);
			w.amp = rng_.range(0.065f, 0.095f) * (6.2831853f / w.k) * std::clamp(cellSide / 200.f, 0.55f, 1.f) * (k == 0 ? 1.f : 0.8f); // gradient A*k stays below ~0.45
			w.alpha = rng_.range(0.f, 6.2831853f);  // mix of longitudinal and transverse (shear) displacement
		}
		for (int k = 0; k < 3; ++k) { blob_[k] = {rng_.range(0.1f, 0.9f) * W_, rng_.range(0.1f, 0.9f) * H_}; blobV_[k] = {rng_.range(-1.f, 1.f), rng_.range(-1.f, 1.f)}; blobR_[k] = rng_.range(0.22f, 0.40f) * diag; }
	}

	void newLensTarget(int i, bool initial) {
		const float lo = 0.20f, hi = 0.80f;
		V2 p{rng_.range(lo, hi) * W_, rng_.range(0.26f, 0.74f) * H_};
		if (i == 1) for (int tries = 0; tries < 8 && std::hypot(p.x - lens_[0].x, p.y - lens_[0].y) < 0.38f * W_; ++tries) p = {rng_.range(lo, hi) * W_, rng_.range(0.26f, 0.74f) * H_};
		lensFrom_[i] = initial ? p : V2{lens_[size_t(i)].x, lens_[size_t(i)].y};
		lensTo_[i] = p;
		lensDur_[i] = initial ? 0.1f : rng_.range(7.f, 12.f);
		lensT_[i] = 0; travel_[i] = !initial;
		lensDwell_[i] = rng_.range(1.5f, 3.5f);
		lensPow_[i] = rng_.range(1.25f, 1.85f);
		const float r = rng_.range(0.30f, 0.42f) * H_, asp = rng_.range(1.0f, 1.45f);
		rTarget_[i] = {r * asp, r};
		if (initial) { lens_[size_t(i)].x = p.x; lens_[size_t(i)].y = p.y; lens_[size_t(i)].rx = rTarget_[i].x; lens_[size_t(i)].ry = rTarget_[i].y; }
	}

	void stepState(float sdt) {
		// ---- envelope ----
		if (kind_ == Kind::Membrane) {
			stageT_ += sdt;
			if (relax_ && stage_ != 3 && stage_ != 0) { stage_ = 3; stageT_ = 0; stageDur_ = 1.8f; fromEnv_ = env_; }
			switch (stage_) {
				case 0: env_ = 0; if (!relax_ && stageT_ >= stageDur_) { newMembraneEpisode(); stage_ = 1; stageT_ = 0; stageDur_ = rng_.range(2.4f, 3.6f); } break;
				case 1: env_ = smoother(stageT_ / stageDur_); if (stageT_ >= stageDur_) { stage_ = 2; stageT_ = 0; stageDur_ = rng_.range(5.f, 9.f); } break;
				case 2: env_ = 1.f; if (stageT_ >= stageDur_) { stage_ = 3; stageT_ = 0; stageDur_ = rng_.range(2.4f, 3.6f); fromEnv_ = 1.f; } break;
				default: env_ = fromEnv_ * (1.f - smoother(stageT_ / stageDur_)); if (stageT_ >= stageDur_) { stage_ = 0; stageT_ = 0; stageDur_ = rng_.range(1.2f, 2.2f); env_ = 0; } break;
			}
		} else {
			const float target = relax_ ? 0.f : 1.f;
			env_ += std::clamp(target - env_, -sdt / 2.2f, sdt / 3.0f);
		}
		// ---- time-evolving fields ----
		if (kind_ == Kind::Membrane) {
			for (int k = 0; k < 3; ++k) { blob_[k].x += blobV_[k].x * 14.f * sdt; blob_[k].y += blobV_[k].y * 14.f * sdt; if (blob_[k].x < 0.f || blob_[k].x > W_) blobV_[k].x = -blobV_[k].x; if (blob_[k].y < 0.f || blob_[k].y > H_) blobV_[k].y = -blobV_[k].y; }
		} else if (kind_ == Kind::Growth) {
			// an active growth region migrates slowly across the sheet
			qT_ += sdt;
			if (qT_ >= qDur_) { qFrom_ = qTo_; qTo_ = {rng_.range(0.12f, 0.88f) * W_, rng_.range(0.12f, 0.88f) * H_}; qT_ = 0; qDur_ = rng_.range(9.f, 16.f); }
			const float u = smoother(qT_ / qDur_); qx_ = qFrom_.x + (qTo_.x - qFrom_.x) * u; qy_ = qFrom_.y + (qTo_.y - qFrom_.y) * u;
			const float diag = std::hypot(W_, H_);
			for (int i = 0; i < n_; ++i) {
				Cell& c = cell_[size_t(i)];
				const float d = std::hypot(c.rcx - qx_, c.rcy - qy_) / (0.34f * diag);
				const float act = 0.30f + 0.70f * std::exp(-d * d);
				{ const float sh = std::tanh(1.9f * std::sin(6.2831853f * c.f * time_ + c.ph)) / 0.956f; c.g = act * (sh > 0 ? 1.15f * sh : 0.5f * sh); } // swelling is stronger than shrinking: a shrinking cell must stay a cell
			}
		} else {
			for (int i = 0; i < 2; ++i) {
				LensField& f = lens_[size_t(i)];
				const bool on = i < fields_;
				float want = on ? lensPow_[i] : 0.f;
				if (relax_) want = 0.f;
				f.strength += std::clamp(want - f.strength, -sdt / 2.0f, sdt / 3.0f);
				f.rx += (rTarget_[i].x - f.rx) * std::min(1.f, sdt * 0.5f); f.ry += (rTarget_[i].y - f.ry) * std::min(1.f, sdt * 0.5f);
				lensT_[i] += sdt;
				if (travel_[i]) {
					const float u = smoother(lensT_[i] / lensDur_[i]); f.x = lensFrom_[i].x + (lensTo_[i].x - lensFrom_[i].x) * u; f.y = lensFrom_[i].y + (lensTo_[i].y - lensFrom_[i].y) * u;
					if (lensT_[i] >= lensDur_[i]) { travel_[i] = false; lensT_[i] = 0; }
				} else if (lensT_[i] >= lensDwell_[i] && !relax_) newLensTarget(i, false);
			}
		}
	}

	// ---- deformation functions (reference position -> destination position) --------------------------------------------------
	void evaluate(float amp) {
		const size_t N = rx_.size();
		if (amp <= 1e-5f) { std::memcpy(dx_.data(), rx_.data(), N * sizeof(float)); std::memcpy(dy_.data(), ry_.data(), N * sizeof(float)); return; }
		if (kind_ == Kind::Membrane) {
			for (size_t i = 0; i < N; ++i) {
				if (kind_v_[i] != 0) continue;
				if (border_[i]) { dx_[i] = rx_[i]; dy_[i] = ry_[i]; continue; }
				float sx = 0, sy = 0;
				for (int k = 0; k < 3; ++k) {
					const Wave& w = wave_[k];
					const float s = std::sin(w.k * (rx_[i] * w.nx + ry_[i] * w.ny) - w.omega * time_ + w.phase);
					const float ca = std::cos(w.alpha), sa = std::sin(w.alpha);
					sx += w.amp * s * (ca * w.nx - sa * w.ny); sy += w.amp * s * (ca * w.ny + sa * w.nx);
				}
				float m = 0.f;
				for (int k = 0; k < 3; ++k) { const float ddx = rx_[i] - blob_[k].x, ddy = ry_[i] - blob_[k].y; m = std::max(m, std::exp(-(ddx * ddx + ddy * ddy) / (blobR_[k] * blobR_[k]))); }
				const float strain = (0.22f + 0.78f * m) * mask_[i] * amp;
				// bounded local force: every junction also moves on its own slow orbit, within a fraction of the distance to its neighbours,
				// so adjacent cells strain DIFFERENTLY (angular, per-cell) instead of the sheet following one global warp
				uint64_t h = (uint64_t(i) + 1ULL) * 0x9E3779B97F4A7C15ULL; h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 32;
				const float p1 = float(h & 0xFFFF) * (6.2831853f / 65536.f), p2 = float((h >> 16) & 0xFFFF) * (6.2831853f / 65536.f);
				const float w1 = 0.55f + 0.9f * float((h >> 32) & 0xFF) / 255.f, w2 = 0.55f + 0.9f * float((h >> 40) & 0xFF) / 255.f;
				const float jr = std::min(free_[i], 85.f) * (0.35f + 0.65f * m) * strain;
				dx_[i] = rx_[i] + sx * strain + jr * std::sin(w1 * time_ + p1); dy_[i] = ry_[i] + sy * strain + jr * std::sin(w2 * time_ + p2);
			}
			// derived vertices: edge samples interpolate their junctions (straight edges), interior vertices follow the cell
			for (int c = 0; c < n_; ++c) {
				const Cell& cell = cell_[size_t(c)]; const int B = int(cell.bnd.size());
				for (int k = 0; k < B; ++k) {
					if (kind_v_[cell.bnd[size_t(k)]] == 0) continue;
					const int j0 = k - (k % segs_), j1 = (j0 + segs_) % B; const float t = float(k - j0) / float(segs_);
					const uint32_t a = cell.bnd[size_t(j0)], b = cell.bnd[size_t(j1)], q = cell.bnd[size_t(k)];
					dx_[q] = dx_[a] + (dx_[b] - dx_[a]) * t; dy_[q] = dy_[a] + (dy_[b] - dy_[a]) * t;
				}
				float sx = 0, sy = 0; for (int k = 0; k < B; ++k) { sx += dx_[cell.bnd[size_t(k)]]; sy += dy_[cell.bnd[size_t(k)]]; }
				dx_[cell.centre] = sx / float(B); dy_[cell.centre] = sy / float(B);
			}
			return;
		}
		if (kind_ == Kind::Growth) {
			for (size_t i = 0; i < N; ++i) {
				float ox = 0, oy = 0;
				for (uint32_t q = inflOff_[i]; q < inflOff_[i + 1]; ++q) {
					const Cell& c = cell_[infl_[q]];
					const float ddx = rx_[i] - c.rcx, ddy = ry_[i] - c.rcy, t2 = (ddx * ddx + ddy * ddy) / (c.rho * c.rho);
					const float f = (1.f - t2); const float ff = f * f;
					// scale + a swirl that grows with the swelling: boundaries flow into S-curves instead of simple bows
					const float sc = 1.f + c.g * ff, th = c.swirl * c.g * ff, ct = std::cos(th), st = std::sin(th);
					ox += sc * (ct * ddx - st * ddy) - ddx; oy += sc * (st * ddx + ct * ddy) - ddy;
				}
				const float m = mask_[i] * amp;
				dx_[i] = rx_[i] + ox * m; dy_[i] = ry_[i] + oy * m;
			}
			return;
		}
		// Lens: radial redistribution phi(t) = t + s t (1 - t)^2 (monotone for s < 3): expands the centre, compresses the ring, identity outside.
		for (size_t i = 0; i < N; ++i) {
			float x = rx_[i], y = ry_[i];
			for (int f = 0; f < 2; ++f) {
				const LensField& L = lens_[size_t(f)]; if (L.strength <= 1e-4f) continue;
				const float ex = (x - L.x) / L.rx, ey = (y - L.y) / L.ry, t = std::sqrt(ex * ex + ey * ey);
				if (t >= 1.f) continue;
				const float s = L.strength * amp * mask_[i];
				const float u = 1.f - t, k = 1.f + s * u * u; // phi(t) / t
				x += (x - L.x) * (k - 1.f); y += (y - L.y) * (k - 1.f);
			}
			dx_[i] = x; dy_[i] = y;
		}
	}

	bool validate() const {
		const size_t N = rx_.size();
		for (size_t i = 0; i < N; ++i) if (!std::isfinite(dx_[i]) || !std::isfinite(dy_[i])) return false;
		for (size_t t = 0; t < tri_.size(); t += 3) {
			const float a = float(triArea(dx_.data(), dy_.data(), tri_[t], tri_[t + 1], tri_[t + 2]));
			if (a < 0.06f * triRef_[t / 3]) return false;
		}
		for (const auto& c : cell_) {
			const int B = int(c.bnd.size()); double A = 0;
			for (int k = 0; k < B; ++k) { const uint32_t p = c.bnd[size_t(k)], q = c.bnd[size_t((k + 1) % B)]; A += double(dx_[p]) * double(dy_[q]) - double(dx_[q]) * double(dy_[p]); }
			A *= 0.5; const double ratio = A / double(c.rarea);
			if (ratio < 0.20 || ratio > (kind_ == Kind::Lens ? 9.0 : 6.5)) return false;
		}
		return true;
	}

	// Relief shading cue: vertices of compressed material darken (local area ratio of the adjacent triangles); expanded material stays neutral.
	void computeShade() {
		const size_t N = rx_.size(); shade_.assign(N, 1.f); acc_.assign(N, 0.f);
		for (size_t t = 0; t < tri_.size(); t += 3) {
			const float r = std::max(1e-3f, float(triArea(dx_.data(), dy_.data(), tri_[t], tri_[t + 1], tri_[t + 2])) / std::max(1e-6f, triRef_[t / 3]));
			const float l = std::log2(r);
			for (int k = 0; k < 3; ++k) { acc_[tri_[t + k]] += l; }
		}
		for (size_t i = 0; i < N; ++i) { const float l = acc_[i] / std::max(1.f, float(valence_[i])); shade_[i] = l >= 0.f ? 1.f : std::clamp(1.f + 0.34f * l, 0.60f, 1.f); }
	}
	void cellProxies() {
		for (auto& c : cell_) {
			const int B = int(c.bnd.size()); double A = 0, sx = 0, sy = 0;
			for (int k = 0; k < B; ++k) { const uint32_t p = c.bnd[size_t(k)], q = c.bnd[size_t((k + 1) % B)]; A += double(dx_[p]) * double(dy_[q]) - double(dx_[q]) * double(dy_[p]); sx += dx_[p]; sy += dy_[p]; }
			c.area = float(0.5 * A); c.cx = float(sx / B); c.cy = float(sy / B);
		}
	}

	// ---- state -----------------------------------------------------------------------------------------------------------
	struct Wave { float nx = 1, ny = 0, k = 0.01f, omega = 0.5f, phase = 0, amp = 30.f, alpha = 0; };

	float W_ = 1280, H_ = 720; Kind kind_ = Kind::Membrane; Tier tier_ = Tier::Normal; int n_ = 0, segs_ = 1, rings_ = 0; uint64_t seed_ = 1;
	std::vector<float> rx_, ry_, dx_, dy_, u_, v_, mask_, triRef_;
	std::vector<uint8_t> kind_v_, border_; std::vector<float> free_, shade_, acc_; std::vector<uint16_t> valence_;
	std::vector<uint32_t> tri_, seg_, inflOff_; std::vector<uint16_t> infl_;
	std::vector<Cell> cell_;
	std::unordered_map<uint64_t, uint32_t> map_;
	Framing f_;
	uint32_t version_ = 0, uvVersion_ = 0; bool uvDirty_ = false, stateInit_ = false; Kind stateKind_ = Kind::Membrane;
	// episode
	Rng rng_;
	float time_ = 0, env_ = 0, fromEnv_ = 0, stageT_ = 0, stageDur_ = 1, lamCap_ = 1, lambda_ = 1, lastAmp_ = 0; int stage_ = 0; bool relax_ = false;
	std::array<Wave, 3> wave_{}; std::array<V2, 3> blob_{}, blobV_{}; std::array<float, 3> blobR_{};
	float qx_ = 0, qy_ = 0, qT_ = 0, qDur_ = 1; V2 qFrom_, qTo_;
	std::array<LensField, 2> lens_{}; int fields_ = 1;
	std::array<V2, 2> lensFrom_{}, lensTo_{}, rTarget_{}; std::array<float, 2> lensT_{}, lensDur_{}, lensDwell_{}, lensPow_{}; std::array<bool, 2> travel_{};
};

} // namespace morpho
