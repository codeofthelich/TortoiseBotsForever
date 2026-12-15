// Slice 6, host package C6: see TbRunCommands.h.
#include "host/run/TbRunCommands.h"

#include "Chat.h"
#include "CharacterCache.h"

#include <cctype>
#include <string>

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "ai/playerbot/DungeonPlanMgr.h"
#include "host/TbH3.h"
#include "host/run/TbPlanCommands.h"
#include "host/run/TbPlanUnits.h"
#include "host/run/TbRun.h"
#include "host/run/TbRunFacts.h"
#include "host/run/TbRunPlayerLedPure.h"
#include "host/run/TbRunReplanPure.h"
#include "host/run/TbRunStands.h"
#include "runtime/DecisionCapture.h"

#include "GameTime.h"
#include "Creature.h"
#include "DB2Stores.h"
#include "DB2Structure.h"
#include "GameObject.h"
#include "GameObjectData.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "WorldSession.h"
#include "runtime/DungeonRunPolicy.h"
#include "runtime/PlayerLedPolicy.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace TortoiseBots
{
namespace run
{
using namespace h3;

namespace
{
// A run by its leader's name, in the table (an ended run stays there until the leader starts another; the leader need not be in the world).
RunRec* RunByName(std::string const& typed)
{
    std::string const wanted = Lower(typed);
    for (RunRec* rec : All())
        if (Lower(rec->leaderName) == wanted)
            return rec;
    return nullptr;
}

// The one-record reply of a command that changes a run: the run record as it stands after the change, then the end line.
void ReplyRun(ChatHandler* handler, Words const& args, RunRec const& rec, uint32 nowMs, Rec end)
{
    Reply reply(handler, args, "run");
    reply.Begin();
    reply.Line(RunRecord(rec, nowMs));
    reply.End(std::move(end));
}

bool ParseSeq(std::string const& text, uint32& out)
{
    if (text.empty() || text.size() > 9)
        return false;
    for (char c : text)
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    out = uint32(std::strtoul(text.c_str(), nullptr, 10));
    return true;
}

// #307: the run a `<leader|run>` word names: the leader's name as every other
// verb reads it, else a run id (all digits, the `run=` `.tb run status all`
// shows) when one has it.
RunRec* RunByArg(std::string const& typed)
{
    if (RunRec* byName = RunByName(typed))
        return byName;
    uint32 id = 0;
    if (ParseSeq(typed, id))
        for (RunRec* rec : All())
            if (rec->runId == id)
                return rec;
    return nullptr;
}

// The encounter key of a boss the plan names nowhere: the instance's own encounter of its boss AI (InstanceScript), in a
// range of its own so it never meets a plan step's key. 0 = no encounter (trash, a scripted spawn).
std::uint64_t InstanceEncounterKey(Creature const* creature)
{
    InstanceScript* const script = creature ? creature->GetInstanceScript() : nullptr;
    if (!script)
        return 0;
    if (void const* encounter = script->GetBossDungeonEncounter(creature))
        return 0x1000000000000000ull | reinterpret_cast<std::uintptr_t>(encounter);
    return 0;
}

// The living creatures of one encounter loaded in this instance: every creature the instance puts in the same encounter as
// `creature` (the same boss AI and dungeon encounter, so both Twin Emperors). A creature the instance gives no encounter
// stands alone: its own death scripts already reach whatever the core links to it, and expanding by entry would sweep up
// ordinary trash of a shared entry.
std::vector<Creature*> EncounterCreatures(Map* map, Creature* creature)
{
    std::vector<Creature*> out{ creature };
    std::uint64_t const key = InstanceEncounterKey(creature);
    if (!key)
        return out;
    std::set<ObjectGuid> seen{ creature->GetGUID() };
    for (auto const& entry : map->GetCreatureBySpawnIdStore())
        if (Creature* member = entry.second)
            if (seen.insert(member->GetGUID()).second && InstanceEncounterKey(member) == key)
                out.push_back(member);
    return out;
}

// The spawned game object of `entry` nearest to a point in this instance, within `radius`: the by-entry read an `open` row
// makes (TbRunTasks.cpp FindByEntry), over the map's own objects so a door far from the leader is still found.
GameObject* FindGameObjectNear(Map* map, uint32 entry, float x, float y, float z, float radius)
{
    GameObject* best = nullptr;
    float bestYd = 0.0f;
    for (auto const& loaded : map->GetGameObjectBySpawnIdStore())
    {
        GameObject* const go = loaded.second;
        if (!go || !go->isSpawned() || go->GetEntry() != entry)
            continue;
        float const yd = go->GetDistance(x, y, z);
        if (yd > radius)
            continue;
        if (!best || yd < bestYd)
        {
            best = go;
            bestYd = yd;
        }
    }
    return best;
}

// The key or lock skill the object's own lock row asks for: the plan's row carries the item or the skill, so the prekill
// leaves that door to the run instead of skipping the gate with a GM state change. Empty = no such gate.
std::string ObjectLockGate(GameObject* go)
{
    GameObjectTemplate const* const info = go ? go->GetGOInfo() : nullptr;
    if (!info)
        return "no template";
    LockEntry const* const lock = sLockStore.LookupEntry(info->GetLockId());
    if (!lock)
        return {};
    for (uint32 i = 0; i < MAX_LOCK_CASE; ++i)
    {
        if (lock->Type[i] == LOCK_KEY_ITEM && lock->Index[i] > 0)
            return "needs key item " + std::to_string(lock->Index[i]);
        if (lock->Type[i] == LOCK_KEY_SKILL && lock->Index[i] > 0)
            return "needs lock skill " + std::to_string(lock->Index[i]);
    }
    return {};
}

}

// TBF-B2 (SPEC-forever-lua-bot-api.md section 7, item 4): the plan lookup `.tb run start` makes (the exact name, then lower case),
// exported for the ForeverLua provider's `startrun` order, which has no command line to parse.
ai::DungeonPlan const* FindPlan(ai::DungeonPlanTable const& table, std::string const& typed)
{
    if (ai::DungeonPlan const* plan = table.Find(typed))
        return plan;
    return table.Find(Lower(typed));
}

bool HandleRun(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "run"))
        return false;
    static char const* const usage = ".tb run start <leader> <plan> [from step <N> | from leg <leg>] [until boss|step <N>|leg <leg>] [lead=player] | replan <leader> [from step <N> | from leg <leg>] [until boss|step <N>|leg <leg>] | prekill <leader> <plan> before <N> | stop <leader> [reason] | pause <leader> | resume <leader> | skip <leader> | status <leader|all> | events <leader> [since=<seq>] | decisions <leader|run> [since=<seq>] [limit=<n>] | list [<leader>] | mode <leader> | here [<leader>]";
    if (args.w.empty())
        return Fail(handler, args, "run", "missing-argument", usage);
    std::string const verb = Lower(args.w[0]);
    // Issue #139: `lead=player` (the opt-in player-led run) is taken out of a start's words; every other verb keeps its words as typed.
    std::vector<std::string> startWords = args.w;
    playerled::LeadWord const leadWord = verb == "start" ? playerled::TakeLeadWord(startWords) : playerled::LeadWord::None;
    if (leadWord == playerled::LeadWord::Bad)
        return Fail(handler, args, "run", "bad-argument", "lead= takes player or bot (once): .tb run start <tank> <plan> lead=player");

    // ---- syntax first: nothing is read or changed before the words are known to be well formed ----
    if (verb != "start" && verb != "replan" && verb != "prekill" && verb != "stop" && verb != "pause" && verb != "resume" && verb != "skip" && verb != "status" &&
        verb != "events" && verb != "decisions" && verb != "list" && verb != "mode" && verb != "here")
        return Fail(handler, args, "run", "unknown-verb", args.w[0]);
    // `.tb run list [<leader>]`: the loaded plans, and with a leader the legs of its run's plan. No run (and no leader) is needed.
    if (verb == "list")
    {
        if (args.w.size() > 2)
            return Fail(handler, args, "run", "unexpected-argument", args.w[2]);
        ai::DungeonPlanTable& table = ai::GetDungeonPlans();
        if (!table.Sealed())
            return Fail(handler, args, "run", "not-loaded", "the dungeon plans are not loaded");
        Reply reply(handler, args, "run");
        reply.Begin();
        std::vector<ai::DungeonPlan const*> plans = table.All();
        std::sort(plans.begin(), plans.end(), [](ai::DungeonPlan const* a, ai::DungeonPlan const* b) { return a->name < b->name; });
        for (ai::DungeonPlan const* plan : plans)
        {
            Rec line("plan");
            line.S("plan", plan->name).N("map", plan->map).N("legs", int64(LegsOf(*plan).size())).N("steps", int64(plan->steps.size()));
            reply.Line(line);
        }
        if (args.w.size() == 2)
            if (RunRec* named = RunByName(args.w[1]))
                if (named->run.plan)
                    for (uint8 leg : LegsOf(*named->run.plan))
                        reply.Line(LegRecord(*named->run.plan, leg));
        Rec end("run");
        end.S("verb", "list").N("plans", int64(plans.size()));
        reply.End(end);
        return true;
    }
    if (args.w.size() < 2 && verb != "here")
        return Fail(handler, args, "run", "missing-argument", usage);
    std::string const leaderName = args.w.size() > 1 ? args.w[1] : std::string();
    uint32 since = 0;
    bool haveSince = false;
    // #307: `limit=` of `.tb run decisions`, already clamped to the read path's
    // 1..200 (the default is the policy's kDefaultRows).
    int limit = DecisionCapture::kDefaultRows;
    bool haveLimit = false;
    std::string reason;
    uint32 prekillBefore = 0;   // `.tb run prekill ... before <N>`
    DungeonRun::StartFrom startFrom = DungeonRun::StartFrom::Beginning;
    std::string startFromValue;
    DungeonRun::UntilArgs untilArgs;
    std::string replanRest;     // `.tb run replan <leader> ...`: the words after the leader, `until` taken out (the start's own helpers read them)
    if (verb == "start")
    {
        if (startWords.size() < 3)
            return Fail(handler, args, "run", "missing-argument", ".tb run start <leader> <plan> [from step <N> | from leg <leg>] [lead=player]");
        // `from step <N>` (the step number the status line shows, from 0) or `from leg <number|name>`, the words and the resolution of
        // the Turtle `.bot run start ... from` (DungeonRun::ParseStartArgs).
        if (startWords.size() > 3)
        {
            std::string joined;
            for (size_t i = 2; i < startWords.size(); ++i)
                joined += (joined.empty() ? "" : " ") + Lower(startWords[i]);
            // `until boss|step N|leg L` first (any place after the plan): the rest is the plan and the placed start.
            untilArgs = DungeonRun::TakeUntil(joined);
            if (!untilArgs.ok)
                return Fail(handler, args, "run", "bad-until", "until takes boss, step <N> or leg <name|N>: .tb run start <leader> <plan> until boss");
            if (leadWord == playerled::LeadWord::Player && untilArgs.given)
                return Fail(handler, args, "run", "until-player", "until is for bot-led runs: a player-led run follows you");
            std::string const rest = untilArgs.rest;
            if (!rest.empty())
            {
                DungeonRun::StartArgs const parsed = DungeonRun::ParseStartArgs(rest);
                if (!parsed.ok || parsed.plan != Lower(startWords[2]))
                    return Fail(handler, args, "run", "unexpected-argument", startWords[3]);
                // A placed start (WC run 9: a short live proof starts at the failing leg) is bot-led only: `lead=player` is not
                // combined with it (RUN-KNOBS-139-NOTES.md, Part 2). `until` was already refused for it above.
                if (leadWord == playerled::LeadWord::Player && parsed.from != DungeonRun::StartFrom::Beginning)
                    return Fail(handler, args, "run", "unexpected-argument", startWords[3]);
                startFrom = parsed.from;
                startFromValue = parsed.value;
            }
        }
    }
    else if (verb == "stop")
    {
        for (size_t i = 2; i < args.w.size(); ++i)
            reason += (reason.empty() ? "" : " ") + args.w[i];
    }
    else if (verb == "events")
    {
        for (size_t i = 2; i < args.w.size(); ++i)
        {
            std::string const word = Lower(args.w[i]);
            if (word.compare(0, 6, "since=") != 0 || haveSince)
                return Fail(handler, args, "run", "unexpected-argument", args.w[i]);
            if (!ParseSeq(word.substr(6), since))
                return Fail(handler, args, "run", "bad-argument", "since= takes the number of an event (`.tb run events <leader>` shows them)");
            haveSince = true;
        }
    }
    else if (verb == "decisions")
    {
        for (size_t i = 2; i < args.w.size(); ++i)
        {
            std::string const word = Lower(args.w[i]);
            if (word.compare(0, 6, "since=") == 0 && !haveSince)
            {
                if (!ParseSeq(word.substr(6), since))
                    return Fail(handler, args, "run", "bad-argument", "since= takes the seq of a decision row (`.tb run decisions <leader>` shows them as seq=)");
                haveSince = true;
            }
            else if (word.compare(0, 6, "limit=") == 0 && !haveLimit)
            {
                std::string const value = word.substr(6);
                std::int64_t typed = 0;
                bool digits = !value.empty() && value.size() <= 9;
                for (char c : value)
                    if (!std::isdigit(static_cast<unsigned char>(c)))
                        digits = false;
                if (!digits)
                    return Fail(handler, args, "run", "bad-argument", "limit= takes a row count, 1 to 200 (the default is 50)");
                typed = std::strtoll(value.c_str(), nullptr, 10);
                limit = DecisionCapture::ClampRows(typed);
                haveLimit = true;
            }
            else
                return Fail(handler, args, "run", "unexpected-argument", args.w[i]);
        }
    }
    else if (verb == "prekill")
    {
        // A test setup that kills on the server is the console's and the administrator's: `.tb run` is GM-wide, this verb is not.
        if (handler->GetSession() && handler->GetSession()->GetSecurity() < SEC_ADMINISTRATOR)
            return Fail(handler, args, "run", "not-allowed", "prekill: admin only");
        if (args.w.size() < 4)
            return Fail(handler, args, "run", "missing-argument", ".tb run prekill <leader> <plan> before <N>");
        if (Lower(args.w[3]) != "before")
            return Fail(handler, args, "run", "unexpected-argument", args.w[3]);
        if (args.w.size() < 5)
            return Fail(handler, args, "run", "missing-argument", ".tb run prekill <leader> <plan> before <N>");
        if (args.w.size() > 5)
            return Fail(handler, args, "run", "unexpected-argument", args.w[5]);
        if (!ParseSeq(args.w[4], prekillBefore))
            return Fail(handler, args, "run", "bad-argument", "before takes the step number a start from step takes (0 to the plan's last step)");
    }
    else if (verb == "replan")
    {
        // The words after the leader are the start's own: `until ...` anywhere (TakeUntil), the rest for ParseStartArgs (given the run's plan
        // name in the handler, so a placed start reads exactly as `.tb run start` reads it). Nothing of the world is read here.
        std::string joined;
        for (size_t i = 2; i < args.w.size(); ++i)
            joined += (joined.empty() ? "" : " ") + Lower(args.w[i]);
        untilArgs = DungeonRun::TakeUntil(joined);
        if (!untilArgs.ok)
            return Fail(handler, args, "run", "bad-until", "until takes boss, step <N> or leg <name|N>: .tb run replan " + leaderName +
                " [from step <N>] until boss");
        replanRest = untilArgs.rest;
    }
    else if (args.w.size() > 2)
        return Fail(handler, args, "run", "unexpected-argument", args.w[2]);

    uint32 const nowMs = GameTime::GetGameTimeMS();

    // ---- start ----
    if (verb == "start")
    {
        Player* leader = FindOnline(leaderName);
        // The one start preflight (TbRun.cpp): the access rules, the loaded plans, the plan and its placed start step. The provider
        // calls the same function with no handler, so a script gets the console's checks and the console's codes.
        StartPreflight const check = PreflightStart(handler, leader, leaderName, startWords[2], startFrom, startFromValue, untilArgs);
        if (!check.code.empty())
            return Fail(handler, args, "run", check.code, check.detail);
        // `leader` is the tank bot either way; with `lead=player` the sender is the player who leads and walks (a bot-led run is the default, D1).
        StartOutcome started = leadWord == playerled::LeadWord::Player ? StartPlayerLedRun(SenderPlayer(handler), leader, check.plan, nowMs)
                                                                     : StartRun(leader, check.plan, nowMs, check.fromStep,
                                                                           check.untilStep, check.untilText);
        if (!started.code.empty())
            return Fail(handler, args, "run", started.code, started.detail);
        Rec end("run");
        end.S("verb", "start");
        if (!started.warn.empty())
            end.T("warn", started.warn);
        ReplyRun(handler, args, *started.rec, nowMs, end);
        return true;
    }

    // ---- status all ----
    if (verb == "status" && Lower(leaderName) == "all")
    {
        std::vector<RunRec*> const runs = All();
        Reply reply(handler, args, "run");
        reply.Begin();
        for (RunRec const* rec : runs)
            reply.Line(RunRecord(*rec, nowMs));
        Rec end("run");
        end.S("verb", "status").N("runs", int64(runs.size()));
        TickTotals const& tick = TickCost();
        FactsTotals const& facts = Totals();
        end.N("ticks", int64(tick.ticks)).N("tick_avg_us", tick.ticks ? int64(tick.totalUs / tick.ticks) : 0).N("tick_max_us", tick.maxUs);
        end.N("facts_reads", int64(facts.reads)).N("facts_avg_us", facts.reads ? int64(facts.totalUs / facts.reads) : 0).N("facts_max_us", facts.maxUs)
            .N("facts_unreadable", int64(facts.unreadable));
        // N6: the stand searches (once per request of the policy): ring points tested, navmesh queries, the worst single search.
        StandCost const& stands = StandTotals();
        end.N("stand_candidates", int64(stands.candidates)).N("stand_paths", int64(stands.pathQueries)).N("stand_max_us", stands.costUs);
        end.S("tuning", DungeonRun::IsDefault(DungeonRun::Tuning()) ? "default" : "custom");
        reply.End(end);
        return true;
    }

    // ---- mode: player-led or bot-led (a run is needed; no run answers no-run) ----
    if (verb == "mode")
    {
        if (args.w.size() > 2)
            return Fail(handler, args, "run", "unexpected-argument", args.w[2]);
        RunRec* found = RunByName(leaderName);
        Reply reply(handler, args, "run");
        reply.Begin();
        Rec line("run");
        line.S("lead", leaderName).S("mode", found ? (IsPlayerLed(*found) ? "player" : "bot") : "no-run");
        if (found)
            line.T("text", PlayerLed::ModeText(found->pl, true));
        reply.Line(line);
        Rec end("run");
        end.S("verb", "mode").S("lead", leaderName).B("run", found != nullptr);
        reply.End(end);
        return true;
    }
    // ---- here: the plan whose route passes nearest a character on its map (TB's `.bot run here`); a player-led run's commander first,
    // else the named bot, else the sender. ----
    if (verb == "here")
    {
        if (args.w.size() > 2)
            return Fail(handler, args, "run", "unexpected-argument", args.w[2]);
        Player* at = args.w.size() == 2 ? FindOnline(args.w[1]) : SenderPlayer(handler);
        if (args.w.size() == 2)
            if (RunRec* named = RunByName(args.w[1]))
                if (!named->commander.IsEmpty())
                    if (Player* commander = FindOnline(named->commanderName))
                        at = commander;
        if (!at || !at->IsInWorld())
            return Fail(handler, args, "run", "no-commander", ".tb run here takes a leader in the world, or type it in game");
        ai::DungeonPlanTable& table = ai::GetDungeonPlans();
        if (!table.Sealed())
            return Fail(handler, args, "run", "not-loaded", "the dungeon plans are not loaded");
        ai::DungeonPlan const* best = nullptr;
        float bestYd = 0.0f;
        for (ai::DungeonPlan const* plan : table.All())
        {
            if (plan->map != at->GetMapId())
                continue;
            for (ai::PlanStep const& step : plan->steps)
            {
                if (step.x == 0.0f && step.y == 0.0f && step.z == 0.0f)
                    continue;
                float const yd = at->GetDistance(step.x, step.y, step.z);
                if (!best || yd < bestYd)
                {
                    best = plan;
                    bestYd = yd;
                }
            }
        }
        Reply reply(handler, args, "run");
        reply.Begin();
        Rec line("here");
        line.S("bot", at->GetName()).N("map", at->GetMapId());
        if (best)
            line.S("plan", best->name).N("yd", int64(bestYd));
        reply.Line(line);
        Rec end("run");
        end.S("verb", "here").B("plan", best != nullptr);
        reply.End(end);
        return true;
    }

    // ---- prekill (test setup): kill the packs and bosses of the steps before a placed start ----
    if (verb == "prekill")
    {
        Player* leader = FindOnline(leaderName);
        // The same checks a start makes of the leader, its access and the plan (TbRun.cpp PreflightStart), with the
        // `from step N` words the placed start uses: the run that follows starts at that step.
        StartPreflight const check = PreflightStart(handler, leader, leaderName, args.w[2], DungeonRun::StartFrom::Step,
            std::to_string(prekillBefore), DungeonRun::UntilArgs());
        if (!check.code.empty())
            return Fail(handler, args, "run", check.code, check.detail);
        ai::DungeonPlan const* const plan = check.plan;
        if (!plan || check.fromStep >= plan->steps.size())
            return Fail(handler, args, "run", "no-step", args.w[4] + " is not a step of " + args.w[2] + " (.tb plan " + args.w[2] + " info)");
        // The step the run will start at, as the start's own preflight resolved it: a start inside a scripted event resolves
        // to the step that starts it. Every step strictly before that index is the prekill's, and the start step's own units
        // are never touched, whatever the raw `before <N>` word says.
        std::size_t const beforeStep = check.fromStep;
        // A prekill changes its own instance (the packs, bosses and doors of the instance it stands in), so a run in
        // another instance is no conflict (two parties on one box). A run owns the instance it was bound to at its start,
        // whether or not its leader still stands there (a paused run whose leader stepped out resumes there), and the one
        // its leader stands in now; a run whose leader is out of the world cannot say where it stands: it blocks.
        for (RunRec const* rec : All())
        {
            Player const* const other = ObjectAccessor::FindPlayer(rec->leader);
            bool const otherInWorld = other && other->IsInWorld();
            if (!PrekillBlockedByRun(Ended(*rec), otherInWorld, rec->instanceId,
                    otherInWorld ? other->GetMapId() : 0, otherInWorld ? other->GetInstanceId() : 0,
                    leader->GetMapId(), leader->GetInstanceId()))
                continue;
            return Fail(handler, args, "run", "already-running",
                rec->leader == leader->GetGUID()
                    ? "prekill: refused, " + rec->leaderName + " has an active run (.tb run stop " + rec->leaderName + " first)"
                    : "prekill: refused, " + rec->leaderName + " is running in this instance (.tb run stop " + rec->leaderName + " first)");
        }
        if (!LastStepUnitLoad().read)
            return Fail(handler, args, "run", "no-units", "ai_dungeon_step_unit was not read at boot (or is missing in the world database): the packs of the plan are not known");
        std::vector<StepUnit> const units = UnitsOfPlan(plan->name);
        if (units.empty())
            return Fail(handler, args, "run", "no-units", "the plan has no ai_dungeon_step_unit rows (a plan exported without --forever, or the rows were not read)");
        if (leader->GetMapId() != plan->map)
            return Fail(handler, args, "run", "wrong-map", leaderName + " is not on map " + std::to_string(plan->map) + " (the plan's map)");
        Map* const map = leader->GetMap();
        if (!map)
            return Fail(handler, args, "run", "wrong-map", leaderName + " is not in the world");
        std::shared_ptr<PlanCheck const> const held = CheckPlanOnMap(plan->name, map, false);
        // The spawns a row lists on this map, by the row's own entry and position: the one-to-one check binds a spawn that
        // two rows list to one of them, so it cannot say which spawn a later row owns.
        std::map<uint32, std::vector<SpawnRef>> spawnCache;
        SpawnLookup const spawnsOf = [&spawnCache, map](uint32 entry) -> std::vector<SpawnRef> const*
        {
            auto const hit = spawnCache.find(entry);
            if (hit != spawnCache.end())
                return &hit->second;
            return &(spawnCache[entry] = SpawnsOfEntryOnMap(map, entry));
        };
        // The encounter of a creature: the plan boss step's group when the plan lists it as a boss (its own creature or one of
        // its entries), else the instance's own encounter of its boss AI (both Twin Emperors). Trash has none.
        EncounterLookup const encounterOf = [plan, map](uint32 spawnId, uint32 entry) -> std::uint64_t
        {
            if (ai::GetDungeonPlans().IsBossEntry(plan->map, entry))
                if (std::uint64_t const key = PrekillPlanRowEncounterKey(*plan, entry))
                    return key;
            if (Creature* creature = spawnId ? map->GetCreatureBySpawnId(spawnId) : nullptr)
                if (std::uint64_t const key = InstanceEncounterKey(creature))
                    return key;
            return 0;
        };
        // A raid is a map of bosses the run cannot get back, and its linked bosses sit in different rows (the Twin
        // Emperors), so a row of one cannot protect the other: on a raid map every creature that is a boss is left alive
        // (a plan boss row or one of its entries, a rank boss, the dungeon-boss flag) and only the other trash before the
        // start is killed. A 5-man keeps the per-encounter rule: its bosses are the plan's own steps, which the rows name.
        bool const raid = map->IsRaid();
        BossLookup bossOf;
        if (raid)
            bossOf = [plan, map](uint32 spawnId, uint32 entry) -> bool
            {
                if (PrekillPlanRowEncounterKey(*plan, entry) || ai::GetDungeonPlans().IsBossEntry(plan->map, entry))
                    return true;
                Creature const* const creature = spawnId ? map->GetCreatureBySpawnId(spawnId) : nullptr;
                return creature && (creature->IsDungeonBoss() || creature->isWorldBoss());
            };
        // The grids of every row the command reads are loaded before the selection: the rows before the start it may kill
        // and the rows at or after it that protect them. A creature's encounter is the instance's own boss AI, known only
        // while the map holds the creature, so selecting first would record an unloaded target without the encounter a
        // later row protects it by and then kill it through the single-creature path; loading last would leave a pack in
        // a grid nobody loaded for the run to walk into.
        // The door rows are read the same way: their objects are opened after the kills, and an unloaded grid would read a
        // door the segment needs open as missing.
        PrekillDoors const doors = PrekillDoorsToOpen(*plan, beforeStep);
        std::set<std::uint32_t> const readSpawns = PrekillSpawnsToRead(*plan, units, *held, spawnsOf, beforeStep);
        std::vector<PrekillMissingSpawn> missing;
        for (std::uint32_t const spawnId : readSpawns)
        {
            if (map->GetCreatureBySpawnId(spawnId))
                continue;
            CreatureData const* const data = sObjectMgr->GetCreatureData(spawnId);
            if (!data)
                continue;   // no spawn point to load: its row still reads `not loaded`
            missing.push_back(PrekillMissingSpawn{ data->spawnPoint.GetPositionX(), data->spawnPoint.GetPositionY(),
                map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime() });
        }
        for (PrekillDoorRow const& door : doors.rows)
            if (!doors.protectedEntries.count(door.entry))
                missing.push_back(PrekillMissingSpawn{ door.x, door.y, false });
        PrekillGridCellOf const cellOf = [](float x, float y)
        {
            GridCoord const cell = Trinity::ComputeGridCoord(x, y);
            return PrekillGridCell{ cell.x_coord, cell.y_coord };
        };
        std::vector<PrekillGridLoad> const grids = PrekillGridsToLoad(missing, cellOf);
        uint32 gridsLoaded = 0;
        for (PrekillGridLoad const& grid : grids)
            if (!map->IsGridLoaded(grid.x, grid.y))
            {
                map->LoadGrid(grid.x, grid.y);
                ++gridsLoaded;
            }
        // The spawns the command kills: exactly the unit rows of the pull (a stand pull included) and boss steps before
        // the start step, minus a spawn a later row also lists, and minus every creature of an encounter a later row lists
        // (a linked death would reach the creature the run still meets). Nothing is inferred from the pack data: a member
        // without a row of its own stays alive.
        PrekillSelection const selection = SelectPrekillTargets(*plan, units, *held, spawnsOf, encounterOf, beforeStep, bossOf);
        // A row bound to one member of a spawn pool can have no creature at its spawn id after the load: the core's grid
        // loader skips every spawn its pool did not pick. The pool's pick stands at the same point, so the kill loop kills
        // that live stand-in instead; a creature the run still meets is protected by its spawn id or by its point.
        std::vector<PrekillPoolCandidate> loaded;
        for (auto const& loadedEntry : map->GetCreatureBySpawnIdStore())
            if (Creature* const creature = loadedEntry.second)
            {
                uint32 const loadedSpawnId = uint32(loadedEntry.first);
                CreatureData const* const data = sObjectMgr->GetCreatureData(loadedSpawnId);
                if (data && data->poolId)
                    loaded.push_back(PrekillPoolCandidate{ loadedSpawnId, data->poolId, data->spawnPoint.GetPositionX(),
                        data->spawnPoint.GetPositionY(), data->spawnPoint.GetPositionZ(), creature->IsAlive() });
            }
        std::vector<std::array<float, 3>> protectedPoints;
        for (uint32 const spawnId : selection.later)
            if (CreatureData const* const data = sObjectMgr->GetCreatureData(spawnId))
                protectedPoints.push_back({ data->spawnPoint.GetPositionX(), data->spawnPoint.GetPositionY(), data->spawnPoint.GetPositionZ() });
        uint32 notLoaded = selection.notLoaded, keptForRun = uint32(selection.kept.size()), encounterLater = selection.encounterLater;
        uint32 raidBoss = selection.raidBoss;
        uint32 killed = 0, alreadyDead = 0, skippedCombat = 0;
        uint32 poolStandIns = 0, pooledOut = 0;
        std::set<uint32> usedStandIns;
        PrekillEncounterClaims claims(raid);
        for (PrekillTarget const& target : selection.targets)
        {
            // A 5-man decides an encounter whole once: a row of one already killed or skipped is left alone. A row the map
            // could not read decides nothing (it returns below without a claim), so a later row of the encounter still acts.
            if (!claims.Acts(target.encounter))
                continue;   // the encounter's creatures went with the row of it that decided them
            uint32 const spawnId = target.spawnId;
            Creature* const creature = map->GetCreatureBySpawnId(spawnId);
            if (!creature)
            {
                if (map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime())
                    ++alreadyDead;   // dead, its body gone: the respawn is pending
                else if (CreatureData const* const data = sObjectMgr->GetCreatureData(spawnId); data && data->poolId)
                {
                    // The row bound a pool alternate the pool did not pick: kill the live member of that pool at its point.
                    PrekillPoolPick const pick = PrekillPoolStandIn(data->poolId, data->spawnPoint.GetPositionX(),
                        data->spawnPoint.GetPositionY(), data->spawnPoint.GetPositionZ(), loaded, selection.later, protectedPoints);
                    if (pick.kept)
                        ++keptForRun;   // the creature at that spot is the run's own
                    else if (!pick.spawnId || usedStandIns.count(pick.spawnId))
                        ++pooledOut;    // no live member at the spot, or it was already taken by another row
                    else
                    {
                        Creature* const standIn = map->GetCreatureBySpawnId(pick.spawnId);
                        if (!standIn)
                            ++pooledOut;
                        else if (!standIn->IsAlive())
                            ++alreadyDead;
                        else if (bossOf && bossOf(pick.spawnId, standIn->GetEntry()))
                            ++raidBoss;   // a raid's boss is left for the run or the operator
                        else if (target.encounter || encounterOf(pick.spawnId, standIn->GetEntry()))
                            ++pooledOut;   // a boss-linked creature is not the test setup's to take
                        else
                        {
                            usedStandIns.insert(pick.spawnId);
                            Unit::Kill(standIn, standIn, false);
                            if (standIn->IsAlive())
                                ++alreadyDead;   // the kill did not take (a script that holds the unit at 0 hp)
                            else
                            {
                                ++killed;
                                ++poolStandIns;
                            }
                        }
                    }
                }
                else
                    ++notLoaded;     // not spawned now (unloaded or never loaded): unread, never dead
                continue;            // no decision for its encounter
            }
            if (!creature->IsAlive())
            {
                ++alreadyDead;
                continue;            // no decision for its encounter
            }
            // A boss the row's entry did not name as one (no boss row, no dungeon-boss flag) is still a boss once it is
            // loaded: a raid leaves it alive.
            if (raid && bossOf(spawnId, target.entry))
            {
                ++raidBoss;
                continue;
            }
            // A fight in progress is not the test setup's to take, whoever the creature fights: it is left as it stands,
            // and for an encounter the claim below leaves all of it.
            if (creature->IsInCombat())
                ++skippedCombat;
            // A raid kills the row's own creature alone: expanding a row to its encounter could take a boss (the linked
            // twins), and the trash those rows name is what the start would walk into.
            else if (!target.encounter || raid)
            {
                // As `.die`: the victim is its own killer, so no tapper is paid (no loot, XP, reputation or honor) and
                // the death scripts still run. Durability is the core's player-only concern.
                Unit::Kill(creature, creature, false);
                if (creature->IsAlive())
                    ++alreadyDead;   // the kill did not take (a script that holds the unit at 0 hp): it is not loaded for the run either
                else
                    ++killed;
            }
            else
            {
                // An encounter goes whole: a kill of one creature runs its death scripts, and a linked death (the Twin
                // Emperors) would take a creature no row here lists. Every living creature of it dies through the same path,
                // so the instance's boss state and its doors follow as in a real kill.
                std::vector<Creature*> const members = EncounterCreatures(map, creature);
                bool fight = false;
                for (Creature* member : members)
                    if (member->IsAlive() && member->IsInCombat())
                        fight = true;
                // The encounter key alone cannot say it: a plan-named boss reads its plan step's key there and an unlisted
                // member of the same core encounter reads the instance's own key, so the two never meet. A member a row
                // at or after the start lists is the run's, and killing the group would take it.
                bool held = false;
                for (Creature* member : members)
                    if (selection.later.count(uint32(member->GetSpawnId())))
                        held = true;
                if (fight)
                    ++skippedCombat;
                else if (held)
                    ++encounterLater;
                else
                {
                    std::vector<Creature*> alive;
                    for (Creature* member : members)
                        if (member->IsAlive())
                            alive.push_back(member);
                    for (Creature* member : alive)
                        if (member->IsAlive())
                            Unit::Kill(member, member, false);
                    for (Creature* member : alive)
                    {
                        if (!member->IsAlive())
                            ++killed;   // a linked death (the other emperor) counts with the kill that ran it
                        else
                            ++alreadyDead;   // the kill did not take (a script that holds the unit at 0 hp): not loaded for the run either
                    }
                }
            }
            // Every path that reaches here decided the encounter: killed or skipped whole.
            claims.Claim(target.encounter);
        }
        // ---- the doors the earlier rows would open ----
        // A segment start has no pack left to clear, but a door an earlier row opens stays shut (Dire Maul East's
        // Conservatory is opened only by Ironbark's gossip row before the start). Each door row before the start is set to
        // the state the plan's own wait_object row expects through the core's GM state, on the leader's own instance; a door
        // a row at or after the start still uses is never touched, and neither is one whose lock asks for a key or a skill.
        uint32 doorsOpened = 0, doorRowsSkipped = 0;
        std::string doorSkips;
        std::set<uint32> doorsDone;
        for (PrekillDoorRow const& row : doors.rows)
        {
            if (doorsDone.count(row.entry))
                continue;   // another row of the same object already brought it to its state
            std::string why;
            GameObject* go = nullptr;
            if (doors.protectedEntries.count(row.entry))
                why = "a row at or after the start uses it";
            else if (row.state != 1 && row.state != 2)
                why = "its row wants it closed";
            else if (!(go = FindGameObjectNear(map, row.entry, row.x, row.y, row.z, row.radius)))
                why = "not found on the instance";
            else if (go->GetGoType() != GAMEOBJECT_TYPE_DOOR && go->GetGoType() != GAMEOBJECT_TYPE_BUTTON)
                why = "not a door or a lever";
            else if (std::string const gate = ObjectLockGate(go); !gate.empty())
                why = gate;
            else
            {
                // The plan's state as the core's: 1 active (a door open), 2 the alternative open (a door a blast holds).
                GOState const wantedState = row.state == 2 ? GO_STATE_DESTROYED : GO_STATE_ACTIVE;
                if (go->GetGoState() != wantedState)
                    go->SetGoState(wantedState);
                if (go->GetGoState() == wantedState)
                    doorsDone.insert(row.entry);
                else
                    why = "the state did not take";
            }
            if (why.empty())
                ++doorsOpened;
            else
            {
                ++doorRowsSkipped;
                doorSkips += (doorSkips.empty() ? "" : "; ") + (row.label.empty()
                    ? std::string(ai::PlanStepKindName(row.kind)) + " row" : row.label) +
                    " (object " + std::to_string(row.entry) + ", step " + std::to_string(row.leg) + "/" +
                    std::to_string(row.seq) + "): " + why;
            }
        }
        handler->PSendSysMessage("prekill: plan %s before step %zu: killed %u of %u (skipped: in combat %u, encounter later %u, raid boss %u, not loaded %u, grids loaded %u, pool stand-ins %u, pooled out %u, already dead %u, kept for the run %u), doors opened %u, door rows skipped %u",
            plan->name.c_str(), beforeStep, killed,
            killed + skippedCombat + encounterLater + raidBoss + notLoaded + alreadyDead + keptForRun + pooledOut,
            skippedCombat, encounterLater, raidBoss, notLoaded, gridsLoaded, poolStandIns, pooledOut, alreadyDead, keptForRun,
            doorsOpened, doorRowsSkipped);
        if (!doorSkips.empty())
            handler->PSendSysMessage("prekill: door rows skipped: %s", doorSkips.c_str());
        return true;
    }

    // ---- the verbs that name an existing run ----
    RunRec* rec = verb == "decisions" ? RunByArg(leaderName) : RunByName(leaderName);
    // #318: a finished run whose record is gone (its leader left the world
    // removes it) stays readable through the capture's kept window.
    DecisionCaptureRegistry::FinishedRun finished;
    bool const finishedOnly = !rec && verb == "decisions" &&
        DecisionCaptureService::Instance().FindFinished(leaderName, finished);
    if (!rec && !finishedOnly)
    {
        // #307 keeps its own message: the word may be a run id, not a name.
        if (verb == "decisions")
            return Fail(handler, args, "run", "no-run", leaderName + " is not a leader with a run or a run id (.tb run status all shows both; .tb run start <leader> <plan>)");
        return Fail(handler, args, "run", "no-run", leaderName + " has no run (.tb run start " + leaderName + " <plan>; .tb run status all)");
    }

    // ---- decisions (#307): the read path over the capture the run's tick writes ----
    if (verb == "decisions")
    {
        // The leader's guid, from the run record or (a removed record) from the
        // character cache by the name the kept window stored. The cache's guid
        // must be the character the window belongs to, or the name is refused
        // rather than read with an empty guid (which the access check allows).
        ObjectGuid leader;
        if (rec)
            leader = rec->leader;
        else
        {
            leader = sCharacterCache ? sCharacterCache->GetCharacterGuidByName(finished.leaderName) : ObjectGuid();
            if (leader.IsEmpty() || CaptureKey(leader) != finished.leaderRaw)
                return Fail(handler, args, "run", "no-run", leaderName + " has no run and no readable finished capture (.tb run status all shows the runs)");
        }
        std::uint64_t const captureKey = rec ? CaptureKey(rec->leader) : finished.leaderRaw;
        // #318: a kept window is authorized against the ownership scope frozen
        // when the run started. The live check derives it from the leader's
        // current commander and party, which are gone once the leader left the
        // world, so it would allow an unrelated reader; a live capture keeps
        // that live check unchanged.
        DecisionCapture::AccessScope frozen;
        bool const frozenRows = DecisionCaptureService::Instance().FinishedScope(captureKey, frozen);
        // The same shared check the run's controlling verbs use (console, a GM,
        // the run's owner or observer): a reader may not see more than the run.
        std::string code, detail;
        bool const allowed = frozenRows ? h3::CheckFinishedRunAccess(handler, frozen, code, detail)
                                        : h3::CheckRunObserverAccess(handler, leader, code, detail);
        if (!allowed)
            return Fail(handler, args, "run", code, detail);
        // The capture's own toggle is the feature's: no second key, and off is
        // a refusal that names it.
        if (!DecisionCaptureService::Instance().Enabled())
            return Fail(handler, args, "run", "capture-off", "the decision capture is off: AiPlayerbot.DecisionCapture.Enabled = 0 (set it to 1 and restart the server: the keys are read when the config loads)");
        // A player-led run asks for no capture at all (TbRun.h, Create): say
        // that, rather than a capture that never had a row.
        if (rec && IsPlayerLed(*rec))
            return Fail(handler, args, "run", "no-capture", "this is a player-led run: the capture records the leader policy's ticks, and a player-led run does not tick it (a bot-led run does)");
        DecisionCapture::RowLog const* rows = DecisionCaptureService::Instance().Rows(captureKey);
        if (!rows)
        {
            std::string const& captureError = DecisionCaptureService::Instance().lastError();
            return Fail(handler, args, "run", "no-capture", captureError.empty()
                ? std::string("this run has no decision rows to read: a player-led run is not captured, and a finished run's rows are kept for AiPlayerbot.DecisionCapture.LastRunMinutes after it ends (0 = not at all), until the leader's next run; the capture folder keeps them")
                : "the capture could not start: " + captureError);
        }
        DecisionCapture::Page const page = DecisionCapture::Select(rows->Rows(), since, std::size_t(limit));
        std::uint32_t const runId = rec ? rec->runId : finished.runId;
        std::string const leadName = rec ? rec->leaderName : finished.leaderName;
        std::string const planName = rec ? rec->planName : finished.planName;
        bool const ended = frozenRows;
        Reply reply(handler, args, "run");
        reply.Begin();
        {
            // The one header line: which capture, how many rows, and the cursor.
            // #318: `ended=yes` says the rows are the most recent finished
            // run's window, not a live capture's.
            Rec head("decisions");
            head.N("run", int64(runId)).S("lead", leadName).S("plan", planName)
                .S("capture", DecisionCaptureService::Instance().CaptureId(captureKey))
                .N("count", int64(page.count)).N("since", int64(since)).N("next", int64(page.next)).B("more", page.more);
            if (ended)
                head.B("ended", true);
            reply.Line(head);
        }
        // One row per line, oldest first, the keys in one fixed order
        // (docs/play/dungeon-run-leader.md): the row is never split over
        // continuation lines, a long value is cut and the row says trunc=yes.
        for (std::size_t i = 0; i < page.count; ++i)
        {
            DecisionCapture::Row const& row = rows->Rows()[page.first + i];
            Rec out("decision");
            out.N("seq", int64(row.seq)).N("t", int64(row.unixMs)).N("dt", int64(row.dtMs))
                .S("state", DungeonRun::StateName(static_cast<DungeonRun::State>(row.state)))
                .S("phase", DungeonRun::PhaseName(static_cast<DungeonRun::Phase>(row.phase)))
                .N("step", int64(row.step))
                .S("record", DecisionCapture::RecordName(row.record));
            for (DecisionCapture::TextField const& field : DecisionCapture::TextFields(row))
                out.T(field.key, *field.value, DecisionCapture::kRowTextBytes);
            reply.Line(out);
        }
        Rec end("run");
        end.S("verb", "decisions").N("run", int64(runId)).N("count", int64(page.count))
            .N("next", int64(page.next)).B("more", page.more);
        reply.End(end);
        return true;
    }

    if (verb == "status")
    {
        Rec end("run");
        end.S("verb", "status");
        ReplyRun(handler, args, *rec, nowMs, end);
        return true;
    }
    if (verb == "events")
    {
        Reply reply(handler, args, "run");
        reply.Begin();
        for (RunEvent const& event : rec->events)
            if (event.seq > since)
                reply.Line(EventRecord(event));
        Rec end("run");
        end.S("verb", "events").S("lead", rec->leaderName);
        if (!rec->events.empty())
            end.N("oldest", rec->events.front().seq);
        if (rec->eventSeq)
            end.N("last", rec->eventSeq);
        reply.End(end);
        return true;
    }
    // One preflight for every verb that changes an existing run (stop, pause, resume, skip, replan): no-run or the leader's access rule.
    std::string code, detail;
    if (!PreflightRunControl(handler, rec, leaderName, code, detail))
        return Fail(handler, args, "run", code, detail);
    // ---- replan: stop, swap the plan rows, start again at step N where the party stands (never a teleport) ----
    if (verb == "replan")
    {
        // The placed start's words, read against the run's own plan name: ParseStartArgs and the start's preflight are the ones `.tb run start`
        // uses, so `from step N` means exactly what it means there.
        DungeonRun::StartArgs const parsed = DungeonRun::ParseStartArgs(Lower(rec->planName) + (replanRest.empty() ? "" : " " + replanRest));
        if (!parsed.ok)
            return Fail(handler, args, "run", "unexpected-argument", args.w.size() > 2 ? args.w[2] : replanRest);
        ReplanPreflight const may = PreflightReplan(rec);
        if (!may.code.empty())
            return Fail(handler, args, "run", may.code, may.detail);
        // No `from`: the step the run stands on. The reload may move that row, so the old list's size and the row's (leg, seq) are kept before the
        // stop replaces the record's plan and index.
        size_t const requested = rec->run.step;
        std::size_t const oldSize = rec->run.plan ? rec->run.plan->steps.size() : 0;
        std::uint8_t const oldLeg = rec->run.plan && requested < oldSize ? rec->run.plan->steps[requested].leg : 0;
        std::uint16_t const oldSeq = rec->run.plan && requested < oldSize ? rec->run.plan->steps[requested].seq : 0;
        if (!Ended(*rec))
        {
            StopOutcome const stopped = StopRun(*rec, nowMs, "replan");
            if (!stopped.code.empty())
                return Fail(handler, args, "run", stopped.code, stopped.detail);
            // The in-combat check above reads the same flags in the same call, so the party release never waits here; a start over a record whose
            // release still waited would remove the record and pay that release in the fight.
            if (stopped.pending)
                return Fail(handler, args, "run", "in-combat", "the stop's party release is waiting for the fight: replan again once it is over");
        }
        // The swap installs the one unit table every run reads: with another live run it may only install the rows already in place (`may.unitKeeper`).
        PlanSwap const swap = ReloadPlansNow(may.unitKeeper);
        if (!swap.swapped)
        {
            // Nothing was swapped: the run stays stopped, the operator fixes the rows and types replan again.
            Rec end("run");
            end.S("verb", "replan").B("swapped", false).B("restarted", false).T("why", swap.why);
            ReplyRun(handler, args, *rec, nowMs, end);
            handler->SetSentErrorMessage(true);
            return true;
        }
        // The swap stands from here on: a refused start leaves the run stopped on the new rows and names why.
        auto const notRestarted = [&](char const* startCode, std::string const& why, RunRec const& shown)
        {
            Rec end("run");
            end.S("verb", "replan").B("swapped", true).N("changes", int64(swap.changes)).B("restarted", false).S("code", startCode).T("why", why);
            ReplyRun(handler, args, shown, nowMs, end);
            handler->SetSentErrorMessage(true);
            return true;
        };
        ai::DungeonPlan const* plan = FindPlan(ai::GetDungeonPlans(), rec->planName);
        if (!plan || plan->steps.empty())
            return notRestarted("no-plan", rec->planName + " is not a loaded plan with steps after the reload", *rec);
        bool const placed = parsed.from != DungeonRun::StartFrom::Beginning;
        std::size_t current = requested;
        if (!placed)
        {
            // No `from`: restart the row, not the index. A changed list size, or a missing (leg, seq), would restart at another step and report a
            // success for a route the party never walked.
            std::vector<replanpolicy::StepKey> steps;
            steps.reserve(plan->steps.size());
            for (ai::PlanStep const& step : plan->steps)
                steps.push_back(replanpolicy::StepKey{ step.leg, step.seq });
            replanpolicy::RestartStep const settled = replanpolicy::DefaultRestartStep(steps, oldSize, replanpolicy::StepKey{ oldLeg, oldSeq });
            if (settled.code[0] != '\0')
                return notRestarted(settled.code, "the reload changed the step list: pass from step " + std::to_string(requested) + " or from leg " +
                    std::to_string(int(oldLeg)), *rec);
            current = settled.index;
        }
        DungeonRun::StartFrom const from = placed ? parsed.from : DungeonRun::StartFrom::Step;
        std::string const fromValue = placed ? parsed.value : std::to_string(current);
        // The start's own preflight against the NEW table (the access rules, the plan, the step N), then the start: it removes the ended record and
        // binds the party. `rec` is gone after StartRun; a refused start replies from the copy taken before it.
        Player* const leader = FindOnline(leaderName);
        StartPreflight const check = PreflightStart(handler, leader, rec->leaderName, rec->planName, from, fromValue, untilArgs);
        if (!check.code.empty())
            return notRestarted(check.code.c_str(), check.detail, *rec);
        RunRec const replyRec = *rec;
        StartOutcome const started = StartRun(leader, check.plan, nowMs, check.fromStep, check.untilStep, check.untilText);
        if (!started.code.empty())
            return notRestarted(started.code.c_str(), started.detail, replyRec);
        NoteReplan(*started.rec, nowMs, int32(check.fromStep), "plan rows reloaded: " + std::to_string(swap.changes) + " changes; restarted at step " +
            std::to_string(check.fromStep));
        Rec end("run");
        end.S("verb", "replan").B("swapped", true).N("changes", int64(swap.changes)).B("restarted", true);
        if (!started.warn.empty())
            end.T("warn", started.warn);
        ReplyRun(handler, args, *started.rec, nowMs, end);
        return true;
    }
    if (verb == "skip")
    {
        SkipOutcome const skipped = SkipRun(*rec, nowMs);
        if (!skipped.code.empty())
            return Fail(handler, args, "run", skipped.code, skipped.detail);
        Rec end("run");
        end.S("verb", "skip");
        ReplyRun(handler, args, *rec, nowMs, end);
        return true;
    }
    if (verb == "stop")
    {
        StopOutcome const stopped = StopRun(*rec, nowMs, reason.empty() ? std::string("by .tb run stop") : reason);
        if (!stopped.code.empty())
            return Fail(handler, args, "run", stopped.code, stopped.detail);
        Rec end("run");
        end.S("verb", "stop").B("pending", stopped.pending);
        if (!stopped.pending)
            end.N("stayed", stopped.stayed);
        ReplyRun(handler, args, *rec, nowMs, end);
        return true;
    }
    StateOutcome const changed = verb == "pause" ? PauseRun(*rec, nowMs) : ResumeRun(*rec, nowMs);
    if (!changed.code.empty())
        return Fail(handler, args, "run", changed.code, changed.detail);
    Rec end("run");
    end.S("verb", verb);
    ReplyRun(handler, args, *rec, nowMs, end);
    return true;
}
}
}

#else

namespace TortoiseBots
{
namespace run
{
namespace
{
std::string TokenOf(std::string_view tail)
{
    size_t end = tail.size();
    while (end > 0 && std::isspace(static_cast<unsigned char>(tail[end - 1])))
        --end;
    size_t start = end;
    while (start > 0 && !std::isspace(static_cast<unsigned char>(tail[start - 1])))
        --start;
    std::string_view const word = tail.substr(start, end - start);
    if (word.size() < 2 || word.size() > 33 || word[0] != '#')
        return {};
    for (size_t i = 1; i < word.size(); ++i)
    {
        char const c = word[i];
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '.' && c != ':' && c != '-')
            return {};
    }
    return std::string(word);
}
}

// The default (option-OFF) build: the same refusal the slice-3, slice-4 and `.tb plan` stubs give.
bool HandleRun(ChatHandler* handler, Trinity::ChatCommands::Tail args)
{
    static char const* const text = "the engine is not built in (this build has no group-fight commands)";
    std::string msg;
    for (char const* c = text; *c; ++c)
    {
        unsigned char const u = static_cast<unsigned char>(*c);
        if (std::isalnum(u) || u == '.' || u == '_' || u == '-')
            msg += *c;
        else
        {
            static char const* const hex = "0123456789ABCDEF";
            msg += '%';
            msg += hex[u >> 4];
            msg += hex[u & 15];
        }
    }
    std::string line = "error code=engine-not-built cmd=run msg=" + msg;
    std::string const token = TokenOf(std::string_view(args));
    if (!token.empty())
        line += " " + token;
    handler->SendSysMessage(line);
    handler->SetSentErrorMessage(true);
    return false;
}
}
}

#endif
