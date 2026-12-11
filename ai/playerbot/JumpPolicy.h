#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ai
{
    // Bots do not jump inside dungeons or raids (audit fix 125, owner decision
    // 2026-10-12). Instances have no navmesh link back down from raised
    // platforms (e.g. Uldaman Hall of the Keepers), so a jump that lands on
    // one strands the bot. `isDungeonOrRaid` is Map::IsDungeon(), which in
    // this core covers MAP_INSTANCE and MAP_RAID. Battlegrounds are not
    // included: the WSG roof/floor jumps there are scripted routes, and the
    // open world and BGs have no cut-off-island problem.
    //
    // Only automatic jumps are blocked: an explicit player `jump` command
    // (explicitOrder) still works ("explicit orders beat automation").
    //
    // Pure decision rule, no core includes. Used by JumpAction::Execute and
    // by the follow path's "maybe jump is faster" shortcut check.
    inline bool JumpAllowedOnMap(bool isDungeonOrRaid, bool explicitOrder)
    {
        return explicitOrder || !isDungeonOrRaid;
    }

    // The kit gate for automatic hops: a real player's bot needs JumpWithPlayer, a
    // bot in a battleground needs JumpInBg, and a bot in the open world with no real
    // player master always passes. `jumpFollow`/`jumpChase` are their own switches
    // and are read by the kit builder, not here.
    inline bool JumpKitAllowed(bool hasRealPlayerMaster, bool inBattleground,
                               bool jumpWithPlayer, bool jumpInBg)
    {
        return (hasRealPlayerMaster && jumpWithPlayer) ||
               (inBattleground && jumpInBg) ||
               (!inBattleground && !hasRealPlayerMaster);
    }

    // Strict `<`, so a chance of 0 never passes even when the roll lands on 0.
    inline bool JumpChancePasses(float chance, float roll)
    {
        return roll < chance;
    }

    // The core's jump spline: MoveJump takes a speed and derives the flight time from the 3D distance, then the
    // arc height from that time (MotionMaster::MoveJump, MoveSpline::SetParabolic). A landing below the take-off
    // makes the 3D distance longer than the horizontal one, so the flight time grows and the arc with its square.
    // Handing the landing's own flight time over as the duration keeps the spline on the parabola the landing was
    // computed on, whatever the drop.
    namespace JumpArc
    {
        inline constexpr float kGravity = 19.2911f;
        // MoveJump's own clamp on the amplitude it passes to the spline.
        inline constexpr float kAmplitudeMin = 0.5f;
        inline constexpr float kAmplitudeMax = 1000.0f;

        // The physical flight time to a landing `zDiff` under the take-off (negative: below).
        inline float FlightTimeSec(float vSpeed, float zDiff)
        {
            float const discriminant = vSpeed * vSpeed - 2.0f * kGravity * zDiff;
            if (discriminant < 0.0f)
                return 0.0f;
            return (vSpeed + std::sqrt(discriminant)) / kGravity;
        }

        // The duration MoveJump needs, in ms; never zero, so the core cannot divide by it.
        inline std::uint32_t SplineDurationMs(float timeToLand)
        {
            if (!(timeToLand > 0.0f))
                return 1;
            return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(timeToLand * 1000.0f + 0.5f));
        }

        // The parabolic amplitude MoveJump derives from that duration.
        inline float ParabolicAmplitude(std::uint32_t durationMs)
        {
            float const seconds = static_cast<float>(durationMs) / 1000.0f;
            return std::clamp(kGravity * seconds * seconds / 8.0f, kAmplitudeMin, kAmplitudeMax);
        }

        // The apex the spline shows above the take-off: its straight chord plus the parabolic amplitude, whose
        // maximum sits at t = duration/2 + zDiff*duration/(8*amplitude).
        inline float ApexAboveTakeoff(float zDiff, float amplitude, std::uint32_t durationMs)
        {
            float const seconds = static_cast<float>(durationMs) / 1000.0f;
            if (seconds <= 0.0f)
                return 0.0f;
            float const t = seconds / 2.0f + zDiff * seconds / (8.0f * amplitude);
            return zDiff * t / seconds + 4.0f * amplitude * t * (seconds - t) / (seconds * seconds);
        }
    }
}
