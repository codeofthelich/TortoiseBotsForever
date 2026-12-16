// Standalone test for ai/playerbot/policy/combat/PetHoldPolicy.h: whose pet counts for the party
// (IsFriendlyPet, the pure half of PlayerbotAI::IsFriendlyPetHold) and when the party's pet holding a mob makes the
// tank stand down (PetHoldStandsTankDown, read by PlayerbotAI::PetHoldsMobForTank).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_pet_hold_policy.cpp -o /tmp/test_pet_hold_policy
//   /tmp/test_pet_hold_policy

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

// A summon as the core describes it: IsPet() is UNIT_MASK_PET, which a hunter pet and a warlock demon carry and a
// guardian (water elemental, Infernal, trinket summon) does not.
static PetOwnerFacts Summon(bool isPet, bool ownerIsBot, bool ownerIsMaster, bool ownerInGroup)
{
    PetOwnerFacts in;
    in.victimIsPet = isPet;
    in.hasOwnerPlayer = true;
    in.ownerIsBot = ownerIsBot;
    in.ownerIsMaster = ownerIsMaster;
    in.ownerInBotsGroup = ownerInGroup;
    return in;
}

static PetHoldFacts Hold(float healthPct, bool boss = false, bool tankIgnoreRow = false, int floorPct = 35)
{
    PetHoldFacts in;
    in.friendlyPet = true;
    in.petHealthPct = healthPct;
    in.takeBackBelowPct = floorPct;
    in.mobIsBoss = boss;
    in.planLeavesMobToPet = tankIgnoreRow;
    return in;
}

static void Ownership()
{
    // A hunter bot's own pet, read by that hunter bot (owner == bot; a group always includes the bot).
    CHECK(IsFriendlyPet(Summon(true, true, false, true)));
    // The rule never reads the pet's family: a warlock demon and a hunter pet both carry UNIT_MASK_PET, so what counts
    // is who owns it. A warlock bot's demon, read by the tank bot in the same group.
    CHECK(IsFriendlyPet(Summon(true, false, false, true)));
    // The real player is both the tank's master and a group member.
    CHECK(IsFriendlyPet(Summon(true, false, true, true)));
    // The bot's master's pet, even when the master is not (yet) in the bot's group.
    CHECK(IsFriendlyPet(Summon(true, false, true, false)));
    // A pet of a stranger (no group, not the master): not the party's.
    CHECK(!IsFriendlyPet(Summon(true, false, false, false)));
    // A guardian (a mage's water elemental) of a group member: never counts, so the tank takes its mob.
    CHECK(!IsFriendlyPet(Summon(false, false, false, true)));
    // ...not even the bot's own or its master's guardian.
    CHECK(!IsFriendlyPet(Summon(false, true, true, true)));
    // A pet with no owning player (a creature's own pet): no.
    PetOwnerFacts ownerless = Summon(true, false, false, false);
    ownerless.hasOwnerPlayer = false;
    CHECK(!IsFriendlyPet(ownerless));
    // A player victim is never a pet, whatever the other facts say.
    PetOwnerFacts player = Summon(true, true, true, true);
    player.victimIsPlayer = true;
    CHECK(!IsFriendlyPet(player));
}

static void StandDown()
{
    // A healthy pet holds a trash mob: the tank stands down.
    CHECK(PetHoldStandsTankDown(Hold(100.0f)));
    CHECK(PetHoldStandsTankDown(Hold(35.0f)));
    // Below the floor the pet is dying: the tank takes the mob back.
    CHECK(!PetHoldStandsTankDown(Hold(34.9f)));
    CHECK(!PetHoldStandsTankDown(Hold(0.0f)));
    // The floor is the config value, not a constant.
    CHECK(PetHoldStandsTankDown(Hold(20.0f, false, false, 15)));
    CHECK(!PetHoldStandsTankDown(Hold(20.0f, false, false, 50)));
    // Floor 0: never take back on health.
    CHECK(PetHoldStandsTankDown(Hold(1.0f, false, false, 0)));
    // A boss is never left to a pet, healthy or not, without a plan row.
    CHECK(!PetHoldStandsTankDown(Hold(100.0f, true)));
    CHECK(!PetHoldStandsTankDown(Hold(100.0f, true, false, 0)));
    // A `tank_ignore` row keeps the tanks off the creature: stand down, boss or not, dying pet or not.
    CHECK(PetHoldStandsTankDown(Hold(100.0f, true, true)));
    CHECK(PetHoldStandsTankDown(Hold(10.0f, true, true)));
    CHECK(PetHoldStandsTankDown(Hold(10.0f, false, true)));
    // Not the party's pet: nothing to stand down for, whatever else holds.
    PetHoldFacts stranger = Hold(100.0f, false, true);
    stranger.friendlyPet = false;
    CHECK(!PetHoldStandsTankDown(stranger));
}

static void Recovery()
{
    PetHoldFacts pet = Hold(34.9f);
    CHECK(PetNeedsRescue(pet));
    pet.wasRecovering = PetNeedsRescue(pet);
    pet.petHealthPct = 35.0f;
    CHECK(!PetHoldStandsTankDown(pet));
    pet.petHealthPct = 39.9f;
    CHECK(!PetHoldStandsTankDown(pet));
    pet.petHealthPct = 40.0f;
    CHECK(PetHoldStandsTankDown(pet));
    pet.wasRecovering = PetNeedsRescue(pet);
    pet.petHealthPct = 36.0f;
    CHECK(PetHoldStandsTankDown(pet));

    pet.wasRecovering = true;
    pet.takeBackBelowPct = 98;
    pet.petHealthPct = 99.9f;
    CHECK(!PetHoldStandsTankDown(pet));
    pet.petHealthPct = 100.0f;
    CHECK(PetHoldStandsTankDown(pet));
    pet.takeBackBelowPct = 0;
    pet.petHealthPct = 1.0f;
    CHECK(PetHoldStandsTankDown(pet));
}

static void RaidElites()
{
    PetHoldFacts elite = Hold(100.0f, false, false, 0);
    elite.mobIsElite = true;
    CHECK(PetHoldStandsTankDown(elite));
    elite.inRaidInstance = true;
    CHECK(!PetHoldStandsTankDown(elite));
    elite.planLeavesMobToPet = true;
    CHECK(PetHoldStandsTankDown(elite));
    elite.planLeavesMobToPet = false;
    elite.takeRaidElites = false;
    CHECK(PetHoldStandsTankDown(elite));
    elite.mobIsBoss = true;
    CHECK(!PetHoldStandsTankDown(elite));
    PetHoldFacts normal = Hold(35.0f);
    normal.inRaidInstance = true;
    CHECK(PetHoldStandsTankDown(normal));
}

int main()
{
    Ownership();
    StandDown();
    Recovery();
    RaidElites();
    std::printf("OK test_pet_hold_policy (%d checks)\n", checks);
    return 0;
}
