// Standalone test for ai/playerbot/policy/item/ConjureYieldPolicy.h: the Conjure Food / Conjure Water rank a mage casts
// is the one that makes the most items, not the highest spell id (maro-full13-1456: a level 50 mage cast rank 6 for two
// waters while rank 5 made twenty).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_conjure_yield_policy.cpp -o /tmp/test_conjure_yield_policy
//   /tmp/test_conjure_yield_policy

#include "../ai/playerbot/policy/item/ConjureYieldPolicy.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

namespace
{
    using ai::ConjureCandidate;

    // The effect value the core computes: base 2 + 2 per level above the spell level, the caster level capped at the
    // spell's max level (SpellEffectInfo::CalcValue; ForeverCore SpellLevels.db2 / SpellEffect.db2).
    struct Rank { uint32_t id; int32_t spellLevel; int32_t maxLevel; };
    int32_t Value(Rank const& r, int32_t casterLevel)
    {
        int32_t const level = std::min(casterLevel, r.maxLevel) - r.spellLevel;
        return 2 + 2 * std::max(level, 0);
    }

    uint32_t Pick(std::vector<Rank> const& known, int32_t casterLevel)
    {
        std::vector<ConjureCandidate> cands;
        for (Rank const& r : known)
            cands.push_back({ r.id, ai::ConjureItemsPerCast(Value(r, casterLevel), 20) });
        return ai::PickConjureSpell(cands.data(), uint32_t(cands.size()));
    }

    std::vector<Rank> const kWater = {
        { 5504, 4, 13 }, { 5505, 10, 19 }, { 5506, 20, 29 }, { 6127, 30, 39 },
        { 10138, 40, 49 }, { 10139, 50, 59 }, { 10140, 60, 65 },
    };
    std::vector<Rank> const kFood = {
        { 587, 6, 15 }, { 597, 12, 21 }, { 990, 22, 31 }, { 6129, 32, 41 },
        { 10144, 42, 51 }, { 10145, 52, 61 }, { 28612, 60, 65 },
    };
}

int main()
{
    // The live case: a level 50 mage knows rank 6 water. It makes 2 items, rank 5 makes 20: rank 5 is cast.
    CHECK(Value(kWater[5], 50) == 2);
    CHECK(Value(kWater[4], 50) == 20);
    CHECK(Pick(kWater, 50) == 10138);
    // The highest id (the pre-fix rule) would have been 10139.
    CHECK(Pick(kWater, 50) < 10139);
    CHECK(Pick(kWater, 51) == 10138);   // rank 6 makes 4
    CHECK(Pick(kWater, 53) == 10138);   // 8
    CHECK(Pick(kWater, 54) == 10139);   // 10: enough, the better item wins
    CHECK(Pick(kWater, 59) == 10139);
    // Rank 7 (level 60) makes 2 on its first level; rank 6 is capped at 20.
    CHECK(Pick(kWater, 60) == 10139);
    CHECK(Pick(kWater, 64) == 10140);   // 2 + 2 * 4 = 10

    // Food: level 50 knows rank 5 (spell level 42) and makes 18; rank 6 (level 52) makes 2 on level 52.
    CHECK(Pick(kFood, 50) == 10144);
    CHECK(Pick(kFood, 52) == 10144);
    CHECK(Pick(kFood, 56) == 10145);    // 10

    // A level just past a new rank's learn level, and a low level.
    CHECK(Pick(kWater, 40) == 6127);    // rank 5 (spell level 40) makes 2, rank 4 (cap 39) makes 20
    // No rank reaches 10: the one that makes the most (rank 1 at level 5 makes 4, the only one known).
    CHECK(Pick({ kWater[0] }, 5) == 5504);
    CHECK(Pick({ kWater[0], kWater[1] }, 10) == 5504);   // rank 1: 2 + 2 * 6 = 14, rank 2: 2 -> rank 1
    CHECK(Pick({ kWater[0], kWater[1] }, 12) == 5504);   // 18 against 6
    CHECK(Pick({ kWater[1] }, 12) == 5505);

    // Below the threshold everywhere: most items wins; a tie goes to the higher spell id.
    ConjureCandidate small[] = { { 100, 4 }, { 300, 2 }, { 200, 4 } };
    CHECK(ai::PickConjureSpell(small, 3) == 200);
    ConjureCandidate tie[] = { { 100, 6 }, { 300, 6 }, { 200, 6 } };
    CHECK(ai::PickConjureSpell(tie, 3) == 300);
    // Enough items: the highest id among them, not the most items.
    ConjureCandidate enough[] = { { 100, 20 }, { 300, 12 }, { 400, 2 } };
    CHECK(ai::PickConjureSpell(enough, 3) == 300);
    // No candidate.
    CHECK(ai::PickConjureSpell(nullptr, 0) == 0);

    // Items per cast: at least 1, at most the stack size.
    CHECK(ai::ConjureItemsPerCast(0, 20) == 1);
    CHECK(ai::ConjureItemsPerCast(-4, 20) == 1);
    CHECK(ai::ConjureItemsPerCast(7, 20) == 7);
    CHECK(ai::ConjureItemsPerCast(32, 20) == 20);
    CHECK(ai::ConjureItemsPerCast(5, 0) == 1);

    std::cout << "PASS test_conjure_yield_policy\n";
    return 0;
}
