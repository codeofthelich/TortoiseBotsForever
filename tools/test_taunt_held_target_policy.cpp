// Standalone regression test for the queued taunt's cast-time stand-down: a
// generic taunt stands down when the mob's current victim is a player other
// than the casting bot that PlayerbotAI::IsTank reads as a tank (the rule the
// "lose aggro" and "party member attacked" triggers already apply at decision
// time; a taunt queued while a fresh mob had no victim yet survives its
// reach prerequisite and runs after the mob turned onto a tank player, which
// is why "lose aggro" (LoseAggroPolicy.h) stays quiet until the mob picks a
// victim).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_taunt_held_target_policy.cpp -o /tmp/test_taunt_held_target_policy
//   /tmp/test_taunt_held_target_policy

#include "../ai/playerbot/policy/combat/TauntHeldTargetPolicy.h"
#include "../ai/playerbot/policy/combat/PetHoldPolicy.h"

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

static TauntHeldInputs Inputs(bool player, bool self, bool tank, bool pet = false)
{
    TauntHeldInputs in;
    in.victimIsPlayer = player;
    in.victimIsSelf = self;
    in.victimIsTank = tank;
    in.petHoldsMob = pet;
    return in;
}

int main()
{
    // Another tank holds the mob (the trial's failing case): stand down.
    CHECK(TauntStandsDownForTank(Inputs(true, false, true)));
    // Healer holds it (taunt-off-healer must still taunt): go.
    CHECK(!TauntStandsDownForTank(Inputs(true, false, false)));
    // DPS player holds it: go.
    CHECK(!TauntStandsDownForTank(Inputs(true, false, false)));
    // The bot itself holds it: go.
    CHECK(!TauntStandsDownForTank(Inputs(true, true, true)));
    // The party's pet holds it (a hunter pet or warlock demon is an off-tank): stand down.
    CHECK(TauntStandsDownForTank(Inputs(false, false, false, true)));
    CHECK(TauntStandsDownForTank(Inputs(false, false, true, true)));
    // A dying pet or a boss on the pet is no hold: the queued taunt goes.
    PetHoldFacts hold;
    hold.friendlyPet = true;
    hold.petHealthPct = 20.0f;
    CHECK(!TauntStandsDownForTank(Inputs(false, false, false, PetHoldStandsTankDown(hold))));
    hold.petHealthPct = 90.0f;
    hold.mobIsBoss = true;
    CHECK(!TauntStandsDownForTank(Inputs(false, false, false, PetHoldStandsTankDown(hold))));
    hold.planLeavesMobToPet = true;
    CHECK(TauntStandsDownForTank(Inputs(false, false, false, PetHoldStandsTankDown(hold))));
    // Any other NPC victim: go.
    CHECK(!TauntStandsDownForTank(Inputs(false, false, false)));
    // A non-player reported as a tank is not a tank victim: go.
    CHECK(!TauntStandsDownForTank(Inputs(false, false, true)));
    // No victim yet (fresh mob): go.
    CHECK(!TauntStandsDownForTank(Inputs(false, false, false)));

    // The flat overload takes the pet fact last and requires it (no default): same answers positionally.
    CHECK(TauntStandsDownForTank(false, false, false, true));
    CHECK(!TauntStandsDownForTank(true, false, false, false));
    CHECK(TauntStandsDownForTank(true, false, true, false));
    CHECK(!TauntStandsDownForTank(true, true, true, false));

    std::printf("OK test_taunt_held_target_policy (%d checks)\n", checks);
    return 0;
}
