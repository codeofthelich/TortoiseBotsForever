// Standalone check of `.tb run replan`'s verdict (forever/src/host/run/TbRunReplanPure.h): a run may swap its plan rows and restart only when it exists,
// is bot-led, is out of a fight (and owes no party release), and no other live run holds a plan of the same name; the first failing state is the code.
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_run_replan_check.cpp -o /tmp/test_run_replan_check && /tmp/test_run_replan_check
#include "forever/src/host/run/TbRunReplanPure.h"

#include <cstdio>
#include <cstring>

namespace rp = TortoiseBots::run::replanpolicy;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static rp::Obs Ready()
{
    rp::Obs o;
    o.haveRun = true;
    return o;
}

static void TestARunOutOfAFightMayReplan()
{
    rp::Verdict const v = rp::DecideReplan(Ready());
    CHECK(v.code[0] == '\0');
}

static void TestNoRun()
{
    CHECK(std::strcmp(rp::DecideReplan(rp::Obs()).code, "no-run") == 0);
}

static void TestPlayerLedRunIsRefused()
{
    rp::Obs o = Ready();
    o.playerLed = true;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "player-led") == 0);
}

static void TestAFightRefusesIt()
{
    rp::Obs o = Ready();
    o.inCombat = true;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "in-combat") == 0);
}

static void TestAPlanAnotherRunHoldsIsRefused()
{
    rp::Obs o = Ready();
    o.planShared = true;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "plan-shared") == 0);
}

// The order is the refusal the operator reads: a player-led run is named as such even in a fight, and a fight before the shared plan.
static void TestTheFirstFailingStateIsTheCode()
{
    rp::Obs o = Ready();
    o.playerLed = true;
    o.inCombat = true;
    o.planShared = true;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "player-led") == 0);
    o.playerLed = false;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "in-combat") == 0);
    o.inCombat = false;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "plan-shared") == 0);
    o.planShared = false;
    CHECK(rp::DecideReplan(o).code[0] == '\0');
}

// No record at all wins over every other flag: there is nothing to stop, swap or restart.
static void TestNoRunWinsOverEveryFlag()
{
    rp::Obs o;
    o.playerLed = true;
    o.inCombat = true;
    o.planShared = true;
    CHECK(std::strcmp(rp::DecideReplan(o).code, "no-run") == 0);
}

// The default restart after a reload: the same row (leg, seq) at an unchanged list size. A row inserted before the current step moves every index
// after it, so the old index would start the run elsewhere: the default is refused, and an explicit `from step` is the way to restart (the command
// asks this only when no `from` was typed, so a typed step always restarts where it says).
static void TestARowInsertedBeforeTheCurrentStepRefusesTheDefault()
{
    std::vector<rp::StepKey> const before = { { 0, 10 }, { 0, 11 }, { 0, 12 } };
    rp::RestartStep const same = rp::DefaultRestartStep(before, before.size(), before[1]);
    CHECK(same.code[0] == '\0' && same.index == 1);
    std::vector<rp::StepKey> const inserted = { { 0, 10 }, { 0, 99 }, { 0, 11 }, { 0, 12 } };
    CHECK(std::strcmp(rp::DefaultRestartStep(inserted, before.size(), before[1]).code, "step-moved") == 0);
    // A row replaced at the same size moves the key too: the same refusal, not a restart at the replaced index.
    std::vector<rp::StepKey> const replaced = { { 0, 10 }, { 0, 12 }, { 0, 13 } };
    CHECK(std::strcmp(rp::DefaultRestartStep(replaced, before.size(), before[1]).code, "step-moved") == 0);
}

int main()
{
    TestARunOutOfAFightMayReplan();
    TestNoRun();
    TestPlayerLedRunIsRefused();
    TestAFightRefusesIt();
    TestAPlanAnotherRunHoldsIsRefused();
    TestTheFirstFailingStateIsTheCode();
    TestNoRunWinsOverEveryFlag();
    TestARowInsertedBeforeTheCurrentStepRefusesTheDefault();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
