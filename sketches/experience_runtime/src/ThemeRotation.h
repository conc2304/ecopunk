#pragma once

// ============================================================================
// ThemeRotation.h — per-collection theme rotation (OF-free, header-only; covered by
// test/theme_rotation_tests.cpp).
//
// Four collections (stable theme IDs): Skins-Light, Skins-Dark, Minimal-Light, Minimal-Dark.
// Each keeps its members, the CURRENT scheduled pick, the epoch of the period start that pick
// was drawn for (the "stamp"), and the shuffle bag (members not yet played this cycle).
//
// The rule that keeps startup and Resume from advancing the rotation:
//   scheduledPick(state, ..., periodStamp, slot, ...) is IDEMPOTENT within a period and slot. It draws
//   only when the stored stamp differs from the current period's start (an actual changeover, or the
//   first resolution after a missed one) or, with interval shuffle on, when the slot (the number of
//   whole intervals since the period began) has moved on. Restart within the same period and slot,
//   Resume schedule, and Use now never change either, so they restore the pick instead of drawing.
//   Shuffle off => slot is always 0 and only a changeover draws.
// ============================================================================

#include <algorithm>
#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rotation {

constexpr int kCollectionCount = 4;       // see appearance::collectionIndex()
constexpr size_t kMaxMembers = 64;

struct CollectionState {
	std::vector<std::string> members; // empty == not seeded yet
	std::string pick;                 // the scheduled pick of the stamped period ("" = none yet)
	long long stamp = 0;              // epoch of the start of the period `pick` was drawn for
	long long slot = 0;               // interval-shuffle slot within that period when drawn (always 0 while shuffle is off)
	std::vector<std::string> bag;     // members still to play before the cycle repeats

	bool operator==(const CollectionState& o) const {
		return members == o.members && pick == o.pick && stamp == o.stamp && slot == o.slot && bag == o.bag;
	}
};

// Uniform index in [0, n). Injected so tests are deterministic.
using IndexSource = std::function<size_t(size_t)>;

inline bool contains(const std::vector<std::string>& v, const std::string& id) {
	return std::find(v.begin(), v.end(), id) != v.end();
}

// Members that are installed (present in `available`), in member order.
inline std::vector<std::string> eligible(const CollectionState& s, const std::vector<std::string>& available) {
	std::vector<std::string> out;
	for (const auto& m : s.members) if (contains(available, m) && !contains(out, m)) out.push_back(m);
	return out;
}

// The scheduled theme for the period that started at `periodStamp`. "" when no member is installed
// (the caller then uses the existing scheduled fallback). `drew` reports whether state advanced.
inline std::string scheduledPick(CollectionState& s, const std::vector<std::string>& available, long long periodStamp,
	long long slot, const IndexSource& index, bool* drew = nullptr) {
	if (drew) *drew = false;
	const auto el = eligible(s, available);
	if (el.empty()) return std::string();
	// Same period: restore (an installed pick stays even if it was edited out of the members meanwhile,
	// so editing a collection never changes what is on screen).
	if (!s.pick.empty() && s.stamp == periodStamp && s.slot == slot && contains(available, s.pick)) return s.pick;
	// A real changeover: one member always wins; several shuffle through every member before repeating.
	std::vector<std::string> bag;
	for (const auto& b : s.bag) if (contains(el, b) && !contains(bag, b)) bag.push_back(b);
	if (bag.empty()) bag = el; // new cycle
	size_t at = bag.size() == 1 ? 0 : index(bag.size()) % bag.size();
	if (bag.size() > 1 && el.size() > 1 && bag[at] == s.pick) { // never the same theme twice in a row across the cycle seam
		at = (at + 1 + index(bag.size() - 1) % (bag.size() - 1)) % bag.size();
	}
	s.pick = bag[at];
	bag.erase(bag.begin() + long(at));
	s.bag = bag;
	s.stamp = periodStamp;
	s.slot = slot; // one draw per slot: downtime or a long hold never causes a burst of catch-up draws
	if (drew) *drew = true;
	return s.pick;
}

// Membership edits keep the current pick (and so the current look) untouched.
// canRemove: at least one OTHER installed member must remain.
inline bool canRemove(const CollectionState& s, const std::string& id, const std::vector<std::string>& available) {
	auto el = eligible(s, available);
	el.erase(std::remove(el.begin(), el.end(), id), el.end());
	return !el.empty();
}
inline bool addMember(CollectionState& s, const std::string& id) {
	if (contains(s.members, id) || s.members.size() >= kMaxMembers) return false;
	s.members.push_back(id);
	// Joins a cycle already in progress (non-empty bag). With an empty bag the next draw starts a NEW cycle that
	// refills with every member, so a member added to a seeded collection does not push the others out of turn.
	if (!s.bag.empty() && !contains(s.bag, id) && id != s.pick) s.bag.push_back(id);
	return true;
}
inline bool removeMember(CollectionState& s, const std::string& id, const std::vector<std::string>& available) {
	if (!contains(s.members, id) || !canRemove(s, id, available)) return false;
	s.members.erase(std::remove(s.members.begin(), s.members.end(), id), s.members.end());
	s.bag.erase(std::remove(s.bag.begin(), s.bag.end(), id), s.bag.end());
	return true;
}

} // namespace rotation
