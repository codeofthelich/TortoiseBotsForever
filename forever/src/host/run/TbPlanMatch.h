// Slice 5 (host package H5, review fixes N5): the pure part of `.tb plan check` and of the step unit load: no core type, only the standard library and the
// plan table's own header, so tools/test_forever_plan_match.cpp compiles it on its own.
//
//  * StageUnitRows: validates the rows of `ai_dungeon_step_unit` against a plan table into TEMPORARIES (the reload installs them only with the plan tables).
//  * MatchPlanUnits: finds every unit row among the creature spawns of an entry (one-to-one; non-patrol rows first, then patrol rows).
//  * PlanCheckCache: the checks by value (shared_ptr) so a holder (S6 reads a check across ticks) keeps its result through a reload or an eviction.
#pragma once

#include "../../../../ai/playerbot/DungeonPlanPolicy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace TortoiseBots
{
namespace run
{
// One row of `ai_dungeon_step_unit`: the member number `idx` of the step (plan, leg, seq); role = pack | boss | first (boss.first) | patrol.
struct StepUnit
{
    std::uint8_t leg = 0;
    std::uint16_t seq = 0;
    std::uint8_t idx = 0;
    std::uint32_t entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::string role;
};

// Two reads of one plan's rows hand over the same packs: same count, and every row the same, in the (leg, seq, idx) order the store keeps. A reload
// that changes nothing installs exactly these, so `.tb run replan` can refuse a swap that would change what another live run reads.
inline bool SameUnitRows(std::vector<StepUnit> const& a, std::vector<StepUnit> const& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        StepUnit const& x = a[i];
        StepUnit const& y = b[i];
        if (x.leg != y.leg || x.seq != y.seq || x.idx != y.idx || x.entry != y.entry || x.role != y.role || x.x != y.x || x.y != y.y || x.z != y.z)
            return false;
    }
    return true;
}

// What the last load of the unit rows saw.
struct StepUnitLoad
{
    bool read = false;          // false: nothing was read (the plan table was not loaded, or the table is missing): every count below is then unknown, not zero
    bool tableMissing = false;  // the table or a column the module reads does not exist in the world database
    std::uint32_t rows = 0;     // rows the query handed over
    std::uint32_t kept = 0;
    std::uint32_t refused = 0;  // unknown plan, step missing from the plan, a bad role, a zero entry or a non-finite position
};

// A row as the query hands it over, before any check.
struct RawUnitRow
{
    std::string plan;
    std::uint32_t leg = 0, seq = 0, idx = 0, entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    std::string role;
};

// The rows of every plan, validated, and what the validation saw; nothing here is installed.
struct StagedUnits
{
    std::unordered_map<std::string, std::vector<StepUnit>> store;   // (leg, seq, idx) order
    StepUnitLoad load;
    std::vector<std::string> refusals;                              // the first ten, for the log and the reload's `why`
};

constexpr std::uint32_t kMaxLoggedRefusals = 10;

inline bool UnitRoleKnown(std::string const& role)
{
    return role == "pack" || role == "boss" || role == "first" || role == "patrol";
}

inline bool PlanHasStep(ai::DungeonPlan const& plan, std::uint8_t leg, std::uint16_t seq)
{
    for (ai::PlanStep const& step : plan.steps)
        if (step.leg == leg && step.seq == seq)
            return true;
    return false;
}

// Every row is checked against `plans` (a sealed table): its plan and step must exist, the role must be known, the entry non-zero, the position finite
// and the numbers in range of their columns. Refused rows are counted (`load.refused`) and the first ten named; the others are kept. `load.read` is set.
inline void StageUnitRows(std::vector<RawUnitRow> const& rows, ai::DungeonPlanTable const& plans, StagedUnits& out)
{
    out = StagedUnits();
    out.load.read = true;
    auto refuse = [&](RawUnitRow const& r, char const* why)
    {
        ++out.load.refused;
        if (out.refusals.size() < kMaxLoggedRefusals)
            out.refusals.push_back("ai_dungeon_step_unit: plan '" + r.plan + "' leg " + std::to_string(r.leg) + " seq " + std::to_string(r.seq) + " idx " +
                std::to_string(r.idx) + " refused (" + why + ")");
    };
    for (RawUnitRow const& r : rows)
    {
        ++out.load.rows;
        ai::DungeonPlan const* owner = plans.Find(r.plan);
        if (!owner)
            refuse(r, "no such plan");
        else if (r.leg > 255 || r.seq > 65535 || r.idx > 255)
            refuse(r, "a number out of range");
        else if (!PlanHasStep(*owner, std::uint8_t(r.leg), std::uint16_t(r.seq)))
            refuse(r, "the plan has no such step");
        else if (!UnitRoleKnown(r.role))
            refuse(r, "role is not pack, boss, first or patrol");
        else if (r.entry == 0)
            refuse(r, "entry 0");
        else if (!std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z))
            refuse(r, "a position that is not finite");
        else
        {
            StepUnit unit;
            unit.leg = std::uint8_t(r.leg);
            unit.seq = std::uint16_t(r.seq);
            unit.idx = std::uint8_t(r.idx);
            unit.entry = r.entry;
            unit.x = r.x;
            unit.y = r.y;
            unit.z = r.z;
            unit.role = r.role;
            ++out.load.kept;
            out.store[r.plan].push_back(std::move(unit));
        }
    }
    for (auto& [plan, units] : out.store)
        std::sort(units.begin(), units.end(), [](StepUnit const& a, StepUnit const& b)
        {
            return std::tie(a.leg, a.seq, a.idx) < std::tie(b.leg, b.seq, b.idx);
        });
}

// ---- the match ----
enum class UnitResult : std::uint8_t { Matched, Near, Missing };

constexpr float kMatchYd = 5.0f;        // a spawn within this of the row is `matched`
constexpr float kNearYd = 15.0f;        // ... within this `near`; farther, or none: `missing`

struct UnitCheck
{
    std::uint8_t leg = 0;
    std::uint16_t seq = 0;
    std::uint8_t idx = 0;
    std::uint32_t entry = 0;
    std::string role;
    UnitResult result = UnitResult::Missing;
    float yd = 0.0f;            // the distance to the spawn (matched / near only)
    std::uint32_t spawnId = 0;  // the ForeverCore spawn id (matched / near only)
    bool optional = false;      // D4: the entry has no spawn at all on the plan's map, so a step does not need this member (a summoned pet, entry 8996)
};

struct PlanCheck
{
    std::string plan;
    std::uint32_t mapId = 0;
    std::uint32_t instanceId = 0;
    std::vector<UnitCheck> units;           // (leg, seq, idx) order
    std::uint32_t matchedCount = 0, nearCount = 0, missingCount = 0, optionalCount = 0;   // `optionalCount` counts the missing units that are optional (they are also in `missingCount`)
    std::uint32_t steps = 0, stepsOk = 0, stepsShort = 0;             // steps that have at least one unit row
};

struct SpawnRef
{
    std::uint32_t spawnId;
    float x, y, z;
};

// The spawns of an entry on the checked map and difficulty, or null/empty when it has none.
using SpawnLookup = std::function<std::vector<SpawnRef> const*(std::uint32_t entry)>;

inline float Dist3(float ax, float ay, float az, float bx, float by, float bz)
{
    float const dx = ax - bx, dy = ay - by, dz = az - bz;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// One-to-one, deterministic (every pair within kNearYd, nearest first; ties by row order = (leg, seq, idx), then spawn id), in three passes:
//  1. every row that is NOT a patrol row (pack, boss, first), so a patrol row can never take the spawn of a pack member;
//  2. the patrol rows, on the spawns still free (a patrolling unit that is a creature of its own);
//  3. a patrol row still without a spawn is the exporter's second row of the pack member it duplicates (the exporter writes both: the pack row at the
//     member's position, the patrol row at the first path point of the same creature): it takes the spawn that ONE row of its own step holds, the row of
//     the same entry nearest to it (ties: the lower idx), when that spawn stands within kNearYd of the patrol row. Never another member's spawn.
// A row is `optional` when its entry has no spawn at all (D4). A step is `ok` when every non-optional member is matched or near and at least one was found.
inline PlanCheck MatchPlanUnits(std::vector<StepUnit> const& rows, SpawnLookup const& spawnsOf)
{
    PlanCheck check;
    check.units.resize(rows.size());
    auto spawnsFor = [&](std::uint32_t entry) -> std::vector<SpawnRef> const*
    {
        std::vector<SpawnRef> const* list = spawnsOf ? spawnsOf(entry) : nullptr;
        return list && !list->empty() ? list : nullptr;
    };
    for (size_t i = 0; i < rows.size(); ++i)
    {
        UnitCheck& unit = check.units[i];
        unit.leg = rows[i].leg;
        unit.seq = rows[i].seq;
        unit.idx = rows[i].idx;
        unit.entry = rows[i].entry;
        unit.role = rows[i].role;
        unit.optional = !spawnsFor(rows[i].entry);
    }

    struct Pair { float yd; size_t row; std::uint32_t spawnId; };
    std::vector<bool> rowUsed(rows.size(), false);
    std::set<std::uint32_t> spawnUsed;
    auto pass = [&](bool patrolRows)
    {
        std::vector<Pair> pairs;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            if ((rows[i].role == "patrol") != patrolRows || rowUsed[i])
                continue;
            std::vector<SpawnRef> const* list = spawnsFor(rows[i].entry);
            if (!list)
                continue;
            for (SpawnRef const& spawn : *list)
            {
                float const yd = Dist3(rows[i].x, rows[i].y, rows[i].z, spawn.x, spawn.y, spawn.z);
                if (yd <= kNearYd)
                    pairs.push_back({ yd, i, spawn.spawnId });
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](Pair const& a, Pair const& b)
        {
            if (a.yd != b.yd)
                return a.yd < b.yd;
            if (a.row != b.row)
                return a.row < b.row;
            return a.spawnId < b.spawnId;
        });
        for (Pair const& pair : pairs)
        {
            if (rowUsed[pair.row] || spawnUsed.count(pair.spawnId))
                continue;
            rowUsed[pair.row] = true;
            spawnUsed.insert(pair.spawnId);
            UnitCheck& unit = check.units[pair.row];
            unit.result = pair.yd <= kMatchYd ? UnitResult::Matched : UnitResult::Near;
            unit.yd = pair.yd;
            unit.spawnId = pair.spawnId;
        }
    };
    pass(false);
    pass(true);

    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (rowUsed[i] || rows[i].role != "patrol")
            continue;
        std::vector<SpawnRef> const* list = spawnsFor(rows[i].entry);
        if (!list)
            continue;
        // The member this row duplicates: the nearest non-patrol row of the same step and entry.
        size_t link = rows.size();
        float linkYd = 0.0f;
        for (size_t j = 0; j < rows.size(); ++j)
        {
            if (j == i || rows[j].role == "patrol" || rows[j].leg != rows[i].leg || rows[j].seq != rows[i].seq || rows[j].entry != rows[i].entry)
                continue;
            float const yd = Dist3(rows[i].x, rows[i].y, rows[i].z, rows[j].x, rows[j].y, rows[j].z);
            if (link == rows.size() || yd < linkYd)
            {
                link = j;
                linkYd = yd;
            }
        }
        if (link == rows.size() || check.units[link].result == UnitResult::Missing)
            continue;
        for (SpawnRef const& spawn : *list)
        {
            if (spawn.spawnId != check.units[link].spawnId)
                continue;
            float const yd = Dist3(rows[i].x, rows[i].y, rows[i].z, spawn.x, spawn.y, spawn.z);
            if (yd <= kNearYd)
            {
                UnitCheck& unit = check.units[i];
                unit.result = yd <= kMatchYd ? UnitResult::Matched : UnitResult::Near;
                unit.yd = yd;
                unit.spawnId = spawn.spawnId;
            }
            break;
        }
    }

    struct StepTally { bool found = false; bool shortMember = false; };
    std::map<std::pair<std::uint8_t, std::uint16_t>, StepTally> steps;
    for (UnitCheck const& unit : check.units)
    {
        StepTally& tally = steps[{ unit.leg, unit.seq }];
        switch (unit.result)
        {
            case UnitResult::Matched: ++check.matchedCount; tally.found = true; break;
            case UnitResult::Near: ++check.nearCount; tally.found = true; break;
            case UnitResult::Missing:
                ++check.missingCount;
                if (unit.optional)
                    ++check.optionalCount;
                else
                    tally.shortMember = true;
                break;
        }
    }
    for (auto const& [stepKey, tally] : steps)
    {
        ++check.steps;
        if (tally.found && !tally.shortMember)
            ++check.stepsOk;
        else
            ++check.stepsShort;
    }
    return check;
}

// One spawn a step's unit rows bound exactly, with the row's entry and role.
struct StepPackSpawn
{
    std::uint32_t spawnId = 0;
    std::uint32_t entry = 0;
    std::string role;
};

// The spawns a step's rows bound exactly (UnitResult::Matched, one fact per spawn: the exporter's pack and patrol rows
// of one creature share it). A Near match is within 15 yd but past the 5 yd match: it can be another pack's or a
// skipped pack's spawn, so it is no spawn of the row's own. A non-patrol role wins over a shared patrol row's.
inline std::vector<StepPackSpawn> MatchedSpawnsOfStep(PlanCheck const& check, std::uint8_t leg, std::uint16_t seq)
{
    std::vector<StepPackSpawn> out;
    for (UnitCheck const& u : check.units)
    {
        if (u.leg != leg || u.seq != seq || u.result != UnitResult::Matched || !u.spawnId)
            continue;
        auto found = std::find_if(out.begin(), out.end(), [&](StepPackSpawn const& s) { return s.spawnId == u.spawnId; });
        if (found == out.end())
            out.push_back(StepPackSpawn{ u.spawnId, u.entry, u.role });
        else if (found->role == "patrol" && u.role != "patrol")
            found->role = u.role;
    }
    return out;
}

// `.tb run prekill <leader> <plan> before <N>` (test setup): the unit rows of every pull and boss step before a
// placed start at plan index N (the index `.tb run start ... from step N` takes; a stand pull is a Pull row).
// Rows of steps at or after N are never collected: a prekill must not touch a pack the run will still meet.
inline std::vector<StepUnit> PrekillUnitRows(ai::DungeonPlan const& plan, std::vector<StepUnit> const& units,
    std::size_t beforeStep)
{
    std::set<std::pair<std::uint8_t, std::uint16_t>> keys;
    for (std::size_t i = 0; i < plan.steps.size() && i < beforeStep; ++i)
        if (plan.steps[i].kind == ai::PlanStepKind::Pull || plan.steps[i].kind == ai::PlanStepKind::Boss)
            keys.insert({ plan.steps[i].leg, plan.steps[i].seq });
    std::vector<StepUnit> out;
    for (StepUnit const& unit : units)
        if (keys.count({ unit.leg, unit.seq }))
            out.push_back(unit);
    return out;
}

// The spawns a row of a step at or after a placed start at plan index N lists: the run still meets them, so a prekill
// never kills one, also when a row before N binds the same spawn. Read straight from the row's entry and position (the
// same kMatchYd the check counts as an exact match), never from the one-to-one check: that check binds a spawn both
// rows list to one row only, so the other row reads as missing there and its spawn would be killed. A wider net here
// only leaves more alive.
inline std::set<std::uint32_t> PrekillProtectedSpawns(ai::DungeonPlan const& plan, std::vector<StepUnit> const& units,
    SpawnLookup const& spawnsOf, std::size_t beforeStep)
{
    std::set<std::pair<std::uint8_t, std::uint16_t>> keys;
    for (std::size_t i = beforeStep; i < plan.steps.size(); ++i)
        keys.insert({ plan.steps[i].leg, plan.steps[i].seq });
    std::set<std::uint32_t> out;
    for (StepUnit const& row : units)
    {
        if (!keys.count({ row.leg, row.seq }))
            continue;
        std::vector<SpawnRef> const* list = spawnsOf ? spawnsOf(row.entry) : nullptr;
        if (!list)
            continue;
        for (SpawnRef const& spawn : *list)
            if (Dist3(row.x, row.y, row.z, spawn.x, spawn.y, spawn.z) <= kMatchYd)
                out.insert(spawn.spawnId);
    }
    return out;
}

// The check's read of a row, or null when the check has no row for it.
inline UnitCheck const* PrekillUnitRead(PlanCheck const& check, StepUnit const& row)
{
    for (UnitCheck const& candidate : check.units)
        if (candidate.leg == row.leg && candidate.seq == row.seq && candidate.idx == row.idx)
            return &candidate;
    return nullptr;
}

// The spawns a prekill must have on the map before it selects: the spawns the rows before N bind exactly (the targets it
// may kill) and the spawns the rows at or after N list (the spawns and the encounters that protect them). A creature's
// encounter is the instance's own boss AI, known only while the map holds the creature: loading both sides' grids first
// keeps a target from being recorded without the encounter a later row protects it by.
inline std::set<std::uint32_t> PrekillSpawnsToRead(ai::DungeonPlan const& plan, std::vector<StepUnit> const& units,
    PlanCheck const& check, SpawnLookup const& spawnsOf, std::size_t beforeStep)
{
    std::set<std::uint32_t> out = PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep);
    for (StepUnit const& row : PrekillUnitRows(plan, units, beforeStep))
        if (UnitCheck const* unit = PrekillUnitRead(check, row))
            if (unit->result == UnitResult::Matched && unit->spawnId)
                out.insert(unit->spawnId);
    return out;
}

// A row before a placed start that opens a door or an object: `gossip` opens the game object of its own `door` column, a
// `quest` row's hand-in opens its `door` to the state `object_state` names, and `open` and `use_on` use the game object of
// their `entry`. The wanted state of the other rows is the plan's own: the first `wait_object` row after the opener that
// reads the same object decides it (`param`: 0 ready, 1 active, 2 active_alt), and a row without one wants it active, which
// is what the object's own use does. That wait row also names where the object stands (the gossip or quest row's point is
// the NPC, which can be far from the door it opens), so `x`, `y`, `z` and the search radius are the wait row's own when
// there is one.
struct PrekillDoorRow
{
    std::uint8_t leg = 0;
    std::uint16_t seq = 0;
    ai::PlanStepKind kind = ai::PlanStepKind::None;
    std::uint32_t entry = 0;          // the game object the row opens
    std::uint32_t state = 1;          // the plan's wanted state: 1 active (open), 2 active_alt (a quest row's object_state)
    float x = 0.0f, y = 0.0f, z = 0.0f;  // where the object is searched for
    float radius = 5.0f;              // the row's own object search (tasks::kEntrySearchYd)
    std::string label;
};

// The game object a row USES (0 = none): every kind that reads, orders or holds an object, so a prekill never opens an
// object a row at or after the start still uses (a wait_object would pass at once, a hold's event would start early, a chest
// would be emptied, a ritual would find its altar lit, a quest row would find its door open and skip its hand-in).
inline std::uint32_t PlanStepObjectUse(ai::PlanStep const& step)
{
    switch (step.kind)
    {
        case ai::PlanStepKind::Gossip:
        case ai::PlanStepKind::Quest: return step.door;
        case ai::PlanStepKind::Open:
        case ai::PlanStepKind::UseOn:
        case ai::PlanStepKind::WaitObject:
        case ai::PlanStepKind::Loot:
        case ai::PlanStepKind::Ritual: return step.entry;
        case ai::PlanStepKind::Hold: return (step.flags & ai::kPlanFlagDoneObject) ? step.entry : 0;
        default: return 0;
    }
}

// What a prekill opens before a placed start and what it must leave alone.
struct PrekillDoors
{
    std::vector<PrekillDoorRow> rows;          // the opening rows before N, in plan order
    std::set<std::uint32_t> protectedEntries;  // the objects a row at or after N uses: never opened
};

inline PrekillDoors PrekillDoorsToOpen(ai::DungeonPlan const& plan, std::size_t beforeStep)
{
    PrekillDoors out;
    auto openerEntry = [](ai::PlanStep const& step) -> std::uint32_t
    {
        switch (step.kind)
        {
            case ai::PlanStepKind::Gossip:
            case ai::PlanStepKind::Quest: return step.door;
            // An open_proof row uses a statue or a shrine whose use changes no state: there is no door to set.
            case ai::PlanStepKind::Open: return step.openProof ? 0 : step.entry;
            case ai::PlanStepKind::UseOn: return step.entry;
            default: return 0;
        }
    };
    // The last opener row of each object: the state the plan expects after it is the first wait_object row that follows it
    // and still stands before the start. A wait before the opener describes the state the opener replaces, not this one.
    std::map<std::uint32_t, std::size_t> lastOpener;
    for (std::size_t i = 0; i < plan.steps.size() && i < beforeStep; ++i)
        if (std::uint32_t const entry = openerEntry(plan.steps[i]))
            lastOpener[entry] = i;
    // The wait row's state and point, per object.
    struct ReadAt
    {
        std::uint32_t state = 1;
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };
    std::map<std::uint32_t, ReadAt> readAt;
    for (auto const& [entry, from] : lastOpener)
        for (std::size_t j = from + 1; j < plan.steps.size() && j < beforeStep; ++j)
            if (plan.steps[j].kind == ai::PlanStepKind::WaitObject && plan.steps[j].entry == entry)
            {
                ai::PlanStep const& wait = plan.steps[j];
                readAt[entry] = ReadAt{ wait.param, wait.x, wait.y, wait.z };
                break;
            }
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
    {
        ai::PlanStep const& step = plan.steps[i];
        if (i >= beforeStep)
        {
            if (std::uint32_t const entry = PlanStepObjectUse(step))
                out.protectedEntries.insert(entry);
            continue;
        }
        std::uint32_t const entry = openerEntry(step);
        if (!entry)
            continue;
        PrekillDoorRow row;
        row.leg = step.leg;
        row.seq = step.seq;
        row.kind = step.kind;
        row.entry = entry;
        row.x = step.x;
        row.y = step.y;
        row.z = step.z;
        // Both gossip and quest rows point at the NPC, not the door it opens.
        row.radius = step.kind == ai::PlanStepKind::Gossip ? ai::kPlanDoorSearchYd
            : step.kind == ai::PlanStepKind::Quest ? ai::kQuestDoorSearchYd : 5.0f;
        row.label = step.label;
        // The quest row's own `object_state` is what the door must read after its hand-ins.
        if (step.kind == ai::PlanStepKind::Quest)
            row.state = step.objectState;
        if (auto const hit = readAt.find(entry); hit != readAt.end())
        {
            row.state = hit->second.state;
            row.x = hit->second.x;
            row.y = hit->second.y;
            row.z = hit->second.z;
            // A door read by its own wait_object row stands at that row's point (kPlanDoorSearchYd: the door can stand
            // farther from the NPC than a row's own object).
            row.radius = ai::kPlanDoorSearchYd;
        }
        out.rows.push_back(row);
    }
    return out;
}

// One spawn a prekill kills, with the entry its own row names and the encounter it belongs to (0 = none).
struct PrekillTarget
{
    std::uint32_t spawnId = 0;
    std::uint32_t entry = 0;
    std::uint64_t encounter = 0;
};

// A spawn the command must read that the map has no creature for, with its spawn point and whether the map holds a
// pending respawn for it: a dead creature's body is gone but its respawn is still to come, which is a creature the prekill
// read, not one to load for.
struct PrekillMissingSpawn
{
    float x = 0.0f, y = 0.0f;
    bool respawnPending = false;
};

// The grid cell of a point, as the core's own grid maths gives it (the host passes Trinity::ComputeGridCoord).
struct PrekillGridCell
{
    std::uint32_t x = 0, y = 0;
    bool operator<(PrekillGridCell const& o) const { return std::tie(x, y) < std::tie(o.x, o.y); }
};
using PrekillGridCellOf = std::function<PrekillGridCell(float x, float y)>;

// One grid to load, at the first missing spawn's own point inside it.
struct PrekillGridLoad
{
    PrekillGridCell cell;
    float x = 0.0f, y = 0.0f;
};

// The grids a prekill loads before it selects: one per distinct cell of the missing spawns whose respawn is not pending
// (its grid already holds the spawn, so loading it cannot bring the creature back). A spawn with no creature data is left
// out and stays `not loaded`: the map has no spawn point to load.
inline std::vector<PrekillGridLoad> PrekillGridsToLoad(std::vector<PrekillMissingSpawn> const& missing,
    PrekillGridCellOf const& cellOf)
{
    std::set<PrekillGridCell> seen;
    std::vector<PrekillGridLoad> out;
    for (PrekillMissingSpawn const& spawn : missing)
    {
        if (spawn.respawnPending)
            continue;
        PrekillGridCell const cell = cellOf(spawn.x, spawn.y);
        if (!seen.insert(cell).second)
            continue;
        out.push_back(PrekillGridLoad{ cell, spawn.x, spawn.y });
    }
    return out;
}

// A creature loaded on the map, with its spawn record's pool (0 = not pooled), spawn point and whether it is alive.
struct PrekillPoolCandidate
{
    std::uint32_t spawnId = 0;
    std::uint32_t poolId = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool alive = false;
};

constexpr float kPrekillPoolSpotYd = 1.0f;

struct PrekillPoolPick
{
    std::uint32_t spawnId = 0;   // the live pool member standing at the point
    bool kept = false;           // a protected creature stands there instead: the run still meets it
};

// The live pool member standing at a pooled-out spawn's point: alive, of the same pool (poolId != 0, and equal to
// `poolId`), its spawn point within kPrekillPoolSpotYd (3D) of `at`; nearest first, ties by lower spawnId. 0 = none. Never
// a spawn in `protectedIds`, and never one whose point is within kPrekillPoolSpotYd of any point in `protectedPoints` (a
// row at or after N meets that spot): such a creature is `kept`, never a stand-in.
inline PrekillPoolPick PrekillPoolStandIn(std::uint32_t poolId, float x, float y, float z,
    std::vector<PrekillPoolCandidate> const& loaded, std::set<std::uint32_t> const& protectedIds,
    std::vector<std::array<float, 3>> const& protectedPoints)
{
    PrekillPoolPick out;
    if (!poolId)
        return out;
    float bestYd = 0.0f;
    bool protectedSpot = false;
    for (PrekillPoolCandidate const& candidate : loaded)
    {
        if (!candidate.alive || candidate.poolId != poolId)
            continue;
        float const yd = Dist3(x, y, z, candidate.x, candidate.y, candidate.z);
        if (yd > kPrekillPoolSpotYd)
            continue;
        bool protectedCandidate = protectedIds.count(candidate.spawnId) != 0;
        for (std::array<float, 3> const& point : protectedPoints)
            if (Dist3(candidate.x, candidate.y, candidate.z, point[0], point[1], point[2]) <= kPrekillPoolSpotYd)
                protectedCandidate = true;
        if (protectedCandidate)
        {
            protectedSpot = true;
            continue;
        }
        if (!out.spawnId || yd < bestYd || (yd == bestYd && candidate.spawnId < out.spawnId))
        {
            out.spawnId = candidate.spawnId;
            bestYd = yd;
        }
    }
    if (!out.spawnId)
        out.kept = protectedSpot;
    return out;
}

// The encounter of a creature (0 = none). A plan boss step is keyed by its step index + 1: its own boss and the entries
// it names are one encounter (the Twin Emperors). A boss the plan names nowhere is keyed by the caller from the instance
// (InstanceScript), in a range of its own, so the two never meet.
using EncounterLookup = std::function<std::uint64_t(std::uint32_t spawnId, std::uint32_t entry)>;

// The plan's key of the boss encounter a row's entry belongs to: the boss step's own entry, or one of its `entries`
// (the Twin Emperors: a row of either twin names the same step). A candidate's entry reaches this only when the plan's
// boss list names it (an entry of a boss step's `entries` that is no boss stays trash), so the later rows get the wider
// net, where it can only keep more alive.
inline std::uint64_t PrekillPlanRowEncounterKey(ai::DungeonPlan const& plan, std::uint32_t entry)
{
    if (!entry)
        return 0;
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
    {
        ai::PlanStep const& step = plan.steps[i];
        if (step.kind != ai::PlanStepKind::Boss)
            continue;
        if (step.entry == entry)
            return i + 1;
        if (std::find(step.entries.begin(), step.entries.end(), entry) != step.entries.end())
            return i + 1;
    }
    return 0;
}

// The encounters a row of a step at or after a placed start at plan index N lists: no creature of such an encounter may be
// killed, or a linked death takes the creature the run still meets. Read from the rows' entries and positions, never from
// the one-to-one check (it binds a shared spawn to one row only), and from the row's entry alone when the creature is not
// loaded (a plan boss step names both twins even when one has no unit row).
inline std::set<std::uint64_t> PrekillLaterEncounterKeys(ai::DungeonPlan const& plan, std::vector<StepUnit> const& units,
    SpawnLookup const& spawnsOf, EncounterLookup const& encounterOf, std::size_t beforeStep)
{
    std::set<std::pair<std::uint8_t, std::uint16_t>> keys;
    for (std::size_t i = beforeStep; i < plan.steps.size(); ++i)
        keys.insert({ plan.steps[i].leg, plan.steps[i].seq });
    std::set<std::uint64_t> out;
    for (StepUnit const& row : units)
    {
        if (!keys.count({ row.leg, row.seq }))
            continue;
        if (std::uint64_t const key = PrekillPlanRowEncounterKey(plan, row.entry))
            out.insert(key);
        std::vector<SpawnRef> const* list = spawnsOf ? spawnsOf(row.entry) : nullptr;
        if (!list)
            continue;
        if (!encounterOf)
            continue;
        for (SpawnRef const& spawn : *list)
            if (Dist3(row.x, row.y, row.z, spawn.x, spawn.y, spawn.z) <= kMatchYd)
                if (std::uint64_t const key = encounterOf(spawn.spawnId, row.entry))
                    out.insert(key);
    }
    return out;
}

// Whether a creature is a boss the prekill leaves alive on a raid map (rank boss, the dungeon-boss flag, or an entry a boss
// row names). Empty on a 5-man map: there the per-encounter rule keeps a boss whole, and a raid's linked bosses sit in
// different rows, so only a rule over the creature itself protects them all.
using BossLookup = std::function<bool(std::uint32_t spawnId, std::uint32_t entry)>;

// What a prekill kills and what it leaves: exactly the spawns the unit rows of the pull and boss steps before the start
// step bind, minus a spawn that a row at or after the start step also lists and minus every creature of an encounter such
// a row lists. Nothing is inferred from the pack data (a formation member without a row of its own stays alive), and a row
// the check could not bind exactly is counted, never guessed at.
struct PrekillSelection
{
    std::vector<PrekillTarget> targets;
    std::set<std::uint32_t> later;    // the spawns the rows at or after N list: no encounter holding one of them dies
    std::set<std::uint32_t> kept;     // a spawn of a row before N that a row at or after N also lists: the run still meets it
    std::uint32_t notLoaded = 0;      // rows before N whose spawn the check could not bind exactly
    std::uint32_t encounterLater = 0; // rows before N of an encounter a row at or after N lists: linked deaths would reach it
    std::uint32_t raidBoss = 0;       // rows before N of a raid boss: left alive for the run (or the operator's own kill)
};

inline PrekillSelection SelectPrekillTargets(ai::DungeonPlan const& plan, std::vector<StepUnit> const& units,
    PlanCheck const& check, SpawnLookup const& spawnsOf, EncounterLookup const& encounterOf, std::size_t beforeStep,
    BossLookup const& bossOf = {})
{
    PrekillSelection out;
    out.later = PrekillProtectedSpawns(plan, units, spawnsOf, beforeStep);
    std::set<std::uint64_t> const laterEncounters = PrekillLaterEncounterKeys(plan, units, spawnsOf, encounterOf, beforeStep);
    std::set<std::uint32_t> seen;
    for (StepUnit const& row : PrekillUnitRows(plan, units, beforeStep))
    {
        UnitCheck const* unit = PrekillUnitRead(check, row);
        if (!unit || unit->result != UnitResult::Matched || !unit->spawnId)
        {
            ++out.notLoaded;
            continue;
        }
        if (!seen.insert(unit->spawnId).second)
            continue;
        // A raid boss is never killed before the start: a raid's rows do not reliably name a linked pair (the Twin
        // Emperors), so the creature itself decides, and the kill loop kills the row's own trash alone.
        if (bossOf && bossOf(unit->spawnId, unit->entry))
        {
            ++out.raidBoss;
            continue;
        }
        std::uint64_t const encounter = encounterOf ? encounterOf(unit->spawnId, unit->entry) : 0;
        if (encounter && laterEncounters.count(encounter))
        {
            ++out.encounterLater;
            continue;
        }
        if (out.later.count(unit->spawnId))
        {
            out.kept.insert(unit->spawnId);
            continue;
        }
        out.targets.push_back(PrekillTarget{ unit->spawnId, unit->entry, encounter });
    }
    return out;
}

// The kill loop's dungeon rule: an encounter is killed whole or skipped whole, decided by the first row of it that can
// decide it. A row whose creature the map could not read (not loaded, already dead) decides nothing, so it claims
// nothing and a later row of the same encounter still acts: a dead twin must not hide the living one. A raid decides
// each row on its own, because its linked bosses sit in different rows.
class PrekillEncounterClaims
{
public:
    explicit PrekillEncounterClaims(bool raid) : raid_(raid) {}

    // Whether this row still acts for its encounter: trash (0) and every raid row always do.
    bool Acts(std::uint64_t encounter) const { return raid_ || !encounter || !claimed_.count(encounter); }

    // An encounter is claimed only once a row decided it (killed or skipped it whole), never by a row that read nothing.
    void Claim(std::uint64_t encounter)
    {
        if (!raid_ && encounter)
            claimed_.insert(encounter);
    }

private:
    bool raid_ = false;
    std::set<std::uint64_t> claimed_;
};

// `.tb run prekill` refuses only while a run is active in the same instance: a prekill changes only its own instance, so a
// run in another instance is no conflict (two parties on one box). A run owns the instance it was bound to at its start
// even after its leader steps out (a paused run resumes there), and the instance its leader stands in now. A run whose
// leader is out of the world cannot say where it stands, so it blocks.
inline bool PrekillBlockedByRun(bool ended, bool leaderInWorld, std::uint32_t boundInstance, std::uint32_t leaderMap,
    std::uint32_t leaderInstance, std::uint32_t map, std::uint32_t instance)
{
    if (ended)
        return false;
    if (!leaderInWorld)
        return true;
    if (boundInstance && boundInstance == instance)
        return true;
    return leaderMap == map && leaderInstance == instance;
}

// ---- the cache ----
struct PlanCheckKey
{
    std::uint32_t mapId = 0;
    std::uint32_t instanceId = 0;
    std::string plan;
    bool operator<(PlanCheckKey const& o) const { return std::tie(mapId, instanceId, plan) < std::tie(o.mapId, o.instanceId, o.plan); }
};

// A small FIFO of the newest kCap checks. Results are shared_ptr<const>: eviction, Clear() and a reload drop the cache's reference only, a holder keeps its
// own copy (S6 reads a check across ticks). `stampMs` is the caller's clock (milliseconds) of the moment the check was made.
class PlanCheckCache
{
public:
    static constexpr size_t kCap = 16;

    std::shared_ptr<PlanCheck const> Find(PlanCheckKey const& key) const
    {
        auto const it = _entries.find(key);
        return it == _entries.end() ? nullptr : it->second.check;
    }

    // The cached check when it is younger than `minAgeMs` (a forced refresh inside that time is answered from the cache), else null.
    std::shared_ptr<PlanCheck const> FindYoungerThan(PlanCheckKey const& key, std::int64_t nowMs, std::int64_t minAgeMs) const
    {
        auto const it = _entries.find(key);
        if (it == _entries.end() || nowMs - it->second.stampMs >= minAgeMs)
            return nullptr;
        return it->second.check;
    }

    void Put(PlanCheckKey const& key, std::shared_ptr<PlanCheck const> check, std::int64_t stampMs)
    {
        if (!_entries.count(key))
        {
            _order.push_back(key);
            while (_order.size() > kCap)
            {
                _entries.erase(_order.front());
                _order.pop_front();
            }
        }
        _entries[key] = Entry{ std::move(check), stampMs };
    }

    void Clear()
    {
        _entries.clear();
        _order.clear();
    }

    size_t Size() const { return _entries.size(); }

private:
    struct Entry
    {
        std::shared_ptr<PlanCheck const> check;
        std::int64_t stampMs = 0;
    };
    std::map<PlanCheckKey, Entry> _entries;
    std::deque<PlanCheckKey> _order;
};
}
}
