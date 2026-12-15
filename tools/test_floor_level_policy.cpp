// Unit tests for ai/playerbot/policy/move/FloorLevelPolicy.h.
//
// Build and run:
//   g++ -std=c++20 -Wall -Wextra -I. -Iai/playerbot tools/test_floor_level_policy.cpp -o /tmp/test_floor_level_policy && /tmp/test_floor_level_policy

#include "ai/playerbot/policy/move/FloorLevelPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

static void TestFloorHeightValidation()
{
    float const nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(FloorHeightValid(76.2f));
    CHECK(FloorHeightValid(0.0f));
    CHECK(FloorHeightValid(-10.1f));
    CHECK(!FloorHeightValid(-100000.0f));
    CHECK(!FloorHeightValid(-200000.0f));
    CHECK(!FloorHeightValid(nan));
}

static void TestSameLevelBounds()
{
    // Upper Shadowfang Keep floor at 76.2 vs ground/water below at 5.5, 0.0, -10.1, 2.3.
    CHECK(FloorHeightOnSameLevel(76.2f, 76.2f));
    CHECK(FloorHeightOnSameLevel(76.2f, 73.0f));
    CHECK(FloorHeightOnSameLevel(76.2f, 81.0f));
    CHECK(FloorHeightOnSameLevel(76.2f, 71.2f));
    CHECK(FloorHeightOnSameLevel(76.2f, 81.2f));
    CHECK(!FloorHeightOnSameLevel(76.2f, 71.1f));
    CHECK(!FloorHeightOnSameLevel(76.2f, 81.3f));
    CHECK(!FloorHeightOnSameLevel(76.2f, 5.5f));
    CHECK(!FloorHeightOnSameLevel(76.2f, 0.0f));
    CHECK(!FloorHeightOnSameLevel(76.2f, -10.1f));
    CHECK(!FloorHeightOnSameLevel(76.2f, 2.3f));
    CHECK(!FloorHeightOnSameLevel(76.2f, -200000.0f));
    CHECK(!FloorHeightOnSameLevel(-200000.0f, 76.2f));
}

static void TestResolveFloorHeightAtLevel()
{
    bool called = false;
    float gotStartZ = 0.0f;
    float gotMaxDist = 0.0f;
    float outZ = -999.0f;

    // Normal floor hit within step: returns true and updates outZ.
    bool ok = ResolveFloorHeightAtLevel(76.2f, -276.5f, 2292.9f, outZ,
        [&](float, float, float startZ, float maxDist)
        {
            called = true;
            gotStartZ = startZ;
            gotMaxDist = maxDist;
            return 76.0f;
        });
    CHECK(ok);
    CHECK(called);
    CHECK(std::fabs(gotStartZ - (76.2f + kFloorSearchHeadroomYd)) < 0.001f);
    CHECK(std::fabs(gotMaxDist - kFloorSearchDistYd) < 0.001f);
    CHECK(std::fabs(outZ - 76.0f) < 0.001f);

    // Missed upper floor falls through to courtyard at z = 5.5: rejected and outZ left untouched.
    outZ = 76.2f;
    ok = ResolveFloorHeightAtLevel(76.2f, -276.5f, 2292.9f, outZ,
        [](float, float, float, float) { return 5.5f; });
    CHECK(!ok);
    CHECK(std::fabs(outZ - 76.2f) < 0.001f);

    // Missing floor (INVALID_HEIGHT): rejected without retrying 10000 yd down.
    int calls = 0;
    ok = ResolveFloorHeightAtLevel(76.2f, -276.5f, 2292.9f, outZ,
        [&](float, float, float, float) { ++calls; return -200000.0f; });
    CHECK(!ok);
    CHECK(calls == 1);

    // Fixture 1: raised stair surface (+1.0 yd) over a lower room floor (refZ = 10, stair = 11, lower = 10).
    // Both default headroom (2 yd) and wide headroom (4 yd) must accept the walkable stair
    // surface rather than dropping through to the lower floor underneath.
    int stairCalls = 0;
    float stairOut = -999.0f;
    ok = ResolveFloorHeightAtLevel(10.0f, 1.0f, 2.0f, stairOut,
        [&](float, float, float startZ, float)
        {
            ++stairCalls;
            return startZ >= 11.0f ? 11.0f : 10.0f;
        });
    CHECK(ok);
    CHECK(stairCalls == 1);
    CHECK(std::fabs(stairOut - 11.0f) < 0.001f);

    stairCalls = 0;
    stairOut = -999.0f;
    ok = ResolveFloorHeightAtLevel(10.0f, 1.0f, 2.0f, stairOut,
        [&](float, float, float startZ, float)
        {
            ++stairCalls;
            return startZ >= 11.0f ? 11.0f : 10.0f;
        }, 4.0f, kFloorMaxStepYd);
    CHECK(ok);
    CHECK(stairCalls == 1);
    CHECK(std::fabs(stairOut - 11.0f) < 0.001f);

    // Fixture 2: overhead ceiling/upper walkway (> 2 yd above refZ) over a lower floor.
    // Even when the lower floor (6.5) is farther from refZ than the ceiling (12.5), the
    // secondary probe from refZ + kFloorStepUpMaxYd finds and prefers the lower walkable floor.
    int ceilingCalls = 0;
    float ceilingOut = -999.0f;
    ok = ResolveFloorHeightAtLevel(10.0f, 1.0f, 2.0f, ceilingOut,
        [&](float, float, float startZ, float)
        {
            ++ceilingCalls;
            return startZ > 10.0f + kFloorStepUpMaxYd + 0.01f ? 12.5f : 6.5f;
        }, 4.0f, kFloorMaxStepYd);
    CHECK(ok);
    CHECK(ceilingCalls == 2);
    CHECK(std::fabs(ceilingOut - 6.5f) < 0.001f);

    // Fixture 3: uphill stair above head height (+3.2 yd) with no lower floor underneath
    // still resolves to the stair when wide headroom is requested.
    float highStairOut = -999.0f;
    ok = ResolveFloorHeightAtLevel(10.0f, 1.0f, 2.0f, highStairOut,
        [](float, float, float startZ, float)
        {
            return startZ > 10.0f + kFloorStepUpMaxYd + 0.01f ? 13.2f : -200000.0f;
        }, 4.0f, kFloorMaxStepYd);
    CHECK(ok);
    CHECK(std::fabs(highStairOut - 13.2f) < 0.001f);
}

static void TestFloorMaxStepForDistance()
{
    // Nearby distances stay bounded by kFloorMaxStepYd (5 yd); longer flee and
    // revive-escape radii scale proportionally to allow walkable hillsides/ramps.
    CHECK(std::fabs(FloorMaxStepForDistance(0.0f) - kFloorMaxStepYd) < 0.001f);
    CHECK(std::fabs(FloorMaxStepForDistance(3.0f) - kFloorMaxStepYd) < 0.001f);
    CHECK(std::fabs(FloorMaxStepForDistance(16.0f) - 16.0f) < 0.001f);
    CHECK(std::fabs(FloorMaxStepForDistance(60.0f) - 60.0f) < 0.001f);
    CHECK(FloorHeightOnSameLevel(100.0f, 88.0f, FloorMaxStepForDistance(16.0f)));
    CHECK(!FloorHeightOnSameLevel(100.0f, 10.0f, FloorMaxStepForDistance(16.0f)));
    CHECK(FloorHeightOnSameLevel(100.0f, 65.0f, FloorMaxStepForDistance(60.0f)));
    CHECK(!FloorHeightOnSameLevel(100.0f, -20.0f, FloorMaxStepForDistance(60.0f)));
}

static void TestFloorClampWithinStep()
{
    CHECK(FloorClampWithinStep(76.2f, 76.2f));
    CHECK(FloorClampWithinStep(76.2f, 72.3f));
    CHECK(!FloorClampWithinStep(76.2f, 72.1f));
    CHECK(!FloorClampWithinStep(76.2f, 5.5f));
    CHECK(!FloorClampWithinStep(76.2f, 0.0f));
    CHECK(FloorClampWithinStep(76.2f, 80.5f));
    CHECK(!FloorClampWithinStep(76.2f, 82.0f));
}

int main()
{
    std::cout << "Starting TortoiseBots floor level policy tests...\n";
    TestFloorHeightValidation();
    std::cout << "  [PASS] floor height validation\n";
    TestSameLevelBounds();
    std::cout << "  [PASS] same level bounds\n";
    TestResolveFloorHeightAtLevel();
    std::cout << "  [PASS] resolve floor height at level\n";
    TestFloorClampWithinStep();
    std::cout << "  [PASS] floor clamp within step\n";
    TestFloorMaxStepForDistance();
    std::cout << "  [PASS] floor max step scales with distance\n";
    std::cout << "All TortoiseBots floor level policy tests passed.\n";
    return 0;
}
