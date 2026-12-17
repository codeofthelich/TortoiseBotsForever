// Pure unit tests for the host catch-up gate (TbHostCatchUpPure.h).
// Build & run from repo root:
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_host_catch_up.cpp -o /tmp/test_host_catch_up && /tmp/test_host_catch_up

#include "forever/src/host/TbHostCatchUpPure.h"

#include <cmath>
#include <cstdio>

using namespace tbhost::catchup;

static int g_failures = 0;
#define CHECK(cond)                                                                 \
    do                                                                              \
    {                                                                               \
        if (!(cond))                                                                \
        {                                                                           \
            ++g_failures;                                                           \
            printf("FAIL: %s (line %d)\n", #cond, __LINE__);                        \
        }                                                                           \
    } while (0)

int main()
{
    // A bot with nothing to do is caught up as before.
    CHECK(CatchUpMayPullBot(true, false));
    // A bot on another map is reunited with its master: the engine cannot walk across maps.
    CHECK(CatchUpMayPullBot(false, false));
    CHECK(CatchUpMayPullBot(false, true));

    // An open guild order owns the walk on the bot's own map: the catch-up must not undo the trip.
    CHECK(!CatchUpMayPullBot(true, true));

    // The landing candidates: the master's own spot first, then a ring beside it.
    {
        float dx = 1.0f, dy = 1.0f;
        CHECK(CatchUpLandingCandidateCount() == 9);
        CHECK(CatchUpLandingOffsetAt(0, dx, dy) && dx == 0.0f && dy == 0.0f);
        CHECK(CatchUpLandingOffsetAt(CatchUpLandingCandidateCount() - 1, dx, dy));
        CHECK(!CatchUpLandingOffsetAt(-1, dx, dy));
        CHECK(!CatchUpLandingOffsetAt(CatchUpLandingCandidateCount(), dx, dy));
    }
    // The floor must be known and within a walkable step of the master's feet.
    CHECK(CatchUpLandingFloorOk(true, 100.5f, 100.0f));
    CHECK(CatchUpLandingFloorOk(true, 96.0f, 100.0f));
    CHECK(!CatchUpLandingFloorOk(true, 95.9f, 100.0f));
    CHECK(!CatchUpLandingFloorOk(false, 100.0f, 100.0f));
    CHECK(!CatchUpLandingFloorOk(true, std::nanf(""), 100.0f));
    CHECK(!CatchUpLandingFloorOk(true, -200000.0f, 100.0f));
    // A wall between the master and a nearby candidate refuses it; the
    // master's own spot needs no sight test.
    CHECK(CatchUpLandingOk(true, 100.0f, 100.0f, false, true));
    CHECK(CatchUpLandingOk(true, 100.0f, 100.0f, true, false));
    CHECK(!CatchUpLandingOk(true, 100.0f, 100.0f, false, false));
    CHECK(!CatchUpLandingOk(true, 90.0f, 100.0f, true, false));

    if (g_failures == 0)
        printf("PASS: test_host_catch_up\n");
    else
        printf("FAIL: test_host_catch_up (%d failed)\n", g_failures);
    return g_failures ? 1 : 0;
}
