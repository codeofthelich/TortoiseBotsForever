#pragma once

#include <cstdint>
#include <ctime>

namespace ai
{
    inline constexpr std::time_t kLootApproachStuckTimeout = 5;    // seconds without closing distance
    inline constexpr float kLootApproachMinProgressYd = 1.0f;      // yards closer in 3D to reset the stuck clock
    inline constexpr std::time_t kLootApproachGapResetSec = 10;    // seconds away before resuming starts a fresh window

    // True when the current loot target lies too far vertically (different floor/cliff)
    // or, for an automatic pick, has drifted beyond lootDistance in 3D since selection.
    inline bool LootTargetOutOfReach(float dist3d, float absDz, float maxLootDist, bool playerOrder)
    {
        if (absDz > maxLootDist)
            return true;
        if (!playerOrder && dist3d > maxLootDist)
            return true;
        return false;
    }

    struct LootApproachWatchdog
    {
        std::uint64_t targetKey = 0;
        float bestDist3d = 0.0f;
        std::time_t stuckSince = 0;
        std::time_t lastSampleAt = 0;
    };

    // Counts no-progress loot approaches by 3D distance to the object rather than 2D displacement
    // from an anchor, so pacing or jittering around an unreachable shaft/ledge still times out.
    inline bool LootApproachStuck(LootApproachWatchdog& state, std::uint64_t targetKey, float dist3d, std::time_t now)
    {
        if (!targetKey)
            return false;

        if (targetKey != state.targetKey || state.lastSampleAt == 0 ||
            now < state.lastSampleAt || now - state.lastSampleAt > kLootApproachGapResetSec)
        {
            state.targetKey = targetKey;
            state.bestDist3d = dist3d;
            state.stuckSince = now;
            state.lastSampleAt = now;
            return false;
        }

        state.lastSampleAt = now;

        if (dist3d + kLootApproachMinProgressYd <= state.bestDist3d)
        {
            state.bestDist3d = dist3d;
            state.stuckSince = now;
            return false;
        }

        if (now - state.stuckSince < kLootApproachStuckTimeout)
            return false;

        state.stuckSince = now;
        return true;
    }
}
