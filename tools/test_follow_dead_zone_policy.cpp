// Standalone test for the shared follow dead zone
// (ai/playerbot/FollowDeadZonePolicy.h): every follow mover uses the same
// 5 yd floor (or a wider configured follow range), and "update follow"
// measures it from the formation slot when one is known.

#include "../ai/playerbot/FollowDeadZonePolicy.h"
#include "../ai/playerbot/FormationStationPolicy.h"
#include "../ai/playerbot/DungeonFollowHoldPolicy.h"
#include "../ai/playerbot/DungeonFollowStallPolicy.h"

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
    // The floor is the historic 5 yd "update follow" dead zone; a wider
    // follow range raises it.
    CHECK(kFollowDeadZoneYd == 5.0f);
    CHECK(FollowDeadZoneForRange(1.5f) == 5.0f);
    CHECK(FollowDeadZoneForRange(4.0f) == 5.0f);
    CHECK(FollowDeadZoneForRange(5.0f) == 5.0f);
    CHECK(FollowDeadZoneForRange(25.0f) == 25.0f);
    CHECK(FollowDeadZoneForRange(std::nanf("")) == 5.0f);

    CHECK(FollowWithinDeadZone(4.9f, 1.5f));
    CHECK(FollowWithinDeadZone(5.0f, 1.5f));
    CHECK(!FollowWithinDeadZone(5.1f, 1.5f));
    CHECK(FollowWithinDeadZone(25.0f, 25.0f));
    CHECK(!FollowWithinDeadZone(25.1f, 25.0f));
    CHECK(!FollowWithinDeadZone(std::nanf(""), 1.5f));

    // With a formation slot the dead zone is measured to the slot, so an
    // outer slot beyond 5 yd from the leader does not fire "update follow".
    CHECK(FollowInPlace(8.0f, 0.5f, true, 4.0f));
    CHECK(!FollowInPlace(8.0f, 5.1f, true, 4.0f));
    CHECK(FollowInPlace(4.9f, 99.0f, false, 4.0f));
    CHECK(!FollowInPlace(5.1f, 0.0f, false, 4.0f));

    // Formation station reach uses the same dead zone margin; the dungeon
    // pack hold starts and releases far outside it.
    CHECK(kFormationStationOwnYd == kFollowDeadZoneYd);
    CHECK(FormationStationInReach(12.0f, 8.0f)); // 8 + 5
    CHECK(!FormationStationInReach(13.1f, 8.0f));
    CHECK(UseDungeonFollowHold(true, true, false, false, 30.1f));
    CHECK(kDungeonFollowHoldReleaseDistanceYd > kFollowDeadZoneYd);

    // The stall gate never fires inside the shared dead zone. A 1.5 yd
    // open-world follow range plus its 3 yd slack is 4.5, which used to be
    // narrower than the 5 yd update-follow dead zone; the shared floor wins.
    CHECK(FollowWithinDeadZone(4.6f, 1.5f + kDungeonFollowStallSlackYd));
    CHECK(FollowWithinDeadZone(5.0f, 1.5f + kDungeonFollowStallSlackYd));
    CHECK(!FollowWithinDeadZone(5.1f, 1.5f + kDungeonFollowStallSlackYd));
    // In a dungeon (4 yd range) the 7 yd stall slack still exceeds the floor.
    CHECK(FollowWithinDeadZone(7.0f, 4.0f + kDungeonFollowStallSlackYd));
    CHECK(!FollowWithinDeadZone(7.1f, 4.0f + kDungeonFollowStallSlackYd));

    // The open-world stall watch observes the same floor: 4.6 yd behind with
    // a 1.5 yd follow range is in place and never latches a rescue.
    {
        DungeonFollowStallWatch watch;
        bool rescuing = false;
        for (std::uint32_t t = 0; t <= 6000; t += 100)
            rescuing = watch.Observe(t, 0.0f, 0.0f, 4.6f, 1.5f, false);
        CHECK(!rescuing);
        CHECK(!watch.rescuing);
    }
    {
        DungeonFollowStallWatch watch;
        bool rescuing = false;
        for (std::uint32_t t = 0; t <= 2100; t += 100)
            rescuing = watch.Observe(t, 0.0f, 0.0f, 5.1f, 1.5f, false);
        CHECK(rescuing);
    }

    std::printf("All %d follow dead zone policy checks passed.\n", checks);
    return 0;
}
