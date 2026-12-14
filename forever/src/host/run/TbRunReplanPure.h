// `.tb run replan`: may this run's plan rows be swapped under it and the run started again? Plain data in, a verdict out (no core type), so
// forever/tools/test_run_replan_check.cpp runs it without a server.
//
// The swap is the `.tb plan reload` reload (all or nothing), and the restart is the `start ... from step N` path, which never teleports: a party
// that does not stand at step N is refused `too-far` by the start's own preflight. Four states refuse the command before anything is stopped or
// swapped, in this order (the first one explains the refusal):
//
//   no-run      the leader has no run record at all.
//   player-led  a player-led run follows its player and has no placed start to restart from.
//   in-combat   a fight is going on, or the run's stopped record still owes its party release for a fight: stopping now would defer the release,
//               and the start that follows removes the record and pays that release in the middle of the fight.
//   plan-shared another live run (a different leader) holds a plan of the same name, so its plan rows would change under it.
//
// A live run of another plan is no refusal by itself: its plan rows stay its own, so only the swap can reach it, and the swap is refused unless the
// staged unit rows are the installed ones (ReloadPlansNow's keepUnitsFor: one unit table serves every run's packs and wait guards).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace TortoiseBots
{
namespace run
{
namespace replanpolicy
{
// A plan step by its identity, (leg, seq): the restart after a reload matches this, never the index (an inserted row moves every index after it).
struct StepKey
{
    std::uint8_t leg = 0;
    std::uint16_t seq = 0;
};

// The default restart (no `from`): the run stood on `at` in a list of `oldSize`. The list's shape must be unchanged and the row must still be
// there; otherwise the old index would start the run at another step, so the restart is refused instead of reported as a success.
struct RestartStep
{
    char const* code = "";      // "" = restart at index; else step-moved
    std::size_t index = 0;
};

inline RestartStep DefaultRestartStep(std::vector<StepKey> const& steps, std::size_t oldSize, StepKey at)
{
    if (steps.size() != oldSize)
        return RestartStep{ "step-moved" };
    for (std::size_t i = 0; i < steps.size(); ++i)
        if (steps[i].leg == at.leg && steps[i].seq == at.seq)
            return RestartStep{ "", i };
    return RestartStep{ "step-moved" };
}
// What the decision reads of the run and of the run table (the caller gathers it: the record, the party's fight, the other runs).
struct Obs
{
    bool haveRun = false;       // the leader has a run record
    bool playerLed = false;     // IsPlayerLed(rec): a player leads and walks
    bool inCombat = false;      // PartyInCombat(rec), rec.releasePending, or a fight of the leader's group as it stands (a stopped run's released followers)
    bool planShared = false;    // another NOT ended run, of another leader, has a plan of the same name
};

struct Verdict
{
    char const* code = "";      // "" = may replan; else no-run | player-led | in-combat | plan-shared
};

inline Verdict DecideReplan(Obs const& obs)
{
    if (!obs.haveRun)
        return Verdict{ "no-run" };
    if (obs.playerLed)
        return Verdict{ "player-led" };
    if (obs.inCombat)
        return Verdict{ "in-combat" };
    if (obs.planShared)
        return Verdict{ "plan-shared" };
    return Verdict{};
}
} // namespace replanpolicy
} // namespace run
} // namespace TortoiseBots
