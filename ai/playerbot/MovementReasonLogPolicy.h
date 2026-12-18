#pragma once

// Pure rules for the opt-in movement reason log (AiPlayerbot.MovementReasonLog):
// each point move an out-of-combat grouped bot issues is logged with the
// action name, target point and distance, at most one line per bot per
// kMovementReasonLogIntervalMs.
//
// No core includes; tested in tools/test_movement_reason_log_policy.cpp.

#include <cmath>
#include <cstdint>

namespace ai
{
    constexpr std::uint32_t kMovementReasonLogIntervalMs = 1000;

    inline bool MovementReasonLogApplies(bool enabled, bool inCombat, bool grouped)
    {
        return enabled && !inCombat && grouped;
    }

    inline float MovementReasonLogDistance(float botX, float botY, float botZ,
        float targetX, float targetY, float targetZ)
    {
        float const dx = targetX - botX;
        float const dy = targetY - botY;
        float const dz = targetZ - botZ;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    struct MovementReasonLogState
    {
        bool logged = false;
        std::uint32_t lastLogMs = 0;
        std::uint32_t suppressed = 0;

        void Reset() { *this = MovementReasonLogState(); }
    };

    // True when a line may be written now. A suppressed move is counted so the
    // next line can say how many moves were folded into the rate limit.
    inline bool MovementReasonLogDue(MovementReasonLogState& state, std::uint32_t nowMs)
    {
        if (state.logged && static_cast<std::uint32_t>(nowMs - state.lastLogMs) < kMovementReasonLogIntervalMs)
        {
            ++state.suppressed;
            return false;
        }
        state.logged = true;
        state.lastLogMs = nowMs;
        return true;
    }
}
