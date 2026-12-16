// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) Karrz (Karrz1). From WoW Forever Bots (Karrz-playerbots-wow-forever, Api/BotSwim.h, e06b9e2), GPL-2.0-or-later; used in
// this AGPL-3.0 module under the "or later" grant.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Pure rules for a bot in deep water; no core types, so tools/test_bot_swim_policy.cpp builds it standalone.
//
// A player's client swims deep water for him: it sets the swimming flag and floats the body with the head out. A bot has no client,
// so its z is whatever made its last move: the navmesh holds water as polygons on the surface (a bot stood and ran on top of the
// lake) and a goal's ground probe finds the lake floor (a bot walked down and stood under the water until it drowned). These rules
// say where a bot floats, when a goal is a dive rather than a swim, and which route points are lowered to the swim depth. The
// caller owns the map reads, the movement-generator checks and the spline.

namespace ai::BotSwimPolicy
{
    // How far under the surface a swimming bot floats. The core reports LIQUID_MAP_IN_WATER from the surface down to the collision
    // height and UNDER_WATER past it, so the head stays out; the 1.6 yd cap stays under the 2.03 yd snapshot drowning height
    // whatever the race.
    inline constexpr float kSwimFrac = 0.6f;
    inline constexpr float kSwimMinDepth = 0.5f;
    inline constexpr float kSwimMaxDepth = 1.6f;

    inline float SwimDepth(float collisionHeight)
    {
        return std::clamp(collisionHeight * kSwimFrac, kSwimMinDepth, kSwimMaxDepth);
    }

    // The z a bot swims at under a surface at `level`.
    inline float SwimZ(float level, float collisionHeight)
    {
        return level - SwimDepth(collisionHeight);
    }

    // Deep water: a bot standing on the floor would have its head under, because the floor lies more than a body height below the
    // surface. Shallower water is waded on the floor.
    inline bool IsDeep(float level, float floorZ, float collisionHeight)
    {
        return level - floorZ > collisionHeight;
    }

    // Whether a bot's swimming state is on. The core reports IN_WATER as soon as the feet are under the surface, so on a water read
    // with a known floor the depth decides: water where the bot floating at its swim z clears the floor swims (the open-water
    // route rule, SwimWaterAt), shallower water is waded. A liquid with no such read (lava, slime, no floor depth) keeps the core's
    // in/under-water bits.
    inline bool ShouldSwim(bool waterRead, float level, float floorZ, float collisionHeight, bool inWater, bool underWater)
    {
        if (waterRead && level > floorZ + 0.01f)
            return floorZ < SwimZ(level, collisionHeight) || underWater;
        return inWater || underWater;
    }

    // An ask this far above the surface is for something above the water (a bridge, a pier, a deck, a ledge over a pool), not a
    // goal in the water.
    inline constexpr float kAboveSurfaceAsk = 3.0f;
    inline bool AskedFromAbove(float askZ, float level)
    {
        return askZ > level + kAboveSurfaceAsk;
    }

    // A goal in deep water swims, except a deliberate point well under the swim depth that is also not the bot's own level: an
    // object or creature on the lake floor, which the bot dives for (the caller surfaces an idle bot for breath). A walk step at the
    // bot's own z, a wander point and a surface ask all swim.
    inline constexpr float kDiveMargin = 1.5f;
    inline bool IsPurposefulDive(float askZ, float botZ, float swimZ)
    {
        return askZ < swimZ - kDiveMargin && std::fabs(askZ - botZ) > kDiveMargin;
    }

    // The z a goal in deep water takes: the ask itself when the water is not deep (a wade) or the ask is above the surface (a deck,
    // a ledge over a pool); a deliberate dive keeps its depth; every other goal -- a plan point on the pool floor, a move, a pull,
    // a boss -- swims at the surface (`purposeful` is false: the run never asks a bot to dive).
    inline float SwimGoalZ(float askZ, float level, float floorZ, float collisionHeight, float botZ, bool purposeful)
    {
        if (!IsDeep(level, floorZ, collisionHeight) || AskedFromAbove(askZ, level))
            return askZ;
        if (purposeful && IsPurposefulDive(askZ, botZ, SwimZ(level, collisionHeight)))
            return askZ;
        return SwimZ(level, collisionHeight);
    }

    // A bot standing still this far off its swim z is settled onto it: up from the lake floor before it drowns, or down from the
    // top of the water where a navmesh route left it.
    inline constexpr float kSettleTolerance = 0.75f;
    inline bool NeedsSettle(float botZ, float swimZ)
    {
        return std::fabs(botZ - swimZ) > kSettleTolerance;
    }

    // A route point over deep water above the swim z is lowered to it; the navmesh puts deep water on its surface, so a route over
    // it runs on top of the water. A point at or under the swim z (a dive to the floor) keeps its depth, and a point already lowered
    // stays lowered: a second pass changes nothing.
    inline constexpr float kRouteLowerSlack = 0.05f;
    inline bool RoutePointNeedsLowering(float pointZ, float swimZ)
    {
        return pointZ > swimZ + kRouteLowerSlack;
    }

    // One continuous walk or swim leg of a route. Walking and swimming run at different speeds and animations, so the move
    // dispatches a route one mode at a time; the next leg starts on the next tick from where this one ends.
    struct RouteLeg
    {
        bool swim = false;
        std::size_t end = 0; // inclusive last point of the leg (point 0 is the start)
    };

    // The first leg of a route: the points from 0 through `end` that share one mode. An immediate transition on the first
    // segment is a swim move: a dry point entering water starts swimming at the shore, and a water point leaving it swims
    // to the shore point before the walk leg takes over. A swim leg that stops because dry ground starts includes that
    // first dry (shore) point for the same reason.
    inline RouteLeg FirstRouteLeg(std::vector<bool> const& swimPoint)
    {
        RouteLeg leg;
        if (swimPoint.empty())
            return leg;
        if (swimPoint.size() == 1)
        {
            leg.swim = swimPoint[0];
            leg.end = 0;
            return leg;
        }
        if (swimPoint[0] != swimPoint[1])
        {
            leg.swim = true;
            leg.end = 1;
            if (swimPoint[1])
                while (leg.end + 1 < swimPoint.size() && swimPoint[leg.end + 1])
                    ++leg.end;
            return leg;
        }
        leg.swim = swimPoint[0];
        leg.end = 0;
        while (leg.end + 1 < swimPoint.size() && swimPoint[leg.end + 1] == leg.swim)
            ++leg.end;
        if (leg.swim && leg.end + 1 < swimPoint.size())
            ++leg.end;
        return leg;
    }

    // Leaving deep water, the swim leg ends where a bot swimming at its swim z first touches the rising floor, not at the route's
    // first walk point: on a steep bank that point is up the slope, above the water, and the bot would swim up out of the water to
    // it. The caller samples the segment toward the bank at this step.
    inline constexpr float kSwimExitStep = 0.5f;
    inline bool FeetReachFloor(float level, float floorZ, float collisionHeight)
    {
        return floorZ >= SwimZ(level, collisionHeight);
    }

    // Entering deep water, the walk leg goes on to where the water first gets too deep for the feet to reach the floor, and the
    // swim leg starts there, not at the route's last walk point: that point can be yards before, on the beach or in shallow water,
    // and the bot swam over them. A spot closer than this to the walk point needs no split (the swim starts at once).
    inline constexpr float kSwimEntryMinWalk = 1.0f;
    // The walk leg stops this far on the shallow side of that spot, so the bot standing there clearly has its feet on the floor.
    inline constexpr float kSwimEntryMargin = 0.25f;
    // A route whose first segment is shorter than this and switches between walking and swimming (the bot standing at the depth
    // limit) would launch a spline of a few centimetres that ends at once and is dispatched again every tick, forever: the bot's
    // own point takes the mode of the next one instead.
    inline constexpr float kSwimMinSwitchLeg = 0.5f;

    // A near-vertical bank goes from swimming to no water at all inside one step: the step that stops is halved this many times
    // (0.5 yd down to ~2 cm) to find the floor rising between them. A bank with no such floor (a wall) keeps the route as it is.
    inline constexpr int kSwimExitRefineSteps = 5;

    // The walk up the bank from that exit to the route's first walk point is a straight segment; one that leaves the ground by more
    // than kClimbOffGround somewhere (a bulging bank it cuts through, a hollow it floats over) is replaced by points on the ground
    // every kClimbStep, up to kClimbMaxLength of climb.
    inline constexpr float kClimbStep = 1.0f;
    inline constexpr float kClimbMaxLength = 12.0f;
    inline constexpr float kClimbOffGround = 0.3f;
    inline bool ClimbLeavesGround(float lineZ, float groundZ)
    {
        return std::fabs(lineZ - groundZ) > kClimbOffGround;
    }

    // A leg sample this far under the ground there runs through the bank: a lowered route point next to a shore can cut into the
    // slope between them, so the caller restores it.
    inline constexpr float kRouteGroundSlack = 0.3f;
    inline bool UnderGround(float z, float groundZ)
    {
        return z < groundZ - kRouteGroundSlack;
    }

    // A follower settles only where it stays inside its follow generator's 3D range (combat reaches plus follow distance), with a
    // margin for the leader's next step. Out of range the generator paths the follower back to the surface by the leader and the
    // settle repeats.
    inline constexpr float kFollowRangeMargin = 0.5f;
    inline bool SettleKeepsFollowRange(float dx, float dy, float dz, float followRange)
    {
        float const limit = followRange - kFollowRangeMargin;
        return limit > 0.0f && dx * dx + dy * dy + dz * dz < limit * limit;
    }

    // A follower in deep water that is not moving (the leader stands) is settled onto its swim z: it would otherwise stand on the
    // navmesh's water surface or on the pool floor. The settle is a vertical move the follow generator does not own, so it happens
    // only while it stays inside the follow range -- or while the breath timer runs (the bot is under water and must come up).
    inline bool ShouldSettle(bool inDeep, bool moving, float botZ, float swimZ, float dx, float dy, float dz,
        float followRange, bool breathTimerRunning)
    {
        if (!inDeep || moving || !NeedsSettle(botZ, swimZ))
            return false;
        return breathTimerRunning || SettleKeepsFollowRange(dx, dy, dz, followRange);
    }

    // The breath left (ms) under which a bot in combat is surfaced: a melee chase under water (Blackfathom Deeps' Ghamoo-ra) would
    // otherwise stand on the pool floor until it drowned, with no follow tick to surface it. -1 is the core's disabled timer (water
    // breathing, dead): no drowning, no settle.
    inline constexpr std::int32_t kCombatBreathLowMs = 20000;
    inline bool CombatSettleAllowed(bool inCombat, bool underWater, std::int32_t breathLeftMs)
    {
        return !inCombat || (underWater && breathLeftMs >= 0 && breathLeftMs < kCombatBreathLowMs);
    }

    // The settle is bounded: at most three orders in each 30 s window, so a bot that cannot surface is not ordered up every tick.
    inline constexpr std::uint32_t kSettleTriesPerWindow = 3;
    inline constexpr std::uint32_t kSettleWindowMs = 30000;

    // The breath watchdog (AiPlayerbot.DungeonRunSwim): every bot, every AI tick, whatever state its engine is in. The settle above
    // needs a follow/stay tick and is skipped in combat; an idle or fighting bot under water then drowns. This rule surfaces it
    // whenever the core's breath timer runs low, holds it at the surface until the timer is full again, and gives it back after
    // at most one minute so a bot that cannot reach air (a ceiling, a fight that pins it) returns to its normal behaviour.
    inline constexpr std::int32_t kBreathLowMs = 20000;
    // A bot whose core breath timer is disabled (-1: the timer has not started yet) is surfaced when it has been under water this
    // long, so an unknown timer cannot hide a drowning bot. A bot that cannot drown (water breathing) is never surfaced on this rule.
    inline constexpr std::uint32_t kBreathUnknownMs = 25000;
    // One surfacing lasts at most this long; after it the watchdog stops ordering the bot up.
    inline constexpr std::uint32_t kBreathSurfaceMaxMs = 60000;
    // After a surfacing that ran its minute still under water (a ceiling, a pinned fight) the bot gets this long of its normal
    // behaviour before the watchdog may try again: an immediate re-arm would take the movement back every tick.
    inline constexpr std::uint32_t kBreathRetryMs = 30000;

    enum class BreathWatch
    {
        None,       // nothing to do: let the bot act normally
        Surface,    // the breath just ran low: start surfacing (log it)
        Hold,       // still surfacing: keep the bot at the surface
        End         // breath full again or the surfacing ran its minute: normal behaviour resumes
    };

    // One tick of the watchdog. `underwaterSinceMs`, `surfaceSinceMs` and `retrySinceMs` are the watchdog's clock on the bot
    // (0 = not started); the caller keeps them and passes them back every tick. Under water and no surfacing: the breath below
    // kBreathLowMs starts one (a disabled timer uses the underwater clock and kBreathUnknownMs). Surfacing: hold while under
    // water, and end when the bot is out of the water and the timer is full again (the core stops it: -1) or the minute is spent;
    // a timed-out surfacing leaves a kBreathRetryMs window of normal behaviour. All elapsed times are wrap-safe.
    inline BreathWatch BreathWatchStep(bool underWater, std::int32_t breathLeftMs, std::uint32_t nowMs,
        std::uint32_t& underwaterSinceMs, std::uint32_t& surfaceSinceMs, std::uint32_t& retrySinceMs)
    {
        auto const elapsed = [nowMs](std::uint32_t sinceMs) { return sinceMs != 0 ? nowMs - sinceMs : 0u; };
        if (!underWater)
        {
            underwaterSinceMs = 0;
            retrySinceMs = 0;
            if (!surfaceSinceMs)
                return BreathWatch::None;
            if (breathLeftMs < 0 || elapsed(surfaceSinceMs) >= kBreathSurfaceMaxMs)
            {
                surfaceSinceMs = 0;
                return BreathWatch::End;
            }
            return BreathWatch::Hold;
        }
        if (!underwaterSinceMs)
            underwaterSinceMs = nowMs ? nowMs : 1;
        if (surfaceSinceMs)
        {
            if (elapsed(surfaceSinceMs) >= kBreathSurfaceMaxMs)
            {
                surfaceSinceMs = 0;
                retrySinceMs = nowMs ? nowMs : 1;
                return BreathWatch::End;
            }
            return BreathWatch::Hold;
        }
        if (retrySinceMs)
        {
            if (elapsed(retrySinceMs) < kBreathRetryMs)
                return BreathWatch::None;
            retrySinceMs = 0;
        }
        bool const low = breathLeftMs >= 0 ? breathLeftMs < kBreathLowMs
                                            : elapsed(underwaterSinceMs) >= kBreathUnknownMs;
        if (!low)
            return BreathWatch::None;
        surfaceSinceMs = nowMs ? nowMs : 1;
        return BreathWatch::Surface;
    }

    // The z the surfacing move aims at: one yard above the liquid surface when the surface is known, else well above the bot (a
    // bot that is under water has the surface above it, and the move ends there). Never a point under the bot.
    inline constexpr float kSurfaceAbove = 1.0f;
    inline constexpr float kSurfaceUnknownRise = 8.0f;
    inline float SurfaceTargetZ(bool haveLevel, float level, float botZ)
    {
        return haveLevel ? level + kSurfaceAbove : botZ + kSurfaceUnknownRise;
    }

    // The surfacing flag freezes the bot's queued orders (the run waits while it is set), and the action that owns it does not run
    // while the bot is dead (the dead engine has no dungeon strategy) or its move is refused (stunned, rooted, feared). The readers
    // therefore drop a surfacing that can no longer end: the bot died, it left the water, or the minute is spent.
    inline bool BreathSurfaceStale(bool alive, bool inWater, std::uint32_t nowMs, std::uint32_t surfaceSinceMs)
    {
        if (!surfaceSinceMs)
            return false;
        if (!alive || !inWater)
            return true;
        return nowMs - surfaceSinceMs >= kBreathSurfaceMaxMs;
    }

    // The proof row of the watch (a live bot event, one per bot per window): the trigger reaches a bot under water this tick,
    // whatever its breath and whether the water is deep enough for the surfacing rule. A run with no row at all shows the
    // trigger never ran for its bots, which is a different fault from a bot that had air.
    inline constexpr std::uint32_t kBreathSeenMs = 30000;
    inline bool BreathSeenDue(bool underWater, std::uint32_t nowMs, std::uint32_t lastSeenMs)
    {
        if (!underWater)
            return false;
        return !lastSeenMs || nowMs - lastSeenMs >= kBreathSeenMs;
    }

    // Whether the watchdog wants the bot this tick without advancing its clock: surfacing already, or under water with a low (or
    // unknown) breath and no retry window running. The trigger reads this; the action owns BreathWatchStep.
    inline bool BreathWatchDue(bool underWater, std::int32_t breathLeftMs, std::uint32_t nowMs,
        std::uint32_t underwaterSinceMs, std::uint32_t surfaceSinceMs, std::uint32_t retrySinceMs)
    {
        auto const elapsed = [nowMs](std::uint32_t sinceMs) { return sinceMs != 0 ? nowMs - sinceMs : 0u; };
        if (surfaceSinceMs)
            return true;
        if (!underWater)
            return false;
        if (retrySinceMs && elapsed(retrySinceMs) < kBreathRetryMs)
            return false;
        if (breathLeftMs >= 0)
            return breathLeftMs < kBreathLowMs;
        return elapsed(underwaterSinceMs) >= kBreathUnknownMs;
    }
}
