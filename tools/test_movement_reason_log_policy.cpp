// Standalone test for the opt-in movement reason log rules
// (ai/playerbot/MovementReasonLogPolicy.h): only out-of-combat grouped bots
// log, one line per bot per second, with a wrap-safe clock.

#include "../ai/playerbot/MovementReasonLogPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(x) do { \
    ++checks; \
    if (!(x)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    CHECK(MovementReasonLogApplies(true, false, true));
    CHECK(!MovementReasonLogApplies(false, false, true)); // off by default
    CHECK(!MovementReasonLogApplies(true, true, true));   // combat
    CHECK(!MovementReasonLogApplies(true, false, false)); // ungrouped

    MovementReasonLogState state;
    CHECK(MovementReasonLogDue(state, 1000));
    CHECK(!MovementReasonLogDue(state, 1500));
    CHECK(!MovementReasonLogDue(state, 1999));
    CHECK(state.suppressed == 2);
    CHECK(MovementReasonLogDue(state, 2000));
    CHECK(state.suppressed == 2); // the caller clears it after writing the line
    state.suppressed = 0;
    CHECK(!MovementReasonLogDue(state, 2500));
    CHECK(state.suppressed == 1);

    // Clock wrap: 4000 ms across the uint32 rollover is due again.
    MovementReasonLogState wrapped;
    CHECK(MovementReasonLogDue(wrapped, 0xFFFFFFFFu - 1000u));
    CHECK(!MovementReasonLogDue(wrapped, 0xFFFFFFFFu - 500u));
    CHECK(MovementReasonLogDue(wrapped, 0xFFFFFFFFu - 1000u + kMovementReasonLogIntervalMs));

    state.Reset();
    CHECK(!state.logged && state.suppressed == 0);

    CHECK(std::fabs(MovementReasonLogDistance(1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 3.0f) - 5.0f) <= 1e-4f);
    CHECK(MovementReasonLogDistance(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f) == 0.0f);

    std::printf("All %d movement reason log policy checks passed.\n", checks);
    return 0;
}
