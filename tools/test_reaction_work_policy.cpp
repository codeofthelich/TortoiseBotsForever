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

    // A member's pet or guardian in a real fight counts: the pet holds aggro on a hostile creature the attacker list
    // validates (the member itself stands out of combat).
    ControlledFightFacts petFight;
    petFight.petOrGuardian = true;
    petFight.inCombat = true;
    petFight.hasVictim = true;
    petFight.victimValidAttacker = true;
    petFight.inSight = true;
    CHECK(ControlledFightCandidate(petFight));
    CHECK(ControlledFightCounts(petFight));

    // Guardian-only aggro: the victim is hostile but the attacker list cannot validate it (it does not threaten the
    // member or the member's pet), so it must not wake the party or hold its meal.
    ControlledFightFacts guardianOnly = petFight;
    guardianOnly.victimValidAttacker = false;
    CHECK(ControlledFightCandidate(guardianOnly));
    CHECK(!ControlledFightCounts(guardianOnly));

    // A dueling pet fighting the opponent's pet (a unit the duel opponent controls) is not the group's fight.
    ControlledFightFacts duelPetVsPet = petFight;
    duelPetVsPet.ownerInDuel = true;
    duelPetVsPet.victimIsDuelOpponentSide = true;
    CHECK(!ControlledFightCandidate(duelPetVsPet));
    CHECK(!ControlledFightCounts(duelPetVsPet));

    // A dueling pet targeting the opposing player is a player/duel victim, never a party fight.
    ControlledFightFacts duelPetVsPlayer = petFight;
    duelPetVsPlayer.ownerInDuel = true;
    duelPetVsPlayer.victimIsPlayer = true;
    duelPetVsPlayer.victimIsDuelOpponentSide = true;
    CHECK(!ControlledFightCandidate(duelPetVsPlayer));
    CHECK(!ControlledFightCounts(duelPetVsPlayer));

    // Passively taking hits during a duel (no victim to validate) does not count either.
    ControlledFightFacts duelPetPassive = petFight;
    duelPetPassive.ownerInDuel = true;
    duelPetPassive.hasVictim = false;
    duelPetPassive.victimValidAttacker = false;
    CHECK(!ControlledFightCandidate(duelPetPassive));
    CHECK(!ControlledFightCounts(duelPetPassive));

    // A player or friendly victim is never a PvE party fight, in or out of a duel.
    ControlledFightFacts friendlyVictim = petFight;
    friendlyVictim.victimIsFriendly = true;
    CHECK(!ControlledFightCandidate(friendlyVictim));
    CHECK(!ControlledFightCounts(friendlyVictim));
    ControlledFightFacts playerVictim = petFight;
    playerVictim.victimIsPlayer = true;
    CHECK(!ControlledFightCandidate(playerVictim));
    CHECK(!ControlledFightCounts(playerVictim));

    // A dueling member's pet fighting an unrelated hostile creature is still a real fight.
    ControlledFightFacts duelUnrelatedMob = petFight;
    duelUnrelatedMob.ownerInDuel = true;
    CHECK(ControlledFightCandidate(duelUnrelatedMob));
    CHECK(ControlledFightCounts(duelUnrelatedMob));

    // The unit must still be a pet or non-totem guardian, in combat, with a victim in sight.
    ControlledFightFacts totem = petFight;
    totem.petOrGuardian = false;
    CHECK(!ControlledFightCandidate(totem));
    ControlledFightFacts outOfCombat = petFight;
    outOfCombat.inCombat = false;
    CHECK(!ControlledFightCandidate(outOfCombat));
    ControlledFightFacts noVictim = petFight;
    noVictim.hasVictim = false;
    noVictim.victimValidAttacker = false;
    CHECK(!ControlledFightCandidate(noVictim));
    ControlledFightFacts farAway = petFight;
    farAway.inSight = false;
    CHECK(!ControlledFightCandidate(farAway));

    std::printf("test_reaction_work_policy: %d checks passed\n", checks);
    return 0;
}
