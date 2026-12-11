// Standalone tests for the run leader's controls (issue #545): the `until` clause's parse and resolve, the status label it prints,
// the `skip` policy (bot-led and player-led), and the rescue switches' fact wiring (TbRunFactsPure.h ApplyConfig).
//
//   g++ -std=c++17 -Wall -Wextra -I. tools/test_run_leader_controls.cpp -o /tmp/test_run_leader_controls

#include "forever/src/host/run/TbRunFactsPure.h"
#include "runtime/PlayerLedPolicy.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace TortoiseBots;
using namespace TortoiseBots::DungeonRun;
namespace PL = TortoiseBots::PlayerLed;
namespace fx = TortoiseBots::run::facts;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static ai::PlanStep Step(ai::PlanStepKind kind, std::uint8_t leg, float x, std::uint32_t entry = 0)
{
    ai::PlanStep s;
    s.leg = leg;
    s.kind = kind;
    s.x = x;
    s.entry = entry;
    ai::NormalizePlanStep(s);
    return s;
}

static ai::DungeonPlan MakePlan()
{
    ai::DungeonPlan plan;
    plan.name = "control_plan";
    plan.map = 389;
    plan.legs = { ai::PlanLeg{1, "gate"}, ai::PlanLeg{2, "altar"} };
    plan.steps = {
        Step(ai::PlanStepKind::Move, 1, 0.0f),
        Step(ai::PlanStepKind::Pull, 1, 40.0f, 4851),
        Step(ai::PlanStepKind::Boss, 1, 80.0f, 100),
        Step(ai::PlanStepKind::Move, 2, 120.0f),
        Step(ai::PlanStepKind::Boss, 2, 160.0f, 200),
    };
    return plan;
}

static void TestUntilParse()
{
    UntilArgs const boss = TakeUntil("control_plan until boss");
    CHECK(boss.given && boss.ok && boss.kind == UntilKind::Boss);
    CHECK(boss.text == "until boss");
    CHECK(boss.rest == "control_plan");
    UntilArgs const leg = TakeUntil("control_plan from step 2 until leg altar");
    CHECK(leg.given && leg.ok && leg.kind == UntilKind::Leg && leg.value == "altar");
    CHECK(leg.text == "until leg altar");
    CHECK(leg.rest == "control_plan from step 2");
    UntilArgs const num = TakeUntil("until step 4 control_plan");
    CHECK(num.given && num.ok && num.kind == UntilKind::Step && num.value == "4");
    CHECK(num.rest == "control_plan");
    // A second clause, a missing value, a bare number: refused, and the words are untouched enough to answer usage.
    CHECK(!TakeUntil("p until boss until boss").ok);
    CHECK(!TakeUntil("p until").ok);
    CHECK(!TakeUntil("p until 3").ok);
    CHECK(!TakeUntil("p until step x").ok);
    // No clause: the words pass through.
    UntilArgs const none = TakeUntil("control_plan from step 2");
    CHECK(!none.given && none.ok && none.rest == "control_plan from step 2");
}

static void TestUntilResolve()
{
    ai::DungeonPlan const plan = MakePlan();
    auto const isBoss = [](std::uint32_t entry) { return entry == 100 || entry == 200; };
    std::size_t stop = 0;
    CHECK(ResolveUntilStep(plan, UntilKind::Boss, "", 0, isBoss, stop) == UntilResult::Ok && stop == 2);
    // From the second leg the first boss is behind the start: the next one is the stop.
    CHECK(ResolveUntilStep(plan, UntilKind::Boss, "", 3, isBoss, stop) == UntilResult::Ok && stop == 4);
    CHECK(ResolveUntilStep(plan, UntilKind::Step, "4", 0, isBoss, stop) == UntilResult::Ok && stop == 3);
    CHECK(ResolveUntilStep(plan, UntilKind::Leg, "altar", 0, isBoss, stop) == UntilResult::Ok && stop == 3);
    CHECK(ResolveUntilStep(plan, UntilKind::Leg, "2", 0, isBoss, stop) == UntilResult::Ok && stop == 3);
    // Refusals: a stop at or before the start, a leg that does not exist, a step out of range, no boss left.
    CHECK(ResolveUntilStep(plan, UntilKind::Step, "1", 0, isBoss, stop) == UntilResult::AtStart);
    CHECK(ResolveUntilStep(plan, UntilKind::Leg, "nope", 0, isBoss, stop) == UntilResult::NoSuchLeg);
    CHECK(ResolveUntilStep(plan, UntilKind::Step, "9", 0, isBoss, stop) == UntilResult::NoSuchStep);
    CHECK(ResolveUntilStep(plan, UntilKind::Boss, "", 5, isBoss, stop) == UntilResult::NoBoss);
    // The status label: "until ... (step N)" while the stop has not come, empty once it has.
    Run run = Start(&plan, 0);
    run.untilText = "until boss";
    run.untilStep = 2;
    CHECK(UntilLabel(run) == "until boss (step 3)");
    run.untilHit = true;
    CHECK(UntilLabel(run).empty());
}

static void TestSkip()
{
    ai::DungeonPlan const plan = MakePlan();
    Run run = Start(&plan, 1);           // the pull step
    CHECK(Skip(run));
    CHECK(run.step == 2);
    CHECK(run.notCleared.count(1) == 1); // a skipped pull is not cleared
    CHECK(run.state == State::Running);
    run.state = State::Done;
    CHECK(!Skip(run));
}

static void TestPlayerLedSkipNearest()
{
    ai::DungeonPlan plan;
    plan.steps = { Step(ai::PlanStepKind::Move, 1, 0.0f), Step(ai::PlanStepKind::Pull, 1, 40.0f, 4851),
        Step(ai::PlanStepKind::Move, 1, 80.0f), Step(ai::PlanStepKind::Pull, 1, 120.0f, 4852) };
    Run run = Start(&plan, 0);
    PL::State pl;
    pl.on = true;
    PL::Anchor near;
    near.read = true;
    near.x = 118.0f;
    CHECK(PL::SkipNearest(run, pl, near));
    CHECK(pl.done.count(3) == 1);        // the pull nearest the player, not the first open one
    CHECK(run.notCleared.count(3) == 1);
    // With a step picked the tick's own skip is used instead: no nearest pick.
    pl.picked = 1;
    CHECK(!PL::SkipNearest(run, pl, near));
}

static void TestRescueFactsWiring()
{
    // The shipped defaults: only the walk-back rescue is on.
    Facts d;
    fx::ApplyConfig(d, fx::Config());
    CHECK(d.stragglerPull == false);
    CHECK(d.respawnNest == false);
    CHECK(d.pullStand == false && d.standClearance == false && d.standDiscipline == false);
    CHECK(d.walkBackRescue == true);
    CHECK(d.resumeLiveGate == true); // #1013: a safety fix, on by default
    CHECK(d.joinerCeiling == 0 && !d.aggroWalkRing);
    // Each switch reaches the fact the policy reads; the aggro estimate gates its ceiling and ring.
    fx::Config c;
    c.stragglerPull = true;
    c.respawnNest = true;
    c.pullStand = true;
    c.standClearance = true;
    c.standDiscipline = true;
    c.walkBackRescue = false;
    c.resumeLiveGate = false;
    c.aggroEstimate = true;
    c.aggroCeiling = 9;
    c.aggroWalkRing = true;
    Facts f;
    fx::ApplyConfig(f, c);
    CHECK(f.stragglerPull == true);
    CHECK(f.respawnNest == true);
    CHECK(f.pullStand == true);
    CHECK(f.standClearance == true);
    CHECK(f.standDiscipline == true);
    CHECK(f.walkBackRescue == false);
    CHECK(f.resumeLiveGate == false);
    CHECK(f.joinerCeiling == 9);
    CHECK(f.aggroWalkRing == true);
    // The estimate off: its ceiling and ring stay off even when set.
    fx::Config off = c;
    off.aggroEstimate = false;
    Facts g;
    fx::ApplyConfig(g, off);
    CHECK(g.joinerCeiling == 0 && !g.aggroWalkRing);
}

// AiPlayerbot.DungeonRunLosPull (#957): off by default, and the key reaches the fact the line-of-sight pull reads.
static void TestLosPullFactsWiring()
{
    Facts d;
    fx::ApplyConfig(d, fx::Config());
    CHECK(fx::Config().losPull == false && d.losPull == false);
    fx::Config c;
    c.losPull = true;
    Facts f;
    fx::ApplyConfig(f, c);
    CHECK(f.losPull == true);
    // The engaged read's victim bot reaches the unit fact (the sight pull ties a hit it cannot see to that bot's health).
    fx::EngagedObs e;
    e.victimBot = "Healer";
    CHECK(fx::EngagedFact(e).victimBot == "Healer");
    CHECK(fx::EngagedFact(fx::EngagedObs()).victimBot.empty());
}

int main()
{
    TestLosPullFactsWiring();
    TestUntilParse();
    TestUntilResolve();
    TestSkip();
    TestPlayerLedSkipNearest();
    TestRescueFactsWiring();
    std::printf("test_run_leader_controls: %d checks OK\n", checks);
    return 0;
}
