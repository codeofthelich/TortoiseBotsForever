// Standalone test of the thrown-flight decision (forever/src/host/TbThrownPure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_thrown.cpp -o /tmp/test_thrown && /tmp/test_thrown
// Failing case first: a knockback off a ledge reports one Land with the apex and the landing z, and nothing more.
#include "forever/src/host/TbThrownPure.h"

#include <cstdio>

namespace kb = TortoiseBots::kb;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static kb::Sample Air(unsigned map, int instance, float x, float y, float z, unsigned now, unsigned remaining)
{
    kb::Sample s;
    s.effectMotion = true;
    s.splineDone = false;
    s.mapId = map;
    s.instanceId = instance;
    s.x = x;
    s.y = y;
    s.z = z;
    s.nowMs = now;
    s.remainingMs = remaining;
    return s;
}

static kb::Sample Ground(unsigned map, int instance, float x, float y, float z, unsigned now)
{
    kb::Sample s;
    s.effectMotion = false;
    s.splineDone = true;
    s.mapId = map;
    s.instanceId = instance;
    s.x = x;
    s.y = y;
    s.z = z;
    s.nowMs = now;
    return s;
}

static bool Dry() { return false; }
static bool Wet() { return true; }

static void knockback_off_ledge_lands_once_with_apex()
{
    kb::State state;
    // z 10, 13.5, 9 flying 20 yd, then the spline done at z -12 two yards further.
    kb::Step s = kb::Observe(state, Air(1, 0, 100.0f, 100.0f, 10.0f, 1000, 700), Dry);
    CHECK(s.kind == kb::Kind::Start);
    CHECK(s.apexZ == 10.0f);
    s = kb::Observe(state, Air(1, 0, 111.0f, 100.0f, 13.5f, 1050, 650), Dry);
    CHECK(s.kind == kb::Kind::Flying);
    s = kb::Observe(state, Air(1, 0, 118.0f, 100.0f, 9.0f, 1100, 500), Dry);
    CHECK(s.kind == kb::Kind::Flying);
    s = kb::Observe(state, Ground(1, 0, 120.0f, 100.0f, -12.0f, 1500), Dry);
    CHECK(s.kind == kb::Kind::Land);
    CHECK(s.apexZ == 13.5f);
    CHECK(s.landZ == -12.0f);
    CHECK(s.chargesFall);
    // exactly once
    s = kb::Observe(state, Ground(1, 0, 120.0f, 100.0f, -12.0f, 1550), Dry);
    CHECK(s.kind == kb::Kind::None);
}

static void TestNoLandWithoutStart()
{
    kb::State state;
    CHECK(kb::Observe(state, Ground(1, 0, 5.0f, 5.0f, 5.0f, 1000), Dry).kind == kb::Kind::None);
    kb::Sample halfWay = Ground(1, 0, 5.0f, 5.0f, 5.0f, 1050);
    halfWay.splineDone = false;
    CHECK(kb::Observe(state, halfWay, Dry).kind == kb::Kind::None);
}

static void TestRefreshNeverLowers()
{
    kb::State state;
    kb::Step s = kb::Observe(state, Air(1, 0, 10.0f, 10.0f, 10.0f, 1000, 500), Dry);
    CHECK(s.kind == kb::Kind::Start);
    CHECK(s.jumpUntilMs == 2500);
    s = kb::Observe(state, Air(1, 0, 11.0f, 10.0f, 11.0f, 1100, 100), Dry);
    CHECK(s.kind == kb::Kind::Flying);
    CHECK(s.jumpUntilMs == 2500);           // 1100 + 100 + 1000 is lower: the old deadline stays
    s = kb::Observe(state, Air(1, 0, 12.0f, 10.0f, 12.0f, 1200, 2000), Dry);
    CHECK(s.jumpUntilMs == 4200);           // a longer flight raises it
    s = kb::Observe(state, Ground(1, 0, 12.0f, 10.0f, -1.0f, 1300), Dry);
    CHECK(s.kind == kb::Kind::Land);
}

// A thrown flight that ends because the spline is done while the generator is still EFFECT_MOTION.
static void TestSplineDoneEnds()
{
    kb::State state;
    CHECK(kb::Observe(state, Air(1, 0, 3.0f, 3.0f, 3.0f, 10, 1000), Dry).kind == kb::Kind::Start);
    kb::Sample ended = Ground(1, 0, 3.5f, 3.0f, 2.0f, 20);
    ended.effectMotion = true;                 // generator still EFFECT_MOTION, the spline is done
    kb::Step s = kb::Observe(state, ended, Dry);
    CHECK(s.kind == kb::Kind::Land);
    CHECK(s.apexZ == 3.0f && s.landZ == 2.0f);
}

// A second throw after a landing starts over, apex from the new start.
static void TestSecondThrow()
{
    kb::State state;
    CHECK(kb::Observe(state, Air(1, 0, 4.0f, 4.0f, 4.0f, 10, 100), Dry).kind == kb::Kind::Start);
    CHECK(kb::Observe(state, Ground(1, 0, 4.0f, 4.0f, 4.0f, 20), Dry).kind == kb::Kind::Land);
    kb::Step s = kb::Observe(state, Air(1, 0, 8.0f, 4.0f, 8.0f, 30, 100), Dry);
    CHECK(s.kind == kb::Kind::Start);
    CHECK(s.apexZ == 8.0f);
}

// The jump deadline: 0 is "none set" (the engine's unset jump time), and the compare must cross the uint32 wrap. A plain
// `int32(wanted - current) > 0` answers false at both ends: an unset project on a server up more than 24.8 days never gets
// a deadline.
static void TestDeadlineAtZeroAndAcrossWrap()
{
    CHECK(kb::RaisesDeadline(0, 1000));                  // no deadline yet: set it
    CHECK(kb::RaisesDeadline(0, 0x90000000u));           // 24.8 days of uptime: still an unset deadline
    CHECK(kb::RaisesDeadline(3000, 4000));
    CHECK(!kb::RaisesDeadline(4000, 3000));
    CHECK(!kb::RaisesDeadline(4000, 4000));
    CHECK(kb::RaisesDeadline(0xFFFFFF00u, 0x00000100u)); // across the wrap: 512 ms later
    CHECK(!kb::RaisesDeadline(0x00000100u, 0xFFFFFF00u)); // and not backwards across it
}

// The clock near the wrap in the state machine itself: a start and a refresh both keep a usable future deadline.
static void TestStateClockNearWrap()
{
    kb::State state;
    kb::Step s = kb::Observe(state, Air(1, 0, 10.0f, 10.0f, 10.0f, 0xFFFFFC00u, 512), Dry);
    CHECK(s.kind == kb::Kind::Start);
    CHECK(s.jumpUntilMs == 0xFFFFFC00u + 512u + 1000u);   // wrapped past zero
    s = kb::Observe(state, Air(1, 0, 11.0f, 10.0f, 10.0f, 16u, 2000), Dry);
    CHECK(s.kind == kb::Kind::Flying);
    CHECK(s.jumpUntilMs == 16u + 2000u + 1000u);          // the refresh is later across the wrap: raised
}

// A teleport mid-flight: the bot lands somewhere it was not thrown to. The core's HandleFall would charge the fall from the
// old apex at the new spot (another map, another instance, or 20 yd away in the same one).
static void TestTeleportMidFlightIsNotLanded()
{
    {
        kb::State state;
        CHECK(kb::Observe(state, Air(1, 0, 100.0f, 100.0f, 20.0f, 1000, 800), Dry).kind == kb::Kind::Start);
        CHECK(kb::Observe(state, Air(1, 0, 112.0f, 100.0f, 22.0f, 1050, 700), Dry).kind == kb::Kind::Flying);
        kb::Step s = kb::Observe(state, Ground(1, 0, 120.0f, 100.0f, 5.0f, 1500), Dry);
        CHECK(s.kind == kb::Kind::Land);
        CHECK(!s.chargesFall);                      // 8 yd from the last airborne sample
    }
    {
        kb::State state;
        CHECK(kb::Observe(state, Air(1, 0, 100.0f, 100.0f, 20.0f, 1000, 800), Dry).kind == kb::Kind::Start);
        CHECK(kb::Observe(state, Air(1, 0, 101.0f, 100.0f, 21.0f, 1050, 700), Dry).kind == kb::Kind::Flying);
        kb::Step s = kb::Observe(state, Ground(530, 0, 101.0f, 100.0f, 21.0f, 1500), Dry);
        CHECK(s.kind == kb::Kind::Land);
        CHECK(!s.chargesFall);                      // another map
    }
    {
        kb::State state;
        CHECK(kb::Observe(state, Air(33, 4, 100.0f, 100.0f, 20.0f, 1000, 800), Dry).kind == kb::Kind::Start);
        CHECK(kb::Observe(state, Air(33, 4, 101.0f, 100.0f, 21.0f, 1050, 700), Dry).kind == kb::Kind::Flying);
        kb::Step s = kb::Observe(state, Ground(33, 9, 101.0f, 100.0f, 21.0f, 1500), Dry);
        CHECK(s.kind == kb::Kind::Land);
        CHECK(!s.chargesFall);                      // another instance of the same map
    }
}

// A landing in water is a swim start on a client, not CMSG_MOVE_FALL_LAND: no fall damage.
static void TestWaterLandingIsNotCharged()
{
    kb::State state;
    CHECK(kb::Observe(state, Air(1, 0, 50.0f, 50.0f, 30.0f, 1000, 800), Dry).kind == kb::Kind::Start);
    CHECK(kb::Observe(state, Air(1, 0, 60.0f, 50.0f, 31.0f, 1050, 700), Dry).kind == kb::Kind::Flying);
    kb::Step s = kb::Observe(state, Ground(1, 0, 62.0f, 50.0f, 0.5f, 1500), Wet);
    CHECK(s.kind == kb::Kind::Land);
    CHECK(!s.chargesFall);
    CHECK(s.apexZ == 31.0f);
}

// The same landing dry is charged, so the water and teleport rules do not swallow the knockback itself.
static void TestDryLandingIsCharged()
{
    kb::State state;
    CHECK(kb::Observe(state, Air(1, 0, 50.0f, 50.0f, 30.0f, 1000, 800), Dry).kind == kb::Kind::Start);
    CHECK(kb::Observe(state, Air(1, 0, 60.0f, 50.0f, 31.0f, 1050, 700), Dry).kind == kb::Kind::Flying);
    kb::Step s = kb::Observe(state, Ground(1, 0, 62.0f, 50.0f, 0.5f, 1500), Dry);
    CHECK(s.kind == kb::Kind::Land);
    CHECK(s.chargesFall);
    CHECK(s.apexZ == 31.0f);
}

// ---- #1027: a bot landing in the air over a drop is grounded ----------------------------------------------------------------

static kb::Landing OwnLanding(float z)
{
    kb::Landing l;
    l.ownLanding = true;
    l.z = z;
    return l;
}

static kb::Floors MapOnly(float floorZ)
{
    kb::Floors f;
    f.mapFloorFound = true;
    f.mapFloorZ = floorZ;
    f.mapFloorNav = true;    // a navmesh polygon near the map floor (a deck has none)
    return f;
}

static bool NoHazard(float) { return false; }

// The Dire Maul West case: landed at z 5.03, the floor at -3.4: dropped there.
static void TestDireMaulHangIsGrounded()
{
    kb::Floors f = MapOnly(-3.4f);
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.03f), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop);
    CHECK(g.groundZ < -3.3f && g.groundZ > -3.5f);
}

// The navmesh probe wins over a lower map floor (a deck over terrain), at any depth.
static void TestProbeFloorWinsOverMapFloor()
{
    kb::Floors f = MapOnly(-80.0f);
    f.probeFound = true;
    f.probeZ = -3.4f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop && g.groundZ > -3.5f);
}

// A map-only floor deeper than the jump limit is a deck over terrain, not a landing: the bot stays.
static void TestDeepMapOnlyFloorIsNotALanding()
{
    kb::Floors f = MapOnly(-100.0f);
    kb::Landing l = OwnLanding(5.0f);
    l.jumpHeightLimit = 60.0f;
    kb::GroundStep g = kb::DecideGround(l, [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::OnFloor);
}

// At or under kGroundAboveYd above the floor, and no floor at all: nothing to do.
static void TestNearFloorOrNoFloorStays()
{
    kb::Floors near = MapOnly(2.5f);
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return near; }, NoHazard).why == kb::Ground::OnFloor);
    kb::Floors edge = MapOnly(5.0f - kb::kGroundAboveYd);
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return edge; }, NoHazard).why == kb::Ground::OnFloor);
    kb::Floors just = MapOnly(5.0f - kb::kGroundAboveYd - 0.1f);
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return just; }, NoHazard).why == kb::Ground::Drop);
    kb::Floors none;
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return none; }, NoHazard).why == kb::Ground::OnFloor);
}

// Every guard refuses without reading a floor.
static void TestGuardsRefuseBeforeAnyTerrainRead()
{
    int reads = 0;
    auto read = [&] { ++reads; return MapOnly(-3.4f); };
    kb::Landing l;
    l = OwnLanding(5.0f); l.ownLanding = false;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::NotThisFlight);
    l = OwnLanding(5.0f); l.inWater = true;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::Water);
    l = OwnLanding(5.0f); l.onTransport = true;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::Transport);
    l = OwnLanding(5.0f); l.onTaxi = true;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::TaxiFlight);
    l = OwnLanding(5.0f); l.alive = false;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::Dead);
    l = OwnLanding(5.0f); l.fromGroundFall = true;
    CHECK(kb::DecideGround(l, read, NoHazard).why == kb::Ground::AlreadyFell);
    CHECK(reads == 0);
}

// Never dropped into magma or slime.
static void TestHazardAtTheFloorRefuses()
{
    kb::Floors f = MapOnly(-3.4f);
    float asked = 0.0f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, [&](float z) { asked = z; return true; });
    CHECK(g.why == kb::Ground::Hazard);
    CHECK(asked < -3.3f && asked > -3.5f);
}

// A whole knockback: Start, Flying, Land (grounding), then the fall's own flight lands on the floor with the apex carried by
// the caller and is not grounded again.
static void TestKnockbackThenFallLandsOnce()
{
    kb::State state;
    kb::Observe(state, Air(1, 429, 10.0f, 10.0f, 5.03f, 1000, 700), Dry);
    kb::Observe(state, Air(1, 429, 12.0f, 10.0f, 8.0f, 1300, 400), Dry);
    kb::Step land = kb::Observe(state, Ground(1, 429, 14.0f, 10.0f, 5.03f, 1800), Dry);
    CHECK(land.kind == kb::Kind::Land && land.chargesFall);
    kb::Floors f = MapOnly(-3.4f);
    kb::GroundStep g = kb::DecideGround(OwnLanding(land.landZ), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop);
    // The fall: a new flight in the same spot, ending on the floor, charged from the first flight's apex.
    kb::Step start = kb::Observe(state, Air(1, 429, 14.0f, 10.0f, 5.03f, 1850, 600), Dry);
    CHECK(start.kind == kb::Kind::Start);
    kb::Step down = kb::Observe(state, Ground(1, 429, 14.0f, 10.0f, -3.4f, 2500), Dry);
    CHECK(down.kind == kb::Kind::Land && down.chargesFall);
    kb::Landing second = OwnLanding(down.landZ);
    second.fromGroundFall = true;
    CHECK(kb::DecideGround(second, [&] { return f; }, NoHazard).why == kb::Ground::AlreadyFell);
}

// #1027 review round 2.
// A knockback pins a bot at a wall over a WMO deck: the map's height lookup answers the terrain far under the deck, the navmesh
// probe misses the eroded margin. A polygon beside it at its feet means it is not in the air; and a map floor with no navmesh near it
// is no floor to drop to.
static void TestWallPinnedBotOverDeckIsNotDroppedThrough()
{
    kb::Floors f = MapOnly(-36.0f);
    f.supportNearFeet = true;
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, NoHazard).why == kb::Ground::Supported);
    // Not even the polygon beside it was found: the deep map floor has no navmesh, so refuse (never drop through a deck).
    kb::Floors deck = MapOnly(-36.0f);
    deck.mapFloorNav = false;
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return deck; }, NoHazard).why == kb::Ground::NoSupport);
    // A deck lead within a short drop is still left alone (no support needed, nothing to drop).
    kb::Floors shallow = MapOnly(4.0f);
    shallow.mapFloorNav = false;
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return shallow; }, NoHazard).why == kb::Ground::OnFloor);
}

// The map lookup fails but a navmesh floor lies 8 yd below: dropped to it (the map floor is absent, not "at the feet").
static void TestProbeOnlyFloorIsUsedWhenTheMapLookupFails()
{
    kb::Floors f;
    f.probeFound = true;
    f.probeZ = -3.4f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop && g.groundZ < -3.3f && g.groundZ > -3.5f);
    // The map floor exists but has no navmesh near it while the probe has: the probe's floor, not a refusal.
    kb::Floors f2 = MapOnly(-3.0f);
    f2.mapFloorNav = false;
    f2.probeFound = true;
    f2.probeZ = -3.4f;
    kb::GroundStep g2 = kb::DecideGround(OwnLanding(5.0f), [&] { return f2; }, NoHazard);
    CHECK(g2.why == kb::Ground::Drop && g2.groundZ < -3.3f && g2.groundZ > -3.5f);
}

// Water between the feet and the floor: fall to just under its surface, never to the bed, with no fall damage into it.
static void TestWaterOverTheFloorIsFallenInto()
{
    kb::Floors lake = MapOnly(-30.0f);
    lake.liquidFound = true;
    lake.liquidLevel = 0.0f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.0f), [&] { return lake; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop && g.intoWater);
    CHECK(g.groundZ > -1.1f && g.groundZ < -0.9f);
    // A puddle: the surface minus the stop depth is under the floor, so the floor.
    kb::Floors puddle = MapOnly(-3.4f);
    puddle.liquidFound = true;
    puddle.liquidLevel = -3.0f;
    kb::GroundStep p = kb::DecideGround(OwnLanding(5.0f), [&] { return puddle; }, NoHazard);
    CHECK(p.why == kb::Ground::Drop && p.groundZ < -3.3f && p.groundZ > -3.5f);
    // Liquid below the floor, or above the bot, is not in the way.
    kb::Floors under = MapOnly(-3.4f);
    under.liquidFound = true;
    under.liquidLevel = -10.0f;
    kb::GroundStep u = kb::DecideGround(OwnLanding(5.0f), [&] { return under; }, NoHazard);
    CHECK(u.why == kb::Ground::Drop && !u.intoWater && u.groundZ > -3.5f);
    // Magma or slime over the floor refuses, without asking the floor hazard.
    kb::Floors lava = MapOnly(-30.0f);
    lava.liquidFound = true;
    lava.liquidLevel = 0.0f;
    lava.liquidDamaging = true;
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return lava; }, NoHazard).why == kb::Ground::Hazard);
}

// A second knockback replaces the grounding fall between ticks (sampled as the same flight): its x/y restart from here, but the
// interrupted height still counts, so the landing is charged from the higher apex; an apex at or below 0 is as real as any.
static void TestReplacingKnockbackKeepsTheApex()
{
    kb::State state;
    kb::Observe(state, Air(1, 429, 10.0f, 10.0f, 5.03f, 1000, 700), Dry);
    kb::Observe(state, Air(1, 429, 12.0f, 10.0f, 20.0f, 1300, 400), Dry);        // the first arc's apex
    kb::Step land = kb::Observe(state, Ground(1, 429, 14.0f, 10.0f, 5.03f, 1800), Dry);
    CHECK(land.kind == kb::Kind::Land && land.apexZ > 19.9f);
    kb::Observe(state, Air(1, 429, 14.0f, 10.0f, 5.03f, 1850, 600), Dry);        // the fall starts
    state.apexZ = 20.0f;                                                         // the host seeds the first apex
    kb::Step fly = kb::Observe(state, Air(1, 429, 15.0f, 10.0f, 1.0f, 2000, 500), Dry);  // a new knockback replaced it, no idle tick
    CHECK(fly.kind == kb::Kind::Flying && fly.apexZ > 19.9f);                    // Observe alone keeps the old apex ...
    kb::RestartFlightKeepingApex(state, Air(1, 429, 15.0f, 10.0f, 1.0f, 2000, 500));   // ... and the host keeps it on the restart
    CHECK(state.apexZ > 19.9f);
    kb::Step end = kb::Observe(state, Ground(1, 429, 20.0f, 10.0f, -3.4f, 2500), Dry);
    CHECK(end.kind == kb::Kind::Land && end.apexZ > 19.9f && end.chargesFall);
    // A plain restart still starts from its own point.
    kb::State plain;
    kb::Observe(plain, Air(1, 429, 10.0f, 10.0f, 5.0f, 1000, 700), Dry);
    plain.apexZ = 20.0f;
    kb::RestartFlight(plain, Air(1, 429, 10.0f, 10.0f, 1.0f, 1100, 500));
    CHECK(plain.apexZ > 0.9f && plain.apexZ < 1.1f);
    // An apex at or below 0 is real: the restart keeps the higher of the two.
    kb::State low;
    kb::Observe(low, Air(1, 429, 10.0f, 10.0f, -2.0f, 1000, 700), Dry);
    low.apexZ = -1.0f;
    kb::RestartFlightKeepingApex(low, Air(1, 429, 11.0f, 10.0f, -6.0f, 1500, 500));
    CHECK(low.apexZ > -1.1f && low.apexZ < -0.9f);
    kb::RestartFlightKeepingApex(low, Air(1, 429, 11.0f, 10.0f, 2.0f, 1600, 500));
    CHECK(low.apexZ > 1.9f && low.apexZ < 2.1f);
}

// The snap re-reads the floor at the bot's current position: where it is now over a different floor, the decision differs.
static void TestSnapDecisionFollowsTheCurrentFloor()
{
    kb::Floors was = MapOnly(-3.4f);
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return was; }, NoHazard).why == kb::Ground::Drop);
    kb::Floors now = MapOnly(4.0f);   // a vertical teleport put the bot over a floor 1 yd below: nothing to drop
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return now; }, NoHazard).why == kb::Ground::OnFloor);
}

// ---- #1027 round 3 ----------------------------------------------------------------------------------------------------------
// A bot a knockback left 1 yd past a ledge, 8 yd above the lower floor: the deck polygon beside it is the ledge's edge, not footing.
// Nothing is under its own x/y within 1.5 yd, so it is not supported and must drop.
static void TestBotJustPastALedgeIsDropped()
{
    // polygon 1.0 yd to the side at the bot's own height; no collision floor within 1.5 yd under it.
    CHECK(!kb::IsSupported(true, 1.0f, 5.0f, false, 0.0f, 5.0f));
    CHECK(!kb::IsSupported(true, 1.0f, 5.0f, true, -3.4f, 5.0f));   // the collision floor is the lower room, 8.4 yd down
    kb::Floors f = MapOnly(-3.4f);
    f.supportNearFeet = kb::IsSupported(true, 1.0f, 5.0f, true, -3.4f, 5.0f);
    kb::GroundStep g = kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop && g.groundZ < -3.3f);
    // The wall-pinned bot over a deck: the polygon is in the eroded margin (1 yd away) but the deck's collision is right under it.
    CHECK(kb::IsSupported(true, 1.0f, 5.0f, true, 4.6f, 5.0f));
    // A polygon under its own x/y at its feet, or a collision floor within a step under it, is footing.
    CHECK(kb::IsSupported(true, 0.2f, 4.5f, false, 0.0f, 5.0f));
    CHECK(kb::IsSupported(false, 0.0f, 0.0f, true, 4.0f, 5.0f));
    // ... but not a polygon 4 yd below under it, or a deck over its head.
    CHECK(!kb::IsSupported(true, 0.1f, 1.0f, false, 0.0f, 5.0f));
    CHECK(!kb::IsSupported(true, 0.1f, 8.0f, true, 9.0f, 5.0f));
}

// A grounding fall that stopped halfway (a stun, a stop, a new throw) did not arrive.
static void TestInterruptedFallIsNotArrived()
{
    CHECK(kb::FallArrived(-3.3f, -3.4f));
    CHECK(kb::FallArrived(-4.6f, -3.4f));          // just under the target (swimming)
    CHECK(!kb::FallArrived(1.0f, -3.4f));          // stopped halfway
    CHECK(!kb::FallArrived(5.0f, -3.4f));          // never started
    // The watcher sees an interrupted grounding spline as a Land at the same spot in the air.
    kb::State state;
    kb::Observe(state, Air(1, 429, 10.0f, 10.0f, 5.03f, 1000, 700), Dry);
    kb::Step land = kb::Observe(state, Ground(1, 429, 14.0f, 10.0f, 5.03f, 1800), Dry);
    CHECK(land.kind == kb::Kind::Land);
    kb::Observe(state, Air(1, 429, 14.0f, 10.0f, 5.03f, 1850, 600), Dry);      // the grounding fall
    kb::Step cut = kb::Observe(state, Ground(1, 429, 14.0f, 10.0f, 1.0f, 2100), Dry);   // cut by a stun, 4 yd down
    CHECK(cut.kind == kb::Kind::Land && cut.chargesFall && !kb::FallArrived(cut.landZ, -3.4f));
}

// ---- #1027 round 4 ----------------------------------------------------------------------------------------------------------
// Only instance maps (dungeons and raids) are grounded: a city or open-world floor may lie under WMO decks the height lookup misses.
static void TestOpenWorldIsNeverGrounded()
{
    kb::Floors f = MapOnly(-3.4f);
    kb::Landing open = OwnLanding(5.0f);
    open.instanceMap = false;
    int reads = 0;
    CHECK(kb::DecideGround(open, [&] { ++reads; return f; }, NoHazard).why == kb::Ground::OpenWorld);
    CHECK(reads == 0);
    CHECK(kb::DecideGround(OwnLanding(5.0f), [&] { return f; }, NoHazard).why == kb::Ground::Drop);   // an instance map is
}

// A vertical teleport (or a summon, or a new throw) during the fall is not the fall's own landing.
static void TestMoveDuringTheFallIsNotTheFalls()
{
    // grounded at (14, 10) from z 5.03 to the floor at -3.4
    auto on = [](float x, float y, float z) { return kb::OnTheFallsPath(x, y, z, 14.0f, 10.0f, 5.03f, -3.4f, 2.0f, kb::kFallArrivedYd); };
    CHECK(on(14.0f, 10.0f, 5.03f));    // just grounded
    CHECK(on(14.0f, 10.0f, 1.0f));     // halfway down
    CHECK(on(14.1f, 10.0f, -3.4f));    // landed
    CHECK(!on(14.0f, 10.0f, 25.0f));   // teleported up on the same instance
    CHECK(!on(14.0f, 10.0f, -20.0f));  // teleported down
    CHECK(!on(30.0f, 10.0f, 1.0f));    // summoned or thrown sideways
}

// The fall ran between two turns: the bot stands on the floor and the damage is still due, once.
static void TestFallBetweenTurnsIsCharged()
{
    CHECK(kb::FallRanUnseen(-3.4f, -3.4f, 5.03f));
    CHECK(kb::FallRanUnseen(-3.0f, -3.4f, 5.03f));
    CHECK(!kb::FallRanUnseen(5.0f, -3.4f, 5.03f));    // not started
    CHECK(!kb::FallRanUnseen(1.0f, -3.4f, 5.03f));    // halfway: still falling or interrupted
    CHECK(!kb::FallRanUnseen(4.0f, 4.0f, 5.03f));     // a one-yard "fall" has no damage to charge
}

// ---- #1062: a teleport is never taken for the fall, water over an unmeshed bed, a re-throw keeps its apex -------------

// A drop faster than free fall from the launch height was a teleport down, not the grounded fall (#1062: the same-instance
// teleport that lands on the fall's own column passes OnTheFallsPath).
static void TestFasterThanAFall()
{
    CHECK(kb::FasterThanAFall(20.0f, 0.0f, 100));      // 20 yd in 100 ms: no fall from rest does that
    CHECK(!kb::FasterThanAFall(20.0f, 0.0f, 1500));    // a real 20 yd fall takes about that long
    CHECK(!kb::FasterThanAFall(5.0f, 4.5f, 50));       // half a yard: a step, not a teleport
    CHECK(kb::FallDistanceYd(0) == 0.0f);
    // Terminal velocity caps the bound: 60.148 yd/s after 3.1 s, so 300 yd in 10 s is a fall.
    CHECK(!kb::FasterThanAFall(300.0f, 0.0f, 9500));
    CHECK(kb::FasterThanAFall(300.0f, 0.0f, 1000));
}

static void TestTeleportOntoTheFallsColumnIsNotTheFall()
{
    // The fall: vertical at (14, 10) from z 5.03 to -3.4. A same-instance teleport to the floor lands inside it, so
    // OnTheFallsPath alone takes it for the fall's landing.
    CHECK(kb::OnTheFallsPath(14.0f, 10.0f, -3.4f, 14.0f, 10.0f, 5.03f, -3.4f, 2.0f, kb::kFallArrivedYd));
    // ... and the descent is faster than a fall could be. The host drops the grounding on this (or on a seen teleport).
    CHECK(kb::FasterThanAFall(5.03f, -3.4f, 100));
}

// Water over an unmeshed bed: the map floor has no navmesh, but the liquid is between the feet and it. Today the NoSupport
// early return wins and the bot hangs; it must fall into the water (or refuse for magma or slime).
static void TestWaterOverAnUnmeshedBed()
{
    kb::Floors lake;
    lake.mapFloorFound = true;
    lake.mapFloorZ = 0.0f;
    lake.mapFloorNav = false;
    lake.liquidFound = true;
    lake.liquidLevel = 8.0f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(20.0f), [&] { return lake; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop);
    CHECK(g.intoWater);
    CHECK(g.groundZ > 6.9f && g.groundZ < 7.1f);      // the surface minus the swim depth
    kb::Floors lava = lake;
    lava.liquidDamaging = true;
    CHECK(kb::DecideGround(OwnLanding(20.0f), [&] { return lava; }, NoHazard).why == kb::Ground::Hazard);
    kb::Floors dry = lake;
    dry.liquidFound = false;
    CHECK(kb::DecideGround(OwnLanding(20.0f), [&] { return dry; }, NoHazard).why == kb::Ground::NoSupport);
    // A surface deeper than the jump limit is a deck over a pool the height lookup missed: refused like a map-only floor.
    kb::Floors deep;
    deep.mapFloorFound = true;
    deep.mapFloorZ = 0.0f;
    deep.mapFloorNav = false;
    deep.liquidFound = true;
    deep.liquidLevel = 10.0f;
    CHECK(kb::DecideGround(OwnLanding(100.0f), [&] { return deep; }, NoHazard).why == kb::Ground::NoSupport);
}

// A new knockback replaces the fall in the air: it carries the interrupted height, so a re-throw never under-charges. A
// teleport, another map or instance, and the fall itself never carry.
static void TestRethrowCarriesApex()
{
    CHECK(kb::RethrowCarriesApex(true, false, true, false));
    CHECK(!kb::RethrowCarriesApex(true, true, true, false));   // a teleport never carries
    CHECK(!kb::RethrowCarriesApex(false, false, true, false)); // another map or instance is not this throw
    CHECK(!kb::RethrowCarriesApex(true, false, true, true));   // the grounding fall is not a re-throw
    CHECK(!kb::RethrowCarriesApex(true, false, false, false)); // not flying: nothing to carry
}

// The probe-only floor (the map lookup failed): the missing test for the review LOW, with the floor at 0 and a 10 yd drop.
static void TestProbeOnlyFloorAtZero()
{
    kb::Floors f;
    f.probeFound = true;
    f.probeZ = 0.0f;
    kb::GroundStep g = kb::DecideGround(OwnLanding(10.0f), [&] { return f; }, NoHazard);
    CHECK(g.why == kb::Ground::Drop);
    CHECK(g.groundZ > -0.1f && g.groundZ < 0.1f);
}

// A finished fall spline still reads Falling (the core's DisableSpline only sets Done), so Unit::IsFalling() stays true and every
// walk is refused: it is retired once nothing of the watcher's own grounding is still to fly.
static void TestSpentFallBlocksMove()
{
    CHECK(kb::SpentFallBlocksMove(true, true, false, false));   // a spent fall with nothing pending: retire it
    CHECK(!kb::SpentFallBlocksMove(false, true, false, false)); // still flying
    CHECK(!kb::SpentFallBlocksMove(true, false, false, false)); // not a falling spline
    CHECK(!kb::SpentFallBlocksMove(true, true, true, false));   // the grounding fall is still to fly
    CHECK(!kb::SpentFallBlocksMove(true, true, false, true));   // the snap is still to land
    CHECK(!kb::SpentFallBlocksMove(false, false, true, true));  // nothing to retire, nothing pending
}

// A spent fall cut short is let go only on ground of the bot's own (the collision floor right under its x/y) or in water: a navmesh
// polygon beside it is a ledge's lip, a spline that expired after a relocation proves nothing, and a stranded bot costs a probe at most
// once a second.
static void TestSpentFallRelease()
{
    CHECK(kb::SpentFallReleased(0, false, false, false));      // it ran out where the bot was flying
    CHECK(kb::SpentFallReleased(-300, false, false, false));
    CHECK(kb::SpentFallReleased(400, true, false, false));     // the ground is under the feet
    CHECK(kb::SpentFallReleased(400, false, true, false));     // swimming
    CHECK(!kb::SpentFallReleased(400, false, false, false));   // cut short in the air: the falling guard stays
    CHECK(!kb::SpentFallReleased(0, false, false, true));      // expired, but relocated: only the ground check releases
    CHECK(kb::SpentFallReleased(0, true, false, true));        // ground right under it after the teleport
    CHECK(kb::SpentFallReleased(500, false, true, true));      // swimming after the teleport

    CHECK(kb::GroundUnderFeet(true, 10.0f, 10.0f));     // the floor at the feet
    CHECK(kb::GroundUnderFeet(true, 8.0f, 10.0f));      // exactly 2 yd under them
    CHECK(kb::GroundUnderFeet(true, 10.5f, 10.0f));     // the slope's own tolerance, still under it
    CHECK(!kb::GroundUnderFeet(true, 10.6f, 10.0f));    // above the feet: a deck over the bot, never ground below
    CHECK(!kb::GroundUnderFeet(true, 7.9f, 10.0f));     // 2.1 yd under: a ledge's edge, not ground under the bot
    CHECK(!kb::GroundUnderFeet(false, 0.0f, 10.0f));    // nothing under the bot's own x/y

    // A spline that ran out is trusted only where the bot was flying: another map, or more than 30 yd away, is a relocation (a teleport).
    CHECK(!kb::Relocated(true, 1, 100.0f, 100.0f, 10.0f, 1, 129.0f, 100.0f, 10.0f));   // 29 yd away
    CHECK(!kb::Relocated(true, 1, 100.0f, 100.0f, 10.0f, 1, 130.0f, 100.0f, 10.0f));   // exactly 30 yd
    CHECK(kb::Relocated(true, 1, 100.0f, 100.0f, 10.0f, 1, 131.0f, 100.0f, 10.0f));    // 31 yd
    CHECK(kb::Relocated(true, 1, 100.0f, 100.0f, 10.0f, 1, 100.0f, 100.0f, -21.0f));   // 31 yd straight down
    CHECK(kb::Relocated(true, 1, 100.0f, 100.0f, 10.0f, 2, 100.0f, 100.0f, 10.0f));    // another map
    CHECK(kb::Relocated(false, 0, 0.0f, 0.0f, 0.0f, 1, 100.0f, 100.0f, 10.0f));        // never seen running: no landing spot to trust

    CHECK(kb::ReleaseProbeDue(1500, 0));                 // never probed
    CHECK(!kb::ReleaseProbeDue(1800, 1500));             // the same second
    CHECK(kb::ReleaseProbeDue(2500, 1500));              // a second later
    CHECK(kb::ReleaseProbeDue(1280, 0xFFFFFF00u));       // across the uint32 wrap: 1.5 s elapsed
    CHECK(!kb::ReleaseProbeDue(128, 0xFFFFFF00u));       // across the wrap: 0.4 s elapsed
}

int main()
{
    knockback_off_ledge_lands_once_with_apex();
    TestNoLandWithoutStart();
    TestRefreshNeverLowers();
    TestSplineDoneEnds();
    TestSecondThrow();
    TestDeadlineAtZeroAndAcrossWrap();
    TestStateClockNearWrap();
    TestTeleportMidFlightIsNotLanded();
    TestWaterLandingIsNotCharged();
    TestDryLandingIsCharged();
    TestDireMaulHangIsGrounded();
    TestProbeFloorWinsOverMapFloor();
    TestDeepMapOnlyFloorIsNotALanding();
    TestNearFloorOrNoFloorStays();
    TestGuardsRefuseBeforeAnyTerrainRead();
    TestHazardAtTheFloorRefuses();
    TestKnockbackThenFallLandsOnce();
    TestWallPinnedBotOverDeckIsNotDroppedThrough();
    TestProbeOnlyFloorIsUsedWhenTheMapLookupFails();
    TestWaterOverTheFloorIsFallenInto();
    TestReplacingKnockbackKeepsTheApex();
    TestSnapDecisionFollowsTheCurrentFloor();
    TestBotJustPastALedgeIsDropped();
    TestInterruptedFallIsNotArrived();
    TestOpenWorldIsNeverGrounded();
    TestMoveDuringTheFallIsNotTheFalls();
    TestFallBetweenTurnsIsCharged();
    TestFasterThanAFall();
    TestTeleportOntoTheFallsColumnIsNotTheFall();
    TestWaterOverAnUnmeshedBed();
    TestRethrowCarriesApex();
    TestProbeOnlyFloorAtZero();
    TestSpentFallBlocksMove();
    TestSpentFallRelease();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
