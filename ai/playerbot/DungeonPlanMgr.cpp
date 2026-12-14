#include "playerbot/playerbot.h"
#include "DungeonPlanMgr.h"
#include "BossTacticsMgr.h"
#include "DungeonPlanDataCheck.h"

#include "DB2Stores.h"

#include <array>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>

using namespace ai;

// The current table, and the replaced ones a run in progress still points into (DungeonPlanReloadPolicy.h).
static ReloadableTable<DungeonPlanTable>& DungeonPlanHolder()
{
    static ReloadableTable<DungeonPlanTable> holder;
    return holder;
}

DungeonPlanTable& ai::GetDungeonPlans()
{
    return DungeonPlanHolder().Current();
}

std::shared_ptr<DungeonPlanTable const> ai::DungeonPlanSnapshot()
{
    return DungeonPlanHolder().Snapshot();
}

bool ai::DungeonRunSwimOn(std::uint32_t mapId)
{
    // The map threads call this every AI tick: only the published accepted marks, never the plan table (a reload on the
    // world thread swaps it without any lock).
    return PublishedSwimModeOn(sPlayerbotAIConfig.dungeonRunSwim, mapId);
}

namespace
{
    // A move this much longer than the one before it is logged (the exporter
    // should cut the leg into via points).
    constexpr float kLongHopYd = 60.0f;

    // TBF #546: the world data check (DungeonPlanDataCheck.h): a plan whose map, creature/object/item ids or unit-row
    // spawns this world does not have is refused whole, one line per plan, instead of pausing mid-run. It runs before the
    // seal, on the world thread at startup and on `.bot run reloadplans`, through the core's own stores.
    void RefusePlansWithoutWorldData(DungeonPlanTable& table, PlanLoadCounts& counts)
    {
        // The unit rows are the host's table (ai_dungeon_step_unit, TbPlanUnits.h): read here for the check only, and a
        // missing table or column (a database without the module's own migrations) means no unit rows to check. The host
        // reads them again on its own; one extra read at load is cheaper than a plan that pauses in an instance.
        std::unordered_map<std::string, std::vector<PlanUnitRow>> units;
        if (auto result = WorldQueryCompat(
            "SELECT `plan`, `leg`, `seq`, `entry`, `x`, `y`, `z` FROM `ai_dungeon_step_unit`"))
        {
            do
            {
                Field* fields = result->Fetch();
                PlanUnitRow row;
                std::string const plan = fields[0].GetString();
                row.leg = static_cast<std::uint8_t>(fields[1].GetUInt32());
                row.seq = static_cast<std::uint16_t>(fields[2].GetUInt32());
                row.entry = fields[3].GetUInt32();
                row.x = fields[4].GetFloat();
                row.y = fields[5].GetFloat();
                row.z = fields[6].GetFloat();
                units[plan].push_back(row);
            } while (result->NextRow());
        }

        // One pass over the creature data for the entries the unit rows name: whether the map has a spawn of the entry at
        // all (a summoned creature has none), and where its spawns stand.
        std::unordered_set<std::uint32_t> wanted;
        for (auto const& planRows : units)
            for (PlanUnitRow const& row : planRows.second)
                wanted.insert(row.entry);
        struct Spawns
        {
            bool any = false;
            std::vector<std::array<float, 3>> points;
        };
        std::unordered_map<std::uint64_t, Spawns> spawns;
        if (!wanted.empty())
        {
            for (auto const& spawn : sObjectMgr->GetAllCreatureData())
            {
                CreatureData const& data = spawn.second;
                if (!wanted.count(data.id))
                    continue;
                Spawns& of = spawns[(static_cast<std::uint64_t>(data.mapId) << 32) | data.id];
                of.any = true;
                of.points.push_back({data.spawnPoint.GetPositionX(), data.spawnPoint.GetPositionY(),
                    data.spawnPoint.GetPositionZ()});
            }
        }

        PlanDataSupports world;
        world.hasMap = [](std::uint32_t map) { return sMapStore.LookupEntry(map) != nullptr; };
        world.hasCreature = [](std::uint32_t entry) { return sObjectMgr->GetCreatureTemplate(entry) != nullptr; };
        world.hasGameObject = [](std::uint32_t entry) { return sObjectMgr->GetGameObjectTemplate(entry) != nullptr; };
        world.hasItem = [](std::uint32_t entry) { return sObjectMgr->GetItemTemplate(entry) != nullptr; };
        world.hasAreaTrigger = [](std::uint32_t entry) { return sAreaTriggerStore.LookupEntry(entry) != nullptr; };
        world.hasSpawnOnMap = [&spawns](std::uint32_t map, std::uint32_t entry)
        {
            auto it = spawns.find((static_cast<std::uint64_t>(map) << 32) | entry);
            return it != spawns.end() && it->second.any;
        };
        world.hasSpawnNear = [&spawns](std::uint32_t map, std::uint32_t entry, float x, float y, float z)
        {
            auto it = spawns.find((static_cast<std::uint64_t>(map) << 32) | entry);
            if (it == spawns.end())
                return false;
            for (std::array<float, 3> const& p : it->second.points)
                if (PlanDistance(p[0], p[1], p[2], x, y, z) <= kPlanUnitSpawnYd)
                    return true;
            return false;
        };

        static std::vector<PlanUnitRow> const none;
        for (DungeonPlan const* plan : table.UnsealedPlans())
        {
            auto it = units.find(plan->name);
            std::string const why = CheckPlanData(*plan, it == units.end() ? none : it->second, world);
            if (why.empty())
                continue;
            ++counts.refusedPlans;
            counts.Note("ai_dungeon_plan '" + plan->name + "': " + why + " (refused)");
            sLog.outError("ai_dungeon_plan: plan '%s' refused: %s", plan->name.c_str(), why.c_str());
            table.RemovePlan(plan->name);
        }
    }
}

// One pass over each table into `table` (empty, not sealed), then the seal: the startup load and `.bot run reloadplans`
// both read through here, so a reload checks every row as the startup did.
// Every read goes through WorldQueryCompat (cmangos-compat-s5.h): the Turtle core's Query hands over a raw QueryResult* the
// caller frees (src/shared/Database/Database.h), which the helper holds in a unique_ptr as before; ForeverCore's already
// returns a shared QueryResult.
// `tactics` (sealed, read first): the boss steps take the subjects of their `ai_boss_tactic` rows before the seal
// (DungeonPlanTable::JoinBossTactics), so the run leader's deferral gate sees them (PullMayBeDeferred).
static void ReadDungeonPlanRows(DungeonPlanTable& table, PlanLoadCounts& counts, const BossTacticTable& tactics)
{
    std::uint32_t& skippedPlans = counts.skippedPlans;
    // `interrupt_spells` is an optional column: a database that has not applied the module's migration loads its plans
    // without the lists instead of losing them all to the schema guard. With the rotation on, say why nothing is listed.
    bool const listedSpells = WorldSchemaHasCompat("ai_dungeon_plan", {"interrupt_spells"});
    if (!listedSpells && sPlayerbotAIConfig.dungeonRunInterruptOrder)
        sLog.outError("ai_dungeon_plan: `interrupt_spells` is missing (apply the module's world migration); "
            "the interrupt order sees no listed casts");
    std::string planQuery = "SELECT `plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `cc_never`";
    if (listedSpells)
        planQuery += ", `interrupt_spells`";
    planQuery += " FROM `ai_dungeon_plan`";
    if (auto result = WorldQueryCompat(planQuery.c_str()))
    {
        do
        {
            Field* fields = result->Fetch();
            ++counts.planRows;
            std::string const plan = fields[0].GetString();
            if (!table.AddPlan(plan, fields[1].GetUInt32()))
            {
                ++skippedPlans;
                counts.Note("ai_dungeon_plan '" + plan + "' (map " + std::to_string(fields[1].GetUInt32()) +
                    "): an empty name, map 0 or a second row of the name");
            }
            else
            {
                std::string unitsError;
                if (!table.SetUnits(plan, fields[2].GetString(), fields[3].GetString(), fields[4].GetString(),
                        fields[5].GetString(), unitsError))
                {
                    ++counts.badUnits;
                    counts.Note("ai_dungeon_plan '" + plan + "': " + unitsError);
                    sLog.outError("ai_dungeon_plan: %s", unitsError.c_str());
                }
                std::string spellsError;
                if (listedSpells && !table.SetInterruptSpells(plan, fields[6].GetString(), spellsError))
                {
                    ++counts.badUnits;
                    counts.Note("ai_dungeon_plan '" + plan + "': " + spellsError);
                    sLog.outError("ai_dungeon_plan: %s", spellsError.c_str());
                }
            }
        } while (result->NextRow());
    }

    if (auto result = WorldQueryCompat("SELECT `plan`, `leg`, `name` FROM `ai_dungeon_leg`"))
    {
        do
        {
            Field* fields = result->Fetch();
            ++counts.legRows;
            std::string const plan = fields[0].GetString();
            if (!table.AddLeg(plan, fields[1].GetUInt8(), fields[2].GetString()))
            {
                // Skipped at startup as before (the plan runs without that leg's name); a reload refuses on it.
                ++counts.skippedLegs;
                counts.Note("ai_dungeon_leg '" + plan + "' leg " + std::to_string(uint32(fields[1].GetUInt8())) +
                    ": an unknown plan or a second row of the leg");
                sLog.outError("ai_dungeon_leg: plan '%s' leg %u skipped (an unknown plan or a second row of the leg)",
                    plan.c_str(), uint32(fields[1].GetUInt8()));
            }
        } while (result->NextRow());
    }

    std::uint32_t& skippedSteps = counts.skippedSteps;
    if (auto result = WorldQueryCompat(
        "SELECT `plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, "
        "`timeout_s`, `entries`, `comment`, `door`, `vendor`, `vendor_item`, `vendor_count`, `object_state` FROM `ai_dungeon_step`"))
    {
        do
        {
            Field* fields = result->Fetch();
            ++counts.stepRows;
            std::string const plan = fields[0].GetString();
            PlanStep step;
            step.leg = fields[1].GetUInt8();
            step.seq = fields[2].GetUInt16();
            ParsePlanStepRowKind(fields[3].GetString(), step.kind, step.exactLaunch, step.openProof);
            step.entry = fields[4].GetUInt32();
            step.x = fields[5].GetFloat();
            step.y = fields[6].GetFloat();
            step.z = fields[7].GetFloat();
            step.radius = fields[8].GetFloat();
            step.item = fields[9].GetUInt32();
            step.param = fields[10].GetUInt32();
            step.flags = fields[11].GetUInt32();
            step.timeoutS = fields[12].GetUInt16();
            step.label = fields[14].GetString();
            step.door = fields[15].GetUInt32();
            step.vendor = fields[16].GetUInt32();
            step.vendorItem = fields[17].GetUInt32();
            step.vendorCount = fields[18].GetUInt32();
            step.objectState = fields[19].GetUInt32();
            PlanStepRefusal refusal = ParsePlanEntries(fields[13].GetString(), step.entries)
                ? table.AddStep(plan, step) : PlanStepRefusal::BadEntries;
            if (refusal != PlanStepRefusal::None)
            {
                ++skippedSteps;
                counts.Note("ai_dungeon_step '" + plan + "' leg " + std::to_string(uint32(step.leg)) + " seq " +
                    std::to_string(uint32(step.seq)) + " (" + fields[3].GetString() + "): " + PlanStepRefusalName(refusal));
                sLog.outError("ai_dungeon_step: plan '%s' leg %u seq %u (%s) skipped (%s)", plan.c_str(),
                    uint32(step.leg), uint32(step.seq), fields[3].GetString().c_str(), PlanStepRefusalName(refusal));
            }
        } while (result->NextRow());
    }

    // Leg needs after the steps (AddLegNeed checks the leg against the step rows). A null result
    // (an old database without the table) is no needs and no error: the startup must not lose every plan.
    std::uint32_t& skippedNeeds = counts.skippedNeeds;
    if (auto result = WorldQueryCompat(
        "SELECT `plan`, `leg`, `item`, `mode`, `pick`, `object`, `name`, `how` FROM `ai_dungeon_leg_need`"))
    {
        do
        {
            Field* fields = result->Fetch();
            ++counts.needRows;
            std::string const plan = fields[0].GetString();
            PlanLegNeed need;
            need.leg = fields[1].GetUInt8();
            need.item = fields[2].GetUInt32();
            need.mode = static_cast<LegNeedMode>(fields[3].GetUInt8());
            need.pick = fields[4].GetUInt16();
            need.object = fields[5].GetUInt32();
            need.name = fields[6].GetString();
            need.how = fields[7].GetString();
            PlanNeedRefusal refusal = table.AddLegNeed(plan, need);
            if (refusal != PlanNeedRefusal::None)
            {
                ++skippedNeeds;
                counts.Note("ai_dungeon_leg_need '" + plan + "' leg " + std::to_string(uint32(need.leg)) + " item " +
                    std::to_string(need.item) + ": " + PlanNeedRefusalName(refusal));
                sLog.outError("ai_dungeon_leg_need: plan '%s' leg %u item %u skipped (%s)", plan.c_str(),
                    uint32(need.leg), need.item, PlanNeedRefusalName(refusal));
            }
        } while (result->NextRow());
    }

    // Bosses no boss step names (the telemetry's boss rank, DungeonPlanTable::IsBossEntry).
    std::uint32_t& skippedBosses = counts.skippedBosses;
    if (auto result = WorldQueryCompat("SELECT `map`, `entry` FROM `ai_dungeon_boss`"))
    {
        do
        {
            Field* fields = result->Fetch();
            ++counts.bossRows;
            if (!table.AddBoss(fields[0].GetUInt32(), fields[1].GetUInt32()))
            {
                ++skippedBosses;
                counts.Note("ai_dungeon_boss map " + std::to_string(fields[0].GetUInt32()) + " entry " +
                    std::to_string(fields[1].GetUInt32()) + ": a zero map or entry, or a second row");
            }
        } while (result->NextRow());
    }

    table.JoinBossTactics(tactics);
    // Before the seal: a plan this world cannot run is refused whole (one log line), so the run never meets it.
    RefusePlansWithoutWorldData(table, counts);
    // A boss whose death the route (a gate outside his own leg) or the instance's completion needs must not be waived.
    // The plan's own rows cannot carry the flag reliably (a re-export replaces them), so the loader marks these by
    // plan and entry: renumbering the step keeps the protection.
    struct RequiredBoss { char const* plan; std::uint32_t entry; char const* why; };
    constexpr RequiredBoss kRequiredBosses[] = {
        {"molten_core", 12056, "Baron Geddon: the Rune of Zeth can be used only once his encounter is done"},
        {"wailing_caverns", 3654, "Mutanus: a summon event that never brings him must stay paused"},
    };
    for (RequiredBoss const& required : kRequiredBosses)
    {
        if (table.MarkBossEntryNoSkip(required.plan, required.entry))
            continue;
        for (const DungeonPlan* plan : table.UnsealedPlans())
            if (plan->name == required.plan)
                sLog.outError("ai_dungeon_step: plan '%s' has no boss step %u (%s): the never-skip flag is not set",
                    required.plan, required.entry, required.why);
    }
    // Sealed even when the tables are empty or missing: `.bot run` then finds no plan.
    table.Seal();
    for (const DungeonPlan* plan : table.All())
    {
        std::size_t const longHops = CountLongHops(*plan, kLongHopYd);
        if (longHops)
            sLog.outError("ai_dungeon_step: plan '%s' has %u moves more than %.0f yd from the move before them",
                plan->name.c_str(), uint32(longHops), kLongHopYd);
    }
}

void ai::LoadDungeonPlans()
{
    DungeonPlanTable& table = GetDungeonPlans();
    if (table.Sealed())
        return;
    PlanLoadCounts counts;
    LoadBossTactics(); // the tactics first (nothing when the startup already read them): the boss steps join them
    ReadDungeonPlanRows(table, counts, GetBossTactics());
    table.PublishSwimMaps();   // TBF #1032: the startup table is the accepted one
    sLog.outString(">> %s", PlanLoadSummary(table, counts).c_str());
    sLog.outString();
}

// The revision of one table (DungeonPlanReloadPolicy.h TableFingerprint, TableFingerprintSql): its row count and the sum
// of a NULL-safe CRC32 of the columns the loader reads, by one query that always answers one row, so a null answer is a
// failed query.
static TableFingerprint ReadTableFingerprint(char const* table, char const* columns)
{
    TableFingerprint fp;
    std::string const sql = TableFingerprintSql(table, columns);
    auto result = WorldQueryCompat(sql.c_str());
    if (!result)
        return fp;
    Field* fields = result->Fetch();
    fp.ok = true;
    fp.rows = fields[0].GetUInt64();
    fp.sum = fields[1].GetUInt64();
    return fp;
}

namespace
{
    // One table of a reload and the columns its loader reads.
    struct ReloadTable { char const* table; std::string columns; };
}

// `.bot run reloadplans`, world thread: both tables are read into new ones through the startup loaders, and replace the
// old ones only when CommitPlanReload accepts them (a failed query, a table changed mid-load, any refused row, a plan
// gone: the old set stays, nothing changes). The core's world database hands each Query to a connection of its pool and
// has no read transaction, so the six reads cannot share one snapshot: each table's revision is read before the first
// data query and after the last one, and any difference refuses the reload (JudgeTableReads).
PlanReloadReport ai::ReloadDungeonPlans(std::vector<DungeonPlan const*> const& inUse, PlanReloadHost const* host)
{
    PlanReloadReport report;
    if (!GetDungeonPlans().Sealed())
    {
        report.outcome.reason = "the dungeon plans were not loaded at startup (the AI is off): nothing to reload";
        return report;
    }
    // The plan table's `interrupt_spells` is read only when the database has it: the fingerprint must name the
    // same columns the loader reads.
    std::string planColumns = "`plan`, `map`, `cc_priority`, `cc_always`, `kill_first`, `cc_never`";
    if (WorldSchemaHasCompat("ai_dungeon_plan", {"interrupt_spells"}))
        planColumns += ", `interrupt_spells`";
    ReloadTable const reloadTables[] = {
        {"ai_dungeon_plan", planColumns},
        {"ai_dungeon_leg", "`plan`, `leg`, `name`"},
        {"ai_dungeon_step", "`plan`, `leg`, `seq`, `kind`, `entry`, `x`, `y`, `z`, `radius`, `item`, `param`, `flags`, "
            "`timeout_s`, `entries`, `comment`, `door`, `vendor`, `vendor_item`, `vendor_count`, `object_state`"},
        {"ai_dungeon_leg_need", "`plan`, `leg`, `item`, `mode`, `pick`, `object`, `name`, `how`"},
        {"ai_dungeon_boss", "`map`, `entry`"},
        {"ai_boss_tactic", "`map`, `boss_entry`, `kind`, `target_entry`, `spell_id`, `priority`, `param`, `burn_order`, "
            "`hp_min`, `hp_max`, `bot_aura`, `tactic_mode`, `window_s`, `cycle_spell`, `cycle_s`, `spot_x`, `spot_y`, "
            "`spot_z`, `healers`"},
    };
    std::vector<TableRead> reads;
    for (ReloadTable const& t : reloadTables)
    {
        TableRead r;
        r.table = t.table;
        r.before = ReadTableFingerprint(t.table, t.columns.c_str());
        reads.push_back(r);
    }
    PlanReloadExtra extra;
    bool const haveHost = host && !host->table.empty();
    if (haveHost)
    {
        extra.table = host->table;
        extra.before = ReadTableFingerprint(host->table.c_str(), host->columns.c_str());
    }
    // The tactics first: the new plans' boss steps join the new tactic rows (JoinBossTactics).
    auto nextTactics = std::make_shared<BossTacticTable>();
    std::uint64_t tacticRowsRead = 0;
    uint32 const skippedTactics = ReadBossTacticRows(*nextTactics, &tacticRowsRead);
    auto next = std::make_shared<DungeonPlanTable>();
    PlanLoadCounts counts;
    ReadDungeonPlanRows(*next, counts, *nextTactics);
    std::uint64_t const rowsRead[] = {counts.planRows, counts.legRows, counts.stepRows, counts.needRows, counts.bossRows, tacticRowsRead};
    for (std::size_t i = 0; i < reads.size(); ++i)
    {
        reads[i].after = ReadTableFingerprint(reloadTables[i].table, reloadTables[i].columns.c_str());
        reads[i].rowsRead = rowsRead[i];
    }
    if (haveHost)
    {
        // The host's rows are read and checked against the NEW plan table now, into the host's temporaries: nothing is installed yet.
        if (host->prepare)
            extra.refusal = host->prepare(*next, extra.rowsRead);
        extra.after = ReadTableFingerprint(host->table.c_str(), host->columns.c_str());
        extra.install = host->install;
    }
    report.summary = PlanLoadSummary(*next, counts);
    report.tacticRows = uint32(nextTactics->Size());
    // The seek_aura fight records live in the boss-tactics module (BossTacticsActions.cpp): it registers its reconciler at startup
    // (SetSeekFightReconciler), and CommitPlanReload calls it before the old tactics table is retired. A build with no boss tactics
    // registers none: there are no records to re-key, and the empty function is skipped (CommitPlanReload: `if (beforeInstall)`).
    SeekFightReconciler const reconcile = GetSeekFightReconciler();
    report.outcome = CommitPlanReload(DungeonPlanHolder(), std::move(next), counts, BossTacticsHolder(), std::move(nextTactics),
        skippedTactics, reads, inUse, reconcile ? std::function<void(const BossTacticTable&)>(reconcile) : std::function<void(const BossTacticTable&)>(),
        haveHost ? &extra : nullptr);
    if (report.outcome.swapped)
    {
        GetDungeonPlans().PublishSwimMaps();   // TBF #1032: the committed table (a refused candidate marks nothing)
        sLog.outString(">> %s, %u boss tactic rows (reloaded by .bot run reloadplans)", report.summary.c_str(), report.tacticRows);
    }
    else
        sLog.outError(".bot run reloadplans refused, the old dungeon plans stay: %s", report.outcome.reason.c_str());
    return report;
}
