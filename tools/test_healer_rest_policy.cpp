// Out-of-combat healer rest-first rule (HealerRestPolicy.h): a low-mana
// healer with a drink and nobody in danger drinks to its stop line before
// topping up medium/almost-full health, and never defers a danger heal, a
// drink the bot cannot actually take, or anything in combat.
//
// Build and run:
//   g++ -std=c++20 -Wall -Wextra tools/test_healer_rest_policy.cpp -o /tmp/test_healer_rest
//   /tmp/test_healer_rest

#include "../ai/playerbot/policy/heal/HealerRestPolicy.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static HealerRestState Ready()
{
    // Healer out of combat, nobody hurt in the danger band, a drink in the
    // bags, the should-drink gate open, 40 % mana under the 65 % start line.
    HealerRestState s;
    s.healer = true;
    s.usesMana = true;
    s.hasDrink = true;
    s.canDrinkNow = true;
    s.manaPct = 40;
    return s;
}

int main()
{
    // The reported case: low mana, medium-health tank waiting, nothing in
    // danger -> defer the top-up so the drink trigger can sit the healer down.
    CHECK(HealerShouldRestBeforeTopUp(Ready()));

    // Every precondition is a veto, one at a time.
    {
        HealerRestState s = Ready();
        s.healer = false;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        HealerRestState s = Ready();
        s.usesMana = false;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        HealerRestState s = Ready();
        s.anyoneInCombat = true;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        HealerRestState s = Ready();
        s.anyoneBelowLowHealth = true;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        HealerRestState s = Ready();
        s.hasDrink = false;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        // Drinking the last water: the bag list is empty, but the running
        // drink still defers medium/almost-full top-ups to the stop line.
        HealerRestState s = Ready();
        s.hasDrink = false;
        s.drinkingNow = true;
        s.manaPct = 20;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 70;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 84;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 85;
        CHECK(!HealerShouldRestBeforeTopUp(s));
        // Still a danger heal even with empty bags while seated? The danger
        // veto is checked before the drink check.
        s.anyoneBelowLowHealth = true;
        s.manaPct = 20;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }
    {
        // The follow-first / meal gate would refuse the drink: heal instead
        // of idling.
        HealerRestState s = Ready();
        s.canDrinkNow = false;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }

    // Start line: HighManaTrigger opens strictly below 65 %.
    {
        HealerRestState s = Ready();
        s.manaPct = 64;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 65;
        CHECK(!HealerShouldRestBeforeTopUp(s));
        s.manaPct = 70;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }

    // While drinking, the medium/almost-full top-up waits to the stop line.
    {
        HealerRestState s = Ready();
        s.drinkingNow = true;
        s.manaPct = 20;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 70; // above start, below stop
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 84;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 85; // stop line reached: top-up may resume
        CHECK(!HealerShouldRestBeforeTopUp(s));
        // A seated bot keeps its drink to the stop line even if the
        // should-drink gate for a new drink closed meanwhile.
        s.manaPct = 70;
        s.canDrinkNow = false;
        CHECK(HealerShouldRestBeforeTopUp(s));
    }

    // An interrupted drink below the stop line resumes before a top-up, and
    // stops deferring when it cannot resume or reached the stop line.
    {
        HealerRestState s = Ready();
        s.drinkUnfinished = true;
        s.manaPct = 70;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.canDrinkNow = false;
        CHECK(!HealerShouldRestBeforeTopUp(s));
        s.canDrinkNow = true;
        s.manaPct = 85;
        CHECK(!HealerShouldRestBeforeTopUp(s));
        s.manaPct = 40; // under the start line as well: still deferred
        CHECK(HealerShouldRestBeforeTopUp(s));
    }

    // Custom tunables flow through the pure rule; no hardcoded 65/85.
    {
        HealerRestState s = Ready();
        s.manaPct = 50;
        s.drinkStartPct = 40;
        s.drinkStopPct = 60;
        CHECK(!HealerShouldRestBeforeTopUp(s));
        s.manaPct = 39;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.drinkingNow = true;
        s.manaPct = 59;
        CHECK(HealerShouldRestBeforeTopUp(s));
        s.manaPct = 60;
        CHECK(!HealerShouldRestBeforeTopUp(s));
    }

    // HealerRestWanted itself: start line, running drink, interrupted drink.
    CHECK(HealerRestWanted(0, 65, 85, false, false));
    CHECK(HealerRestWanted(64, 65, 85, false, false));
    CHECK(!HealerRestWanted(65, 65, 85, false, false));
    CHECK(!HealerRestWanted(70, 65, 85, false, false));
    CHECK(HealerRestWanted(70, 65, 85, false, true));
    CHECK(!HealerRestWanted(85, 65, 85, false, true));
    CHECK(HealerRestWanted(70, 65, 85, true, false));
    CHECK(!HealerRestWanted(85, 65, 85, true, false));

    // #1296 dry-mana hold: starts under 30 %, lasts to 50 %, a real fight lifts it at once.
    CHECK(HealerDryHold(false, 1, false));
    CHECK(HealerDryHold(false, 29, false));
    CHECK(!HealerDryHold(false, 30, false));
    CHECK(HealerDryHold(false, 40, true));
    CHECK(!HealerDryHold(false, 50, true));
    CHECK(!HealerDryHold(true, 1, true));

    std::printf("PASS: %d healer-rest checks\n", checks);
    return 0;
}
