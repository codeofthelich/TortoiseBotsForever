// Standalone test for formation slot-keeping (ai/playerbot/FormationStationPolicy.h):
// a bot walks to its slot while the leader moves, re-takes it after the
// leader stops, and stays put when it is already inside the hysteresis band.
// The slot patterns are the four shapes the issue names: the near fan, the
// circle fan around the target, the line abreast and the queue column.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_formation_station_policy.cpp -o /tmp/test_formation_station_policy
//   /tmp/test_formation_station_policy

#include "../ai/playerbot/FormationStationPolicy.h"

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

static bool Near(float a, float b, float eps = 1e-4f)
{
    return std::fabs(a - b) <= eps;
}

// One tick of the engine: the trigger stamps the slot and the verdict, and a
// wanted walk is sent at once (the action reports it back).
static void Tick(FormationStationMemory& memory, unsigned int formation, float botX, float botY,
    float leaderX, float leaderY, float slotX, float slotY, bool botMoving, std::uint32_t nowMs,
    float leaderFacing = 0.0f)
{
    FormationStationTick(memory, formation, botX, botY, leaderX, leaderY, leaderFacing, slotX, slotY, 0.0f, 0,
        botMoving, nowMs);
}

static void Rotate(float cx, float cy, float x, float y, float angle, float& outX, float& outY)
{
    float const dx = x - cx;
    float const dy = y - cy;
    outX = cx + dx * std::cos(angle) - dy * std::sin(angle);
    outY = cy + dx * std::sin(angle) + dy * std::cos(angle);
}

// A settled bot beside a still leader: the set-and-stand case.
static void TestSetAndStand()
{
    FormationStationMemory memory;
    float const leaderX = 10.0f, leaderY = 20.0f;
    float const slotX = 11.9f, slotY = 20.0f;

    // Four and a half yards off the slot: the follow generator's dead zone,
    // the position the issue found after a walk. The station walks it in.
    Tick(memory, 7, 6.5f, 20.0f, leaderX, leaderY, slotX, slotY, false, 1000);
    CHECK(memory.slotFresh);
    CHECK(memory.walking);
    CHECK(memory.wantWalk);

    FormationStationAimed(memory, 6.5f, 20.0f, 1000, true);
    CHECK(Near(memory.aimX, slotX) && Near(memory.aimY, slotY));
    memory.wantWalk = false;

    // Arrived on the slot: settled, and no walk while the leader stands.
    Tick(memory, 7, slotX, slotY, leaderX, leaderY, slotX, slotY, false, 1600);
    CHECK(!memory.walking);
    CHECK(memory.settled);
    CHECK(!memory.wantWalk);
}

// Inside the band the bot is left alone; past the enter threshold it walks.
// The band is the jitter bound the issue asks for.
static void TestHysteresisBand()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 1.5f, slotY = 0.0f;

    // 1.2 yd off: inside the band, no walk.
    Tick(memory, 3, slotX + 1.2f, slotY, leaderX, leaderY, slotX, slotY, false, 1000);
    CHECK(!memory.wantWalk && !memory.walking);

    // 1.6 yd off: past the enter threshold, walk.
    Tick(memory, 3, slotX + 1.6f, slotY, leaderX, leaderY, slotX, slotY, false, 1300);
    CHECK(memory.wantWalk && memory.walking);
}

// The leader's stop re-arms a walk down to the exit tolerance: a bot that
// stopped inside the band (1.0-1.5 yd off) still re-takes its exact slot.
static void TestLeaderStopReArms()
{
    FormationStationMemory memory;
    float const leaderX = 5.0f, leaderY = 5.0f;
    float const slotX = 6.9f, slotY = 5.0f;

    // On the slot, then the leader moves a little: the bot is 1.2 yd off,
    // inside the band, so it stands.
    Tick(memory, 4, slotX, slotY, leaderX - 0.4f, leaderY, slotX, slotY, false, 1000);
    memory.settled = true;
    Tick(memory, 4, slotX + 1.2f, slotY, leaderX, leaderY, slotX, slotY, false, 1200);
    CHECK(!memory.wantWalk);

    // The leader stands still for the stop window: the stop re-arms one walk.
    Tick(memory, 4, slotX + 1.2f, slotY, leaderX, leaderY, slotX, slotY, false, 1500);
    CHECK(memory.wantWalk && memory.walking);
}

// While the leader walks, every wanted walk aims at the slot as it stands
// then, and the walk is re-aimed on the throttle, not every tick. After the
// stop the bot lands on the slot and stays there.
static void TestWalkingLeaderKeepsSlot(unsigned int formation, float slotAngle, float slotRange,
    float speed = 2.5f, float botSpeed = 7.0f, float settleSeconds = 2.0f, float maxErrorYd = 2.0f)
{
    FormationStationMemory memory;
    float const dt = 0.1f;
    float const walkSeconds = 12.0f;   // 30 yd of walking at 2.5 yd/s
    float const standSeconds = 3.0f;

    float botX = 0.0f, botY = 0.0f;
    float leaderX = 0.0f, leaderY = 0.0f;
    float aimX = 0.0f, aimY = 0.0f;
    bool moving = false;
    int walks = 0;
    float worstMoving = 0.0f;
    std::uint32_t now = 1000;

    auto slot = [&](float& x, float& y) {
        // Each shape is a fixed offset relative to the leader's facing (+x).
        x = leaderX + std::cos(slotAngle) * slotRange;
        y = leaderY + std::sin(slotAngle) * slotRange;
    };

    for (int i = 0; i < (int)((walkSeconds + standSeconds) / dt); ++i)
    {
        bool const leaderWalking = i * dt < walkSeconds;
        if (leaderWalking)
            leaderX += speed * dt;

        float slotX = 0.0f, slotY = 0.0f;
        slot(slotX, slotY);

        Tick(memory, formation, botX, botY, leaderX, leaderY, slotX, slotY, moving, now);
        if (memory.wantWalk)
        {
            ++walks;
            aimX = memory.slotX;
            aimY = memory.slotY;
            moving = true;
            FormationStationAimed(memory, botX, botY, now, true);
            memory.wantWalk = false;
        }

        if (moving)
        {
            float const dx = aimX - botX;
            float const dy = aimY - botY;
            float const gap = std::sqrt(dx * dx + dy * dy);
            float const step = botSpeed * dt;
            if (gap <= step)
            {
                botX = aimX;
                botY = aimY;
                moving = false;
            }
            else
            {
                botX += dx / gap * step;
                botY += dy / gap * step;
            }
        }

        float const error = FormationStationDistance(botX, botY, slotX, slotY);
        if (leaderWalking && i * dt > settleSeconds && error > worstMoving)
            worstMoving = error;
        now += (std::uint32_t)(dt * 1000.0f);
    }

    // While walking the bot stays inside the moving band (with the throttle's
    // travel); it never runs off behind the leader. A running leader travels
    // farther per re-aim window, so those cases pass a wider bound.
    CHECK(worstMoving <= maxErrorYd);

    // A moving slot is re-aimed on the throttle: about one walk per re-aim
    // window, not one per tick.
    CHECK(walks >= 2);
    CHECK(walks <= (int)((walkSeconds * 1000.0f) / kFormationStationReaimMs) + 2);

    // After the stop the bot is on its slot (inside the exit tolerance) and
    // stands there.
    bool const leaderStill = true;
    CHECK(leaderStill);
    float slotX = 0.0f, slotY = 0.0f;
    slot(slotX, slotY);
    CHECK(FormationStationDistance(botX, botY, slotX, slotY) <= kFormationStationExitYd + 1e-3f);
    CHECK(!memory.wantWalk);
}

// Chaos re-rolls its slot every 3 s. Once the bot settled with the leader
// standing, a re-rolled slot does not walk it again (no fidgeting).
static void TestStillLeaderIgnoresReRolledSlot()
{
    FormationStationMemory memory;
    float const leaderX = -3.0f, leaderY = 8.0f;

    Tick(memory, 9, 4.0f, 8.0f, leaderX, leaderY, 4.0f, 8.0f, false, 1000);
    CHECK(!memory.walking && memory.settled);

    // The slot jumps 2.5 yd: past the enter band, but the leader has not moved,
    // so the station leaves the bot alone.
    Tick(memory, 9, 4.0f, 8.0f, leaderX, leaderY, 6.4f, 9.0f, false, 1400);
    CHECK(!memory.wantWalk && !memory.walking);
    Tick(memory, 9, 4.0f, 8.0f, leaderX, leaderY, 6.4f, 9.0f, false, 3200);
    CHECK(!memory.wantWalk && !memory.walking);

    // The leader moves on: the station is armed again.
    Tick(memory, 9, 4.0f, 8.0f, leaderX + 1.0f, leaderY, 6.4f, 9.0f, false, 3500);
    CHECK(memory.wantWalk && memory.walking);
}

// A small leader turn in place does not move the slot or re-arm the station:
// the station keeps the facing it settled with.
static void TestSmallLeaderTurnDoesNotReArm()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 4.0f, slotY = 0.0f;
    Tick(memory, 31, slotX, slotY, leaderX, leaderY, slotX, slotY, false, 1000, 0.0f);
    CHECK(memory.settled && !memory.walking);

    float const turn = 0.35f; // ~20 degrees
    float turnedX = 0.0f, turnedY = 0.0f;
    Rotate(leaderX, leaderY, slotX, slotY, turn, turnedX, turnedY);
    CHECK(FormationStationLeaderStill(memory, leaderX, leaderY, turn));
    Tick(memory, 31, slotX, slotY, leaderX, leaderY, turnedX, turnedY, false, 1400, turn);
    CHECK(!memory.wantWalk && !memory.walking && memory.settled);
    CHECK(Near(memory.slotX, slotX) && Near(memory.slotY, slotY));
}

// A large leader turn updates the facing and re-arms only when the slot moved
// past the exit tolerance.
static void TestLargeLeaderTurnReArms()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 0.0f, slotY = 4.0f;
    Tick(memory, 32, slotX, slotY, leaderX, leaderY, slotX, slotY, false, 1000, 0.0f);
    CHECK(memory.settled && !memory.walking);

    float const turn = 1.5708f; // 90 degrees
    float turnedX = 0.0f, turnedY = 0.0f;
    Rotate(leaderX, leaderY, slotX, slotY, turn, turnedX, turnedY);
    CHECK(!FormationStationLeaderStill(memory, leaderX, leaderY, turn));
    Tick(memory, 32, slotX, slotY, leaderX, leaderY, turnedX, turnedY, false, 1400, turn);
    CHECK(memory.wantWalk && memory.walking);
    CHECK(Near(memory.slotX, turnedX) && Near(memory.slotY, turnedY));
}

// A large turn whose slot still lands within the exit tolerance does not
// re-arm the station.
static void TestLargeTurnSmallSlotMoveStaysQuiet()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 0.0f, slotY = 0.7f;
    float const botX = 0.0f, botY = 1.55f; // 0.85 yd off the old slot, inside the exit band
    Tick(memory, 33, botX, botY, leaderX, leaderY, slotX, slotY, false, 1000, 0.0f);
    CHECK(memory.settled && !memory.walking);

    float const turn = 1.5708f;
    float turnedX = 0.0f, turnedY = 0.0f;
    Rotate(leaderX, leaderY, slotX, slotY, turn, turnedX, turnedY);
    CHECK(FormationStationDistance(slotX, slotY, turnedX, turnedY) <= kFormationStationExitYd);
    CHECK(FormationStationDistance(botX, botY, turnedX, turnedY) > kFormationStationEnterYd);
    Tick(memory, 33, botX, botY, leaderX, leaderY, turnedX, turnedY, false, 1400, turn);
    CHECK(!memory.wantWalk && !memory.walking);
}

// A slot the navmesh refuses spends the retry budget, then the station gives
// the bot up until the leader moves on (the follow action owns it again).
static void TestUnreachableSlotGivesUp()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 4.0f, slotY = 0.0f;
    std::uint32_t now = 1000;

    for (int i = 0; i < kFormationStationAims; ++i)
    {
        Tick(memory, 5, 0.0f, 0.0f, leaderX, leaderY, slotX, slotY, false, now);
        CHECK(memory.wantWalk);
        FormationStationAimed(memory, 0.0f, 0.0f, now, false);
        memory.wantWalk = false;
        now += kFormationStationReaimMs;
    }
    CHECK(!memory.walking && memory.settled);

    // The same slot again: no walk, even after the re-aim window.
    Tick(memory, 5, 0.0f, 0.0f, leaderX, leaderY, slotX, slotY, false, now + 2000);
    CHECK(!memory.wantWalk && !memory.walking);

    // The leader moved: a fresh attempt.
    Tick(memory, 5, 0.0f, 0.0f, leaderX, leaderY + 1.0f, slotX, slotY + 1.0f, false, now + 2100);
    CHECK(memory.wantWalk && memory.walking);
}

// A walk MoveTo accepted but that never lands is bounded too: once the bot
// keeps stopping short, the station gives the slot up and the follow action
// takes over until the leader moves.
static void TestShortWalkGivesUp()
{
    FormationStationMemory memory;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 4.0f, slotY = 0.0f;
    float const botX = 1.5f, botY = 0.0f;   // stops 2.5 yd short, outside the band
    std::uint32_t now = 1000;

    Tick(memory, 6, botX, botY, leaderX, leaderY, slotX, slotY, false, now);
    CHECK(memory.wantWalk && memory.walking);
    FormationStationAimed(memory, botX, botY, now, true);
    memory.wantWalk = false;

    // Each landed-short tick re-sends once per re-aim window; the budget runs
    // out on the kFormationStationAims-th landing.
    int resends = 0;
    for (int i = 0; i < 10 && memory.walking; ++i)
    {
        now += kFormationStationReaimMs;
        Tick(memory, 6, botX, botY, leaderX, leaderY, slotX, slotY, false, now);
        if (memory.wantWalk)
        {
            ++resends;
            FormationStationAimed(memory, botX, botY, now, true);
            memory.wantWalk = false;
        }
    }
    CHECK(!memory.walking && memory.settled);
    CHECK(resends == kFormationStationAims - 1);
    CHECK(!FormationStationOwns(memory, 6));

    // The same slot again: no walk, even after the re-aim window.
    Tick(memory, 6, botX, botY, leaderX, leaderY, slotX, slotY, false, now + 2000);
    CHECK(!memory.wantWalk && !memory.walking);

    // The follow action moving the bot is not the leader: the slot stays
    // given up instead of oscillating with the core follow.
    Tick(memory, 6, botX - 2.0f, botY, leaderX, leaderY, slotX, slotY, false, now + 2050);
    CHECK(!memory.wantWalk && !memory.walking);

    // The leader moved: a fresh attempt.
    Tick(memory, 6, botX - 2.0f, botY, leaderX + 1.0f, leaderY, slotX + 1.0f, slotY, false, now + 2100);
    CHECK(memory.wantWalk && memory.walking);
}

// A new formation serial starts the memory over, even with the same name: the
// bot walks to the new slot and settles there.
static void TestFormationChangeStartsOver()
{
    FormationStationMemory memory;
    float const slotX = 2.0f, slotY = 0.0f;

    Tick(memory, 11, slotX + 2.0f, slotY, 0.0f, 0.0f, slotX, slotY, false, 1000);
    CHECK(memory.wantWalk && memory.formation == 11);
    FormationStationAimed(memory, slotX + 2.0f, slotY, 1000, true);
    memory.wantWalk = false;
    Tick(memory, 11, slotX, slotY, 0.0f, 0.0f, slotX, slotY, false, 1600);
    CHECK(memory.settled && !memory.walking);

    // Same slot position, new formation object: a new serial.
    Tick(memory, 12, slotX, slotY, 0.0f, 0.0f, slotX, slotY, false, 2000);
    CHECK(memory.formation == 12);
    CHECK(!memory.walking && memory.settled);   // already on its slot: no walk

    // Off the new formation's slot: it walks.
    Tick(memory, 12, slotX + 2.0f, slotY, 0.0f, 0.0f, slotX, slotY, false, 2300);
    CHECK(memory.wantWalk && memory.walking);
}

// The action and the follow ownership read the same memory: while the station
// walks, the follow action yields; a spent walk (settled, still leader) does not.
static void TestOwnership()
{
    FormationStationMemory memory;
    Tick(memory, 21, 6.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, false, 1000);
    CHECK(FormationStationOwns(memory, 21));
    CHECK(!FormationStationOwns(memory, 22));       // another formation's memory

    memory.slotFresh = false;                        // the trigger did not run this tick
    CHECK(!FormationStationOwns(memory, 21));
}

// Degenerate inputs never fire.
static void TestDegenerate()
{
    FormationStationMemory memory;
    Tick(memory, 1, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, 1000);
    CHECK(!memory.wantWalk);
    CHECK(!FormationStationOwns(memory, 1));

    // NaN distance: no slot, no walk, and no ownership.
    FormationStationMemory nanMemory;
    FormationStationTick(nanMemory, 2, std::nanf(""), 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0, false, 1000);
    CHECK(!nanMemory.wantWalk && !nanMemory.walking);
    CHECK(!FormationStationOwns(nanMemory, 2));
}

// A settled bot keeps its slot even when a party member overlaps it: the
// collision step would push it off and the station would walk it back. The
// slot protects only while the station holds it; real stacking with no
// settled slot still unstackes.
static void TestSettledSlotNotUnstackedByParty()
{
    FormationStationMemory memory;
    unsigned int const formation = 9;
    float const leaderX = 0.0f, leaderY = 0.0f;
    float const slotX = 0.4f, slotY = 0.0f;
    Tick(memory, formation, slotX, slotY, leaderX, leaderY, slotX, slotY, false, 1000);
    CHECK(memory.settled && !memory.walking && !memory.gaveUp);

    // The slot sits within collision distance of another party member.
    CHECK(FormationStationHoldsSlot(memory, formation, 0, slotX, slotY));
    CHECK(!CollisionUnstackAllowed(FormationStationHoldsSlot(memory, formation, 0, slotX, slotY), true));

    // Inside the hysteresis band the station still leaves the bot there.
    CHECK(FormationStationHoldsSlot(memory, formation, 0, slotX + 1.2f, slotY));
    CHECK(!CollisionUnstackAllowed(FormationStationHoldsSlot(memory, formation, 0, slotX + 1.2f, slotY), true));

    // Past the band the slot is not held: a party overlap pushes it again.
    CHECK(!FormationStationHoldsSlot(memory, formation, 0, slotX + 1.6f, slotY));
    CHECK(CollisionUnstackAllowed(FormationStationHoldsSlot(memory, formation, 0, slotX + 1.6f, slotY), true));

    // Another map or formation is not this slot.
    CHECK(!FormationStationHoldsSlot(memory, formation, 1, slotX, slotY));
    CHECK(!FormationStationHoldsSlot(memory, formation + 1, 0, slotX, slotY));

    // Real stacking with no settled slot (two bots on the same spot) still unstackes.
    FormationStationMemory noSlot;
    CHECK(!FormationStationHoldsSlot(noSlot, formation, 0, 0.0f, 0.0f));
    CHECK(CollisionUnstackAllowed(FormationStationHoldsSlot(noSlot, formation, 0, 0.0f, 0.0f), true));

    // A non-party unit inside a held slot still unstackes.
    CHECK(CollisionUnstackAllowed(FormationStationHoldsSlot(memory, formation, 0, slotX, slotY), false));

    // A bot walking onto its slot is held once it reaches the hysteresis band;
    // one still approaching and a slot the station gave up on are not held.
    FormationStationMemory walking = memory;
    walking.walking = true;
    walking.settled = false;
    walking.slotX = slotX;
    walking.slotY = slotY;
    CHECK(FormationStationHoldsSlot(walking, formation, 0, slotX, slotY));
    CHECK(!FormationStationHoldsSlot(walking, formation, 0, slotX + 3.0f, slotY));
    FormationStationMemory gaveUp = memory;
    gaveUp.gaveUp = true;
    CHECK(!FormationStationHoldsSlot(gaveUp, formation, 0, slotX, slotY));
}

int main()
{
    std::printf("Starting TortoiseBots formation station policy tests...\n");

    CHECK(Near(FormationStationDistance(0.0f, 0.0f, 3.0f, 4.0f), 5.0f));

    // #1248: a sight pull's straggler hold stops the station's own slot walk and nothing else. Table: (walk accepted, spline running, where it ends)
    // against the slot the walk was sent to.
    {
        FormationStationMemory memory;
        memory.aimX = 10.0f;
        memory.aimY = 20.0f;
        memory.aimAccepted = true;
        CHECK(FormationWalkInFlight(memory, true, 10.0f, 20.0f));                    // the walk the station sent, still running
        CHECK(FormationWalkInFlight(memory, true, 10.0f + kFormationWalkOwnYd, 20.0f));   // its end snapped a little by the pathing
        CHECK(!FormationWalkInFlight(memory, true, 10.0f + kFormationWalkOwnYd + 0.5f, 20.0f));   // a point move that ends elsewhere is not its
        CHECK(!FormationWalkInFlight(memory, false, 10.0f, 20.0f));                  // the spline is done: nothing to stop
        memory.aimAccepted = false;
        CHECK(!FormationWalkInFlight(memory, true, 10.0f, 20.0f));                   // the last walk was refused: whatever runs is another's
        FormationStationMemory fresh;
        CHECK(!FormationWalkInFlight(fresh, true, 0.0f, 0.0f));                      // a bot the station never walked
    }
    CHECK(Near(FormationStationDistance(1.0f, 1.0f, 1.0f, 1.0f), 0.0f));

    TestSetAndStand();
    TestHysteresisBand();
    TestLeaderStopReArms();
    // near (fan at 1.5 + the leader's bounding radius), circle (fan), line
    // (abreast) and queue (directly behind) use the same station walk.
    TestWalkingLeaderKeepsSlot(1, 1.4923f, 1.9f);   // near: 85.5 degrees, 1.9 yd
    TestWalkingLeaderKeepsSlot(2, 2.5918f, 1.5f);   // circle: 148.5 degrees, 1.5 yd
    TestWalkingLeaderKeepsSlot(3, 1.5708f, 1.5f);   // line: abreast, 1.5 yd
    TestWalkingLeaderKeepsSlot(4, 3.1416f, 1.5f);   // queue: behind, 1.5 yd
    // Dungeons and raids follow at 4 yd and a running leader is the live case:
    // the line's outer slot stands 8 yd out, and the station still keeps it.
    TestWalkingLeaderKeepsSlot(3, 1.5708f, 4.0f, 7.0f, 12.0f, 2.5f, 3.5f);   // line, inner column
    TestWalkingLeaderKeepsSlot(3, 1.5708f, 8.0f, 7.0f, 12.0f, 2.5f, 3.5f);   // line, outer column
    // The station's reach follows the slot out from the leader, not a flat
    // distance: a bot 12 yd from the leader still reaches an 8 yd slot.
    CHECK(FormationStationInReach(12.0f, 8.0f));
    CHECK(!FormationStationInReach(15.0f, 8.0f));
    CHECK(FormationStationInReach(4.5f, 1.5f));
    CHECK(!FormationStationInReach(8.0f, 1.5f));
    TestStillLeaderIgnoresReRolledSlot();
    TestSmallLeaderTurnDoesNotReArm();
    TestLargeLeaderTurnReArms();
    TestLargeTurnSmallSlotMoveStaysQuiet();
    TestUnreachableSlotGivesUp();
    TestShortWalkGivesUp();
    TestFormationChangeStartsOver();
    TestOwnership();
    TestDegenerate();
    TestSettledSlotNotUnstackedByParty();

    std::printf("All %d formation station policy checks passed.\n", checks);
    return 0;
}
