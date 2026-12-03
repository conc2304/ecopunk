#pragma once
// Symmetry Lattice: a stationary rectangular grid; every tile samples the SAME crop of the video, reflected by
// two independent bits (FlipX / FlipY) inside that crop. A seeded pattern director evolves the orientation map
// by discrete group operations (toggle one bit over a row, column or rectangle), never per-frame randomness.
// Reflection is applied by the tile's affine map, so UVs are never interpolated through zero.
// Evolution is paced in elapsed time x rate. No GL, no HUD types beyond Schematic.
#include "SymbioticModes.h"
#include "SymbioticReflect.h"

#include <algorithm>
#include <array>
#include <vector>

namespace symbio {

struct LatticeMode {
	static constexpr int kMaxCols = 8, kMaxRows = 6, kMaxCells = kMaxCols * kMaxRows;
	static constexpr int kDensities = 3;
	static constexpr int kColsFor[kDensities] = {4, 6, 8};
	static constexpr int kRowsFor[kDensities] = {3, 4, 6};
	static constexpr int kRates = 8;
	static constexpr float kCropHeight = 0.62f; // curated: fraction of source height seen by every tile
	static float rateFor(int i) { return 0.25f * float(std::clamp(i, 0, kRates - 1) + 1); } // 0.25 .. 2.0
	static constexpr float kDwellMin = 5.f, kDwellMax = 12.f, kTransMin = 1.f, kTransMax = 2.f;

	enum Family { AltColumns = 0, AltRows, Checker, Blocks, Deviations, kFamilies };
	static const char* familyName(int f) {
		static const char* n[kFamilies] = {"ALT COLS", "ALT ROWS", "CHECKER", "BLOCKS", "DEVIATION"};
		return n[std::clamp(f, 0, kFamilies - 1)];
	}

	struct GroupOp {
		int bit = 0;            // 0 FlipX, 1 FlipY
		int c0 = 0, r0 = 0, c1 = 0, r1 = 0; // inclusive cell rectangle
		float at = 0.f;         // transition-time (rate-scaled seconds) at which it commits
		bool done = false;
	};

	int density = 1;      // requested/applied: 0 sparse, 1 medium, 2 dense
	float rate = 1.f;
	int cols = 6, rows = 4;
	std::array<uint8_t, kMaxCells> current{}, target{};
	std::vector<GroupOp> ops;
	int family = Checker;
	bool transitioning = false;
	float dwellLeft = 6.f, transT = 0.f, transDur = 1.5f; // rate-scaled seconds
	float clock = 0.f;
	int rebuilds = 0, transitionsCompleted = 0;
	Rng rng{1};
	float phaseA = 0.f, phaseB = 0.f; // crop drift phases

	LatticeMode() { ops.reserve(2 * kMaxCells); seed(1); }

	int cells() const { return cols * rows; }
	int idx(int c, int r) const { return r * cols + c; }

	// ------------------------------------------------------------------------------------------ patterns
	// A coherent map for a family. `p`,`q` are parity offsets, `bw`,`bh` block sizes.
	void pattern(int fam, std::array<uint8_t, kMaxCells>& m, Rng& g) const {
		const int p = g.below(2), q = g.below(2);
		for (int r = 0; r < rows; ++r)
			for (int c = 0; c < cols; ++c) {
				int x = 0, y = 0;
				switch (fam) {
					case AltColumns: x = (c + p) & 1; break;
					case AltRows: y = (r + q) & 1; break;
					case Checker: x = (c + p) & 1; y = (r + q) & 1; break;
					default: break;
				}
				m[size_t(idx(c, r))] = uint8_t(x | (y << 1));
			}
		if (fam == Blocks) {
			const int bw = (cols >= 6 && g.below(2)) ? cols / 2 : 2, bh = rows <= 3 ? 1 : (g.below(2) ? 2 : rows / 2);
			for (int r = 0; r < rows; ++r)
				for (int c = 0; c < cols; ++c)
					m[size_t(idx(c, r))] = uint8_t((((c / bw) + p) & 1) | ((((r / bh) + q) & 1) << 1));
		}
	}
	// Sparse local deviations from a coherent base: 1-3 single cells / 1x2 blocks toggled in one bit.
	void deviate(std::array<uint8_t, kMaxCells>& m, Rng& g) const {
		const int n = 1 + g.below(3);
		for (int i = 0; i < n; ++i) {
			const int c = g.below(cols), r = g.below(rows), bit = 1 << g.below(2);
			const bool wide = g.below(2) == 0;
			m[size_t(idx(c, r))] ^= uint8_t(bit);
			if (wide && c + 1 < cols) m[size_t(idx(c + 1, r))] ^= uint8_t(bit);
		}
	}
	bool sameMap(const std::array<uint8_t, kMaxCells>& a, const std::array<uint8_t, kMaxCells>& b) const {
		for (int i = 0; i < cells(); ++i) if (a[size_t(i)] != b[size_t(i)]) return false;
		return true;
	}

	// Number of horizontally/vertically adjacent pairs whose shared source edge matches, and the total.
	void coherence(const std::array<uint8_t, kMaxCells>& m, int& ok, int& total) const {
		ok = total = 0;
		for (int r = 0; r < rows; ++r)
			for (int c = 0; c < cols; ++c) {
				const int o = m[size_t(idx(c, r))];
				if (c + 1 < cols) {
					const int n = m[size_t(idx(c + 1, r))];
					++total;
					ok += (flipsX(o) != flipsX(n)) && (flipsY(o) == flipsY(n));
				}
				if (r + 1 < rows) {
					const int n = m[size_t(idx(c, r + 1))];
					++total;
					ok += (flipsY(o) != flipsY(n)) && (flipsX(o) == flipsX(n));
				}
			}
	}
	// Of the COMMITTED orientation (what is drawn).
	float coherenceFraction() const {
		int ok, total;
		coherence(current, ok, total);
		return total ? float(ok) / float(total) : 1.f;
	}

	// ------------------------------------------------------------------------------------------ evolution
	void seed(uint32_t s) {
		rng = Rng(s ^ 0x1A771CEu);
		phaseA = rng.range(0.f, 2.f * kPi);
		phaseB = rng.range(0.f, 2.f * kPi);
		clock = 0.f;
		rebuild();
	}
	// Density change / reseed: only the orientation state is rebuilt; a curated coherent starting pattern.
	void setDensity(int d) {
		d = std::clamp(d, 0, kDensities - 1);
		if (d == density && cols == kColsFor[d]) return;
		density = d;
		rebuild();
	}
	void setRate(float r) { rate = std::clamp(r, 0.25f, 2.f); }
	void rebuild() {
		cols = kColsFor[density];
		rows = kRowsFor[density];
		static const int start[3] = {Checker, AltColumns, AltRows};
		family = start[rng.below(3)];
		pattern(family, current, rng);
		target = current;
		ops.clear();
		transitioning = false;
		transT = 0.f;
		dwellLeft = rng.range(6.f, 8.f);
		++rebuilds;
	}

	// Greedy cover of a boolean diff grid by all-ones rectangles, largest first.
	void decompose(std::array<uint8_t, kMaxCells>& diff, int bit) {
		for (;;) {
			int best = 0, bc0 = 0, br0 = 0, bc1 = 0, br1 = 0;
			for (int r0 = 0; r0 < rows; ++r0)
				for (int c0 = 0; c0 < cols; ++c0)
					for (int r1 = r0; r1 < rows; ++r1)
						for (int c1 = c0; c1 < cols; ++c1) {
							bool full = true;
							for (int r = r0; full && r <= r1; ++r)
								for (int c = c0; c <= c1; ++c)
									if (!diff[size_t(idx(c, r))]) { full = false; break; }
							const int area = (r1 - r0 + 1) * (c1 - c0 + 1);
							if (full && area > best) { best = area; bc0 = c0; br0 = r0; bc1 = c1; br1 = r1; }
						}
			if (!best) return;
			for (int r = br0; r <= br1; ++r)
				for (int c = bc0; c <= bc1; ++c) diff[size_t(idx(c, r))] = 0;
			GroupOp op;
			op.bit = bit;
			op.c0 = bc0; op.r0 = br0; op.c1 = bc1; op.r1 = br1;
			ops.push_back(op);
		}
	}

	void beginTransition() {
		std::array<uint8_t, kMaxCells> next{};
		for (int attempt = 0; attempt < 8; ++attempt) {
			int fam = rng.below(kFamilies);
			if (fam == family && attempt < 6) fam = (fam + 1 + rng.below(kFamilies - 1)) % kFamilies;
			if (fam == Deviations) {
				pattern(rng.below(2) ? Checker : AltColumns, next, rng);
				deviate(next, rng);
			} else {
				pattern(fam, next, rng);
			}
			if (!sameMap(next, current)) { family = fam; break; }
			if (attempt == 7) { pattern(Checker, next, rng); next[0] ^= 1; family = Deviations; }
		}
		target = next;
		ops.clear();
		for (int bit = 0; bit < 2; ++bit) {
			std::array<uint8_t, kMaxCells> diff{};
			for (int i = 0; i < cells(); ++i) diff[size_t(i)] = ((current[size_t(i)] ^ target[size_t(i)]) >> bit) & 1;
			decompose(diff, bit);
		}
		// An ordered sweep: left to right, then top to bottom.
		std::stable_sort(ops.begin(), ops.end(), [](const GroupOp& a, const GroupOp& b) { return a.c0 != b.c0 ? a.c0 < b.c0 : a.r0 < b.r0; });
		transDur = rng.range(kTransMin, kTransMax);
		const int n = int(ops.size());
		for (int i = 0; i < n; ++i) ops[size_t(i)].at = transDur * 0.85f * float(i) / float(std::max(1, n));
		transT = 0.f;
		transitioning = !ops.empty();
		if (!transitioning) dwellLeft = rng.range(kDwellMin, kDwellMax);
	}

	void commit(GroupOp& op) {
		for (int r = op.r0; r <= op.r1; ++r)
			for (int c = op.c0; c <= op.c1; ++c) current[size_t(idx(c, r))] ^= uint8_t(1 << op.bit);
		op.done = true;
	}

	void update(float dt) {
		clock += dt;
		const float s = dt * rate;
		if (!transitioning) {
			dwellLeft -= s;
			if (dwellLeft <= 0.f) beginTransition();
			return;
		}
		transT += s;
		for (auto& op : ops) if (!op.done && op.at <= transT) commit(op);
		if (transT >= transDur) {
			for (auto& op : ops) if (!op.done) commit(op);
			transitioning = false;
			++transitionsCompleted;
			dwellLeft = rng.range(kDwellMin, kDwellMax);
		}
	}

	// Cells with a not-yet-committed operation.
	int pendingCells(std::array<uint8_t, kMaxCells>* mask = nullptr) const {
		std::array<uint8_t, kMaxCells> m{};
		for (const auto& op : ops) {
			if (op.done) continue;
			for (int r = op.r0; r <= op.r1; ++r)
				for (int c = op.c0; c <= op.c1; ++c) m[size_t(idx(c, r))] = 1;
		}
		int n = 0;
		for (int i = 0; i < cells(); ++i) n += m[size_t(i)];
		if (mask) *mask = m;
		return n;
	}

	// ------------------------------------------------------------------------------------------ rendering
	struct Crop { float x0, y0, w, h; };
	// The one crop every tile samples. Aspect equals the tile aspect (no stretch); centre drifts slowly inside bounds.
	Crop crop() const {
		const float tw = kAspect / float(cols), th = 1.f / float(rows);
		const float h = kCropHeight, w = h * tw / th;
		const float mx = std::max(0.f, kAspect - w) * 0.5f, my = std::max(0.f, 1.f - h) * 0.5f;
		const float cx = kAspect * 0.5f + mx * 0.9f * std::sin(clock * 0.105f + phaseA);
		const float cy = 0.5f + my * 0.9f * std::sin(clock * 0.071f + phaseB);
		return {cx - w * 0.5f, cy - h * 0.5f, w, h};
	}
	// destination -> source map of a tile with orientation `o` over [x0,x1]x[y0,y1].
	static Affine tileMap(const Crop& k, int o, float x0, float y0, float x1, float y1) {
		const float sx = k.w / (x1 - x0), sy = k.h / (y1 - y0);
		Affine a;
		a.a = flipsX(o) ? -sx : sx;
		a.tx = flipsX(o) ? k.x0 + k.w + x0 * sx : k.x0 - x0 * sx;
		a.d = flipsY(o) ? -sy : sy;
		a.ty = flipsY(o) ? k.y0 + k.h + y0 * sy : k.y0 - y0 * sy;
		return a;
	}
	float edgeX(int c) const { return c >= cols ? kAspect : kAspect * float(c) / float(cols); }
	float edgeY(int r) const { return r >= rows ? 1.f : float(r) / float(rows); }

	void emit(Frame& f) const {
		const Crop k = crop();
		for (int r = 0; r < rows; ++r)
			for (int c = 0; c < cols; ++c) {
				const float x0 = edgeX(c), x1 = edgeX(c + 1), y0 = edgeY(r), y1 = edgeY(r + 1);
				f.rect(x0, y0, x1, y1, tileMap(k, current[size_t(idx(c, r))], x0, y0, x1, y1), {1.f});
			}
	}

	void describe(Schematic& s) const {
		int ok, total;
		coherence(current, ok, total);
		const int pend = pendingCells();
		s.begin(fmt("LATTICE %dX%d  ", cols, rows) + familyName(family),
			transitioning ? fmt("FLIP %d CHG %d ", int(std::count_if(ops.begin(), ops.end(), [](const GroupOp& o) { return o.done; })), pend) + fmt("COH %d%%", total ? int(std::lround(100.f * float(ok) / float(total))) : 100)
						  : fmt("DWELL %d S  ", std::max(0, int(std::ceil(dwellLeft / std::max(rate, 0.25f))))) + fmt("COH %d%%", total ? int(std::lround(100.f * float(ok) / float(total))) : 100));
		std::array<uint8_t, kMaxCells> mask{};
		pendingCells(&mask);
		for (int r = 0; r < rows; ++r)
			for (int c = 0; c < cols; ++c) {
				const float x0 = edgeX(c), x1 = edgeX(c + 1), y0 = edgeY(r), y1 = edgeY(r + 1);
				const float size = std::min(x1 - x0, y1 - y0) * 0.5f;
				cornerGlyph(s, current[size_t(idx(c, r))], (x0 + x1) * 0.5f - size * 0.5f, (y0 + y1) * 0.5f - size * 0.5f, size, Schematic::Primary, 0.9f);
				if (mask[size_t(idx(c, r))]) s.box('O', Schematic::Accent, 1.f, x0 + 0.01f, y0 + 0.01f, x1 - 0.01f, y1 - 0.01f);
			}
	}
};

} // namespace symbio
