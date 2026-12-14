#pragma once

#include "DungeonPlanReloadPolicy.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ai
{
    // The current plan table, filled by LoadDungeonPlans() and read-only afterwards. A `.bot run reloadplans` replaces it
    // with a new sealed table (ReloadDungeonPlans): a reference or plan pointer taken from it is good for the world tick
    // it was taken in, except a run's plan pointer, which the reload keeps alive (DungeonPlanReloadPolicy.h).
    DungeonPlanTable& GetDungeonPlans();

    // The current table as a snapshot, for a reader that may run on a map thread while a `.bot run reloadplans` commits: the
    // pointer owns the table, so the reload cannot free it under the reader. Take it once per read or tick, use it, drop it; keep
    // no reference or raw pointer into the table past it. (GetDungeonPlans() is the world-thread view.)
    std::shared_ptr<DungeonPlanTable const> DungeonPlanSnapshot();

    // Reads `ai_dungeon_plan`, `ai_dungeon_leg`, `ai_dungeon_step` and `ai_dungeon_boss` once at
    // startup (one pass over each) and seals the table. A second call does nothing.
    void LoadDungeonPlans();

    // TBF #1032: the swim mode for `mapId` (ai::PublishedSwimModeOn): AiPlayerbot.DungeonRunSwim, or the map has a plan row flagged
    // as deep water (sticky until a restart: a plan reload that drops the last flag leaves a live run's mode on). Cheap (one atomic
    // handle load and one small lookup) and safe on a map thread: it never reads the plan table, so a reload cannot race it.
    bool DungeonRunSwimOn(std::uint32_t mapId);

    struct PlanReloadReport
    {
        PlanReloadOutcome outcome;
        std::string summary;       // the boot line of the NEW rows (PlanLoadSummary), also when refused
        std::uint32_t tacticRows = 0;
    };

    // `.bot run reloadplans`, world thread only: reads the four plan tables and `ai_boss_tactic` again through the
    // startup loaders into new tables and swaps both in when every row passes (CommitPlanReload). `inUse`: every run's
    // plan pointer (their table is kept alive). The caller rebuilds the boss spawn cache after a swap.
    //
    // `host` (ForeverCore's `.tb plan reload`, null on the Turtle core): a host table that must change with the plan
    // tables. `prepare` runs once the new plan table is read and sealed: it reads and validates the host's rows against it
    // into the host's own temporaries and returns the rows read (the revision check compares them with the table's row
    // count) and why they may not be installed ("" = fine); `install` moves them in once, only when every check passed.
    // The table's revision (`table`, `columns`) is read before and after like the six tables'. A refusal of any kind
    // leaves plans, tactics and the host's table untouched.
    struct PlanReloadHost
    {
        std::string table;      // "" = no host table this time
        std::string columns;    // the host's SELECT list ("`a`, `b`"), for the revision
        std::function<std::string(DungeonPlanTable const& next, std::uint64_t& rowsRead)> prepare;
        std::function<void()> install;
    };
    PlanReloadReport ReloadDungeonPlans(std::vector<DungeonPlan const*> const& inUse, PlanReloadHost const* host = nullptr);
}
