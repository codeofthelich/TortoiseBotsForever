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

    // Stop distance for the in-combat walk toward the leader: close enough to
    // fight or see the leader's attackers without stacking on the leader.
    constexpr float kLeaderFightApproachStopYd = 5.0f;

    // Whether a candidate may anchor the leader-fight approach: the bot's
    // master, group leader or a tank, not the bot itself, alive and present on
    // the bot's map and instance and in combat.
    inline bool LeaderFightAnchorEligible(bool leaderMasterOrTank, bool self, bool alive, bool inWorld,
        bool beingTeleported, bool anchorInCombat, bool sameMapAndInstance)
    {
        return leaderMasterOrTank && !self && alive && inWorld && !beingTeleported &&
            anchorInCombat && sameMapAndInstance;
    }

    // Whether a party bot in the combat state that cannot pick a target must
    // walk toward its fighting leader/master/tank: alive, no target, the
    // player order allows joining, the anchor fights on the same map and
    // instance, and the bot is farther than the stop distance and no farther
    // than ReactDistance.
    inline bool LeaderFightApproachWanted(bool inCombatState, bool alive, bool hasTarget,
        bool joinAllowed, bool anchorInCombat, bool sameMapAndInstance, float distance,
        float reactDistance, float stopDistance = kLeaderFightApproachStopYd)
    {
        if (!inCombatState || !alive || hasTarget || !joinAllowed)
            return false;
        if (!sameMapAndInstance || !anchorInCombat || distance < 0.0f)
            return false;
        return distance > stopDistance && distance <= reactDistance;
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
