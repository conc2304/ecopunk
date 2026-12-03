#pragma once

// BlobCalibrationSearch — which detector preset to try next, one trial per clip loop, driven by the last trial's score.
//
// The offline ingest searches 60-75 candidates in parallel and keeps the best. On the device one candidate can run per
// loop, so the search steers: the score says WHY a trial was out of range (no blobs, too many, or unstable), which gives
// a direction, and the search bisects along it.
//
//   trial 1  the production default. In range -> done ("acceptable, move on").
//   stage 1  bisect the detector threshold (12 steps, so about 4 trials), steered by the verdict.
//   stage 2  bisect the minimum blob area the same way.
//   stage 3  probe single steps (dilate, erode, max area, threshold) around the best so far.
//   stops    at the first in-range trial, when the trial budget is spent, or when nothing new is left to try. The best
//            trial wins; a challenger must beat it by kReplaceMargin so measurement noise cannot flip the choice.
//
// State is plain data (toJson/fromJson), so a restart continues where it stopped. OpenFrameworks-free.

#include "BlobCalibrationScore.h"

#include "nlohmann/json.hpp"

#include <array>
#include <set>
#include <string>
#include <vector>

namespace blobcal {

// The detector fields calibration tunes (tracker settings stay production defaults). Grids as in blobcal.py SPACE.
struct Candidate {
	int threshold = 40;
	int dilateIterations = 2;
	int erodeIterations = 1;
	double minBlobAreaNormalized = 0.0008;
	double maxBlobAreaNormalized = 0.35;
};

namespace space {
constexpr std::array<int, 12> kThreshold = { 1, 2, 4, 7, 12, 16, 21, 30, 40, 50, 70, 94 };
constexpr std::array<int, 3> kDilate = { 0, 1, 2 };
constexpr std::array<int, 2> kErode = { 0, 1 };
constexpr std::array<double, 6> kMinArea = { 0.0001, 0.0008, 0.002, 0.004, 0.008, 0.014 };
constexpr std::array<double, 5> kMaxArea = { 0.05, 0.2, 0.35, 0.5, 0.7 };
} // namespace space

enum class Verdict { Fine, Sparse, Dense, Noisy, Mixed };

// Why a trial was out of range. Sparse: too few/no blobs (loosen). Dense/Noisy: too many or unstable (tighten).
inline Verdict verdictOf(const Score & sc, const Summary & su) {
	auto ex = [&](const char * k) { auto it = sc.excess.find(k); return it != sc.excess.end() && it->second > 0; };
	if (sc.dead()) return Verdict::Sparse; // no tracks at all: short lifetimes and the like are consequences, not causes
	const bool sparse = ex("longestZeroRunS") || ex("missedBusy");
	const bool dense = ex("tracksP50") || ex("tracksP95") || ex("occupancyP50") || su.atMaxBlobsFraction > 0.5;
	const bool noisy = ex("lifetimeP50") || ex("birthsPerMinute") || ex("trackCountFlicker");
	if (sparse && dense) return Verdict::Mixed;
	if (sparse) return Verdict::Sparse; // gaps with fragmented tracks still means too tight
	if (dense) return Verdict::Dense;
	if (noisy) return Verdict::Noisy;
	if (ex("trackingRho")) { // blobs do not follow the clip's motion, and nothing else says which way to go
		if (su.occupancyP50 >= 0.4) return Verdict::Dense;       // everything covered all the time
		if (su.tracksP50 <= 1.0 || su.occupancyP50 <= 0.05) return Verdict::Sparse;
		return Verdict::Mixed;
	}
	return Verdict::Fine;
}

class Search {
public:
	static constexpr int kDefaultBudget = 12;
	static constexpr double kReplaceMargin = 0.1; // a challenger must beat the best by this much

	struct Idx {
		int t = 8, d = 2, e = 1, mn = 1, mx = 2; // the production default's positions in space::*
		bool operator==(const Idx & o) const { return t == o.t && d == o.d && e == o.e && mn == o.mn && mx == o.mx; }
		bool operator<(const Idx & o) const {
			return std::array<int, 5>{ t, d, e, mn, mx } < std::array<int, 5>{ o.t, o.d, o.e, o.mn, o.mx };
		}
	};
	struct Trial {
		Idx idx;
		double score = 0;
		bool inRange = false;
		Verdict verdict = Verdict::Fine;
		std::string confidence;
	};

	explicit Search(int budget = kDefaultBudget) : budget_(budget) {}

	static Candidate toCandidate(const Idx & i) {
		Candidate c;
		c.threshold = space::kThreshold[i.t];
		c.dilateIterations = space::kDilate[i.d];
		c.erodeIterations = space::kErode[i.e];
		c.minBlobAreaNormalized = space::kMinArea[i.mn];
		c.maxBlobAreaNormalized = space::kMaxArea[i.mx];
		return c;
	}

	bool settled() const { return settled_; }
	bool settledInRange() const { return settled_ && inRange_; }
	int trialsDone() const { return static_cast<int>(trials_.size()); }
	int budget() const { return budget_; }
	const std::vector<Trial> & trials() const { return trials_; }
	// The preset to run in the next trial (meaningless once settled()).
	Candidate next() const { return toCandidate(next_); }
	// The preset to play: the best trial so far (the production default before any trial).
	Candidate best() const { return toCandidate(bestIdx_ >= 0 ? trials_[bestIdx_].idx : Idx()); }
	const Trial * bestTrial() const { return bestIdx_ >= 0 ? &trials_[bestIdx_] : nullptr; }

	void report(const Score & sc, const Summary & su) {
		if (settled_) return;
		Trial t;
		t.idx = next_;
		t.score = sc.total;
		t.inRange = sc.inRange();
		t.verdict = verdictOf(sc, su);
		t.confidence = confidence(sc);
		trials_.push_back(t);
		tried_.insert(t.idx);
		const int last = static_cast<int>(trials_.size()) - 1;
		if (bestIdx_ < 0 || t.score < trials_[bestIdx_].score - kReplaceMargin) bestIdx_ = last;
		if (t.inRange) { // acceptable: move on
			bestIdx_ = last;
			settled_ = inRange_ = true;
			return;
		}
		if (trialsDone() >= budget_ || !advance(t)) settled_ = true;
	}

	nlohmann::json toJson() const {
		nlohmann::json j;
		j["budget"] = budget_;
		j["settled"] = settled_;
		j["inRange"] = inRange_;
		j["stage"] = static_cast<int>(stage_);
		j["thBracket"] = { thLo_, thHi_ };
		j["mnBracket"] = { mnLo_, mnHi_ };
		j["next"] = idxJson(next_);
		j["best"] = bestIdx_;
		j["trials"] = nlohmann::json::array();
		for (const Trial & t : trials_) {
			nlohmann::json e;
			e["idx"] = idxJson(t.idx);
			e["score"] = t.score;
			e["inRange"] = t.inRange;
			e["verdict"] = static_cast<int>(t.verdict);
			e["confidence"] = t.confidence;
			const Candidate c = toCandidate(t.idx);
			e["candidate"] = { { "threshold", c.threshold }, { "dilateIterations", c.dilateIterations }, { "erodeIterations", c.erodeIterations },
				{ "minBlobAreaNormalized", c.minBlobAreaNormalized }, { "maxBlobAreaNormalized", c.maxBlobAreaNormalized } };
			j["trials"].push_back(e);
		}
		return j;
	}

	// False (and *this unchanged) when the document is not a state this version wrote.
	bool fromJson(const nlohmann::json & j) {
		try {
			Search s(j.at("budget").get<int>());
			s.settled_ = j.at("settled").get<bool>();
			s.inRange_ = j.at("inRange").get<bool>();
			s.stage_ = static_cast<Stage>(j.at("stage").get<int>());
			s.thLo_ = j.at("thBracket").at(0).get<int>();
			s.thHi_ = j.at("thBracket").at(1).get<int>();
			s.mnLo_ = j.at("mnBracket").at(0).get<int>();
			s.mnHi_ = j.at("mnBracket").at(1).get<int>();
			if (!idxFrom(j.at("next"), s.next_)) return false;
			s.bestIdx_ = j.at("best").get<int>();
			for (const nlohmann::json & e : j.at("trials")) {
				Trial t;
				if (!idxFrom(e.at("idx"), t.idx)) return false;
				t.score = e.at("score").get<double>();
				t.inRange = e.at("inRange").get<bool>();
				t.verdict = static_cast<Verdict>(e.at("verdict").get<int>());
				t.confidence = e.at("confidence").get<std::string>();
				s.trials_.push_back(t);
				s.tried_.insert(t.idx);
			}
			if (s.bestIdx_ >= static_cast<int>(s.trials_.size()) || (s.bestIdx_ < 0 && !s.trials_.empty())) return false;
			*this = s;
			return true;
		} catch (const nlohmann::json::exception &) {
			return false;
		}
	}

private:
	enum class Stage { Threshold = 0, MinArea = 1, Neighbours = 2 };

	static nlohmann::json idxJson(const Idx & i) { return { i.t, i.d, i.e, i.mn, i.mx }; }
	static bool idxFrom(const nlohmann::json & j, Idx & i) {
		if (!j.is_array() || j.size() != 5) return false;
		i.t = j[0]; i.d = j[1]; i.e = j[2]; i.mn = j[3]; i.mx = j[4];
		return i.t >= 0 && i.t < static_cast<int>(space::kThreshold.size()) && i.d >= 0 && i.d < static_cast<int>(space::kDilate.size())
			&& i.e >= 0 && i.e < static_cast<int>(space::kErode.size()) && i.mn >= 0 && i.mn < static_cast<int>(space::kMinArea.size())
			&& i.mx >= 0 && i.mx < static_cast<int>(space::kMaxArea.size());
	}

	const Idx & bestIdxValue() const { return trials_[bestIdx_ >= 0 ? bestIdx_ : 0].idx; }

	// Sets next_ and returns true, or false when there is nothing new to try.
	bool advance(const Trial & last) {
		for (int guard = 0; guard < 4; guard++) { // each stage hands over at most once
			if (stage_ == Stage::Threshold) {
				if (last.verdict == Verdict::Mixed || last.verdict == Verdict::Fine) { stage_ = Stage::MinArea; enterMinArea(); continue; }
				// Sparse: the answer is below this threshold. Dense/Noisy: above it.
				if (last.verdict == Verdict::Sparse) thHi_ = std::min(thHi_, last.idx.t - 1);
				else thLo_ = std::max(thLo_, last.idx.t + 1);
				Idx n = bestIdxValue();
				if (bisect(thLo_, thHi_, [&](int v) { Idx c = n; c.t = v; return c; }, n)) { next_ = n; return true; }
				stage_ = Stage::MinArea;
				enterMinArea();
				continue;
			}
			if (stage_ == Stage::MinArea) {
				if (last.verdict == Verdict::Mixed || last.verdict == Verdict::Fine) { stage_ = Stage::Neighbours; continue; }
				if (last.idx.t == bestIdxValue().t) { // only a trial at the settled threshold says anything about min area
					if (last.verdict == Verdict::Sparse) mnHi_ = std::min(mnHi_, last.idx.mn - 1);
					else mnLo_ = std::max(mnLo_, last.idx.mn + 1);
				}
				Idx n = bestIdxValue();
				if (bisect(mnLo_, mnHi_, [&](int v) { Idx c = n; c.mn = v; return c; }, n)) { next_ = n; return true; }
				stage_ = Stage::Neighbours;
				continue;
			}
			return nextNeighbour();
		}
		return false;
	}

	// Entering min-area: the best trial's verdict gives the first direction.
	void enterMinArea() {
		mnLo_ = 0;
		mnHi_ = static_cast<int>(space::kMinArea.size()) - 1;
		const Trial & b = trials_[bestIdx_ >= 0 ? bestIdx_ : 0];
		if (b.verdict == Verdict::Sparse) mnHi_ = b.idx.mn - 1;
		else if (b.verdict == Verdict::Dense || b.verdict == Verdict::Noisy) mnLo_ = b.idx.mn + 1;
	}

	// The untried point nearest the middle of [lo,hi]; false when the bracket is empty or fully tried.
	template <class Make>
	bool bisect(int lo, int hi, Make make, Idx & out) const {
		if (lo > hi) return false;
		const int mid = (lo + hi) / 2;
		for (int off = 0; off <= hi - lo; off++) {
			for (int sign : { 0, 1, -1 }) {
				const int v = mid + sign * off;
				if (v < lo || v > hi || (off == 0 && sign != 0)) continue;
				const Idx c = make(v);
				if (!tried_.count(c)) { out = c; return true; }
			}
		}
		return false;
	}

	bool nextNeighbour() {
		const Idx b = bestIdxValue();
		auto tryIdx = [&](Idx c) {
			if (tried_.count(c)) return false;
			next_ = c;
			return true;
		};
		// dilate and erode first (they reshape blobs), then the max area, then a last threshold step each way.
		for (int dd : { -1, 1 }) { Idx c = b; c.d += dd; if (c.d >= 0 && c.d < static_cast<int>(space::kDilate.size()) && tryIdx(c)) return true; }
		for (int dd : { -1, 1 }) { Idx c = b; c.e += dd; if (c.e >= 0 && c.e < static_cast<int>(space::kErode.size()) && tryIdx(c)) return true; }
		for (int dd : { -1, 1 }) { Idx c = b; c.mx += dd; if (c.mx >= 0 && c.mx < static_cast<int>(space::kMaxArea.size()) && tryIdx(c)) return true; }
		for (int dd : { -1, 1 }) { Idx c = b; c.t += dd; if (c.t >= 0 && c.t < static_cast<int>(space::kThreshold.size()) && tryIdx(c)) return true; }
		return false;
	}

	int budget_;
	bool settled_ = false, inRange_ = false;
	Stage stage_ = Stage::Threshold;
	int thLo_ = 0, thHi_ = static_cast<int>(space::kThreshold.size()) - 1;
	int mnLo_ = 0, mnHi_ = static_cast<int>(space::kMinArea.size()) - 1;
	Idx next_;
	int bestIdx_ = -1;
	std::vector<Trial> trials_;
	std::set<Idx> tried_;
};

} // namespace blobcal
