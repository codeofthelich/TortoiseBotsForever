// Standalone test for the missing-reagent answer
// (ai/playerbot/policy/item/MissingReagentPolicy.h): which reagent a
// stocked-out cast names, how the one-line tells read, and how often a tell may
// repeat for the same bot, spell and reagent.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra -pedantic tools/test_missing_reagent_policy.cpp -o /tmp/test_missing_reagent_policy
//   /tmp/test_missing_reagent_policy

#include "../ai/playerbot/policy/item/MissingReagentPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots::MissingReagent;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static void TestCovered()
{
    ReagentNeed stocked[] = { { 17020, 1, 5 }, { 17031, 2, 2 } };
    CHECK(!IsMissing(FirstMissing(stocked, 2)));
    CHECK(FirstMissing(nullptr, 0).itemId == 0);
}

static void TestFirstShortWins()
{
    ReagentNeed needs[] = { { 17020, 1, 3 }, { 17031, 2, 1 }, { 17032, 1, 0 } };
    ReagentNeed const missing = FirstMissing(needs, 3);
    CHECK(missing.itemId == 17031);
    CHECK(missing.need == 2);
    CHECK(missing.held == 1);
}

static void TestZeroNeedIgnored()
{
    ReagentNeed needs[] = { { 0, 0, 0 }, { 17020, 1, 0 } };
    CHECK(FirstMissing(needs, 2).itemId == 17020);
}

static void TestDescribe()
{
    ReagentNeed const missing{ 17020, 1, 0 };
    CHECK(DescribeNeed(missing, "Arcane Powder") == "Arcane Powder x1 (have 0)");
    CHECK(DescribeNeed(missing, nullptr) == "reagent x1 (have 0)");
    ReagentNeed const unnamed{ 17020, 0, 0 };
    CHECK(DescribeNeed(unnamed, "") == "reagent");
}

static void TestTellThrottle()
{
    TellThrottle throttle;
    std::time_t const start = 100000;

    // One line now, silence for the rest of the window, then it may speak again.
    CHECK(throttle.Due(7, 100, 17020, start));
    CHECK(!throttle.Due(7, 100, 17020, start + 1));
    CHECK(!throttle.Due(7, 100, 17020, start + TellThrottle::REPEAT_SECONDS - 1));
    CHECK(throttle.Due(7, 100, 17020, start + TellThrottle::REPEAT_SECONDS));
    CHECK(throttle.Size() == 1);

    // Another reagent, another spell or another bot is a line of its own.
    std::time_t const later = start + TellThrottle::REPEAT_SECONDS;
    CHECK(throttle.Due(7, 100, 17031, later));
    CHECK(throttle.Due(7, 101, 17020, later));
    CHECK(throttle.Due(8, 100, 17020, later));
    CHECK(throttle.Size() == 4);

    // A line past the window is dropped on the next ask, so nothing outlives its window.
    CHECK(throttle.Due(9, 100, 17020, later + TellThrottle::REPEAT_SECONDS));
    CHECK(throttle.Size() == 1);
}

int main()
{
    TestCovered();
    TestFirstShortWins();
    TestZeroNeedIgnored();
    TestDescribe();
    TestTellThrottle();
    std::printf("OK: %d checks\n", checks);
    return 0;
}
