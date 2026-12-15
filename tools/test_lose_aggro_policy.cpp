// Standalone regression test for the "lose aggro" trigger's tank branch
// (ai/playerbot/policy/combat/LoseAggroPolicy.h): a victimless mob is not
// "held" by anyone. A taunt queued on a fresh refill mob (no victim yet)
// used to survive its reach prerequisite and fire after the mob turned onto
// a tank player (Tortoise Trials tank-*-no-taunt-tank-player, 2026-11-10).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_lose_aggro_policy.cpp -o /tmp/test_lose_aggro_policy
//   /tmp/test_lose_aggro_policy

#include "../ai/playerbot/policy/combat/LoseAggroPolicy.h"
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

static LoseAggroSeen Seen(bool exists, bool player, bool tank, bool pet = false)
{
    LoseAggroSeen in;
    in.victimExists = exists;
    in.victimIsPlayer = player;
    in.victimIsTank = tank;
    in.petHoldsMob = pet;
    return in;
}

int main()
{
    // No victim yet (the trial's failing case): stay quiet, not held.
    CHECK(!LoseAggroTankBranch(Seen(false, false, false)));
    // A tank holds it (tank player or another bot tank): stay quiet.
    CHECK(!LoseAggroTankBranch(Seen(true, true, true)));
    // A healer holds it (taunt-off-healer must still fire): go.
    CHECK(LoseAggroTankBranch(Seen(true, true, false)));
    // A DPS player holds it: go.
    CHECK(LoseAggroTankBranch(Seen(true, true, false)));
    // The party's pet holds it (a hunter pet or warlock demon is an off-tank): stay quiet.
    CHECK(!LoseAggroTankBranch(Seen(true, false, false, true)));
    // The pet fact is the stand-down verdict: a dying pet or a boss on the pet reads false, so the tank fires.
    PetHoldFacts hold;
    hold.friendlyPet = true;
    hold.petHealthPct = 20.0f;
    CHECK(LoseAggroTankBranch(Seen(true, false, false, PetHoldStandsTankDown(hold))));
    hold.petHealthPct = 90.0f;
    hold.mobIsBoss = true;
    CHECK(LoseAggroTankBranch(Seen(true, false, false, PetHoldStandsTankDown(hold))));
    hold.mobIsBoss = false;
    CHECK(!LoseAggroTankBranch(Seen(true, false, false, PetHoldStandsTankDown(hold))));
    // Any other NPC victim (not a player, not the party's pet): go.
    CHECK(LoseAggroTankBranch(Seen(true, false, false)));
    // Tank flag without a player victim is still an NPC: go.
    CHECK(LoseAggroTankBranch(Seen(true, false, true)));

    std::printf("OK test_lose_aggro_policy (%d checks)\n", checks);
    return 0;
}
