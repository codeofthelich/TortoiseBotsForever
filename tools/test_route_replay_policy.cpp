// RouteReplayPolicy.h: the replay asks the navmesh from the bot to points
// ahead (longest stretch first), walks the mesh answer only when it reaches
// a goal without an absurd detour, keeps the stored stretch otherwise.
// Mirrors ai/playerbot/RouteReplayPolicy.h (no server headers needed).
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_route_replay_policy.cpp -o /tmp/test_route_replay_policy && /tmp/test_route_replay_policy

#include "../ai/playerbot/RouteReplayPolicy.h"

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai;

namespace
{
    RouteReplayProbe Reached(float meshYd, float storedYd, bool last)
    {
        RouteReplayProbe probe;
        probe.reachable = true;
        probe.meshLengthYd = meshYd;
        probe.storedLengthYd = storedYd;
        probe.lastPoint = last;
        return probe;
    }
}

static void TestFullStretchWalks()
{
    // The common case: the mesh reaches the leg's last point on a sane line.
    CHECK(RouteReplayAcceptsProbe(Reached(120.0f, 110.0f, true)));
    CHECK(RouteReplayAcceptsProbe(Reached(110.0f, 110.0f, true)));
}

static void TestDetourHoldsTheStoredLine()
{
    // The mesh goes around something the stored route crosses (a jump down,
    // a gap): hold the stored stretch instead of the detour.
    CHECK(!RouteReplayAcceptsProbe(Reached(400.0f, 100.0f, true)));
    CHECK(!RouteReplayAcceptsProbe(Reached(3.0f * 100.0f + 1.0f, 100.0f, true)));
    // Exactly the ratio still walks: a player walks around.
    CHECK(RouteReplayAcceptsProbe(Reached(3.0f * 100.0f, 100.0f, true)));
}

static void TestStoredLegAirVerdict()
{
    // A ledge, bridge or stair under 15 yd walks; a point thousands of yards
    // up (a bad travel point) does not.
    CHECK(!StoredLegHangsInTheAir(59.5f + 10.0f, 59.5f));
    CHECK(!StoredLegHangsInTheAir(59.5f + kStoredLegMaxAirYd, 59.5f));
    CHECK(StoredLegHangsInTheAir(59.5f + kStoredLegMaxAirYd + 0.1f, 59.5f));
    CHECK(StoredLegHangsInTheAir(17478.0f, 59.5f));
    // No static surface under a dock, pier or water gap answers INVALID_HEIGHT:
    // that is a missing sample, not ground far below (Rageie at Rut'theran).
    CHECK(!StoredLegHangsInTheAir(26.2f, -200000.0f));
    CHECK(!StoredLegHangsInTheAir(26.2f, -100000.0f));
    // NaN is a missed lookup too.
    float const nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!StoredLegHangsInTheAir(26.2f, nan));
    CHECK(!StoredLegHangsInTheAir(nan, 26.2f));
    // Unified dispatch air verdict: flying bots, transport passengers and
    // points confirmed on a walkable navmesh floor are never refused; empty
    // sky without a floor is.
    CHECK(DispatchPointHangsInTheAir(false, false, 17478.0f, 59.5f, false));
    CHECK(!DispatchPointHangsInTheAir(true, false, 17478.0f, 59.5f, false));
    CHECK(!DispatchPointHangsInTheAir(false, true, 17478.0f, 59.5f, false));
    CHECK(!DispatchPointHangsInTheAir(false, false, 17478.0f, 59.5f, true));
    CHECK(!DispatchPointHangsInTheAir(false, false, 59.5f + 10.0f, 59.5f, false));
    CHECK(!DispatchPointHangsInTheAir(false, false, 26.2f, -200000.0f, false));
}

static void TestAirCutAtTheFirstFloatingPoint()
{
    // A stored leg [ground z 40, z 449, z 2763, end z 40] over ground at z 40:
    // only the highest point (z 2763) was tested once, so the cut kept the
    // z 449 point and the bot walked into the cliff below it. Asked in path
    // order, the cut lands on the first floating point (index 1): only the
    // head is left, so the dispatch refuses the move instead of walking it.
    std::vector<float> const leg = {40.0f, 449.0f, 2763.0f, 40.0f};
    float const ground = 40.0f;
    auto airborne = [&](std::size_t i)
    {
        return DispatchPointHangsInTheAir(false, false, leg[i], ground, false);
    };
    CHECK(FirstAirborneIndex(leg.size(), airborne) == 1);
    std::vector<float> const flat = {40.0f, 41.0f, 42.0f};
    CHECK(FirstAirborneIndex(flat.size(), [&](std::size_t i)
    {
        return DispatchPointHangsInTheAir(false, false, flat[i], ground, false);
    }) == flat.size());
    // The head is where the bot stands and is never asked; a floating end
    // point is cut at its own index.
    std::vector<float> const tailFloats = {449.0f, 40.0f, 449.0f};
    CHECK(FirstAirborneIndex(tailFloats.size(), [&](std::size_t i)
    {
        return DispatchPointHangsInTheAir(false, false, tailFloats[i], ground, false);
    }) == 2);
    // A head-only path and an empty path have nothing to walk.
    CHECK(FirstAirborneIndex(1, [&](std::size_t) { return true; }) == 1);
    CHECK(FirstAirborneIndex(0, [&](std::size_t) { return true; }) == 0);
}

static void TestUnreachableNeverWalks()
{
    RouteReplayProbe probe;
    CHECK(!RouteReplayAcceptsProbe(probe));
    probe = Reached(50.0f, 100.0f, false);
    probe.reachable = false;
    CHECK(!RouteReplayAcceptsProbe(probe));
}

static void TestDegenerateLengthsNeverWalk()
{
    CHECK(!RouteReplayAcceptsProbe(Reached(0.0f, 100.0f, true)));
    CHECK(!RouteReplayAcceptsProbe(Reached(50.0f, 0.0f, true)));
    CHECK(!RouteReplayAcceptsProbe(Reached(-5.0f, 100.0f, true)));
}

static void TestGoalsHalveTowardTheHead()
{
    // Eight points in the leg: last, then halved toward the head; the head
    // point itself (index 0) is never asked.
    std::vector<std::size_t> const goals = RouteReplayGoals(8);
    CHECK(goals.size() == 3);
    CHECK(goals[0] == 7);
    CHECK(goals[1] == 3);
    CHECK(goals[2] == 1);
    // Few points: only the last is asked, and only past the head.
    std::vector<std::size_t> two = RouteReplayGoals(2);
    CHECK(two.size() == 1);
    CHECK(two[0] == 1);
    CHECK(RouteReplayGoals(1).empty());
    CHECK(RouteReplayGoals(0).empty());
}

static void TestReplaySkipsWaterAndRewrites()
{
    CHECK(RouteReplayApplies(false, false));
    CHECK(!RouteReplayApplies(true, false)); // hazard rewrite keeps its shape
    CHECK(!RouteReplayApplies(false, true)); // water legs keep today's path
    CHECK(!RouteReplayApplies(true, true));
}

int main()
{
    std::cout << "Starting TortoiseBots route replay policy tests...\n";

    TestFullStretchWalks();
    std::cout << "  [PASS] full stretch walks\n";
    TestDetourHoldsTheStoredLine();
    std::cout << "  [PASS] detour holds the stored line\n";
    TestStoredLegAirVerdict();
    std::cout << "  [PASS] missing surface is no air verdict\n";
    TestAirCutAtTheFirstFloatingPoint();
    std::cout << "  [PASS] air cut takes the first floating point\n";
    TestUnreachableNeverWalks();
    std::cout << "  [PASS] unreachable never walks\n";
    TestDegenerateLengthsNeverWalk();
    std::cout << "  [PASS] degenerate lengths never walk\n";
    TestGoalsHalveTowardTheHead();
    std::cout << "  [PASS] goals halve toward the head\n";
    TestReplaySkipsWaterAndRewrites();
    std::cout << "  [PASS] replay skips water and rewrites\n";

    {
        // The Undercity hub slide: ground, then a vertical stored stretch, then the floor below.
        float const pts[][3] = { {1549, 255, 61.7f}, {1570.7f, 264.7f, 60.6f}, {1570.2f, 264.9f, 46.4f},
            {1567.8f, 266.1f, -24.5f}, {1561, 259.7f, -34.8f} };
        std::size_t const at = ai::FirstShaftIndex(5, [&](std::size_t i, float& x, float& y, float& z)
            { x = pts[i][0]; y = pts[i][1]; z = pts[i][2]; });
        if (at != 2) { std::cerr << "shaft cut at " << at << "\n"; return 1; }
        // Stairs (45 degrees), a walkable ramp and a short step stay walkable.
        if (ai::SegmentIsShaft(0, 0, 0, 6, 0, 6) || ai::SegmentIsShaft(0, 0, 0, 10, 0, 12) ||
            ai::SegmentIsShaft(0, 0, 0, 0.5f, 0, 2.0f))
        { std::cerr << "walkable segment called a shaft\n"; return 1; }
        std::size_t const none = ai::FirstShaftIndex(2, [&](std::size_t i, float& x, float& y, float& z)
            { x = i * 10.0f; y = 0; z = i * 8.0f; });
        if (none != 2) { std::cerr << "ramp cut\n"; return 1; }
    }
    std::cout << "  [PASS] a sheer shaft segment cuts the walk\n";

    {
        // Real spiral stairs on a live navmesh path (SFK 87.5 -> 94.0 over a tight
        // horizontal turn) pass, while non-navmesh stored legs still cut them and
        // large drops (SFK 76.2 -> 0.0 or 5.5, Undercity 60.6 -> 46.4) still stop.
        CHECK(ai::SegmentIsShaft(-136.4f, 2169.1f, 87.5f, -137.4f, 2170.1f, 94.0f, false));
        CHECK(!ai::SegmentIsShaft(-136.4f, 2169.1f, 87.5f, -137.4f, 2170.1f, 94.0f, true));
        CHECK(ai::SegmentIsShaft(-276.5f, 2292.9f, 76.2f, -276.5f, 2294.9f, 0.0f, true));
        CHECK(ai::SegmentIsShaft(-276.5f, 2292.9f, 76.2f, -276.5f, 2294.9f, 5.5f, true));
        CHECK(ai::SegmentIsShaft(1570.7f, 264.7f, 60.6f, 1570.2f, 264.9f, 46.4f, true));

        float const stairAndTail[][3] = {
            {-136.4f, 2169.1f, 87.5f},
            {-137.4f, 2170.1f, 94.0f},
            {-137.5f, 2170.2f, 76.0f}
        };
        std::size_t const cutTail = ai::FirstShaftIndex(3, [&](std::size_t i, float& x, float& y, float& z)
            { x = stairAndTail[i][0]; y = stairAndTail[i][1]; z = stairAndTail[i][2]; }, 2);
        CHECK(cutTail == 2);
        std::size_t const stairOk = ai::FirstShaftIndex(2, [&](std::size_t i, float& x, float& y, float& z)
            { x = stairAndTail[i][0]; y = stairAndTail[i][1]; z = stairAndTail[i][2]; }, 2);
        CHECK(stairOk == 2);
    }
    std::cout << "  [PASS] navmesh stair segments pass while shafts still stop\n";

    {
        // Shaft refusal back-off: same destination + origin cell backs off for
        // kShaftRefusalMs, expires afterwards, and does not block a different
        // destination or moved origin.
        ai::ShaftRefusal r = ai::ShaftRefusalFor(33, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 1000u);
        CHECK(ai::ShaftRefusalActive(r, 33, -276.3f, 2292.7f, 0.2f, -276.5f, 2292.9f, 76.2f, 1000u + ai::kShaftRefusalMs - 1));
        CHECK(!ai::ShaftRefusalActive(r, 33, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 1000u + ai::kShaftRefusalMs));
        CHECK(!ai::ShaftRefusalActive(r, 33, -270.0f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 2000u));
        CHECK(!ai::ShaftRefusalActive(r, 33, -276.5f, 2292.9f, 0.0f, -270.0f, 2292.9f, 76.2f, 2000u));
        CHECK(!ai::ShaftRefusalActive(r, 34, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 2000u));

        // Wrap-safe uint32 timing across UINT32_MAX rollover.
        ai::ShaftRefusal wrap = ai::ShaftRefusalFor(33, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 0xFFFFFF00u);
        CHECK(ai::ShaftRefusalActive(wrap, 33, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 0x00000100u));
        CHECK(!ai::ShaftRefusalActive(wrap, 33, -276.5f, 2292.9f, 0.0f, -276.5f, 2292.9f, 76.2f, 0x00002000u));
    }
    std::cout << "  [PASS] shaft refusal back-off\n";

    std::cout << "All TortoiseBots route replay policy tests passed.\n";
    return 0;
}
