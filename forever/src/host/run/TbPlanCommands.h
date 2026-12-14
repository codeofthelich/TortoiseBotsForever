// Slice 5, host package H5: `.tb plan` (forever/docs/TB-COMMANDS.md section 9; spec FOREVER-RUN-S5S6-SPEC.md section 4.4).
//
//   .tb plan list [#token]
//   .tb plan <plan> info [#token]
//   .tb plan <plan> check <character> [#token]     (the character, a host bot or the sender's own, stands on the plan's map)
//   .tb plan reload [#token]
//
// All replies are grammar version 2 through the one encoder (TbH3.h), markers `plan-begin` / `plan-end` (addendum A2: named after the command; the verb is
// the end line's `verb=`). Core headers and the policy headers only: compiled with and without TORTOISEBOTS_SLICE1 (the default build answers
// `error code=engine-not-built`, as the slice-3 and slice-4 stubs do). Every handler runs on the world thread.
#pragma once

#include "ChatCommand.h"

#include <cstdint>
#include <string>

class ChatHandler;

namespace TortoiseBots
{
namespace run
{
bool HandlePlan(ChatHandler* handler, Trinity::ChatCommands::Tail args);

// The plan swap `.tb plan reload` performs, shared with `.tb run replan` so both verbs read and check the rows the one way: the unit-table host is
// filled and the tables are read and swapped only when every row passes. `swapped` false leaves every table as it was and `why` says why; `changes`
// counts the loader's change rows (0 when refused).
//
// `keepUnitsFor`: the leader of another live run that must keep reading the unit rows it reads now. The unit table is one table for every run (a run's
// pack matches and its wait_clear guard spawns both come from it), so a reload whose staged rows differ at all is refused, and `why` names that run.
// Empty: no check (`.tb plan reload`, an operator swapping rows for the whole server).
struct PlanSwap
{
    bool swapped = false;
    std::string why;
    uint32_t changes = 0;
};
PlanSwap ReloadPlansNow(std::string const& keepUnitsFor = std::string());
}
}
