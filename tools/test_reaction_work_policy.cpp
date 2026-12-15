// Standalone regression test for the reaction pass gate
// (runtime/ReactionWorkPolicy.h): a queued chat command forces the pass even
// for a masterless, idle bot; a bot out of combat itself runs it when a party
// member near it is fighting (the group fight rule).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_reaction_work_policy.cpp -o /tmp/test_reaction_work
//   /tmp/test_reaction_work

#include "../runtime/ReactionWorkPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots;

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
    // A hirer is the master: every pass runs (the hire-time check answers at once).
    CHECK(ReactionPassForced(true, 0));
    CHECK(ReactionPassForced(true, 3));
    // A bound hire has no player master: an idle bot with an empty queue may skip.
    CHECK(!ReactionPassForced(false, 0));
    // ... but a waiting `talents` / `spells` order must be read (Ragefire and Uldaman, 2026-10-17).
    CHECK(ReactionPassForced(false, 1));
    CHECK(ReactionPassForced(false, 5));

    // A bot whose boss tactics are armed on a map with an avoid_cast row (the caller's gate): the pass runs in combat,
    // and out of combat itself while the group has attackers (a held healer or ranged bot idle at full health with no
    // victim and nobody on it); with neither, nothing can cast next to it.
    CHECK(BossTacticsReactionPass(true, false));
    CHECK(BossTacticsReactionPass(false, true));
    CHECK(BossTacticsReactionPass(true, true));
    CHECK(!BossTacticsReactionPass(false, false));

    // A bot out of combat itself runs the reaction pass when a party member near it is in a real fight, even at full health
    // and mana with no follow motion and nobody on it (the Dire Maul mage idle 4 yd from the fighting healer; the Dire Maul
    // West tank on a body pull). A bot in combat or dead is left to the other clauses, and an idle party with nobody fighting
    // may still skip.
    CHECK(GroupFightReactionPass(false, true, true));
    CHECK(!GroupFightReactionPass(false, true, false));
    CHECK(!GroupFightReactionPass(true, true, true));
    CHECK(!GroupFightReactionPass(true, true, false));
    CHECK(!GroupFightReactionPass(false, false, true));

    // One valid hostile target: a pet's victim (the attacker list validates it for the member).
    ControlledTargetFacts hostileTarget;
    hostileTarget.exists = true;
    hostileTarget.validAttacker = true;
    CHECK(ControlledTargetCandidate(false, hostileTarget));
    CHECK(ControlledTargetCounts(false, hostileTarget));

    // Guardian-only aggro: the target exists but the attacker list cannot validate it (a guardian is not GetPet()),
    // so it must not wake the party or hold its meal.
    ControlledTargetFacts guardianOnlyTarget = hostileTarget;
    guardianOnlyTarget.validAttacker = false;
    CHECK(ControlledTargetCandidate(false, guardianOnlyTarget));
    CHECK(!ControlledTargetCounts(false, guardianOnlyTarget));

    // A dueling pet fighting the opponent's pet (a unit the duel opponent controls) is not the group's fight.
    ControlledTargetFacts duelPetTarget = hostileTarget;
    duelPetTarget.isDuelOpponentSide = true;
    CHECK(!ControlledTargetCandidate(true, duelPetTarget));
    CHECK(!ControlledTargetCounts(true, duelPetTarget));

    // A dueling pet targeting the opposing player is a player/duel target, never a party fight.
    ControlledTargetFacts duelPlayerTarget = hostileTarget;
    duelPlayerTarget.isPlayer = true;
    duelPlayerTarget.isDuelOpponentSide = true;
    CHECK(!ControlledTargetCandidate(true, duelPlayerTarget));
    CHECK(!ControlledTargetCounts(true, duelPlayerTarget));

    // A player or friendly target is never a PvE party fight, in or out of a duel.
    ControlledTargetFacts friendlyTarget = hostileTarget;
    friendlyTarget.isFriendly = true;
    CHECK(!ControlledTargetCandidate(false, friendlyTarget));
    CHECK(!ControlledTargetCounts(false, friendlyTarget));
    ControlledTargetFacts playerTarget = hostileTarget;
    playerTarget.isPlayer = true;
    CHECK(!ControlledTargetCandidate(false, playerTarget));
    CHECK(!ControlledTargetCounts(false, playerTarget));

    // A dueling member's pet fighting an unrelated hostile creature is still a real fight.
    CHECK(ControlledTargetCandidate(true, hostileTarget));
    CHECK(ControlledTargetCounts(true, hostileTarget));

    // A member's pet or guardian in a real fight counts: the pet holds aggro on a validated target while the member
    // itself stands out of combat.
    ControlledFightFacts petFight;
    petFight.petOrGuardian = true;
    petFight.inCombat = true;
    petFight.inSight = true;
    petFight.isPet = true;
    petFight.victimCounts = true;
    CHECK(ControlledFightCounts(petFight));

    // A passive pet under attack: it has no victim, but the incoming attacker is the validated target.
    ControlledFightFacts passivePetAttacked = petFight;
    passivePetAttacked.victimCounts = false;
    passivePetAttacked.attackerCounts = true;
    CHECK(ControlledFightCounts(passivePetAttacked));

    // Only the actual pet's incoming attackers count: a non-pet guardian taking hits the attacker list does not
    // collect/validate stays ignored.
    ControlledFightFacts passiveGuardianAttacked = passivePetAttacked;
    passiveGuardianAttacked.isPet = false;
    CHECK(!ControlledFightCounts(passiveGuardianAttacked));

    // Passive duel pet taking hits from a duel-side target is excluded by the target filter.
    ControlledFightFacts passiveDuelPet = petFight;
    passiveDuelPet.victimCounts = false;
    passiveDuelPet.attackerCounts = ControlledTargetCounts(true, duelPetTarget);
    CHECK(!ControlledFightCounts(passiveDuelPet));

    // No victim and no incoming attacker: nothing to wake for.
    ControlledFightFacts passiveNoAttacker = petFight;
    passiveNoAttacker.victimCounts = false;
    passiveNoAttacker.attackerCounts = false;
    CHECK(!ControlledFightCounts(passiveNoAttacker));

    // The unit must still be a pet or non-totem guardian, in combat, in sight.
    ControlledFightFacts totem = petFight;
    totem.petOrGuardian = false;
    CHECK(!ControlledFightCounts(totem));
    ControlledFightFacts outOfCombat = petFight;
    outOfCombat.inCombat = false;
    CHECK(!ControlledFightCounts(outOfCombat));
    ControlledFightFacts farAway = petFight;
    farAway.inSight = false;
    CHECK(!ControlledFightCounts(farAway));

    std::printf("test_reaction_work_policy: %d checks passed\n", checks);
    return 0;
}
