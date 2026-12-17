#pragma once

// Pure rules for walking a short straight step when the open-world follow
// stands still on a navmesh gap.
//
// The server's follow movement silently gives up when the navmesh path to the
// leader is NOPATH: it launches no spline while the leader is in sight, so
// the bot is shown "moving" with no motion and FollowAction never becomes
// useful again (Windhorn Canyon entrance, Thousand Needles, 2026-10: portal
// trigger 5611 at (-5117.5, -3534.3) sits on grid [41,38] whose vmap tile
// 001_41_38.vmtile is missing from the shipped data while the mmap tile
// 0014138.mmtile exists; the core follow stands still there in sight of the
// leader and owned bots never recover because the stuck rescues only run for
// masterless pool bots).
//
// The step below reuses the DungeonFollowStallWatch clock (2 s still while
// behind, paced walks, give-up) but runs in the open world and, instead of a
// navmesh walk that would fail the same way, walks a short straight line the
// way `.bot cmd move <x> <y> <z> direct` does (RemoteCommanderPolicy.h): a
// MovePoint without pathfinding toward the leader, at most
// kOpenFollowStepYd per step, only while the leader is seen (no step cuts
// through a wall) and on roughly the same floor (no step off a cliff). Each
// step must close the gap, so the walk cannot loop; when the leader leaves
// sight or range the normal follow takes over again.
//
// No core includes; tested in tools/test_open_follow_step_policy.cpp.

#include <cmath>
#include <cstdint>

namespace ai
{
    // One straight step covers at most this far (2D): a short hop like the
    // `direct` command's kDirectMaxDistance, not a cross-zone walk.
    constexpr float kOpenFollowStepYd = 25.0f;

    // The leader must be within this 2D range to step: beyond it the normal
    // follow (or a regroup) owns the movement, not a blind walk.
    constexpr float kOpenFollowStepLeaderYd = 60.0f;

    // The step stays on roughly the same floor: a bigger height gap is a
    // ledge or a cliff the bot must not walk off.
    constexpr float kOpenFollowStepVerticalYd = 8.0f;

    // Each step must end at least this much closer to the leader than the
    // step started, or the rescue stops: without headway the bot would pace
    // back and forth across the same gap.
    constexpr float kOpenFollowStepHeadwayYd = 5.0f;

    // After this many steps in a row without headway the rescue gives up for
    // the watch's give-up window: the gap is not step-sized.
    constexpr uint32_t kOpenFollowStepMaxNoHeadway = 3;

    // A straight step toward the leader: horizontal yards, height difference
    // (either sign) and whether the bot sees the leader. A bound exactly on
    // the limit is allowed.
    inline bool OpenFollowStepAllowed(float horizontal, float vertical, bool seesLeader)
    {
        if (!seesLeader)
            return false;
        if (!std::isfinite(horizontal) || !std::isfinite(vertical))
            return false;
        if (horizontal > kOpenFollowStepYd || std::fabs(vertical) > kOpenFollowStepVerticalYd)
            return false;
        return true;
    }

    // The leader is close enough (and on a sane floor) to step toward at all.
    // Far or far above/below: the normal follow owns it.
    inline bool OpenFollowStepLeaderNear(float horizontal, float vertical)
    {
        if (!std::isfinite(horizontal) || !std::isfinite(vertical))
            return false;
        if (horizontal > kOpenFollowStepLeaderYd || std::fabs(vertical) > kOpenFollowStepVerticalYd)
            return false;
        return true;
    }

    // Step target: the point kOpenFollowStepYd toward the leader (2D), kept at
    // the bot's own height so the walk stays on its floor.
    struct OpenFollowStep
    {
        float x = 0.0f;
        float y = 0.0f;
    };

    inline OpenFollowStep OpenFollowStepToward(float botX, float botY, float leaderX, float leaderY)
    {
        OpenFollowStep step{ leaderX, leaderY };
        float const dx = leaderX - botX;
        float const dy = leaderY - botY;
        float const dist = std::sqrt(dx * dx + dy * dy);
        if (dist > kOpenFollowStepYd && dist > 0.0f)
        {
            step.x = botX + dx / dist * kOpenFollowStepYd;
            step.y = botY + dy / dist * kOpenFollowStepYd;
        }
        return step;
    }

    // Short straight step for the dungeon rescue below: a stair or walkway
    // span the mesh does not link. The caller checks sight (no step through
    // a wall) and floor along the whole segment near the walked line (no
    // step off a ledge or over a pit), because the map is known only to the
    // caller.
    constexpr float kDungeonFollowStepYd = 12.0f;

    // Climb up to this above the bot. SFK's Odo room sits ~9 yd above the
    // walkway (z 91 -> 100.1 at ~9 yd 2D), beyond the open step's 8 yd.
    constexpr float kDungeonFollowStepUpYd = 10.0f;
    // Drop at most this below the bot; larger drops belong to the ledge
    // step-down with its own landing checks, not to this straight step.
    constexpr float kDungeonFollowStepDownYd = 5.0f;

    // Only when the leader is this close: the bot is at the broken span,
    // not crossing the dungeon.
    constexpr float kDungeonFollowStepLeaderYd = 15.0f;

    // The target must end this much closer to the leader than the bot
    // stands, or the step is pointless.
    constexpr float kDungeonFollowStepHeadwayYd = 2.0f;

    // Same shape as the open step, shorter with a taller climb. A bound
    // exactly on the limit is allowed.
    inline bool DungeonFollowStepAllowed(float horizontal, float vertical, bool seesLeader)
    {
        if (!seesLeader)
            return false;
        if (!std::isfinite(horizontal) || !std::isfinite(vertical))
            return false;
        if (horizontal > kDungeonFollowStepYd || vertical < -kDungeonFollowStepDownYd || vertical > kDungeonFollowStepUpYd)
            return false;
        return true;
    }

    inline bool DungeonFollowStepLeaderNear(float horizontal, float vertical)
    {
        if (!std::isfinite(horizontal) || !std::isfinite(vertical))
            return false;
        if (horizontal > kDungeonFollowStepLeaderYd || vertical < -kDungeonFollowStepDownYd || vertical > kDungeonFollowStepUpYd)
            return false;
        return true;
    }

    inline OpenFollowStep DungeonFollowStepToward(float botX, float botY, float leaderX, float leaderY)
    {
        OpenFollowStep step{ leaderX, leaderY };
        float const dx = leaderX - botX;
        float const dy = leaderY - botY;
        float const dist = std::sqrt(dx * dx + dy * dy);
        if (dist > kDungeonFollowStepYd && dist > 0.0f)
        {
            step.x = botX + dx / dist * kDungeonFollowStepYd;
            step.y = botY + dy / dist * kDungeonFollowStepYd;
        }
        return step;
    }

    // Target ground must sit near the leader's feet, so the step lands on
    // the leader's floor and not in the drop below it.
    constexpr float kDungeonFollowStepGroundSlackYd = 1.5f;

    inline bool DungeonFollowStepGroundNearLeader(float stepGroundZ, float leaderZ)
    {
        if (!std::isfinite(stepGroundZ) || !std::isfinite(leaderZ))
            return false;
        return std::fabs(stepGroundZ - leaderZ) <= kDungeonFollowStepGroundSlackYd;
    }

    // A refused step is checked again only this often, so its sight and
    // height queries do not run every tick while the bot stands.
    constexpr unsigned kDungeonFollowStepRecheckMs = 2000;

    // Samples along a straight floor segment, every this far: a missing
    // sample is a hole the bot must not cross.
    constexpr float kDungeonFollowStepSampleYd = 1.5f;
    // Each sample's ground must sit this close to the walked line between
    // the bot's feet and the step target: a stair hugs the line, a pit or
    // a drop between balconies does not.
    constexpr float kDungeonFollowStepLineSlackYd = 2.0f;

    // Interpolated line height at fraction `t` of the segment bot -> target.
    inline float DungeonFollowStepLineZ(float botZ, float targetZ, float t)
    {
        return botZ + (targetZ - botZ) * t;
    }

    // Floor-continuity verdict for one ground sample: missing ground, or
    // ground off the walked line, refuses the step.
    inline bool DungeonFollowStepSampleOk(bool hasGround, float groundZ, float lineZ)
    {
        if (!hasGround || !std::isfinite(groundZ) || !std::isfinite(lineZ))
            return false;
        return std::fabs(groundZ - lineZ) <= kDungeonFollowStepLineSlackYd;
    }

    // The open-world step uses the same sample spacing and slack: the ground
    // along the straight segment must stay near the line from the bot's feet
    // to the leader's feet, so a low wall line of sight clears cannot be walked
    // over and a drop between two floors cannot be stepped across.
    constexpr float kOpenFollowStepSampleYd = kDungeonFollowStepSampleYd;
    constexpr float kOpenFollowStepLineSlackYd = kDungeonFollowStepLineSlackYd;

    inline float OpenFollowStepLineZ(float botZ, float leaderZ, float t)
    {
        return botZ + (leaderZ - botZ) * t;
    }

    inline bool OpenFollowStepSampleOk(bool hasGround, float groundZ, float lineZ)
    {
        return DungeonFollowStepSampleOk(hasGround, groundZ, lineZ);
    }

    // Headway bookkeeping: counts steps in a row whose end was not at least
    // kOpenFollowStepHeadwayYd closer to the leader than the previous step's
    // start. True while the rescue may keep stepping.
    struct OpenFollowStepHeadway
    {
        float lastStartDist = 0.0f;
        bool hasStart = false;
        uint32_t noHeadway = 0;

        void Reset() { *this = OpenFollowStepHeadway(); }

        // `startDist`: bot-to-leader distance before the step just taken;
        // `endDist`: after it. Returns false when the rescue must stop.
        bool Stepped(float startDist, float endDist)
        {
            if (!hasStart)
            {
                hasStart = true;
                lastStartDist = startDist;
            }
            if (lastStartDist - endDist >= kOpenFollowStepHeadwayYd)
                noHeadway = 0;
            else if (++noHeadway >= kOpenFollowStepMaxNoHeadway)
                return false;
            lastStartDist = startDist;
            return true;
        }
    };
}
