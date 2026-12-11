#pragma once

// Pure rule behind the reaction engine's retry of a cast-breaking action
// (ReactionEngine, PlayerbotAI::UpdateAIReaction).
//
// The engine decides to break the bot's cast when it PICKS a reaction whose action says it
// may (ShouldReactionInterruptCast), one tick before that action's Execute runs. An action
// that then fails has still taken the cast. Its trigger usually holds for a while (`medium
// mana` for a dark rune, `critical health` for a healthstone), so the engine picks it again
// a second later, breaks the next cast, and the one after that: a caster in that band never
// finishes a cast-time spell. The same loop costs the action loop every other tick while it
// keeps failing.
//
// The rule: a cast-breaking action that failed to act is stood down for a retry window. The
// engine skips it while it is stood down, so its pick neither breaks a cast nor takes the
// tick; a successful execution clears the stand-down at once.
//
// No core includes: the caller passes its own millisecond clock (WorldTimer::getMSTime),
// as ReactionCastGuardPolicy.h does for the cast read.

#include <cstdint>

namespace ai
{
    // One reaction trigger tick is about a second; a few seconds is long enough to stop a
    // failed row from taking every cast without hiding a row that can act again soon.
    constexpr std::uint32_t REACTION_CAST_RETRY_MS = 5000;

    // The last execution of one action, kept per action name by the engine.
    struct ReactionCastRetryState
    {
        bool failed = false;
        std::uint32_t failedAtMs = 0;
    };

    // Record one execution: a failure starts the stand-down, a success clears it (the action
    // can act, so its pick may break casts again).
    inline void ReactionCastNoteExecution(ReactionCastRetryState& state, bool executed, std::uint32_t nowMs)
    {
        if (executed)
        {
            state.failed = false;
            return;
        }
        state.failed = true;
        state.failedAtMs = nowMs;
    }

    // May the action run and break a cast at nowMs? An action that does not break casts is
    // never stood down; a cast-breaking one only once the window from its failed execution
    // has passed. The unsigned subtraction also carries the clock's wrap.
    inline bool ReactionCastRetryReady(bool breaksCast, ReactionCastRetryState const& state,
                                       std::uint32_t nowMs, std::uint32_t retryMs = REACTION_CAST_RETRY_MS)
    {
        if (!breaksCast || !state.failed)
            return true;
        return std::uint32_t(nowMs - state.failedAtMs) >= retryMs;
    }
} // namespace ai
