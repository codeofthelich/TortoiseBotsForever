// Loot approach reachability and no-progress watchdog (ai/playerbot/policy/loot/LootApproachPolicy.h):
//   - targets on another floor (|dz| > lootDistance) or unordered targets that drifted beyond
//     lootDistance in 3D are dropped immediately instead of pinning "move to loot".
//   - approaches that pace or jitter without closing 3D distance time out every
//     kLootApproachStuckTimeout seconds so the shared failure counter abandons them.
//
//   g++ -std=c++17 -Wall -Wextra tools/test_loot_approach_policy.cpp -o /tmp/test_loot_approach_policy
//   /tmp/test_loot_approach_policy

#include "../ai/playerbot/policy/loot/LootApproachPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace ai;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } \
} while (0)

static void TestOutOfReachTargets()
{
    // Bottom of Undercity lift vs top shaft (z = -43 vs z = +55): out of reach.
    CHECK(LootTargetOutOfReach(98.0f, 98.0f, 25.0f, false));
    CHECK(LootTargetOutOfReach(98.0f, 98.0f, 25.0f, true));

    // Unordered target beyond lootDistance on the same floor: out of reach.
    CHECK(LootTargetOutOfReach(30.0f, 1.0f, 25.0f, false));

    // Ordered target slightly beyond lootDistance on the same floor stays approachable.
    CHECK(!LootTargetOutOfReach(30.0f, 1.0f, 25.0f, true));

    // Normal target within lootDistance.
    CHECK(!LootTargetOutOfReach(18.0f, 4.0f, 25.0f, false));
}

static void TestClosingApproachNeverSticks()
{
    LootApproachWatchdog state;
    std::time_t t = 1000;
    CHECK(!LootApproachStuck(state, 42, 24.0f, t));
    CHECK(!LootApproachStuck(state, 42, 20.0f, t + 1));
    CHECK(!LootApproachStuck(state, 42, 16.0f, t + 2));
    CHECK(!LootApproachStuck(state, 42, 12.0f, t + 3));
    CHECK(!LootApproachStuck(state, 42, 8.0f, t + 4));
    CHECK(!LootApproachStuck(state, 42, 4.5f, t + 5));
}

static void TestJitterWithoutProgressTripsWatchdog()
{
    LootApproachWatchdog state;
    std::time_t t = 2000;
    // Bot jitters +/- 3 yd around an unreachable target ~12 yd away: 3D distance
    // never closes by kLootApproachMinProgressYd below bestDist3d.
    CHECK(!LootApproachStuck(state, 77, 12.0f, t));
    CHECK(!LootApproachStuck(state, 77, 14.5f, t + 1));
    CHECK(!LootApproachStuck(state, 77, 11.4f, t + 2));
    CHECK(!LootApproachStuck(state, 77, 13.8f, t + 3));
    CHECK(!LootApproachStuck(state, 77, 11.2f, t + 4));
    CHECK(LootApproachStuck(state, 77, 14.0f, t + 5));   // strike 1 at 5 s
    CHECK(!LootApproachStuck(state, 77, 11.5f, t + 6));
    CHECK(LootApproachStuck(state, 77, 13.0f, t + 10));  // strike 2 at 10 s
    CHECK(LootApproachStuck(state, 77, 12.2f, t + 15));  // strike 3 at 15 s
}

static void TestApproachToWallThenStall()
{
    LootApproachWatchdog state;
    std::time_t t = 3000;
    CHECK(!LootApproachStuck(state, 99, 20.0f, t));
    CHECK(!LootApproachStuck(state, 99, 10.0f, t + 2));  // closed 10 yd: resets window at t+2
    CHECK(!LootApproachStuck(state, 99, 6.0f, t + 3));   // closed 4 yd: resets window at t+3
    CHECK(!LootApproachStuck(state, 99, 8.5f, t + 7));   // 4 s since last progress
    CHECK(LootApproachStuck(state, 99, 7.0f, t + 8));    // 5 s since t+3 -> strike 1
}

static void TestTargetSwitchAndGapReset()
{
    LootApproachWatchdog state;
    std::time_t t = 4000;
    CHECK(!LootApproachStuck(state, 10, 15.0f, t));
    CHECK(!LootApproachStuck(state, 10, 15.0f, t + 4));

    // Switching to another target starts a fresh window.
    CHECK(!LootApproachStuck(state, 11, 15.0f, t + 5));
    CHECK(!LootApproachStuck(state, 11, 15.0f, t + 9));
    CHECK(LootApproachStuck(state, 11, 15.0f, t + 10));

    // A long gap (e.g. combat) resets the window on resume.
    CHECK(!LootApproachStuck(state, 11, 20.0f, t + 25));
    CHECK(!LootApproachStuck(state, 11, 20.0f, t + 29));
    CHECK(LootApproachStuck(state, 11, 20.0f, t + 30));
}

int main()
{
    TestOutOfReachTargets();
    TestClosingApproachNeverSticks();
    TestJitterWithoutProgressTripsWatchdog();
    TestApproachToWallThenStall();
    TestTargetSwitchAndGapReset();

    std::printf("PASS: test_loot_approach_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
