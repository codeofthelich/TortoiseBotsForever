#pragma once

// Pure decisions for a party bot joining the fight its leader (master, group
// leader or party tank) has started, and for the player's movement orders
// that still win over it.
// No core includes; tested in tools/test_leader_fight_join_policy.cpp.

namespace ai
{
    // A stay or passive order (the addon's stay / hold / passive) always wins:
    // the bot does not extend its reaction to a distant leader's fight.
    inline bool LeaderFightJoinAllowed(bool stayOrdered, bool passiveOrdered)
    {
        return !stayOrdered && !passiveOrdered;
    }

    // Reach for a group member's attackers: sight distance normally; when the
    // member is the bot's master, its group leader or a tank, is in combat,
    // shares the bot's map and instance and the bot's order allows joining,
    // their attackers count out to AiPlayerbot.ReactDistance. Never narrower
    // than sight.
    inline float GroupMemberAttackersRange(bool sameMapAndInstance, bool leaderMasterOrTank,
        bool memberInCombat, bool joinAllowed, float sightDistance, float reactDistance)
    {
        if (!sameMapAndInstance)
            return 0.0f;
        if (joinAllowed && leaderMasterOrTank && memberInCombat && reactDistance > sightDistance)
            return reactDistance;
        return sightDistance;
    }

    inline bool GroupMemberAttackersInRange(bool sameMapAndInstance, float distance,
        bool leaderMasterOrTank, bool memberInCombat, bool joinAllowed,
        float sightDistance, float reactDistance)
    {
        if (!sameMapAndInstance || distance < 0.0f)
            return false;
        return distance <= GroupMemberAttackersRange(sameMapAndInstance, leaderMasterOrTank,
            memberInCombat, joinAllowed, sightDistance, reactDistance);
    }

    // Reach from which "party member to heal" may pick a tank/leader/master
    // in combat: the normal two-times heal envelope, extended to
    // AiPlayerbot.ReactDistance so a healer can walk to the tank the party is
    // helping. Out of combat and under a stay/passive order it stays the
    // normal envelope.
    inline float HealTargetPickRange(float baseRange, float reactDistance, bool sameMapAndInstance,
        bool leaderMasterOrTank, bool memberInCombat, bool joinAllowed)
    {
        if (!sameMapAndInstance || !leaderMasterOrTank || !memberInCombat || !joinAllowed)
            return baseRange;
        return reactDistance > baseRange ? reactDistance : baseRange;
    }
}
