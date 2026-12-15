#pragma once
#include <cstdint>

// Pure decision rules for melee facing.
//
// A bot fighting in melee -- a melee kit, a hunter in its close mode, or a
// caster swinging when out of mana -- whose current target is alive, is the
// target of its armed melee swing, is already in melee reach and is outside
// its front arc turns in place to face it: parry and block need the target in
// front, and a bot whose back is turned can fail to swing. The turn is cheap
// (only SetFacingTo, no movement) and only applies to targets the bot is
// already swinging at in melee reach; while approaching, the walk itself
// faces the target.
//
// The throttle keeps a target skirting the front-arc edge from issuing a turn
// on every AI tick. Callers translate game state into plain flags so
// tools/test_melee_facing_policy.cpp tests the rules without core headers.

namespace ai::melee_facing
{
    // Minimum spacing between in-place turn orders.
    inline constexpr std::uint32_t kTurnIntervalMs = 500;

    // Whether the bot should turn toward its current target now. inFront uses
    // the same front arc as the "facing" value (CAST_ANGLE_IN_FRONT).
    // autoAttacking means the bot's melee swing is armed on this target
    // (UNIT_STATE_MELEE_ATTACKING with the target as the bot's victim).
    // casting covers non-melee casts and channels (the turn must never break
    // or pre-empt a cast). The turn is an in-place forced orientation only
    // while stopped, and not while a previous facing turn spline is running.
    inline bool NeedsTurn(bool targetAlive, bool inMeleeRange, bool inFront,
        bool autoAttacking, bool casting, bool stopped, bool facingTurnInProgress)
    {
        return !casting && stopped && !facingTurnInProgress &&
            targetAlive && inMeleeRange && !inFront && autoAttacking;
    }

    struct Throttle
    {
        bool turned = false;
        std::uint32_t at = 0;
    };

    // A never-used throttle is ready immediately; unsigned wrap is intended.
    inline bool TurnDue(Throttle const& throttle, std::uint32_t nowMs)
    {
        return !throttle.turned || std::uint32_t(nowMs - throttle.at) >= kTurnIntervalMs;
    }

    inline void NoteTurn(Throttle& throttle, std::uint32_t nowMs)
    {
        throttle.turned = true;
        throttle.at = nowMs;
    }
}
