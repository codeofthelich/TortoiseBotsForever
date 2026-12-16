// TBF #546: the dungeon plans' load check against this world.
//
// A plan is data shipped with the module, and a row that names something this server does not have (a map, a creature, an
// object, an item, an area trigger, or a unit row whose spawn is not where it says) makes a run pause in the middle of an
// instance instead of at load. `CheckPlanData` is the rule, pure so a test can drive it; `DungeonPlanMgr.cpp` feeds it the
// core's stores and refuses the whole plan with one line when it answers non-empty. The check runs on the world thread at
// startup and on `.bot run reloadplans` before the new table is sealed, so a partial data set fails at load.
//
// A unit row of a creature this map summons (no spawn row, e.g. a script's adds) is not refused: only a row whose entry
// does have spawns on the map but none within `kPlanUnitSpawnYd` of where the row puts it is.
#pragma once

#include "DungeonPlanPolicy.h"

#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace ai
{
    // How far a `ai_dungeon_step_unit` row may stand from the nearest spawn of its entry and still be the same creature
    // (the `.tb plan check` match distance, TbPlanMatch.h `kNearYd`).
    constexpr float kPlanUnitSpawnYd = 15.0f;

    // One `ai_dungeon_step_unit` row, as the check needs it.
    struct PlanUnitRow
    {
        std::uint8_t leg = 0;
        std::uint16_t seq = 0;
        std::uint32_t entry = 0;
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    // What this world has, asked by the check: the core's stores in the loader, a table in the test.
    struct PlanDataSupports
    {
        std::function<bool(std::uint32_t)> hasMap;
        std::function<bool(std::uint32_t)> hasCreature;
        std::function<bool(std::uint32_t)> hasGameObject;
        std::function<bool(std::uint32_t)> hasItem;
        std::function<bool(std::uint32_t)> hasAreaTrigger;
        // Whether the map has a spawn of the entry at all (a summoned creature has none).
        std::function<bool(std::uint32_t, std::uint32_t)> hasSpawnOnMap;
        // Whether a spawn of the entry stands within kPlanUnitSpawnYd of the point on the map.
        std::function<bool(std::uint32_t, std::uint32_t, float, float, float)> hasSpawnNear;
    };

    inline std::string PlanCheckPoint(const PlanStep& step, std::string const& what)
    {
        return what + " at leg " + std::to_string(static_cast<unsigned>(step.leg)) + " seq " +
            std::to_string(static_cast<unsigned>(step.seq));
    }

    inline bool PlanPointFinite(float x, float y, float z)
    {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
    }

    // "" when the plan can run against this world, else the first thing this world does not have, in one line after the
    // plan's name ("the loader prints: ai_dungeon_plan: plan '<name>' refused: <reason>").
    inline std::string CheckPlanData(const DungeonPlan& plan, const std::vector<PlanUnitRow>& units,
        const PlanDataSupports& world)
    {
        if (!world.hasMap(plan.map))
            return "map " + std::to_string(plan.map) + " does not exist";
        if (plan.steps.empty())
            return "no step rows";
        if (plan.steps.front().leg != 0 || plan.steps.front().seq != 0)
            return "the first step is not leg 0 seq 0";

        for (const PlanStep& step : plan.steps)
        {
            if (!PlanPointFinite(step.x, step.y, step.z))
                return PlanCheckPoint(step, "a non-finite point");
            if (step.leg >= 64)
                return PlanCheckPoint(step, "a leg number at or above 64");
            for (std::uint32_t entry : step.entries)
            {
                if (!entry)
                    continue;
                if (step.openProof)
                {
                    // The proof of an open_proof: a creature with flag 2048, else a game object.
                    bool const ok = (step.flags & 2048) ? world.hasCreature(entry) : world.hasGameObject(entry);
                    if (!ok)
                        return PlanCheckPoint(step, ((step.flags & 2048) ? "proof creature " : "proof object ") +
                            std::to_string(entry) + " does not exist");
                }
                else if (!world.hasCreature(entry))
                    return PlanCheckPoint(step, "creature " + std::to_string(entry) + " does not exist");
            }
            switch (step.kind)
            {
                case PlanStepKind::Pull:
                    break; // the entries are creature entries, checked above; `item` is the bodies ceiling, not an item
                case PlanStepKind::Boss:
                    if (!step.entry || !world.hasCreature(step.entry))
                        return PlanCheckPoint(step, "creature " + std::to_string(step.entry) + " does not exist");
                    break;
                case PlanStepKind::Gossip:
                    if (!step.entry || !world.hasCreature(step.entry))
                        return PlanCheckPoint(step, "creature " + std::to_string(step.entry) + " does not exist");
                    if (step.door && !world.hasGameObject(step.door))
                        return PlanCheckPoint(step, "door game object " + std::to_string(step.door) + " does not exist");
                    break;
                case PlanStepKind::Quest:
                    if (!step.entry || !world.hasCreature(step.entry))
                        return PlanCheckPoint(step, "quest giver " + std::to_string(step.entry) + " does not exist");
                    if (step.door && !world.hasGameObject(step.door))
                        return PlanCheckPoint(step, "door game object " + std::to_string(step.door) + " does not exist");
                    if (step.vendor && !world.hasCreature(step.vendor))
                        return PlanCheckPoint(step, "vendor " + std::to_string(step.vendor) + " does not exist");
                    if (step.vendorItem && !world.hasItem(step.vendorItem))
                        return PlanCheckPoint(step, "vendor item " + std::to_string(step.vendorItem) + " does not exist");
                    break;
                case PlanStepKind::Open:
                    if (!step.entry || !world.hasGameObject(step.entry))
                        return PlanCheckPoint(step, "game object " + std::to_string(step.entry) + " does not exist");
                    if (step.item && !world.hasItem(step.item))
                        return PlanCheckPoint(step, "key item " + std::to_string(step.item) + " does not exist");
                    if (step.param && !world.hasItem(step.param))
                        return PlanCheckPoint(step, "second item " + std::to_string(step.param) + " does not exist");
                    break;
                case PlanStepKind::UseOn:
                    if (!step.entry || !world.hasGameObject(step.entry))
                        return PlanCheckPoint(step, "game object " + std::to_string(step.entry) + " does not exist");
                    if (step.item && !world.hasItem(step.item))
                        return PlanCheckPoint(step, "item " + std::to_string(step.item) + " does not exist");
                    break;
                case PlanStepKind::Hold:
                    if ((step.flags & kPlanFlagDoneAttackable) && !world.hasCreature(step.entry))
                        return PlanCheckPoint(step, "event target " + std::to_string(step.entry) + " does not exist");
                    break;
                case PlanStepKind::Portal:
                    if (step.flags & (kPlanFlagLandingOnly | kPlanFlagPartyBring))
                        break;
                    [[fallthrough]];
                case PlanStepKind::WaitObject:
                case PlanStepKind::Ritual:
                    if (!step.entry || !world.hasGameObject(step.entry))
                        return PlanCheckPoint(step, "game object " + std::to_string(step.entry) + " does not exist");
                    break;
                case PlanStepKind::Loot:
                    if (!step.entry || (!world.hasCreature(step.entry) && !world.hasGameObject(step.entry)))
                        return PlanCheckPoint(step, "loot object " + std::to_string(step.entry) + " does not exist");
                    if (step.item && !world.hasItem(step.item))
                        return PlanCheckPoint(step, "looted item " + std::to_string(step.item) + " does not exist");
                    break;
                case PlanStepKind::UseItem:
                    if (!step.entry || !world.hasItem(step.entry))
                        return PlanCheckPoint(step, "item " + std::to_string(step.entry) + " does not exist");
                    if (step.item && !world.hasItem(step.item))
                        return PlanCheckPoint(step, "made item " + std::to_string(step.item) + " does not exist");
                    if (step.param && !world.hasItem(step.param))
                        return PlanCheckPoint(step, "second item " + std::to_string(step.param) + " does not exist");
                    break;
                case PlanStepKind::Move:
                case PlanStepKind::MoveDirect:
                    if (step.entry && !world.hasAreaTrigger(step.entry))
                        return PlanCheckPoint(step, "area trigger " + std::to_string(step.entry) + " does not exist");
                    break;
                default:
                    break; // move_hop_exact, wait_clear, rest: no world id to look up
            }
        }

        // The unit rows (ai_dungeon_step_unit): each on a step, its entry in this world, and where that entry spawns on
        // the plan's map unless the map summons it.
        for (const PlanUnitRow& unit : units)
        {
            bool onStep = false;
            for (const PlanStep& step : plan.steps)
                if (step.leg == unit.leg && step.seq == unit.seq)
                {
                    onStep = true;
                    break;
                }
            if (!onStep)
                return "unit row for leg " + std::to_string(static_cast<unsigned>(unit.leg)) + " seq " +
                    std::to_string(static_cast<unsigned>(unit.seq)) + " has no step";
            if (!world.hasCreature(unit.entry))
                return "unit entry " + std::to_string(unit.entry) + " does not exist";
            if (world.hasSpawnOnMap(plan.map, unit.entry) &&
                !world.hasSpawnNear(plan.map, unit.entry, unit.x, unit.y, unit.z))
                return "unit entry " + std::to_string(unit.entry) + " (leg " +
                    std::to_string(static_cast<unsigned>(unit.leg)) + " seq " +
                    std::to_string(static_cast<unsigned>(unit.seq)) + ") stands at no spawn on map " +
                    std::to_string(plan.map) + " within " + std::to_string(static_cast<int>(kPlanUnitSpawnYd)) + " yd";
        }
        return std::string();
    }
}
