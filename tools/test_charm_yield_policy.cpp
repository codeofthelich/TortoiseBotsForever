// Standalone check for ai/playerbot/CharmYieldPolicy.h:
//   g++ -std=c++17 -Wall -Wextra tools/test_charm_yield_policy.cpp -o /tmp/test_charm_yield_policy
//   /tmp/test_charm_yield_policy
#include "../ai/playerbot/CharmYieldPolicy.h"

#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

int main()
{
    std::cout << "Starting TortoiseBots charm-yield policy tests...\n";

    // A creature's charm hands the bot to the core (Hakkar's Cause Insanity 24327: SetControlledBy of a creature, the
    // bot's own AI still installed), so its AI yields; a player charmer keeps the old behaviour. Key off: unchanged.
    CHECK(CreatureCharmYields(true, true, false));
    CHECK(!CreatureCharmYields(true, true, true));
    CHECK(!CreatureCharmYields(false, true, false));
    CHECK(!CreatureCharmYields(true, false, false));
    CHECK(!CreatureCharmYields(true, false, true));

    // An area action within 10 yd of a charmed group member stands down; a self-centred blast (Thunder Clap,
    // Consecration, Swipe, the cleave toggles) is judged from the bot, never from a point it has no target for.
    CHECK(CharmedAllyInArea(9.9f, 50.0f, false));
    CHECK(!CharmedAllyInArea(10.1f, 50.0f, false));
    CHECK(CharmedAllyInArea(10.0f, 50.0f, false));   // the edge is inclusive
    CHECK(CharmedAllyInArea(50.0f, 7.0f, true));
    CHECK(!CharmedAllyInArea(9.0f, 50.0f, true));
    CHECK(CharmedAllyInArea(9.0f, 10.0f, true));

    // A charmed raid member is never a dps or tank pick: the attackers list, the possible attack targets and the
    // tank's victim all ask this rule before a tournament sees the member. Today (key on, a creature charm) the mage
    // is picked and killed by its own raid 3-7 s later, so the first case fails before the fix.
    auto picked = [](bool keyOn, bool sameGroup, bool hasCharmer, bool charmerIsPlayer)
    {
        return !CharmedAllyIsOffLimits(keyOn, sameGroup, hasCharmer, charmerIsPlayer);
    };
    CHECK(!picked(true, true, true, false));   // Hakkar's Cause Insanity 24327 on a raid mage
    CHECK(picked(false, true, true, false));   // key off: today's pick
    CHECK(picked(true, false, true, false));   // an enemy player outside the group is an ordinary target
    CHECK(picked(true, true, true, true));     // a player's mind control is the core's business
    CHECK(picked(true, true, false, false));   // not charmed at all
    // Healing is not a pick: the rule never gates a heal action, and a charmed member cannot be targeted by one
    // through the hostile cast paths anyway.

    // A damage-break charm (Baroness Anastari's Possess 17244) breaks when the member drops below its break line:
    // the party attacks it single-target while at or above 25 %, stops at 24 %, and healers stay off it. The rule
    // overrides the charm-yield veto whether the key is on or off; Hakkar's charms keep the old off-limits rule.
    CHECK(CharmBreakBelowPct(17244u) == 25u);
    CHECK(CharmBreakBelowPct(24327u) == 0u);
    CHECK(HeldCharmBreakBelowPct([](std::uint32_t spellId) { return spellId == 17244u; }) == 25u);
    CHECK(HeldCharmBreakBelowPct([](std::uint32_t) { return false; }) == 0u);
    CHECK(CharmedAllyBreaksByDamage(true, true, false, 25u, 100u));
    CHECK(CharmedAllyBreaksByDamage(true, true, false, 25u, 25u));
    CHECK(!CharmedAllyBreaksByDamage(true, true, false, 25u, 24u));
    CHECK(CharmedAllyDamageBreakActionAllowed(true, 25u, 100u));
    CHECK(!CharmedAllyDamageBreakActionAllowed(true, 25u, 24u));
    CHECK(!CharmedAllyDamageBreakActionAllowed(false, 25u, 100u)); // CC, interrupt, area or another non-damage action
    auto offLimits = [](bool keyOn, std::uint32_t breakBelowPct, std::uint32_t healthPct)
    {
        return CharmedAllyOffLimitsWithBreak(keyOn, true, true, false, breakBelowPct, healthPct);
    };
    CHECK(!offLimits(true, 25u, 100u));   // key on: the exception overrides the off-limits rule
    CHECK(!offLimits(false, 25u, 100u));  // key off: still the party's damage target
    CHECK(offLimits(true, 25u, 24u));     // at 24 % attack stops, key on
    CHECK(offLimits(false, 25u, 24u));    // at 24 % attack stops, key off
    CHECK(!offLimits(true, 25u, 25u));    // the edge is inclusive
    CHECK(offLimits(true, 0u, 100u));     // Hakkar's Cause Insanity 24327 on: off limits as today
    CHECK(!offLimits(false, 0u, 100u));   // key off: unchanged
    CHECK(CharmedAllyForbidsHarmful(false, true, true, false, 25u));  // no CC/area/interrupt on a break ally, key off
    CHECK(CharmedAllyForbidsHarmful(true, true, true, false, 25u));   // ... key on too
    CHECK(CharmedAllyForbidsHarmful(true, true, true, false, 0u));    // Hakkar key on unchanged
    CHECK(!CharmedAllyForbidsHarmful(false, true, true, false, 0u));  // ... key off unchanged

    // A pet stands down for the whole charm, not only for the order that CanPetAttack already refuses: the core
    // PetAI attacks back after the charmed member hits the owner or pet, and an attack already under way survives a
    // refused order. Before this rule the pet kept swinging on the member (a swing is not lost to AttackStop).
    CHECK(CharmedAllyParksPet(true, true));
    CHECK(!CharmedAllyParksPet(false, true));
    CHECK(!CharmedAllyParksPet(true, false));
    CHECK(!CharmedAllyParksPet(false, false));
    CHECK(CharmedAllyParksPet(false, true, true));   // a damage-break possession parks the pet with the key off too
    CHECK(!CharmedAllyParksPet(false, true, false));

    // The hold is raised by any live same-map member a creature charms, the bot itself included (its own pet and
    // guardians would otherwise keep fighting for the charmed owner). A dead, absent, off-map, uncharmed or
    // player-charmed member does not raise it.
    CHECK(MemberHoldsPetHold(true, true, true, true, false));
    CHECK(!MemberHoldsPetHold(false, true, true, true, false));
    CHECK(!MemberHoldsPetHold(true, false, true, true, false));
    CHECK(!MemberHoldsPetHold(true, true, false, true, false));
    CHECK(!MemberHoldsPetHold(true, true, true, false, false));
    CHECK(!MemberHoldsPetHold(true, true, true, true, true));

    std::cout << "All charm-yield policy tests passed.\n";
    return 0;
}
