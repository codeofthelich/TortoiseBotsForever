#pragma once

// Reaction engine fast path (ReactionEngine::HasReactionWork): when may a
// reaction pass be skipped? A bot with no live player master, full health and
// mana, no victim and no danger aura has nothing to react to, except a chat
// command that is still waiting in its queue (PlayerbotAI::HandleCommands
// drains that queue inside the pass). The old check looked at the master only,
// so a bound hire (the commander stands outside its group, #935) that was idle
// at full health never read `.bot command <bot> talents` or `spells ...`: the
// order sat in the queue and the run's pre-check got "no answer" in every run
// of 2026-10-17 (before the bind, with the hirer as master, it answered in
// 40 ms). Pure decision logic, unit-tested in tools/test_reaction_work_policy.cpp.

#include <cstddef>

namespace TortoiseBots
{

// True when the reaction pass must run whatever the bot's other state says.
inline bool ReactionPassForced(bool hasRealPlayerMaster, std::size_t queuedChatCommands)
{
    return hasRealPlayerMaster || queuedChatCommands > 0;
}

// True when a bot whose boss tactics are armed on a map with an avoid_cast row needs the pass: the reaction trigger (the
// walk out of a listed blast, BossTacticsStrategy) reads the group's attackers, so a bot in combat, or one out of combat
// itself while its group has attackers (a held healer or ranged bot idle at full health with no victim and nobody on
// it), can still stand in the blast.
inline bool BossTacticsReactionPass(bool inCombat, bool groupAttackers)
{
    return inCombat || groupAttackers;
}

// True when a bot that is out of combat itself must run the reaction pass because a party member near it (or that member's
// pet/guardian) is in a real fight: "combat start" (the group-wide "has attackers") is a reaction trigger only, so a member at
// full health and mana, with no follow motion and nobody on it, never joined its party's fight (Dire Maul North 2026-12-14: a
// mage idle 132 s, 4 yd from the fighting healer; Dire Maul West: the tank on a body pull). A bot in combat, or dead, is left
// to the other clauses.
inline bool GroupFightReactionPass(bool inCombatState, bool alive, bool memberNearFighting)
{
    return !inCombatState && alive && memberNearFighting;
}

// One combat target of a member's controlled unit: its victim, or an attacker hitting a passive pet. A duel is not
// the group's fight, a player or friendly target is never a PvE attacker, and the target must pass the same
// attacker-list validity the combat-start scan uses: a guardian-only fight the list cannot target must not wake the
// party or hold its meal.
struct ControlledTargetFacts
{
    bool exists = false;
    bool isPlayer = false;
    bool isFriendly = false;
    bool isDuelOpponentSide = false; // the duel opponent, or a unit it controls
    bool validAttacker = false;      // AttackersValue::IsValid(target, member, bot)
};

// True when the target may count before the attacker-list validity read (which the caller only makes then).
inline bool ControlledTargetCandidate(bool ownerInDuel, ControlledTargetFacts const& t)
{
    return t.exists && !t.isPlayer && !t.isFriendly && !(ownerInDuel && t.isDuelOpponentSide);
}

// True when this target counts as a fight for the controlled unit.
inline bool ControlledTargetCounts(bool ownerInDuel, ControlledTargetFacts const& t)
{
    return ControlledTargetCandidate(ownerInDuel, t) && t.validAttacker;
}

// Facts about one controlled unit (pet or non-totem guardian) of a party member near this bot. The member itself can
// stand out of combat while its pet holds the aggro or takes hits while passive. Only a pet's incoming attackers count:
// the attacker list collects and validates the member's GetPet(), not a non-pet guardian.
struct ControlledFightFacts
{
    bool petOrGuardian = false;
    bool inCombat = false;
    bool inSight = false;
    bool isPet = false;
    bool victimCounts = false;  // its own victim passed ControlledTargetCounts
    bool attackerCounts = false; // an incoming attacker passed ControlledTargetCounts (passive pet under attack)
};

// True when the controlled unit's fight counts as the party's fight.
inline bool ControlledFightCounts(ControlledFightFacts const& f)
{
    return f.petOrGuardian && f.inCombat && f.inSight &&
        (f.victimCounts || (f.isPet && f.attackerCounts));
}

} // namespace TortoiseBots
