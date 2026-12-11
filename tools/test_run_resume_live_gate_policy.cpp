// Standalone check for TBF #1013 (runtime/DungeonRunPolicy.h ResumeLiveGateTick; forever/src/host/run/TbRunFactsPure.h):
//   g++ -std=c++17 -I. -Wall -Wextra tools/test_run_resume_live_gate_policy.cpp -o /tmp/test_resume_gate && /tmp/test_resume_gate
// Live Stratholme (strat-live-first-1457): each `tb run resume` regrouped the party inside the live Crimson camp and they died within 3-30 s,
// and the wipe return's read of the point missed a Gallant and a Conjuror 10.4 and 12.8 yd off it.
//   1. After a resume (and a landed wipe return) the first move reads its point and pauses, naming the point, when a live unit holds it
//      (the wipe return's rule: its own aggro reach plus kLiveHostileMarginYd), however far the lead stands from the point.
//   2. A clear point walks; only that first move is gated; AiPlayerbot.DungeonRunResumeLiveGate = 0 is the old walk.
//   3. The glue's rescue read: a scan over an unloaded grid is no read, and a creature running home in evade mode counts at its home.
#include "../runtime/DungeonRunPolicy.h"
#include "../forever/src/host/run/TbRunFactsPure.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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
namespace fx = TortoiseBots::run::facts;

static PlanStep MoveAt(float x, float y = 0.0f)
{
    PlanStep s;
    s.kind = PlanStepKind::Move;
    s.x = x;
    s.y = y;
    ai::NormalizePlanStep(s);
    return s;
}

static PlanStep PullAt(float x, std::uint32_t entry)
{
    PlanStep s;
    s.kind = PlanStepKind::Pull;
    s.x = x;
    s.radius = 7.0f;
    s.entries = {entry};
    ai::NormalizePlanStep(s);
    return s;
}

static PlanStep DirectAt(float x)
{
    PlanStep s;
    s.kind = PlanStepKind::MoveDirect;
    s.x = x;
    s.y = 0.0f;
    ai::NormalizePlanStep(s);
    return s;
}

// An exact waypoint: the point a direct row after it is launched from (ExactWalkTo).
static PlanStep ExactAt(float x)
{
    PlanStep s = MoveAt(x);
    s.flags = ai::kPlanFlagExact;
    CHECK(ai::NormalizePlanStep(s) == ai::PlanStepRefusal::None);
    return s;
}

// The lead stands at x 0, the point of step `idx` is far off (not in sight): the read around the point is the only thing that can see a pack.
static Facts Far()
{
    Facts f;
    f.total = 5;
    f.alive = 5;
    f.carrier = "Tank";
    f.seen = false;
    f.resumeLiveGate = true;
    return f;
}

static void ReadFor(Facts& f, const PlanStep& p, std::vector<float> unitsYd, float reachYd = 20.0f)
{
    f.rescueRead = true;
    f.rescueReadX = p.x;
    f.rescueReadY = p.y;
    f.rescueReadZ = p.z;
    f.rescueReach.clear();
    std::uint32_t guid = 100;
    for (float const yd : unitsYd)
    {
        StandPackReach u;
        u.guid = guid++;
        u.entry = 10424;
        u.x = p.x + yd;
        u.y = p.y;
        u.z = p.z;
        u.reachYd = reachYd;
        f.rescueReach.push_back(u);
    }
}

// A paused run at step 1 (a move 200 yd out), resumed: the first ticks are the regroup, then the move.
static Run PausedAtMove(DungeonPlan& plan)
{
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f), MoveAt(260.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    return r;
}

// A resume with no route replay (the party stands at the step): the first move is the step's own. The replay has its own tests.
static bool ResumeInPlace(Run& r)
{
    bool const ok = Resume(r);
    r.walkBackDue = false;
    r.walkBack = false;
    return ok;
}

// The gate stays armed until the walk itself starts (Phase::Walk), then drops. The tick that follows the clear read may pause the run for an
// unrelated reason (these tests give it no navmesh), so the gate is called as MoveStep calls it.
static void WalkStarts(Run& r, Facts& f, std::size_t idx = 1)
{
    CHECK(r.resumeGateOn);
    r.state = State::Running;
    EnterPhase(r, Phase::Walk);
    r.walkX = r.plan->steps[idx].x;
    r.walkY = r.plan->steps[idx].y;
    r.walkZ = r.plan->steps[idx].z;
    CHECK(!ResumeLiveGateTick(r, f, r.plan->steps[idx], idx, kTickMs));
    CHECK(!r.resumeGateOn);
    CHECK(!r.rescueScanWanted);
}

// The gate's own pauses (the walk that follows may stop for other reasons: these tests give it no navmesh).
static bool GatePause(Run const& r)
{
    return r.state == State::Paused &&
        (r.note.find("live pack") != std::string::npos || r.note.find("could not be read") != std::string::npos);
}

// Ticks with the same facts until the run leaves Running (the held point is read again for kResumeGateRecheckMs first).
static int TicksToPause(Run& r, Facts& f, int cap = 30)
{
    int n = 0;
    while (r.state == State::Running && n < cap)
    {
        Tick(r, f);
        ++n;
    }
    return n;
}

// Drives ticks until the gate asks for the point's read; returns whether it did within a few ticks.
static bool AsksForRead(Run& r, Facts& f)
{
    for (int i = 0; i < 40 && r.state == State::Running; ++i)
    {
        Tick(r, f);
        if (r.rescueScanWanted)
            return true;
    }
    return false;
}

static void TestHeldPointPausesAfterResume()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    CHECK(r.resumeGateOn);
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == 200.0f); // the read is for the move's point, not for the lead
    // The live units of the logged read stand 10.4 and 12.8 yd off the point, 190+ yd from the lead: both within reach 20 + 8.
    ReadFor(f, plan.steps[1], {10.4f, 12.8f});
    Tick(r, f);
    CHECK(r.state == State::Running); // a held point is read again before it pauses
    int const n = TicksToPause(r, f);
    CHECK(n >= 5 && n <= 8); // about kResumeGateRecheckMs of ticks
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("200") != std::string::npos);
    CHECK(r.note.find("pull it or skip") != std::string::npos);
    CHECK(!r.resumeGateOn);
    // A second resume finds it held again and pauses again: the operator pulls it or skips.
    CHECK(ResumeInPlace(r));
    Facts g = Far();
    CHECK(AsksForRead(r, g));
    ReadFor(g, plan.steps[1], {10.4f});
    TicksToPause(r, g);
    CHECK(r.state == State::Paused && r.note.find("live pack") != std::string::npos);
}

static void TestClearPointWalksAndOnlyTheFirstMoveIsGated()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    // The same unit 29 yd off the point: beyond reach 20 + 8, the point is clear.
    ReadFor(f, plan.steps[1], {29.0f});
    Tick(r, f);
    CHECK(r.resumeGateOn); // one clear read is confirmed by a second
    Tick(r, f);
    CHECK(!GatePause(r));
    WalkStarts(r, f);
    // The next move (step 2) is not gated, a live pack on its read or not.
    r.step = 2;
    ResetStep(r);
    Facts g = Far();
    ReadFor(g, plan.steps[2], {3.0f});
    r.rescueScanWanted = false;
    for (int i = 0; i < 6; ++i)
        Tick(r, g);
    CHECK(!GatePause(r));
    CHECK(!r.rescueScanWanted);
}

// A patrol that crosses the point at the first read moves on: the re-read clears it and the run walks.
static void TestATransientUnitClearsOnTheReread()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    ReadFor(f, plan.steps[1], {5.0f});
    Tick(r, f);
    Tick(r, f);
    CHECK(r.state == State::Running && r.resumeGateOn); // still reading
    ReadFor(f, plan.steps[1], {}); // the patrol moved on
    Tick(r, f);
    Tick(r, f);
    CHECK(!GatePause(r));
    for (int i = 0; i < 10; ++i)
        Tick(r, f);
    CHECK(!GatePause(r));
    WalkStarts(r, f);
}

// A patrol that steps out of reach for ONE read and comes back: the move does not walk on that single clear read.
static void TestOneClearReadDoesNotLetTheMoveWalk()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    ReadFor(f, plan.steps[1], {5.0f});
    Tick(r, f);
    ReadFor(f, plan.steps[1], {}); // clear at one read
    Tick(r, f);
    CHECK(r.resumeGateOn && r.state == State::Running);
    ReadFor(f, plan.steps[1], {5.0f}); // the patrol is back: the clear count starts over
    Tick(r, f);
    ReadFor(f, plan.steps[1], {}); // clear again, once: two clear reads that are not consecutive do not add up
    Tick(r, f);
    CHECK(r.resumeGateOn && r.state == State::Running);
    ReadFor(f, plan.steps[1], {5.0f});
    TicksToPause(r, f);
    CHECK(r.state == State::Paused && r.note.find("live pack") != std::string::npos);
}

// The plan's own next target holds the point: a direct move before a pull, a boss row, an escort or event row.
static void TestOwnNextTargetsAreNoRefusal()
{
    for (PlanStepKind const kind : {PlanStepKind::Pull, PlanStepKind::Boss, PlanStepKind::Hold})
        for (PlanStepKind const move : {PlanStepKind::Move, PlanStepKind::MoveDirect})
        {
            DungeonPlan plan;
            PlanStep m = MoveAt(200.0f);
            m.kind = move;
            PlanStep t = PullAt(215.0f, 10419);
            t.kind = kind;
            plan.steps = {MoveAt(10.0f), m, t};
            for (std::size_t i = 0; i < plan.steps.size(); ++i)
                plan.steps[i].seq = static_cast<std::uint32_t>(i);
            Run r = Start(&plan, 1);
            r.state = State::Paused;
            CHECK(ResumeInPlace(r));
            Facts f = Far();
            CHECK(AsksForRead(r, f));
            ReadFor(f, plan.steps[1], {15.0f});
            f.rescueReach[0].entry = 10419;
            TicksToPause(r, f, 12);
            CHECK(!GatePause(r));
            WalkStarts(r, f);
        }
}

// A resume on a pull row is gated for its route replay only, so the move after its fight is not gated; a landing hands the gate to the next move.
static void TestTheGateIsOnlyForTheFirstMove()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), PullAt(100.0f, 10419), MoveAt(200.0f)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    CHECK(r.resumeGateOn);
    NextStep(r, "pack cleared");
    CHECK(r.step == 2 && !r.resumeGateOn);
    // A landing on a move the party stands on: the gate waits for the next move that walks.
    DungeonPlan p2;
    p2.steps = {MoveAt(0.0f), MoveAt(200.0f), PullAt(320.0f, 10419)};
    Run w = Start(&p2, 0);
    WipeReturnLanded(w, 0, "landed");
    Facts f = Far();
    f.leadX = 0.0f;
    Tick(w, f); // the lead stands on step 0's point
    CHECK(w.resumeGateStandOn);
    NextStep(w, "arrived");
    CHECK(w.step == 1 && w.resumeGateOn);
}

// Codex #1021 r2 (high): the resume's route replay (WalkBack) sends its first move to an earlier point with no check. The gate reads that first
// replay point, and a pack on it pauses the run before any order goes out.
static void TestTheRouteReplayIsGatedToo()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(100.0f), MoveAt(200.0f), MoveAt(260.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 3);
    r.checkpoint = 0;
    r.routeKnown = true;
    r.state = State::Paused;
    CHECK(Resume(r));
    CHECK(r.walkBackDue && r.resumeGateOn);
    Facts f = Far();
    std::string orders;
    CHECK(AsksForRead(r, f));
    CHECK(r.walkBack); // the replay is on: the read is for ITS first point, not the step's (260)
    CHECK(r.rescueScanX < 260.0f);
    std::size_t idx = 0;
    while (idx < plan.steps.size() && plan.steps[idx].x != r.rescueScanX)
        ++idx;
    CHECK(idx < 3);
    ReadFor(f, plan.steps[idx], {6.0f}); // a pack that respawned onto the replay point during the pause
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused && r.note.find("live pack") != std::string::npos);
    CHECK(orders.empty()); // no move went out into it
    CHECK(r.note.find("step " + std::to_string(idx + 1)) != std::string::npos);
}

// The route replay's first point and the step's own point are judged one after the other, each on its own two clear reads.
static void TestEachPointOfTheGateStartsItsReadsOver()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    EnterPhase(r, Phase::Gather);
    ReadFor(f, plan.steps[0], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs));
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs)); // the first point cleared
    ReadFor(f, plan.steps[1], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // the next point is read twice, not on the first one's count
}

// Codex #1021 r2 (medium): the gate used to drop on its first clear read, and a move that waits to gather or to join walked later on a stale
// scan. It stays armed until the walk starts and judges every tick: a pack that arrives during the wait pauses the run.
static void TestAPackThatArrivesDuringTheGatherWaitStillPauses()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    // As MoveStep calls it each tick while the party gathers (phase Gather: no order is out yet).
    EnterPhase(r, Phase::Gather);
    ReadFor(f, plan.steps[1], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs));  // first clear read: once more
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // second: the move may go on
    CHECK(r.resumeGateOn);                                       // ... but nothing was sent yet: still armed
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // still clear while it waits
    ReadFor(f, plan.steps[1], {5.0f});                           // a patrol enters the point during the wait
    bool paused = false;
    for (int i = 0; i < 12 && !paused; ++i)
    {
        ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs);
        paused = r.state == State::Paused;
    }
    CHECK(paused && r.note.find("live pack") != std::string::npos);
}

static void TestKeyOffIsTheOldWalk()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    f.resumeLiveGate = false;
    for (int i = 0; i < 40; ++i)
    {
        ReadFor(f, plan.steps[1], {3.0f}); // a pack right on the point: the old walk ignores it
        Tick(r, f);
        CHECK(!GatePause(r));
    }
    CHECK(!r.rescueScanWanted);
    CHECK(!r.resumeGateOn);
}

static void TestUnreadPointPausesOnceThenWalks()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far(); // no read ever answers: a scan the glue refused (an unloaded grid)
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(ResumeInPlace(r));
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(!GatePause(r));
}

static void TestPacksOfThePlansOwnNextPullAreNoRefusal()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f), PullAt(215.0f, 10419)};
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
        plan.steps[i].seq = static_cast<std::uint32_t>(i); // the plan's own order: the pull comes after the move
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    ReadFor(f, plan.steps[1], {15.0f}); // the pull step's own entry, standing at its point: the pull takes it from there
    f.rescueReach[0].entry = 10419;
    Tick(r, f);
    Tick(r, f);
    CHECK(!GatePause(r));
    WalkStarts(r, f);
}

static void TestAWipeReturnLandingArmsTheGate()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 2);
    CHECK(!r.resumeGateOn);
    WipeReturnLanded(r, 1, "landed");
    CHECK(r.resumeGateOn && r.step == 1);
    // A run that goes on to a pull has used the gate up.
    NextStep(r, "arrived");
    CHECK(r.step == 2 && !r.resumeGateOn);
}

// #1021: only the resume gate's own requests flag their read for the lone-trash drop (Run::rescueScanGate); a rescue's or a wipe return's
// request counts every aggressive unit. The glue applies fx::DropLoneTrash on this flag alone (test_rescue_read_wiring.py).
static void TestOnlyTheGateRequestsDropLoneTrash()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f)};
    Run r = Start(&plan, 1);
    Facts f = Far();
    CHECK(RequestRescueScan(r, 1)); // a rescue's request
    CHECK(r.rescueScanWanted && !r.rescueScanGate);
    r.rescueScanWanted = false;
    CHECK(RequestRescueScan(r, 1, true)); // the resume gate's
    CHECK(r.rescueScanWanted && r.rescueScanGate);
    // The gate's own reads carry the flag...
    DungeonPlan p2;
    Run g = PausedAtMove(p2);
    CHECK(ResumeInPlace(g));
    Facts gf = Far();
    CHECK(AsksForRead(g, gf));
    CHECK(g.rescueScanGate);
    // ... and a rescue armed on the same run asks again without it.
    RescueDue(g, gf, 1);
    CHECK(g.rescueScanWanted && !g.rescueScanGate);
}

static void TestTheGlueReadRule()
{
    // A scan over an unloaded grid is no read: the old code answered it with an empty list, which read as "no hostile here".
    CHECK(kRescueEvadeVisitYd > kRescueScanYd); // an evader is found by its home even while it stands out past the filter
    CHECK(!fx::RescueScanIsRead(false));
    CHECK(fx::RescueScanIsRead(true));
    // A creature running home holds the point at its home; one that is not evading holds where it stands.
    fx::HoldSpot const now{300.0f, 0.0f, 0.0f}, home{205.0f, 0.0f, 0.0f};
    fx::HoldSpot const evading = fx::RescueHoldSpot(true, now, home);
    fx::HoldSpot const standing = fx::RescueHoldSpot(false, now, home);
    CHECK(evading.x == 205.0f && standing.x == 300.0f);
    StandPackReach u;
    u.reachYd = 20.0f;
    u.x = evading.x;
    CHECK(LiveHostileHoldsPoint(u, 200.0f, 0.0f, 0.0f));
    u.x = standing.x;
    CHECK(!LiveHostileHoldsPoint(u, 200.0f, 0.0f, 0.0f));
}

// Live Stratholme (strat-live-3): a lone Plagued Insect (normal rank, no plan row lists it) 9.9 yd from the point held every resume. The glue
// leaves out the units that cannot threaten the party (fx::RescueUnitIgnored) and builds the read from the rest; a real pack still holds.
struct Seen
{
    float yd;
    fx::RescueUnitObs obs;
};
static void ReadFromGlue(Facts& f, const PlanStep& p, std::vector<Seen> const& seen, std::uint32_t partyLevel)
{
    f.rescueRead = true;
    f.rescueReadX = p.x;
    f.rescueReadY = p.y;
    f.rescueReadZ = p.z;
    f.rescueReach.clear();
    std::uint32_t guid = 500;
    std::vector<Seen> kept;
    for (Seen const& u : seen)
        if (!fx::RescueUnitIgnored(u.obs, partyLevel))
            kept.push_back(u);
    std::vector<fx::TrashObs> obs;
    for (Seen const& u : kept)
    {
        fx::TrashObs t;
        t.at.x = p.x + u.yd;
        t.at.y = p.y;
        t.at.z = p.z;
        t.trash = fx::RescueUnitTrash(u.obs, partyLevel);
        obs.push_back(t);
    }
    std::vector<bool> const drop = fx::DropLoneTrash(obs);
    for (std::size_t i = 0; i < kept.size(); ++i)
    {
        if (drop[i])
            continue;
        StandPackReach r;
        r.guid = guid++;
        r.entry = 10461;
        r.x = p.x + kept[i].yd;
        r.y = p.y;
        r.z = p.z;
        r.reachYd = 20.0f;
        f.rescueReach.push_back(r);
    }
}

// The landing's read: the glue leaves out only the units that cannot threaten the party (RescueUnitIgnored), never a lone one (#1021).
static void ReadForLanding(Facts& f, const PlanStep& p, std::vector<Seen> const& seen, std::uint32_t partyLevel)
{
    f.rescueRead = true;
    f.rescueReadX = p.x;
    f.rescueReadY = p.y;
    f.rescueReadZ = p.z;
    f.rescueReach.clear();
    std::uint32_t guid = 700;
    for (Seen const& u : seen)
    {
        if (fx::RescueUnitIgnored(u.obs, partyLevel))
            continue;
        StandPackReach r;
        r.guid = guid++;
        r.entry = 10461;
        r.x = p.x + u.yd;
        r.y = p.y;
        r.z = p.z;
        r.reachYd = 20.0f;
        f.rescueReach.push_back(r);
    }
}

static fx::RescueUnitObs Insect()
{
    fx::RescueUnitObs o;
    o.normalRank = true;
    o.level = 55;
    return o;
}

static fx::RescueUnitObs Elite60()
{
    fx::RescueUnitObs o;
    o.level = 60;
    return o;
}

static void TestUnitsThatCannotThreatenAreLeftOutOfTheRead()
{
    // Lone trash: a non-elite unit no plan row lists, at or below the party's level. Never an elite, a listed unit, or one above the party.
    CHECK(fx::RescueUnitTrash(Insect(), 60));
    fx::RescueUnitObs listed = Insect();
    listed.planListed = true;
    CHECK(!fx::RescueUnitTrash(listed, 60) && !fx::RescueUnitIgnored(listed, 60));
    CHECK(!fx::RescueUnitTrash(Elite60(), 60) && !fx::RescueUnitIgnored(Elite60(), 60));
    fx::RescueUnitObs above = Insect();
    above.level = 61;
    CHECK(!fx::RescueUnitTrash(above, 60));
    // Codex #1021 r3: ForeverCore's grey aggro suppression is off by default, so a grey elite still holds.
    fx::RescueUnitObs grey = Elite60();
    grey.level = 40;
    CHECK(!fx::RescueUnitIgnored(grey, 60) && !fx::RescueUnitTrash(grey, 60));
    // Alone: dropped; two or more within 10 yd of each other: kept; one far from the others: dropped, the pair stays.
    auto at = [](float x, bool trash)
    {
        fx::TrashObs t;
        t.at.x = x;
        t.trash = trash;
        return t;
    };
    CHECK(fx::DropLoneTrash({at(0, true)})[0]);
    auto pair = fx::DropLoneTrash({at(0, true), at(9.9f, true)});
    CHECK(!pair[0] && !pair[1]);
    auto far3 = fx::DropLoneTrash({at(0, true), at(9.9f, true), at(40.0f, true)});
    CHECK(!far3[0] && !far3[1] && far3[2]);
    auto beside = fx::DropLoneTrash({at(0, true), at(5.0f, false)}); // beside an elite: kept (and the elite itself is never dropped)
    CHECK(!beside[0] && !beside[1]);
    for (int i = 0; i < 5; ++i)
    {
        fx::RescueUnitObs o = Elite60();
        (i == 0 ? o.ambient : i == 1 ? o.passive : i == 2 ? o.unattackable : i == 3 ? o.civilian : o.trigger) = true;
        CHECK(fx::RescueUnitIgnored(o, 60));
    }
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), PullAt(100.0f, 10419)};
    CHECK(PlanListsEntry(&plan, 10419) && !PlanListsEntry(&plan, 10461) && !PlanListsEntry(nullptr, 10419) && !PlanListsEntry(&plan, 0));
}

static void TestALoneInsectNoLongerStallsTheGateButARealPackStillPauses()
{
    DungeonPlan plan;
    // The insect alone at 9.9 yd: the read is empty, the move walks.
    Run a = PausedAtMove(plan);
    CHECK(ResumeInPlace(a));
    Facts f = Far();
    CHECK(AsksForRead(a, f));
    ReadFromGlue(f, plan.steps[1], {{9.9f, Insect()}}, 60);
    CHECK(f.rescueReach.empty());
    TicksToPause(a, f, 12);
    CHECK(!GatePause(a));
    WalkStarts(a, f);
    // The insect beside a real pack (a level-60 elite 12 yd off): the gate still pauses.
    Run b = PausedAtMove(plan);
    CHECK(ResumeInPlace(b));
    Facts g = Far();
    CHECK(AsksForRead(b, g));
    ReadFromGlue(g, plan.steps[1], {{9.9f, Insect()}, {12.0f, Elite60()}}, 60);
    CHECK(g.rescueReach.size() == 2); // the insect stands within 10 yd of the elite: not alone, so it stays
    TicksToPause(b, g);
    CHECK(GatePause(b) && b.note.find("live pack") != std::string::npos);
}

// Dire Maul East: whole camps no row owns. Three unlisted non-elite units together hold the point; one above the party's level does too.
static void TestAnUnlistedNonEliteCampHoldsThePoint()
{
    DungeonPlan plan;
    Run a = PausedAtMove(plan);
    CHECK(ResumeInPlace(a));
    Facts f = Far();
    CHECK(AsksForRead(a, f));
    ReadFromGlue(f, plan.steps[1], {{9.9f, Insect()}, {12.0f, Insect()}, {14.0f, Insect()}}, 60);
    CHECK(f.rescueReach.size() == 3);
    TicksToPause(a, f);
    CHECK(GatePause(a) && a.note.find("live pack") != std::string::npos);
    Run b = PausedAtMove(plan);
    CHECK(ResumeInPlace(b));
    Facts g = Far();
    CHECK(AsksForRead(b, g));
    fx::RescueUnitObs tall = Insect();
    tall.level = 62;
    ReadFromGlue(g, plan.steps[1], {{9.9f, tall}}, 60);
    CHECK(g.rescueReach.size() == 1);
    TicksToPause(b, g);
    CHECK(GatePause(b));
}

// Review r5 (medium): a camp spread 11+ yd apart is not dropped unit by unit. Units 12 and 24 yd apart each have a neighbour within 30 yd.
static void TestASpreadCampHoldsThePoint()
{
    DungeonPlan plan;
    for (float spacing : {12.0f, 24.0f})
    {
        Run a = PausedAtMove(plan);
        CHECK(ResumeInPlace(a));
        Facts f = Far();
        CHECK(AsksForRead(a, f));
        ReadFromGlue(f, plan.steps[1], {{9.9f, Insect()}, {9.9f + spacing, Insect()}, {9.9f + 2 * spacing, Insect()}}, 60);
        CHECK(f.rescueReach.size() == 3);
        TicksToPause(a, f);
        CHECK(GatePause(a) && a.note.find("live pack") != std::string::npos);
    }
    auto at = [](float x)
    {
        fx::TrashObs t;
        t.at.x = x;
        t.trash = true;
        return t;
    };
    auto d = fx::DropLoneTrash({at(0), at(29.9f)});
    CHECK(!d[0] && !d[1]);
    d = fx::DropLoneTrash({at(0), at(30.5f)});
    CHECK(d[0] && d[1]);
}

// #1021: the lone-trash exception is the resume check's only. A landing counts every aggressive unit: one unlisted non-elite unit at the
// party's own level, its aggro reach covering the landing, holds the teleport (RescueUnitIgnored leaves out only the units that cannot
// threaten), while the gate's own read leaves the same unit out.
static void TestALoneUnlistedUnitHoldsALandingButNotTheGateRead()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f)};
    Run r = Start(&plan, 1);
    Facts f = Far();
    fx::RescueUnitObs lvl = Insect();
    lvl.level = 60;
    ReadForLanding(f, plan.steps[1], {{9.9f, lvl}}, 60);
    CHECK(f.rescueReach.size() == 1); // the landing's read kept it: no lone-trash drop
    CHECK(SkipReadHostilesHold(r, f, plan.steps[1], f.rescueReach, plan.steps[1].x, plan.steps[1].y, plan.steps[1].z));
    Facts g = Far();
    ReadFromGlue(g, plan.steps[1], {{9.9f, lvl}}, 60);
    CHECK(g.rescueReach.empty()); // the gate's read drops it
    CHECK(!SkipReadHostilesHold(r, g, plan.steps[1], g.rescueReach, plan.steps[1].x, plan.steps[1].y, plan.steps[1].z));
}

// Review r5 (low) / Codex r5 (medium): a patrol that flickers in and out of reach cannot hold the gate forever: the gate's total time on a point is capped
// and the pause names the pack that held it.
static void TestAFlickeringPatrolPausesAtTheCap()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts held = Far();
    Facts clear = Far();
    CHECK(AsksForRead(r, held));
    ReadFor(held, plan.steps[1], {5.0f});
    ReadFor(clear, plan.steps[1], {});
    int ticks = 0;
    while (r.state == State::Running && ticks < 60)
    {
        Tick(r, ticks % 2 ? clear : held);
        ++ticks;
    }
    CHECK(r.state == State::Paused);
    CHECK(ticks >= 30 && ticks <= 32); // not before the cap, not after
    CHECK(GatePause(r) && r.note.find("live pack") != std::string::npos);
}

// Round 7 (medium): the 30 s cap counts only while the gate is HOLDING. A point that has cleared and whose walk is long (hops of a walk back, an
// exact-launch walk, a gather for a straggler) is not paused by it.
static void TestALongWalkAfterTheClearanceIsNotCapped()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    ReadFor(f, plan.steps[1], {});
    EnterPhase(r, Phase::Gather);
    CHECK(ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs));
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // cleared
    // A 120 s walk back in hops toward other points, then a gather: the gate is called each tick, the clock runs, the glue reads every 2 s.
    for (int i = 0; i < 120; ++i)
    {
        r.runMs += kTickMs;
        bool const stale = r.runMs - r.resumeGateClearAtMs >= 2000;
        Facts g = stale && !r.rescueScanWanted ? Far() : f;
        if (r.rescueScanWanted)
            g = f; // the glue answered the request
        ResumeLiveGateTick(r, g, plan.steps[1], 1, kTickMs);
        CHECK(r.state == State::Running);
    }
    CHECK(r.resumeGateOn);
}

// Round 7 (medium): a cleared point's read ages on the RUN's clock: a fight or rest between the clear read and the launch (the gate is not called
// meanwhile) makes the read too old, and the move holds for a fresh one before it goes out.
static void TestAFightBetweenClearanceAndLaunchForcesAFreshRead()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    EnterPhase(r, Phase::Gather);
    ReadFor(f, plan.steps[1], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs));
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // cleared
    Facts none = Far();
    r.rescueScanWanted = false;
    r.runMs += kTickMs;
    CHECK(!ResumeLiveGateTick(r, none, plan.steps[1], 1, kTickMs)); // a second later: the read stands
    CHECK(!r.rescueScanWanted);
    r.runMs += 60000; // a fight and a rest ran: the gate was not called
    CHECK(ResumeLiveGateTick(r, none, plan.steps[1], 1, kTickMs)); // too old: the move holds and asks
    CHECK(r.rescueScanWanted);
    ReadFor(f, plan.steps[1], {5.0f}); // a pack now stands on the point
    bool paused = false;
    for (int i = 0; i < 12 && !paused; ++i)
    {
        ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs);
        paused = r.state == State::Paused;
    }
    CHECK(paused && r.note.find("live pack") != std::string::npos);
}

// Codex r5 (medium): a re-read that does not come takes the clearance away (the move holds and reads again).
static void TestAFailedRereadTakesTheClearanceAway()
{
    DungeonPlan plan;
    Run r = PausedAtMove(plan);
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    EnterPhase(r, Phase::Gather);
    ReadFor(f, plan.steps[1], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs));
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs)); // cleared
    Facts none = Far(); // the glue's answers stop (an unloaded grid)
    r.rescueScanWanted = false;
    r.runMs += 5000;
    CHECK(ResumeLiveGateTick(r, none, plan.steps[1], 1, kTickMs)); // old: asked, holds
    CHECK(r.rescueScanWanted);
    CHECK(ResumeLiveGateTick(r, none, plan.steps[1], 1, kTickMs)); // it did not come: the clearance is gone, reading again
    CHECK(r.resumeGateClearReads == 0 && r.rescueScanWanted);
}

// Review r5 (low): the replay reads EVERY point before walking to it: a pack on the second replay point pauses the run after the first walk started.
static void TestEveryReplayPointIsReadBeforeItsWalk()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(100.0f), MoveAt(200.0f), MoveAt(260.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 3);
    r.state = State::Paused;
    CHECK(Resume(r));
    r.walkBack = true;
    Facts f = Far();
    // Point 1 (index 0): clear, the walk starts toward it; the gate stays armed (a replay).
    ReadFor(f, plan.steps[0], {});
    CHECK(ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs));
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs));
    EnterPhase(r, Phase::Walk);
    r.walkX = plan.steps[0].x;
    r.walkY = plan.steps[0].y;
    r.walkZ = plan.steps[0].z;
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs));
    CHECK(r.resumeGateOn);
    // The replay moves on to the next point while the old walk's phase is still set: the point is read, and a pack on it pauses.
    ReadFor(f, plan.steps[1], {5.0f});
    bool paused = false;
    for (int i = 0; i < 12 && !paused; ++i)
    {
        ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs);
        paused = r.state == State::Paused;
    }
    CHECK(paused && r.note.find("step 2") != std::string::npos && r.note.find("live pack") != std::string::npos);
}

static void TestTheReadAroundThePointSeesPacksFarFromTheLead()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(300.0f)};
    Run r = Start(&plan, 1);
    Facts f = Far();
    f.leadX = -400.0f; // the lead stands 700 yd from the point
    ReadFor(f, plan.steps[1], {10.4f, 12.8f});
    CHECK(PointNearLivePack(r, f.team, 300.0f, 0.0f, 0.0f, &f, nullptr, nullptr, true));
    ReadFor(f, plan.steps[1], {26.0f}); // inside reach 20 + kLiveHostileMarginYd 8: held
    CHECK(PointNearLivePack(r, f.team, 300.0f, 0.0f, 0.0f, &f, nullptr, nullptr, true));
    ReadFor(f, plan.steps[1], {28.1f});
    CHECK(!PointNearLivePack(r, f.team, 300.0f, 0.0f, 0.0f, &f, nullptr, nullptr, true));
}

// A full wipe on step 5 (the pull row) and the revive: `up` is the facts of the party up and gathered beside the lead bot.
static Run WipedParty(DungeonPlan& plan, Facts& up)
{
    Run r = Start(&plan, 5);
    Facts dead = Far();
    dead.alive = 0;
    dead.dead = 5;
    dead.leadAlive = false;
    dead.deadNames = {"Tank", "Ann", "Bo", "Cy", "Di"};
    dead.members.clear();
    dead.holdUnitsRead = true;
    CHECK(Tick(r, dead).empty());
    CHECK(Tick(r, dead) == "revive party");
    for (int i = 0; i < 10; ++i)
        Tick(r, dead);
    up = Far();
    up.leadX = 0.0f;
    up.leadY = 500.0f;
    up.seen = false;
    up.holdUnitsRead = true;
    auto member = [](const std::string& name)
    {
        MemberFact m;
        m.name = name;
        m.yd = 5.0f;
        m.x = 5.0f;
        return m;
    };
    up.members = {member("Ann"), member("Bo"), member("Cy"), member("Di")};
    up.maxMemberYd = 5;
    up.pointLiquid = [](float, float, float) { return false; };
    up.pointFloorZ = [](float, float, float z) { return z; };
    return r;
}

// Answers the gate's scan of the point it asked for this tick with one pack standing on it.
static void ReadHeldAtAskedPoint(Run& r, Facts& f)
{
    float const at = r.rescueScanX;
    f.rescueRead = true;
    f.rescueReadX = at;
    f.rescueReadY = 0.0f;
    f.rescueReadZ = 0.0f;
    StandPackReach pack;
    pack.x = at;
    pack.y = 0.0f;
    pack.z = 0.0f;
    pack.reachYd = 20.0f;
    f.rescueReach = {pack};
}

// #1013: a direct move is launched from an exact waypoint the party still has to walk to: the resume gate reads the step's own points in
// the order the party walks them, the landing first and then the launch. A pack on the launch pauses before the walk to it goes out.
static void TestTheLaunchPointIsReadAfterTheLanding()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing first
    ReadFor(f, plan.steps[1], {});            // the landing clears
    Tick(r, f);                               // one clear read: a second is asked
    Tick(r, f);                               // cleared: the launch is read
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[0].x);  // then the launch
    ReadFor(f, plan.steps[0], {5.0f});        // a pack on the launch, the landing clear
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty()); // no move went out toward the launch
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 1") != std::string::npos); // the launch row is named
}

// The same on the route replay: its direct row reads its landing first, then the exact waypoint it is launched from.
static void TestTheReplayReadsTheLandingThenTheLaunch()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), ExactAt(100.0f), DirectAt(200.0f), MoveAt(260.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 4);
    r.checkpoint = 0;
    r.routeKnown = true;
    r.state = State::Paused;
    CHECK(Resume(r));
    Facts f = Far();
    Tick(r, f); // the walk back arms: its hole replay first walks to the direct row's launch (step 2)
    CHECK(r.walkBack);
    r.walkBackIdx = 2; // the replay has reached the direct row, its launch still unproved
    r.rescueScanWanted = false;
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[2].x); // the direct row's landing first
    ReadFor(f, plan.steps[2], {});
    Tick(r, f);
    Tick(r, f);
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[1].x); // then its launch
    ReadFor(f, plan.steps[1], {5.0f});
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos);
}

// Proving the launch does not drop the gate: the walk to the launch keeps it armed, and the landing is read once the launch is proved.
static void TestTheLandingIsReadOnceTheLaunchIsProved()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    EnterPhase(r, Phase::Walk); // the walk to the launch is on its way
    r.walkX = plan.steps[0].x;
    r.walkY = plan.steps[0].y;
    r.walkZ = plan.steps[0].z;
    ReadFor(f, plan.steps[0], {});
    CHECK(!ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs)); // the launch walk: no read, no disarm
    CHECK(r.resumeGateOn);
    // Proved: the lead stands on the launch. The landing's held read now pauses after the ordinary recheck.
    r.exactProved = 0;
    f.leadX = plan.steps[0].x;
    f.leadY = plan.steps[0].y;
    f.leadZ = plan.steps[0].z;
    ReadFor(f, plan.steps[1], {5.0f});
    int ticks = 0;
    for (; ticks < 20 && r.state == State::Running; ++ticks)
        ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs);
    CHECK(r.state == State::Paused);
    CHECK(ticks >= 5); // the ordinary recheck, not the first held read
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos);
}

// Round 5 (#1021) a: the landing is read before the launch. A pack on the landing pauses the run naming that row, and the launch is never
// read or walked to.
static void TestAHeldLandingPausesBeforeTheLaunchIsRead()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing first
    ReadFor(f, plan.steps[1], {5.0f});       // the launch would clear; the landing does not
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos); // the landing row is named
}

// Round 5 (#1021) b: the same on the route replay. Its direct row reads its landing before its launch, and a held landing pauses there.
static void TestTheReplayReadsTheLandingFirstAndPausesOnIt()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), ExactAt(100.0f), DirectAt(200.0f), MoveAt(260.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 4);
    r.checkpoint = 0;
    r.routeKnown = true;
    r.state = State::Paused;
    CHECK(Resume(r));
    Facts f = Far();
    Tick(r, f); // the walk back arms
    CHECK(r.walkBack);
    r.walkBackIdx = 2; // the replay reached the direct row, its launch still unproved
    r.rescueScanWanted = false;
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[2].x); // the direct row's landing first
    ReadFor(f, plan.steps[2], {5.0f});
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 3") != std::string::npos); // the direct row is named
}

// Round 5 (#1021) c: an unread launch pauses once and passes that point alone on the resume; the gate stays on, so the landing is read
// (and holds) next, and no order goes out.
static void TestAnUnreadLaunchPassesThenTheLandingPauses()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far(); // the launch's read never answers
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing first
    ReadFor(f, plan.steps[1], {});
    Tick(r, f);
    Tick(r, f);
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[0].x); // then the launch, which stays unread
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(r.note.find("step 1") != std::string::npos); // the launch row
    CHECK(ResumeInPlace(r));
    ReadFor(f, plan.steps[1], {5.0f}); // the landing is read again on the resume, and it holds
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos); // the landing, not the passed launch
}

// Round 5 (#1021) d: an unread landing pauses once and passes that point alone on the resume; the gate stays on for the launch, and a pack
// on the launch pauses there.
static void TestAnUnreadLandingPassesThenTheLaunchPauses()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far(); // no read ever answers
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos); // the landing
    CHECK(ResumeInPlace(r));
    // The passed landing is asked once more (the resume re-arms the read wait) and then passes without an answer; the launch is read.
    for (int i = 0; i < 8 && r.state == State::Running && r.rescueScanX != plan.steps[0].x; ++i)
        Tick(r, f);
    CHECK(r.state == State::Running);
    CHECK(r.rescueScanX == plan.steps[0].x); // the landing passed, the launch is read
    ReadFor(f, plan.steps[0], {5.0f});
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 1") != std::string::npos); // the launch
}

// Round 5 (#1021) e: the arrival shortcut is exact on an exact point (1.5 yd). A lead bot 2 yd off a held exact launch is still walking onto
// it, so the launch's pack is read and pauses the run before any walk goes out.
static void TestTwoYardsFromTheExactLaunchIsStillRead()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    f.seen = true;
    f.leadX = 8.0f; // 2 yd off the launch (10): within kArriveYd, outside kExactArriveYd
    CHECK(AsksForRead(r, f));
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing first
    ReadFor(f, plan.steps[1], {});
    Tick(r, f);
    Tick(r, f);
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[0].x); // the launch is read, not taken as reached
    ReadFor(f, plan.steps[0], {5.0f});
    std::string orders;
    for (int i = 0; i < 20 && r.state == State::Running; ++i)
        orders += Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 1") != std::string::npos);
}

// Round 5 (#1021) f: the whole order for a direct row: the landing clears, the launch clears, the walk to the launch goes out; once the
// launch is proved the landing is read again (fresh), and only then does the direct order go out.
static void TestTheLandingIsReadAgainAfterTheLaunchProof()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    f.seen = true;
    f.directJoinRead = true;
    ReadFor(f, plan.steps[1], {});
    std::string order;
    auto step = [&]()
    {
        order.clear();
        MoveStep(r, f, plan.steps[r.step], kTickMs, order);
    };
    step();
    CHECK(order.empty());
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing is the first read
    step(); // the landing cleared
    CHECK(order.empty());
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[0].x); // then the launch
    ReadFor(f, plan.steps[0], {});
    step();
    CHECK(order.empty());
    step(); // the launch cleared: the walk to it goes out
    CHECK(order == MoveOrder(plan.steps[0].x, plan.steps[0].y, plan.steps[0].z, false));
    CHECK(r.phase == Phase::Walk && r.walkX == plan.steps[0].x);
    // Proved: the lead stands on the launch. The landing is read again, fresh, before the direct order.
    r.exactProved = 0;
    f.leadX = plan.steps[0].x;
    f.leadY = plan.steps[0].y;
    f.leadZ = plan.steps[0].z;
    r.rescueScanWanted = false;
    step();
    CHECK(order.empty());
    CHECK(r.rescueScanWanted);
    CHECK(r.rescueScanX == plan.steps[1].x); // the landing again, not a stale clearance
    ReadFor(f, plan.steps[1], {});
    step();
    CHECK(order.empty());
    step();
    CHECK(order == MoveOrder(plan.steps[1].x, plan.steps[1].y, plan.steps[1].z, true));
}

// #1021: a plan row of the other team is no target of the gate's own-next exemption: the pack it owns holds the point, and the move pauses.
static void TestTheOtherTeamsTargetIsNoRefusal()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f), PullAt(215.0f, 10419)};
    plan.steps[2].flags = ai::kPlanFlagHorde;
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
        plan.steps[i].seq = static_cast<std::uint32_t>(i);
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    f.team = ai::kPlanFlagAlliance;
    CHECK(AsksForRead(r, f));
    ReadFor(f, plan.steps[1], {15.0f});
    f.rescueReach[0].entry = 10419;
    TicksToPause(r, f, 12);
    CHECK(GatePause(r));
    CHECK(r.state == State::Paused && r.note.find("step 2") != std::string::npos);
}

// The regroup's own refusal (the return's window ran out) does not gate the resume by itself: the resume replays the way back, and a held
// read of the replay point pauses it after the ordinary recheck, naming the pack. No move order goes out into it.
static void TestTheRegroupRefusalResumePausesAfterTheRecheck()
{
    DungeonPlan plan;
    // A live pack on every point the return may use (each candidate mirrored by a pull past the current step): its search
    // finds no clear point, so the return is refused before it arms.
    plan.steps = {MoveAt(0.0f), MoveAt(20.0f), MoveAt(40.0f), MoveAt(60.0f), MoveAt(80.0f), PullAt(100.0f, 1),
        PullAt(0.0f, 2), PullAt(20.0f, 3), PullAt(40.0f, 4), PullAt(60.0f, 5), PullAt(80.0f, 6)};
    Facts up;
    Run r = WipedParty(plan, up);
    std::string orders;
    for (int i = 0; i < 90 && r.state == State::Running; ++i)
    {
        if (r.rescueScanWanted)
            ReadHeldAtAskedPoint(r, up);
        orders += Tick(r, up);
    }
    CHECK(r.state == State::Paused);
    CHECK(orders.empty());
    CHECK(r.note.find("wipe return refused:") != std::string::npos &&
        r.note.find("the party does not walk back into it") != std::string::npos);
    CHECK(Resume(r));
    orders.clear();
    int ticks = 0;
    for (; ticks < 20 && r.state == State::Running; ++ticks)
    {
        ReadHeldAtAskedPoint(r, up);
        orders += Tick(r, up);
    }
    CHECK(r.state == State::Paused);
    CHECK(orders.empty()); // no move went out into the pack
    CHECK(ticks >= 5); // the ordinary recheck, never a pause at the first held read
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 5") != std::string::npos);
}

// The unread rule does not spend the replay's gate: a replay point whose read never comes pauses once and then walks, and the
// next replay point is still read (a pack on it pauses the run), so the second resume's walk opens no later point.
static void TestAnUnreadReplayPointKeepsTheGateForTheNextOne()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(100.0f), MoveAt(200.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 3);
    r.state = State::Paused;
    CHECK(Resume(r));
    r.walkBack = true;
    Facts f = Far(); // the first replay point's read never comes
    for (int i = 0; i < 10 && r.state == State::Running; ++i)
        ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs);
    CHECK(r.state == State::Paused && r.note.find("could not be read") != std::string::npos);
    CHECK(Resume(r));
    r.walkBack = true;
    bool walked = false;
    for (int i = 0; i < 10 && !walked && r.state == State::Running; ++i)
        walked = !ResumeLiveGateTick(r, f, plan.steps[0], 0, kTickMs);
    CHECK(walked && r.state == State::Running);
    CHECK(r.resumeGateOn); // the replay is not over: its next point is gated
    ReadFor(f, plan.steps[1], {5.0f});
    for (int i = 0; i < 12 && r.state == State::Running; ++i)
        ResumeLiveGateTick(r, f, plan.steps[1], 1, kTickMs);
    CHECK(r.state == State::Paused && r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos);
}

// Round 6 (#1021): a direct row has two points, and neither read may come: the landing pauses, then the launch pauses, and one slot remembered
// only the point that paused last, so each resume passed one and paused on the other for ever. Each unread point passes once: the third resume
// sends the launch walk with no read and no pause.
static void TestTwoUnreadPointsEachPassOnce()
{
    DungeonPlan plan;
    plan.steps = {ExactAt(10.0f), DirectAt(50.0f), PullAt(80.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    CHECK(ResumeInPlace(r));
    Facts f = Far(); // no read ever answers
    f.seen = true;
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos); // the landing
    // Resume 2: the landing passes (it paused once), the unread launch pauses.
    CHECK(ResumeInPlace(r));
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(r.note.find("step 1") != std::string::npos); // the launch
    // Resume 3: both points passed (each after its own read wait): the walk to the launch goes out, nothing pauses.
    CHECK(ResumeInPlace(r));
    std::string order;
    for (int i = 0; i < 20 && order.empty() && r.state == State::Running; ++i)
        MoveStep(r, f, plan.steps[r.step], kTickMs, order);
    CHECK(r.state == State::Running);
    CHECK(order == MoveOrder(plan.steps[0].x, plan.steps[0].y, plan.steps[0].z, false));
    CHECK(r.phase == Phase::Walk && r.walkX == plan.steps[0].x);
    // A step done forgets the points it passed unread: a later return to step 2 pauses on its landing afresh (an unread pass is not
    // carried over into the next arrival).
    NextStep(r, "the launch walk went out");
    WipeReturnLanded(r, 1, "the wipe's return landed the party");
    for (int i = 0; i < 60 && r.state == State::Running; ++i)
        Tick(r, f);
    CHECK(r.state == State::Paused);
    CHECK(r.note.find("could not be read") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos); // the landing, paused again
}

// Round 6 (#1021): the test speed's leash holds a walk where it stands (no move of the party's goes out), so the resume gate stays armed and
// reads the point: a pack that reaches it while the party waits pauses the run, and the leash's release sends no move into it.
static void TestTheSpeedLeashKeepsTheGateArmed()
{
    DungeonPlan plan;
    plan.steps = {MoveAt(10.0f), MoveAt(200.0f), PullAt(320.0f, 10419)};
    Run r = Start(&plan, 1);
    r.state = State::Paused;
    r.testSpeed = 2.0f;
    r.speedNow = 2.0f;
    CHECK(ResumeInPlace(r));
    Facts f = Far();
    f.seen = true;
    MemberFact m;
    m.name = "Ann";
    m.yd = 40.0f;
    m.x = -40.0f;
    f.members = {m};
    f.maxMemberYd = 40.0f;
    ReadFor(f, plan.steps[1], {});
    std::string order;
    auto step = [&]()
    {
        order.clear();
        MoveStep(r, f, plan.steps[r.step], kTickMs, order);
    };
    step(); // the first clear read
    CHECK(r.state == State::Running && order.empty());
    step(); // the second: the move goes out ... into the leash's hold
    CHECK(r.state == State::Running);
    CHECK(r.speedLeash);
    CHECK(order == MoveOrder(f.leadX, f.leadY, f.leadZ, false));
    CHECK(r.phase == Phase::Walk && r.walkX == plan.steps[1].x);
    // The party waits on the leash and a pack reaches the point: the gate is still armed and pauses the run.
    ReadFor(f, plan.steps[1], {5.0f});
    for (int i = 0; i < 90 && r.state == State::Running; ++i)
        step();
    CHECK(r.state == State::Paused);
    CHECK(r.speedLeash); // the leash never let the walk go
    CHECK(r.note.find("live pack") != std::string::npos);
    CHECK(r.note.find("step 2") != std::string::npos);
    // The party closed up (the leash would release): the paused run sends no move toward the pack.
    Facts g = f;
    g.members[0].yd = 5.0f;
    g.maxMemberYd = 5.0f;
    CHECK(Tick(r, g).empty());
    CHECK(r.state == State::Paused);
}

int main()
{
    TestHeldPointPausesAfterResume();
    TestClearPointWalksAndOnlyTheFirstMoveIsGated();
    TestATransientUnitClearsOnTheReread();
    TestOneClearReadDoesNotLetTheMoveWalk();
    TestOwnNextTargetsAreNoRefusal();
    TestTheGateIsOnlyForTheFirstMove();
    TestTheRouteReplayIsGatedToo();
    TestEachPointOfTheGateStartsItsReadsOver();
    TestAPackThatArrivesDuringTheGatherWaitStillPauses();
    TestKeyOffIsTheOldWalk();
    TestUnreadPointPausesOnceThenWalks();
    TestPacksOfThePlansOwnNextPullAreNoRefusal();
    TestAWipeReturnLandingArmsTheGate();
    TestOnlyTheGateRequestsDropLoneTrash();
    TestTheGlueReadRule();
    TestUnitsThatCannotThreatenAreLeftOutOfTheRead();
    TestALoneInsectNoLongerStallsTheGateButARealPackStillPauses();
    TestAnUnlistedNonEliteCampHoldsThePoint();
    TestASpreadCampHoldsThePoint();
    TestALoneUnlistedUnitHoldsALandingButNotTheGateRead();
    TestAFlickeringPatrolPausesAtTheCap();
    TestALongWalkAfterTheClearanceIsNotCapped();
    TestAFightBetweenClearanceAndLaunchForcesAFreshRead();
    TestAFailedRereadTakesTheClearanceAway();
    TestEveryReplayPointIsReadBeforeItsWalk();
    TestTheReadAroundThePointSeesPacksFarFromTheLead();
    TestTheLaunchPointIsReadAfterTheLanding();
    TestTheReplayReadsTheLandingThenTheLaunch();
    TestTheLandingIsReadOnceTheLaunchIsProved();
    TestAHeldLandingPausesBeforeTheLaunchIsRead();
    TestTheReplayReadsTheLandingFirstAndPausesOnIt();
    TestAnUnreadLaunchPassesThenTheLandingPauses();
    TestAnUnreadLandingPassesThenTheLaunchPauses();
    TestTwoYardsFromTheExactLaunchIsStillRead();
    TestTheLandingIsReadAgainAfterTheLaunchProof();
    TestTheOtherTeamsTargetIsNoRefusal();
    TestTheRegroupRefusalResumePausesAfterTheRecheck();
    TestAnUnreadReplayPointKeepsTheGateForTheNextOne();
    TestTwoUnreadPointsEachPassOnce();
    TestTheSpeedLeashKeepsTheGateArmed();
    std::cout << "resume live gate (#1013): ok\n";
    return 0;
}
