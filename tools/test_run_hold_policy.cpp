// Standalone regression test for #846: the run's own holds never root a bot in a fight.
//
// Build and run:
//   g++ -std=c++17 -Wall -Wextra tools/test_run_hold_policy.cpp -o /tmp/test_run_hold_policy
//   /tmp/test_run_hold_policy

#include "../forever/src/host/run/TbRunHoldPure.h"

#include <cstdio>
#include <cstdlib>

using TortoiseBots::run::HoldFate;
using TortoiseBots::run::HoldFateNote;
using TortoiseBots::run::RunHoldFate;
using TortoiseBots::run::RunHoldLifted;
using TortoiseBots::run::RunHoldLiftedInFight;
using TortoiseBots::run::RunHoldRestoresDefault;
using TortoiseBots::run::RunHoldRetreatExcluded;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

int main()
{
    // The run's hold lifts the moment the bot fights a mob on a party member.
    CHECK(RunHoldLifted(true, true, true));

    // A stay the PLAYER gave the bot is not a run hold: a fight never lifts it.
    CHECK(!RunHoldLifted(false, true, true));

    // Out of the fight the run's hold stands (the lead's stand between pulls).
    CHECK(!RunHoldLifted(true, false, true));

    // A fight with no mob on a party member is not the case the hold steps
    // aside for (a duel on the bot alone, an evading mob).
    CHECK(!RunHoldLifted(true, true, false));

    // #1016: a hold the run keeps in the fight (the tank held on a stand-pull row's stand) is not lifted; the rest of the rule is the same.
    CHECK(!RunHoldLiftedInFight(true, true, true, true));
    CHECK(RunHoldLiftedInFight(true, true, true, false));
    CHECK(!RunHoldLiftedInFight(true, false, true, false));
    CHECK(!RunHoldLiftedInFight(false, true, true, false));
    // A fight-back member retreat still owing the fight point keeps its combat `stay` through the lift as well.
    CHECK(!RunHoldLiftedInFight(true, true, true, false, true));
    CHECK(RunHoldLiftedInFight(true, true, true, false, false));
    CHECK(!RunHoldLiftedInFight(true, false, true, false, true));

    // The lift never puts the default movement back while a run is still going: `follow` lives in the reaction engine,
    // which runs in a fight, and would walk the lead to its commander mid-pull.
    CHECK(!RunHoldRestoresDefault(true, true));
    // A run that has ended (its final stay, a stop) hands the bot back to the default once the fight is over.
    CHECK(RunHoldRestoresDefault(false, true));
    // Out of a fight the default is safe.
    CHECK(RunHoldRestoresDefault(true, false));

    // A lifted hold goes back only while the same run is still running on the step that placed it.
    CHECK(RunHoldFate(true, 7, 7, true, 3, 3) == HoldFate::PutBack);
    // A step that moved on drops it: the order names a point the run has left.
    CHECK(RunHoldFate(true, 7, 7, true, 3, 4) == HoldFate::StepMoved);
    // An ended run has nothing to put the hold back for; the party release owns the bots again.
    CHECK(RunHoldFate(false, 7, 7, true, 3, 3) == HoldFate::NoRun);
    // A restarted run is a new record, even at the same step number.
    CHECK(RunHoldFate(true, 7, 8, true, 3, 3) == HoldFate::Restarted);
    // A pause or a stop cancels the run's work; its hold is not revived behind its back.
    CHECK(RunHoldFate(true, 7, 7, false, 3, 3) == HoldFate::NotRunning);
    // The reasons rank: a missing run outranks a restart and a moved step, a restart outranks a pause.
    CHECK(RunHoldFate(false, 7, 8, false, 3, 4) == HoldFate::NoRun);
    CHECK(RunHoldFate(true, 7, 8, false, 3, 4) == HoldFate::Restarted);
    CHECK(RunHoldFate(true, 7, 7, false, 3, 4) == HoldFate::NotRunning);
    // Every answer has a note for the log.
    CHECK(HoldFateNote(HoldFate::PutBack) != nullptr);
    CHECK(HoldFateNote(HoldFate::NoRun) != nullptr);
    CHECK(HoldFateNote(HoldFate::Restarted) != nullptr);
    CHECK(HoldFateNote(HoldFate::NotRunning) != nullptr);
    CHECK(HoldFateNote(HoldFate::StepMoved) != nullptr);
    CHECK(HoldFateNote(HoldFate::TakenOver) != nullptr);

    // Completed fight-back member retreats are excluded from generic combat-end hold restoration even on the same step.
    CHECK(RunHoldRetreatExcluded(true, 1));
    CHECK(RunHoldRetreatExcluded(true, 0));
    CHECK(RunHoldRetreatExcluded(false, 1));
    CHECK(!RunHoldRetreatExcluded(false, 0));

    std::printf("ok: %d checks\n", checks);
    return 0;
}
