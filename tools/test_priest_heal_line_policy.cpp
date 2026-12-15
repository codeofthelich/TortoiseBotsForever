// Priest Lesser Heal suppression: only automatic selection drops Lesser
// Heal, and only while the bot knows any Heal rank and could pay for the
// cheapest known Heal rank now. Decision lives in
// ai/playerbot/policy/class/PriestHealLinePolicy.h.
//
// Build: g++ -std=c++17 -Wall -Wextra tools/test_priest_heal_line_policy.cpp -o /tmp/test_priest_heal_line

#include "../ai/playerbot/policy/class/PriestHealLinePolicy.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using ai::PriestProbedHealAffordable;
using ai::PriestSlowHealProbeSpell;
using ai::PriestSuppressLesserHeal;

int main()
{
    std::cout << "Starting TortoiseBots priest-heal-line policy tests...\n";

    CHECK(!PriestSuppressLesserHeal(false, false));
    CHECK(!PriestSuppressLesserHeal(true, false));
    CHECK(!PriestSuppressLesserHeal(false, true));
    CHECK(PriestSuppressLesserHeal(true, true));

    // PriestProbedHealAffordable: mana against the cost of the CHEAPEST Heal rank the bot knows. The heal action cuts its
    // rank ladder at the mana on hand before the cast check (party and self rows), so any payable rank means Heal can
    // cast; the cheapest rank is the first to become payable. Live classic costs: Lesser Heal rank 3 (2053) 75, Heal
    // rank 1 (2054) 155, rank 2 (2055) 205, rank 3 (6063) 255, rank 4 (6064) 305. They are only inputs; the rule is
    // "mana >= the cheapest known Heal rank's cost".
    {
        const std::uint32_t rank1 = 155;
        const std::uint32_t rank4 = 305;

        // The whole band between the cheapest and the top rank is Heal's: at mana 160 rank 1 is castable even though
        // rank 4 is not, so Lesser Heal (75) must not be chosen. Pricing rank 4 here was the reported bug: a level-60
        // priest paid Lesser Heal rank 3 in this band.
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 160)));
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 304)));
        // The cheapest rank itself is payable at exactly its price.
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 155)));
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 1000)));
        // Below the cheapest rank no Heal rank is payable: Lesser Heal stays as the low-mana fallback.
        CHECK(!PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 154)));
        CHECK(!PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 75)));
        // Cannot pay at all: Lesser Heal stays.
        CHECK(!PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 0)));
        // A priest whose cheapest known rank is rank 2 (level 22-27) pays rank 2.
        CHECK(!PriestSuppressLesserHeal(true, PriestProbedHealAffordable(205, 204)));
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(205, 205)));
        // Top cost is irrelevant when the cheapest rank is payable.
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 160)) &&
            !PriestProbedHealAffordable(rank4, 160));
        // Rank 1 alone (level 16-21) is the proper heal too: Lesser Heal is
        // suppressed as soon as the cheapest Heal rank is payable.
        CHECK(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 155)));
        // No Heal rank learned: not suppressed whatever the mana.
        CHECK(!PriestSuppressLesserHeal(false, PriestProbedHealAffordable(rank1, 5000)));
    }

    // The wand probe asks for the same spell the multiplier lets through: "heal" while Lesser Heal is suppressed
    // (mana covers the cheapest Heal rank), "lesser heal" below it, where the bot will cast Lesser Heal.
    {
        const std::uint32_t rank1 = 155;
        CHECK(std::string(PriestSlowHealProbeSpell(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 154)))) ==
            "lesser heal");
        CHECK(std::string(PriestSlowHealProbeSpell(PriestSuppressLesserHeal(true, PriestProbedHealAffordable(rank1, 160)))) ==
            "heal");
        CHECK(std::string(PriestSlowHealProbeSpell(PriestSuppressLesserHeal(false, true))) == "lesser heal");
    }

    std::cout << "All priest-heal-line policy tests passed.\n";
    return 0;
}
