// Standalone test of the abandoned-instance facts and selection (forever/src/host/TbHostAbandonedPure.h):
// who may be brought home from an instance, who leaves an orphaned bot-only party, and which owned bot
// follows its player out of an instance.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_abandoned_instance_policy.cpp -o /tmp/test_abandoned_instance_policy
//   /tmp/test_abandoned_instance_policy
#include "../forever/src/host/TbHostAbandonedPure.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace ab = tbhost::abandoned;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static ab::InstanceFacts Abandoned()
{
    ab::InstanceFacts f;
    f.headless = true;
    f.poolOrAutonomous = true;
    f.inWorld = true;
    f.onInstanceMap = true;
    f.alive = true;
    return f;
}

static void TestAbandoned()
{
    CHECK(ab::IsAbandonedInInstance(Abandoned()));

    // A dead bot is evacuated too: dying to the instance's mobs must not keep it there.
    ab::InstanceFacts dead = Abandoned();
    dead.alive = false;
    CHECK(ab::IsAbandonedInInstance(dead));

    // Every exclusion the live sweep reads.
    void (*const edits[])(ab::InstanceFacts&) = {
             [](ab::InstanceFacts& f) { f.headless = false; },
             [](ab::InstanceFacts& f) { f.poolOrAutonomous = false; },
             [](ab::InstanceFacts& f) { f.inWorld = false; },
             [](ab::InstanceFacts& f) { f.beingTeleported = true; },
             [](ab::InstanceFacts& f) { f.inBattleground = true; },
             [](ab::InstanceFacts& f) { f.onInstanceMap = false; },
             [](ab::InstanceFacts& f) { f.hired = true; },
             [](ab::InstanceFacts& f) { f.pinned = true; },
             [](ab::InstanceFacts& f) { f.dungeonCrew = true; },
             [](ab::InstanceFacts& f) { f.groupHasRealPlayer = true; },
             [](ab::InstanceFacts& f) { f.hasMaster = true; f.masterInSameInstance = true; },
    };
    for (void (*edit)(ab::InstanceFacts&) : edits)
    {
        ab::InstanceFacts f = Abandoned();
        edit(f);
        CHECK(!ab::IsAbandonedInInstance(f));
    }

    // A master in the open world is not in the instance: the bot is still abandoned there.
    ab::InstanceFacts masterAway = Abandoned();
    masterAway.hasMaster = true;
    masterAway.masterInSameInstance = false;
    CHECK(ab::IsAbandonedInInstance(masterAway));
}

static void TestGrace()
{
    CHECK(!ab::GraceElapsed(100, 100, 0));      // 0 disables the sweep
    CHECK(!ab::GraceElapsed(100, 99, 90));      // a clock that went back never matures
    CHECK(!ab::GraceElapsed(100, 189, 90));
    CHECK(ab::GraceElapsed(100, 190, 90));
    CHECK(ab::GraceElapsed(100, 1000, 1));
    CHECK(ab::GraceElapsed(100, 101, 1));
    CHECK(!ab::GraceElapsed(100, 100, 1));       // the sweep that first saw it starts the clock
}

static ab::GroupFacts Orphan()
{
    ab::GroupFacts f;
    f.headless = true;
    f.poolOrAutonomous = true;
    f.inWorld = true;
    f.inGroup = true;
    f.alive = true;
    return f;
}

static void TestOrphan()
{
    CHECK(ab::IsOrphanedInBotGroup(Orphan()));

    ab::GroupFacts dead = Orphan();
    dead.alive = false;
    CHECK(ab::IsOrphanedInBotGroup(dead));

    void (*const edits[])(ab::GroupFacts&) = {
             [](ab::GroupFacts& f) { f.headless = false; },
             [](ab::GroupFacts& f) { f.poolOrAutonomous = false; },
             [](ab::GroupFacts& f) { f.inWorld = false; },
             [](ab::GroupFacts& f) { f.beingTeleported = true; },
             [](ab::GroupFacts& f) { f.inBattleground = true; },
             [](ab::GroupFacts& f) { f.hasMaster = true; },
             [](ab::GroupFacts& f) { f.hired = true; },
             [](ab::GroupFacts& f) { f.pinned = true; },
             [](ab::GroupFacts& f) { f.dungeonCrew = true; },
             [](ab::GroupFacts& f) { f.commandedGroup = true; },
             [](ab::GroupFacts& f) { f.explicitParty = true; },
             [](ab::GroupFacts& f) { f.inGroup = false; },
             [](ab::GroupFacts& f) { f.groupHasRealPlayer = true; },
    };
    for (void (*edit)(ab::GroupFacts&) : edits)
    {
        ab::GroupFacts f = Orphan();
        edit(f);
        CHECK(!ab::IsOrphanedInBotGroup(f));
    }
}

static ab::MapChangeFacts MapChange()
{
    ab::MapChangeFacts f;
    f.playerReal = true;
    f.playerInWorld = true;
    f.botInWorld = true;
    f.botOnInstanceMap = true;
    return f;
}

static void TestMapChange()
{
    CHECK(ab::ShouldFollowOutOfInstance(MapChange()));

    void (*const edits[])(ab::MapChangeFacts&) = {
             [](ab::MapChangeFacts& f) { f.playerReal = false; },
             [](ab::MapChangeFacts& f) { f.playerInWorld = false; },
             [](ab::MapChangeFacts& f) { f.playerOnInstanceMap = true; },
             [](ab::MapChangeFacts& f) { f.botInWorld = false; },
             [](ab::MapChangeFacts& f) { f.botBeingTeleported = true; },
             [](ab::MapChangeFacts& f) { f.botOnInstanceMap = false; },
             [](ab::MapChangeFacts& f) { f.commanded = true; },
             [](ab::MapChangeFacts& f) { f.dungeonCrew = true; },
    };
    for (void (*edit)(ab::MapChangeFacts&) : edits)
    {
        ab::MapChangeFacts f = MapChange();
        edit(f);
        CHECK(!ab::ShouldFollowOutOfInstance(f));
    }
}

int main()
{
    TestAbandoned();
    TestGrace();
    TestOrphan();
    TestMapChange();
    std::printf("abandoned-instance policy: %d checks passed\n", checks);
    return 0;
}
