// Standalone regression test for the reaction cast retry rule
// (ai/playerbot/ReactionCastRetryPolicy.h): a cast-breaking reaction that failed to act
// is stood down for a retry window, so its trigger cannot take the next casts (or the
// action loop's next ticks) while it keeps failing. A success clears the stand-down, and
// a reaction that does not break casts is never stood down.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_reaction_cast_retry_policy.cpp -o /tmp/test_reaction_cast_retry
//   /tmp/test_reaction_cast_retry

#include "../ai/playerbot/ReactionCastRetryPolicy.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

using ai::ReactionCastNoteExecution;
using ai::ReactionCastRetryReady;
using ai::ReactionCastRetryState;
using ai::REACTION_CAST_RETRY_MS;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    const bool kBreaksCast = true;
    const bool kNoCastBreak = false;

    // 1. An action that never broke anything runs at once; so does one that does not break casts.
    {
        ReactionCastRetryState state;
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 0));
        CHECK(ReactionCastRetryReady(kNoCastBreak, state, 0));
    }

    // 2. The case this rule exists for: a failed cast-breaking action stays down for the
    //    window, then it may try again.
    {
        ReactionCastRetryState state;
        ReactionCastNoteExecution(state, false, 10000);
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, 10000));
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, 10000 + REACTION_CAST_RETRY_MS - 1));
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 10000 + REACTION_CAST_RETRY_MS));
    }

    // 3. A success clears the stand-down at once: the action can act, so it may break casts again.
    {
        ReactionCastRetryState state;
        ReactionCastNoteExecution(state, false, 10000);
        ReactionCastNoteExecution(state, true, 10100);
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 10100));
    }

    // 4. A reaction that does not break casts is never stood down, even after a failure.
    {
        ReactionCastRetryState state;
        ReactionCastNoteExecution(state, false, 10000);
        CHECK(ReactionCastRetryReady(kNoCastBreak, state, 10000));
    }

    // 5. Each failure restarts the window (the trigger re-fires while the situation holds).
    {
        ReactionCastRetryState state;
        ReactionCastNoteExecution(state, false, 1000);
        ReactionCastNoteExecution(state, false, 3000);
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, 3000 + REACTION_CAST_RETRY_MS - 1));
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 3000 + REACTION_CAST_RETRY_MS));
    }

    // 6. The caller's window is honoured, including 0 (stand down off).
    {
        ReactionCastRetryState state;
        ReactionCastNoteExecution(state, false, 1000);
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, 1000, 1000));
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 2000, 1000));
        CHECK(ReactionCastRetryReady(kBreaksCast, state, 1000, 0));
    }

    // 7. WorldTimer's millisecond clock wraps; the subtraction still measures the window.
    {
        ReactionCastRetryState state;
        const std::uint32_t failedAt = 0xFFFFFF00u;
        ReactionCastNoteExecution(state, false, failedAt);
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, 0x00000100u));
        CHECK(!ReactionCastRetryReady(kBreaksCast, state, failedAt + REACTION_CAST_RETRY_MS - 1));
        CHECK(ReactionCastRetryReady(kBreaksCast, state, failedAt + REACTION_CAST_RETRY_MS));
    }

    std::printf("OK: %d reaction cast retry checks passed\n", checks);
    return 0;
}
