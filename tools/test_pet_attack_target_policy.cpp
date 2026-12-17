// Standalone test for runtime/policy/pet/PetAttackTargetPolicy.h: the pet attacks the master's current target when
// there is one, and falls back to the master's or the tank's target while the master moves or holds one.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_pet_attack_target_policy.cpp -o /tmp/test_pet_attack_target_policy
//   /tmp/test_pet_attack_target_policy

#include "../runtime/policy/pet/PetAttackTargetPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots::pet;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    // The master's own current target keeps the old priority.
    {
        PetAttackTargetFacts f;
        f.currentTargetUsable = true;
        f.masterVictimUsable = true;
        f.tankVictimUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::CurrentTarget);
    }
    // The master is walking to a stand point / holding it with no current target: the tank's victim is the pet's target.
    {
        PetAttackTargetFacts f;
        f.tankVictimUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::TankVictim);
    }
    // The master has a swing victim: it wins before the tank's target.
    {
        PetAttackTargetFacts f;
        f.masterVictimUsable = true;
        f.tankVictimUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::MasterVictim);
    }
    // A selected target (a player tank who has not swung yet) is read before the tank's victim.
    {
        PetAttackTargetFacts f;
        f.masterSelectedUsable = true;
        f.tankVictimUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::MasterSelected);
    }
    // No master target at all: the tank's selected target is the last fallback.
    {
        PetAttackTargetFacts f;
        f.tankSelectedUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::TankSelected);
    }
    // Nothing usable: no pet order.
    {
        PetAttackTargetFacts f;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::None);
        f.currentTargetUsable = false;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::None);
    }
    // The same fallback the master's moving/holding case needs, with every other candidate absent.
    {
        PetAttackTargetFacts f;
        f.tankVictimUsable = true;
        f.tankSelectedUsable = true;
        CHECK(PickPetAttackTarget(f) == PetAttackTargetPick::TankVictim);
    }

    std::printf("pet attack target policy: %d checks passed\n", checks);
    return 0;
}
