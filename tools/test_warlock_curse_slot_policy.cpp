// Standalone regression test for the warlock curse slot
// (runtime/policy/class/WarlockCurseSlotPolicy.h):
//   - a player's order for one curse replaces whatever curse the caster has on
//     the target, in both directions (Elements to Weakness and back), while an
//     automatic pick never replaces;
//   - the debuff cap lets an ordered cast through only when it replaces the
//     caster's own curse (the core swaps the aura, so the count stays flat),
//     and keeps blocking a cast that would add a debuff.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_warlock_curse_slot_policy.cpp -o /tmp/test_warlock_curse_slot
//   /tmp/test_warlock_curse_slot

#include "../runtime/policy/class/WarlockCurseSlotPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace TortoiseBots;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

// Each curse has its panel row; Elements also answers to the merged Shadow
// alias. A curse with no row (or an unknown name) maps to nothing.
static void TestManualRows()
{
    CHECK(WarlockCurseManualStrategies("curse of the elements") ==
          (std::vector<std::string>{ "curse elements", "curse shadow" }));
    CHECK(WarlockCurseManualStrategies("curse of agony") == (std::vector<std::string>{ "curse agony" }));
    CHECK(WarlockCurseManualStrategies("curse of doom") == (std::vector<std::string>{ "curse doom" }));
    CHECK(WarlockCurseManualStrategies("curse of recklessness") ==
          (std::vector<std::string>{ "curse recklessness" }));
    CHECK(WarlockCurseManualStrategies("curse of weakness") == (std::vector<std::string>{ "curse weakness" }));
    CHECK(WarlockCurseManualStrategies("curse of tongues") == (std::vector<std::string>{ "curse tongues" }));
    CHECK(WarlockCurseManualStrategies("curse of exhaustion") ==
          (std::vector<std::string>{ "curse exhaustion" }));
    CHECK(WarlockCurseManualStrategies("corruption").empty());
    CHECK(WarlockCurseManualStrategies("").empty());
}

// An ordered cast replaces the running curse whichever direction the order
// moves; an automatic pick for another curse is not an order.
static void TestOrderSelectsOnlyItsOwnCast()
{
    CHECK(WarlockCurseIsPlayerOrdered("curse of the elements", "curse of the elements", false));
    CHECK(WarlockCurseIsPlayerOrdered("curse of weakness", "curse of weakness", false));
    // Switching away from Elements: the Weakness order selects Weakness, and
    // the automatic Elements pick it left behind does not select Elements.
    CHECK(WarlockCurseIsPlayerOrdered("curse of weakness", "curse of the elements", false) == false);
    // And back again.
    CHECK(WarlockCurseIsPlayerOrdered("curse of the elements", "curse of weakness", false) == false);
    // No order: nothing is player-ordered.
    CHECK(WarlockCurseIsPlayerOrdered("", "curse of weakness", false) == false);
    // A manual row is its own order when no saved order names the same slot.
    CHECK(WarlockCurseIsPlayerOrdered("", "curse of the elements", true));
    CHECK(WarlockCurseIsPlayerOrdered("", "", true) == false);
}

// One order per slot: a saved order and a manual row for the same slot are two
// orders for one aura, so only the saved one is effective; a row in the other
// slot (a Bane beside a Curse) is a separate order.
static void TestOneOrderPerSlot()
{
    // `.bot choice curse weakness` saved beside a stale `curse shadow` row.
    CHECK(WarlockCurseIsPlayerOrdered("curse of weakness", "curse of weakness", false));
    CHECK(WarlockCurseIsPlayerOrdered("curse of weakness", "curse of the elements", true) == false);
    // And the other way round.
    CHECK(WarlockCurseIsPlayerOrdered("curse of the elements", "curse of weakness", true) == false);
    // Two curses in the Curse slot conflict even when each has its own row.
    CHECK(WarlockCurseIsPlayerOrdered("curse of tongues", "curse of recklessness", true) == false);
    // A Bane row beside a saved Curse order keeps its own slot.
    CHECK(WarlockCurseIsPlayerOrdered("curse of weakness", "curse of agony", true));
    CHECK(WarlockCurseIsPlayerOrdered("curse of doom", "curse of the elements", true));
    // Two rows for the one Bane slot are one order too.
    CHECK(WarlockCurseIsPlayerOrdered("curse of agony", "curse of doom", true) == false);
}

// Run the rows against one Curse slot with both orders set: only the effective
// order casts, so the target ends every turn on the saved curse instead of the
// two rows swapping the aura back and forth.
static void TestSavedOrderKeepsItsCurseUp()
{
    for (std::string up : { std::string(), std::string("curse of the elements") })
    {
        for (int turn = 0; turn < 4; ++turn)
        {
            if (up != "curse of the elements" &&
                WarlockCurseIsPlayerOrdered("curse of weakness", "curse of the elements", true))
                up = "curse of the elements";
            if (up != "curse of weakness" &&
                WarlockCurseIsPlayerOrdered("curse of weakness", "curse of weakness", false))
                up = "curse of weakness";
            CHECK(up == "curse of weakness");
        }
    }
}

// The core keeps one Curse and one Bane slot per warlock: Agony and Doom are
// Banes, every other curse lands in the Curse slot, and a cast only swaps the
// caster's aura in its own slot.
static void TestSlots()
{
    for (std::string const bane : { "curse of agony", "curse of doom" })
        CHECK(WarlockCurseIsBane(bane));
    for (std::string const curse : { "curse of the elements", "curse of weakness", "curse of tongues",
                                     "curse of recklessness", "curse of exhaustion" })
        CHECK(WarlockCurseIsBane(curse) == false);
}

// The slot guard: an ordered cast replaces a running curse that is not itself
// an order; two equal orders for one slot leave the running one up.
static void TestSwapNeedsTheOnlyOrder()
{
    CHECK(WarlockCurseSwapsRunning(true, false));
    CHECK(WarlockCurseSwapsRunning(true, true) == false);
    CHECK(WarlockCurseSwapsRunning(false, false) == false);
    CHECK(WarlockCurseSwapsRunning(false, true) == false);
}

// A curse spread row casts only the effective order: with no order the
// automatic row may, and beside an order only the curse that order selects.
// A target switch leaves the saved order's aura on the enemy the bot left.
static void TestSpreadCastsOnlyTheEffectiveOrder()
{
    CHECK(WarlockCurseSpreadCasts(false, false));
    CHECK(WarlockCurseSpreadCasts(false, true));
    CHECK(WarlockCurseSpreadCasts(true, true));
    CHECK(WarlockCurseSpreadCasts(true, false) == false);

    // Saved Doom, stale Agony row: Agony must not spread; Doom may.
    CHECK(WarlockCurseSpreadCasts(true, WarlockCurseIsPlayerOrdered("curse of doom", "curse of agony", true)) == false);
    CHECK(WarlockCurseSpreadCasts(true, WarlockCurseIsPlayerOrdered("curse of doom", "curse of doom", false)));
    // The inverse: saved Agony, stale Doom row.
    CHECK(WarlockCurseSpreadCasts(true, WarlockCurseIsPlayerOrdered("curse of agony", "curse of doom", true)) == false);
    CHECK(WarlockCurseSpreadCasts(true, WarlockCurseIsPlayerOrdered("curse of agony", "curse of agony", false)));
    // A row in the other slot is a separate order and still spreads.
    CHECK(WarlockCurseSpreadCasts(true, WarlockCurseIsPlayerOrdered("curse of doom", "curse of the elements", true)));
}

// The debuff cap: an order that replaces this caster's own curse in the same
// slot keeps the count flat; an order into the other slot (or an automatic
// pick) would add a debuff and stays capped.
static void TestCapAllowsOnlyInPlaceReplacement()
{
    CHECK(WarlockCurseReplacesAtCap(true, true));
    CHECK(WarlockCurseReplacesAtCap(true, false) == false);
    CHECK(WarlockCurseReplacesAtCap(false, true) == false);
    CHECK(WarlockCurseReplacesAtCap(false, false) == false);
}

int main()
{
    TestManualRows();
    TestOrderSelectsOnlyItsOwnCast();
    TestOneOrderPerSlot();
    TestSavedOrderKeepsItsCurseUp();
    TestSlots();
    TestSwapNeedsTheOnlyOrder();
    TestSpreadCastsOnlyTheEffectiveOrder();
    TestCapAllowsOnlyInPlaceReplacement();
    std::printf("All %d warlock curse slot checks PASSED!\n", checks);
    return 0;
}
