#include "../ai/playerbot/policy/move/BotSwimPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace ai::BotSwimPolicy;

namespace
{
    constexpr float kClose = 1e-4f;
    // The core's default collision height (DEFAULT_COLLISION_HEIGHT), which the snapshot's drowning check and the liquid bands use.
    constexpr float kBody = 2.03f;
}

// The float depth follows the body height, with a floor and a cap; the head stays out of the water (the depth is under the collision
// height the core uses for its UNDER_WATER band) and under the snapshot's drowning height.
static void TestSwimDepthKeepsHeadOut()
{
    CHECK(std::fabs(SwimDepth(kBody) - kBody * 0.6f) < kClose);
    CHECK(SwimDepth(kBody) < kBody);
    CHECK(SwimDepth(kBody) < 2.03f);
    // A short body is raised to the minimum.
    CHECK(std::fabs(SwimDepth(0.5f) - kSwimMinDepth) < kClose);
    // A tall body is capped.
    CHECK(std::fabs(SwimDepth(3.0f) - kSwimMaxDepth) < kClose);
    CHECK(SwimDepth(3.0f) < 2.03f);
    // Never under the minimum, never over the cap.
    CHECK(SwimDepth(0.0f) == kSwimMinDepth);
    CHECK(SwimDepth(100.0f) == kSwimMaxDepth);
}

// The swim z sits one float depth under the surface, so it lies above the floor of a deep pool: a goal there is not under the lake
// bed. Shallow water is waded, not swum.
static void TestDeepWaterAndSwimZ()
{
    CHECK(std::fabs(SwimZ(10.0f, kBody) - (10.0f - kBody * 0.6f)) < kClose);
    // A 2.1 yd pool is deep; the swim z floats above its floor.
    CHECK(IsDeep(10.0f, 7.9f, kBody));
    CHECK(SwimZ(10.0f, kBody) > 7.9f);
    // A 1.5 yd pool is waded on the floor.
    CHECK(!IsDeep(10.0f, 8.5f, kBody));
    // Exactly one body deep is not deep (the core still reports IN_WATER there).
    CHECK(!IsDeep(10.0f, 10.0f - kBody, kBody));
    CHECK(IsDeep(10.0f, 10.0f - kBody - 0.01f, kBody));
    // A floor above the surface is dry land, never deep water.
    CHECK(!IsDeep(0.0f, 5.0f, kBody));
}

// A bot left on the navmesh's water polygon stands on the surface: it is settled down to the swim z, and a route point on the
// surface is lowered. A point already at the swim z is left alone.
static void TestNeverStandsOnTheWater()
{
    float const level = 10.0f;
    float const swimZ = SwimZ(level, kBody);
    // Standing on top of the water.
    CHECK(NeedsSettle(level, swimZ));
    CHECK(RoutePointNeedsLowering(level, swimZ));
    // A route point a hand's width over the swim z is lowered; one already there is not lowered twice.
    CHECK(RoutePointNeedsLowering(swimZ + 0.06f, swimZ));
    CHECK(!RoutePointNeedsLowering(swimZ + 0.04f, swimZ));
    CHECK(!RoutePointNeedsLowering(swimZ, swimZ));
    // A point under the swim z (a dive to the lake bed) keeps its depth.
    CHECK(!RoutePointNeedsLowering(level - 2.0f, swimZ));
}

// A bot that walked down to the lake floor comes up before it drowns; one already floating is left alone. The tolerance is a hard
// boundary either way.
static void TestSurfacesForBreath()
{
    float const level = 10.0f;
    float const swimZ = SwimZ(level, kBody);
    // On the floor.
    CHECK(NeedsSettle(7.0f, swimZ));
    // Already floating.
    CHECK(!NeedsSettle(swimZ, swimZ));
    CHECK(!NeedsSettle(swimZ + 0.5f, swimZ));
    // Exactly the tolerance, above and below it.
    CHECK(!NeedsSettle(9.0f, 8.25f));
    CHECK(NeedsSettle(9.0f, 8.24f));
}

// An ask well above the surface is for a bridge, pier or ledge over the water, not a goal in it.
static void TestAskedFromAboveIsNotAWaterGoal()
{
    CHECK(!AskedFromAbove(10.0f, 10.0f));
    CHECK(!AskedFromAbove(12.9f, 10.0f));
    CHECK(!AskedFromAbove(13.0f, 10.0f));
    CHECK(AskedFromAbove(13.1f, 10.0f));
    // A bridge over a pool at z = 0.
    CHECK(AskedFromAbove(5.0f, 0.0f));
}

// A goal well under the swim depth is a dive only when it differs from the bot's own level: an object or creature on the lake
// floor is dived for, while a walk step at the bot's own z (or a wander point) swims so the bot comes back up.
static void TestPurposefulDives()
{
    float const swimZ = 9.0f;
    // An object on the floor, from the surface.
    CHECK(IsPurposefulDive(7.4f, swimZ, swimZ));
    // A walk step at the bot's own lowered z: swim, do not stay down.
    CHECK(!IsPurposefulDive(7.4f, 7.4f, swimZ));
    // A surface ask and a point at the swim z both swim.
    CHECK(!IsPurposefulDive(10.0f, swimZ, swimZ));
    CHECK(!IsPurposefulDive(swimZ, swimZ, swimZ));
    // Exactly the dive margin under the swim z is not yet a dive.
    CHECK(!IsPurposefulDive(swimZ - kDiveMargin, swimZ, swimZ));
    // Exactly the dive margin from the bot's own level is not a dive either.
    CHECK(!IsPurposefulDive(swimZ - 2.0f, swimZ - 0.5f, swimZ));
    // Deep enough but too close to the bot's own level: not a dive.
    CHECK(!IsPurposefulDive(7.4f, 8.8f, swimZ));
}

// A lowered point next to a bank can put the leg through the slope; the caller restores it.
static void TestLoweredLegsRestoreWhenUnderTheBank()
{
    // Ground at 9.0 in front of a bank: a sample at 8.5 runs through it.
    CHECK(UnderGround(8.5f, 9.0f));
    // At the limit and above it the leg is clear.
    CHECK(!UnderGround(9.0f - kRouteGroundSlack, 9.0f));
    CHECK(!UnderGround(8.8f, 9.0f));
    CHECK(!UnderGround(9.5f, 9.0f));
}

// A follower settles only where it stays inside its 3D follow range, margin included; otherwise the generator would pull it back
// to the surface at the leader's next step and the settle would repeat.
static void TestFollowSettleKeepsRange()
{
    CHECK(SettleKeepsFollowRange(0.0f, 0.0f, 0.0f, 5.0f));
    CHECK(SettleKeepsFollowRange(4.0f, 0.0f, 0.0f, 5.0f));
    // Exactly the margin-reduced range is out (strict).
    CHECK(!SettleKeepsFollowRange(4.5f, 0.0f, 0.0f, 5.0f));
    // The vertical part counts.
    CHECK(SettleKeepsFollowRange(2.0f, 1.0f, 1.218f, 8.0f));
    CHECK(!SettleKeepsFollowRange(4.0f, 0.0f, 2.5f, 5.0f));
    // A range at or under the margin has no room to settle at all.
    CHECK(!SettleKeepsFollowRange(0.0f, 0.0f, 0.0f, kFollowRangeMargin));
    CHECK(!SettleKeepsFollowRange(0.0f, 0.0f, 0.0f, 0.4f));
}

// The goal z a move takes: shallow water and an ask above the surface keep the ask; a deliberate dive keeps its depth; a plan
// point on the pool floor (a run move or pull, purposeful false) swims at the surface.
static void TestSwimGoalZ()
{
    float const level = 10.0f;
    float const swimZ = SwimZ(level, kBody);
    // A pool point 9 yd down (the BFD plan's pool floor): too deep to wade, not a dive the run asked for: swim.
    CHECK(std::fabs(SwimGoalZ(1.0f, level, 1.0f, kBody, swimZ, false) - swimZ) < kClose);
    // A deliberate dive for an object on the floor keeps its z.
    CHECK(std::fabs(SwimGoalZ(7.0f, level, 1.0f, kBody, swimZ, true) - 7.0f) < kClose);
    // The same point without purpose is a swim.
    CHECK(std::fabs(SwimGoalZ(7.0f, level, 1.0f, kBody, swimZ, false) - swimZ) < kClose);
    // Shallow water is waded on the floor, whatever the ask.
    CHECK(std::fabs(SwimGoalZ(9.0f, level, 8.5f, kBody, 9.0f, false) - 9.0f) < kClose);
    // An ask above the surface is a deck or a ledge, not a water goal.
    CHECK(std::fabs(SwimGoalZ(14.0f, level, 1.0f, kBody, swimZ, false) - 14.0f) < kClose);
    // The surface ask itself (a pool point at the water level) swims a body's depth under.
    CHECK(std::fabs(SwimGoalZ(level, level, 1.0f, kBody, swimZ, false) - swimZ) < kClose);
    // A dive that is not deep enough to count as one swims anyway.
    CHECK(std::fabs(SwimGoalZ(swimZ - 1.0f, level, 1.0f, kBody, swimZ, true) - swimZ) < kClose);
}

// A follower settles in deep water only while it stays inside its follow range, unless it is under water and must surface.
static void TestShouldSettle()
{
    float const level = 10.0f;
    float const swimZ = SwimZ(level, kBody);
    // In range and off its swim z: settle.
    CHECK(ShouldSettle(true, false, level, swimZ, 1.0f, 0.0f, 0.0f, 8.0f, false));
    // Out of range by the leader's next step: the follow generator owns it, no settle.
    CHECK(!ShouldSettle(true, false, level, swimZ, 9.0f, 0.0f, 0.0f, 8.0f, false));
    // The breath timer overrides the range: a bot under water comes up wherever it is.
    CHECK(ShouldSettle(true, false, level, swimZ, 9.0f, 0.0f, 0.0f, 8.0f, true));
    // Already at its swim z: nothing to do.
    CHECK(!ShouldSettle(true, false, swimZ, swimZ, 0.0f, 0.0f, 0.0f, 8.0f, true));
    // Shallow water: no settle.
    CHECK(!ShouldSettle(false, false, level, swimZ, 0.0f, 0.0f, 0.0f, 8.0f, true));
    // A moving bot is left to the generator.
    CHECK(!ShouldSettle(true, true, level, swimZ, 0.0f, 0.0f, 0.0f, 8.0f, true));
}

// In combat the settle is only for a bot under water whose breath timer runs out; a bot with water breathing (the core's -1) cannot
// drown and is never surfaced out of its fight.
static void TestCombatSettleNeedsLowBreath()
{
    CHECK(CombatSettleAllowed(false, false, -1));      // no fight: the follow settle keeps its own rules
    CHECK(CombatSettleAllowed(false, true, 5000));
    CHECK(!CombatSettleAllowed(true, false, 5000));    // a fight on dry ground: never
    CHECK(!CombatSettleAllowed(true, true, -1));       // water breathing: no timer, no drowning
    CHECK(!CombatSettleAllowed(true, true, kCombatBreathLowMs)); // exactly the threshold: not yet
    CHECK(CombatSettleAllowed(true, true, kCombatBreathLowMs - 1));
    CHECK(CombatSettleAllowed(true, true, 0));
    CHECK(!CombatSettleAllowed(true, false, 0));       // under water only
}

// The breath watchdog: under water with the breath below the low line starts a surfacing; the timer full again (the core's -1) or
// a minute spent ends it; a timed-out ascent leaves a retry window of normal movement; a disabled timer is surfaced after the
// unknown-timer wait, never before.
static void TestBreathWatchdog()
{
    using Watch = BreathWatch;
    std::uint32_t underwater = 0, surface = 0, retry = 0;
    // Under water with 30 s of breath: nothing to do.
    CHECK(BreathWatchStep(true, 30000, 1000, underwater, surface, retry) == Watch::None);
    CHECK(underwater == 1000);
    CHECK(surface == 0);
    // Exactly the low line is not yet low; one ms under it starts the surfacing.
    CHECK(BreathWatchStep(true, kBreathLowMs, 2000, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(true, kBreathLowMs - 1, 3000, underwater, surface, retry) == Watch::Surface);
    CHECK(surface == 3000);
    // Still under water on the way up: hold, never a second log.
    CHECK(BreathWatchStep(true, 5000, 4000, underwater, surface, retry) == Watch::Hold);
    CHECK(surface == 3000);
    // At the surface the timer refills: hold until the core stops it (full = -1), then resume.
    CHECK(BreathWatchStep(false, 20000, 5000, underwater, surface, retry) == Watch::Hold);
    CHECK(underwater == 0);
    CHECK(BreathWatchStep(false, -1, 6000, underwater, surface, retry) == Watch::End);
    CHECK(surface == 0);
    // Normal ticks afterwards do nothing.
    CHECK(BreathWatchStep(false, -1, 7000, underwater, surface, retry) == Watch::None);

    // A bot that cannot reach air is given back after one minute, then gets a retry window before the watchdog may take it again.
    underwater = 0;
    surface = 0;
    retry = 0;
    CHECK(BreathWatchStep(true, 1000, 10000, underwater, surface, retry) == Watch::Surface);
    CHECK(BreathWatchStep(true, 0, 10000 + kBreathSurfaceMaxMs - 1, underwater, surface, retry) == Watch::Hold);
    CHECK(BreathWatchStep(true, 0, 10000 + kBreathSurfaceMaxMs, underwater, surface, retry) == Watch::End);
    CHECK(surface == 0);
    CHECK(retry == 10000 + kBreathSurfaceMaxMs);
    CHECK(BreathWatchStep(true, 0, 10000 + kBreathSurfaceMaxMs + 1, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(true, 0, 10000 + kBreathSurfaceMaxMs + kBreathRetryMs - 1, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(true, 0, 10000 + kBreathSurfaceMaxMs + kBreathRetryMs, underwater, surface, retry) == Watch::Surface);

    // A disabled timer: surfaced only after the unknown-timer wait under water; a known timer uses the low line at once.
    underwater = 0;
    surface = 0;
    retry = 0;
    CHECK(BreathWatchStep(true, -1, 100, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(true, -1, 100 + kBreathUnknownMs - 1, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(true, -1, 100 + kBreathUnknownMs, underwater, surface, retry) == Watch::Surface);
    // Leaving the water before the wait resets the clock.
    underwater = 0;
    surface = 0;
    retry = 0;
    CHECK(BreathWatchStep(true, -1, 1000, underwater, surface, retry) == Watch::None);
    CHECK(BreathWatchStep(false, -1, 2000, underwater, surface, retry) == Watch::None);
    CHECK(underwater == 0);
    CHECK(BreathWatchStep(true, -1, 3000, underwater, surface, retry) == Watch::None);
    CHECK(underwater == 3000);

    // The trigger's read agrees with the rule, without advancing the clock, and honours the retry window.
    CHECK(!BreathWatchDue(false, 30000, 1000, 0, 0, 0));
    CHECK(BreathWatchDue(true, 19999, 1000, 1000, 0, 0));
    CHECK(!BreathWatchDue(true, 20000, 1000, 1000, 0, 0));
    CHECK(BreathWatchDue(true, -1, 100 + kBreathUnknownMs, 100, 0, 0));
    CHECK(!BreathWatchDue(true, -1, 100 + kBreathUnknownMs - 1, 100, 0, 0));
    CHECK(BreathWatchDue(true, 60000, 100, 0, 1, 0));
    CHECK(!BreathWatchDue(true, 1000, 5000, 1000, 0, 4000));
    CHECK(BreathWatchDue(true, 1000, 5000 + kBreathRetryMs, 1000, 0, 5000));

    // The seen row: every bot the trigger reaches under water, whatever its breath, at most once per window.
    CHECK(BreathSeenDue(true, 1000, 0));                     // the first sight writes at once
    CHECK(!BreathSeenDue(true, 1000 + kBreathSeenMs - 1, 1000));
    CHECK(BreathSeenDue(true, 1000 + kBreathSeenMs, 1000));  // the window is spent
    CHECK(!BreathSeenDue(false, 600000, 1000));              // out of the water: no row (and no clock spent)
}

// The live rows of the breath watch (BFD, bot_events BreathWatchSeen, every one of them deep=0 because the depth probe read no map
// grid in a model-only dungeon): a bot under water with the breath the row shows. The decision functions (what the trigger and the
// action call) must be due for 19.4 s and below, quiet above, and the surfacing must aim above the bot, never at ground level 0.
static void TestBreathWatchLiveFacts()
{
    // Live rows: breath in ms of a living human-race bot under water, in the order the run saw them.
    std::int32_t const due[] = { 19453, 7539, 5327, 4184, 801, 684, 289, 253 };
    std::int32_t const quiet[] = { 59960, 58995, 49906, 34213, 29427, 26077, 25521, 20000 };
    for (std::int32_t breath : due)
        CHECK(BreathWatchDue(true, breath, 100000, 40000, 0, 0));
    for (std::int32_t breath : quiet)
        CHECK(!BreathWatchDue(true, breath, 100000, 40000, 0, 0));
    // One bot walked through: 60 s of air, fine at 34 s, due at 19.4 s, surfaced by the action's own step.
    std::uint32_t underwater = 0, surface = 0, retry = 0;
    CHECK(BreathWatchStep(true, 59960, 1000, underwater, surface, retry) == BreathWatch::None);
    CHECK(BreathWatchStep(true, 34213, 26000, underwater, surface, retry) == BreathWatch::None);
    CHECK(BreathWatchStep(true, 19453, 41000, underwater, surface, retry) == BreathWatch::Surface);
    CHECK(BreathWatchStep(true, 7539, 53000, underwater, surface, retry) == BreathWatch::Hold);

    // The move aims one yard over the surface when the surface is known, else well above the bot; never below the bot.
    CHECK(SurfaceTargetZ(true, -48.0f, -61.0f) == -47.0f);
    CHECK(SurfaceTargetZ(false, 0.0f, -61.0f) == -53.0f);
    CHECK(SurfaceTargetZ(false, 0.0f, -61.0f) > -61.0f);
    // A pool read the way the core reads it: surface -48, floor -66, collision height 2.03: deep, and a bot at -61 is 13 yd down.
    CHECK(IsDeep(-48.0f, -66.0f, 2.03128f));
}

// A surfacing that cannot end is dropped by the order queue's reader: the action that owns the flag does not run while the bot is
// dead (the dead engine has no dungeon strategy) or its move is refused (stunned, rooted, feared), so the flag would freeze the
// queued orders forever. Dead, out of the water, or the minute spent is stale; a surfacing still in the water keeps its hold.
static void TestBreathSurfaceStale()
{
    // Not surfacing: nothing to drop, whatever the bot's state.
    CHECK(!BreathSurfaceStale(false, false, 5000, 0));
    CHECK(!BreathSurfaceStale(true, true, 5000, 0));
    // A live bot still in the water is surfacing: the hold lasts until the timer is full (the action ends it) or the minute.
    CHECK(!BreathSurfaceStale(true, true, 1000, 1000));
    CHECK(!BreathSurfaceStale(true, true, 1000 + kBreathSurfaceMaxMs - 1, 1000));
    // One ms short of the minute is not stale; the minute itself is (the action may not run to end it).
    CHECK(BreathSurfaceStale(true, true, 1000 + kBreathSurfaceMaxMs, 1000));
    // A dead bot is stale at once: its engine never runs the surfacing action again.
    CHECK(BreathSurfaceStale(false, true, 1000, 1000));
    CHECK(BreathSurfaceStale(false, false, 1000, 1000));
    // Out of the water is stale too: the surfacing has no water left to surface from.
    CHECK(BreathSurfaceStale(true, false, 1000, 1000));
    // The elapsed read is wrap-safe like the watchdog's own clock.
    CHECK(!BreathSurfaceStale(true, true, 999, 0xFFFFFF00u));
    CHECK(BreathSurfaceStale(true, true, 0xFFFFFF00u + kBreathSurfaceMaxMs, 0xFFFFFF00u));
}

// A route is launched one walk/swim leg at a time: a dry leg ends at the shore, the water leg takes the whole deep-water
// stretch, and an immediate dry->water start takes the water leg (a one-point dry prefix has no segment to move).
static void TestRouteLegSplitting()
{
    {
        RouteLeg const leg = FirstRouteLeg({ false, false, false });
        CHECK(!leg.swim && leg.end == 2);
    }
    {
        RouteLeg const leg = FirstRouteLeg({ false, false, true, true, false });
        CHECK(!leg.swim && leg.end == 1);
    }
    {
        RouteLeg const leg = FirstRouteLeg({ false, true, true, false });
        CHECK(leg.swim && leg.end == 2);
    }
    {
        RouteLeg const leg = FirstRouteLeg({ true, true, true, false });
        CHECK(leg.swim && leg.end == 3); // swims to the first dry shore point
    }
    {
        RouteLeg const leg = FirstRouteLeg({ true, false, false });
        CHECK(leg.swim && leg.end == 1); // immediate water->shore transition swims to the shore
    }
    {
        RouteLeg const leg = FirstRouteLeg({ false, true });
        CHECK(leg.swim && leg.end == 1);
    }
    {
        RouteLeg const leg = FirstRouteLeg({ true, false, true });
        CHECK(leg.swim && leg.end == 1); // stops on the shore point, not across it
    }
}

// Wading in shallow water walks even though the core already reports the feet in water; deep water swims, at its surface too; a
// liquid without a water read keeps the core's in-water bits.
static void TestShouldSwimFollowsDepth()
{
    // Shallow water, feet in it: walk.
    CHECK(!ShouldSwim(true, 10.0f, 9.0f, kBody, true, false));
    // Deep water, in it or at its surface: swim.
    CHECK(ShouldSwim(true, 10.0f, 5.0f, kBody, true, false));
    CHECK(ShouldSwim(true, 10.0f, 5.0f, kBody, false, false));
    // Head under water always swims.
    CHECK(ShouldSwim(true, 10.0f, 9.0f, kBody, true, true));
    // The swim state follows the same depth as the swim exit: water shallower than a body but where the floating bot clears the
    // floor swims (a tall tauren crossing a lake of middling depth stays swimming); where its feet reach the floor it wades.
    float const tall = 2.9f;
    CHECK(!IsDeep(10.0f, 7.5f, tall));
    CHECK(ShouldSwim(true, 10.0f, 7.5f, tall, true, false));
    CHECK(!ShouldSwim(true, 10.0f, SwimZ(10.0f, tall), tall, true, false));
    CHECK(ShouldSwim(true, 10.0f, 8.5f, kBody, true, false) == !FeetReachFloor(10.0f, 8.5f, kBody));
    // No usable read (lava, slime, no floor depth): the core's bits decide.
    CHECK(ShouldSwim(false, 0.0f, 0.0f, kBody, true, false));
    CHECK(!ShouldSwim(false, 0.0f, 0.0f, kBody, false, false));
    CHECK(ShouldSwim(true, 10.0f, 10.0f, kBody, true, false));
}

// Leaving deep water, the swim leg ends where the feet of a bot at its swim z reach the rising floor: still in the water, and below
// the first walk point of a steep bank.
static void TestSwimExitWhereFeetReachFloor()
{
    float const swimZ = SwimZ(10.0f, kBody);
    CHECK(!FeetReachFloor(10.0f, swimZ - 0.1f, kBody));
    CHECK(FeetReachFloor(10.0f, swimZ, kBody));
    CHECK(FeetReachFloor(10.0f, 10.5f, kBody));
    // The exit lies in water the bot no longer counts as deep, so the walk leg takes over there.
    CHECK(!IsDeep(10.0f, swimZ, kBody));
    CHECK(swimZ < 10.0f);
}

// The climb up a bank is put on the ground only where the straight segment leaves it by more than the slack.
static void TestClimbFollowsTheGround()
{
    CHECK(!ClimbLeavesGround(10.0f, 10.0f));
    CHECK(!ClimbLeavesGround(10.0f, 10.0f + kClimbOffGround - 0.01f));
    CHECK(ClimbLeavesGround(10.0f, 10.0f + kClimbOffGround + 0.01f));
    CHECK(ClimbLeavesGround(10.0f, 10.0f - kClimbOffGround - 0.01f));
    // The refinement narrows a 0.5 yd step to a few centimetres.
    CHECK(kSwimExitStep / float(1 << kSwimExitRefineSteps) < 0.05f);
}

int main()
{
    TestSwimDepthKeepsHeadOut();
    TestDeepWaterAndSwimZ();
    TestShouldSwimFollowsDepth();
    TestSwimExitWhereFeetReachFloor();
    TestClimbFollowsTheGround();
    TestNeverStandsOnTheWater();
    TestSurfacesForBreath();
    TestAskedFromAboveIsNotAWaterGoal();
    TestPurposefulDives();
    TestSwimGoalZ();
    TestLoweredLegsRestoreWhenUnderTheBank();
    TestRouteLegSplitting();
    TestFollowSettleKeepsRange();
    TestShouldSettle();
    TestCombatSettleNeedsLowBreath();
    TestBreathWatchdog();
    TestBreathWatchLiveFacts();
    TestBreathSurfaceStale();
    std::cout << "bot swim policy: all tests passed\n";
    return 0;
}
