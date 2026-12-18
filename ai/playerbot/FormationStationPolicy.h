#pragma once

// Formation slot-keeping, moving or idle. A follow slot is usually closer to
// the leader than the follow generator's own dead zone (the two combat
// reaches plus the asked range, about 4.5 yd), so a bot left to the core
// follow stands several yards off its slot and the shape is gone. This header
// owns the pure decision (walk to the slot now, keep the walk aimed at a
// moving slot, or leave the bot alone) and the trigger and action own the
// game state, so the rule stays testable in
// tools/test_formation_station_policy.cpp. No core includes.

#include <cmath>
#include <cstdint>
#include "FollowDeadZonePolicy.h"

namespace ai
{
    // Hysteresis band (2D yards). The station re-arms when the bot stands
    // more than kEnter off its slot and keeps aiming until it is inside
    // kExit. Walking for less than the band would jitter the bot every tick;
    // kEnter sits well inside the shared follow dead zone (FollowDeadZonePolicy.h),
    // so a bot the core follow parked out of formation still corrects.
    constexpr float kFormationStationEnterYd = 1.5f;
    constexpr float kFormationStationExitYd = 1.0f;

    // A moving leader carries the slot with it. The walk is re-aimed at most
    // once per kReaimMs, and only after the slot moved kReaimYd from the aim,
    // so a walk in flight is not re-planned every tick.
    constexpr std::uint32_t kFormationStationReaimMs = 500;
    constexpr float kFormationStationReaimYd = 0.5f;

    // No headway: a walk the navmesh refuses, or one it accepts and the bot
    // never lands, is retried a few times; then the bot gives the station walk
    // up until the leader has moved on (the follow action then takes the bot
    // back; a walk that never lands cannot repeat forever).
    constexpr int kFormationStationAims = 3;
    constexpr float kFormationStationHeadwayYd = 0.5f;

    // A leader that has not moved this far since the bot last settled does
    // not re-arm a walk. The chaos formation re-rolls its random slot every
    // 3 s; chasing each roll would fidget the bot in place.
    constexpr float kFormationStationLeaderStillYd = 0.5f;

    // A leader turning in place moves a facing-relative slot without moving
    // the leader. Small turns (up to ~45 degrees) are ignored: the station
    // keeps the facing it settled with, so the slot does not move under the
    // bot. A larger turn is a new facing; the station re-arms only when the
    // slot actually moved past the exit tolerance.
    constexpr float kFormationStationTurnRad = 0.7853981633974483f;

    // The station owns the bot only near its slot. The slot can stand well out
    // from the leader (the outer column of a five-wide line at the dungeon
    // follow range is 8 yd out), so the reach follows the slot, not the
    // leader: past the slot's own leader distance plus the shared follow dead
    // zone the follow action's walk is the cheaper route, and a slot aimed at
    // from there is stale by the time the bot gets there.
    constexpr float kFormationStationOwnYd = kFollowDeadZoneYd;

    // The trigger's reach test, kept here so the dungeon line case has a
    // standalone check: the bot may stand farther from the leader than the
    // slot does, but not farther than the margin allows.
    inline bool FormationStationInReach(float botLeaderYd, float slotLeaderYd)
    {
        return botLeaderYd <= slotLeaderYd + kFormationStationOwnYd;
    }

    // How long the leader has to stand still before its stop re-arms one walk
    // down to the exit tolerance (the moving band alone leaves a bot 1-1.5 yd
    // off after every walk).
    constexpr std::uint32_t kFormationStationStopMs = 250;

    // Per-bot station memory for the formation the bot is set to. Shared by
    // the trigger and both movement actions through the bot's last movement
    // value, so the yield decision and the walk read one state.
    struct FormationStationMemory
    {
        unsigned int formation = 0; // serial of the formation this memory is for
        bool walking = false;       // the station walks this bot to its slot
        bool settled = false;       // leave the bot alone until the leader moves
        bool gaveUp = false;        // the slot failed: only the leader re-arms it
        float settleLeaderX = 0.0f; // leader when the bot last settled
        float settleLeaderY = 0.0f;
        float settleLeaderFacing = 0.0f; // leader facing when the bot last settled
        float settleSlotX = 0.0f;   // slot when the bot last settled
        float settleSlotY = 0.0f;
        float settleBotX = 0.0f;    // bot when it last settled
        float settleBotY = 0.0f;
        float leaderX = 0.0f;       // leader at this tick
        float leaderY = 0.0f;
        float stableLeaderFacing = 0.0f; // facing the slot is computed with
        bool hasStableFacing = false;
        float prevLeaderX = 0.0f;   // leader at the previous tick
        float prevLeaderY = 0.0f;
        std::uint32_t stillSinceMs = 0; // when the leader last moved
        bool stillConfirmed = false;    // the current stop was already detected
        bool stopWalkDue = false;       // the stop re-arms one walk down to kExit
        float aimX = 0.0f;          // slot the last walk was sent to
        float aimY = 0.0f;
        std::uint32_t aimMs = 0;    // when that walk was sent
        float aimDistanceYd = 0.0f; // slot distance when it was sent
        bool aimAccepted = false;   // the last walk was accepted, not refused
        int aims = 0;               // walks that failed: refused or stopped short
        // The slot of this tick, stamped by the trigger and read by the
        // action: one formation location per tick.
        float slotX = 0.0f;
        float slotY = 0.0f;
        float slotZ = 0.0f;
        unsigned int slotMap = 0;
        bool slotFresh = false;
        bool wantWalk = false;      // issue a walk to the slot this tick
    };

    // 2D distance between two points. The caller passes the bot and slot
    // coordinates; kept here so the test exercises the same math.
    inline float FormationStationDistance(float botX, float botY, float slotX, float slotY)
    {
        float const dx = botX - slotX;
        float const dy = botY - slotY;
        return std::sqrt(dx * dx + dy * dy);
    }

    inline float FormationStationNormalizeAngle(float angle)
    {
        constexpr float kPi = 3.14159265358979323846f;
        while (angle > kPi)
            angle -= 2.0f * kPi;
        while (angle < -kPi)
            angle += 2.0f * kPi;
        return angle;
    }

    inline float FormationStationAngleDiff(float a, float b)
    {
        if (!std::isfinite(a) || !std::isfinite(b))
            return 0.0f;
        return std::fabs(FormationStationNormalizeAngle(a - b));
    }

    inline void FormationStationRotatePoint(float cx, float cy, float x, float y, float angle,
        float& outX, float& outY)
    {
        float const dx = x - cx;
        float const dy = y - cy;
        float const c = std::cos(angle);
        float const s = std::sin(angle);
        outX = cx + dx * c - dy * s;
        outY = cy + dx * s + dy * c;
    }

    // The trigger's fast path: the leader has neither moved nor turned far
    // enough to change the station's facing, so the settled slot is unchanged.
    inline bool FormationStationLeaderStill(FormationStationMemory const& memory,
        float leaderX, float leaderY, float leaderFacing)
    {
        if (FormationStationDistance(leaderX, leaderY, memory.settleLeaderX, memory.settleLeaderY) >
            kFormationStationLeaderStillYd)
            return false;
        return !memory.hasStableFacing ||
            FormationStationAngleDiff(leaderFacing, memory.stableLeaderFacing) <= kFormationStationTurnRad;
    }

    // Gives this slot up: the station stands aside until the leader moves on,
    // and the follow action owns the bot again.
    inline void FormationStationGiveUp(FormationStationMemory& memory, float botX, float botY)
    {
        memory.walking = false;
        memory.settled = true;
        memory.gaveUp = true;
        memory.stopWalkDue = false;
        memory.settleLeaderX = memory.leaderX;
        memory.settleLeaderY = memory.leaderY;
        memory.settleLeaderFacing = memory.stableLeaderFacing;
        memory.settleSlotX = memory.slotX;
        memory.settleSlotY = memory.slotY;
        memory.settleBotX = botX;
        memory.settleBotY = botY;
    }

    // The trigger owns the "where and when" half: it stamps this tick's slot
    // and decides whether a walk should be issued now. A new formation serial
    // starts the memory over. The bot settles inside kExit; a bot inside the
    // band but past kEnter keeps its old walk (hysteresis); a slot that moves
    // is re-aimed on the throttle above, and a walk that stopped short of the
    // slot is re-sent once the bot has stopped moving.
    inline void FormationStationTick(FormationStationMemory& memory, unsigned int formation,
        float botX, float botY, float leaderX, float leaderY, float leaderFacing,
        float slotX, float slotY, float slotZ, unsigned int slotMap,
        bool botMoving, std::uint32_t nowMs)
    {
        if (memory.formation != formation)
        {
            memory = FormationStationMemory();
            memory.formation = formation;
        }

        // Keep the slot on the facing the station settled with until the
        // leader turns past the threshold; then take the new facing. The
        // caller's slot is computed from the live facing, so rotate it back
        // to the stable facing about the leader.
        if (!memory.hasStableFacing ||
            FormationStationAngleDiff(leaderFacing, memory.stableLeaderFacing) > kFormationStationTurnRad)
        {
            memory.stableLeaderFacing = leaderFacing;
            memory.hasStableFacing = true;
        }
        float const facingCorrection = FormationStationNormalizeAngle(memory.stableLeaderFacing - leaderFacing);
        if (std::fabs(facingCorrection) > 1e-4f)
            FormationStationRotatePoint(leaderX, leaderY, slotX, slotY, facingCorrection, slotX, slotY);

        memory.leaderX = leaderX;
        memory.leaderY = leaderY;
        memory.slotX = slotX;
        memory.slotY = slotY;
        memory.slotZ = slotZ;
        memory.slotMap = slotMap;
        memory.slotFresh = true;
        memory.wantWalk = false;

        float const distance = FormationStationDistance(botX, botY, slotX, slotY);
        if (distance != distance) // NaN: no slot this tick
        {
            memory.walking = false;
            return;
        }

        // The leader's own stop re-arms one walk, down to the exit tolerance:
        // after walking, the followers re-take their exact slots, not just the
        // moving band. Detected from the leader's movement, so a client whose
        // movement flag never reaches the server still re-arms.
        bool const leaderMovedThisTick =
            FormationStationDistance(leaderX, leaderY, memory.prevLeaderX, memory.prevLeaderY) > 0.02f;
        memory.prevLeaderX = leaderX;
        memory.prevLeaderY = leaderY;
        bool const firstTick = memory.stillSinceMs == 0;
        if (firstTick || leaderMovedThisTick)
            memory.stillSinceMs = nowMs;
        // The first tick only starts the clock: a bot already standing beside
        // a standing leader is not a stop.
        if (firstTick)
            memory.stillConfirmed = true;
        else
        {
            bool const still = nowMs - memory.stillSinceMs >= kFormationStationStopMs;
            if (still && !memory.stillConfirmed)
            {
                memory.stillConfirmed = true;
                memory.stopWalkDue = true;
            }
            else if (!still)
                memory.stillConfirmed = false;
        }

        if (distance <= kFormationStationExitYd)
        {
            memory.walking = false;
            memory.aims = 0;
            memory.settled = true;
            memory.settleLeaderX = leaderX;
            memory.settleLeaderY = leaderY;
            memory.settleLeaderFacing = memory.stableLeaderFacing;
            memory.settleSlotX = slotX;
            memory.settleSlotY = slotY;
            memory.settleBotX = botX;
            memory.settleBotY = botY;
            return;
        }

        // The leader moving on, or the bot itself leaving the slot it settled
        // on (a formation change, a knockback), arms the walk again. A slot
        // that only moved under the bot is the chaos re-roll and stays quiet.
        // A slot the station gave up on waits for the leader: the follow
        // action moving the bot must not re-arm it (that would oscillate).
        bool const leaderMovedSinceSettle =
            FormationStationDistance(leaderX, leaderY, memory.settleLeaderX, memory.settleLeaderY) >
                kFormationStationLeaderStillYd;
        bool const leaderTurnedSinceSettle = memory.hasStableFacing &&
            FormationStationAngleDiff(memory.stableLeaderFacing, memory.settleLeaderFacing) >
                kFormationStationTurnRad;
        bool const slotMovedSinceSettle =
            FormationStationDistance(slotX, slotY, memory.settleSlotX, memory.settleSlotY) >
                kFormationStationExitYd;
        bool const leaderReArmed = leaderMovedSinceSettle ||
            (leaderTurnedSinceSettle && slotMovedSinceSettle);
        bool const botMovedSinceSettle =
            FormationStationDistance(botX, botY, memory.settleBotX, memory.settleBotY) > kFormationStationExitYd;
        if (memory.gaveUp && leaderReArmed)
            memory.gaveUp = false;
        bool const armed = !memory.settled || leaderReArmed ||
            (!memory.gaveUp && botMovedSinceSettle);

        if (!memory.walking)
        {
            bool const stopWalk = memory.stopWalkDue && !memory.gaveUp;
            // Walking needs the enter band; the leader's own stop re-arms a
            // walk down to the exit tolerance so the followers re-take their
            // slots. Otherwise the still-leader gate keeps a re-rolled slot
            // (chaos) from walking the bot to a new random spot every few
            // seconds.
            if (!(distance > kFormationStationEnterYd || (stopWalk && distance > kFormationStationExitYd)))
                return;
            if (!armed && !stopWalk)
                return;

            memory.stopWalkDue = false;
            memory.walking = true;
            memory.aims = 0;
            memory.aimMs = 0;
            memory.wantWalk = true;
            return;
        }
        memory.stopWalkDue = false;

        if (memory.aimMs == 0)
        {
            memory.wantWalk = true;
            return;
        }

        bool const slotMoved =
            FormationStationDistance(slotX, slotY, memory.aimX, memory.aimY) > kFormationStationReaimYd;
        bool const stoppedShort = !botMoving && distance > kFormationStationEnterYd;
        // A walk MoveTo accepted but the bot never landed: the same failure as
        // a refusal, and it spends the same budget. A re-aim at a moving slot
        // is normal travel and is never counted.
        bool const landedShort = stoppedShort && memory.aimAccepted;
        if ((slotMoved || stoppedShort) && nowMs - memory.aimMs >= kFormationStationReaimMs)
        {
            if (landedShort && !slotMoved && ++memory.aims >= kFormationStationAims)
            {
                FormationStationGiveUp(memory, botX, botY);
                return;
            }
            memory.wantWalk = true;
        }
    }

    // The action reports the walk it just sent. A walk that closes the gap
    // resets the retry budget; a refusal spends it, and after
    // kFormationStationAims failures (refused, or accepted and stopped short,
    // see FormationStationTick) the station gives the bot up until the leader
    // moves (the follow action then owns it again).
    inline void FormationStationAimed(FormationStationMemory& memory, float botX, float botY,
        std::uint32_t nowMs, bool moved)
    {
        float const distance = FormationStationDistance(botX, botY, memory.slotX, memory.slotY);
        if (memory.aims > 0 && distance <= memory.aimDistanceYd - kFormationStationHeadwayYd)
            memory.aims = 0;

        memory.aimMs = nowMs;
        memory.aimDistanceYd = distance;
        memory.aimAccepted = moved;
        if (moved)
        {
            memory.aimX = memory.slotX;
            memory.aimY = memory.slotY;
            return;
        }

        if (++memory.aims >= kFormationStationAims)
            FormationStationGiveUp(memory, botX, botY);
    }

    // #1248: whether the bot's live point move is the station's own slot walk: the station's last walk was accepted and the bot's spline is still
    // running to that slot (the spline's own end, within kFormationWalkOwnYd of the slot it was sent to). A point move the station did not send (a
    // pull's walk, a stay walk, a spell's step) ends elsewhere and is not its.
    constexpr float kFormationWalkOwnYd = 3.0f;
    inline bool FormationWalkInFlight(FormationStationMemory const& memory, bool splineRunning, float destX, float destY)
    {
        return memory.aimAccepted && splineRunning && FormationStationDistance(destX, destY, memory.aimX, memory.aimY) <= kFormationWalkOwnYd;
    }

    // The station owns the bot while a slot walk is in flight; the follow
    // action yields to it, because the follow generator's dead zone would park
    // the bot out of formation.
    inline bool FormationStationOwns(FormationStationMemory const& memory, unsigned int formation)
    {
        return memory.walking && memory.formation == formation && memory.slotFresh;
    }

    // Whether the station holds the bot on (or within the hysteresis band of)
    // its slot. A bot there has been told to stand on the slot (the station
    // will not walk it until it passes kEnter), so a party member standing on
    // the slot must not push it off and have the station walk it back. A
    // station that gave up, or a bot far from its slot, does not hold it.
    inline bool FormationStationHoldsSlot(FormationStationMemory const& memory, unsigned int formation,
        unsigned int botMap, float botX, float botY)
    {
        if (memory.formation != formation || memory.gaveUp || memory.slotMap != botMap)
            return false;
        if (!memory.settled && !memory.walking)
            return false;
        float const slotX = memory.walking ? memory.slotX : memory.settleSlotX;
        float const slotY = memory.walking ? memory.slotY : memory.settleSlotY;
        return FormationStationDistance(botX, botY, slotX, slotY) <= kFormationStationEnterYd;
    }

    // Whether a collision with another unit should unstack the bot. A party
    // member overlapping a slot the station holds does not push it off; real
    // stacking with no settled slot (or with a non-party unit) still unstackes.
    inline bool CollisionUnstackAllowed(bool stationHoldsSlot, bool otherPartyOrLeader)
    {
        return !(stationHoldsSlot && otherPartyOrLeader);
    }
}
