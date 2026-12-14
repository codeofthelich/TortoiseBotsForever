#pragma once

#include <cstdint>

namespace ai
{
    enum class MountActionVerdict : std::uint8_t
    {
        None = 0,
        Mount = 1,
        Dismount = 2
    };

    enum class MountCastDecision : std::uint8_t
    {
        None = 0,
        Cast = 1,
        DismountFirst = 2
    };

    struct MountFollowFacts
    {
        bool botMounted = false;
        bool botCastingNonMelee = false;
        bool onTransportOrFlightOrTeleport = false;
        bool indoorsOrRestricted = false;
        bool canAttackTarget = false;
        bool farOrChaseTarget = false;

        bool hasFollowOrWander = false;
        bool hasLeader = false;
        bool leaderMounted = false;
        bool farFromLeader = false;
        bool botInCombat = false;
        bool hasAttackers = false;
        bool hasEnemy = false;
        bool inCombatState = false;

        bool nearGuard = false;
        bool nearStay = false;
        bool nearGatherTarget = false;
        bool travelWorking = false;
        bool nearRpgTarget = false;

        bool travelTravelingCanMount = false;
        bool farRpgTarget = false;
        bool safePlacePreMount = false;
        bool farGuard = false;
        bool farStay = false;
    };

    inline MountActionVerdict MountResult(bool botMounted, bool wantMounted, bool botCastingNonMelee)
    {
        if (wantMounted)
            return botCastingNonMelee ? MountActionVerdict::None : MountActionVerdict::Mount;
        return botMounted ? MountActionVerdict::Dismount : MountActionVerdict::None;
    }

    // Pure mount/dismount decision outside battlegrounds.
    // Every dismount branch stops immediately (returning Dismount when mounted or
    // None when already on foot) rather than falling through to mount rules.
    inline MountActionVerdict DecideMountState(MountFollowFacts const& f)
    {
        if (f.onTransportOrFlightOrTeleport || f.indoorsOrRestricted)
            return MountResult(f.botMounted, false, f.botCastingNonMelee);

        if (f.canAttackTarget)
            return MountResult(f.botMounted, false, f.botCastingNonMelee);

        if (f.farOrChaseTarget)
            return MountResult(f.botMounted, true, f.botCastingNonMelee);

        if (f.nearGuard || f.nearStay)
            return MountResult(f.botMounted, false, f.botCastingNonMelee);

        if (f.hasFollowOrWander && f.hasLeader)
        {
            if (!f.farFromLeader && !f.leaderMounted)
                return MountResult(f.botMounted, false, f.botCastingNonMelee);

            if (f.leaderMounted && !f.hasAttackers)
            {
                if (f.botInCombat)
                    return MountActionVerdict::None;
                return MountResult(f.botMounted, true, f.botCastingNonMelee);
            }

            if (f.farFromLeader && !f.botInCombat)
                return MountResult(f.botMounted, true, f.botCastingNonMelee);
        }

        if (f.nearGatherTarget || f.travelWorking || f.nearRpgTarget)
            return MountResult(f.botMounted, false, f.botCastingNonMelee);

        if (!f.inCombatState && !f.hasEnemy)
        {
            if (f.travelTravelingCanMount)
                return MountResult(f.botMounted, true, f.botCastingNonMelee);

            if (!f.hasAttackers && (f.farRpgTarget || f.safePlacePreMount))
                return MountResult(f.botMounted, true, f.botCastingNonMelee);

            if (f.farGuard || f.farStay)
                return MountResult(f.botMounted, true, f.botCastingNonMelee);
        }

        return MountActionVerdict::None;
    }

    // Decides what Mount() should do for the best usable candidate mount.
    // Prevents re-casting while already on the same mount or casting while
    // mounted when the speed value is stale or zero.
    inline MountCastDecision DecideMountCandidate(bool botIsMounted, bool activeSameMount,
        std::uint32_t currentSpeed, std::uint32_t candidateSpeed)
    {
        if (activeSameMount)
            return MountCastDecision::None;
        if (currentSpeed >= candidateSpeed)
            return MountCastDecision::None;
        if (botIsMounted || currentSpeed > 0)
            return MountCastDecision::DismountFirst;
        return MountCastDecision::Cast;
    }

    // FollowAction's boost-mount check runs before Follow(). When it starts a
    // cast-time mount spell, Follow() must yield for the tick instead of
    // cancelling the cast with InterruptSpell("follow").
    inline bool FollowYieldsToMountCast(bool boostMountActed, bool castingNonMelee)
    {
        return boostMountActed && castingNonMelee;
    }

    // Routine out-of-combat buff triggers defer while mounted and either
    // traveling or following a mounted, moving leader.
    inline bool DeferBuffWhileMounted(bool inCombat, bool botMounted, bool traveling,
        bool followsLeader, bool leaderMounted, bool leaderOrBotMoving)
    {
        if (inCombat || !botMounted)
            return false;
        if (traveling)
            return true;
        return followsLeader && leaderMounted && leaderOrBotMoving;
    }
}
