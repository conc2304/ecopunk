// Theme rotation (../src/ThemeRotation.h). Pure; no OF.
#include "ThemeRotation.h"

#include <iostream>
#include <map>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
void check(bool ok, const char* what, int line) {
	++g_total;
	if (!ok) { ++g_failures; std::cout << "FAIL line " << line << ": " << what << "\n"; }
}
#define CHECK(e) check((e), #e, __LINE__)

using namespace rotation;
// Deterministic "random": a repeating script of indices.
struct Script {
	std::vector<size_t> v; size_t i = 0;
	size_t operator()(size_t n) { const size_t r = v.empty() ? 0 : v[i++ % v.size()]; return r % n; }
};
const std::vector<std::string> kAvail = {"a", "b", "c", "d", "other"};
} // namespace

int main() {
	// One member always wins, every period, however often it is asked.
	{
		CollectionState s; s.members = {"a"};
		Script r{{0}};
		CHECK(scheduledPick(s, kAvail, 100, 0, std::ref(r)) == "a");
		CHECK(scheduledPick(s, kAvail, 200, 0, std::ref(r)) == "a" && scheduledPick(s, kAvail, 300, 0, std::ref(r)) == "a");
	}
	// Idempotent within a period: restart / Resume (same stamp) restore the pick, never advance it.
	{
		CollectionState s; s.members = {"a", "b"};
		Script r{{0}};
		bool drew = false;
		const std::string first = scheduledPick(s, kAvail, 1000, 0, std::ref(r), &drew);
		CHECK(drew && !first.empty());
		const CollectionState after = s;
		for (int i = 0; i < 5; ++i) { CHECK(scheduledPick(s, kAvail, 1000, 0, std::ref(r), &drew) == first && !drew); }
		CHECK(s == after); // progress (bag, stamp) untouched
		// The next period's changeover selects the OTHER member.
		const std::string second = scheduledPick(s, kAvail, 2000, 0, std::ref(r), &drew);
		CHECK(drew && second != first && (second == "a" || second == "b"));
		// ... and the one after that starts a new cycle, again not repeating the last pick.
		const std::string third = scheduledPick(s, kAvail, 3000, 0, std::ref(r), &drew);
		CHECK(drew && third != second);
	}
	// Shuffle through every eligible theme before repeating, for any random sequence.
	for (size_t seed = 0; seed < 12; ++seed) {
		CollectionState s; s.members = {"a", "b", "c", "d"};
		Script r{{seed, seed + 3, seed * 7 + 1, seed + 2}};
		std::string prev;
		for (int cycle = 0; cycle < 3; ++cycle) {
			std::set<std::string> seen;
			for (int k = 0; k < 4; ++k) {
				const std::string p = scheduledPick(s, kAvail, 1000 + cycle * 10 + k, 0, std::ref(r));
				CHECK(seen.insert(p).second); // no repeat inside a cycle
				CHECK(p != prev);             // and never twice in a row across the seam
				prev = p;
			}
			CHECK(seen.size() == 4);
		}
	}
	// Unavailable IDs: ignored; none installed -> "" so the caller uses the existing scheduled fallback.
	{
		CollectionState s; s.members = {"gone", "a"};
		Script r{{0}};
		CHECK(scheduledPick(s, kAvail, 10, 0, std::ref(r)) == "a");
		CollectionState t; t.members = {"gone", "alsogone"};
		CHECK(scheduledPick(t, kAvail, 10, 0, std::ref(r)).empty() && t.pick.empty());
	}
	// Seeded collection + a second member enabled: BOTH get a turn in the first cycle, whatever the random source.
	for (size_t seed = 0; seed < 6; ++seed) {
		CollectionState s; s.members = {"a"};            // seeded with its existing scheduled choice, nothing drawn yet
		CHECK(addMember(s, "b") && s.bag.empty());
		Script r{{seed, seed + 1}};
		const std::string p1 = scheduledPick(s, kAvail, 100, 0, std::ref(r));
		const std::string p2 = scheduledPick(s, kAvail, 200, 0, std::ref(r));
		CHECK(p1 != p2 && (p1 == "a" || p1 == "b") && (p2 == "a" || p2 == "b")); // the next changeover selects the other one
	}
	// Interval shuffle: a new slot inside the SAME period draws once; the same slot restores; one draw per slot.
	{
		CollectionState s; s.members = {"a", "b", "c"};
		Script r{{0, 1, 2}};
		bool drew = false;
		const std::string s0 = scheduledPick(s, kAvail, 5000, 0, std::ref(r), &drew);
		CHECK(drew);
		CHECK(scheduledPick(s, kAvail, 5000, 0, std::ref(r), &drew) == s0 && !drew);  // same slot: restore
		const std::string s1 = scheduledPick(s, kAvail, 5000, 1, std::ref(r), &drew);
		CHECK(drew && s1 != s0 && s.stamp == 5000 && s.slot == 1);                     // next slot, same period: one draw
		// Skipping several slots (downtime / a hold) draws ONCE, not once per skipped slot.
		const CollectionState before = s;
		const std::string s5 = scheduledPick(s, kAvail, 5000, 5, std::ref(r), &drew);
		CHECK(drew && s.slot == 5 && s5 != s1 && s.bag.size() == before.bag.size() - 1);
		CHECK(scheduledPick(s, kAvail, 5000, 5, std::ref(r), &drew) == s5 && !drew);
		// A new period always draws, whatever the slot.
		CHECK(scheduledPick(s, kAvail, 9000, 0, std::ref(r), &drew) != std::string() && drew && s.stamp == 9000 && s.slot == 0);
		// Every member plays once per cycle across slots too.
		CollectionState t; t.members = {"a", "b", "c"};
		Script q{{2, 0, 1}};
		std::set<std::string> seen;
		for (long long k = 0; k < 3; ++k) seen.insert(scheduledPick(t, kAvail, 7000, k, std::ref(q)));
		CHECK(seen.size() == 3);
		// One member: interval shuffle keeps it.
		CollectionState one; one.members = {"a"};
		CHECK(scheduledPick(one, kAvail, 1, 0, std::ref(q)) == "a" && scheduledPick(one, kAvail, 1, 4, std::ref(q)) == "a");
	}
	// Edits: current pick (look) is kept; the last eligible member cannot be removed.
	{
		CollectionState s; s.members = {"a", "b"};
		Script r{{0}};
		const std::string p = scheduledPick(s, kAvail, 10, 0, std::ref(r));
		const std::string other = p == "a" ? "b" : "a";
		CHECK(removeMember(s, other, kAvail) && s.members.size() == 1);
		CHECK(!removeMember(s, p, kAvail) && s.members.size() == 1); // last eligible
		CHECK(scheduledPick(s, kAvail, 10, 0, std::ref(r)) == p);        // same period: still the same pick
		CHECK(addMember(s, "c") && !addMember(s, "c") && !contains(s.bag, "c")); // bag empty: c joins the NEXT full cycle
		s.bag = {"b"};                                                            // a cycle in progress: a new member joins it
		CHECK(addMember(s, "d") && contains(s.bag, "d"));
		// Removing the member that is currently on screen keeps it for the rest of the period.
		CHECK(removeMember(s, p, kAvail) && scheduledPick(s, kAvail, 10, 0, std::ref(r)) == p);
		// An unavailable member does not count toward "another eligible member".
		CollectionState u; u.members = {"a", "gone"};
		CHECK(!canRemove(u, "a", kAvail));
	}
	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
