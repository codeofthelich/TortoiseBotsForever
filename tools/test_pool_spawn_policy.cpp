// Standalone policy check for when a pool bot spawns (runtime/PoolSpawnPolicy.h), the start-level range and the
// starting purse.
// Build: g++ -std=c++17 -Wall -Wextra -I. tools/test_pool_spawn_policy.cpp -o /tmp/t
#include "../runtime/PoolSpawnPolicy.h"

#include <cstdio>
#include <cstdlib>

using namespace TortoiseBots;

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
    // Only a masterless non-lineage pool bot is a spawn subject; a player is never passed here.
    CHECK(PoolSpawnSubject(true, false));
    CHECK(PoolSpawnSubject(true, false, false));
    CHECK(!PoolSpawnSubject(true, false, true));
    CHECK(!PoolSpawnSubject(true, true));
    CHECK(!PoolSpawnSubject(false, false));
    CHECK(!PoolSpawnSubject(false, true));

    // Seed-once truth table: fresh played time and no spawn row.
    CHECK(NeedsPoolSpawn(0, false));
    CHECK(!NeedsPoolSpawn(0, true));
    CHECK(!NeedsPoolSpawn(1, false));
    CHECK(!NeedsPoolSpawn(1, true));
    CHECK(!NeedsPoolSpawn(3600, false));
    CHECK(!NeedsPoolSpawn(0xffffffffu, false));

    // Full spawn decision: fresh masterless non-lineage pool bot spawns when config is ready, defers when config is not.
    CHECK(DecidePoolSpawn(true, false, false, 0, false, true) == PoolSpawnDecision::Spawn);
    CHECK(DecidePoolSpawn(true, false, false, 0, false, false) == PoolSpawnDecision::DeferConfig);
    CHECK(DecidePoolSpawn(true, false, true, 0, false, true) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(true, false, true, 0, false, false) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(true, true, false, 0, false, true) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(false, false, false, 0, false, true) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(true, false, false, 0, true, true) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(true, false, false, 1, false, true) == PoolSpawnDecision::Skip);
    CHECK(DecidePoolSpawn(true, false, false, 1, false, false) == PoolSpawnDecision::Skip);

    // Start-level range: 1..60, minimum wins over a lower maximum, a maximum above the cap clamps.
    {
        SpawnLevelRange r = NormalizeSpawnLevelRange(1, 60);
        CHECK(r.minLevel == 1 && r.maxLevel == 60);
        r = NormalizeSpawnLevelRange(5, 60);
        CHECK(r.minLevel == 5 && r.maxLevel == 60);
        r = NormalizeSpawnLevelRange(0, 0);
        CHECK(r.minLevel == 1 && r.maxLevel == 1);
        r = NormalizeSpawnLevelRange(1, 0);
        CHECK(r.minLevel == 1 && r.maxLevel == 1);
        r = NormalizeSpawnLevelRange(50, 10);
        CHECK(r.minLevel == 50 && r.maxLevel == 50);
        r = NormalizeSpawnLevelRange(70, 80);
        CHECK(r.minLevel == 60 && r.maxLevel == 60);
        r = NormalizeSpawnLevelRange(10, 80);
        CHECK(r.minLevel == 10 && r.maxLevel == 60);
    }

    // Starting purse curve: default points, linear interpolation, clamping and the configurable spread.
    {
        std::vector<StartingPursePoint> curve;
        CHECK(ParseStartingPurseCurve(kDefaultStartingPurseCurve, curve));
        CHECK(curve.size() == 7);
        CHECK(curve.front().level == 1 && curve.front().copper == 0);
        CHECK(curve[1].level == 10 && curve[1].copper == 20000);
        CHECK(curve[2].level == 20 && curve[2].copper == 80000);
        CHECK(curve[3].level == 30 && curve[3].copper == 250000);
        CHECK(curve[4].level == 40 && curve[4].copper == 600000);
        CHECK(curve[5].level == 50 && curve[5].copper == 1200000);
        CHECK(curve.back().level == 60 && curve.back().copper == 2200000);

        std::vector<StartingPursePoint> parsed = StartingPurseCurveFromText(kDefaultStartingPurseCurve);
        CHECK(parsed.size() == curve.size());
        CHECK(StartingPurseCurveFromText("not a curve").size() == curve.size());

        CHECK(StartingPurseBaseCopper(curve, 0) == 0);         // below the first point clamps to it
        CHECK(StartingPurseBaseCopper(curve, 1) == 0);
        CHECK(StartingPurseBaseCopper(curve, 5) == 8889);      // 0..2g over 1..10, rounded
        CHECK(StartingPurseBaseCopper(curve, 10) == 20000);
        CHECK(StartingPurseBaseCopper(curve, 15) == 50000);    // 2g..8g, midpoint
        CHECK(StartingPurseBaseCopper(curve, 20) == 80000);
        CHECK(StartingPurseBaseCopper(curve, 25) == 165000);   // 8g..25g, midpoint
        CHECK(StartingPurseBaseCopper(curve, 30) == 250000);
        CHECK(StartingPurseBaseCopper(curve, 40) == 600000);
        CHECK(StartingPurseBaseCopper(curve, 45) == 900000);
        CHECK(StartingPurseBaseCopper(curve, 50) == 1200000);
        CHECK(StartingPurseBaseCopper(curve, 60) == 2200000);
        CHECK(StartingPurseBaseCopper(curve, 80) == 2200000);  // above the last point clamps to it

        StartingPurseRange range = StartingPurseBounds(curve, 10, 50);
        CHECK(range.minCopper == 10000 && range.maxCopper == 30000);
        range = StartingPurseBounds(curve, 40, 50);
        CHECK(range.minCopper == 300000 && range.maxCopper == 900000);
        range = StartingPurseBounds(curve, 60, 50);
        CHECK(range.minCopper == 1100000 && range.maxCopper == 3300000);
        range = StartingPurseBounds(curve, 1, 50);
        CHECK(range.minCopper == 0 && range.maxCopper == 0);
        range = StartingPurseBounds(curve, 10, 0);
        CHECK(range.minCopper == 20000 && range.maxCopper == 20000);
        range = StartingPurseBounds(curve, 10, 100);
        CHECK(range.minCopper == 0 && range.maxCopper == 40000);
        range = StartingPurseBounds(curve, 10, 999);
        CHECK(range.minCopper == 0 && range.maxCopper == 40000);   // spread clamps to 100

        range = StartingPurseRange{ 10000, 30000 };
        CHECK(StartingPurseCopper(range, 0) == 10000);
        CHECK(StartingPurseCopper(range, 50) == 20000);
        CHECK(StartingPurseCopper(range, 100) == 30000);
        CHECK(StartingPurseCopper(range, 999) == 30000);       // above-range roll clamps
    }

    // Curve parsing: any order is sorted, decimals are copper, malformed or duplicate levels fail as a whole.
    {
        std::vector<StartingPursePoint> curve;
        CHECK(ParseStartingPurseCurve("20:8, 1:0 ,10:2.5", curve));
        CHECK(curve.size() == 3);
        CHECK(curve[0].level == 1 && curve[0].copper == 0);
        CHECK(curve[1].level == 10 && curve[1].copper == 25000);
        CHECK(curve[2].level == 20 && curve[2].copper == 80000);
        CHECK(!ParseStartingPurseCurve("", curve));
        CHECK(!ParseStartingPurseCurve("10:2,", curve));
        CHECK(!ParseStartingPurseCurve("10:2,,20:8", curve));
        CHECK(!ParseStartingPurseCurve("0:1", curve));
        CHECK(!ParseStartingPurseCurve("61:1", curve));
        CHECK(!ParseStartingPurseCurve("10:-1", curve));
        CHECK(!ParseStartingPurseCurve("10:2.12345", curve));
        CHECK(!ParseStartingPurseCurve("10:2.5.1", curve));
        CHECK(!ParseStartingPurseCurve("10:2,10:3", curve));
        CHECK(!ParseStartingPurseCurve("abc:2", curve));
        CHECK(!ParseStartingPurseCurve("10:2:3", curve));
    }

    // The guard: only an empty purse is seeded, so a re-spawn, re-gear or repair never refills it.
    CHECK(NeedsStartingPurse(0));
    CHECK(!NeedsStartingPurse(1));
    CHECK(!NeedsStartingPurse(10000));
    CHECK(!NeedsStartingPurse(3000000));

    std::printf("PASS: test_pool_spawn_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
