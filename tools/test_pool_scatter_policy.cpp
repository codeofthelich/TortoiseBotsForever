// Standalone policy check for the one-shot login scatter of a fresh pool bot (runtime/PoolSpawnPolicy.h) and the level
// window it picks a destination in (ai/playerbot/policy/rpg/ZoneMigratePolicy.h).
// Build: g++ -std=c++17 -Wall -Wextra -I. tools/test_pool_scatter_policy.cpp -o /tmp/t
#include "../runtime/PoolSpawnPolicy.h"
#include "../ai/playerbot/policy/rpg/ZoneMigratePolicy.h"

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

// A fresh level-40 pool spawn in the world, alive, headless and free: the one case that scatters. Each test below turns
// exactly one fact off.
struct Facts
{
    bool freshSpawn = true;
    bool headless = true;
    bool pool = true;
    bool master = false;
    bool lineageAlt = false;
    bool grouped = false;
    bool pinned = false;
    bool alive = true;
    bool inWorld = true;
    bool beingTeleported = false;
    bool enabled = true;
    std::uint32_t level = 40;
};

static bool Scatter(Facts const& f = Facts())
{
    return ScatterFreshPoolBotAllowed(f.freshSpawn, f.headless, f.pool, f.master, f.lineageAlt, f.grouped,
        f.pinned, f.alive, f.inWorld, f.beingTeleported, f.enabled, f.level);
}

// A misplaced pool bot the scheduler sweep could move; each test turns one fact off.
struct MoveFacts
{
    bool enabled = true;
    bool headless = true;
    bool pool = true;
    bool master = false;
    bool lineageAlt = false;
    bool pinned = false;
    bool alive = true;
    bool inWorld = true;
    bool beingTeleported = false;
    bool inCombat = false;
    bool busy = false;
    bool onTrip = false;
    bool misplaced = true;
};

static bool Move(MoveFacts const& f = MoveFacts())
{
    return MisplacedPoolBotMoveAllowed(f.enabled, f.headless, f.pool, f.master, f.lineageAlt, f.pinned,
        f.alive, f.inWorld, f.beingTeleported, f.inCombat, f.busy, f.onTrip, f.misplaced);
}

int main()
{
    // The eligible spawn scatters.
    CHECK(Scatter());

    // Once only, and only a headless pool bot: a non-pool, a client session, a hired/owned bot with a master and a
    // lineage alt stay.
    { Facts f; f.freshSpawn = false; CHECK(!Scatter(f)); }
    { Facts f; f.headless = false; CHECK(!Scatter(f)); }
    { Facts f; f.pool = false; CHECK(!Scatter(f)); }
    { Facts f; f.master = true; CHECK(!Scatter(f)); }
    { Facts f; f.lineageAlt = true; CHECK(!Scatter(f)); }

    // Ungrouped, unpinned, alive, in world, not mid-teleport, switch on.
    { Facts f; f.grouped = true; CHECK(!Scatter(f)); }
    { Facts f; f.pinned = true; CHECK(!Scatter(f)); }
    { Facts f; f.alive = false; CHECK(!Scatter(f)); }
    { Facts f; f.inWorld = false; CHECK(!Scatter(f)); }
    { Facts f; f.beingTeleported = true; CHECK(!Scatter(f)); }
    { Facts f; f.enabled = false; CHECK(!Scatter(f)); }

    // Level 10 is the floor; 9 and below keep the racial start.
    { Facts f; f.level = 0; CHECK(!Scatter(f)); }
    { Facts f; f.level = 9; CHECK(!Scatter(f)); }
    { Facts f; f.level = 10; CHECK(Scatter(f)); }
    { Facts f; f.level = 60; CHECK(Scatter(f)); }

    // TortoiseBots.Pool.ScatterMinLevel overrides the floor (clamped to 1..60).
    CHECK(ScatterFreshPoolBotAllowed(true, true, true, false, false, false, false, true, true, false, true, 5, 5));
    CHECK(!ScatterFreshPoolBotAllowed(true, true, true, false, false, false, false, true, true, false, true, 4, 5));
    CHECK(NormalizeScatterMinLevel(0) == 1);
    CHECK(NormalizeScatterMinLevel(-5) == 1);
    CHECK(NormalizeScatterMinLevel(5) == 5);
    CHECK(NormalizeScatterMinLevel(60) == 60);
    CHECK(NormalizeScatterMinLevel(99) == 60);

    // The level window: +-5, capitals refused, clamped to 1..60.
    CHECK(ai::LevelFittingTeleportAllowsZone(35, 40, false));
    CHECK(ai::LevelFittingTeleportAllowsZone(40, 40, false));
    CHECK(ai::LevelFittingTeleportAllowsZone(45, 40, false));
    CHECK(!ai::LevelFittingTeleportAllowsZone(34, 40, false));
    CHECK(!ai::LevelFittingTeleportAllowsZone(46, 40, false));
    CHECK(!ai::LevelFittingTeleportAllowsZone(40, 40, true));
    CHECK(ai::LevelFittingTeleportAllowsZone(1, 5, false));
    CHECK(ai::LevelFittingTeleportAllowsZone(6, 1, false));
    CHECK(!ai::LevelFittingTeleportAllowsZone(7, 1, false));
    CHECK(ai::LevelFittingTeleportAllowsZone(55, 60, false));
    CHECK(ai::LevelFittingTeleportAllowsZone(60, 60, false));
    CHECK(!ai::LevelFittingTeleportAllowsZone(54, 60, false));

    // The no-levelling veto (Moonglade) is independent of the level window.
    CHECK(ai::IsNoLevellingZone(493));
    CHECK(!ai::IsNoLevellingZone(0));
    CHECK(!ai::IsNoLevellingZone(12));

    // A misplaced pool bot: the zone is ten or more levels below it, or it stands on an island start at or above the floor.
    CHECK(PoolBotZoneMisplaced(30, 40, true));
    CHECK(PoolBotZoneMisplaced(31, 40, false));    // island: at the scatter floor
    CHECK(!PoolBotZoneMisplaced(31, 40, true));
    CHECK(PoolBotZoneMisplaced(12, 22, true));
    CHECK(!PoolBotZoneMisplaced(12, 21, true));
    CHECK(!PoolBotZoneMisplaced(0, 60, true));     // unrated zone on a continent: fail closed
    CHECK(PoolBotZoneMisplaced(6, 20, true));      // Elwynn (6) at level 20
    CHECK(!PoolBotZoneMisplaced(6, 15, true));     // nine above is not "far below"
    CHECK(!PoolBotZoneMisplaced(60, 60, true));
    CHECK(PoolBotZoneMisplaced(1, 10, false));     // island start at the scatter floor
    CHECK(!PoolBotZoneMisplaced(1, 9, false));     // island below the floor: the racial start keeps the bot
    CHECK(!PoolBotZoneMisplaced(1, 1, false));
    CHECK(!PoolBotZoneMisplaced(1, 11, false, 12)); // configured floor gates the island repair too
    CHECK(PoolBotZoneMisplaced(1, 12, false, 12));
    CHECK(!PoolBotZoneMisplaced(6, 9, true));      // mainland below the floor: the racial start keeps its quests
    CHECK(!PoolBotZoneMisplaced(1, 11, true, 12)); // configured floor also gates the misplaced repair
    CHECK(PoolBotZoneMisplaced(1, 12, true, 12));
    CHECK(PoolBotZoneMisplaced(0, 60, false));

    // The correction moves one free, idle pool bot, and nothing else: a master, an alt, a pin, a fight, a trip, an
    // errand/order, a group or an instance all keep it.
    CHECK(Move());
    { MoveFacts f; f.enabled = false; CHECK(!Move(f)); }
    { MoveFacts f; f.headless = false; CHECK(!Move(f)); }
    { MoveFacts f; f.pool = false; CHECK(!Move(f)); }
    { MoveFacts f; f.master = true; CHECK(!Move(f)); }
    { MoveFacts f; f.lineageAlt = true; CHECK(!Move(f)); }
    { MoveFacts f; f.pinned = true; CHECK(!Move(f)); }
    { MoveFacts f; f.alive = false; CHECK(!Move(f)); }
    { MoveFacts f; f.inWorld = false; CHECK(!Move(f)); }
    { MoveFacts f; f.beingTeleported = true; CHECK(!Move(f)); }
    { MoveFacts f; f.inCombat = true; CHECK(!Move(f)); }
    { MoveFacts f; f.busy = true; CHECK(!Move(f)); }
    { MoveFacts f; f.onTrip = true; CHECK(!Move(f)); }
    { MoveFacts f; f.misplaced = false; CHECK(!Move(f)); }

    std::printf("PASS: test_pool_scatter_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
