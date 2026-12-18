// Pure unit tests for forever/src/host/gear/TbGearPoolPure.h.
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_gear_pool_pure.cpp -o /tmp/test_gear_pool_pure && /tmp/test_gear_pool_pure
#include "forever/src/host/gear/TbGearPoolPure.h"

#include <cstdio>

namespace P = TortoiseBots::gear;

static int g_checks = 0;
static int g_failed = 0;

static void Check(bool ok, char const* name, int line)
{
    ++g_checks;
    if (ok)
        return;
    ++g_failed;
    std::printf("FAIL %s (line %d)\n", name, line);
}

#define CHECK(name, cond) Check((cond), (name), __LINE__)

static void CheckWindow(char const* name, int line, uint32_t level, uint32_t above, uint32_t globalMax,
                        uint32_t minIlvl, uint32_t maxIlvl)
{
    P::PoolIlvlWindow const w = P::PoolGearWindow(level, above, globalMax);
    ++g_checks;
    if (w.minIlvl == minIlvl && w.maxIlvl == maxIlvl)
        return;
    ++g_failed;
    std::printf("FAIL %s (line %d): got [%u, %u], want [%u, %u]\n", name, line, w.minIlvl, w.maxIlvl, minIlvl, maxIlvl);
}

#define CHECK_WINDOW(level, above, globalMax, minIlvl, maxIlvl) \
    CheckWindow(#level "/" #above "/" #globalMax, __LINE__, (level), (above), (globalMax), (minIlvl), (maxIlvl))

int main()
{
    // A level-15 bot wears gear of at least its own item level: the band is 15..20 (item level = required level + 5;
    // the floor is the bot's level, decided 2026-12-18; it was max - 8 = 12). The old ceiling was level + 1 = 16.
    CHECK_WINDOW(15, 1, 100, 15, 20);
    CHECK_WINDOW(1, 1, 100, 1, 6);
    CHECK_WINDOW(5, 1, 100, 5, 10);
    CHECK_WINDOW(40, 1, 100, 40, 45);
    CHECK_WINDOW(59, 1, 100, 59, 64);
    // At 60 the owner's existing rule still decides the ceiling (level + aboveLevel, never above the global max).
    CHECK_WINDOW(60, 1, 100, 60, 61);
    CHECK_WINDOW(60, 0, 100, 92, 100);
    // The global ceiling still wins below 60.
    CHECK_WINDOW(30, 1, 20, 20, 20);
    // Every level 5..59: the band never starts below the level.
    for (std::uint32_t level = 5; level < 60; ++level)
    {
        P::PoolIlvlWindow const w = P::PoolGearWindow(level, 1, 100);
        CHECK("band floor is the level", w.minIlvl == level && w.maxIlvl == level + 5);
    }

    // One widening step: four item levels down, never under the bracket floor.
    CHECK("widen 12 -> 8", P::PoolWindowWidenedMin(12, 3) == 8);
    CHECK("widen 8 -> 4", P::PoolWindowWidenedMin(8, 3) == 4);
    CHECK("widen 4 -> 3", P::PoolWindowWidenedMin(4, 3) == 3);
    CHECK("widen at floor stays", P::PoolWindowWidenedMin(3, 3) == 3);

    // Quest-only rewards: a quest at most two levels above the bot is realistic; 0 is "not quest-only".
    CHECK("not quest-only fits", P::QuestRewardFitsLevel(0, 10));
    CHECK("17 at 15 fits", P::QuestRewardFitsLevel(17, 15));
    CHECK("18 at 15 does not fit", !P::QuestRewardFitsLevel(18, 15));

    // Seasonal quest sorts as the core's Quest::IsSeasonal() lists them (signed zone/sort ids).
    CHECK("seasonal", P::QuestSortIsSeasonal(-22));
    CHECK("special", P::QuestSortIsSeasonal(-284));
    CHECK("lunar festival", P::QuestSortIsSeasonal(-366));
    CHECK("midsummer", P::QuestSortIsSeasonal(-369));
    CHECK("brewfest", P::QuestSortIsSeasonal(-370));
    CHECK("love is in the air", P::QuestSortIsSeasonal(-376));
    CHECK("noblegarden", P::QuestSortIsSeasonal(-374));
    CHECK("a zone id is not seasonal", !P::QuestSortIsSeasonal(12));
    CHECK("-1 is not seasonal", !P::QuestSortIsSeasonal(-1));
    CHECK("the positive sort id is not seasonal", !P::QuestSortIsSeasonal(22));

    // Mean item level x10, rounded half up.
    {
        uint16_t const ilvls[] = { 20, 21 };
        CHECK("mean 20,21 = 20.5", P::MeanItemLevelX10(ilvls, 2) == 205);
    }
    CHECK("empty mean", P::MeanItemLevelX10(nullptr, 0) == 0);
    {
        uint16_t const ilvls[] = { 10, 11, 11 };
        CHECK("mean 10,11,11 rounds up to 10.7", P::MeanItemLevelX10(ilvls, 3) == 107);
    }

    std::printf("test_gear_pool_pure: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
