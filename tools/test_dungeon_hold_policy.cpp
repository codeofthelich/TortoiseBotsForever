// Standalone check for the run leader's event holds after Uldaman run 3
// (19z12, tests/uldaman-events-3): the done condition read on every tick (in a
// fight, an approach and a pause too), the regroup when the lead bot falls in a
// hold, the party's places on the hold spot, and an approach hop not read on
// the tick a walk ended (runtime/DungeonRunPolicy.h: HoldDoneNote,
// HoldDoneWhilePaused, LeadLostInHold, HoldStands, Facts::approachRead).
//   g++ -std=c++17 -Wall -Wextra tools/test_dungeon_hold_policy.cpp -o /tmp/test_dungeon_hold_policy && /tmp/test_dungeon_hold_policy
#include "../runtime/DungeonRunPolicy.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

#define CHECK(x) do { \
    if (!(x)) { \
        std::cerr << "Assertion failed at line " << __LINE__ << ": " #x "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace TortoiseBots::DungeonRun;
using ai::DungeonPlan;
using ai::PlanStep;
using ai::PlanStepKind;
using ai::PlanStepRefusal;

static bool Has(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

static PlanStep Move(float x, float y = 0.0f)
{
    PlanStep s;
    s.kind = PlanStepKind::Move;
    s.x = x;
    s.y = y;
    ai::NormalizePlanStep(s);
    return s;
}

// Archaedas: hold at the origin until instance data 2 reads 3 (DONE), an
// encounter; Archaedas (2748) is the first entry, the statues follow.
static PlanStep ArchaedasHold(float radius = 45.0f)
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.entry = 2;
    s.param = 3;
    s.flags = ai::kPlanFlagDoneData | ai::kPlanFlagEncounter;
    s.timeoutS = 600;
    s.radius = radius;
    s.entries = {2748, 7309, 7077, 7076, 10120};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// The vault door after it (124369 active).
static PlanStep DoorWait()
{
    PlanStep s;
    s.kind = PlanStepKind::WaitObject;
    s.entry = 124369;
    s.param = 1;
    s.timeoutS = 60;
    s.x = 40.0f;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static Facts Party()
{
    Facts f;
    f.total = 5;
    f.alive = 5;
    f.carrier = "Trian";
    f.seen = true;
    f.holdUnitsRead = true; // a test's unit list is a full read (the glue's own read)
    f.eventData = 1; // IN_PROGRESS
    const char* names[] = {"Trian", "Cogtastic", "Quelinator", "Tobbert", "Rundar"};
    const bool ranged[] = {false, false, true, true, true};
    for (int i = 0; i < 5; ++i)
    {
        MemberFact m;
        m.name = names[i];
        m.yd = i == 0 ? 0.0f : 3.0f;
        m.ranged = ranged[i];
        f.members.push_back(m);
    }
    return f;
}

static UnitFact Unit(std::uint32_t entry, float x, float y, bool awake)
{
    UnitFact u;
    u.guid = entry * 100 + static_cast<std::uint64_t>(x + 1000.0f);
    u.entry = entry;
    u.x = x;
    u.y = y;
    u.distLead = std::sqrt(x * x + y * y);
    u.hostile = awake;
    return u;
}

// The lead bot dead in a fight: off the living members, on the dead list.
static void KillLead(Facts& f)
{
    f.leadAlive = false;
    f.alive = 4;
    f.dead = 1;
    f.deadNames = {"Trian"};
    f.members.erase(f.members.begin());
}

static void TestHoldDoneSeenFromAway()
{
    // Run 3 at 11:10: Archaedas died 12 s after the lead bot. The hold rested,
    // then approached its spot from where the lead bot came back to life.
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(2748, 11, 0, false)};
    Tick(r, f);
    CHECK(r.eventOn && r.phase == Phase::Hold);
    // The fight: the lead bot dies, the others fight on.
    f.anyInCombat = true;
    f.units[0].hostile = true;
    KillLead(f);
    Tick(r, f);
    CHECK(r.step == 1 && r.state == State::Running);
    // Archaedas dies in the fight: data 2 reads 3. The hold ends on that tick,
    // in the fight, without the spot in sight.
    f.seen = false;
    f.eventData = 3;
    Tick(r, f);
    // (the note says "fighting" again: the fight goes on under the next step).
    CHECK(r.step == 2 && r.state == State::Running && !r.eventOn);

    // The same from an approach: the lead bot alive far away, the spot out of
    // sight, no fight. No approach hop goes out; the step ends.
    Run a = Start(&plan, 1);
    Facts g = Party();
    g.seen = false;
    g.approachKnown = true;
    g.approachX = -20;
    g.eventData = 3;
    CHECK(Tick(a, g) != "move -20.0 0.0 0.0");
    CHECK(a.step == 2 && Has(a.note, "waiting for object 124369"));
    // ... and from a rest phase.
    Run b = Start(&plan, 1);
    Facts h = Party();
    h.minHealthPct = 30;
    h.eventData = 1;
    CHECK(Tick(b, h) == "rest" && b.phase == Phase::Rest);
    h.eventData = 3;
    Tick(b, h);
    CHECK(b.step == 2);
    // Not done: an approach goes on as before.
    Run c = Start(&plan, 1);
    g.eventData = 1;
    CHECK(Tick(c, g) == "move -20.0 0.0 0.0" && c.step == 1);
    // Done by object: the door state counts the same way out of sight.
    PlanStep door;
    door.kind = PlanStepKind::Hold;
    door.entry = 124367;
    door.param = 1;
    door.flags = ai::kPlanFlagDoneObject;
    door.timeoutS = 600;
    CHECK(ai::NormalizePlanStep(door) == PlanStepRefusal::None);
    DungeonPlan doorPlan;
    doorPlan.steps = {Move(-30), door, Move(30)};
    Run d = Start(&doorPlan, 1);
    Facts k = Party();
    k.seen = false;
    k.objectState = 1;
    Tick(d, k);
    CHECK(d.step == 2);
    CHECK(Has(HoldDoneNote(door, k), "event done: object 124367 is in state 1"));
    CHECK(HoldDoneNote(DoorWait(), k).empty()); // only a hold ends this way
}

static void TestPausedHoldDoneResumes()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Pause(r, "8 approach hops did not bring the party within 60.0 yd of the event spot");
    Facts f = Party();
    f.seen = false;
    // Not done yet: still paused, nothing changes.
    CHECK(!HoldDoneWhilePaused(r, f) && r.state == State::Paused && r.step == 1);
    // Done while paused: the step ends and the run resumes with a regroup.
    f.eventData = 3;
    CHECK(HoldDoneWhilePaused(r, f));
    CHECK(r.state == State::Running && r.step == 2 && r.regroup && r.walkBackDue);
    CHECK(Has(r.note, "event done: data 2 reads 3 while paused (8 approach hops") && Has(r.note, "resumed by itself"));
    // A running run is not touched.
    CHECK(!HoldDoneWhilePaused(r, f));

    // A player's pause stays a pause: the step ends, the note says so.
    Run p = Start(&plan, 1);
    CHECK(PauseForPlayer(p, "move 1 2 3"));
    CHECK(HoldDoneWhilePaused(p, f));
    CHECK(p.state == State::Paused && p.step == 2 && PausedByPlayer(p) && Has(p.note, "event done: data 2 reads 3") &&
        Has(p.note, ".bot run resume goes on with step 3"));

    // `.bot run pause` is a player's pause too, whatever its note says.
    Run q = Start(&plan, 1);
    PausePlayer(q, "paused by .bot run pause");
    CHECK(PausedByPlayer(q) && HoldDoneWhilePaused(q, f) && q.state == State::Paused && q.step == 2);
    // A run's own pause after a resume is not the player's.
    CHECK(Resume(q));
    Pause(q, "a fight lasted more than 600 s");
    CHECK(!PausedByPlayer(q));

    // The hold as the plan's last step: the run is done.
    DungeonPlan last;
    last.steps = {Move(-30), ArchaedasHold()};
    Run l = Start(&last, 1);
    Pause(l, "event not done after 600 s");
    CHECK(HoldDoneWhilePaused(l, f) && l.state == State::Done);
}

static void TestLeadDeadInHoldRegroups()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(2748, 11, 0, false)};
    Tick(r, f);
    CHECK(r.eventOn);
    f.anyInCombat = true;
    KillLead(f);
    Tick(r, f);
    // The fight is over with the lead bot dead and the event not done: a
    // regroup (revive), never an approach hop toward the spot.
    f.anyInCombat = false;
    f.seen = false;
    f.approachKnown = true;
    f.approachX = -20;
    std::string order = Tick(r, f);
    CHECK(r.regroup && order.compare(0, 5, "move ") != 0 && Has(r.note, "the lead bot is dead"));
    CHECK(Tick(r, f) == "revive party");

    // The lead bot back to life away from the spot (its own release): the
    // wipe recovery, not an approach.
    Run a = Start(&plan, 1);
    Facts g = Party();
    g.units = {Unit(2748, 11, 0, false)};
    Tick(a, g);
    g.anyInCombat = true;
    KillLead(g);
    Tick(a, g);
    g = Party();
    g.leadX = -200;
    g.seen = false;
    g.approachKnown = true;
    g.approachX = -150;
    for (MemberFact& m : g.members)
        if (m.name != "Trian")
        {
            m.yd = 200;
            m.x = 0;
        }
    order = Tick(a, g);
    CHECK(a.regroup && order != "move -150.0 0.0 0.0" && Has(a.note, "came back to life away from the party"));

    // A living lead bot with a dead healer inside the event: the hold goes on
    // (the event is not left mid-way for a member).
    Run b = Start(&plan, 1);
    Facts h = Party();
    h.units = {Unit(2748, 11, 0, false)};
    Tick(b, h);
    h.alive = 4;
    h.dead = 1;
    h.deadNames = {"Quelinator"};
    h.members.erase(h.members.begin() + 2);
    Tick(b, h);
    CHECK(!b.regroup && b.phase == Phase::Hold);
}

static void TestHoldStandsPlaceRangedBehindTank()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    // Archaedas (the first entry) 11 yd east of the spot, statues all round.
    f.units = {Unit(2748, 11, 0, false), Unit(7076, -20, 20, false), Unit(7076, -20, -20, false)};
    Tick(r, f);
    CHECK(r.phase == Phase::Hold && r.holdStands.size() == 3 && r.holdStandsGen == 1);
    // Every ranged bot (healer too), never the lead bot or the rogue, west of
    // the tank (away from Archaedas), within kHoldGatherYd of the spot.
    for (const HoldStand& s : r.holdStands)
    {
        CHECK(s.name == "Quelinator" || s.name == "Rundar" || s.name == "Tobbert");
        CHECK(s.x < -4.0f && std::sqrt(s.x * s.x + s.y * s.y) <= kHoldGatherYd + 0.01f);
    }
    // Spread across the line, kHoldSpreadYd apart.
    CHECK(std::fabs(r.holdStands[0].y - r.holdStands[1].y) >= kHoldSpreadYd - 0.01f);
    // The same party: the places stay (no new generation for the glue).
    f.units[0].x = 9;
    Tick(r, f);
    CHECK(r.holdStandsGen == 1);
    // The mage dies: the places change once.
    f.members.erase(f.members.begin() + 3);
    f.alive = 4;
    f.dead = 1;
    f.deadNames = {"Tobbert"};
    Tick(r, f);
    CHECK(r.holdStands.size() == 2 && r.holdStandsGen == 2);
    // The step ends: no places left (the glue lets the bots follow again).
    f.eventData = 3;
    Tick(r, f);
    CHECK(r.step == 2 && r.holdStands.empty());

    // Units that ring the spot (their middle on it): never a stand nearer to a
    // unit than the tank's spot; two units east and west leave the north or
    // south side open.
    Run k = Start(&plan, 1);
    Facts g = Party();
    g.units = {Unit(2748, 15, 0, false), Unit(2748, -15, 0, false)};
    Tick(k, g);
    CHECK(k.holdStands.size() == 3);
    for (const HoldStand& s : k.holdStands)
        for (const UnitFact& unit : g.units)
            CHECK(std::hypot(s.x - unit.x, s.y - unit.y) >= std::hypot(unit.x, unit.y) - 0.01f);
    // The Keepers' hold as in the plan (cold review of #1076): the four statues
    // ring the spot, their middle 3.4 yd off it, and the script wakes each onto
    // the NEAREST player. The old fallback (the move the party came by, south-
    // west) put the ranged 4.6-5.6 yd from the south statue that woke first.
    // Every stand must be at least as far from every statue as the spot is.
    PlanStep keepers = ArchaedasHold(30.0f);
    keepers.entry = 1;
    keepers.entries = {4857};
    keepers.x = 101.5f;
    keepers.y = 271.2f;
    PlanStep altar;
    altar.kind = PlanStepKind::Ritual;
    altar.entry = 130511;
    altar.x = 104.8f;
    altar.y = 272.5f;
    CHECK(ai::NormalizePlanStep(altar) == PlanStepRefusal::None);
    DungeonPlan uld;
    uld.steps = {Move(82.3f, 252.4f), altar, keepers};
    Run u = Start(&uld, 2);
    Facts kf = Party();
    kf.leadX = 101.5f;
    kf.leadY = 271.2f;
    kf.units = {Unit(4857, 99.7f, 259.3f, false), Unit(4857, 117.8f, 267.9f, false), Unit(4857, 109.4f, 286.1f, false),
        Unit(4857, 91.4f, 277.5f, false)};
    Tick(u, kf);
    CHECK(u.phase == Phase::Hold && u.holdStands.size() == 3);
    for (const HoldStand& s : u.holdStands)
    {
        CHECK(std::hypot(s.x - 101.5f, s.y - 271.2f) <= kHoldGatherYd + 0.01f);
        for (const UnitFact& unit : kf.units)
            CHECK(std::hypot(s.x - unit.x, s.y - unit.y) >= std::hypot(101.5f - unit.x, 271.2f - unit.y) - 0.01f);
    }
    // A small hold radius bounds the places too.
    DungeonPlan small;
    small.steps = {Move(0, 30), ArchaedasHold(4.0f)};
    Run t = Start(&small, 1);
    Facts h = Party();
    Tick(t, h);
    CHECK(t.holdStands.size() == 3);
    for (const HoldStand& s : t.holdStands)
        CHECK(s.y > 0.0f && std::sqrt(s.x * s.x + s.y * s.y) <= 4.01f);
    // A pause clears the places (every bot back to its own AI).
    Pause(t, "test");
    CHECK(t.holdStands.empty());
    // No ranged bot: no places.
    Run n = Start(&plan, 1);
    Facts m = Party();
    for (MemberFact& member : m.members)
        member.ranged = false;
    Tick(n, m);
    CHECK(n.phase == Phase::Hold && n.holdStands.empty());
}

// Zul'Farrak's pyramid event (r12-19z29 / r8-19z26): a hold at the origin with
// the five troll entries; instance data 1 reads 7 when done (never in a test).
static PlanStep ZfHold()
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.entry = 1;
    s.param = 7;
    s.flags = ai::kPlanFlagDoneData;
    s.timeoutS = 600;
    s.radius = 30.0f;
    s.entries = {7787, 7788, 7789, 8876, 8877};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// A hold run past its arrival: the party on its places (gen 1, three ranged
// bots), the tank on stay.
struct FightHold
{
    DungeonPlan plan;
    Run r;
    Facts f;
};

static void StartFightHold(FightHold& h, PlanStep hold, std::uint32_t entry)
{
    h.plan.steps = {Move(-30), hold, DoorWait()};
    h.r = Start(&h.plan, 1);
    h.f = Party();
    h.f.leadIsTank = true;
    h.f.leadStaying = true;
    h.f.units = {Unit(entry, 30, 0, false)};
    Tick(h.r, h.f);
    CHECK(h.r.phase == Phase::Hold && h.r.eventOn && h.r.holdPlaced);
    CHECK(h.r.holdStands.size() == 3 && h.r.holdStandsGen == 1);
}

// An awake unit of the event in the fight, `yd` from the tank.
static UnitFact Engaged(std::uint32_t entry, float x, float y, float yd)
{
    UnitFact u = Unit(entry, x, y, true);
    u.engaged = true;
    u.distLead = yd;
    return u;
}

// The ranged bots (the healer too) `yd` from the tank, on the ground.
static void RangedYd(Facts& f, float yd)
{
    for (MemberFact& m : f.members)
        if (m.ranged)
        {
            m.yd = yd;
            m.dz = 0.0f;
        }
}

// Plan ZF-EVENT-HOLD T1: the tank is sent at the first awake troll (the engage
// order ends its stay), chases it 12 yd off the spot and on, and the ranged
// fall behind it out of heal range: the places are let go after two fight
// ticks (not one), and the glue lets the placed bots follow the tank.
static void TestHoldStandsLetGoWhenTheRangedFallBehindTheTank()
{
    FightHold h;
    StartFightHold(h, ZfHold(), 7789);
    Run& r = h.r;
    Facts& f = h.f;
    f.anyInCombat = true;
    f.units = {Engaged(7789, 14, 5, 15.0f)};
    RangedYd(f, 6.0f);
    std::string const order = Tick(r, f);
    CHECK(order == "attack " + std::to_string(f.units[0].guid) + " Trian");
    CHECK(r.holdUnstayed && Has(r.note, "the tank takes 7789"));
    CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced);
    // The tank fights where it stands, then chases 12 yd off; the ranged 36 yd behind.
    f.leadStaying = false;
    f.leadX = 12.0f;
    RangedYd(f, 36.0f);
    Tick(r, f);
    CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced); // one tick is not enough
    Tick(r, f);
    CHECK(r.holdStands.empty() && r.holdStandsGen == 2 && !r.holdPlaced);
    CHECK(Has(r.note, "the ranged 36.0 yd behind the tank") && Has(r.note, "leave their places") && r.holdReleases == 1);
    // No churn while it stays away: the generation does not move again.
    for (int i = 0; i < 20; ++i)
    {
        f.leadX = 12.0f + static_cast<float>(i);
        Tick(r, f);
    }
    CHECK(r.holdStands.empty() && r.holdStandsGen == 2 && !r.holdPlaced && r.holdReleases == 1);
}

// T2: the places stay (a) for a one-tick spike of the distance, (b) while the
// tank is on or near the spot (up to exactly kHoldReturnYd) however far a
// ranged bot is, (c) while the ranged are within reach of a tank that is far
// off the spot. Every case runs many rounds.
static void TestHoldStandsKeptUnlessBothAreFar()
{
    // (a) spikes: far for one tick, back within reach the next, never two in a row.
    {
        FightHold h;
        StartFightHold(h, ZfHold(), 7789);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(7789, 14, 5, 15.0f)};
        Tick(r, f);
        f.leadStaying = false;
        f.leadX = 20.0f;
        for (int i = 0; i < 30; ++i)
        {
            RangedYd(f, i % 2 ? 12.0f : 36.0f);
            Tick(r, f);
            CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced);
        }
    }
    // (b) the tank on the spot, a ranged bot far off: not the tank's walk.
    {
        FightHold h;
        StartFightHold(h, ZfHold(), 7789);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(7789, 14, 5, 15.0f)};
        Tick(r, f);
        f.leadStaying = false;
        RangedYd(f, 40.0f);
        f.leadX = 5.0f;
        for (int i = 0; i < 20; ++i)
            Tick(r, f);
        f.leadX = kHoldReturnYd; // exactly the walk back's limit is still the spot
        for (int i = 0; i < 5; ++i)
            Tick(r, f);
        CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced);
        f.leadX = kHoldReturnYd + 0.5f;
        Tick(r, f);
        Tick(r, f);
        CHECK(r.holdStands.empty() && r.holdStandsGen == 2);
    }
    // (c) the tank far off the spot, the ranged within 30 yd of it.
    {
        FightHold h;
        StartFightHold(h, ZfHold(), 7789);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(7789, 14, 5, 15.0f)};
        Tick(r, f);
        f.leadStaying = false;
        f.leadX = 28.0f;
        RangedYd(f, kHoldFollowRangedYd); // exactly the limit is within reach
        for (int i = 0; i < 20; ++i)
            Tick(r, f);
        CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced);
        // The same distance measured on the ground: 3D 40 yd with 15 yd of height is 37 on the ground.
        for (MemberFact& m : f.members)
            if (m.ranged)
            {
                m.yd = 32.0f;
                m.dz = 15.0f; // 28.3 yd on the ground
            }
        for (int i = 0; i < 20; ++i)
            Tick(r, f);
        CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1);
    }
}

// T3: the fight ends with the tank away: the hold walks it back and, once it
// stands on the spot, places the same three bots again (generation 3).
static void TestHoldStandsBackWhenTheTankIsBack()
{
    FightHold h;
    StartFightHold(h, ZfHold(), 7789);
    Run& r = h.r;
    Facts& f = h.f;
    f.anyInCombat = true;
    f.units = {Engaged(7789, 14, 5, 15.0f)};
    Tick(r, f);
    f.leadStaying = false;
    f.leadX = 12.0f;
    RangedYd(f, 36.0f);
    Tick(r, f);
    Tick(r, f);
    CHECK(r.holdStands.empty() && r.holdStandsGen == 2);
    // The fight is over; the hold sends the tank back.
    f.anyInCombat = false;
    f.units = {Unit(7789, 14, 5, false)};
    std::string order;
    for (int i = 0; i < 6 && order.compare(0, 5, "move ") != 0; ++i)
        order = Tick(r, f);
    CHECK(order == "move 0.0 0.0 0.0");
    CHECK(r.holdStands.empty() && r.holdStandsGen == 2);
    // It arrives (on stay again).
    f.leadX = 0.0f;
    f.leadStaying = true;
    RangedYd(f, 6.0f);
    for (int i = 0; i < 4 && !r.holdPlaced; ++i)
        Tick(r, f);
    CHECK(r.holdPlaced && r.holdStands.size() == 3 && r.holdStandsGen == 3);
    for (const HoldStand& s : r.holdStands)
        CHECK(s.name == "Quelinator" || s.name == "Rundar" || s.name == "Tobbert");
}

// T4: a dead lead bot is not followed: the places stay as they are (the rez
// and regroup rules apply).
static void TestHoldStandsStayWhenTheLeadIsDead()
{
    FightHold h;
    StartFightHold(h, ZfHold(), 7789);
    Run& r = h.r;
    Facts& f = h.f;
    f.anyInCombat = true;
    f.units = {Engaged(7789, 14, 5, 15.0f)};
    Tick(r, f);
    f.leadX = 40.0f;
    KillLead(f);
    RangedYd(f, 40.0f);
    for (int i = 0; i < 4; ++i)
        Tick(r, f);
    CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1);
}

// T5: only a hold's own fight releases: another step's fight (a stale list
// cannot exist today) and a hold fought before its event is on leave it alone.
static void TestHoldStandsReleaseOnlyInTheHoldStep()
{
    // A pull step's fight, the lead bot 12 yd from the step's point.
    PlanStep pull;
    pull.kind = PlanStepKind::Pull;
    pull.x = 0.0f;
    pull.radius = 10.0f;
    pull.entries = {7787};
    CHECK(ai::NormalizePlanStep(pull) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {pull, ZfHold()};
    Run r = Start(&plan, 0);
    r.eventOn = true; // stale
    HoldStand stale;
    stale.name = "Quelinator";
    r.holdStands = {stale};
    r.holdPlaced = true;
    r.holdStandsGen = 4;
    Facts f = Party();
    f.leadIsTank = true;
    f.anyInCombat = true;
    f.leadX = 12.0f;
    RangedYd(f, 36.0f);
    f.units = {Engaged(7787, 14, 5, 15.0f)};
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.holdStands.size() == 1 && r.holdStandsGen == 4 && r.holdPlaced);

    // The hold step before its event is on (eventOn false): not touched either.
    DungeonPlan plan2;
    plan2.steps = {Move(-30), ZfHold()};
    Run q = Start(&plan2, 1);
    q.holdStands = {stale};
    q.holdPlaced = true;
    q.holdStandsGen = 4;
    q.eventOn = false;
    Facts g = Party();
    g.leadIsTank = true;
    g.seen = false;
    g.anyInCombat = true;
    g.leadX = 12.0f;
    RangedYd(g, 36.0f);
    g.units = {Engaged(7787, 14, 5, 15.0f)};
    for (int i = 0; i < 5; ++i)
        Tick(q, g);
    CHECK(q.holdStandsGen == 4 && q.holdStands.size() == 1);
}

// T6: the r12-19z29 phase 2 replay (+105.9 .. +156 s): the tank takes 7789 at
// 15 yd, then 8876 at 8.8 and 7789 at 5, and chases down the stairs: 0, 12, 21,
// 28, 31 and 36 yd off the spot, the four ranged 8, 17, 27, 36, 38 and 40 yd
// from it (the live run: 36 yd median, 85 % of the frames on "stay"). The
// places are let go within two fight ticks of the ranged passing 30 yd.
static void TestZfPyramidPhase2Replay()
{
    FightHold h;
    StartFightHold(h, ZfHold(), 7789);
    Run& r = h.r;
    Facts& f = h.f;
    f.anyInCombat = true;
    f.units = {Engaged(7789, 14, 5, 15.0f), Engaged(8876, 9, 0, 8.8f), Engaged(7787, 5, 0, 5.0f)};
    std::string const first = Tick(r, f);
    CHECK(first.compare(0, 7, "attack ") == 0 && Has(r.note, "the tank takes"));
    f.leadStaying = false;
    float const away[] = {0.0f, 12.0f, 21.0f, 28.0f, 31.0f, 36.0f};
    float const behind[] = {8.0f, 17.0f, 27.0f, 36.0f, 38.0f, 40.0f};
    for (int i = 0; i < 6; ++i)
    {
        f.leadX = away[i];
        RangedYd(f, behind[i]);
        Tick(r, f);
        if (i < 4)
            CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1); // 36 yd is the first tick past 30
        else
            CHECK(r.holdStands.empty() && !r.holdPlaced);
    }
    CHECK(r.holdStandsGen == 2);
}

// The Uldaman Keepers' (radius 30) and Archaedas' (radius 45) holds (19z12, the
// stands' origin): the tank goes after a keeper or a statue 17 yd out while the
// ranged stand on their places 17-28 yd from it (within heal and cast range):
// the places stay through many rounds. A tank that chases 35 yd out with the
// ranged still on their places, 36 yd behind it, is out of heal range: the
// places go after two ticks (intended).
static void TestUldamanHoldsKeepTheirPlacesInReach()
{
    for (int variant = 0; variant < 2; ++variant)
    {
        PlanStep hold = variant == 0 ? ArchaedasHold(30.0f) : ArchaedasHold();
        if (variant == 0)
        {
            hold.entry = 1;
            hold.entries = {4857};
        }
        std::uint32_t const entry = variant == 0 ? 4857 : 2748;
        FightHold h;
        StartFightHold(h, hold, entry);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(entry, 11, 0, 11.0f)};
        std::string const order = Tick(r, f);
        CHECK(order.compare(0, 7, "attack ") == 0);
        f.leadStaying = false;
        std::vector<MemberFact*> ranged;
        for (MemberFact& m : f.members)
            if (m.ranged)
                ranged.push_back(&m);
        CHECK(ranged.size() == 3);
        float const spread[] = {17.0f, 22.0f, 28.0f};
        for (int round = 0; round < 40; ++round)
        {
            f.leadX = round % 3 ? 17.0f : 9.0f;
            for (int i = 0; i < 3; ++i)
            {
                ranged[static_cast<std::size_t>(i)]->yd = spread[i];
                ranged[static_cast<std::size_t>(i)]->dz = 0.0f;
            }
            Tick(r, f);
            CHECK(r.holdStands.size() == 3 && r.holdStandsGen == 1 && r.holdPlaced && r.holdReleases == 0);
        }
        // 35 yd out, the ranged still on their places.
        f.leadX = 35.0f;
        RangedYd(f, 36.0f);
        Tick(r, f);
        CHECK(r.holdStands.size() == 3);
        Tick(r, f);
        CHECK(r.holdStands.empty() && r.holdStandsGen == 2 && !r.holdPlaced && r.holdReleases == 1);
    }
}

static void TestApproachNotReadIsNotNoPath()
{
    // Run 3, baelog pull 7: the walk back to the stand point ended on a tick
    // whose facts were read during that walk (no approach hop asked for), and
    // the run paused with "no walkable path toward the pack" although the
    // navmesh path from the entrance is complete.
    PlanStep pull;
    pull.kind = PlanStepKind::Pull;
    pull.x = -274.05f;
    pull.y = 138.45f;
    pull.z = -47.3f;
    pull.radius = 13.1f;
    pull.entries = {4852, 4851};
    CHECK(ai::NormalizePlanStep(pull) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {Move(-236.5f, 54.9f), pull};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadX = -236.5f;
    f.leadY = 54.9f;
    f.seen = false;
    f.approachKnown = false;
    f.approachRead = false;
    CHECK(Tick(r, f).empty());
    CHECK(r.state == State::Running && Has(r.note, "reading the way") && r.approachHops == 0);
    // The next tick asks the navmesh: the hop goes out.
    f.approachRead = true;
    f.approachKnown = true;
    f.approachX = -249.9f;
    f.approachY = 132.8f;
    f.approachZ = -46.7f;
    CHECK(Tick(r, f) == "move -249.9 132.8 -46.7");
    // Read and no path at all: the stand search comes first.
    Run n = Start(&plan, 1);
    f.approachKnown = false;
    Tick(n, f);
    CHECK(n.state == State::Running && n.approachStandWanted && Has(n.note, "no walkable path toward the pack"));
}

// Zul'Farrak's Bly hold (r14-19z32 slot 2, leg bly, steps 223-225): a hold
// done by its units (no done flag), entries 7604,7608,7606,7605, radius 25,
// 300 s. Bly (7604) is seen friendly after the gossip; 10 s later he, Oro and
// Raven turn hostile and are in the fight on the same tick (the fight branch
// ran, HoldStep never saw an awake unit before the fight). Murta (7608) is
// never in the radius (he died 69 yd off). The three die, the fight ends, the
// tank walks back on the spot: the hold ends there. The live run held 300 s
// twice and paused "event not done after 300 s (3 of 3 down)": the fight
// branch counted the event but never marked it started.
static PlanStep BlyHold()
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.timeoutS = 300;
    s.radius = 25.0f;
    s.entries = {7604, 7608, 7606, 7605};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static void TestBlyHoldEndsWhenTheFightKilledTheCrew()
{
    FightHold h;
    StartFightHold(h, BlyHold(), 7604);
    Run& r = h.r;
    Facts& f = h.f;
    f.units = {Unit(7604, 5, 0, false)};
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && !r.eventStarted && r.eventTotal == 1);
    // Hostile and in the fight on the same tick.
    f.anyInCombat = true;
    f.units = {Engaged(7604, 5, 0, 5.0f), Engaged(7606, 6, 2, 6.0f), Engaged(7605, -5, 3, 6.0f)};
    Tick(r, f);
    CHECK(r.step == 1 && r.eventTotal == 3 && r.eventUp == 3);
    CHECK(r.eventStarted);
    f.units = {Engaged(7604, 5, 0, 5.0f), Engaged(7605, -5, 3, 6.0f)};
    f.eventDown = 1;
    Tick(r, f);
    f.units = {Engaged(7604, 5, 0, 5.0f)};
    f.eventDown = 2;
    Tick(r, f);
    CHECK(r.step == 1);
    // The last one dies: "3 of 3 down" on the fight's last tick, then the fight is over.
    f.units.clear();
    f.eventDown = 3;
    Tick(r, f);
    f.anyInCombat = false;
    for (int i = 0; i < 5 && r.step == 1; ++i)
        Tick(r, f);
    CHECK(r.state == State::Running && r.step == 2);
    CHECK(Has(r.note, "every unit of it is dead") && Has(r.note, "3 of 3 down"));
}

// The same awake-in-the-fight start must not mark a data hold's encounter
// started: Archaedas's statues may wake before data 2 leaves 0, and a hold
// marked started reads a 0 as "back to 0: the encounter reset" (EventFailed)
// instead of waiting kEventStartMs for the start to take.
static void TestFightDoesNotStartADataHold()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 0; // NOT_STARTED: the ritual has not taken yet
    f.units = {Unit(2748, 11, 0, false)};
    Tick(r, f);
    CHECK(r.step == 1 && r.eventOn && !r.eventStarted);
    f.anyInCombat = true;
    f.units = {Engaged(7309, 6, 0, 6.0f)};
    Tick(r, f);
    CHECK(r.eventUp == 1 && !r.eventStarted);
    f.anyInCombat = false;
    f.units = {Unit(2748, 11, 0, false)};
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1 && !Has(r.note, "event failed"));
}

// The Codex review of 81b9fc71: a units hold whose crew is hostile and in the
// fight on the hold's very first tick (no HoldStep tick before it, so the
// event was never on and the fight branch never counted it): the three die
// and the hold ends with "3 of 3 down". A data hold (flag 8) fought on its
// first tick is left as it was: not on, not started, by the fight alone.
static void TestBlyHoldFoughtOnItsFirstTickEnds()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), BlyHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.anyInCombat = true;
    f.units = {Engaged(7604, 5, 0, 5.0f), Engaged(7606, 6, 2, 6.0f), Engaged(7605, -5, 3, 6.0f)};
    CHECK(!r.eventOn);
    Tick(r, f);
    CHECK(r.step == 1 && r.eventOn && r.eventStarted && r.eventTotal == 3);
    f.units.clear();
    f.eventDown = 3;
    Tick(r, f);
    f.anyInCombat = false;
    for (int i = 0; i < 5 && r.step == 1; ++i)
        Tick(r, f);
    CHECK(r.state == State::Running && r.step == 2);
    CHECK(Has(r.note, "every unit of it is dead") && Has(r.note, "3 of 3 down"));

    // The fight alone (a party fight near the spot, Bly still friendly) puts
    // the event on but does not start it: only an awake unit does.
    Run q = Start(&plan, 1);
    Facts h = Party();
    h.leadIsTank = true;
    h.leadStaying = true;
    h.anyInCombat = true;
    h.units = {Unit(7604, 5, 0, false)};
    Tick(q, h);
    CHECK(q.step == 1 && q.eventOn && !q.eventStarted);

    DungeonPlan zf;
    zf.steps = {Move(-30), ZfHold(), DoorWait()};
    Run z = Start(&zf, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.anyInCombat = true;
    g.units = {Engaged(7789, 5, 0, 5.0f)};
    // A data-completed hold can guard its awake unit before its first idle tick;
    // the creature read still cannot mark the instance event started or done.
    CHECK(Tick(z, g) == "attack " + std::to_string(g.units[0].guid) + " Trian");
    CHECK(z.step == 1 && z.eventOn && !z.eventStarted && z.holdUnstayed);
}

// Zul'Farrak's Farraki Arena (Champion Razjal the Quick 62498): the run
// leader's rows are `gossip 62498 param 1` then a units hold (no done flag,
// flags 16384 kPlanFlagResetToGossip) with entries 62498,62496,62497,62499,
// radius 35, 600 s. The three champions
// stand faction 35 and friendly, then turn hostile 13 s after the gossip. The
// core script (farraki_arena.cpp ResetArena) makes all three friendly and
// faction 35 again and restores the gossip on a wipe or an evade: the units
// hold must go back to the gossip (the step that started it), not sit out the
// 600 s timeout.
static PlanStep ArenaGossip()
{
    PlanStep s;
    s.kind = PlanStepKind::Gossip;
    s.entry = 62498;
    s.param = 1;
    s.x = 4.0f;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static PlanStep ArenaHold()
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.flags = ai::kPlanFlagResetToGossip;
    s.timeoutS = 600;
    s.radius = 35.0f;
    s.entries = {62498, 62496, 62497, 62499};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// The arena crew alive and friendly again with the party in no fight: the
// script's ResetArena. Razjal (62498, the hold's first entry), Kath'zen
// (62496) and Juthza (62497) are back in the radius.
static Facts ArenaReset(const Facts& base)
{
    Facts f = base;
    f.anyInCombat = false;
    f.units = {Unit(62498, 5, 0, false), Unit(62496, 10, 0, false), Unit(62497, 6, 2, false)};
    return f;
}

static void TestArenaHoldResetGoesBackToTheGossip()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    // The event started: Kath'zen turned hostile in the fight.
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.step == 2 && r.eventStarted && r.eventUp == 1);
    // The reset: all three friendly and alive again, no fight. Exactly 5 s of
    // such ticks and the hold goes back to the gossip and pauses (the 4 s
    // test below pins the other side of the boundary).
    f = ArenaReset(f);
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && r.state == State::Paused);
    CHECK(Has(r.note, "event reset") && Has(r.note, "starts it again at step 2 (gossip)"));
}

static void TestArenaHoldResetNeedsFiveSeconds()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted);
    // 4 s of reset ticks is under the 5 s: still in the hold, not paused.
    f = ArenaReset(f);
    for (int i = 0; i < 4; ++i)
        Tick(r, f);
    CHECK(r.step == 2 && r.state == State::Running);
    CHECK(!Has(r.note, "event failed") && !Has(r.note, "event reset"));
}

static void TestArenaHoldNotStartedIsNoReset()
{
    // The 13 s intro: the units are alive and friendly from the first tick and
    // were never hostile, so the event never started and nothing resets. 20 s
    // of it leaves the hold in place (the timeout rule is unchanged).
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.units = {Unit(62498, 5, 0, false), Unit(62496, 10, 0, false), Unit(62497, 6, 2, false)};
    for (int i = 0; i < 20; ++i)
        Tick(r, f);
    CHECK(r.step == 2 && r.state == State::Running && !r.eventStarted);
    CHECK(!Has(r.note, "event failed") && !Has(r.note, "event reset"));
}

static void TestArenaHoldInFightIsNoReset()
{
    // The arena's units are back friendly but the party is still in a fight (a
    // patrol add): no reset until the fight is over.
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.step == 2);
    f = ArenaReset(f);
    f.anyInCombat = true;
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(r.step == 2 && r.state == State::Running && !Has(r.note, "event reset"));
    CHECK(!UnitsHoldResetSeen(r, f, *Current(r)));
}

static void TestArenaWipeRearmsTheGossipOnce()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.step == 2);
    // The wipe recovery: the party is dead/regrouping, the units are back at
    // once, no 5 s wait: the regroup re-arms to the gossip. The tick counts
    // the event's units (CountEvent) before the wipe branch reads them.
    f = ArenaReset(f);
    CountEvent(r, f, *Current(r));
    CHECK(RearmEventOnWipe(r, f));
    CHECK(r.step == 1 && r.eventRetry);
    // A second time in the same run does not re-arm again.
    r.step = 2;
    CHECK(!RearmEventOnWipe(r, f));
}

static void TestArenaWipeRearmsTheGossipOnTheTick()
{
    // The production path: the wipe regroup branch reaches RearmEventOnWipe
    // before the step dispatch does, so the rearm must read this tick's units
    // (the fighting block counted the previous tick's, with the units hostile).
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    // Tick 1: the event started in the fight.
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.step == 2);
    // Tick 2: the party wiped, the script reset the units (friendly, no fight).
    f = ArenaReset(f);
    f.dead = 5;
    f.alive = 0;
    Tick(r, f);
    CHECK(r.step == 1); // the wipe recovery re-armed to the gossip
}

// The party up and back at the hold, the arena reset: the lead bot on the plan's last move point before the hold
// (the regroup's walk back is done there; the hold spot is 30 yd on, in sight).
static Facts UpAtTheHold()
{
    Facts f = ArenaReset(Party());
    f.leadX = -30.0f;
    return f;
}

// The party up again after a wipe: the full wipe's return lands it on the plan point it stands on only on the glue's
// own read of that point (7b06998a9), and the run goes on from that step (step 0 here, the plan's last move before the
// gossip), not at the hold. So the helper plays the run the way it goes on: the landing, the walk to the gossip NPC and
// the gossip order, the module's answer (the event starts again), the crew turning hostile in the fight at the hold
// (eventStarted, the latch), and the arena reset as `f` carries it. What the tests below assert, the reset read inside
// the hold within its 5 s window, then runs at the hold with `f` as the last tick's facts.
static void BackAtTheHoldAfterTheReturn(Run& r, Facts& f)
{
    for (int i = 0; i < 6 && r.step == 2; ++i)
    {
        if (r.rescueScanWanted)
        {
            f.rescueRead = true;
            f.rescueReadX = r.rescueScanX;
            f.rescueReadY = r.rescueScanY;
            f.rescueReadZ = r.rescueScanZ;
            f.rescueReach.clear();
        }
        Tick(r, f);
    }
    CHECK(r.step == 0 && Has(r.note, "already stands at the point of step 1"));
    Tick(r, f); // step 0 done: on to the gossip row
    CHECK(r.step == 1);
    // The lead bot at the NPC: the gossip order goes out, the module answers "done" (taskReply 1).
    Facts g = f;
    g.leadX = 4.0f;
    g.units.clear();
    std::string const order = Tick(r, g);
    CHECK(order.compare(0, 11, "gossip 6249") == 0);
    g.taskReply = 1;
    Tick(r, g);
    CHECK(r.step == 2 && !r.resetHoldStarted);
    // The event starts again: the crew turns hostile in the fight at the hold.
    g.taskReply = 0;
    g.leadX = -30.0f;
    g.anyInCombat = true;
    g.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, g);
    CHECK(r.step == 2 && r.eventStarted && r.resetHoldStarted);
    // The reset (the caller's `f`): its 5 ticks follow.
}

static void TestArenaSecondWipeGoesBackToTheGossip()
{
    // The first wipe re-arms to the gossip (once). The event's second attempt starts and is wiped too: no second
    // re-arm, but the event WAS started, so the reset is read when the party is back and the crew friendly again.
    // ResetStep clears eventStarted on that wipe; Run::resetHoldStarted is the latch that keeps the start.
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.resetHoldStarted && r.step == 2);
    f = ArenaReset(f);
    f.dead = 5;
    f.alive = 0;
    f.leadAlive = false;
    Tick(r, f);
    CHECK(r.step == 1 && r.eventRetry && r.eventRearmed.count(1) == 1);
    // The run is back at the hold (the gossip said the event started again) for its second attempt: it turns
    // hostile and is wiped in it.
    r.step = 2;
    f = Party();
    f.leadX = -30.0f;
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.resetHoldStarted && r.step == 2);
    f = ArenaReset(f);
    f.dead = 5;
    f.alive = 0;
    f.leadAlive = false;
    Tick(r, f);
    CHECK(r.step == 2 && !r.eventStarted && r.resetHoldStarted); // no second re-arm, the latch kept
    CHECK(r.eventRearmed.size() == 1);
    // Up at the spot, the whole crew friendly: the reset comes within the 5 s window.
    f = UpAtTheHold();
    BackAtTheHoldAfterTheReturn(r, f);
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && r.state == State::Paused);
    CHECK(Has(r.note, "event reset") && Has(r.note, "starts it again at step 2 (gossip)"));
}

static void TestArenaResetReadAfterAnOutOfSightRegroupTick()
{
    // The wipe's regroup tick came with the lead bot more than 60 yd from the spot: nothing of the arena was read
    // (no units), so no re-arm. ResetStep cleared eventStarted; once back in range, the latch still says the event
    // had started, and the reset is read (it used to wait out the 600 s).
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), ArenaHold()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.resetHoldStarted);
    Facts far = ArenaReset(Party());
    far.leadX = 100.0f;
    far.seen = false;
    far.units.clear();
    far.dead = 5;
    far.alive = 0;
    far.leadAlive = false;
    Tick(r, far);
    CHECK(r.step == 2 && !r.eventStarted && r.resetHoldStarted);
    CHECK(r.eventRearmed.empty());
    f = UpAtTheHold();
    BackAtTheHoldAfterTheReturn(r, f);
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && r.state == State::Paused);
    CHECK(Has(r.note, "event reset"));
}

static void TestArenaHoldWithoutTheFlagIsNoReset()
{
    // The mutation guard: the same reset ticks on a hold whose row does not set
    // kPlanFlagResetToGossip leave the hold in place. The flag is what makes
    // the reset read opt-in, not the shape of the units.
    PlanStep hold = ArenaHold();
    hold.flags = 0;
    CHECK(ai::NormalizePlanStep(hold) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {Move(-30), ArenaGossip(), hold};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.anyInCombat = true;
    f.units = {Engaged(62496, 10, 0, 10.0f)};
    Tick(r, f);
    CHECK(r.eventStarted && r.step == 2);
    f = ArenaReset(f);
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(r.step == 2 && r.state == State::Running);
    CHECK(!Has(r.note, "event reset") && !Has(r.note, "event failed"));
    CHECK(!UnitsHoldResetSeen(r, f, *Current(r)));
}

static void TestArenaHoldWithoutAGossipIsNoReset()
{
    // The flag alone is not enough: the step to go back to must be the gossip
    // that started the event. A flagged hold with no gossip before it (or with
    // a ritual there) reads no reset and waits out its timeout as before.
    {
        DungeonPlan plan;
        plan.steps = {Move(-30), ArenaHold()};
        Run r = Start(&plan, 1);
        Facts f = Party();
        f.anyInCombat = true;
        f.units = {Engaged(62496, 10, 0, 10.0f)};
        Tick(r, f);
        CHECK(r.eventStarted && r.step == 1);
        f = ArenaReset(f);
        for (int i = 0; i < 10; ++i)
            Tick(r, f);
        CHECK(r.step == 1 && r.state == State::Running);
        CHECK(!Has(r.note, "event reset") && !Has(r.note, "event failed"));
        CHECK(!UnitsHoldResetSeen(r, f, *Current(r)));
    }
    {
        PlanStep ritual;
        ritual.kind = PlanStepKind::Ritual;
        ritual.entry = 1;
        ritual.param = 3;
        CHECK(ai::NormalizePlanStep(ritual) == PlanStepRefusal::None);
        DungeonPlan plan;
        plan.steps = {Move(-30), ritual, ArenaHold()};
        Run r = Start(&plan, 2);
        Facts f = Party();
        f.anyInCombat = true;
        f.units = {Engaged(62496, 10, 0, 10.0f)};
        Tick(r, f);
        CHECK(r.eventStarted && r.step == 2);
        f = ArenaReset(f);
        for (int i = 0; i < 10; ++i)
            Tick(r, f);
        CHECK(r.step == 2 && r.state == State::Running);
        CHECK(!Has(r.note, "event reset") && !Has(r.note, "event failed"));
        CHECK(!UnitsHoldResetSeen(r, f, *Current(r)));
    }
}

static void TestUnflaggedUnitsHoldsFriendlyAgainAreNoResets()
{
    // Bly's crew, the Sunken Temple and Stratholme holds: units holds whose
    // first entry counts while still friendly. A crew that evades or drops
    // hostility and turns friendly again is not a reset without the flag, so
    // the hold goes on instead of pausing the run.
    PlanStep bly = BlyHold();
    PlanStep temple;
    temple.kind = PlanStepKind::Hold;
    temple.timeoutS = 300;
    temple.radius = 30.0f;
    temple.entries = {8580};
    CHECK(ai::NormalizePlanStep(temple) == PlanStepRefusal::None);
    PlanStep stratholme;
    stratholme.kind = PlanStepKind::Hold;
    stratholme.timeoutS = 300;
    stratholme.radius = 68.0f;
    stratholme.entries = {10440, 10416, 10417};
    CHECK(ai::NormalizePlanStep(stratholme) == PlanStepRefusal::None);
    struct Case
    {
        PlanStep hold;
        std::uint32_t gossip;
    };
    Case const cases[] = {{bly, 7604}, {temple, 8580}, {stratholme, 10440}};
    for (const Case& c : cases)
    {
        PlanStep gossip;
        gossip.kind = PlanStepKind::Gossip;
        gossip.entry = c.gossip;
        gossip.param = 1;
        CHECK(ai::NormalizePlanStep(gossip) == PlanStepRefusal::None);
        DungeonPlan plan;
        plan.steps = {Move(-30), gossip, c.hold};
        Run r = Start(&plan, 2);
        Facts f = Party();
        f.anyInCombat = true;
        f.units = {Engaged(c.hold.entries.front(), 10, 0, 10.0f)};
        Tick(r, f);
        CHECK(r.step == 2 && r.eventStarted);
        f.anyInCombat = false;
        f.units = {Unit(c.hold.entries.front(), 5, 0, false)};
        for (int i = 0; i < 10; ++i)
            Tick(r, f);
        CHECK(r.step == 2 && r.state == State::Running);
        CHECK(!Has(r.note, "event reset") && !Has(r.note, "event failed"));
        CHECK(!UnitsHoldResetSeen(r, f, *Current(r)));
    }
}

static void TestBlyHoldUnchangedByTheResetRule()
{
    // Bly's crew turns hostile and dies in the fight: "event done" as today.
    {
        FightHold h;
        StartFightHold(h, BlyHold(), 7604);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(7604, 5, 0, 5.0f), Engaged(7606, 6, 2, 6.0f), Engaged(7605, -5, 3, 6.0f)};
        Tick(r, f);
        CHECK(r.eventStarted && r.step == 1);
        f.units = {Engaged(7604, 5, 0, 5.0f)};
        f.eventDown = 2;
        Tick(r, f);
        f.units.clear();
        f.eventDown = 3;
        Tick(r, f);
        CHECK(r.step == 1);
        f.anyInCombat = false;
        for (int i = 0; i < 5 && r.step == 1; ++i)
            Tick(r, f);
        CHECK(r.step == 2 && Has(r.note, "every unit of it is dead"));
    }
    // Bly alive and hostile for 10 s: the hold's units are not friendly, so
    // nothing resets (the awake unit is the event, not a reset).
    {
        FightHold h;
        StartFightHold(h, BlyHold(), 7604);
        Run& r = h.r;
        Facts& f = h.f;
        f.anyInCombat = true;
        f.units = {Engaged(7604, 5, 0, 5.0f)};
        for (int i = 0; i < 10; ++i)
            Tick(r, f);
        CHECK(r.step == 1 && r.state == State::Running && !Has(r.note, "event reset"));
    }
}


// Scarlet Monastery's Mograine 3976 and Whitemane 3977 as one hold (SM-CATHEDRAL-MOGRAINE-2026-10-23 fix 3, the plan
// shape turtle-agent writes for a boss hold with a value): instance data 1, value 4, flag 8 alone, timeout 600 s. The
// pair's data keeps its own numbers (1 in progress, 2 Mograine died once, 3 revived, 4 both dead): 2 is no FAIL, 3 is
// no DONE, 0 is no reset; only 4 ends the hold. The fight is the hold's: it is bounded by the 600 s timeout, not by
// the boss ceiling, and an unattackable unit (Mograine's fake death) never ends it.
static PlanStep MograineHold()
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.entry = 1;
    s.param = 4;
    s.flags = ai::kPlanFlagDoneData;
    s.timeoutS = 600;
    s.radius = 35.0f;
    s.entries = {3976, 3977};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// #243 round 1: Zul'Farrak's Bly hold done by its units with kPlanFlagDeadGossipOk (32768): the gossip row before it counted its
// dead NPC as done (dead_is_done, 512), so the crew can never be turned hostile (only Bly's own script does, and he lies dead).
// The hold then ends as soon as no unit of it is hostile: at once when all four lie dead, and with the same note when only
// friendly survivors are left. Without the gossip's dead note (a run resumed at the hold) it waits for a hostility as before.
static const char* const kCrewDeadAnswer =
    "no-npc: No living NPC of that entry is within 40 yd of the bot: a dead one lies nearby: Sergeant Bly (7604) "
    "lies dead 3 yd away and respawns in 6 d 23 h (604800 s spawn timer).";

static PlanStep DeadBlyGossip()
{
    PlanStep s;
    s.kind = PlanStepKind::Gossip;
    s.entry = 7604;
    s.param = 1;
    s.flags = ai::kPlanFlagDeadNpcIsDone;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static PlanStep BlyHoldDeadGossip()
{
    PlanStep s = BlyHold();
    s.flags = ai::kPlanFlagDeadGossipOk;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// The gossip row ran to its dead-NPC "counted done": the run stands on the flagged hold (step 2).
static Run StartAfterTheDeadGossip(const DungeonPlan* plan)
{
    Run r = Start(plan, 1);
    Facts f = Party();
    std::string const order = Tick(r, f);
    CHECK(order.compare(0, 11, "gossip 7604") == 0);
    OrderRefused(r, order, kCrewDeadAnswer);
    CHECK(r.state == State::Running && r.step == 2);
    CHECK(Has(r.note, "counted done"));
    return r;
}

static void TestDeadGossipHoldEndsAtOnceWhenAllLieDead()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), DeadBlyGossip(), BlyHoldDeadGossip(), Move(30)};
    Run r = StartAfterTheDeadGossip(&plan);
    Facts f = Party();
    f.units.clear();
    f.eventDown = 4; // the four corpses are in sight
    Tick(r, f);
    CHECK(r.step == 3 && r.state == State::Running);
    CHECK(Has(r.note, "event done: the NPC that starts it was dead and no unit of it is hostile"));
    CHECK(Has(r.note, "(4 of 4 down)"));
}

static void TestDeadGossipHoldEndsWithFriendlySurvivors()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), DeadBlyGossip(), BlyHoldDeadGossip(), Move(30)};
    Run r = StartAfterTheDeadGossip(&plan);
    Facts f = Party();
    // Bly died; Murta and Oro stand friendly (faction 35) and cannot be turned: no pull reaches them.
    f.units = {Unit(7608, 5, 0, false), Unit(7606, 10, 0, false)};
    f.eventDown = 2;
    Tick(r, f);
    CHECK(r.step == 3 && r.state == State::Running);
    CHECK(Has(r.note, "event done: the NPC that starts it was dead and no unit of it is hostile"));
    CHECK(Has(r.note, "(2 of 2 down)"));
}

static void TestDeadGossipHoldWithoutTheDeadNoteWaits()
{
    // The latch is the gossip row's own tick: a run resumed at the hold (Start past the gossip) never saw it, so the flag
    // alone changes nothing and the hold waits for a unit to turn hostile, as an unflagged units hold does.
    DungeonPlan plan;
    plan.steps = {Move(-30), DeadBlyGossip(), BlyHoldDeadGossip(), Move(30)};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.units = {Unit(7608, 5, 0, false), Unit(7606, 10, 0, false)};
    f.eventDown = 2;
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(r.step == 2 && r.state == State::Running);
    CHECK(!Has(r.note, "the NPC that starts it was dead"));
}

static void TestDeadGossipHoldWithoutAStartStepDoesNotEnd()
{
    // A flagged hold with no gossip before it (the plan starts at the hold): there is no startNpcDeadStep and no
    // event start step, both npos. They must not match: the hold waits for a hostile unit, as the rule above does.
    DungeonPlan plan;
    plan.steps = {Move(-30), BlyHoldDeadGossip(), Move(30)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(7608, 5, 0, false), Unit(7606, 10, 0, false)};
    f.eventDown = 2;
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && r.state == State::Running);
    CHECK(r.startNpcDeadStep == static_cast<std::size_t>(-1) && EventStartStep(r) == static_cast<std::size_t>(-1));
    CHECK(!Has(r.note, "the NPC that starts it was dead"));
}

// Zul'Farrak's pyramid event (TBF #953, live run zf-3): the hold at the stairs top waits for instance data 1 to read 3 (wave 1).
// The script only raises that value, and a wipe in wave 3 (data 7) sent the run back to this hold, which then waited the 90 s
// for a 3 that never came again ("event not done after 90 s (18 of 18 down)"). With kPlanFlagDoneDataAtLeast the hold is done
// at 3 or more; without it the exact read is unchanged.
static PlanStep ZfPyramidWaveHold(bool atLeast)
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.entry = 1;
    s.param = 3;
    s.flags = ai::kPlanFlagDoneData | (atLeast ? ai::kPlanFlagDoneDataAtLeast : 0u);
    s.timeoutS = 90;
    s.radius = 30.0f;
    s.entries = {7787, 7788, 7789, 8876, 8877};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static void TestDataAtLeastHoldIsDonePastItsValue()
{
    CHECK(ai::kPlanFlagDoneDataAtLeast == 2097152);
    PlanStep const exact = ZfPyramidWaveHold(false);
    PlanStep const atLeast = ZfPyramidWaveHold(true);
    Facts k;
    k.eventData = 2;
    CHECK(HoldDoneNote(atLeast, k).empty() && HoldDoneNote(exact, k).empty());
    k.eventData = 3;
    CHECK(HoldDoneNote(atLeast, k) == "event done: data 1 reads 3");
    CHECK(HoldDoneNote(exact, k) == "event done: data 1 reads 3");
    k.eventData = 7;
    CHECK(HoldDoneNote(atLeast, k) == "event done: data 1 reads 7 (past 3)");
    CHECK(HoldDoneNote(exact, k).empty());
    k.eventData = -1; // the map has no instance data: never done
    CHECK(HoldDoneNote(atLeast, k).empty());
    // The run, back at the hold after a wipe in wave 3: the exact row waits out its 90 s and pauses (the live pause), the
    // at-least row ends on the first tick.
    for (bool const flag : {false, true})
    {
        DungeonPlan plan;
        plan.steps = {Move(-30), ZfPyramidWaveHold(flag), DoorWait()};
        Run r = Start(&plan, 1);
        Facts f = Party();
        f.units = {};
        f.eventData = 7;
        for (int i = 0; i < 100 && r.state == State::Running && r.step == 1; ++i)
            Tick(r, f);
        if (flag)
            CHECK(r.state == State::Running && r.step == 2); // the door wait's note follows on the same tick
        else
            CHECK(r.state == State::Paused && r.step == 1 && Has(r.note, "event not done after 90 s"));
    }
}

// The flag is for a data hold with a phase value: any other row, and an encounter hold, refuse it (BadParam).
static void TestDataAtLeastFlagIsRefusedElsewhere()
{
    PlanStep unitsHold = ZfPyramidWaveHold(false);
    unitsHold.flags = ai::kPlanFlagDoneDataAtLeast;
    CHECK(ai::NormalizePlanStep(unitsHold) == PlanStepRefusal::BadParam);
    PlanStep objectHold = ZfPyramidWaveHold(false);
    objectHold.flags = ai::kPlanFlagDoneObject | ai::kPlanFlagDoneDataAtLeast;
    CHECK(ai::NormalizePlanStep(objectHold) == PlanStepRefusal::BadParam);
    PlanStep encounterHold = ZfPyramidWaveHold(false);
    encounterHold.flags = ai::kPlanFlagDoneData | ai::kPlanFlagEncounter | ai::kPlanFlagDoneDataAtLeast;
    CHECK(ai::NormalizePlanStep(encounterHold) == PlanStepRefusal::BadParam);
    PlanStep move = Move(5.0f);
    move.flags = ai::kPlanFlagDoneDataAtLeast;
    CHECK(ai::NormalizePlanStep(move) == PlanStepRefusal::BadParam);
}

static void TestMograineWhitemaneHoldWaitsForValueFour()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), MograineHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(3976, 14, 0, true)};
    // 0 (not started), 1, 2 (died once), 3 (revived), and 0 again: none ends or fails the hold.
    for (long long data : {0LL, 1LL, 2LL, 3LL, 0LL, 2LL})
    {
        f.eventData = data;
        for (int i = 0; i < 40; ++i)
            Tick(r, f);
        CHECK(r.state == State::Running && r.step == 1);
        CHECK(!Has(r.note, "event failed") && !Has(r.note, "event done"));
        CHECK(r.eventMs < 600000u);
    }
    // In a fight past the boss ceiling (420 s): the hold's 600 s bound it, and an unattackable engaged unit (Mograine
    // unselectable in his fake death) does not end it.
    f.eventData = 2;
    f.anyInCombat = true;
    f.engagedRead = true;
    UnitFact mograine = Unit(3976, 14, 0, true);
    mograine.engaged = true;
    mograine.attackable = false;
    f.engagedUnits = {mograine};
    r.fighting = true;
    r.fightMs = kBossFightCapMs + 10000;
    for (int i = 0; i < 20; ++i)
        Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1 && r.fighting);
    CHECK(!UnattackableFightLetGo(r, f));
    // 4: both dead, the hold is done, in the fight too.
    f.eventData = 4;
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 2); // the fight's note follows on the same tick
    // ... and out of a fight, with its note.
    Run d = Start(&plan, 1);
    Facts h = Party();
    h.units = {Unit(3976, 14, 0, true)};
    h.eventData = 3;
    Tick(d, h);
    CHECK(d.step == 1);
    h.eventData = 4;
    Tick(d, h);
    CHECK(d.state == State::Running && d.step == 2); // the door wait runs on the same tick
    CHECK(HoldDoneNote(MograineHold(), h) == "event done: data 1 reads 4");
    h.eventData = 3;
    CHECK(HoldDoneNote(MograineHold(), h).empty());
    // The same row with the encounter flag (the default boss hold) would have failed on data 2.
    DungeonPlan enc;
    PlanStep e = MograineHold();
    e.param = 3;
    e.flags = ai::kPlanFlagDoneData | ai::kPlanFlagEncounter;
    enc.steps = {Move(-30), e, DoorWait()};
    Run x = Start(&enc, 1);
    Facts g = Party();
    g.units = {Unit(3976, 14, 0, true)};
    g.eventData = 2;
    Tick(x, g);
    CHECK(x.state == State::Paused && Has(x.note, "event failed"));
}

// The Dire Maul West crystal holds (spec dmw-crystal-done 5b): a hold done by its
// object reads the object's state in its waiting notes. Entry 177259, done when
// ACTIVE (1).
static PlanStep CrystalHold(std::uint32_t timeoutS = 2)
{
    PlanStep s;
    s.kind = PlanStepKind::Hold;
    s.entry = 177259;
    s.param = 1;
    s.flags = ai::kPlanFlagDoneObject;
    s.timeoutS = timeoutS;
    s.radius = 25.0f;
    s.entries = {11483, 11480};
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// T1 (the r39s2 case): the crystal still reads READY (0) while the hold waits
// for ACTIVE (1). The hold runs to its timeout and its pause note shows the
// read beside the wait.
static void TestCrystalHoldWaitsForActive()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrystalHold(), Move(30)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(11483, 11, 0, true)};
    f.objectState = 0;
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1 && r.phase == Phase::Hold);
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1);
    CHECK(Has(r.note, "event: holding the spot"));
    CHECK(Has(r.note, "object 177259 reads 0 ready, waits for 1 active"));
    Tick(r, f);
    Tick(r, f);
    CHECK(r.state == State::Paused && r.step == 1);
    CHECK(Has(r.note, "event not done after 2 s"));
    CHECK(Has(r.note, "object 177259 reads 0 ready, waits for 1 active"));
}

// T2 (the r39 step-491 case): the crystal is not found within 30 yd of the
// spot. The notes say so instead of a read.
static void TestCrystalHoldMissingObject()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrystalHold(), Move(30)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(11483, 11, 0, true)};
    f.objectState = -1;
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1 && r.phase == Phase::Hold);
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1);
    CHECK(Has(r.note, "object 177259 not found within 30 yd of the spot"));
    Tick(r, f);
    Tick(r, f);
    CHECK(r.state == State::Paused && r.step == 1);
    CHECK(Has(r.note, "object 177259 not found within 30 yd of the spot"));
}

// T3: the crystal reads ACTIVE (1): the hold ends, with the existing note.
static void TestCrystalHoldDoneWhenActive()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrystalHold(), Move(30)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.units = {Unit(11483, 11, 0, true)};
    f.objectState = 1;
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 2);
    CHECK(HoldDoneNote(CrystalHold(), f) == "event done: object 177259 is in state 1");
}

// The mutation guard for the spec's "append for non-object holds" mutation: a
// units hold's exact notes carry no object read. If the read ever leaked into
// a non-object hold, this exact-note check fails.
static void TestUnitsHoldNotesCarryNoObjectRead()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), BlyHold(), Move(30)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.units = {Unit(7604, 11, 0, true)};
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 1 && r.phase == Phase::Hold);
    CHECK(r.note == "event: holding the spot (0 of 1 down, 1 awake)");
    f.units.clear();
    f.eventDown = 1;
    Tick(r, f);
    CHECK(r.state == State::Running && r.step == 2);
    CHECK(r.note == "event done: every unit of it is dead (1 of 1 down)");
}

// Review round 3 Opus fix 2: while the run holds at a closed door (doorPaused)
// the per-tick hold-done rule must not end the pause: only the door read open
// (DoorOpenWhilePaused) or the skip lets it on.
static void TestPausedHoldDoneLeavesADoorHold()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run r = Start(&plan, 1);
    PauseDoor(r, 0, "open it with Door Opener (item 1)", "the way is locked: the bots wait before it");
    CHECK(r.state == State::Paused && r.doorPaused);
    Facts f = Party();
    f.seen = false;
    f.eventData = 3; // the hold's own event done, but the door still shut
    CHECK(!HoldDoneWhilePaused(r, f));
    CHECK(r.state == State::Paused && r.doorPaused && r.step == 1);
}

// TBF #977: Zul'Farrak's pyramid hold stands on the dais with radius 14 (data 1 reads 7 or more, the five wave entries). The
// hold reads out to 30 yd (HoldReadRadius): a unit inside the radius is idle-pulled after 10 s as before, a unit beyond it
// (a straggler, a unit gone home, units fighting the freed crew) only after the data stood still for 120 s.
static PlanStep ZfDaisHold()
{
    PlanStep s = ZfPyramidWaveHold(true);
    s.param = 7;
    s.timeoutS = 600;
    s.radius = 14.0f;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// A hold run on its spot with one awake wave unit `yd` east of it; returns the tick of the first order (-1: none in `ticks`).
static int FirstOrderTick(float yd, int ticks, long long dataAtTick60 = -1, float shotYd = 0.0f, bool los = false,
    std::string* orderOut = nullptr)
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, yd, 0, true)};
    for (int i = 0; i < ticks; ++i)
    {
        if (dataAtTick60 >= 0 && i == 60)
            f.eventData = dataAtTick60;
        f.units[0].distLead = yd;
        f.units[0].losLead = los;
        f.leadShotYd = shotYd;
        std::string const order = Tick(r, f);
        if (!order.empty())
        {
            if (orderOut)
                *orderOut = order;
            return i;
        }
        if (r.state != State::Running || r.step != 1)
            return -2;
    }
    return -1;
}

static void TestHoldSweepPullsAStragglerOnlyAfterTheDataStoodStill()
{
    CHECK(HoldReadRadius(ZfDaisHold()) == 50.0f && HoldSweeps(ZfDaisHold()));
    CHECK(HoldReadRadius(ArchaedasHold(14.0f)) == 14.0f && !HoldSweeps(ArchaedasHold(14.0f)));
    CHECK(!HoldSweeps(ZfPyramidWaveHold(false)) && HoldReadRadius(ZfPyramidWaveHold(false)) == 30.0f); // radius 30 and no sweep: its own radius
    PlanStep narrowExact = ZfPyramidWaveHold(false);
    narrowExact.radius = 14.0f;
    CHECK(HoldReadRadius(narrowExact) == 14.0f);
    // A unit inside the radius: pulled after the idle 10 s.
    int const near = FirstOrderTick(10.0f, 40);
    CHECK(near >= 8 && near <= 14);
    // A straggler 20 yd off (the landing, inside the sweep reach of radius + 8) with the data flat: nothing for 119 s, the pull at 120 s.
    CHECK(FirstOrderTick(20.0f, 119) == -1);
    int const far = FirstOrderTick(20.0f, 200);
    CHECK(far >= 118 && far <= 123);
    // One 25 yd off (the ramp, beyond the reach) is not swept at 120 s when the tank cannot shoot it (zf-6: the tank was sent down the
    // ramp into the wave); it is the last resort at a second 120 s of calm (zf-7: such units held the event for 400 s).
    CHECK(FirstOrderTick(25.0f, 239) == -1);
    int const last = FirstOrderTick(25.0f, 400);
    CHECK(last >= 238 && last <= 243);
    // The read now reaches 50 yd (zf-10): a unit 45 yd off, on the ramp, is the same last resort.
    int const ramp = FirstOrderTick(45.0f, 400);
    CHECK(ramp >= 238 && ramp <= 243);
    // The same unit in the tank's shot from the spot (in sight, within the shot less the margin): a ranged `pullback` at 120 s,
    // the tank stays on the dais (the order is the pull, never a move). Out of sight, or beyond the shot: the last resort.
    std::string pullOrder;
    int const ranged = FirstOrderTick(25.0f, 200, -1, 32.0f, true, &pullOrder);
    CHECK(ranged >= 118 && ranged <= 123 && pullOrder.compare(0, 9, "pullback ") == 0);
    CHECK(FirstOrderTick(25.0f, 200, -1, 32.0f, false) == -1);
    CHECK(FirstOrderTick(25.0f, 200, -1, 28.0f, true) == -1);
    // The same unit while the data rises every minute: the sweep clock starts again, nothing is pulled in 179 s.
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.units = {Unit(7787, 20.0f, 0, true)};
    f.units[0].distLead = 20.0f;
    for (int i = 0; i < 179; ++i)
    {
        f.eventData = 4 + (i / 60); // 4, 5, 6 (7 would end the hold)
        CHECK(Tick(r, f).empty());
        CHECK(r.state == State::Running && r.step == 1);
    }
}

// The hold's guard reads out to 30 yd too (HoldGuardTarget): a mob on a party bot 20 yd from a radius-14 spot (the wave at
// the landing, the freed crew beside it) is picked up; one 35 yd off stays out of the hold; a hold without entries keeps its radius.
static void TestHoldGuardsAUnitOnTheCrewBeyondTheRadius()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.units = {Unit(7787, 20.0f, 0, true)};
    Tick(r, f);
    CHECK(r.phase == Phase::Hold && r.eventOn);
    UnitFact hitter = Unit(7787, 20.0f, 0, true);
    hitter.engaged = true;
    hitter.hitting = true;
    hitter.distLead = 12.0f;
    hitter.distSpot = 17.0f; // radius 14 + 6 - 2
    f.partyAttackers = {hitter};
    CHECK(HoldGuardTarget(r, f) == &f.partyAttackers[0]);
    f.partyAttackers[0].distSpot = 19.0f;
    CHECK(HoldGuardTarget(r, f) == nullptr);
    // A units hold of radius 14 (no data flag, no sweep) keeps the guard in its radius.
    DungeonPlan keepers;
    PlanStep keeperHold = ArchaedasHold(14.0f);
    keepers.steps = {Move(-30), keeperHold, DoorWait()};
    Run k = Start(&keepers, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.units = {Unit(2748, 20.0f, 0, true)};
    Tick(k, g);
    UnitFact h2 = hitter;
    h2.distSpot = 20.0f;
    g.partyAttackers = {h2};
    CHECK(k.phase == Phase::Hold && HoldGuardTarget(k, g) == nullptr);
}

// zf-6 (e066e29bf): the sweep fired in the middle of a wave, the tank chased the unit to the ramp head 23 yd off the dais,
// and the post-fight rest was taken there: the next wave found the party off the dais and wiped it. Now (a) a fight starts
// the sweep clock again, (b) after a fight that left the lead off the spot the hold walks back first and the rest is taken
// on the spot.
static void TestHoldSweepWaitsForCalmAfterAFight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    int first = -1;
    for (int i = 0; i < 400 && first < 0; ++i)
    {
        f.anyInCombat = i >= 100 && i < 110; // a fight at 100-109
        f.units[0].distLead = 20.0f;
        if (!Tick(r, f).empty())
            first = i;
    }
    // 120 s of calm after the fight, not after the hold's start (which would be tick ~120).
    CHECK(first >= 228 && first <= 235);
}

static void TestHoldWalksBackBeforeRestingAfterAFight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    for (int i = 0; i < 200; ++i)
    {
        f.units[0].distLead = 20.0f;
        if (!Tick(r, f).empty())
            break;
    }
    // The fight took the lead 23 yd off the spot; the party is hurt (the rest is wanted).
    f.anyInCombat = true;
    f.leadX = 23.0f;
    f.units[0].engaged = true;
    f.units[0].distLead = 3.0f;
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    f.anyInCombat = false;
    f.units.clear();
    f.minHealthPct = 62;
    f.minManaPct = 60;
    f.minHealerManaPct = 60;
    std::string const back = Tick(r, f);
    CHECK(back.compare(0, 5, "move ") == 0); // the walk to the spot, not "rest" at 23 yd
    CHECK(r.phase != Phase::Rest && Has(r.note, "back to the hold spot"));
    for (int i = 0; i < 10; ++i)
        CHECK(Tick(r, f) != "rest");
    // Back on the spot: the owed rest starts there.
    f.leadX = 0.0f;
    bool rested = false;
    for (int i = 0; i < 6 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
}

// An escort hold whose NPC stands 14 yd off the point (HoldStep anchors on him, not on the point): the post-fight rest keeps
// EscortRestHolds' own rule and starts once the NPC stands still, instead of being held for the walk back to the point.
static void TestEscortHoldRestsBesideTheNpcOffThePoint()
{
    PlanStep hold;
    hold.kind = PlanStepKind::Hold;
    hold.flags = ai::kPlanFlagEscortNpc;
    hold.timeoutS = 600;
    hold.radius = 30.0f;
    hold.entries = {7787};
    CHECK(ai::NormalizePlanStep(hold) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {ArenaGossip(), hold, DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventNpcRead = true;
    f.eventNpcAlive = true;
    f.eventNpcX = 14.0f;
    f.leadX = 14.0f;
    f.units = {Unit(7787, 20.0f, 0, true)};
    for (int i = 0; i < 6; ++i)
        Tick(r, f);
    // A fight, then the party hurt beside the standing NPC.
    f.anyInCombat = true;
    f.units.clear(); // no guard order: the tank stays on its stay (holdUnstayed false)
    for (int i = 0; i < 4; ++i)
        Tick(r, f);
    f.anyInCombat = false;
    f.units.clear();
    f.minHealthPct = 62;
    f.minManaPct = 60;
    f.minHealerManaPct = 60;
    bool rested = false;
    for (int i = 0; i < 12 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
}

// The hold's status line names the awake units off the circle and where they stand, and the sweep's wait (zf-7: the four awake
// units of an idle hold were never logged).
static void TestHoldNoteNamesTheUnitsOffTheCircle()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 25.0f, 0.0f, true)};
    f.units[0].z = -4.0f;
    for (int i = 0; i < 12; ++i)
        Tick(r, f);
    CHECK(Has(r.note, "off the circle: 7787 at 25 0 -4 (25 yd from the spot)"));
    CHECK(Has(r.note, "sweep waits 10 s") && Has(r.note, "; data 5"));
    f.units.push_back(Unit(7788, 10.0f, 0, true)); // inside the circle: not listed
    Tick(r, f);
    CHECK(!Has(r.note, "7788 at"));
}

// zf-7 (data 3 for 400 s, the roster 1 of 3 up to 5 of 19): a wave group coming up the ramp is an arrival, not a straggler. A unit the
// read did not list on the last tick starts the sweep clock again, so the last-resort walk (a second 120 s) never fires while a group
// is still coming.
static void TestHoldSweepClockRestartsWhenAUnitArrives()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    int first = -1;
    for (int i = 0; i < 600 && first < 0; ++i)
    {
        f.units = {Unit(7787, 25.0f, 0, true)};
        if (i >= 200)
            f.units.push_back(Unit(7788, 26.0f, 0, true)); // a second unit comes into the read at 200 s
        for (UnitFact& u : f.units)
            u.distLead = u.x;
        if (!Tick(r, f).empty())
            first = i;
    }
    CHECK(first >= 438 && first <= 445); // 240 s of no arrival after tick 200, not 240 s after the hold's start
}

// A unit that walks in and out of the read (a wave unit on the ramp's edge) restarts the sweep clock only the first time it is seen.
static void TestHoldSweepClockIgnoresAUnitFlickeringInAndOut()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    int first = -1;
    for (int i = 0; i < 600 && first < 0; ++i)
    {
        f.units = {Unit(7787, 25.0f, 0, true)};
        if (i >= 100 && (i / 10) % 2 == 0)
            f.units.push_back(Unit(7788, 26.0f, 0, true)); // in the read at 100-109, 120-129 ... out in between
        for (UnitFact& u : f.units)
            u.distLead = u.x;
        if (!Tick(r, f).empty())
            first = i;
    }
    CHECK(first >= 338 && first <= 345); // 240 s after its first arrival at tick 100, not after its last return
}

// zf-8b: the sweep's walk took the tank 30 yd off the dais, past the point's window (Facts::seen false), and the post-fight rest was
// taken there for ~35 s; the next wave found the party out of place. The rest waits for the walk back whether or not the spot is in
// sight.
static void TestHoldWalksBackBeforeRestingFromOutOfSight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    for (int i = 0; i < 200; ++i)
    {
        f.units[0].distLead = 20.0f;
        if (!Tick(r, f).empty())
            break;
    }
    f.anyInCombat = true;
    f.leadX = 30.0f;
    f.units.clear();
    for (int i = 0; i < 4; ++i)
        Tick(r, f);
    f.anyInCombat = false;
    f.seen = false; // 30 yd off: the spot is out of the point's window
    f.approachKnown = true; // the navmesh read answered: a hop toward the spot
    f.approachRead = true;
    f.approachX = 20.0f;
    f.minHealthPct = 62;
    f.minManaPct = 60;
    f.minHealerManaPct = 60;
    CHECK(Tick(r, f) == "move 20.0 0.0 0.0"); // the walk back, not the rest
    for (int i = 0; i < 10; ++i)
    {
        CHECK(Tick(r, f) != "rest");
        CHECK(r.phase != Phase::Rest);
    }
    // Back in sight on the spot: the owed rest starts there.
    f.seen = true;
    f.leadX = 0.0f;
    bool rested = false;
    for (int i = 0; i < 6 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
}

// zf-9: the wave's stream kept the party in a fight, HoldStep's walk back never ran, and the tank (sent by pick-ups out to 30 yd, then
// chasing) ended at the ramp head with the party behind it: five deaths. A sweeping hold now sends the tank back to the spot when
// a fight has it more than radius + 6 yd off (every 4 s), except for the 60 s after the sweep's own pull.
static std::string LeashOrder(Run& r, Facts& f, int ticks)
{
    for (int i = 0; i < ticks; ++i)
    {
        std::string const o = Tick(r, f);
        if (o.compare(0, 5, "move ") == 0)
            return o;
    }
    return "";
}

static void TestHoldLeashSendsTheTankBackInAFight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    f.leadX = 19.0f; // radius 14 + 6: inside the leash
    CHECK(LeashOrder(r, f, 12).empty());
    f.leadX = 25.0f;
    CHECK(LeashOrder(r, f, 6) == "move 0.0 0.0 0.0");
    CHECK(Has(r.note, "back to the hold spot"));
    // Not again within 4 s, again after.
    CHECK(LeashOrder(r, f, 3).empty());
    CHECK(LeashOrder(r, f, 3) == "move 0.0 0.0 0.0");
    // The guard's pick-ups stop at the same bound: a mob on a bot 25 yd off is not the tank's.
    UnitFact hitter = Unit(7787, 25.0f, 0, true);
    hitter.engaged = true;
    hitter.hitting = true;
    hitter.distLead = 12.0f;
    hitter.distSpot = 25.0f;
    f.partyAttackers = {hitter};
    f.leadX = 0.0f;
    CHECK(HoldGuardTarget(r, f) == nullptr);
    f.partyAttackers[0].distSpot = 17.0f;
    CHECK(HoldGuardTarget(r, f) == &f.partyAttackers[0]);
    f.partyAttackers[0].distSpot = 19.0f; // inside the leash's edge (20) but past the guard's bound: no ping-pong
    CHECK(HoldGuardTarget(r, f) == nullptr);
}

static void TestHoldLeashWaitsAfterTheSweepsOwnPull()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    for (int i = 0; i < 200; ++i)
    {
        f.units[0].distLead = 20.0f;
        if (!Tick(r, f).empty())
            break;
    }
    // The sweep's fight takes the tank 25 yd off: nothing sends it back for 60 s.
    f.anyInCombat = true;
    f.leadX = 25.0f;
    f.units.clear();
    CHECK(LeashOrder(r, f, 58).empty());
    CHECK(LeashOrder(r, f, 12) == "move 0.0 0.0 0.0");
}

// The sweep's exemption ends with its fight: a short sweep fight, calm, then a new fight 25 yd off: the leash applies at once.
static void TestHoldLeashExemptionEndsWithTheSweepsFight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    for (int i = 0; i < 200; ++i)
    {
        f.units[0].distLead = 20.0f;
        if (!Tick(r, f).empty())
            break;
    }
    f.units.clear();
    f.anyInCombat = true; // a short sweep fight
    f.leadX = 25.0f;
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    f.anyInCombat = false; // calm
    f.leadX = 0.0f;
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.holdSweepFightMs == 0);
    f.anyInCombat = true; // a new fight, the tank 25 yd off
    f.leadX = 25.0f;
    CHECK(LeashOrder(r, f, 6) == "move 0.0 0.0 0.0");
}

// The leash is for the event's own fight: not before the hold was reached (a trash fight on the walk to the spot), not with the
// lead 100 yd off (after a wipe), not with a lead that is no tank.
static void TestHoldLeashIsOnlyForTheEventsFight()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), ZfDaisHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.anyInCombat = true;
    f.leadX = 25.0f;
    f.seen = false; // on the walk to the spot: the hold was never reached
    CHECK(LeashOrder(r, f, 12).empty());
    // Reached the hold: a lead 100 yd off (a wipe's walk back) and a lead that is no tank are left alone too.
    Run a = Start(&plan, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(a, g);
    g.anyInCombat = true;
    g.leadX = 100.0f;
    CHECK(LeashOrder(a, g, 12).empty());
    g.leadX = 25.0f;
    g.leadIsTank = false;
    CHECK(LeashOrder(a, g, 12).empty());
    g.leadIsTank = true;
    // The spot in sight and the event on, but the hold not reached (holdArrived false): left alone.
    CHECK(a.eventOn && g.seen);
    a.holdArrived = false;
    CHECK(LeashOrder(a, g, 12).empty());
    a.holdArrived = true;
    CHECK(LeashOrder(a, g, 6) == "move 0.0 0.0 0.0");
}

// fu-holdleash (zf-stairs-2010, zf-full2-1733): the tank's own chase walked it back down the ramp after a fleeing/retreating unit while
// the sweep was due, 50 yd off the spot. HoldLeashTick only sends a MoveOrder every 4 s; the tank's reach under the driven AI now reads
// this leash (HoldTankLeashFor). Built like TestHoldLeashSendsTheTankBackInAFight; the live ZF row stands at 1887.42 1268.07 42.03,
// radius 8, flags 35651592 (HoldSweeps + kPlanFlagCrewGuard).
static void TestHoldTankLeashOnlyInTheEventsFight()
{
    CHECK((ai::kPlanFlagDoneData | ai::kPlanFlagDoneDataAtLeast | ai::kPlanFlagCrewGuard) == 35651592);
    PlanStep zf = ZfDaisHold();
    zf.radius = 8.0f;
    zf.flags = 35651592;
    zf.item = kWeegliBlastfuseEntry;
    CHECK(ai::NormalizePlanStep(zf) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {Move(-30), zf, DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    ai::HoldTankLeash const l = HoldTankLeashFor(r);
    CHECK(l.on);
    CHECK(l.x == 0.0f && l.y == 0.0f && l.z == 0.0f); // the step's spot
    CHECK(l.edgeYd == 14.0f);                          // radius 8 + kHoldLeashOverYd 6
    CHECK(l.crewYd == 18.0f);                          // radius 8 + kCrewSweepOverYd 10 (kPlanFlagCrewGuard)
    // A hold without the crew flag has no crew bound.
    plan.steps[1].flags = ai::kPlanFlagDoneData | ai::kPlanFlagDoneDataAtLeast;
    CHECK(HoldTankLeashFor(r).on && HoldTankLeashFor(r).crewYd == 0.0f);
    plan.steps[1] = zf;
    // Each case alone turns it off (every other condition stays on, so a broken one is caught).
    CHECK(HoldTankLeashFor(r).on);
    r.holdArrived = false; // the hold not reached
    CHECK(!HoldTankLeashFor(r).on);
    r.holdArrived = true;
    r.eventOn = false; // the event off
    CHECK(!HoldTankLeashFor(r).on);
    r.eventOn = true;
    r.holdSweepFightMs = 1; // the sweep's own pull and its fight are exempt
    CHECK(!HoldTankLeashFor(r).on);
    r.holdSweepFightMs = 0;
    r.state = State::Paused;
    CHECK(!HoldTankLeashFor(r).on);
    r.state = State::Running;
    plan.steps[1].flags = ai::kPlanFlagDoneData | ai::kPlanFlagDoneDataAtLeast | ai::kPlanFlagEscortNpc; // an escort hold follows its NPC
    CHECK(!HoldTankLeashFor(r).on);
    plan.steps[1] = zf;
    // A hold that does not sweep (an encounter: no kPlanFlagDoneDataAtLeast).
    DungeonPlan open;
    open.steps = {Move(-30), ArchaedasHold(), DoorWait()};
    Run o = Start(&open, 1);
    for (int i = 0; i < 3; ++i)
        Tick(o, f);
    CHECK(!HoldTankLeashFor(o).on);
    // A Move step is no hold.
    DungeonPlan walk;
    walk.steps = {Move(-30), Move(-10), DoorWait()};
    Run w = Start(&walk, 1);
    for (int i = 0; i < 3; ++i)
        Tick(w, f);
    CHECK(!HoldTankLeashFor(w).on);
}

// ---- TBF #1055: the party defends the pyramid event's crew, and the key NPC's death stops the run at once (kPlanFlagCrewGuard) ----
static PlanStep CrewHold(bool crew = true)
{
    PlanStep s = ZfDaisHold();
    if (crew)
    {
        s.flags |= ai::kPlanFlagCrewGuard;
        s.item = kWeegliBlastfuseEntry;
    }
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

// A wave unit `yd` east of the spot on a friendly NPC that stands `crewX` east of it, `crewGap` yd from the unit.
static UnitFact OnTheCrew(float yd, float crewX, float crewGap)
{
    UnitFact u = Unit(7787, yd, 0, true);
    u.victimCrew = true;
    u.crewX = crewX;
    u.crewY = 0.0f;
    u.crewZ = 0.0f;
    u.engaged = true;
    CHECK(std::fabs(yd - crewX) == crewGap || crewGap < 0.0f);
    return u;
}

// The tick (or -1) of the first order of a crew-guard hold (flag on or off) with one unit as given and the data flat at 5.
static int CrewFirstOrderTick(bool flag, const UnitFact& unit, int ticks, std::string* orderOut = nullptr)
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(flag), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {unit};
    for (int i = 0; i < ticks; ++i)
    {
        std::string const order = Tick(r, f);
        if (!order.empty())
        {
            if (orderOut)
                *orderOut = order;
            return i;
        }
    }
    return -1;
}

static void TestHoldFightsAUnitOnTheCrewBeyondTheRadius()
{
    CHECK(ai::kPlanFlagCrewGuard == 33554432);
    // A unit 20 yd off (radius 14, so outside it) on the crew 12 yd off (8 yd from the unit): the crew-guard hold fights it within
    // a few ticks; the same unit on a hold without the flag waits for the 120 s sweep (#977), and a unit that is on nobody too.
    UnitFact const onCrew = OnTheCrew(20.0f, 12.0f, 8.0f);
    int const guarded = CrewFirstOrderTick(true, onCrew, 30);
    CHECK(guarded >= 0 && guarded <= 5);
    CHECK(CrewFirstOrderTick(false, onCrew, 100) == -1);
    UnitFact loose = onCrew;
    loose.victimCrew = false;
    CHECK(CrewFirstOrderTick(true, loose, 100) == -1);
    // Not a unit the party cannot attack, one evading, or one polymorphed.
    UnitFact immune = onCrew;
    immune.attackable = false;
    CHECK(CrewFirstOrderTick(true, immune, 100) == -1);
    UnitFact evading = onCrew;
    evading.evading = true;
    CHECK(CrewFirstOrderTick(true, evading, 100) == -1);
    // The reach: a ranged unit 12 yd from the crew it hits is not the hold's (the party is not walked off the circle after it), nor is
    // a unit on a friendly NPC that stands 30 yd from the spot (radius 14 + 4 is 18: the ramp's foot, not the crew at its head).
    CHECK(CrewFirstOrderTick(true, OnTheCrew(24.0f, 12.0f, 12.0f), 100) == -1);
    CHECK(CrewFirstOrderTick(true, OnTheCrew(40.0f, 30.0f, 10.0f), 100) == -1);
    // The crew at the edge of the reach (radius 14 + 4 = 18 yd from the spot, the unit 10 yd from it): the hold's; 1 yd farther: not (the
    // crew stands within 6.1 yd of Zul'Farrak's spot: a farther friendly NPC would draw the party down the ramp).
    int const edge = CrewFirstOrderTick(true, OnTheCrew(24.0f, 18.0f, 6.0f), 30);
    CHECK(edge >= 0 && edge <= 5);
    CHECK(CrewFirstOrderTick(true, OnTheCrew(24.0f, 19.0f, 5.0f), 100) == -1);
    // The unit itself beyond radius + 10 (24): never the hold's, though the crew it hits is in reach.
    CHECK(CrewFirstOrderTick(true, OnTheCrew(25.0f, 18.0f, 7.0f), 100) == -1);
}

static void TestHoldLeashLetsTheTankStandByTheCrew()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    // The tank 22 yd off the spot (radius 14 + 6 = 20 is the leash's edge, 24 the crew bound) in the fight at the crew 12 yd off: no order back.
    f.leadX = 22.0f;
    f.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(r, f, 14).empty());
    // Nobody on the crew any more: the leash is what it was.
    f.units = {Unit(7787, 30.0f, 0, true)};
    CHECK(LeashOrder(r, f, 14) == "move 0.0 0.0 0.0");
    // The tank 20 yd from the crew (15 is the reach) in a fight at the crew: leashed.
    Run a = Start(&plan, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(a, g);
    g.anyInCombat = true;
    g.leadX = 32.0f;
    g.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(a, g, 6) == "move 0.0 0.0 0.0");
    // A hold without the flag keeps #977's leash whoever the unit is on.
    DungeonPlan plain;
    plain.steps = {Move(-30), CrewHold(false), DoorWait()};
    Run b = Start(&plain, 1);
    Facts h = Party();
    h.leadIsTank = true;
    h.leadStaying = true;
    h.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(b, h);
    h.anyInCombat = true;
    h.leadX = 25.0f;
    h.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(b, h, 6) == "move 0.0 0.0 0.0");
}

static PlanStep WeegliGossip()
{
    PlanStep s;
    s.kind = PlanStepKind::Gossip;
    s.entry = kWeegliBlastfuseEntry;
    s.param = 1;
    s.x = -20.0f;
    s.timeoutS = 90;
    CHECK(ai::NormalizePlanStep(s) == PlanStepRefusal::None);
    return s;
}

static void SetKey(Facts& f, bool alive, bool corpse)
{
    f.keyNpcRead = true;
    f.keyNpcAlive = alive;
    f.keyNpcGuid = alive ? 9 : 0;
    f.keyNpcCorpse = corpse;
    f.keyNpcName = "Weegli Blastfuse";
}

static void TestKeyNpcDeathStopsTheRunAtOnce()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), Move(-10), WeegliGossip()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    CHECK(CrewKeyEntry(r) == kWeegliBlastfuseEntry);
    SetKey(f, true, false);
    for (int i = 0; i < 5; ++i)
        CHECK(Tick(r, f).empty() && r.state == State::Running);
    CHECK(r.keyNpcSeen);
    // A corpse read: the pause at once, with the reason.
    SetKey(f, false, true);
    Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(Has(r.note, "Weegli Blastfuse is dead: the End Door cannot be opened (respawn in about 5 h)"));
    // Once: a resume goes on and the same read does not stop it again.
    Resume(r);
    CHECK(r.state == State::Running);
    for (int i = 0; i < 20; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
}

static void TestKeyNpcGoneForTenSecondsStopsTheRun()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), Move(-10), WeegliGossip()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    SetKey(f, true, false);
    Tick(r, f);
    // Read alive, then nobody and no corpse (the body is gone): kKeyNpcGoneMs of it, not before, and not worded as a death.
    SetKey(f, false, false);
    for (int i = 0; i < 29; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
    Tick(r, f);
    CHECK(r.state == State::Paused && Has(r.note, "is gone from the world") && !Has(r.note, "is dead"));
    // A read alive in between starts the count again.
    Run a = Start(&plan, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.eventData = 5;
    SetKey(g, true, false);
    Tick(a, g);
    SetKey(g, false, false);
    for (int i = 0; i < 20; ++i)
        Tick(a, g);
    SetKey(g, true, false);
    Tick(a, g);
    SetKey(g, false, false);
    for (int i = 0; i < 20; ++i)
        Tick(a, g);
    CHECK(a.state == State::Running);
}

static void TestKeyNpcNeverSeenAndOutsideTheEventIsNoStop()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), Move(-10), WeegliGossip()};
    // A run that never read him alive and finds nobody (begun past the event): no stop; his gossip says what it finds.
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    SetKey(f, false, false);
    for (int i = 0; i < 30; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
    // ... and a corpse of the entry is no proof before he was seen alive (an old one of an earlier run's Weegli: Codex's high finding).
    SetKey(f, false, true);
    for (int i = 0; i < 30; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
    // Not read (a tick the glue did not ask): nothing. On the gossip row itself and past it the tracking is over.
    Run a = Start(&plan, 1);
    Facts g = Party();
    SetKey(g, true, false);
    Tick(a, g);
    CHECK(CrewKeyEntry(a) == kWeegliBlastfuseEntry);
    a.step = 2;
    CHECK(CrewKeyEntry(a) == kWeegliBlastfuseEntry);
    a.step = 3;
    CHECK(CrewKeyEntry(a) == 0);
    // A hold without the flag tracks nobody.
    DungeonPlan plain;
    plain.steps = {Move(-30), CrewHold(false), Move(-10), WeegliGossip()};
    Run b = Start(&plain, 1);
    CHECK(CrewKeyEntry(b) == 0);
    // The flag needs a key entry and a hold.
    PlanStep noKey = CrewHold();
    noKey.item = 0;
    CHECK(ai::NormalizePlanStep(noKey) == PlanStepRefusal::BadParam);
    PlanStep onMove = Move(5);
    onMove.flags = ai::kPlanFlagCrewGuard;
    onMove.item = 7607;
    CHECK(ai::NormalizePlanStep(onMove) == PlanStepRefusal::BadParam);
}

static void TestHoldEngagesAUnitOnTheCrewInAFight()
{
    // The party already fights: a second unit on the crew outside the radius is the tank's engage (HoldEngageTarget), not left for the
    // sweep; a unit on the key NPC goes before one on another crew member and before a healer's attacker.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    UnitFact crew = OnTheCrew(20.0f, 12.0f, 8.0f);
    crew.guid = 5001;
    f.units = {crew};
    CHECK(HoldEngageTarget(r, f) == &f.units[0]);
    UnitFact loose = crew;
    loose.victimCrew = false;
    f.units = {loose};
    CHECK(HoldEngageTarget(r, f) == nullptr);
    UnitFact onKey = crew;
    onKey.guid = 5002;
    onKey.victimKey = true;
    UnitFact onHealer = Unit(7787, 5.0f, 0, true);
    onHealer.guid = 5003;
    onHealer.engaged = true;
    onHealer.victimHealer = true;
    f.units = {onHealer, crew, onKey};
    CHECK(HoldEngageTarget(r, f) == &f.units[2]);
    // The same units on a hold without the flag: only the one inside the radius.
    DungeonPlan plain;
    plain.steps = {Move(-30), CrewHold(false), DoorWait()};
    Run p = Start(&plain, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(p, g);
    g.anyInCombat = true;
    g.units = {crew, onKey};
    CHECK(HoldEngageTarget(p, g) == nullptr);
}

static void TestCrewLeashExemptionHasAHardBound()
{
    // A tank beyond radius 14 + 10 = 24 yd from the spot is leashed back though a unit on the crew stands near it.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    f.units = {OnTheCrew(24.0f, 14.0f, 10.0f)};
    f.leadX = 26.0f; // past the bound (24) with a fight at the crew: leashed
    CHECK(LeashOrder(r, f, 14) == "move 0.0 0.0 0.0");
    f.leadX = 22.0f; // inside the bound: stands
    f.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(r, f, 14).empty());
}

static void TestKeyNpcAttackerBypassesAHoldingTank()
{
    // The tank is off its stay and holds a unit (one on it): a second unit on the key NPC is still its pick, one on another crew member is not.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = false;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    r.holdUnstayed = true;
    f.anyInCombat = true;
    f.leadHit = true;
    UnitFact onKey = OnTheCrew(20.0f, 12.0f, 8.0f);
    onKey.guid = 6001;
    onKey.victimKey = true;
    UnitFact onCrew = OnTheCrew(20.0f, 12.0f, 8.0f);
    onCrew.guid = 6002;
    f.units = {onCrew};
    CHECK(HoldEngageTarget(r, f) == nullptr);
    f.units = {onCrew, onKey};
    CHECK(HoldEngageTarget(r, f) == &f.units[1]);
    // The one it was sent at last (a refused attack leaves the latch) is sent at again: a unit on the key NPC is not left to die; the
    // engage's own spacing and budget bound it. A plain crew attacker keeps the latch rule.
    r.holdEngageGuid = 6001;
    CHECK(HoldEngageTarget(r, f) == &f.units[1]);
    f.units = {onCrew};
    r.holdEngageGuid = 6002;
    f.leadHit = false;
    CHECK(HoldEngageTarget(r, f) == nullptr);
}

static void TestCrewFightGraceCoversTheAggroHandoff()
{
    // The tank took the last attacker's aggro (no unit is on the crew any more): the exemption lasts kCrewFightGraceMs, then the leash.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    f.leadX = 22.0f;
    f.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(r, f, 3).empty());
    UnitFact onTank = Unit(7787, 22.0f, 0, true);
    onTank.engaged = true;
    onTank.victimLead = true;
    f.units = {onTank};
    CHECK(LeashOrder(r, f, 5).empty()); // 5 s of the 6 s grace
    std::string const order = LeashOrder(r, f, 8);
    CHECK(order == "move 0.0 0.0 0.0");
}

static void TestCrewGuardNeedsEntriesAndTheDataDone()
{
    PlanStep noEntries = CrewHold();
    noEntries.entries.clear();
    CHECK(ai::NormalizePlanStep(noEntries) == PlanStepRefusal::BadParam);
    PlanStep byObject = CrewHold();
    byObject.flags = ai::kPlanFlagDoneObject | ai::kPlanFlagCrewGuard;
    CHECK(ai::NormalizePlanStep(byObject) == PlanStepRefusal::BadParam);
    // With the escort flag: the escort's reads reach beyond the crew guard's radius + 10 cap.
    PlanStep escortToo = CrewHold();
    escortToo.flags |= ai::kPlanFlagEscortNpc;
    CHECK(ai::NormalizePlanStep(escortToo) == PlanStepRefusal::BadParam);
}

static void TestCrewFightGraceStartsInsideTheLeashEdge()
{
    // The aggro is taken while the tank stands inside radius + 6 (20 yd), then it crosses the edge closing on the mob: the grace holds.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    f.leadX = 18.0f;
    f.units = {OnTheCrew(20.0f, 12.0f, 8.0f)};
    CHECK(LeashOrder(r, f, 2).empty());
    UnitFact onTank = Unit(7787, 26.0f, 0, true);
    onTank.engaged = true;
    onTank.victimLead = true;
    f.units = {onTank};
    CHECK(LeashOrder(r, f, 2).empty());
    f.leadX = 23.0f; // crossed the edge
    CHECK(LeashOrder(r, f, 4).empty());
    CHECK(LeashOrder(r, f, 8) == "move 0.0 0.0 0.0");
}

static void TestCrewTankBeyondTheRadiusStillEngagesTheCrewsAttacker()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = false;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    r.holdUnstayed = true;
    f.anyInCombat = true;
    f.leadHit = true;
    f.leadX = 22.0f; // 8 yd beyond the radius, inside the crew bound (radius + 10 = 24)
    UnitFact onKey = OnTheCrew(20.0f, 12.0f, 8.0f);
    onKey.guid = 7001;
    onKey.victimKey = true;
    UnitFact loose = Unit(7787, 24.0f, 0, true);
    loose.guid = 7002;
    loose.engaged = true;
    f.units = {loose, onKey};
    CHECK(HoldEngageTarget(r, f) == &f.units[1]);
    f.units = {loose}; // only crew attackers are picked outside the radius
    CHECK(HoldEngageTarget(r, f) == nullptr);
    f.leadX = 30.0f; // past the bound: the hold's area no longer
    f.units = {onKey};
    CHECK(HoldEngageTarget(r, f) == nullptr);
}

static void TestKeyNpcWatchIsScopedToItsEvent()
{
    // Two crew-guard events in one plan: the first NPC's sighting and stop do not carry over to the second.
    PlanStep first = CrewHold();
    PlanStep second = CrewHold();
    second.item = 9999;
    CHECK(ai::NormalizePlanStep(second) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {Move(-30), first, WeegliGossip(), second, Move(-5)};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    SetKey(f, true, false);
    Tick(r, f);
    CHECK(r.keyNpcSeen && r.keyNpcEntry == kWeegliBlastfuseEntry);
    SetKey(f, false, true);
    Tick(r, f);
    CHECK(r.state == State::Paused && r.keyNpcNoted);
    Resume(r);
    // On the second event's hold: the state starts over, nothing is seen, so an unseen second NPC's missing read is no stop.
    r.step = 3;
    SetKey(f, false, false);
    for (int i = 0; i < 40; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
    CHECK(r.keyNpcEntry == 9999 && !r.keyNpcSeen && !r.keyNpcNoted);
    // Seen alive and then dead: its own stop, though the first event's was given.
    SetKey(f, true, false);
    Tick(r, f);
    SetKey(f, false, true);
    Tick(r, f);
    CHECK(r.state == State::Paused);
}

static void TestKeyNpcAttackerOnAnUnflaggedHoldGetsNoPriority()
{
    // The watch reads the key NPC on an unflagged hold too (before his gossip row): a unit on him there is no crew-guard pick, and a unit
    // outside the guard's reach on a flagged hold is none either: the healer's pick-up stays.
    DungeonPlan plain;
    plain.steps = {Move(-30), CrewHold(false), DoorWait()};
    Run r = Start(&plain, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(r, f);
    f.anyInCombat = true;
    UnitFact inside = Unit(7787, 6.0f, 0, true);
    inside.guid = 8201;
    inside.engaged = true;
    inside.victimKey = true;
    inside.victimCrew = true;
    inside.crewX = 4.0f;
    inside.distLead = 6.0f;
    UnitFact hitter = Unit(7787, 7.0f, 0, true);
    hitter.guid = 8202;
    hitter.engaged = true;
    hitter.hitting = true;
    hitter.victimHealer = true;
    hitter.distLead = 7.0f;
    hitter.distSpot = 7.0f;
    f.units = {inside, hitter};
    f.partyAttackers = {hitter};
    CHECK(!KeyNpcAttacker(plain.steps[1], inside));
    std::string guard;
    for (int i = 0; i < 12 && guard.empty(); ++i)
        CheckGuard(r, f, 1000, guard);
    CHECK(Has(guard, "8202") && !Has(guard, "8201")); // the healer pick-up goes
    PlanStep flagged = CrewHold();
    CHECK(!KeyNpcAttacker(flagged, [&] { UnitFact u = inside; u.crewX = 60.0f; return u; }())); // the crew beyond radius + 10 of the spot
    CHECK(KeyNpcAttacker(flagged, inside));
}

static void TestKeyNpcAttackerGoesBeforeANearerCrewAttackerAndAHealerPickup()
{
    // Idle: a unit on another crew member stands nearer, one on the key NPC farther: the pull names the key one.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    UnitFact near = OnTheCrew(18.0f, 12.0f, 6.0f);
    near.guid = 8101;
    near.distLead = 18.0f;
    UnitFact onKey = OnTheCrew(22.0f, 14.0f, 8.0f);
    onKey.guid = 8102;
    onKey.distLead = 22.0f;
    onKey.victimKey = true;
    f.units = {near, onKey};
    std::string order;
    for (int i = 0; i < 12 && order.empty(); ++i)
        order = Tick(r, f);
    CHECK(Has(order, "8102") && !Has(order, "8101"));
    // In the fight: a healer's pick-up (a unit on a healer, in reach) must not keep the engage at the key NPC's attacker from going first.
    Run g = Start(&plan, 1);
    Facts h = Party();
    h.leadIsTank = true;
    h.leadStaying = true;
    h.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(g, h);
    h.anyInCombat = true;
    onKey.distLead = 20.0f;
    h.units = {onKey};
    UnitFact hitter = Unit(7787, 6.0f, 0, true);
    hitter.guid = 8103;
    hitter.engaged = true;
    hitter.hitting = true;
    hitter.victimHealer = true;
    hitter.distLead = 6.0f;
    hitter.distSpot = 6.0f;
    h.partyAttackers = {hitter};
    std::string guard;
    CHECK(CheckGuard(g, h, 1000, guard));
    CHECK(Has(guard, "8102") && !Has(guard, "8103"));
    // The engage budget spent: the healer's pick-up stays eligible (its own budget), the key NPC's attacker no longer blocks it.
    Run c = Start(&plan, 1);
    Facts d = Party();
    d.leadIsTank = true;
    d.leadStaying = true;
    d.eventData = 5;
    for (int i = 0; i < 3; ++i)
        Tick(c, d);
    d.anyInCombat = true;
    d.units = {onKey};
    d.partyAttackers = {hitter};
    c.guardOrders = kGuardOrdersPerFight;
    CHECK(HoldGuardTarget(c, d) == &d.partyAttackers[0]);
    std::string capped;
    for (int i = 0; i < 12 && capped.empty(); ++i)
        CheckGuard(c, d, 1000, capped);
    CHECK(Has(capped, "8103"));
}

static void TestCrewGuardRowSweepStaysNearTheCrew()
{
    // A crew-guard row's read and every sweep tier stay within radius + 10 (24 yd): a straggler at 30 yd (the stairs' side of the ramp) is
    // never swept, one at 23 yd is swept at the second 120 s of calm (tier 3), and the sweep's fight leaves the leash ON (holdSweepFightMs
    // stays 0). The same row without the flag keeps today's tiers (a unit at 30 yd is swept at 240 s, the leash waits 60 s).
    CHECK(HoldReadRadius(CrewHold()) == 24.0f && HoldReadRadius(CrewHold(false)) == 50.0f);
    auto const run = [](bool flag, float yd, int ticks, bool* leashOff) -> int
    {
        DungeonPlan plan;
        plan.steps = {Move(-30), CrewHold(flag), DoorWait()};
        Run r = Start(&plan, 1);
        Facts f = Party();
        f.leadIsTank = true;
        f.leadStaying = true;
        f.eventData = 5;
        f.units = {Unit(7787, yd, 0, true)};
        for (int i = 0; i < ticks; ++i)
        {
            f.units[0].distLead = yd;
            if (!Tick(r, f).empty())
            {
                if (leashOff)
                    *leashOff = r.holdSweepFightMs > 0;
                return i;
            }
        }
        return -1;
    };
    bool leashOff = true;
    int const near = run(true, 23.0f, 400, &leashOff);
    CHECK(near >= 238 && near <= 243 && !leashOff);
    CHECK(run(true, 30.0f, 600, nullptr) == -1);
    leashOff = false;
    int const plainFar = run(false, 30.0f, 400, &leashOff);
    CHECK(plainFar >= 238 && plainFar <= 243 && leashOff);
}

static void TestKeyNpcUnreadTicksCountNothing()
{
    // The lead dead, on another map or far from the spot (the glue reads nobody then: keyNpcRead false) neither counts gone time nor stops the
    // run: 20 s gone, 5 unread ticks, 20 s gone again is no 30 s.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), Move(-10), WeegliGossip()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    SetKey(f, true, false);
    Tick(r, f);
    SetKey(f, false, false);
    for (int i = 0; i < 20; ++i)
        Tick(r, f);
    f.keyNpcRead = false;
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    CHECK(r.keyNpcGoneMs == 0);
    SetKey(f, false, false);
    for (int i = 0; i < 20; ++i)
    {
        Tick(r, f);
        CHECK(r.state == State::Running);
    }
}

// zf-stairs2-0040: the crew-guard event's key NPC fighting (Weegli at the stairs' foot while the party rested at the ramp top)
// holds the post-fight rest (KeyNpcRestHolds); the rest is owed again once he is out of combat, and the plan's rows take the
// party to him.
// A crew-guard hold on its spot, a fight, then the party hurt and out of combat: the state the post-fight rest is judged in.
static Run CrewHoldAfterAFight(DungeonPlan& plan, Facts& f)
{
    Run r = Start(&plan, 1);
    f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    for (int i = 0; i < 10 && r.phase != Phase::Hold; ++i)
        Tick(r, f);
    CHECK(r.step == 1 && r.phase == Phase::Hold && r.holdArrived);
    f.anyInCombat = true;
    f.units = {Unit(7787, 20.0f, 0, true)};
    f.units[0].engaged = true;
    f.units[0].distLead = 3.0f;
    for (int i = 0; i < 5; ++i)
        Tick(r, f);
    f.anyInCombat = false;
    f.units.clear();
    f.minHealthPct = 62;
    f.minManaPct = 60;
    f.minHealerManaPct = 60;
    return r;
}

static void TestKeyNpcFightHoldsTheRest()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Facts f;
    Run r = CrewHoldAfterAFight(plan, f);
    SetKey(f, true, false);
    f.keyNpcInCombat = true;
    for (int i = 0; i < 12; ++i)
    {
        CHECK(Tick(r, f) != "rest");
        CHECK(r.phase != Phase::Rest);
        CHECK(r.state == State::Running && r.step == 1);
    }
    // Out of his fight: the owed rest starts.
    f.keyNpcInCombat = false;
    bool rested = false;
    for (int i = 0; i < 6 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
}

static void TestKeyNpcOutOfCombatLetsTheRestStart()
{
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), DoorWait()};
    Facts f;
    Run r = CrewHoldAfterAFight(plan, f);
    SetKey(f, true, false);
    f.keyNpcInCombat = false;
    bool rested = false;
    for (int i = 0; i < 6 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
}

static void TestKeyNpcFightWithoutTheWatchChangesNothing()
{
    // Past the plan's gossip row of 7607 the watch is over (CrewKeyEntry 0): the living key NPC in a fight changes nothing.
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), WeegliGossip(), Move(10), DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.minHealthPct = 55;
    f.minManaPct = 60;
    f.minHealerManaPct = 60;
    CHECK(CrewKeyEntry(r) == kWeegliBlastfuseEntry);
    r.step = 3; // past the gossip row of the key NPC
    CHECK(CrewKeyEntry(r) == 0);
    SetKey(f, true, false);
    f.keyNpcInCombat = true;
    bool rested = false;
    for (int i = 0; i < 6 && !rested; ++i)
        rested = Tick(r, f) == "rest";
    CHECK(rested && r.phase == Phase::Rest);
    // And without a crew-guard hold at all.
    DungeonPlan plain;
    plain.steps = {Move(-30), ZfDaisHold(), WeegliGossip(), Move(10), DoorWait()};
    Run p = Start(&plain, 1);
    Facts g = Party();
    g.leadIsTank = true;
    g.leadStaying = true;
    g.minHealthPct = 55;
    g.minManaPct = 60;
    g.minHealerManaPct = 60;
    p.step = 3;
    CHECK(CrewKeyEntry(p) == 0);
    SetKey(g, true, false);
    g.keyNpcInCombat = true;
    bool plainRested = false;
    for (int i = 0; i < 6 && !plainRested; ++i)
        plainRested = Tick(p, g) == "rest";
    CHECK(plainRested && p.phase == Phase::Rest);
}

static void TestKeyNpcFightNoteNamesHim()
{
    // A forced rest row inside the crew-guard event: the note says what the rest waits for (his template's name, or his entry
    // when none is read).
    PlanStep rest;
    rest.kind = PlanStepKind::Rest;
    CHECK(ai::NormalizePlanStep(rest) == PlanStepRefusal::None);
    DungeonPlan plan;
    plan.steps = {Move(-30), CrewHold(), rest, WeegliGossip(), DoorWait()};
    Run r = Start(&plan, 2);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    SetKey(f, true, false);
    f.keyNpcInCombat = true;
    CHECK(Tick(r, f).empty());
    CHECK(r.phase != Phase::Rest && r.state == State::Running);
    CHECK(Has(r.note, "resting: waiting for Weegli Blastfuse to leave his fight"));
    f.keyNpcName.clear();
    CHECK(Tick(r, f).empty());
    CHECK(Has(r.note, "resting: waiting for 7607 to leave his fight"));
}

static void TestExactCrewHoldDoesNotIdlePullAnOrdinaryUnitBeyondItsRadius()
{
    // An exact-data crew-guard row (no at-least flag, no sweep) reads to radius + 10 for its crew attackers; a loose listed unit between
    // the radius (14) and 24 is still no idle pull, as on any exact hold.
    PlanStep exact = CrewHold();
    exact.flags = ai::kPlanFlagDoneData | ai::kPlanFlagCrewGuard;
    CHECK(ai::NormalizePlanStep(exact) == PlanStepRefusal::None && !HoldSweeps(exact));
    DungeonPlan plan;
    plan.steps = {Move(-30), exact, DoorWait()};
    Run r = Start(&plan, 1);
    Facts f = Party();
    f.leadIsTank = true;
    f.leadStaying = true;
    f.eventData = 5;
    f.units = {Unit(7787, 20.0f, 0, true)};
    f.units[0].distLead = 20.0f;
    for (int i = 0; i < 60; ++i)
        CHECK(Tick(r, f).empty());
    f.units = {Unit(7787, 10.0f, 0, true)}; // inside the radius: the idle pull
    f.units[0].distLead = 10.0f;
    bool pulled = false;
    for (int i = 0; i < 30 && !pulled; ++i)
        pulled = !Tick(r, f).empty();
    CHECK(pulled);
}

int main()
{
    TestHoldDoneSeenFromAway();
    TestPausedHoldDoneResumes();
    TestLeadDeadInHoldRegroups();
    TestHoldStandsPlaceRangedBehindTank();
    TestHoldStandsLetGoWhenTheRangedFallBehindTheTank();
    TestHoldStandsKeptUnlessBothAreFar();
    TestHoldStandsBackWhenTheTankIsBack();
    TestHoldStandsStayWhenTheLeadIsDead();
    TestHoldStandsReleaseOnlyInTheHoldStep();
    TestZfPyramidPhase2Replay();
    TestUldamanHoldsKeepTheirPlacesInReach();
    TestApproachNotReadIsNotNoPath();
    TestBlyHoldEndsWhenTheFightKilledTheCrew();
    TestFightDoesNotStartADataHold();
    TestBlyHoldFoughtOnItsFirstTickEnds();
    TestArenaHoldResetGoesBackToTheGossip();
    TestArenaHoldResetNeedsFiveSeconds();
    TestArenaHoldNotStartedIsNoReset();
    TestArenaHoldInFightIsNoReset();
    TestArenaWipeRearmsTheGossipOnce();
    TestArenaWipeRearmsTheGossipOnTheTick();
    TestArenaSecondWipeGoesBackToTheGossip();
    TestArenaResetReadAfterAnOutOfSightRegroupTick();
    TestArenaHoldWithoutTheFlagIsNoReset();
    TestArenaHoldWithoutAGossipIsNoReset();
    TestUnflaggedUnitsHoldsFriendlyAgainAreNoResets();
    TestBlyHoldUnchangedByTheResetRule();
    TestDeadGossipHoldEndsAtOnceWhenAllLieDead();
    TestDeadGossipHoldEndsWithFriendlySurvivors();
    TestDeadGossipHoldWithoutTheDeadNoteWaits();
    TestDeadGossipHoldWithoutAStartStepDoesNotEnd();
    TestDataAtLeastHoldIsDonePastItsValue();
    TestDataAtLeastFlagIsRefusedElsewhere();
    TestMograineWhitemaneHoldWaitsForValueFour();
    TestCrystalHoldWaitsForActive();
    TestCrystalHoldMissingObject();
    TestCrystalHoldDoneWhenActive();
    TestUnitsHoldNotesCarryNoObjectRead();
    TestPausedHoldDoneLeavesADoorHold();
    TestHoldSweepPullsAStragglerOnlyAfterTheDataStoodStill();
    TestHoldGuardsAUnitOnTheCrewBeyondTheRadius();
    TestHoldSweepWaitsForCalmAfterAFight();
    TestHoldWalksBackBeforeRestingAfterAFight();
    TestHoldWalksBackBeforeRestingFromOutOfSight();
    TestHoldLeashSendsTheTankBackInAFight();
    TestHoldLeashWaitsAfterTheSweepsOwnPull();
    TestHoldLeashExemptionEndsWithTheSweepsFight();
    TestHoldLeashIsOnlyForTheEventsFight();
    TestHoldTankLeashOnlyInTheEventsFight();
    TestHoldFightsAUnitOnTheCrewBeyondTheRadius();
    TestHoldLeashLetsTheTankStandByTheCrew();
    TestKeyNpcDeathStopsTheRunAtOnce();
    TestKeyNpcGoneForTenSecondsStopsTheRun();
    TestKeyNpcNeverSeenAndOutsideTheEventIsNoStop();
    TestHoldEngagesAUnitOnTheCrewInAFight();
    TestCrewLeashExemptionHasAHardBound();
    TestKeyNpcAttackerBypassesAHoldingTank();
    TestCrewFightGraceCoversTheAggroHandoff();
    TestCrewGuardNeedsEntriesAndTheDataDone();
    TestCrewFightGraceStartsInsideTheLeashEdge();
    TestCrewTankBeyondTheRadiusStillEngagesTheCrewsAttacker();
    TestKeyNpcWatchIsScopedToItsEvent();
    TestKeyNpcAttackerGoesBeforeANearerCrewAttackerAndAHealerPickup();
    TestKeyNpcAttackerOnAnUnflaggedHoldGetsNoPriority();
    TestCrewGuardRowSweepStaysNearTheCrew();
    TestKeyNpcUnreadTicksCountNothing();
    TestKeyNpcFightHoldsTheRest();
    TestKeyNpcOutOfCombatLetsTheRestStart();
    TestKeyNpcFightWithoutTheWatchChangesNothing();
    TestKeyNpcFightNoteNamesHim();
    TestExactCrewHoldDoesNotIdlePullAnOrdinaryUnitBeyondItsRadius();
    TestHoldNoteNamesTheUnitsOffTheCircle();
    TestHoldSweepClockRestartsWhenAUnitArrives();
    TestHoldSweepClockIgnoresAUnitFlickeringInAndOut();
    TestEscortHoldRestsBesideTheNpcOffThePoint();
    std::cout << "test_dungeon_hold_policy: ok\n";
    return 0;
}
