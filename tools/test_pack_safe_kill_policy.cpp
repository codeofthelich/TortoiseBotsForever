#include "../ai/playerbot/policy/combat/PackSafeKillPolicy.h"

#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

// The walk rule with an effectively unlimited sight budget (the budget has its own test below).
template <typename Packs, typename Pulled, typename Sees>
static bool Wakes(float bx, float by, float bz, float tx, float ty, float tz, std::uint64_t guid, Packs const& packs,
    Pulled pulled, Sees sees)
{
    int budget = 1000000;
    return KillWalkWakesPack(bx, by, bz, tx, ty, tz, guid, packs, pulled, sees, budget);
}

int main()
{
    auto const nonePulled = [](std::uint64_t) { return false; };
    auto const sees = [](RunnerPackReach const&, float, float, float) { return true; };
    // The bot at the origin, the mob 40 yd east, a pack 45 yd east (reach 19): the mob stands inside the pack's reach.
    std::vector<RunnerPackReach> beyond = {{900, 45.0f, 0.0f, 0.0f, 19.0f}};
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, beyond, nonePulled, sees));

    // The same mob with no unpulled pack near: no change.
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, std::vector<RunnerPackReach>{}, nonePulled, sees));
    std::vector<RunnerPackReach> farPack = {{900, 45.0f, 80.0f, 0.0f, 19.0f}};
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, farPack, nonePulled, sees));

    // A pack this fight pulled, or the mob's own handle, is not another pack.
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, beyond, [](std::uint64_t g) { return g == 900; }, sees));
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 900, beyond, nonePulled, sees));

    // The walk, not only the mob: a mob out to the side whose straight way passes a pack.
    std::vector<RunnerPackReach> onTheWay = {{900, 20.0f, 4.0f, 0.0f, 12.0f}};
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, onTheWay, nonePulled, sees));
    // The way passes at 30 yd: well outside reach plus margin.
    std::vector<RunnerPackReach> aside = {{900, 20.0f, 30.0f, 0.0f, 12.0f}};
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, aside, nonePulled, sees));
    // The margin counts: 12 + 3 = 15 yd off the line wakes, 16 does not.
    std::vector<RunnerPackReach> edge = {{900, 20.0f, 15.0f, 0.0f, 12.0f}};
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, edge, nonePulled, sees));
    std::vector<RunnerPackReach> past = {{900, 20.0f, 16.0f, 0.0f, 12.0f}};
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, past, nonePulled, sees));

    // A pack behind the bot: the walk goes away from it.
    std::vector<RunnerPackReach> behind = {{900, -10.0f, 0.0f, 0.0f, 19.0f}};
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, behind, nonePulled, sees));

    // A bot already inside a reach is not stranded: a mob on the pack's far side that does not go deeper is fine,
    // one that goes deeper is refused.
    std::vector<RunnerPackReach> inside = {{900, 10.0f, 0.0f, 0.0f, 19.0f}};
    CHECK(!Wakes(0, 0, 0, -30, 0, 0, 77, inside, nonePulled, sees));
    CHECK(Wakes(0, 0, 0, 30, 0, 0, 77, inside, nonePulled, sees));

    // A mob within a few yards needs no walk, whatever stands by it.
    std::vector<RunnerPackReach> close = {{900, 8.0f, 0.0f, 0.0f, 19.0f}};
    CHECK(!Wakes(0, 0, 0, 5, 0, 0, 77, close, nonePulled, sees));
    CHECK(Wakes(0, 0, 0, 9, 0, 0, 77, close, nonePulled, sees));  // 9 yd out: a walk, and it ends on the pack
    CHECK(kPackSafeNoWalkYd == 6.0f);

    // A pack behind a wall (no sight of the walk's closest point) does not aggro: the mob is fought.
    auto const wall = [](RunnerPackReach const&, float, float, float) { return false; };
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, beyond, nonePulled, sees));
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, beyond, nonePulled, wall));
    // The sight is read along the walk, not only at its closest point: the closest point behind a wall, a doorway
    // farther along exposes the pack (partial occlusion).
    auto const doorway = [](RunnerPackReach const&, float x, float, float) { return x > 30.0f; };
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, onTheWay, nonePulled, doorway));
    auto const wallToTheEnd = [](RunnerPackReach const&, float x, float, float) { return x < 0.0f; };
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, onTheWay, nonePulled, wallToTheEnd));
    // Only points inside the reach are read.
    float minX = 1000.0f, maxX = -1000.0f;
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, onTheWay, nonePulled,
        [&](RunnerPackReach const&, float x, float, float) { minX = x < minX ? x : minX; maxX = x > maxX ? x : maxX; return false; }) == false);
    CHECK(minX >= 20.0f - 16.0f && maxX <= 20.0f + 16.0f); // reach 12 + margin 3, the pack at x = 20
    CHECK(KillWalkNeedsPackRead(0, 0, 0, 7, 0, 0) && !KillWalkNeedsPackRead(0, 0, 0, 6, 0, 0));

    // (#954 r2) An inert unit (already in combat or with a victim, passive, not attackable) is no idle pack.
    std::vector<RunnerPackReach> busy = {{900, 45.0f, 0.0f, 0.0f, 19.0f, true}};
    CHECK(Wakes(0, 0, 0, 40, 0, 0, 77, beyond, nonePulled, sees));
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, busy, nonePulled, sees));

    // (#954 r2) A mob that hits a party member who is no tank is never refused when no tank lives or a member is low;
    // otherwise the guard may refuse.
    CHECK(!PackSafeMayRefuse(true, false, false));  // the tank is dead or absent
    CHECK(!PackSafeMayRefuse(true, true, true));    // a member below half health
    CHECK(PackSafeMayRefuse(true, true, false));    // the tank holds, the party is well
    CHECK(PackSafeMayRefuse(false, false, true));   // the mob is not on a party member: the guard may refuse

    // (#954 r2) A refusal of one mob lasts 8 s, then the mob is allowed; a mob that stops waking starts over; a mob
    // not asked about for 10 s starts over.
    {
        PackSafeEntry e;
        std::uint32_t t = 100000;
        CHECK(PackSafeRefuse(e, t, true));
        CHECK(PackSafeRefuse(e, t + 7999, true));
        CHECK(!PackSafeRefuse(e, t + 8000, true));
        CHECK(!PackSafeRefuse(e, t + 9000, true));          // stays allowed while asked
        CHECK(!PackSafeRefuse(e, t + 9500, false));         // no longer waking
        CHECK(PackSafeRefuse(e, t + 10000, true));          // a new refusal
        CHECK(!PackSafeRefuse(e, t + 18000, true));
        CHECK(PackSafeRefuse(e, t + 30000, true));          // not asked for over 10 s: starts over
    }

    // (#954 r2) The verdict is kept 2 s per mob; the book is capped and drops its least recently touched entry.
    {
        PackSafeBook book;
        PackSafeEntry& e = book.Touch(5, 1000);
        CHECK(!PackSafeVerdictFresh(e, 1000));
        PackSafeStoreVerdict(e, 1000, true);
        CHECK(PackSafeVerdictFresh(book.Touch(5, 2999), 2999) && book.Touch(5, 2999).wakes);
        CHECK(!PackSafeVerdictFresh(book.Touch(5, 3000), 3000));
        for (std::uint64_t i = 100; i < 100 + kPackSafeBookCap + 4; ++i)
            book.Touch(i, 5000 + static_cast<std::uint32_t>(i));
        CHECK(book.entries.size() == kPackSafeBookCap);
        CHECK(book.Touch(5, 9000).read == false);            // the oldest was dropped, a fresh entry now
    }

    // (#954 low) Past the cap on books, stale books go first and a fresh book keeps its refusal clock; it is never
    // a wipe of every book.
    {
        std::map<std::uint64_t, PackSafeBook> books;
        std::uint32_t const now = 100000;
        // a live refusal clock for bot 1, touched just now
        PackSafeEntry& live = books[1].Touch(7, now - 1000);
        CHECK(PackSafeRefuse(live, now - 1000, true));
        // a few hundred stale books and many fresh ones, past the cap
        for (std::uint64_t b = 1000; b < 1000 + 300; ++b)
            books[b].Touch(9, now - 20000);
        for (std::uint64_t b = 5000; b < 5000 + 300; ++b)
            books[b].Touch(9, now - 500);
        CHECK(books.size() > kPackSafeBooksCap);
        PackSafePruneBooks(books, now);
        CHECK(books.size() == 300 + 1);                      // the 300 stale ones went, nothing fresh did
        CHECK(books.count(1) == 1 && books[1].entries[0].refusing);
        CHECK(books.count(5000) == 1 && books.count(1000) == 0);
        // all fresh past the cap: the least recently touched go, down to the cap, and the newest stay
        std::map<std::uint64_t, PackSafeBook> fresh;
        for (std::uint64_t b = 0; b < kPackSafeBooksCap + 10; ++b)
            fresh[b].Touch(9, now - 5000 + static_cast<std::uint32_t>(b));
        PackSafePruneBooks(fresh, now);
        CHECK(fresh.size() == kPackSafeBooksCap);
        CHECK(fresh.count(0) == 0 && fresh.count(9) == 0 && fresh.count(10) == 1);
        // under the cap nothing moves
        PackSafePruneBooks(books, now);
        CHECK(books.size() == 301);
    }

    // (#954 r2) Sight reads per pass, on a 192-creature input (the scan's cap) round the walk: unbounded, every
    // sample point inside any reach is read when nothing sees; with the pass budget at most kPackSafeSightBudget are,
    // the pass reads as not waking, and the budget shows it ran out (below 0), so the verdict is not kept.
    {
        std::vector<RunnerPackReach> crowd;
        for (int i = 0; i < 192; ++i)
            crowd.push_back({static_cast<std::uint64_t>(1000 + i), 10.0f + (i % 24), static_cast<float>(i % 8), 0.0f, 12.0f});
        int reads = 0;
        auto const counting = [&reads](RunnerPackReach const&, float, float, float) { ++reads; return false; };
        int unbounded = 1000000;
        CHECK(!KillWalkWakesPack(0, 0, 0, 40, 0, 0, 77, crowd, nonePulled, counting, unbounded));
        int const unboundedReads = reads;
        reads = 0;
        int budget = kPackSafeSightBudget;
        CHECK(!KillWalkWakesPack(0, 0, 0, 40, 0, 0, 77, crowd, nonePulled, counting, budget));
        std::cout << "  sight reads per pass, 192 creatures: " << unboundedReads << " unbounded, " << reads
                  << " with the budget\n";
        CHECK(unboundedReads > 200);
        CHECK(reads == kPackSafeSightBudget);
        CHECK(budget < 0);
        // a pass that stays within the budget keeps its budget counted
        reads = 0;
        budget = kPackSafeSightBudget;
        CHECK(!KillWalkWakesPack(0, 0, 0, 40, 0, 0, 77, beyond, nonePulled, counting, budget));
        CHECK(budget >= 0 && reads == kPackSafeSightBudget - budget);
    }

    // An unnamed unit (guid 0) never counts as a pack.
    std::vector<RunnerPackReach> unnamed = {{0, 45.0f, 0.0f, 0.0f, 19.0f}};
    CHECK(!Wakes(0, 0, 0, 40, 0, 0, 77, unnamed, nonePulled, sees));

    std::cout << "PASS\n";
    return 0;
}
