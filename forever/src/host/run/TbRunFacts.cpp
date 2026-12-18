// Slice 6, package F6 (facts): see TbRunFacts.h and forever/docs/RUN-S6-F-NOTES.md. Built with TORTOISEBOTS_SLICE1 only.
//
// Every fact is read on the world thread from the core's public API (the file:line of each group is in the notes, section 3). The decisions about
// the numbers are in TbRunFactsPure.h (run by forever/tools/test_run_facts.cpp); this file only asks the world and fills the plain structs.
#include "host/TbCoreGlue.h"
#include "host/TbPerfGuard.h"
#include "host/run/TbRunFacts.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1


#include "host/run/TbPlanUnits.h"
#include "host/run/TbRun.h"
#include "ai/playerbot/DungeonPlanMgr.h"
#include "host/run/TbRunDirectJoin.h"
#include "host/run/TbRunFactsPure.h"
#include "host/run/TbRunHurtLog.h"
#include "host/run/TbRunLiquid.h"
#include "host/run/TbRunNavProbe.h"
#include "host/run/TbRunWipeNotePure.h"
#include "playerbot/policy/move/BotSwimPolicy.h"
#include "slice/SliceHybridPolicy.h"
#include "host/run/TbRunTasks.h"

#include <chrono>
#include <algorithm>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_set>

#include "Corpse.h"
#include "CreatureData.h"
#include "CreatureGroups.h"
#include "DB2Stores.h"
#include "GameTime.h"
#include "Group.h"
#include "Loot.h"
#include "Map.h"
#include "MapManager.h"
#include "MotionMaster.h"
#include "InstanceScript.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Player.h"
#include "PathGenerator.h"
#include "SmartScriptMgr.h"
#include "Unit.h"
#include "WaypointManager.h"
#include "World.h"

#include "TbBotMgr.h"
#include "host/TbH3.h"
#include "host/TbSpellHelpers.h"
#include "host/TbUnitHelpers.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/PullAggroEstimatePolicy.h"
#include "playerbot/MoveFailNotePolicy.h"
#include "playerbot/CharmYieldPolicy.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/WorldPosition.h"
#include "runtime/MemberParticipationPolicy.h"
#include "runtime/RezHoldPolicy.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/strategy/generic/PullStrategy.h"
#include "playerbot/strategy/values/LastMovementValue.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "runtime/RemoteCommanderPolicy.h"
#include "PlayerbotAIStorage.h"
#include "runtime/DungeonRunPolicy.h"

namespace TortoiseBots
{
namespace run
{
namespace
{
using DungeonRun::Facts;
using DungeonRun::MemberFact;
using DungeonRun::UnitFact;
namespace fx = facts;

// ---- per-run reader state: guid handles, the move probe cache and the members' participation clocks. Never a pointer to a world object. ----
struct CcKnownRead
{
    uint32 atMs = 0;
    uint32 cc = 0;
};

// A member's own way back to the lead bot (MemberFact::pathToLead/pathLenYd/pathLeadKind), read for a member more than
// DungeonRun::kFellDeepDzYd below the lead bot: which kind of answer the navmesh gave (DungeonRun::NavWay), and how long
// the route is when one reaches. Kept for DungeonRun::kFellWayReadMs, and only for the end points it was read at
// (kFellWayMoveYd, the map and the copy too): a read taken before either end moved somewhere a route reaches the member
// never decides a teleport (FellProven).
struct MemberWayRead
{
    uint32 atMs = 0;
    DungeonRun::NavWay kind = DungeonRun::NavWay::Unread;
    float pathLenYd = 0.0f;
    float botX = 0.0f, botY = 0.0f, botZ = 0.0f;
    float leadX = 0.0f, leadY = 0.0f, leadZ = 0.0f;
    uint32 mapId = 0;
    uint32 instanceId = 0;
    fx::OffMeshSeen offMesh; // the first off-mesh sighting: a fall is confirmed by a second read at the same spot (ConfirmOffMesh)
};

struct RunState
{
    fx::HandleTable<ObjectGuid> handles;
    DungeonRun::MoveProbeCache moveProbe;
    std::map<ObjectGuid, DungeonRun::ParticipationClock> participation;
    std::map<ObjectGuid, CcKnownRead> ccKnown;  // the run cc families a bot's class knows, at most once per 5 s a bot
    std::map<ObjectGuid, MemberWayRead> memberWay; // a deep-below member's path to the lead bot, at most once per 5 s
    // A patrolling walker's lap by its spawn id (0: no path read), read once per spawn per run (PatrolLapMs, #1028): the
    // stand pull reads it every tick while it waits, and the path, its delays and its script pauses do not change.
    std::map<uint64, uint32> patrolLaps; // (spawn id << 32 | path id) -> lap ms: a path change is a new key
};

constexpr size_t kMaxStates = 64;

std::map<ObjectGuid, RunState>& States()
{
    static std::map<ObjectGuid, RunState> states;
    return states;
}

RunState& StateOf(ObjectGuid leader)
{
    auto& states = States();
    if (states.size() >= kMaxStates && !states.count(leader))
        states.erase(states.begin());       // a run that was never forgotten: the oldest key goes (its handles then resolve to "gone")
    return states[leader];
}

FactsTotals& TotalsRw()
{
    static FactsTotals totals;
    return totals;
}

// One read's context: the lead, the map, the clock and the counters. Lives on the stack of ReadFacts.
struct Ctx
{
    Player* lead = nullptr;
    Map* map = nullptr;
    RunRec* rec = nullptr;
    RunState* state = nullptr;
    Player* judge = nullptr;        // whose attack rules say "the group can attack it" (the lead, else a living member on its map)
    uint32 nowMs = 0;
    FactsReport* report = nullptr;
    FactsReport local;              // used when the caller passed none
    FactsReport& R() { return report ? *report : local; }
    bool autoCc = false;            // AiPlayerbot.DungeonRunAutoCc this tick: the families the run reads beyond Polymorph
    std::unordered_set<ObjectGuid> partyGuids;      // all group members (bots and humans) and their pets
    std::vector<Player*> partyPlayers;              // living group members in the world on the lead's map
    std::vector<Player*> bots;                      // living bots in the world on the lead's map (lead first)
    fx::LeadObs lo;                                 // the lead's own facts, written by ReadLead and ReadGuard, applied once

    uint64 H(ObjectGuid guid) { return state->handles.Handle(guid, nowMs); }
};

void NotKnownField(Ctx& c, char const* field)
{
    if (c.report)
        c.report->notKnown.push_back(field);
}

float DistanceTo(WorldObject const* object, float x, float y, float z)
{
    return ai::PlanDistance(object->GetPositionX(), object->GetPositionY(), object->GetPositionZ(), x, y, z);
}

bool IsStealthed(Unit const* unit)
{
    return unit->HasAuraType(SPELL_AURA_MOD_STEALTH) || unit->HasAuraType(SPELL_AURA_MOD_INVISIBILITY);
}

// The configured members (creature_formations, as the core holds them) of the formation led by `leaderSpawnId`, leader included,
// from a snapshot over the in-memory spawn data and the formation manager (no query, no map scan per tick). The snapshot is
// rebuilt when stale (fx::FormationIndexStale), because a GM's formation edit changes the data at run time.
std::vector<std::uint32_t> FormationMembers(std::uint32_t leaderSpawnId)
{
    perfguard::ScopedWork perfFormationIndex("pass", "run", "formation-index");
    static std::mutex lock;
    static std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> index;
    static bool built = false;
    static std::uint64_t builtMs = 0;
    static std::size_t builtSpawns = 0;
    std::uint64_t const nowMs = std::uint64_t(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    std::lock_guard<std::mutex> guard(lock);
    std::size_t const spawns = sObjectMgr->GetAllCreatureData().size();
    // Rebuilt when stale (fx::FormationIndexStale): the formation data changes at run time (a GM's formation edit) with no
    // counter, so the snapshot is bounded in age and in the spawn data's size, never kept for the process.
    if (fx::FormationIndexStale(built, nowMs, builtMs, spawns, builtSpawns))
    {
        perfguard::ScopedWork perfFormationScan("pass", "run", "formation-scan");
        index.clear();
        for (auto const& entry : sObjectMgr->GetAllCreatureData())
            if (FormationInfo const* info = sFormationMgr->GetFormationInfo(entry.first))
            {
                index[std::uint32_t(info->LeaderSpawnId)].push_back(std::uint32_t(entry.first));
                index[std::uint32_t(info->LeaderSpawnId)].push_back(std::uint32_t(info->LeaderSpawnId));
            }
        for (auto& [leader, members] : index)
        {
            std::sort(members.begin(), members.end());
            members.erase(std::unique(members.begin(), members.end()), members.end());
        }
        built = true;
        builtMs = nowMs;
        builtSpawns = spawns;
    }
    auto const it = index.find(leaderSpawnId);
    return it == index.end() ? std::vector<std::uint32_t>() : it->second;
}

// What the formation led by `leaderSpawnId` is, read over its configured members (FormationMembers), never over the bodies
// that happen to be on the map: every member accounted for (a loaded body alive and stealthed out of combat, or a dead one: its
// respawn pending) with one alive is AllStealthed; every member dead is NoneAlive; one visible or in combat, one with no body and
// no pending respawn (not loaded: unknown), or a formation the data does not list, is VisibleOrUnknown.
enum class FormationStealth { NoneAlive, AllStealthed, VisibleOrUnknown };

FormationStealth ReadFormationStealth(Map const* map, std::uint32_t leaderSpawnId)
{
    std::vector<std::uint32_t> const members = FormationMembers(leaderSpawnId);
    if (members.empty())
        return FormationStealth::VisibleOrUnknown;
    bool any = false;
    for (std::uint32_t spawnId : members)
    {
        if (Creature* const member = map->GetCreatureBySpawnId(spawnId))
        {
            if (!member->IsAlive())
                continue;
            if (!IsStealthed(member) || member->IsInCombat())
                return FormationStealth::VisibleOrUnknown;
            any = true;
        }
        else if (map->GetCreatureRespawnTime(spawnId) <= GameTime::GetGameTime())
            return FormationStealth::VisibleOrUnknown;
    }
    return any ? FormationStealth::AllStealthed : FormationStealth::NoneAlive;
}

bool FormationAllStealthed(Map const* map, std::uint32_t leaderSpawnId)
{
    return ReadFormationStealth(map, leaderSpawnId) == FormationStealth::AllStealthed;
}

bool MemberInCombat(Player* bot)
{
    Pet* const pet = bot->GetPet();
    return bot->IsInCombat() || (pet && pet->IsAlive() && pet->IsInWorld() && pet->IsInCombat());
}

// A critter or a one-hp ambient creature (TbRunFactsPure.h AmbientUnit): never an engaged unit, and combat with only
// these is no fight. The bots' own combat AI leaves them alone, so a party held by one would run the fight ceiling.
bool IsAmbientCritter(Unit const* unit)
{
    return unit && unit->IsCreature() && (unit->GetCreatureType() == CREATURE_TYPE_CRITTER || unit->GetMaxHealth() == 1);
}

// A player the engine runs: a host bot with a brain (BotMgr), in the world and on a map.
bool InWorldPlayer(Player* player)
{
    return player && player->IsInWorld() && !player->IsBeingTeleported() && player->FindMap();   // GetMap() ASSERTs on a player with no map (Object.h:411)
}

// The grids a scan's bounding box touches: Map::Visit skips an unloaded grid without a word, so a scan that spans one is no
// read (a creature there could be the near one). A scan radius is far under one grid, so the four corners are every grid
// in it.
bool GridsLoadedAround(Map* map, float x, float y, float range)
{
    for (float const dx : {-range, range})
        for (float const dy : {-range, range})
            if (!map->IsGridLoaded(x + dx, y + dy))
                return false;
    return true;
}

// The fear room's scan (StepWorld::NearbyHostiles): the living creatures not friendly to the lead bot within range of a point,
// any entry. Not the rescue's evading filter: an evading creature standing nearby is still where a feared unit could run.
struct FleeRoomHostileNear
{
    Unit* lead = nullptr;       // ServerFacade::IsFriendlyTo takes a mutable Unit*
    float x = 0.0f, y = 0.0f, z = 0.0f, range = 0.0f;
    bool operator()(Unit* unit) const
    {
        if (!unit || !unit->IsCreature() || !unit->IsAlive() || !unit->GetOwnerGUID().IsEmpty() ||
            sServerFacade.IsFriendlyTo(unit, lead))
            return false;
        float const dx = unit->GetPositionX() - x;
        float const dy = unit->GetPositionY() - y;
        float const dz = unit->GetPositionZ() - z;
        return dx * dx + dy * dy + dz * dz <= range * range;
    }
};

// Where a creature holds a point of the rescue read (#1013, fx::RescueHoldSpot): its own position, or its home position while it
// runs home in evade mode (the wipe's killers do, right after the wipe, and their home is the camp the return would land in).
fx::HoldSpot CreatureHoldSpot(Creature const* creature)
{
    fx::HoldSpot now;
    now.x = creature->GetPositionX();
    now.y = creature->GetPositionY();
    now.z = creature->GetPositionZ();
    Position const& homePos = creature->GetHomePosition();
    fx::HoldSpot home;
    home.x = homePos.GetPositionX();
    home.y = homePos.GetPositionY();
    home.z = homePos.GetPositionZ();
    return fx::RescueHoldSpot(creature->IsInEvadeMode(), now, home);
}

// The rescue teleport's read of a plan point (Run::rescueScanWanted, DungeonRunPolicy.h StrandedTeleportTick): the living creatures
// hostile to the lead bot within kRescueScanYd of the point (a creature running home in evade mode counts at its home, #1013), with their
// aggro reach at the party's lowest level. A rescue never sends the lead bot onto a point nobody read, so the policy refuses the teleport
// while rescueRead is false, and so does a scan that spans an unloaded grid (ReadRescueFacts: no read, never an empty one).
// A creature the read leaves out because it cannot threaten the party (#1013, fx::RescueUnitIgnored): the lead's live Stratholme run stalled
// on a lone Plagued Insect that held every resume's point. The lone-trash exception is the resume check's only (RescueUnitTrash): a rescue or
// wipe-return landing counts every aggressive unit, so the same insect on a landing holds the teleport.
bool RescueCreatureIgnored(Creature const* creature, uint32 partyLowest, ai::DungeonPlan const* plan)
{
    fx::RescueUnitObs o;
    o.ambient = IsAmbientCritter(creature);
    o.passive = creature->GetReactState() == REACT_PASSIVE;
    o.unattackable = creature->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE_2 | UNIT_FLAG_IMMUNE_TO_PC) ||
        creature->HasUnitFlag(UNIT_FLAG_NOT_ATTACKABLE_1);
    o.civilian = creature->IsCivilian();
    o.trigger = creature->IsTrigger();
    return fx::RescueUnitIgnored(o, partyLowest);
}

// A lone unlisted non-elite unit at or below the party's level is left out of the read the resume gate judges (fx::DropLoneTrash); two or
// more together, or one above the party's level, stay. Applied to the units the search kept, before the read is built from them, and only to
// the gate's request: a rescue or wipe-return landing counts every aggressive unit.
void DropLoneTrash(std::list<Creature*>& found, uint32 partyLowest, ai::DungeonPlan const* plan)
{
    std::vector<fx::TrashObs> obs;
    for (Creature* creature : found)
    {
        fx::RescueUnitObs o;
        o.normalRank = CreatureRankCompat(creature) == 0;
        o.planListed = DungeonRun::PlanListsEntry(plan, creature->GetEntry());
        o.level = creature->GetLevel();
        fx::TrashObs t;
        t.at = CreatureHoldSpot(creature);
        t.trash = fx::RescueUnitTrash(o, partyLowest);
        obs.push_back(t);
    }
    std::vector<bool> const drop = fx::DropLoneTrash(obs);
    std::size_t i = 0;
    for (auto it = found.begin(); it != found.end(); ++i)
        it = drop[i] ? found.erase(it) : std::next(it);
}

struct RescueHostileNear
{
    Unit const* lead = nullptr;
    float x = 0.0f, y = 0.0f, z = 0.0f, range = 0.0f;
    uint32 partyLowest = 0;
    ai::DungeonPlan const* plan = nullptr;
    bool operator()(Unit* unit) const
    {
        if (!unit || !unit->IsCreature() || !unit->IsAlive() || !lead->IsHostileTo(unit) ||
            RescueCreatureIgnored(static_cast<Creature*>(unit), partyLowest, plan))
            return false;
        fx::HoldSpot const at = CreatureHoldSpot(static_cast<Creature*>(unit));
        float const dx = at.x - x;
        float const dy = at.y - y;
        float const dz = at.z - z;
        return dx * dx + dy * dy + dz * dz <= range * range;
    }
};

void ReadRescueFacts(Ctx& c, float x, float y, float z, DungeonRun::Facts& f, bool loneTrashGate)
{
    Player* const lead = c.lead;
    Map* const map = lead->FindMap();
    if (!map)
        return;
    // #1013: load the grids round the point first (a return after a long pause finds them unloaded), so the read below is rarely refused. A scan
    // that still spans an unloaded grid is no read (Map::Visit skips it without a word): the point stays unread and the policy refuses it.
    map->LoadGridsInRange(x, y, DungeonRun::kRescueEvadeVisitYd);
    if (!fx::RescueScanIsRead(GridsLoadedAround(map, x, y, DungeonRun::kRescueEvadeVisitYd)))
        return;
    uint32 lowest = lead->GetLevel();
    for (Player* bot : c.bots)
        if (bot && bot->IsAlive() && bot->FindMap() == map && bot->GetLevel() < lowest)
            lowest = bot->GetLevel();
    float const rate = sWorld->getRate(RATE_CREATURE_AGGRO);
    std::list<Creature*> found;
    RescueHostileNear check{lead, x, y, z, DungeonRun::kRescueScanYd, lowest, c.rec ? c.rec->run.plan : nullptr};
    Trinity::CreatureListSearcher<RescueHostileNear> searcher(lead, found, check);
    ++c.R().gridScans;
    Cell::VisitAllObjects(x, y, map, searcher, DungeonRun::kRescueEvadeVisitYd); // wider than the filter: an evader is found by its home
    // The lone-trash exception is the resume check's (#1021): its read leaves a lone unlisted non-elite unit out, every other request (a rescue
    // or wipe-return landing) counts every aggressive unit. Critters and passive units left out above stay left out on both.
    if (loneTrashGate)
        DropLoneTrash(found, lowest, c.rec ? c.rec->run.plan : nullptr);
    for (Creature* creature : found)
    {
        ai::AggroMob mob;
        mob.level = creature->GetLevel();
        mob.detectionYd = ai::kAggroDetectionYd;
        fx::HoldSpot const at = CreatureHoldSpot(creature);
        DungeonRun::StandPackReach reach;
        reach.guid = c.H(creature->GetGUID()); // the same handle UnitFact::guid carries: the policy tells the step's own pack by it
        reach.entry = creature->GetEntry();
        reach.x = at.x;
        reach.y = at.y;
        reach.z = at.z;
        reach.reachYd = ai::AggroRadius(mob, lowest, rate);
        f.rescueReach.push_back(reach);
    }
    f.rescueRead = true;
    f.rescueReadX = x;
    f.rescueReadY = y;
    f.rescueReadZ = z;
    f.rescueReadGate = loneTrashGate;
}

// The flee chase's pack read (Run::fleeScanWanted): the living, not friendly creatures within kFleeScanYd of the
// fleeing unit, with the aggro reach the skip guard's read gives them (Creature::GetAttackDistance), the unit itself
// left out. A runner beside another pack is no chase (FleeChaseIntoPack). A scan that spans an unloaded grid, or one
// the list cap cut, is no read: the policy then sends no chase rather than one into a pack it did not see.
struct FleePackHostileNear
{
    Unit const* lead = nullptr;
    ObjectGuid skip; // the runner itself
    float x = 0.0f, y = 0.0f, z = 0.0f, range = 0.0f;
    bool operator()(Unit* unit) const
    {
        if (!unit || !unit->IsCreature() || !unit->IsAlive() || !unit->GetOwnerGUID().IsEmpty() ||
            unit->GetGUID() == skip || !lead->IsHostileTo(unit))
            return false;
        float const dx = unit->GetPositionX() - x;
        float const dy = unit->GetPositionY() - y;
        float const dz = unit->GetPositionZ() - z;
        return dx * dx + dy * dy + dz * dz <= range * range;
    }
};

// The scan's own answer: the creature's guid, so the caller keys it as its side does (the policy by the run's guid
// handle, the bots by the raw guid key).
struct RunnerPackObs
{
    ObjectGuid guid;
    uint32 entry = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float reachYd = 0.0f;
    bool inert = false;
    bool evading = false; // running home: no aggro on the way, and none to hold a body with
};

bool ReadRunnerPacksImpl(Player* lead, ObjectGuid skip, float x, float y, float z, float range,
    std::vector<RunnerPackObs>& out, std::string* gaveUp = nullptr)
{
    out.clear();
    Map* const map = lead ? lead->FindMap() : nullptr;
    if (!map || !GridsLoadedAround(map, x, y, range))
    {
        if (gaveUp)
            *gaveUp = "grids unloaded";
        return false;
    }
    std::list<Creature*> found;
    FleePackHostileNear check{lead, skip, x, y, z, range};
    Trinity::CreatureListSearcher<FleePackHostileNear> searcher(lead, found, check);
    Cell::VisitAllObjects(x, y, map, searcher, range);
    if (found.size() > 4 * fx::kMaxListed)
    {
        if (gaveUp)
            *gaveUp = std::to_string(found.size()) + " hostiles";
        return false; // a cut list could have dropped the near one: not read
    }
    for (Creature* creature : found)
    {
        RunnerPackObs pack;
        pack.guid = creature->GetGUID();
        pack.entry = creature->GetEntry();
        pack.x = creature->GetPositionX();
        pack.y = creature->GetPositionY();
        pack.z = creature->GetPositionZ();
        pack.reachYd = creature->GetAttackDistance(lead);
        // The pack-safe kill pick (#954) leaves these out: a unit that already fights or has a victim is a pulled unit,
        // a passive or unattackable one never aggros.
        pack.inert = creature->IsInCombat() || creature->GetVictim() || creature->GetReactState() == REACT_PASSIVE ||
            creature->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE_2 | UNIT_FLAG_IMMUNE_TO_PC) ||
            creature->HasUnitFlag(UNIT_FLAG_NOT_ATTACKABLE_1);
        pack.evading = creature->IsInEvadeMode();
        out.push_back(pack);
    }
    return true;
}

void ReadFleeFacts(Ctx& c, std::uint64_t skip, float x, float y, float z, float scanYd, DungeonRun::Facts& f)
{
    // The policy keys units by the run's handle (UnitFact::guid), so the read answers in handles too; the runner's
    // handle is what the scan leaves out.
    ObjectGuid runner;
    if (!skip || !c.state->handles.Resolve(skip, runner))
        return;
    std::vector<RunnerPackObs> packs;
    // The run's radius (Run::fleeScanYd): kFleeScanYd around a runner, wider around a wait guard's chase line (#946).
    std::string gaveUp;
    if (!ReadRunnerPacksImpl(c.lead, runner, x, y, z, scanYd, packs, &gaveUp))
    {
        f.fleeReadGaveUp = skip; // #946: the policy names it once per wait guard
        f.fleeReadGaveUpWhy = gaveUp;
        return;
    }
    for (RunnerPackObs const& p : packs)
    {
        DungeonRun::StandPackReach reach;
        reach.guid = c.H(p.guid);
        reach.entry = p.entry;
        reach.x = p.x;
        reach.y = p.y;
        reach.z = p.z;
        reach.reachYd = p.reachYd;
        f.fleeReach.push_back(reach);
    }
    f.fleeReadGuid = skip;
}

// The corpse regroup's own pack read (Run::corpseScanWanted, DungeonRunPolicy.h LeadCorpseTick): the flee read's scan
// around the dead lead bot's body at kCorpseScanYd, with a living member as the searcher (the lead is dead: the scan is
// keyed to a member's map and attack distance). A read that does not answer sends no walk.
void ReadCorpseFacts(Ctx& c, float x, float y, float z, DungeonRun::Facts& f)
{
    Player* searcher = nullptr;
    for (Player* bot : c.bots)
        if (bot->IsAlive() && !bot->IsCharmed())
        {
            searcher = bot;
            break;
        }
    if (!searcher || !searcher->FindMap())
        return;
    std::vector<RunnerPackObs> packs;
    if (!ReadRunnerPacksImpl(searcher, ObjectGuid(), x, y, z, DungeonRun::kCorpseScanYd, packs))
        return;
    for (RunnerPackObs const& p : packs)
    {
        DungeonRun::StandPackReach reach;
        reach.guid = c.H(p.guid);
        reach.entry = p.entry;
        reach.x = p.x;
        reach.y = p.y;
        reach.z = p.z;
        reach.reachYd = p.reachYd;
        f.corpseReach.push_back(reach);
    }
    f.corpseRead = true;
}

// The dead members' bodies' own pack read (Run::rezBodyScanWanted, DungeonRunPolicy.h the regroup's revive): the flee
// read's scan around each dead body (Facts::rezMembers' placed dead entries, at most kRezBodyScanMax of them), with a
// living member as the searcher. A body the scan could not cover stays out of the read (the policy keeps the old way
// for it), and so does one in another copy of the dungeon (its corpse distance is the sentinel).
void ReadRezBodyFacts(Ctx& c, DungeonRun::Facts& f)
{
    Player* searcher = nullptr;
    for (Player* bot : c.bots)
        if (bot->IsAlive() && !bot->IsCharmed())
        {
            searcher = bot;
            break;
        }
    if (!searcher || !searcher->FindMap())
        return;
    std::size_t scanned = 0;
    for (TortoiseBots::RezHold::Member const& m : f.rezMembers)
    {
        if (scanned >= DungeonRun::kRezBodyScanMax)
            break;
        if (!m.dead || !m.placed || m.corpseYd >= DungeonRun::kFarGhostSentinelYd)
            continue;
        ++scanned;
        DungeonRun::RezBodyRead body;
        body.name = m.name;
        body.x = m.bodyX;
        body.y = m.bodyY;
        body.z = m.bodyZ;
        std::vector<RunnerPackObs> packs;
        if (!ReadRunnerPacksImpl(searcher, ObjectGuid(), m.bodyX, m.bodyY, m.bodyZ, DungeonRun::kCorpseScanYd, packs))
            continue; // no read for this body: the policy keeps the old way for it
        for (RunnerPackObs const& p : packs)
        {
            if (p.inert || p.evading)
                continue; // a passive, unattackable or evading unit aggros nothing: no pack that holds a body
            DungeonRun::StandPackReach reach;
            reach.guid = c.H(p.guid);
            reach.entry = p.entry;
            reach.x = p.x;
            reach.y = p.y;
            reach.z = p.z;
            reach.reachYd = p.reachYd;
            body.packs.push_back(reach);
        }
        f.rezBodies.push_back(body);
    }
    f.rezBodiesRead = true;
}

fx::Config ReadConfig()
{
    fx::Config c;
    c.linkedDeath = sPlayerbotAIConfig.dungeonRunLinkedDeath;
    c.fightForward = sPlayerbotAIConfig.dungeonRunFightForward;
    c.lightRest = sPlayerbotAIConfig.dungeonRunLightRest;
    c.restCapExtend = sConfigMgr->GetBoolDefault("TortoiseBots.Run.RestCapExtend", true);
    c.reviveRouteReturn = sPlayerbotAIConfig.dungeonRunReviveRouteReturn;
    c.routeReturnStallSec = sPlayerbotAIConfig.dungeonRunRouteReturnStallSec;
    c.routeReturnFarYd = sPlayerbotAIConfig.dungeonRunRouteReturnFarYd;
    c.moveReachYd = sPlayerbotAIConfig.reactDistance;
    c.followYd = sPlayerbotAIConfig.raidFollowDistance;
    c.questSteps = sConfigMgr->GetBoolDefault("TortoiseBots.Run.QuestSteps", false);
    c.routeReturnFightCeilingSec = sPlayerbotAIConfig.dungeonRunRouteReturnFightCeilingSec;
    c.walkBackAfterWonFight = sPlayerbotAIConfig.dungeonRunWalkBackAfterWonFight;
    c.retreatAt2Dead = sPlayerbotAIConfig.dungeonRunRetreatAt2Dead;
    c.losPull = sPlayerbotAIConfig.dungeonRunLosPull;
    c.packClearMarginYd = sPlayerbotAIConfig.dungeonRunPackClearMarginYd;
    c.packClearRepulls = sPlayerbotAIConfig.dungeonRunPackClearRepulls;
    c.nearWipeStop = sPlayerbotAIConfig.dungeonRunNearWipeStop;
    c.nearWipeStopMinutes = sPlayerbotAIConfig.dungeonRunNearWipeStopMinutes;
    c.nearWipeStopParty = sPlayerbotAIConfig.dungeonRunNearWipeStopParty;
    // The rescue switches (AiPlayerbot.DungeonRun*): read every tick, so a conf reload counts mid-run.
    c.stragglerPull = sPlayerbotAIConfig.dungeonRunStragglerPull;
    c.respawnNest = sPlayerbotAIConfig.dungeonRunRespawnNest;
    c.pullStand = sPlayerbotAIConfig.dungeonRunPullStand;
    c.standClearance = sPlayerbotAIConfig.dungeonRunStandClearance;
    c.standDiscipline = sPlayerbotAIConfig.dungeonRunStandDiscipline;
    c.standPullLosPause = sPlayerbotAIConfig.dungeonRunStandPullLosPause;
    c.standPullLeash = sPlayerbotAIConfig.dungeonRunStandPullLeash;
    c.standPullPlainFallback = sPlayerbotAIConfig.dungeonRunStandPullPlainFallback;
    c.walkBackRescue = sPlayerbotAIConfig.dungeonRunWalkBackRescue;
    c.aggroEstimate = sPlayerbotAIConfig.dungeonRunAggroEstimate;
    c.aggroCeiling = sPlayerbotAIConfig.dungeonRunAggroCeiling;
    c.aggroWalkRing = sPlayerbotAIConfig.dungeonRunAggroWalkRing;
    c.stallGuards = sPlayerbotAIConfig.dungeonRunStallGuards;
    c.resumeLiveGate = sPlayerbotAIConfig.dungeonRunResumeLiveGate;
    c.autoCc = sPlayerbotAIConfig.dungeonRunAutoCc;
    c.autoCcAbove = sPlayerbotAIConfig.dungeonRunAutoCcAbove;
    c.autoCcRisky = sPlayerbotAIConfig.dungeonRunAutoCcRisky;
    c.swim = sPlayerbotAIConfig.dungeonRunSwim;
    c.pullHealerMana = sPlayerbotAIConfig.dungeonRunPullHealerMana;
    c.pullHealerManaAfterDeath = sPlayerbotAIConfig.dungeonRunPullHealerManaAfterDeath;
    c.pullHealerWaitSec = sPlayerbotAIConfig.dungeonRunPullHealerWaitSec;
    c.pullHealerFloor = sPlayerbotAIConfig.dungeonRunPullHealerFloor;
    c.fightWalkerWaitSec = sPlayerbotAIConfig.dungeonRunFightWalkerWaitSec;
    c.returnWalkBackYd = sPlayerbotAIConfig.dungeonRunReturnWalkBackYd;
    c.returnWalkBackIdleSec = sPlayerbotAIConfig.dungeonRunReturnWalkBackIdleSec;
    c.returnWalkBackTries = sPlayerbotAIConfig.dungeonRunReturnWalkBackTries;
    return c;
}

// ---- crowd control (G8; RunCcHeld / RunCcRemainingMs / RunCcImmune, all families with the automatic crowd control) ----
// With AiPlayerbot.DungeonRunAutoCc on, the run reads every family the automatic crowd control may pick (the policy's kRunCc lists) as held on a unit,
// the time left on the soonest hold, and the families the unit is immune to. Key off, only the mage's Polymorph is read, as the run did before.
template <std::size_t N>
bool HasAnyFamilyAura(Unit const* unit, uint32 const (&spells)[N])
{
    for (uint32 spell : spells)
        if (unit->HasAura(spell))
            return true;
    return false;
}

// A unit holds the run's crowd control when the core says it is polymorphed (transform aura of the polymorph spell family) or carries a rank of one of the
// families the run knows (kRunCc's auras: the Freezing Trap's effect auras, not the trap spell).
bool RunCcHeld(Unit const* unit, bool autoCc)
{
    if (unit->IsPolymorphed())
        return true;
    if (HasAnyFamilyAura(unit, DungeonRun::kPolymorphSpells))
        return true;
    if (!autoCc)
        return false;
    return HasAnyFamilyAura(unit, DungeonRun::kShackleUndeadSpells) || HasAnyFamilyAura(unit, DungeonRun::kBanishSpells) ||
        HasAnyFamilyAura(unit, DungeonRun::kSapSpells) || HasAnyFamilyAura(unit, DungeonRun::kHibernateSpells) ||
        HasAnyFamilyAura(unit, DungeonRun::kFreezingTrapAuras) || HasAnyFamilyAura(unit, DungeonRun::kSeductionSpells) ||
        HasAnyFamilyAura(unit, DungeonRun::kRepentanceSpells) || HasAnyFamilyAura(unit, DungeonRun::kFearSpells) ||
        HasAnyFamilyAura(unit, DungeonRun::kScareBeastSpells);
}

template <std::size_t N>
void SoonestAuraMs(Unit const* unit, uint32 const (&spells)[N], uint32& remain)
{
    for (uint32 spell : spells)
        if (Aura const* aura = unit->GetAura(spell))
        {
            int32 const ms = aura->GetDuration();
            if (ms > 0 && (!remain || uint32(ms) < remain))
                remain = uint32(ms);
        }
}

// The soonest-ending run cc aura's remaining time in ms (0: none, or a permanent one): RunCcBreakTick breaks the hold that ends first.
uint32 RunCcRemainingMs(Unit const* unit, bool autoCc)
{
    uint32 remain = 0;
    SoonestAuraMs(unit, DungeonRun::kPolymorphSpells, remain);
    if (!autoCc)
        return remain;
    SoonestAuraMs(unit, DungeonRun::kShackleUndeadSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kBanishSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kSapSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kHibernateSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kFreezingTrapAuras, remain);
    SoonestAuraMs(unit, DungeonRun::kSeductionSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kRepentanceSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kFearSpells, remain);
    SoonestAuraMs(unit, DungeonRun::kScareBeastSpells, remain);
    return remain;
}

// CcBit of every run family the unit is immune to: the first rank of each family's mechanic against the unit's live mechanic immunities (the creature's
// template immunities are in it: Unit::GetMechanicImmunityMask). Key off, Polymorph's only.
uint32 RunCcImmune(Unit const* unit, bool autoCc)
{
    struct FamilySpell
    {
        DungeonRun::CcFamily family;
        uint32 spell;
    };
    static FamilySpell const families[] = {
        { DungeonRun::CcFamily::Polymorph, DungeonRun::kPolymorphSpells[0] },
        { DungeonRun::CcFamily::Shackle, DungeonRun::kShackleUndeadSpells[0] },
        { DungeonRun::CcFamily::Banish, DungeonRun::kBanishSpells[0] },
        { DungeonRun::CcFamily::Sap, DungeonRun::kSapSpells[0] },
        { DungeonRun::CcFamily::Hibernate, DungeonRun::kHibernateSpells[0] },
        { DungeonRun::CcFamily::FreezingTrap, DungeonRun::kFreezingTrapAuras[0] },
        { DungeonRun::CcFamily::Seduction, DungeonRun::kSeductionSpells[0] },
        { DungeonRun::CcFamily::Repentance, DungeonRun::kRepentanceSpells[0] },
        { DungeonRun::CcFamily::Fear, DungeonRun::kFearSpells[0] },
        { DungeonRun::CcFamily::ScareBeast, DungeonRun::kScareBeastSpells[0] } };
    uint64 const immuneMask = unit->GetMechanicImmunityMask();
    uint32 immune = 0;
    for (FamilySpell const& entry : families)
    {
        if (!autoCc && entry.family != DungeonRun::CcFamily::Polymorph)
            continue;
        SpellInfo const* info = sSpellMgr->GetSpellInfo(entry.spell, DIFFICULTY_NONE);
        if (info && (immuneMask & info->GetAllEffectsMechanicMask()))
            immune |= DungeonRun::CcBit(entry.family);
    }
    return immune;
}

// What a Polymorph order needs from a mage: it knows a rank (kPolymorphSpells).
bool KnowsPolymorph(Player const* bot)
{
    for (uint32 spell : DungeonRun::kPolymorphSpells)
        if (bot->HasSpell(spell))
            return true;
    return false;
}

// The run cc families a bot's class knows besides Polymorph: the pure half maps the class (fx::KnownRunCcForClass), this reads the spell book at most
// once per 5 s a bot. Only with AiPlayerbot.DungeonRunAutoCc.
uint32 KnownRunCc(Player* bot, Ctx& c)
{
    CcKnownRead& read = c.state->ccKnown[bot->GetGUID()];
    if (read.atMs && c.nowMs - read.atMs < 5000)
        return read.cc;
    read.atMs = c.nowMs ? c.nowMs : 1;
    read.cc = fx::KnownRunCcForClass(bot->GetClass(), [bot](uint32 spell) { return bot->HasSpell(spell); });
    return read.cc;
}

// ---- paths: one PathGenerator query on the lead (or another member), the result as plain data ----
// PathGenerator.h:78/86 CalculatePath, :102 GetPathType, :100 GetPathLength; the type bits NOPATH 8, INCOMPLETE 4, SHORTCUT 2, NOT_USING_PATH 0x10
// are the Turtle ones (TbCompat_Unit.h section 6).
fx::PathObs QueryPath(Ctx& c, Player* who, float x, float y, float z)
{
    perfguard::ScopedWork perfQueryPath("pass", "run", "query-path");
    fx::PathObs out;
    if (!who || !InWorldPlayer(who))
        return out;
    ++c.R().pathQueries;
    PathGenerator path(who);
    out.calculated = PathCalculateCompat(path, x, y, z, false);
    uint32 const type = PathTypeCompat(path);
    out.valid = true;
    out.noPath = (type & PATHFIND_NOPATH) != 0;
    out.incomplete = (type & PATHFIND_INCOMPLETE) != 0;
    out.shortcut = (type & PATHFIND_SHORTCUT) != 0;
    out.notUsingPath = (type & PATHFIND_NOT_USING_PATH) != 0;
    G3D::Vector3 const end = PathActualEndCompat(path);
    out.endX = end.x;
    out.endY = end.y;
    out.endZ = end.z;
    Movement::PointsArray const& way = PathPointsCompat(path);
    for (size_t i = 0; i < way.size(); ++i)
    {
        out.points.push_back(DungeonRun::PathPoint{ way[i].x, way[i].y, way[i].z });
        if (i)
            out.lengthYd += ai::PlanDistance(way[i - 1].x, way[i - 1].y, way[i - 1].z, way[i].x, way[i].y, way[i].z);
    }
    return out;
}

// ---- a member's own way back to the lead bot (MemberFact::pathToLead/pathLenYd/pathLeadKind) ----
// One read a member, at most once per kFellWayReadMs (MemberWayRead), and again at once when either end moved kFellWayMoveYd
// or the member changed map or copy (fx::DecideWayCache; a member or lead bot aboard a transport holds no read at all): the answer is always for where the member stands now. Read only for a member more
// than DungeonRun::kFellDeepDzYd below the lead bot (FellDeepBelow), the shape a fall through the floor has. The sight line stays
// unread there (the fall rule reads the way alone).
//
// The core's PathGenerator decides only whether a route REACHES the lead bot (a ramp or stairs the member can walk: a
// detour, no fall). Everything it does not reach is put to the host's own navmesh probe (ProbeRoute), which asks one thing:
// does the member stand on the walkable mesh at all? No route is searched for (a no-route answer over a mesh with unloaded
// tiles proved nothing). fx::ClassifyMemberWay names the answer; a member in water or in the air is never off the mesh, and
// fx::ConfirmOffMesh lets an off-mesh read authorize only when a second one, 2 s later at the same spot, agrees. A query
// that could not be made, a failed calculation, a fallback and every missing datum are kinds of their own and never a fall.
void ReadMemberWayBack(Ctx& c, Player* bot, Player* lead, MemberFact& m)
{
    MemberWayRead& read = c.state->memberWay[bot->GetGUID()];
    float const botX = bot->GetPositionX();
    float const botY = bot->GetPositionY();
    float const botZ = bot->GetPositionZ();
    float const leadX = lead->GetPositionX();
    float const leadY = lead->GetPositionY();
    float const leadZ = lead->GetPositionZ();
    // Read fresh on every call, not with the cached route: a member that stepped into water or into the air since the last
    // read is no fall any more, and the depth rescue never teleports one that is swimming or still falling (MemberFact::inWater,
    // MemberFact::airborne): the route only says where it stood when it was taken.
    bool const inWater = bot->IsInWater() || IsUnderwaterCompat(bot);
    m.inWater = inWater;
    m.airborne = bot->IsFalling();
    fx::WayCacheFacts cache;
    cache.haveRead = read.atMs != 0;
    // Checked on every call, before the cache is reused: a member or lead bot aboard a transport (an elevator, a boat, a
    // platform) stands on no mesh and moves, and a sample taken just before boarding must not be served as fresh.
    cache.botAboard = bot->GetTransport() != nullptr;
    cache.leadAboard = lead->GetTransport() != nullptr;
    cache.mapChanged = read.mapId != bot->GetMapId();
    cache.copyChanged = read.instanceId != bot->GetInstanceId();
    cache.moved = ai::PlanDistance(read.botX, read.botY, read.botZ, botX, botY, botZ) > DungeonRun::kFellWayMoveYd ||
        ai::PlanDistance(read.leadX, read.leadY, read.leadZ, leadX, leadY, leadZ) > DungeonRun::kFellWayMoveYd;
    cache.ageMs = c.nowMs >= read.atMs ? c.nowMs - read.atMs : 0;
    switch (fx::DecideWayCache(cache))
    {
        case fx::WayCache::Aboard:
            // No read at all while aboard, and none kept: the first call after disembarking samples again.
            read = MemberWayRead();
            read.kind = DungeonRun::NavWay::NoQuery;
            m.pathToLead = false;
            m.pathLenYd = 0.0f;
            m.pathLeadKind = DungeonRun::NavWay::NoQuery;
            m.pathLeadAgeMs = 0;
            return;
        case fx::WayCache::Resample:
        {
            read.atMs = c.nowMs ? c.nowMs : 1;
            read.kind = DungeonRun::NavWay::Unread;
            read.pathLenYd = 0.0f;
            read.botX = botX;
            read.botY = botY;
            read.botZ = botZ;
            read.leadX = leadX;
            read.leadY = leadY;
            read.leadZ = leadZ;
            read.mapId = bot->GetMapId();
            read.instanceId = bot->GetInstanceId();
            fx::PathObs const p = QueryPath(c, bot, leadX, leadY, leadZ);
            fx::NavProbe probe = fx::NavProbe::NotRun;
            // The probe is the second question, asked only when the core's route does not already reach the lead bot.
            float reachLen = 0.0f;
            if (fx::ClassifyMemberWay(p, fx::NavProbe::NotRun, leadX, leadY, leadZ, reachLen) != DungeonRun::NavWay::Reaches)
                probe = navprobe::ProbeRoute(bot->GetMapId(), bot->GetInstanceId(), botX, botY, botZ, leadX, leadY, leadZ);
            // A member in water or in the air is never off the mesh, and a fall needs a second off-mesh read at the same spot.
            bool const falling = bot->IsFalling();
            read.kind = fx::ClassifyMemberWay(p, probe, leadX, leadY, leadZ, read.pathLenYd, inWater, falling);
            read.kind = fx::ConfirmOffMesh(read.offMesh, read.kind, read.atMs, botX, botY, botZ);
            break;
        }
        case fx::WayCache::Reuse:
            break;
    }
    m.pathToLead = read.kind == DungeonRun::NavWay::Reaches;
    m.pathLenYd = read.pathLenYd;
    m.pathLeadKind = read.kind;
    m.pathLeadAgeMs = c.nowMs >= read.atMs ? c.nowMs - read.atMs : 0;
}

// ---- creature -> plain observation ----
// Running from the fight (UnitFact::fleeing): the flee state (a fear, or the timed low-health flee), or the walk to the
// nearest helper a low-health flee for assistance starts (Creature::DoFleeToGetAssistance, a seek-assistance motion).
// The same read the party-state command makes of a mob's threat line.
bool IsFleeingMob(Unit* unit)
{
    if (!unit)
        return false;
    if (unit->HasUnitState(UNIT_STATE_FLEEING))
        return true;
    switch (unit->GetMotionMaster()->GetCurrentMovementGeneratorType())
    {
        case FLEEING_MOTION_TYPE:
        case TIMED_FLEEING_MOTION_TYPE:
        case ASSISTANCE_MOTION_TYPE:
        case ASSISTANCE_DISTRACT_MOTION_TYPE:
            return true;
        default:
            return false;
    }
}

// The formation a creature walks in, as one handle for every member (UnitFact::formation, #942): its CreatureGroup's
// leader (CreatureGroups.h GetLeader; the leader's own spawn looked up by spawn id when the group holds no leader
// object now), else the creature itself (a creature in no group is a formation of one). A group whose leader the map
// does not hold reads as kFormationSpawnTag | the leader's spawn id: the same for every member on the tick.
constexpr std::uint64_t kFormationSpawnTag = std::uint64_t(1) << 62;
std::uint64_t FormationOf(Ctx& c, Creature* creature)
{
    if (!creature)
        return 0;
    CreatureGroup* const group = creature->GetFormation();
    if (!group)
        return c.H(creature->GetGUID());
    if (Creature* leader = group->GetLeader())
        return c.H(leader->GetGUID());
    if (c.map)
        if (Creature* leader = c.map->GetCreatureBySpawnId(group->GetLeaderSpawnId()))
            return c.H(leader->GetGUID());
    return group->GetLeaderSpawnId() ? kFormationSpawnTag | std::uint64_t(group->GetLeaderSpawnId()) : 0;
}

// Whether a creature's waypoint path walks at all (defined next to PathCycleMs): a path read has to follow it.
bool WalksWaypointPath(Creature* creature);

// How many seconds a dead creature's corpse has left before the core removes it. The core keeps the removal
// timestamp protected (m_corpseRemoveTime), but sets the public respawn time from it: in compatibility mode
// respawnTime = death + respawnDelay + corpseDelay, otherwise respawnTime = death + respawnDelay (an instance's
// GetClassicRespawnDelay is its own respawn delay). -1 when the timers do not answer (not a dead creature, no
// respawn delay, respawn time in the past or the far-future sentinel): the caller keeps an unread body.
std::int32_t CorpseRemainSec(Creature const* body)
{
    if (!body || body->IsAlive())
        return -1;
    time_t const now = GameTime::GetGameTime();
    std::uint32_t const decay = body->GetCorpseDelay();
    std::uint32_t const respawnDelay = body->GetRespawnDelay();
    time_t const respawnAt = body->GetRespawnTime();
    if (!respawnDelay || respawnAt <= now || respawnAt > now + 30 * 24 * 60 * 60)
        return -1;
    time_t const removeAt = body->GetRespawnCompatibilityMode()
        ? respawnAt - time_t(respawnDelay)
        : respawnAt - time_t(respawnDelay) + time_t(decay);
    if (removeAt <= now)
        return 0;
    long long const remain = static_cast<long long>(removeAt - now);
    return static_cast<std::int32_t>(std::min<long long>(remain, decay));
}

fx::CreatureObs ObserveCreature(Ctx& c, Creature* creature)
{
    fx::CreatureObs o;
    o.handle = c.H(creature->GetGUID());
    o.entry = creature->GetEntry();
    o.alive = creature->IsAlive();
    o.x = creature->GetPositionX();
    o.y = creature->GetPositionY();
    o.z = creature->GetPositionZ();
    o.distLead = c.lead->GetDistance(creature);
    if (CreatureData const* data = creature->GetCreatureData())      // the DB row's spawn point, not the (movable) home position
    {
        o.hasSpawn = true;
        o.spawnX = data->spawnPoint.GetPositionX();
        o.spawnY = data->spawnPoint.GetPositionY();
        o.spawnZ = data->spawnPoint.GetPositionZ();
    }
    o.ownWaypoint = WalksWaypointPath(creature);
    if (CreatureGroup* group = creature->GetFormation())             // Creature.h:416, CreatureGroups.h GetLeader
        if (Creature* leader = group->GetLeader())
            if (leader != creature)
                o.followsWaypointLeader = leader->IsAlive() && WalksWaypointPath(leader);
    // Its formation, read on a stand-pull pull row only (fx::ReadStepCreatures keeps it there alone; no leader handle
    // is taken for any other row's reads).
    if (c.rec && DungeonRun::StandPullPullRow(c.rec->run))
        o.formation = FormationOf(c, creature);
    o.airborne = creature->CanFly() || creature->IsFlying() || creature->IsHovering();
    o.hostile = !sServerFacade.IsFriendlyTo(creature, c.lead);
    o.stealthed = IsStealthed(creature);
    o.evading = creature->IsInEvadeMode();
    o.fleeing = IsFleeingMob(creature);
    o.attackable = !c.judge || c.judge->IsValidAttackTarget(creature);
    o.selectable = !HasUnitFlagCompat(creature, UNIT_FLAG_UNINTERACTIBLE);
    o.caster = creature->GetMaxPower(POWER_MANA) > 0;
    o.normalRank = CreatureRankCompat(creature) == 0;
    o.level = creature->GetLevel();
    o.creatureType = creature->GetCreatureType();
    o.polymorphed = RunCcHeld(creature, c.autoCc);
    o.ccRemainMs = o.polymorphed ? RunCcRemainingMs(creature, c.autoCc) : 0;
    o.ccImmune = RunCcImmune(creature, c.autoCc);
    o.healthPct = creature->GetHealthPct();
    // A units hold's wave unit: awake and fighting (the tank takes it), and whom it is on (the lead bot keeps what it holds, the healer's attacker
    // comes first). The same three reads the Turtle glue makes for its hold units.
    Unit* const victim = creature->GetVictim();
    o.engaged = o.hostile && creature->IsInCombat() && victim;
    o.inCombat = creature->IsInCombat();
    o.victimLead = victim == c.lead;
    o.victim = victim ? c.H(victim->GetGUID()) : 0;
    o.victimHealer = victim && victim->IsPlayer() && PlayerbotAI::IsHeal(static_cast<Player*>(victim));
    // On a friendly creature of the world (a freed prisoner of the event, kPlanFlagCrewGuard): not a player, a pet or a guardian.
    if (o.hostile && victim && victim->IsCreature() && victim->GetOwnerGUID().IsEmpty() && victim->IsAlive() &&
        sServerFacade.IsFriendlyTo(victim, c.lead))
    {
        o.victimCrew = true;
        o.crewX = victim->GetPositionX();
        o.crewY = victim->GetPositionY();
        o.crewZ = victim->GetPositionZ();
    }
    return o;
}

// ---- the party ----
// A member's actual combat progress (DungeonRun::MemberFact::actedMs, MemberParticipates): the time since it last cast a
// non-melee spell, swung in melee, or fired a ranged shot. A repeating Auto Shot or wand is between shots at a 1 Hz read
// and keeps its auto-repeat spell pointer set between them (and, for Auto Shot, while every shot keeps failing), so
// neither the tick nor that pointer tells a firing member from a wedged one: the shot count is the ledger's
// (runtime/RangedShotLedger.h), fed by the core's spell-cast hook. Without that hook a member with auto-repeat on counts
// as progressing, the fail-safe of the previous point-in-time read: no rescue on missing evidence.
uint32 ReadMemberParticipation(RunState& state, Player* bot, uint32 nowMs)
{
    DungeonRun::ParticipationClock& clock = state.participation[bot->GetGUID()];
    DungeonRun::RangedShotLedger& ledger = DungeonRun::RangedShotLedger::Instance();
    DungeonRun::ParticipationRead read;
    read.casting = bot->IsNonMeleeSpellCast(false, false, /*skipAutorepeat=*/true);
    read.meleeSwinging = bot->GetVictim() && bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING);
    read.ledgerArmed = ledger.Armed();
    read.autoRepeatOn = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL) != nullptr;
    read.observed = clock.observed;
    read.lastShots = clock.shots;
    read.shots = ledger.Count(bot->GetGUID().GetCounter());
    return DungeonRun::AdvanceParticipation(clock, read, nowMs);
}

// Slots of the lead's group as PartyEntry rows (the lead first). A slot that is not a host bot is a real player: it goes to Facts::players.
// #351: a raid run reads the same rows plus the raid's shape (RollUpRaid); the raid is the run's own flag AND the group as it is now, so a
// raid the core turned back into a party reads the party rules again.
void ReadParty(Ctx& c, Facts& f, bool& playerInGroup, fx::Config const& cfg)
{
    perfguard::ScopedWork perfParty("pass", "run", "party");
    Player* const lead = c.lead;
    f.unreadMemberSlots = 0;
    bool const raidRun = c.rec->raid && lead->GetGroup() && lead->GetGroup()->isRaidGroup();
    std::vector<fx::PartyEntry> party;
    std::vector<ObjectGuid> order;
    std::vector<std::string> names;
    order.push_back(lead->GetGUID());
    names.push_back(lead->GetName());
    if (Group* group = lead->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (slot.guid != lead->GetGUID() && order.size() < fx::kMaxMembers)
            {
                order.push_back(slot.guid);
                names.push_back(slot.name);
            }
    ai::DungeonPlan const* plan = c.rec->run.plan;
    auto const* step = DungeonRun::Current(c.rec->run);
    auto const* crossing = step && step->kind == ai::PlanStepKind::Portal ? step : nullptr;
    if (crossing && (crossing->flags & (ai::kPlanFlagLandingOnly | ai::kPlanFlagPartyBring)))
    {
        for (ObjectGuid guid : order)
            f.checkpointRoster.push_back(GuidKeyCompat(guid));
        DungeonRun::PinCheckpointRoster(c.rec->run, f.checkpointRoster);
    }
    auto const* stand = crossing && c.rec->run.step ? &plan->steps[c.rec->run.step - 1] : nullptr;
    GameObject* portal = crossing && crossing->entry ? lead->FindNearestGameObject(crossing->entry, 15.0f) : nullptr;
    // The direct-step test (#718): read only while the policy asks for it (a direct step is current, or the walk back's next point is one), as TortoiseBots
    // reads it before such a step. The lead bot reads it for every living member, so a follower that may not take the lead bot's line never passes the gate.
    float joinX = 0.0f, joinY = 0.0f, joinZ = 0.0f, joinGround = 0.0f;
    bool const joinWanted = DungeonRun::DirectJoinWanted(c.rec->run, joinX, joinY, joinZ) && lead->IsAlive() && lead->FindMap();
    if (joinWanted)
    {
        float const ground = directjoin::StepGround(lead, joinX, joinY, joinZ);
        joinGround = ground > INVALID_HEIGHT ? ground : joinZ;
    }
    f.directJoinSupported = true;
    f.directJoinRead = joinWanted;
    std::map<ObjectGuid, RunRec::RaidRole> roles;   // this tick's last known raid roles (a raid run only)
    for (size_t i = 0; i < order.size(); ++i)
    {
        Player* bot = i == 0 ? lead : ObjectAccessor::FindPlayer(order[i]);
        // The player whose binding the run started on, out of the world (a loading screen or a logout): a player off the plan's map, never an absent
        // bot. The policy holds a pull or a boss for him (PlayerHoldNote: "not in the instance", "offline") and counts nothing as dead.
        if (!bot && i != 0 && order[i] == c.rec->bindingPlayer)
        {
            ++c.R().members;
            playerInGroup = true;
            DungeonRun::PlayerFact p;
            p.name = names[i];
            p.alive = true;
            p.onMap = false;
            p.online = ObjectAccessor::FindConnectedPlayer(order[i]) != nullptr;
            p.yd = 1000.0f;
            f.players.push_back(p);
            continue;
        }
        // A member slot with no in-world player object (a human loading or offline) is neither a bot nor a player here: counted, so
        // the approach skip is not taken while it keeps its place in the party (DungeonRunPolicy: MoveSkipTeleWanted).
        if (!bot && i != 0)
            ++f.unreadMemberSlots;
        ++c.R().members;
        bool const host = bot ? h3::IsHostBot(bot) : false;
        if (bot && !host && i != 0)
        {
            if (InWorldPlayer(bot))
            {
                c.partyGuids.insert(bot->GetGUID());
                if (Pet* pet = bot->GetPet())
                    c.partyGuids.insert(pet->GetGUID());
                if (bot->IsAlive() && bot->GetMap() == lead->GetMap())
                    c.partyPlayers.push_back(bot);
            }
            // A real player in the group (not a bot): Facts::players. The run waits for him; C6 pauses a run that has one (player-in-group).
            playerInGroup = true;
            DungeonRun::PlayerFact p;
            p.name = names[i];
            p.alive = bot->IsAlive();
            p.ghost = bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
            p.onMap = InWorldPlayer(bot) && plan && bot->GetMapId() == plan->map;
            p.online = bot->IsInWorld();
            p.inCombat = bot->IsInCombat();
            p.yd = InWorldPlayer(bot) && bot->GetMap() == lead->GetMap() ? bot->GetDistance(lead) : 1000.0f;
            if (crossing && p.onMap && bot->FindMap() == lead->FindMap() && !bot->IsBeingTeleported())
            {
                p.portalGuid = GuidKeyCompat(bot->GetGUID());
                p.portalAtSource = stand && DistanceTo(bot, stand->x, stand->y, stand->z) <= 8.0f;
                p.portalLanded = DistanceTo(bot, crossing->x, crossing->y, crossing->z) <= crossing->radius;
            }
            // A same-copy portal transfer in progress (the client's near-teleport ack is pending): not on the map yet, but still his slot.
            if (crossing && !p.onMap && bot->IsInWorld() && bot->IsBeingTeleported() && bot->FindMap() &&
                bot->FindMap() == lead->FindMap() && plan && bot->GetMapId() == plan->map)
            {
                p.portalGuid = GuidKeyCompat(bot->GetGUID());
                p.transferring = true;
            }
            p.healthPct = bot->GetMaxHealth() ? uint32(uint64(bot->GetHealth()) * 100 / bot->GetMaxHealth()) : 100;
            f.players.push_back(p);
            continue;
        }
        fx::PartyEntry e;
        e.name = names[i];
        e.isLead = i == 0;
        e.present = InWorldPlayer(bot);
        if (!e.present)
        {
            ++c.R().membersAbsent;
            // A member out of the world keeps the role it was last seen in: RollUpRaid counts it dead in that role (an offline healer is not
            // "alive and able"), and there is no Player left to ask.
            if (raidRun)
                if (auto const known = c.rec->raidRoles.find(order[i]); known != c.rec->raidRoles.end())
                {
                    e.tank = known->second.tank;
                    e.healer = known->second.healer;
                    roles[order[i]] = known->second;
                }
            party.push_back(e);
            continue;
        }
        e.alive = bot->IsAlive();
        if (!e.alive)
        {
            c.partyGuids.insert(bot->GetGUID());
            if (Pet* pet = bot->GetPet())
                c.partyGuids.insert(pet->GetGUID());
            // Released already: the run's `revive party` leaves it alone, so it is no member that revive raised (#898).
            e.ghost = bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
            // A dead member still has a role in a raid: RollUpRaid counts its tank and healer totals and its core-down test on the row
            // (RollUpParty reads neither on a dead row). A party run reads nothing here, as before.
            if (raidRun)
            {
                e.tank = IsTankMember(bot);
                e.healer = PlayerbotAI::IsHeal(bot);
                roles[order[i]] = RunRec::RaidRole{ e.tank, e.healer };
            }
            party.push_back(e);
            continue;
        }
        e.tank = IsTankMember(bot);
        bool const sameMap = bot->GetMap() == lead->GetMap();
        e.inCombat = MemberInCombat(bot);
        e.healer = PlayerbotAI::IsHeal(bot);
        e.dps = !e.healer && !e.tank;
        if (raidRun)
            roles[order[i]] = RunRec::RaidRole{ e.tank, e.healer };
        uint8 const cls = bot->GetClass();
        {
            // #968 r2: a known spell, not the class (RunRezzerCounts). The rez hold is forced on here (ReadRezRoster), so a
            // druid counts with a Rebirth it can cast now: ReadRezRoster's own ranks and readiness (no cooldown, the reagent
            // in its bags), so a druid whose Rebirth is spent never keeps a near-wipe from its return.
            static uint32 const rebirth[] = {20748, 20747, 20742, 20739, 20484};
            bool knowsRebirth = false;
            if (cls == CLASS_DRUID)
                for (uint32 id : rebirth)
                {
                    if (knowsRebirth || !bot->HasSpell(id))
                        continue;
                    SpellInfo const* spell = sSpellMgr->GetSpellInfo(id, DIFFICULTY_NONE);
                    bool ready = spell && !bot->GetSpellHistory()->HasCooldown(id) &&
                        !(spell->GetCategory() && HasSpellCategoryCooldownCompat(bot, spell->GetCategory()));
                    for (uint32 k = 0; ready && k < MAX_SPELL_REAGENTS; ++k)
                        if (spell->Reagent[k] > 0 && spell->ReagentCount[k] > 0 &&
                            !bot->HasItemCount(uint32(spell->Reagent[k]), uint32(spell->ReagentCount[k])))
                            ready = false;
                    knowsRebirth = ready;
                    break; // the highest rank known decides, as ReadRezRoster's pick
                }
            bool const knowsOoc = (cls == CLASS_PRIEST || cls == CLASS_PALADIN || cls == CLASS_SHAMAN) &&
                h3::MemberKnowsOocResurrection(bot);
            e.canResurrect = fx::RunRezzerCounts(knowsOoc, knowsRebirth, true);
        }
        e.healthPct = bot->GetMaxHealth() ? uint32(uint64(bot->GetHealth()) * 100 / bot->GetMaxHealth()) : 100;
        e.usesMana = bot->GetPowerType() == POWER_MANA && bot->GetMaxPower(POWER_MANA) > 0;
        e.manaPct = e.usesMana ? uint32(uint64(bot->GetPower(POWER_MANA)) * 100 / bot->GetMaxPower(POWER_MANA)) : 100;
        PlayerbotAI* const memberAi = PlayerbotAIStorage::Instance().GetAI(bot);
        if (memberAi)
            e.eating = memberAi->HasSeatedMeal(false) || memberAi->HasSeatedMeal(true);

        MemberFact& m = e.fact;
        m.name = e.name;
        m.portalGuid = GuidKeyCompat(bot->GetGUID());
        m.portalReady = portal && sameMap && portal->isSpawned() && !bot->IsBeingTeleported() &&
            bot->GetGameObjectIfCanInteractWith(portal->GetGUID()) == portal;
        // A meal or drink holds it seated too: the revive bring waits for it to stand up before the teleport (#898).
        m.resting = e.eating || bot->GetStandState() != UNIT_STAND_STATE_STAND;
        m.yd = bot == lead ? 0.0f : sameMap ? bot->GetDistance(lead) : 1000.0f;
        m.dz = sameMap ? bot->GetPositionZ() - lead->GetPositionZ() : 0.0f;
        // A member this far below the lead bot may have fallen through the floor: read its own walk back (once per 5 s)
        // so a ramp or stairs it can walk are no fall (DungeonRun::FellThroughNoWalk).
        if (sameMap && !e.isLead && m.dz < -DungeonRun::kFellDeepDzYd)
            ReadMemberWayBack(c, bot, lead, m);
        m.inCombat = e.inCombat;
        m.pullHeld = memberAi && memberAi->HasPullWindow(); // #1016: still in the pull's join window
        m.healthPct = e.healthPct;
        m.x = bot->GetPositionX();
        m.y = bot->GetPositionY();
        m.z = bot->GetPositionZ();
        m.inWater = sameMap && (bot->IsInWater() || IsUnderwaterCompat(bot)); // the party is no dry-ground party: the water release's shallow margin holds only while nobody is in the water
        m.healer = e.healer;
        m.tank = e.tank;
        m.manaPct = e.manaPct;
        // The pull's healer gate (DungeonRun::HealerOutOfReach): a healer's sight line to the lead bot, read fresh each tick (one LOS query a healer).
        // A raid run reads none: HealerOutOfReach returns early on raid.on, so the gate's one query a healer would answer nothing.
        m.healerSight = bot == lead || raidRun || (e.healer && sameMap && IsWithinLOSInMapCompat(bot, lead));
        m.core = m.tank || m.healer;
        m.level = bot->GetLevel();
        // G8: the mage's Polymorph, and with AiPlayerbot.DungeonRunAutoCc the families every class carries: a priest's Shackle Undead, a warlock's Banish
        // and Fear, a rogue's Sap, a druid's Hibernate, a hunter's Freezing Trap and Scare Beast, a paladin's Repentance. A rogue's pre-pull Sap trigger
        // also needs a real player master, which a bot-led run does not have (canSap stays false there).
        m.polymorph = cls == CLASS_MAGE && KnowsPolymorph(bot);
        if (f.autoCc)
        {
            m.cc = KnownRunCc(bot, c);
            m.canSap = (m.cc & DungeonRun::CcBit(DungeonRun::CcFamily::Sap)) && memberAi && memberAi->HasRealPlayerMaster() &&
                !memberAi->HasStrategy("no sap", BotState::BOT_STATE_NON_COMBAT);
            Pet* const pet = cls == CLASS_WARLOCK ? bot->GetPet() : nullptr;
            CreatureTemplate const* const petTemplate = pet ? pet->GetCreatureTemplate() : nullptr;
            m.succubus = petTemplate && pet->IsAlive() && pet->IsInWorld() && petTemplate->family == CREATURE_FAMILY_SUCCUBUS;
        }
        m.offPlanMap = plan && bot->GetMapId() != plan->map;
        m.otherCopy = bot->GetMapId() == lead->GetMapId() && bot->GetInstanceId() != lead->GetInstanceId();
        m.offMapReturnable = false;         // no return teleports on ForeverCore (GM power, forced off): "not returnable" is the do-less answer
        // Progress: ms since the member last actually acted (a cast, a melee swing or a fired ranged shot, ReadMemberParticipation).
        m.actedMs = ReadMemberParticipation(*c.state, bot, c.nowMs);
        if (joinWanted && !e.isLead)
        {
            directjoin::FollowerRead const join = directjoin::ReadFollower(bot, lead, c.map, joinX, joinY, joinZ, joinGround);
            c.R().pathQueries += join.pathQueries;
            c.R().losQueries += join.losQueries;
            m.withLead = RemoteCommander::ChooseDirectJoin(join.horizontalToLead, join.verticalToLead, join.seesLead, join.pathComplete,
                join.pathLength, join.ownLine) != RemoteCommander::DirectJoin::None;
        }
        // The count answers one question the policy asks (`attackers == 0`, `> 0`), and kMaxListed is far past that: a dense raid pull costs a member a
        // bounded pass over its attacker set (and its pet's), not the whole pack.
        uint32 looked = 0;
        auto countAttacker = [&](Unit* attacker)
        {
            if (looked >= fx::kMaxListed)
                return false;
            ++looked;
            if (attacker && attacker->IsAlive() && !sServerFacade.IsFriendlyTo(attacker, lead))
                ++m.attackers;
            return true;
        };
        for (Unit* attacker : bot->getAttackers())
            if (!countAttacker(attacker))
                break;
        if (Pet* pet = bot->GetPet())
            if (pet->IsAlive() && pet->IsInWorld())
                for (Unit* attacker : pet->getAttackers())
                    if (!countAttacker(attacker))
                        break;
        c.partyGuids.insert(bot->GetGUID());
        if (Pet* pet = bot->GetPet())
            c.partyGuids.insert(pet->GetGUID());
        if (sameMap)
        {
            c.partyPlayers.push_back(bot);
            c.bots.push_back(bot);
        }
        party.push_back(e);
    }
    // Bounded: a clock is dropped after kParticipationForgetMs unseen, and the oldest ones once the map is full.
    if (c.state->participation.size() > DungeonRun::kParticipationClocksMax)
        DungeonRun::PruneParticipationClocks(c.state->participation, c.nowMs);
    // Who judges "the group can attack it": the lead, else the first living bot on its map that is not charmed.
    if (lead->IsAlive() && !lead->IsCharmed())
        c.judge = lead;
    else
        for (Player* bot : c.bots)
            if (bot->IsAlive() && !bot->IsCharmed())
            {
                c.judge = bot;
                break;
            }
    fx::RollUpParty(f, party);
    if (raidRun)
    {
        c.rec->raidRoles = std::move(roles);
        fx::RollUpRaid(f, party, cfg);
    }
}

// Both objects stand on the SAME Map object (the same instance of the same map): a null map (not placed, teleporting) is never "the same". GetMapId() alone
// equals for two copies of one dungeon, and GetDistance across them compares coordinates of different worlds.
bool SameMapObject(WorldObject const* a, WorldObject const* b)
{
    Map const* const map = a ? a->FindMap() : nullptr;
    return map && b && map == b->FindMap();
}

// ---- the rez hold's roster (N6; commands/Commander.cpp:10474 ReadRezRoster, the same reads) ----
// RezHoldPolicy.h decides from this roster whether the regroup HOLDS for a resurrection (the priest's own AI raises the dead where they lie), waits for the
// resurrector's mana, or sends `revive party`. AiPlayerbot.DungeonRunRezHold (default false on Turtle) is FORCED ON here: M6's first live test showed the
// fixed 15 s wait (kPartyRezWaitMs) releasing the dead before a priest that had to walk or drink first could cast (10 s cast + reaction). Read only while
// someone is dead, like the Turtle glue. "No resurrector" (no priest, paladin, shaman or druid, or none with the spell ready) is the policy's own SendRevive
// verdict: the practice revive stays the fallback. Group slots are read directly (the dead are not in c.bots).
void ReadRezRoster(Ctx& c, Facts& f)
{
    using RezHold::RezClass;
    static uint32 const priest[] = {20770, 10881, 10880, 2010, 2006};
    static uint32 const paladin[] = {20773, 20772, 10324, 10322, 7328};
    static uint32 const shaman[] = {20777, 20776, 20610, 20609, 2008};
    static uint32 const druid[] = {20748, 20747, 20742, 20739, 20484};
    Player* const lead = c.lead;
    Group* const group = lead->GetGroup();
    if (!group)
        return;
    std::vector<Player*> bots;
    bots.push_back(lead);
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (slot.guid != lead->GetGUID() && bots.size() < fx::kMaxMembers)
            if (Player* bot = ObjectAccessor::FindPlayer(slot.guid))
                if (h3::IsHostBot(bot) && InWorldPlayer(bot))
                    bots.push_back(bot);
    f.rezHold = true;
    std::vector<Player*> memberBots;      // parallel to f.rezMembers
    std::vector<WorldObject*> memberBody; // ... the body of a dead member (its corpse, else the bot itself: not released yet)
    for (Player* bot : bots)
    {
        RezHold::Member m;
        m.name = bot->GetName();
        m.healer = PlayerbotAI::IsHeal(bot);
        m.tank = IsTankMember(bot);
        if (!bot->IsAlive())
        {
            m.dead = true;
            Corpse* corpse = bot->GetCorpse();
            WorldObject* body = corpse ? static_cast<WorldObject*>(corpse) : static_cast<WorldObject*>(bot);
            // Review fix 5: the same Map object (the instance), not only the same map id: a body in another copy of this dungeon is as far as another map.
            m.corpseYd = SameMapObject(body, lead) ? body->GetDistance(lead) : 1000.0f;
            m.placed = true;
            m.bodyX = body->GetPositionX();
            m.bodyY = body->GetPositionY();
            m.bodyZ = body->GetPositionZ();
            if (IsResurrectRequestedCompat(bot))
                f.rezInProgress = true;         // raised: the request waits for the bot to accept it
            f.rezMembers.push_back(m);
            memberBots.push_back(bot);
            memberBody.push_back(body);
            continue;
        }
        m.inCombat = bot->IsInCombat();
        uint32 const* list = nullptr;
        uint8 const cls = bot->GetClass();
        switch (cls)
        {
            case CLASS_PRIEST: list = priest; m.rez = RezClass::Priest; break;
            case CLASS_PALADIN: list = paladin; m.rez = RezClass::Paladin; break;
            case CLASS_SHAMAN: list = shaman; m.rez = RezClass::Shaman; break;
            case CLASS_DRUID: list = druid; m.rez = RezClass::Druid; break;
            default: break;
        }
        m.blocksDruid = (cls == CLASS_PRIEST || cls == CLASS_PALADIN || cls == CLASS_SHAMAN) &&
            SameMapObject(bot, lead) && bot->GetDistance(lead) <= sPlayerbotAIConfig.sightDistance;
        uint32 spellId = 0;
        for (size_t i = 0; list && i < 5 && !spellId; ++i)
            if (bot->HasSpell(list[i]))
                spellId = list[i];
        SpellInfo const* spell = spellId ? sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE) : nullptr;
        bool ready = spell && !bot->GetSpellHistory()->HasCooldown(spellId) && !(spell->GetCategory() && HasSpellCategoryCooldownCompat(bot, spell->GetCategory()));
        for (uint32 k = 0; ready && k < MAX_SPELL_REAGENTS; ++k)
            if (spell->Reagent[k] > 0 && spell->ReagentCount[k] > 0 && !bot->HasItemCount(uint32(spell->Reagent[k]), uint32(spell->ReagentCount[k])))
                ready = false;
        if (!ready)
            m.rez = RezClass::None;
        else
        {
            m.mana = bot->GetPower(POWER_MANA);
            uint32 const manaCost = TbSpellHelpers::ManaCost(spell);
            m.rezCost = manaCost ? manaCost : TbSpellHelpers::ManaCostPct(spell) * bot->GetCreateMana() / 100;
        }
        if (list)
            if (Spell* casting = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
                if (SpellInfo const* info = casting->GetSpellInfo())
                    for (size_t k = 0; k < 5; ++k)
                        if (info->Id == list[k])
                            f.rezInProgress = true;
        m.placed = true;
        m.x = bot->GetPositionX();
        m.y = bot->GetPositionY();
        m.z = bot->GetPositionZ();
        f.rezMembers.push_back(m);
        memberBots.push_back(bot);
        memberBody.push_back(nullptr);
    }
    // Sight, for the hold's note: one ray per living rezzer to the body the run expects raised first (the policy's own pick).
    int const target = RezHold::PickTarget(f.rezMembers);
    WorldObject* const body = target >= 0 ? memberBody[static_cast<size_t>(target)] : nullptr;
    for (size_t i = 0; body && i < f.rezMembers.size(); ++i)
    {
        RezHold::Member& m = f.rezMembers[i];
        if (!m.dead && m.rez != RezClass::None && SameMapObject(memberBots[i], body))
        {
            ++c.R().losQueries;
            m.seesBody = memberBots[i]->IsWithinLOSInMap(body);
        }
    }
}

// ---- engaged units: the units on the attacker sets of the bots and their pets, and their victims (Commander.cpp:8860-8937) ----
void AddEngaged(Ctx& c, Unit* other, std::unordered_set<ObjectGuid>& seen, std::vector<fx::EngagedObs>& out,
    std::unordered_map<ObjectGuid, std::vector<uint64>> const& victims)
{
    if (!other || !other->IsAlive() || c.partyGuids.count(other->GetGUID()) || sServerFacade.IsFriendlyTo(other, c.lead) || !seen.insert(other->GetGUID()).second)
        return;
    fx::EngagedObs e;
    e.handle = c.H(other->GetGUID());
    e.entry = other->GetEntry();
    e.x = other->GetPositionX();
    e.y = other->GetPositionY();
    e.z = other->GetPositionZ();
    e.distLead = other->GetMap() == c.lead->GetMap() ? c.lead->GetDistance(other) : 1000.0f;
    e.attackable = !c.judge || c.judge->IsValidAttackTarget(other);
    e.evading = other->IsCreature() && static_cast<Creature*>(other)->IsInEvadeMode();
    e.cannotReach = other->IsCreature() && static_cast<Creature*>(other)->CanNotReachTarget();
    e.fleeing = IsFleeingMob(other);
    e.summon = other->IsSummon();
    e.health = other->GetHealth();
    e.maxHealth = other->GetMaxHealth();
    if (auto const hit = victims.find(other->GetGUID()); hit != victims.end())
    {
        e.partyHits = true;
        e.partyHitters = hit->second;
        std::sort(e.partyHitters.begin(), e.partyHitters.end());
    }
    bool inMeleeReach = false;
    if (Unit* victim = other->GetVictim())
    {
        e.hitsParty = c.partyGuids.count(victim->GetGUID()) != 0;
        e.victimPet = e.hitsParty && !victim->IsPlayer();
        if (e.hitsParty && victim->IsPlayer())
            e.victimBot = victim->GetName();
        // It can hurt that victim now: within melee reach of it (a crab under the water stands 7-12 yd below the bot it targets).
        inMeleeReach = e.hitsParty && other->IsWithinMeleeRange(victim);
    }
    e.immobile = RootedCompat(other) || other->HasUnitState(UNIT_STATE_STUNNED);
    // Or it casts at a party bot or pet (a caster in the water hits from where it stands): any generic, channelled or auto-repeat cast.
    bool castsAtParty = false;
    for (CurrentSpellTypes const type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL, CURRENT_AUTOREPEAT_SPELL})
        if (Spell const* cast = other->GetCurrentSpell(type))
        {
            if (c.partyGuids.count(SpellUnitTargetGuidCompat(cast)))
                castsAtParty = true;
            // Best Served Cold is a self-cast. Clawbert at 1 HP alone cannot
            // prove the Behemoth was alive and close enough to start eating.
            if (e.entry == 247207 && other->GetMapId() == 2974 && type == CURRENT_GENERIC_SPELL &&
                cast->GetSpellInfo() && cast->GetSpellInfo()->Id == 1245095)
                c.rec->clawbertEatCast = true;
        }
    // Or it hurt the party in the last kHurtPartyWindowMs: the instant casts (a creature's Shoot or Throw) never show as a current spell.
    e.reachesTarget = fx::UnitReachesTarget(inMeleeReach, castsAtParty,
        run::hurtlog::Within(c.lead->GetInstanceId(), GuidKeyCompat(other->GetGUID()), GameTime::GetGameTimeMS()));
    e.caster = other->GetMaxPower(POWER_MANA) > 0;
    e.creature = other->IsCreature();
    e.creatureType = other->GetCreatureType();
    e.normalRank = other->IsCreature() && CreatureRankCompat(static_cast<Creature*>(other)) == 0;
    e.level = other->GetLevel();
    e.polymorphed = RunCcHeld(other, c.autoCc);
    e.ccRemainMs = e.polymorphed ? RunCcRemainingMs(other, c.autoCc) : 0;
    e.ccImmune = RunCcImmune(other, c.autoCc);
    out.push_back(e);
}

bool ReadOwnFightUnits(Ctx& c, std::vector<DungeonRun::OwnUnitFact>& ownFight)
{
    ai::DungeonPlan const* plan = c.rec->run.plan;
    if (!c.map || !plan || c.map->GetId() != plan->map)
        return false;
    // The fight's own units and every unit it engaged (the kill count's watch: a death within the fight-end's
    // grace counts for the step, whatever killed it), one object lookup each and each handle once.
    std::unordered_set<std::uint64_t> seenOwn;
    auto resolve = [&](std::uint64_t handle)
    {
        if (!seenOwn.insert(handle).second)
            return;
        DungeonRun::OwnUnitFact fact;
        fact.guid = handle;
        ObjectGuid guid;
        if (c.state->handles.Resolve(handle, guid))
        {
            Unit* unit = ObjectAccessor::GetUnit(*c.lead, guid);
            fact.state = !unit ? DungeonRun::OwnUnitState::Gone : !unit->IsAlive() ? DungeonRun::OwnUnitState::Dead : DungeonRun::OwnUnitState::Alive;
            if (unit)
            {
                fact.entry = unit->GetEntry();
                fact.x = unit->GetPositionX();
                fact.y = unit->GetPositionY();
                fact.z = unit->GetPositionZ();
                if (!unit->IsAlive() && unit->IsCreature())
                    fact.corpseRemainSec = CorpseRemainSec(static_cast<Creature const*>(unit));
            }
        }
        ownFight.push_back(fact);            // an unresolved handle stays Unknown: it never ends a step
    };
    for (std::uint64_t handle : c.rec->run.ownFightGuids)
        resolve(handle);
    for (std::uint64_t handle : c.rec->run.fightEngagedGuids)
        resolve(handle);
    for (std::uint64_t handle : c.rec->run.fightGraceGuids)
        resolve(handle);
    // A joiner skirmish's stragglers: no round of the row waits on them, but a corpse inside their watch's window
    // is still the step's kill (Run::skirmishWatch*), whatever fight takes the tick.
    for (auto const& watched : c.rec->run.skirmishWatchSince)
        resolve(watched.first);
    // The units the fight's shape names (the fight-end line's engaged list): a unit the engaged watch above filtered or lost
    // (a step change, a passed unit) is still asked for, so its death counts for the line that names it (#961, dme-10b).
    if (c.rec->run.fighting)
        for (auto const& shapeUnit : c.rec->run.fightShape.units)
            if (shapeUnit.guid)
                resolve(shapeUnit.guid);
    return true;
}

// A party member a creature holds with a damage-break charm (Possess 17244): it is the party's single-target damage
// target until its hp reaches the break line, so its hp loss is fight progress even while the charmer is immune and
// untargetable. It is listed among the engaged units with the charmer's entry and its own name for the note.
void AddCharmedAlly(Ctx& c, Player* ally, std::unordered_set<ObjectGuid>& seen, std::vector<fx::EngagedObs>& out,
    std::unordered_map<ObjectGuid, std::vector<uint64>> const& victims)
{
    if (!ally || !ally->IsAlive() || !c.partyGuids.count(ally->GetGUID()) ||
        !seen.insert(ally->GetGUID()).second)
        return;
    ObjectGuid const charmerGuid = ally->GetCharmerGUID();
    if (charmerGuid.IsEmpty() || charmerGuid.IsPlayer())
        return;
    std::uint32_t const breakBelowPct = ai::HeldCharmBreakBelowPct(
        [ally](std::uint32_t spellId) { return ally->HasAura(spellId); });
    if (!breakBelowPct)
        return;
    fx::EngagedObs e;
    e.handle = c.H(ally->GetGUID());
    e.entry = 0;
    e.hostile = false;
    e.x = ally->GetPositionX();
    e.y = ally->GetPositionY();
    e.z = ally->GetPositionZ();
    e.distLead = ally->GetMap() == c.lead->GetMap() ? c.lead->GetDistance(ally) : 1000.0f;
    e.attackable = !c.judge || c.judge->IsValidAttackTarget(ally);
    e.health = ally->GetHealth();
    e.maxHealth = ally->GetMaxHealth();
    if (auto const hit = victims.find(ally->GetGUID()); hit != victims.end())
    {
        e.partyHits = true;
        e.partyHitters = hit->second;
        std::sort(e.partyHitters.begin(), e.partyHitters.end());
    }
    if (Unit* victim = ally->GetVictim())
    {
        e.hitsParty = c.partyGuids.count(victim->GetGUID()) != 0;
        e.victimPet = e.hitsParty && !victim->IsPlayer();
        if (e.hitsParty && victim->IsPlayer())
            e.victimBot = victim->GetName();
    }
    e.creature = false;
    e.creatureType = ally->GetCreatureType();
    e.level = ally->GetLevel();
    if (Unit* charmer = ObjectAccessor::GetUnit(*ally, charmerGuid))
        e.charmedByEntry = charmer->GetEntry();
    e.charmedAllyName = ally->GetName();
    out.push_back(e);
}

void ReadEngaged(Ctx& c, Facts& f)
{
    // victim -> the handles of the bots and pets that have it as their victim (UnitFact::partyHitters)
    std::unordered_map<ObjectGuid, std::vector<uint64>> victims;
    for (Player* bot : c.bots)
    {
        if (!bot->IsAlive())
            continue;
        if (Unit* v = bot->GetVictim())
            victims[v->GetGUID()].push_back(c.H(bot->GetGUID()));
        if (Pet* pet = bot->GetPet())
            if (pet->IsAlive() && pet->IsInWorld())
                if (Unit* v = pet->GetVictim())
                    victims[v->GetGUID()].push_back(c.H(pet->GetGUID()));
    }
    std::unordered_set<ObjectGuid> seen;
    std::vector<fx::EngagedObs> obs;
    // The read's world work is bounded by visits, not by the pack: every non-null candidate (an attacker set entry, a victim, a PvE combat reference)
    // spends one, and the budget stops the pass (fx::CombatBudget). In a dense pull 40 bots can all carry the same pack on their sets; past the budget
    // the tick stops reading and says the read was incomplete.
    fx::CombatBudget budget;
    // One line per living bot for CritterOnlyCombat: the bot's combat flag, and whether every combat partner it contributed is an ambient unit
    // (a critter or a one-hp creature). A candidate is noted before the engaged filters, so a party member or a friendly still reads as a real
    // partner (a charmed bot fighting the party keeps the fight real).
    std::vector<fx::CombatPartners> partners;
    partners.reserve(c.bots.size());
    auto visit = [&](Unit* unit) -> bool
    {
        if (!unit)
            return true;
        if (!budget.Take())
            return false;
        AddEngaged(c, unit, seen, obs, victims);
        return true;
    };
    for (Player* bot : c.bots)
    {
        if (!bot->IsAlive())
            continue;
        Pet* const pet = bot->GetPet();
        bool const petInCombat = pet && pet->IsAlive() && pet->IsInWorld() && pet->IsInCombat();
        bool const botInCombat = bot->IsInCombat();
        bool botSaw = false, botReal = false, petSaw = false, petReal = false;
        auto note = [&](Unit* unit, bool petSide)
        {
            if (!unit)
                return;
            (petSide ? petSaw : botSaw) = true;
            if (!IsAmbientCritter(unit))
                (petSide ? petReal : botReal) = true;
        };
        auto visitPartner = [&](Unit* unit, bool petSide) -> bool
        {
            note(unit, petSide);
            return visit(unit);
        };
        bool ok = true;
        for (Unit* attacker : bot->getAttackers())
            if (!(ok = visitPartner(attacker, false)))
                break;
        if (ok)
            ok = visitPartner(bot->GetVictim(), false);
        // A unit in combat with the bot that neither attacks it nor is its victim: one that only holds it on its threat
        // list. Shadowfang Keep live run 3 (2026-11-23): Arugal 10000 on the courtyard wall (IMMUNE_TO_PC, nobody can
        // fight him) held the tank and the healer in combat at 0 threat; this read never saw him, the fight read as a stale
        // flag with nothing engaged, and "a fight lasted more than 180 s (kept on by nothing hostile engaged)" paused the
        // run twice. Read here, he is an engaged unit the group cannot attack, and UnattackableOnlyFight lets the fight go.
        if (ok)
            for (auto const& ref : bot->GetCombatManager().GetPvECombatRefs())
            {
                // The reference itself is the candidate: it spends the visit before the suppression filter, so a bot carrying many filtered
                // references cannot walk them for free.
                if (!budget.Take())
                {
                    ok = false;
                    break;
                }
                Unit* other = ref.second ? ref.second->GetOther(bot) : nullptr;
                note(other, false);
                if (ref.second && ref.second->IsSuppressedFor(bot))
                    continue;
                AddEngaged(c, other, seen, obs, victims);
            }
        if (ok)
            if (pet && pet->IsAlive() && pet->IsInWorld())
            {
                for (Unit* attacker : pet->getAttackers())
                    if (!(ok = visitPartner(attacker, true)))
                        break;
                if (ok)
                    ok = visitPartner(pet->GetVictim(), true);
                // The pet's own PvE combat references, read like the bot's above: a hostile that holds the pet in combat
                // without attacking it or being its victim is an engaged unit too, so a released swimmer (#1248) can never
                // clear the combat of a pet that is fighting something else.
                if (ok)
                    for (auto const& ref : pet->GetCombatManager().GetPvECombatRefs())
                    {
                        if (!budget.Take())
                        {
                            ok = false;
                            break;
                        }
                        Unit* other = ref.second ? ref.second->GetOther(pet) : nullptr;
                        note(other, true);
                        if (ref.second && ref.second->IsSuppressedFor(pet))
                            continue;
                        AddEngaged(c, other, seen, obs, victims);
                    }
            }
        // The bot and its pet carry the combat flag separately: each one in combat must have a partner read to explain it, and every
        // partner must be ambient. A pet in combat with a unit of a kind this read does not list (a PvE reference of the pet) keeps
        // the fight, never a critter-only answer.
        fx::CombatPartners read;
        read.inCombat = botInCombat || petInCombat;
        read.read = (!botInCombat || botSaw) && (!petInCombat || petSaw);
        read.allAmbient = !botReal && !petReal;
        partners.push_back(std::move(read));
        if (!ok)
            break;
    }
    // A party member under a damage-break possession is not on the hostile attacker read above (the party guid set
    // filters it out): list it explicitly so its hp loss counts as fight progress and the note names it.
    for (Player* member : c.partyPlayers)
        AddCharmedAlly(c, member, seen, obs, victims);
    std::vector<DungeonRun::OwnUnitFact> ownFight;
    bool const ownFightRead = ReadOwnFightUnits(c, ownFight);
    ai::DungeonPlan const* plan = c.rec->run.plan;
    size_t cut = 0;
    bool const complete = budget.Complete();
    // A complete read whose every partner is an ambient unit: the party's combat flag is a critter's, not a fight.
    bool const critterOnly = complete && fx::CritterOnlyCombat(partners);
    fx::ReadFightFacts(f, plan, obs, ownFightRead ? &ownFight : nullptr, &cut, complete, critterOnly);
    c.R().listsCut += uint32(cut + budget.cut);
    // The members' own engaged lists (CombatDropTick): in combat only, the units on the member's and its pet's attacker sets. Every candidate spends
    // the visit budget before the filter (a filtered one included), each member's list stops at kMaxListed, and a member whose list was cut stays
    // unread: the drops that reason over a member's whole list (HeldByUnattackable, HeldByFarUnitsOnly) need every unit read. The member's bot is
    // resolved once from the party's list rather than by scanning it.
    std::unordered_map<std::string, Player*> byName;
    byName.reserve(c.bots.size());
    for (Player* b : c.bots)
        byName.emplace(b->GetName(), b);
    for (MemberFact& m : f.members)
    {
        if (!m.inCombat)
            continue;
        auto const known = byName.find(m.name);
        if (known == byName.end())
            continue;
        Player* bot = known->second;
        std::unordered_set<ObjectGuid> mseen;
        std::vector<fx::EngagedObs> mobs;
        std::unordered_map<ObjectGuid, std::vector<uint64>> const none;
        bool read = true, budgetOut = false;
        auto listVisit = [&](Unit* unit) -> bool
        {
            if (!unit)
                return true;
            if (!budget.Take())
            {
                read = budgetOut = false;
                return false;
            }
            AddEngaged(c, unit, mseen, mobs, none);
            return true;
        };
        for (Unit* attacker : bot->getAttackers())
        {
            if (mobs.size() >= fx::kMaxListed)
            {
                read = false;
                break;
            }
            if (!listVisit(attacker))
                break;
        }
        if (read)
            listVisit(bot->GetVictim());
        if (read)
            if (Pet* pet = bot->GetPet())
                if (pet->IsAlive() && pet->IsInWorld())
                {
                    for (Unit* attacker : pet->getAttackers())
                    {
                        if (mobs.size() >= fx::kMaxListed)
                        {
                            read = false;
                            break;
                        }
                        if (!listVisit(attacker))
                            break;
                    }
                    if (read)
                        listVisit(pet->GetVictim());
                }
        for (fx::EngagedObs const& e : mobs)
            if (!fx::AmbientUnit(e) && m.engaged.size() < fx::kMaxListed)
                m.engaged.push_back(fx::EngagedFact(e));
        m.engagedRead = read;
        if (budgetOut)
            break;
    }
}

// ---- the guard reads (Commander.cpp:9522 ReadReachFacts, :9661 ReadGuardFacts, GuardRead::Lead only: a bot-led party has no raid) ----
void ReadGuard(Ctx& c, Facts& f)
{
    Player* const lead = c.lead;
    PlayerbotAI* leadAi = PlayerbotAIStorage::Instance().GetAI(lead);
    if (!leadAi || !lead->IsInWorld())
    {
        NotKnownField(c, "leadStaying");
        return;
    }
    if (lead->IsAlive())
    {
        // The pull in flight: the lead's own pull is still reaching its target (the target has not come for it).
        PullStrategy* pull = PullStrategy::Get(leadAi);
        // #1016: the pull strategy itself still running (a stand pull's tank walk back waits for its end).
        c.lo.pullRead = true;
        c.lo.pullActive = pull && (pull->HasPullStarted() || pull->IsCommandActive());
        Unit* target = pull && pull->IsCommandActive() && pull->HasTarget() && pull->GetReturnStartTime() == 0 ? pull->GetTarget() : nullptr;
        if (target)
        {
            std::unordered_set<ObjectGuid> seen;
            // The candidates across the roster are bounded like the fight read: a filtered candidate spends its visit too, and a cut read cannot say
            // the pull met nothing, so at least one aggro counts (stopping the pull is the cheap side of that question).
            fx::CombatBudget budget;
            for (Player* bot : c.bots)
            {
                if (!bot->IsAlive())
                    continue;
                bool ok = true;
                for (Unit* attacker : bot->getAttackers())
                {
                    if (!budget.Take())
                    {
                        ok = false;
                        break;
                    }
                    if (!attacker || !attacker->IsAlive() || !attacker->IsCreature() || sServerFacade.IsFriendlyTo(attacker, lead))
                        continue;
                    Unit* victim = attacker->GetVictim();
                    if (victim && c.partyGuids.count(victim->GetGUID()) && attacker != target &&
                        DungeonRun::ReachAggroCounts(attacker->GetDistance(target)) && seen.insert(attacker->GetGUID()).second)
                        ++c.lo.reachAggro;
                }
                if (!ok)
                {
                    c.R().listsCut += uint32(budget.cut);
                    c.lo.reachAggro = std::max<uint32>(c.lo.reachAggro, 1);
                    break;
                }
            }
            Unit* victim = target->GetVictim();
            c.lo.reaching = !(victim && c.partyGuids.count(victim->GetGUID()));
        }
    }
    c.lo.guardRead = true;
    if (DungeonRun::GuardReadMode(lead->IsAlive(), c.lo.isTank, false, false) != DungeonRun::GuardRead::Lead)
        return;
    c.lo.staying = leadAi->HasStrategy("stay", BotState::BOT_STATE_COMBAT) || leadAi->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT);
    if (c.lo.staying)
    {
        ai::PositionMap& posMap = leadAi->GetAiObjectContext()->GetValue<ai::PositionMap&>("position")->Get();
        auto const stay = posMap.find("stay");
        if (stay != posMap.end() && stay->second.isSet() && stay->second.mapId == lead->GetMapId())
        {
            c.lo.stayKnown = true;
            c.lo.stayX = stay->second.x;
            c.lo.stayY = stay->second.y;
            c.lo.stayZ = stay->second.z;
        }
    }
    Unit* nearestHit = nullptr;
    float nearestHitYd = 0.0f;
    for (Unit* attacker : lead->getAttackers())
        if (attacker && attacker->IsAlive() && attacker->GetVictim() == lead && attacker->IsWithinMeleeRange(lead))
        {
            c.lo.hit = true;
            float const yd = lead->GetDistance(attacker);
            if (attacker->IsCreature() && !c.partyGuids.count(attacker->GetGUID()) &&
                !sServerFacade.IsFriendlyTo(attacker, lead) && (!nearestHit || yd < nearestHitYd))
            {
                nearestHit = attacker;
                nearestHitYd = yd;
            }
        }
    if (nearestHit)
    {
        UnitFact& u = c.lo.attacker;
        u.guid = c.H(nearestHit->GetGUID());
        u.entry = nearestHit->GetEntry();
        u.distLead = nearestHitYd;
        u.evading = static_cast<Creature*>(nearestHit)->IsInEvadeMode();
        u.engaged = true;
        u.hitting = true;
        u.attackable = lead->IsValidAttackTarget(nearestHit);
        c.lo.hasAttacker = true;
    }
    // Living mobs whose victim is a party bot (or pet) other than the lead within kGuardYd of it.
    std::unordered_set<ObjectGuid> partyVictims, seen;
    for (Player* bot : c.bots)
    {
        if (!bot->IsAlive())
            continue;
        if (Unit* v = bot->GetVictim())
            partyVictims.insert(v->GetGUID());
        if (Pet* pet = bot->GetPet())
            if (pet->IsAlive() && pet->IsInWorld())
                if (Unit* v = pet->GetVictim())
                    partyVictims.insert(v->GetGUID());
    }
    auto addAttackers = [&](Unit* victim, bool healer, bool petVictim, bool tankVictim)
    {
        for (Unit* attacker : victim->getAttackers())
        {
            if (!attacker || !attacker->IsAlive() || attacker->GetVictim() != victim ||
                c.partyGuids.count(attacker->GetGUID()) || sServerFacade.IsFriendlyTo(attacker, lead) ||
                !seen.insert(attacker->GetGUID()).second)
                continue;
            if (f.partyAttackers.size() >= fx::kMaxListed)
            {
                ++c.R().listsCut;
                return;
            }
            UnitFact u;
            u.guid = c.H(attacker->GetGUID());
            u.entry = attacker->GetEntry();
            u.distLead = lead->GetDistance(attacker);
            u.x = attacker->GetPositionX();
            u.y = attacker->GetPositionY();
            u.z = attacker->GetPositionZ();
            // A hold's guard picks only a unit within the hold's radius of its spot (GuardEligible): distSpot is that
            // distance, read as the patrollers' fromPoint and the hold area are (3D, TbRunFactsPure.h). -1 elsewhere.
            if (ai::PlanStep const* const hold = DungeonRun::Current(c.rec->run); hold && hold->kind == ai::PlanStepKind::Hold)
                u.distSpot = fx::Dist3(u.x, u.y, u.z, hold->x, hold->y, hold->z);
            u.evading = attacker->IsCreature() && static_cast<Creature*>(attacker)->IsInEvadeMode();
            u.creatureType = attacker->GetCreatureType();
            u.normalRank = attacker->IsCreature() && CreatureRankCompat(static_cast<Creature*>(attacker)) == 0;
            u.caster = attacker->GetMaxPower(POWER_MANA) > 0;
            u.level = attacker->GetLevel();
            u.polymorphed = RunCcHeld(attacker, c.autoCc);
            u.ccRemainMs = u.polymorphed ? RunCcRemainingMs(attacker, c.autoCc) : 0;
            u.ccImmune = RunCcImmune(attacker, c.autoCc);
            u.partyHits = partyVictims.count(attacker->GetGUID()) != 0;
            u.engaged = true;
            u.health = attacker->GetHealth(); // the unit's real hp (the stand-pull hold's give-up reads party damage from it, #949 L1)
            u.maxHealth = attacker->GetMaxHealth();
            bool const melee = attacker->IsWithinMeleeRange(victim);
            u.hitting = melee || (!IsMovingCompat(attacker) && attacker->IsNonMeleeSpellCast(false));
            u.castingAtRange = u.hitting && !melee;
            u.victimHealer = healer;
            u.victimPet = petVictim;
            u.victimTank = tankVictim;
            u.attackable = lead->IsValidAttackTarget(attacker);
            u.selectable = !HasUnitFlagCompat(attacker, UNIT_FLAG_UNINTERACTIBLE);
            f.partyAttackers.push_back(u);
        }
    };
    for (Player* bot : c.bots)
    {
        if (!bot->IsAlive() || bot == lead || bot->GetDistance(lead) > DungeonRun::kGuardYd)
            continue;
        addAttackers(bot, PlayerbotAI::IsHeal(bot), false, IsTankMember(bot));
        if (Pet* pet = bot->GetPet())
            if (pet->IsAlive() && pet->IsInWorld())
                addAttackers(pet, false, true, false);
    }
    if (Pet* pet = lead->GetPet())
        if (pet->IsAlive() && pet->IsInWorld())
            addAttackers(pet, false, true, false);
    NotKnownField(c, "partyAttackers.campIdle");
}

// ---- the lead's own state ----
fx::LeadGround ReadLeadGroundOf(Player* lead, Map* map, float leadZ)
{
    fx::LeadGround g;
    g.mapFloorZ = leadZ;
    if (map)
    {
        float const height = GetHeightCompat(map, lead->GetPositionX(), lead->GetPositionY(), leadZ + 0.5f);
        g.surfaceFound = height > INVALID_HEIGHT + 1.0f;
        g.surfaceZ = height;
        if (g.surfaceFound)
            g.mapFloorZ = height;
        ai::WorldPosition feet(lead->GetMapId(), lead->GetPositionX(), lead->GetPositionY(), leadZ);
        g.mmapLoaded = feet.isMmapLoaded(lead->GetInstanceId());
    }
    g.onTransport = lead->GetTransport() != nullptr;
    g.inWater = lead->IsInWater() || IsUnderwaterCompat(lead);
    return g;
}

void ReadLead(Ctx& c, Facts& f)
{
    perfguard::ScopedWork perfLead("pass", "run", "lead");
    Player* const lead = c.lead;
    Map* const map = c.map;
    fx::LeadObs& lo = c.lo;
    lo.alive = lead->IsAlive();
    lo.x = lead->GetPositionX();
    lo.y = lead->GetPositionY();
    lo.z = lead->GetPositionZ();
    lo.name = lead->GetName();
    lo.alliance = lead->GetTeam() == ALLIANCE;
    lo.moving = IsMovingCompat(lead);
    lo.casting = lead->IsNonMeleeSpellCast(true, false, true);
    lo.inWater = lead->IsInWater() || IsUnderwaterCompat(lead);
    lo.falling = lead->IsFalling(); // the off-floor rescue's guard: a lead bot in the air is no stuck one
    // The lead's role, every tick: the escort guard and follow key on it while the party is out of combat, and a unit on
    // the event's NPC alone does not put the party in a fight. The guard block below stays the fight read.
    lo.isTank = IsTankMember(lead);
    bool meal = false;
    if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(lead))
    {
        meal = ai->HasSeatedMeal(false) || ai->HasSeatedMeal(true);
        ai::LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<ai::LastMovement&>("last movement")->Get();
        lo.moveFailed = ai::PositionMoveFailing(lastMove.positionMoveFailMs, WorldTimer::getMSTime());
        lo.moveFailReason = ai::MoveFailReasonName(lastMove.moveFailReason);
    }
    else
        NotKnownField(c, "leadMoveFailed");
    NotKnownField(c, "leadStayWalkResting");
    lo.resting = meal || lead->GetStandState() != UNIT_STAND_STATE_STAND;
    // The floor under the lead (Commander.cpp:11796): the map's height read; no navmesh feet probe on ForeverCore (leadFloorZ is the height read).
    fx::LeadGround& g = lo.ground;
    float const leadZ = lead->GetPositionZ();
    if (map)
        ++c.R().heightQueries;
    g = ReadLeadGroundOf(lead, map, leadZ);
    // The group's raid icons (Group.h:365): a mark is a handle.
    if (Group* group = lead->GetGroup())
    {
        for (uint8 i = 0; i < 8; ++i)
        {
            ObjectGuid const icon = group->GetTargetIcon(i);
            lo.icons[i] = icon.IsEmpty() ? 0 : c.H(icon);
        }
        lo.iconsRead = true;
    }
    // Terrain read: any point in or under liquid is refused; a map or terrain that cannot be found refuses the point too (do less).
    uint32 const mapId = lead->GetMapId();
    uint32 const instanceId = lead->GetInstanceId();
    f.pointLiquid = [mapId, instanceId](float x, float y, float z)
    {
        // R6 (review item 2): the core's own bits rule plus the level rule, at the asked z (TbRunLiquid.h). The old test compared the status for equality, which
        // missed a bot on the floor of a lava pool (OCEAN_FLOOR ORed in). No map = refused.
        Map* const m = sMapMgr->FindMap(mapId, instanceId);
        return !m || run::liquid::PointRefusedOnMap(m, x, y, z);
    };
    // The swim mode's own read (Facts::pointSwimWater): the point's liquid is one a run move may swim (TbRunLiquid.h
    // SwimWaterOf). The skip landings and the approach stand ask it, and only with AiPlayerbot.DungeonRunSwim on.
    f.pointSwimWater = [mapId, instanceId](float x, float y, float z)
    {
        Map* const m = sMapMgr->FindMap(mapId, instanceId);
        return m && run::liquid::SwimPointOnMap(m, x, y, z) == run::liquid::SwimWay::Swim;
    };
    // The liquid surface at a point (Facts::pointLiquidSurfaceZ): the core's level where the point is in or under liquid, NaN otherwise.
    f.pointLiquidSurfaceZ = [mapId, instanceId](float x, float y, float z)
    {
        Map* const m = sMapMgr->FindMap(mapId, instanceId);
        run::liquid::LiquidProbe const probe = m ? run::liquid::ProbeOnMap(m, x, y, z) : run::liquid::LiquidProbe();
        return probe.known && probe.status != 0 ? probe.level : std::numeric_limits<float>::quiet_NaN();
    };
    // The approach skip's floor read (DungeonRunPolicy: PointOnFloor): the floor under the point as GetHeightCompat reads it (the
    // search starts just above the point and goes down; past 4 yd it goes to any floor, which PointOnFloor's band refuses). NaN: no
    // floor, or no map.
    f.pointFloorZ = [mapId, instanceId](float x, float y, float z)
    {
        Map* const m = sMapMgr->FindMap(mapId, instanceId);
        float const h = m ? GetHeightCompat(m, x, y, z, true, 4.0f) : INVALID_HEIGHT;
        return h > INVALID_HEIGHT ? h : std::numeric_limits<float>::quiet_NaN();
    };
}

void FillLootAheadPackRows(Ctx& c, float x, float y, float z, Facts& f)
{
    ai::DungeonPlan const* plan = c.rec ? c.rec->run.plan : nullptr;
    if (!plan || !c.map || c.map->GetId() != plan->map)
        return;
    std::shared_ptr<PlanCheck const> const held = CheckPlanOnMap(plan->name, c.map, false);
    if (!held)
        return;
    f.lootAheadPackRowsRead = true;
    std::vector<StepUnit> const& rows = UnitsOfPlan(plan->name);
    std::size_t const n = std::min(rows.size(), held->units.size());
    for (std::size_t i = 0; i < n; ++i)
    {
        StepUnit const& row = rows[i];
        UnitCheck const& check = held->units[i];
        if (row.leg != check.leg || row.seq != check.seq || row.idx != check.idx || row.entry != check.entry)
            continue;
        if (ai::PlanDistance(row.x, row.y, row.z, x, y, z) > DungeonRun::kLootAheadPackYd)
            continue;
        bool dup = false;
        for (DungeonRun::LootAheadPackUnit const& have : f.lootAheadPackRows)
            if (have.leg == row.leg && have.seq == row.seq && have.entry == row.entry &&
                have.x == row.x && have.y == row.y && have.z == row.z)
            {
                dup = true;
                break;
            }
        if (dup)
            continue;
        DungeonRun::LootAheadPackUnit unit;
        unit.leg = row.leg;
        unit.seq = row.seq;
        unit.entry = row.entry;
        unit.x = row.x;
        unit.y = row.y;
        unit.z = row.z;
        unit.alive = check.result != UnitResult::Missing && check.spawnId && SpawnAliveOnMap(c.map, check.spawnId);
        f.lootAheadPackRows.push_back(unit);
    }
}

// ---- the current step ----
// The boss step's own spawn (S5 unit rows against this instance): the boss search and OwnBoss read it.
struct StepSpawns
{
    uint32 own = 0;                 // the boss row's spawn (role boss, entry = the step's)
};

StepSpawns SpawnsOfStep(Ctx& c, ai::PlanStep const& step)
{
    StepSpawns out;
    ai::DungeonPlan const* plan = c.rec->run.plan;
    if (!plan || !c.map || c.map->GetId() != plan->map)
        return out;
    std::shared_ptr<PlanCheck const> const held = CheckPlanOnMap(plan->name, c.map, false);       // a shared copy: nothing here keeps a reference into the cache
    if (!held)
        return out;
    PlanCheck const& check = *held;
    for (UnitCheck const& u : check.units)
    {
        if (u.leg != step.leg || u.seq != step.seq || u.result == UnitResult::Missing || !u.spawnId)
            continue;
        if (u.role == "boss" && u.entry == step.entry)
            out.own = u.spawnId;
    }
    return out;
}

// The loot row's own unit: the spawn of the row's entry nearest its point within kEntrySearchYd (the plan's point is the
// unit's spawn point), the same match the by-entry loot search makes on corpses. 0: no spawn row of the entry there.
uint32 LootSpawnOfStep(Ctx& c, ai::PlanStep const& step)
{
    if (!step.entry || !c.map)
        return 0;
    uint32 best = 0;
    float bestYd = 0.0f;
    bool have = false;
    for (SpawnRef const& spawn : SpawnsOfEntryOnMap(c.map, step.entry))
    {
        float const yd = ai::PlanDistance(spawn.x, spawn.y, spawn.z, step.x, step.y, step.z);
        if (yd > tasks::kEntrySearchYd)
            continue;
        if (!have || yd < bestYd || (yd == bestYd && spawn.spawnId < best))
        {
            have = true;
            best = spawn.spawnId;
            bestYd = yd;
        }
    }
    return best;
}

fx::BossSpawnObs ObserveSpawn(Ctx& c, uint32 spawnId, bool own)
{
    fx::BossSpawnObs o;
    o.isOwn = own;
    Creature* creature = c.map->GetCreatureBySpawnId(spawnId);
    if (creature)
    {
        o.loaded = true;
        o.alive = creature->IsAlive();
        o.entry = creature->GetEntry();
        o.handle = c.H(creature->GetGUID());
        o.x = creature->GetPositionX();
        o.y = creature->GetPositionY();
        o.z = creature->GetPositionZ();
    }
    else
    {
        o.respawnPending = c.map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime();
        if (CreatureData const* data = sObjectMgr->GetCreatureData(spawnId))
            o.gridLoaded = c.map->IsGridLoaded(data->spawnPoint.GetPositionX(), data->spawnPoint.GetPositionY());
    }
    return o;
}

// The core's StepWorld: the grid, path and sight calls behind TbRunFactsPure.h's ReadStepFacts. All counters go to the report.
// S9 (F9): the instance's doors: where an area trigger into the plan's map puts a player (the trigger's destination), once per map (Commander.cpp:10800
// InstanceDoors). A living lead bot on one of them far from every point of the plan revived in another part of the instance (DungeonRun::LeadInOtherPart).
// ForeverCore keeps the trigger rows in ObjectMgr::GetAreaTrigger(id) (the destination is its `Loc`), the ids in the DB2 store.
std::vector<DungeonRun::DoorFact> const& InstanceDoors(uint32 mapId)
{
    perfguard::ScopedWork perfInstanceDoors("pass", "run", "instance-doors");
    static std::map<uint32, std::vector<DungeonRun::DoorFact>> cache;
    auto found = cache.find(mapId);
    if (found != cache.end())
        return found->second;
    std::vector<DungeonRun::DoorFact>& doors = cache[mapId];
    for (AreaTriggerEntry const* at : sAreaTriggerStore)
    {
        AreaTriggerTeleport const* tele = at ? sObjectMgr->GetAreaTrigger(at->ID) : nullptr;
        if (!tele || tele->Loc.GetMapId() != mapId)
            continue;
        DungeonRun::DoorFact door;
        door.x = tele->Loc.GetPositionX();
        door.y = tele->Loc.GetPositionY();
        door.z = tele->Loc.GetPositionZ();
        doors.push_back(door);
    }
    return doors;
}

// One full round of a spawn's waypoint patrol: its path (the spawn's own addon, else its entry's template addon), closed back
// to the first node unless it walks back along itself, at the path's speed (its Velocity, else the living unit's speed,
// else its template's), plus the nodes' delays and the scripts' pauses at them. False: no path of two nodes or no speed
// (`cycleMs` 0). `creature`: the living unit (null: the template's speed). The boss step's patrol read and the stand
// pull's lap read (#1028) both use it. The world thread, no database query (the waypoint and script managers are in memory).
// The waypoint path a creature walks, as the core picks it: a living creature's loaded path id (Creature::LoadCreaturesAddon
// set it from its addon, a script may have changed it), else the addon the core would load: the spawn's own addon as a whole
// (Creature::GetCreatureAddon), and only without one the entry's template addon, never a mix of the two. 0: none.
std::uint32_t WalkedPathId(std::uint32_t spawnId, std::uint32_t entry, Creature* creature)
{
    if (creature && creature->GetWaypointPathId())
        return creature->GetWaypointPathId();
    CreatureAddon const* addon = spawnId ? sObjectMgr->GetCreatureAddon(spawnId) : nullptr;
    if (!addon)
        addon = sObjectMgr->GetCreatureTemplateAddon(creature ? creature->GetEntry() : entry);
    return addon ? addon->PathId : 0;
}

bool PathCycleMs(std::uint32_t spawnId, std::uint32_t entry, Creature* creature, std::uint32_t& cycleMs)
{
    std::uint32_t const pathId = WalkedPathId(spawnId, entry, creature);
    if (!pathId)
        return false;
    WaypointPath const* path = sWaypointMgr->GetPath(pathId);
    if (!path || path->Nodes.size() < 2)
        return false;
    // The path's own speed (its Velocity), else the walk or run speed its move type names. A node may override the move type
    // (WaypointNode::MoveType: the core takes each movement segment's speed from the segment's last node,
    // WaypointMovementGenerator), so when the path mixes walk and run the lap is sized at the SLOWEST speed it uses: a lap
    // too long only waits longer, a lap too short gives up before the patrol is back.
    auto speedOf = [&](bool run)
    {
        if (creature)
            return creature->GetSpeed(run ? MOVE_RUN : MOVE_WALK);
        if (CreatureTemplate const* tmpl = sObjectMgr->GetCreatureTemplate(entry))
            return run ? baseMoveSpeed[MOVE_RUN] * tmpl->speed_run : baseMoveSpeed[MOVE_WALK] * tmpl->speed_walk;
        return 0.0f;
    };
    float speed = path->Velocity && *path->Velocity > 0.0f ? *path->Velocity : 0.0f;
    if (!speed)
    {
        bool usesWalk = path->MoveType == WaypointMoveType::Walk;
        bool usesRun = path->MoveType == WaypointMoveType::Run;
        for (WaypointNode const& node : path->Nodes)
        {
            WaypointMoveType const type = node.MoveType.value_or(path->MoveType);
            usesWalk = usesWalk || type == WaypointMoveType::Walk;
            usesRun = usesRun || type == WaypointMoveType::Run;
        }
        if (usesWalk)
            speed = speedOf(false);
        if (usesRun && (!usesWalk || (speedOf(true) > 0.0f && speedOf(true) < speed)))
            speed = speedOf(true);
    }
    if (!(speed > 0.0f))
        return false;
    std::vector<DungeonRun::WaypointCycleNode> nodes;
    nodes.reserve(path->Nodes.size());
    // The core's path delays come with the nodes; a script's pause at a waypoint adds to the round too (an escort
    // script waits there before moving on). The core picks a spawn's own script before the entry's
    // (SmartScript::GetScript), so the pause read is the one this spawn really runs.
    std::vector<DungeonRun::WaypointScriptPause> scriptPauses;
    SmartAIEventList events = sSmartScriptMgr->GetScript(-static_cast<int32>(spawnId), SMART_SCRIPT_TYPE_CREATURE);
    if (events.empty())
        events = sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_CREATURE);
    for (SmartScriptHolder const& e : events)
        if (e.GetEventType() == SMART_EVENT_WAYPOINT_REACHED && e.GetActionType() == SMART_ACTION_WP_PAUSE)
            scriptPauses.push_back(DungeonRun::WaypointScriptPause{e.event.waypoint.pointID,
                e.event.waypoint.pathID, e.action.wpPause.delay});
    for (WaypointNode const& node : path->Nodes)
        nodes.push_back(DungeonRun::WaypointCycleNode{node.X, node.Y, node.Z,
            (node.Delay ? static_cast<std::uint32_t>(node.Delay->count()) : 0u) +
                DungeonRun::WaypointScriptPauseMs(scriptPauses, path->Id, node.Id)});
    cycleMs = DungeonRun::WaypointCycleMs(nodes,
        path->Flags.HasFlag(WaypointPathFlags::FollowPathBackwardsFromEndToStart), speed);
    return cycleMs != 0;
}

// Whether a creature's waypoint path actually walks: a spawn path whose nodes all stand on one point (VMaNGOS paths with
// one point twice, Maraudon 800546360) never moves the creature anywhere, so it is a standing creature, not a patrol. A
// path the world cannot read (no path id, no path, fewer than two nodes) keeps today's answer: a WAYPOINT creature is a
// patrol. The world thread, no database query (the waypoint manager is in memory).
bool WalksWaypointPath(Creature* creature)
{
    if (!creature || creature->GetDefaultMovementType() != WAYPOINT_MOTION_TYPE)
        return false;
    std::uint32_t const pathId = WalkedPathId(creature->GetSpawnId(), creature->GetEntry(), creature);
    WaypointPath const* path = pathId ? sWaypointMgr->GetPath(pathId) : nullptr;
    if (!path || path->Nodes.size() < 2)
        return true;
    std::vector<DungeonRun::WaypointCycleNode> nodes;
    nodes.reserve(path->Nodes.size());
    for (WaypointNode const& node : path->Nodes)
        nodes.push_back(DungeonRun::WaypointCycleNode{node.X, node.Y, node.Z, 0});
    return DungeonRun::WaypointPathWalks(nodes);
}

// A listed patroller's lap (#1028): its own waypoint path, or its formation leader's when it only follows one (a
// follower walks the leader's round). 0: not read.
std::uint32_t PatrolLapMs(RunState* state, Creature* creature)
{
    if (!creature)
        return 0;
    Creature* walker = creature;
    if (!WalksWaypointPath(creature))
    {
        CreatureGroup* const group = creature->GetFormation();
        Creature* const leader = group ? group->GetLeader() : nullptr;
        if (!leader || leader == creature || !leader->IsAlive() || !WalksWaypointPath(leader))
            return 0;
        walker = leader;
    }
    // Once per spawn per run (the world thread, every tick of the wait): the path, its delays and its pauses are static.
    constexpr size_t kMaxLaps = 256;
    uint64 const lapKey = (uint64(walker->GetSpawnId()) << 32) | WalkedPathId(walker->GetSpawnId(), walker->GetEntry(), walker);
    if (state)
    {
        auto const hit = state->patrolLaps.find(lapKey);
        if (hit != state->patrolLaps.end())
            return hit->second;
    }
    std::uint32_t cycleMs = 0;
    if (!PathCycleMs(walker->GetSpawnId(), walker->GetEntry(), walker, cycleMs))
        cycleMs = 0;
    if (state)
    {
        if (state->patrolLaps.size() >= kMaxLaps)
            state->patrolLaps.clear(); // a bound, not a policy: the next reads recompute
        state->patrolLaps[lapKey] = cycleMs;
    }
    return cycleMs;
}

class CoreStepWorld : public fx::StepWorld
{
public:
    CoreStepWorld(Ctx& c, Facts const& f) : _c(c), _f(f)
    {
        // The current step's authored spawn identity (PullReadIn::stepAuthoredSpawn/authoredSpawn): the step's unit
        // rows, matched to this map's spawns. A patroller of another spawn of the entry is none of the step's.
        ai::DungeonPlan const* plan = c.rec->run.plan;
        ai::PlanStep const* const step = DungeonRun::FactStep(c.rec->run);
        if (!plan || !c.map || c.map->GetId() != plan->map || !step)
            return;
        std::shared_ptr<PlanCheck const> const held = CheckPlanOnMap(plan->name, c.map, false);
        if (!held)
            return;
        for (UnitCheck const& u : held->units)
        {
            if (u.leg != step->leg || u.seq != step->seq || u.result == UnitResult::Missing || !u.spawnId)
                continue;
            _authored[u.entry].insert(u.spawnId);
        }
        // The pack-clear hold's spawns: exact matches only. A Near match is another pack's or a skipped pack's spawn
        // within 15 yd, never the row's own.
        _packSpawnRows = MatchedSpawnsOfStep(*held, step->leg, step->seq);
        // A wait_clear row guards the pack the pull row before it took (its exactly matched spawns, wherever they stand)
        // and every indexed spawn inside its own radius. The spawn bound is by spawn id, not by what a scan near the lead
        // saw (the Gnomeregan wall's 6232: a follower of a waypoint leader, 20 yd off its spawn, read as roaming).
        if (step->kind == ai::PlanStepKind::WaitClear)
        {
            std::size_t const index = static_cast<std::size_t>(step - plan->steps.data());
            if (index < plan->steps.size())
            {
                for (std::size_t i = index; i-- > 0;)
                {
                    ai::PlanStep const& before = plan->steps[i];
                    if (before.kind == ai::PlanStepKind::Pull && before.leg == step->leg)
                    {
                        _waitRows = MatchedSpawnsOfStep(*held, before.leg, before.seq);
                        break;
                    }
                    if (before.kind != ai::PlanStepKind::WaitClear)
                        break;
                }
            }
            for (SpawnAround const& around : SpawnsAroundOnMap(c.map, step->x, step->y, step->z,
                     step->radius + DungeonRun::kSpawnOwnTolYd, DungeonRun::kWaitGuardZYd))
            {
                bool known = false;
                for (StepPackSpawn const& have : _waitRows)
                    known = known || have.spawnId == around.spawnId;
                if (!known)
                    _waitRows.push_back(StepPackSpawn{ around.spawnId, around.entry, std::string() });
            }
        }
    }

    fx::PathObs PathFromLead(float x, float y, float z) override { return QueryPath(_c, _c.lead, x, y, z); }

    // One spawn of a row, resolved by spawn id with its creature. False: the map does not know it (unloaded, never
    // spawned): unread, never dead.
    bool ReadSpawnFact(StepPackSpawn const& row, DungeonRun::PackSpawnFact& fact)
    {
        fact.spawnId = row.spawnId;
        fact.entry = row.entry;
        fact.role = row.role;
        if (Creature* creature = _c.map->GetCreatureBySpawnId(row.spawnId))
        {
            fact.guid = _c.H(creature->GetGUID());
            fact.alive = creature->IsAlive();
            fact.hostile = !sServerFacade.IsFriendlyTo(creature, _c.lead);
            fact.attackable = !_c.judge || _c.judge->IsValidAttackTarget(creature);
            fact.evading = creature->IsInEvadeMode();
            return true;
        }
        if (_c.map->GetCreatureRespawnTime(row.spawnId) > GameTime::GetGameTime())
        {
            fact.alive = false; // dead, its body gone: the respawn is pending
            return true;
        }
        return false;
    }

    bool PackSpawns(std::vector<DungeonRun::PackSpawnFact>& out) override
    {
        for (StepPackSpawn const& row : _packSpawnRows)
        {
            // The spawn's own creature_addon path, as the core reads it for the spawn (the template's addon is no
            // spawn's own path): the row's pack walker is named as on its path in the cleared note, and a later
            // wait_clear names it, not its spawn.
            CreatureAddon const* const addon = sObjectMgr->GetCreatureAddon(row.spawnId);
            DungeonRun::PackSpawnFact fact;
            if (ReadSpawnFact(row, fact))
            {
                fact.walksPath = addon && addon->PathId;
                out.push_back(fact);
            }
        }
        return !out.empty();
    }

    // A stand-pull pull row's own spawns (fx::StandPullOwnObs, #942): fx::StandPullOwnSpawnIds picks them (its exactly
    // matched spawns; of an entry its unit rows name, those alone; of another entry it names, the indexed spawns whose
    // spawn point lies within its radius + kSpawnOwnTolYd that no later step owns), each resolved by spawn id on the map:
    // the formation its creature walks in and whether a member of it is alive (CreatureGroup::HasAliveMembers; a
    // creature in no group: itself). Map lookups only, no database query. `spawnIds` gets the picked ids whole, whether or
    // not the map holds a body of one (the chase veto's exemption is about the spawn, not the body). `formationSpawnIds` gets
    // the leader's spawn id of each formation a picked spawn walks in (FormationMgr's row for a spawn whose body is gone, the
    // live group's leader otherwise): the chase veto exempts a pack member that has no unit row of its own.
    bool StandPullOwn(ai::PlanStep const& step, std::vector<fx::StandPullOwnObs>& out,
        std::vector<std::uint32_t>& spawnIds, std::vector<std::uint32_t>& formationSpawnIds) override
    {
        if (!_c.map)
            return false;
        std::vector<std::uint32_t> matched;
        for (StepPackSpawn const& row : _packSpawnRows)
            matched.push_back(row.spawnId);
        std::unordered_set<std::uint32_t> authoredEntries;
        for (auto const& authored : _authored)
            authoredEntries.insert(authored.first);
        float const reach = step.radius + DungeonRun::kSpawnOwnTolYd;
        std::vector<fx::StandPullSpawnNear> near;
        for (SpawnAround const& around : SpawnsAroundOnMap(_c.map, step.x, step.y, step.z, reach, reach))
        {
            fx::StandPullSpawnNear s;
            s.spawnId = around.spawnId;
            s.entry = around.entry;
            s.x = around.x; s.y = around.y; s.z = around.z;
            near.push_back(s);
        }
        DungeonRun::Run const& run = _c.rec->run;
        spawnIds = fx::StandPullOwnSpawnIds(step, run.plan, run.step, _f.team, matched, authoredEntries, near);
        auto noteFormation = [&formationSpawnIds](std::uint32_t leaderSpawnId)
        {
            if (leaderSpawnId &&
                std::find(formationSpawnIds.begin(), formationSpawnIds.end(), leaderSpawnId) == formationSpawnIds.end())
                formationSpawnIds.push_back(leaderSpawnId);
        };
        // The whole-formation stealth read is for a stand-pull pull row alone (the only row the pass is for), once per formation.
        bool const standPullRow = DungeonRun::StandPullPullRow(_c.rec->run);
        std::map<std::uint32_t, bool> stealthOfFormation;
        // One observation of a body: its formation, whether it lives, and (a stand-pull pull row only) whether the WHOLE formation is
        // stealthed, read over the configured members (ReadFormationStealth), once per formation. A dead body (a corpse still
        // loaded) takes the same read, so a surviving stealthed escort counts whether the corpse is loaded or gone.
        // The distance to the row's point is the stealth bait's note alone (Facts::standPullOwnNearestYd): read on a bait row only,
        // and a formation's members are listed once per read (FormationMembers scans the spawn data).
        bool const baitRow = DungeonRun::StealthBaitRow(&step);
        std::map<std::uint32_t, std::vector<std::uint32_t>> membersOf;
        auto formationMembers = [&membersOf](std::uint32_t leader) -> std::vector<std::uint32_t> const&
        {
            auto it = membersOf.find(leader);
            if (it == membersOf.end())
                it = membersOf.emplace(leader, FormationMembers(leader)).first;
            return it->second;
        };
        auto observe = [&](Creature* creature)
        {
            fx::StandPullOwnObs o;
            o.formation = FormationOf(_c, creature);
            CreatureGroup* const group = creature->GetFormation();
            o.alive = group ? group->HasAliveMembers() : creature->IsAlive();
            o.bodyAlive = creature->IsAlive();
            if (baitRow && o.bodyAlive)
                o.distPoint = ai::PlanDistance(creature->GetPositionX(), creature->GetPositionY(),
                    creature->GetPositionZ(), step.x, step.y, step.z);
            else if (baitRow && o.alive && group)
                for (std::uint32_t member : formationMembers(std::uint32_t(group->GetLeaderSpawnId())))
                    if (Creature* alive = _c.map->GetCreatureBySpawnId(member))
                        if (alive->IsAlive())
                        {
                            float const d = ai::PlanDistance(alive->GetPositionX(), alive->GetPositionY(),
                                alive->GetPositionZ(), step.x, step.y, step.z);
                            if (o.distPoint < 0.0f || d < o.distPoint)
                                o.distPoint = d;
                        }
            o.stealthed = IsStealthed(creature);
            o.inCombat = creature->IsInCombat();
            if (standPullRow)
            {
                if (!group)
                    o.formationStealthed = o.bodyAlive && o.stealthed && !o.inCombat; // no group: the creature itself
                else
                {
                    std::uint32_t const leader = std::uint32_t(group->GetLeaderSpawnId());
                    auto verdict = stealthOfFormation.find(leader);
                    if (verdict == stealthOfFormation.end())
                        verdict = stealthOfFormation.emplace(leader, FormationAllStealthed(_c.map, leader)).first;
                    o.formationStealthed = verdict->second;
                }
            }
            if (group)
                noteFormation(std::uint32_t(group->GetLeaderSpawnId()));
            out.push_back(o);
        };
        for (std::uint32_t spawnId : spawnIds)
        {
            if (FormationInfo const* formation = sFormationMgr->GetFormationInfo(spawnId))
                noteFormation(std::uint32_t(formation->LeaderSpawnId));
            if (Creature* creature = _c.map->GetCreatureBySpawnId(spawnId))
                observe(creature);
            else if (_c.map->GetCreatureRespawnTime(spawnId) > GameTime::GetGameTime())
            {
                // Dead, its body despawned (respawn pending): its configured formation still counts (ReadFormationStealth, the
                // formation data and not the bodies present). A living member that is visible or not loaded (an escort outside
                // the row's spawns) is an unread observation, so no formation is listed stealthed; one whose living members are all
                // stealthed is observed through one of them (the pass needs the formation's evidence whether or not the corpse stands).
                FormationInfo const* const formation = sFormationMgr->GetFormationInfo(spawnId);
                if (standPullRow && formation)
                {
                    std::uint32_t const leader = std::uint32_t(formation->LeaderSpawnId);
                    FormationStealth const state = ReadFormationStealth(_c.map, leader);
                    if (state == FormationStealth::VisibleOrUnknown)
                    {
                        fx::StandPullOwnObs o;
                        o.unread = true;
                        out.push_back(o);
                    }
                    else if (state == FormationStealth::AllStealthed)
                    {
                        for (std::uint32_t member : FormationMembers(leader))
                            if (Creature* alive = _c.map->GetCreatureBySpawnId(member))
                                if (alive->IsAlive())
                                {
                                    observe(alive);
                                    break;
                                }
                    }
                }
            }
            else
            {
                // An own spawn with no body on the map and no pending respawn: not read (its grid is not loaded), so not known
                // stealthed (fx::FillStandPullOwn lists no formation stealthed while one is unread).
                fx::StandPullOwnObs o;
                o.unread = true;
                out.push_back(o);
            }
        }
        return !out.empty();
    }

    // wait_clear: its guard spawns by spawn id (the constructor listed them). A spawn that walks its own waypoint path
    // (the spawn's own creature_addon PathId != 0) is flagged walksPath: as the pull row's own pack unit (role "pack") it
    // holds the wait until it dies, or the wait's timeout pauses the run (WaitClearSpawnHolds); one found only by the
    // radius scan (role "") holds nothing. Either way it is listed, so the wait may finish it when it runs (#946,
    // GuardFleeFinishable). A pack walker the map cannot read (out on its path in a grid the map has unloaded) is listed
    // unread: not read is not cleared, so it holds too (#1043). Every other movement type, a follower of a waypoint
    // leader included, stays bound to its spawn.
    bool WaitClearSpawns(ai::PlanStep const& /*step*/, std::vector<DungeonRun::PackSpawnFact>& out) override
    {
        for (StepPackSpawn const& row : _waitRows)
        {
            // The spawn's own creature_addon path, as the core reads it for the spawn (the template's addon is no
            // spawn's own path).
            CreatureAddon const* const addon = sObjectMgr->GetCreatureAddon(row.spawnId);
            DungeonRun::PackSpawnFact fact;
            if (ReadSpawnFact(row, fact))
            {
                fact.walksPath = addon && addon->PathId;
                // #1043 f3: the walker's own spot, whether the lead bot sees it, its fight state and the glue's count of
                // other living hostiles beside it (RescueHostileNear: alive, not evading, hostile to the lead), read only
                // for an alive role "pack" walker within a pull's reach plus a margin.
                if (fact.walksPath && fact.role == "pack" && fact.alive)
                    if (Creature* creature = _c.map->GetCreatureBySpawnId(row.spawnId))
                        if (_c.lead->GetDistance(creature) <= DungeonRun::kWaitWalkerPullYd + 10.0f)
                        {
                            fact.posRead = true;
                            fact.x = creature->GetPositionX();
                            fact.y = creature->GetPositionY();
                            fact.z = creature->GetPositionZ();
                            fact.inSight = IsWithinLOSInMapCompat(_c.lead, creature);
                            fact.engaged = creature->IsInCombat();
                            fact.fleeing = IsFleeingMob(creature);
                            fact.evading = creature->IsInEvadeMode();
                            // Map::Visit skips an unloaded grid without a word: a scan that spans one reads 0 neighbors and proves
                            // nothing, so it is not marked read (neighborsRead) and the policy never pulls on it.
                            fact.neighborsRead = GridsLoadedAround(_c.map, fact.x, fact.y, DungeonRun::kWaitWalkerPackYd);
                            if (fact.neighborsRead)
                            {
                                std::list<Creature*> near;
                                RescueHostileNear check{_c.lead, fact.x, fact.y, fact.z, DungeonRun::kWaitWalkerPackYd};
                                Trinity::CreatureListSearcher<RescueHostileNear> searcher(_c.lead, near, check);
                                Cell::VisitAllObjects(fact.x, fact.y, _c.map, searcher, DungeonRun::kWaitWalkerPackYd);
                                for (Creature* other : near)
                                    if (other != creature)
                                        ++fact.othersNear;
                            }
                        }
                out.push_back(fact);
            }
            else if (row.role == "pack" && addon && addon->PathId)
            {
                fact.unread = fact.walksPath = true;
                out.push_back(fact);
            }
        }
        return !out.empty();
    }

    bool LeadSees(float x, float y, float z) override
    {
        ++_c.R().losQueries;
        return _c.lead->IsWithinLOS(x, y, z);
    }

    std::vector<fx::CreatureObs> CreaturesOfEntry(std::uint32_t entry, float range) override
    {
        std::vector<fx::CreatureObs> out;
        std::list<Creature*> found;
        ++_c.R().gridScans;
        _c.lead->GetCreatureListWithEntryInGrid(found, entry, range);       // Object.h:500, the same call as the Turtle glue
        for (Creature* creature : found)
        {
            if (out.size() >= 4 * fx::kMaxListed)
            {
                ++_c.R().listsCut;
                break;
            }
            ++_c.R().creaturesSeen;
            fx::CreatureObs o = ObserveCreature(_c, creature);
            if (auto const* step = DungeonRun::Current(_c.rec->run); step && (step->flags & ai::kPlanFlagDoneAttackable) &&
                step->entry == o.entry)
                o.protectionCleared = _c.lead->IsValidAttackTarget(creature) &&
                    !creature->HasUnitFlag(UNIT_FLAG_IMMUNE_TO_PC) && (!step->param || !creature->HasAura(step->param));
            auto const authored = _authored.find(o.entry);
            if (authored != _authored.end())
            {
                o.stepAuthoredSpawn = true;
                o.authoredSpawn = authored->second.count(creature->GetSpawnId()) != 0;
            }
            out.push_back(o);
        }
        return out;
    }

    void CreatureAttackers(std::uint64_t handle, std::vector<fx::CreatureObs>& out) override
    {
        ObjectGuid guid;
        if (!handle || !_c.state || !_c.state->handles.Resolve(handle, guid))
            return;
        Unit* unit = ObjectAccessor::GetUnit(*_c.lead, guid);
        if (!unit || !unit->IsCreature() || !unit->IsAlive())
            return;
        Creature* npc = static_cast<Creature*>(unit);
        for (Unit* attacker : npc->getAttackers())
        {
            if (out.size() >= 4 * fx::kMaxListed)
            {
                ++_c.R().listsCut;
                break;
            }
            if (!attacker || !attacker->IsAlive() || !attacker->IsCreature() || attacker->GetVictim() != npc)
                continue;
            ++_c.R().creaturesSeen;
            out.push_back(ObserveCreature(_c, static_cast<Creature*>(attacker)));
        }
    }

    std::string EntryName(std::uint32_t entry) override
    {
        CreatureTemplate const* const tmpl = entry ? sObjectMgr->GetCreatureTemplate(entry) : nullptr;
        return tmpl ? tmpl->Name : std::string();
    }

    bool OwnBoss(ai::PlanStep const& step, fx::OwnBossObs& out) override
    {
        StepSpawns const spawns = SpawnsOfStep(_c, step);
        if (!spawns.own)
            return false;
        fx::BossSpawnObs const o = ObserveSpawn(_c, spawns.own, true);
        out.known = true;
        out.loaded = o.loaded;
        out.alive = o.alive;
        out.respawnPending = o.respawnPending;
        out.entry = o.entry;
        out.handle = o.handle;
        out.x = o.x;
        out.y = o.y;
        out.z = o.z;
        if (CreatureData const* data = sObjectMgr->GetCreatureData(spawns.own))
        {
            out.rowX = data->spawnPoint.GetPositionX();
            out.rowY = data->spawnPoint.GetPositionY();
        }
        return true;
    }

    bool BossSpawns(ai::PlanStep const& step, std::vector<fx::BossSpawnObs>& out) override
    {
        ai::DungeonPlan const* plan = _c.rec->run.plan;
        if (!step.entry || !_c.map || !plan || _c.map->GetId() != plan->map)
            return false;
        // Every spawn row of the boss entry on the run's map and difficulty, not only the step's own rows: a pooled boss spawns one of
        // several rows per reset, and the one that died may belong to another step (or to no step). `own` stays the row nearest the point.
        StepSpawns const spawns = SpawnsOfStep(_c, step);
        for (SpawnRef const& spawn : SpawnsOfEntryOnMap(_c.map, step.entry))
            out.push_back(ObserveSpawn(_c, spawn.spawnId, spawn.spawnId == spawns.own));
        return !out.empty();
    }

    // loot: a spawned game object of the row's entry at its point (the host's by-entry search takes it before any corpse).
    bool LootObjectAtPoint(ai::PlanStep const& step) override
    {
        return ReadObject(step.entry, step.x, step.y, step.z, tasks::kEntrySearchYd).found;
    }

    // loot: the row's candidate corpses (fx::StepWorld::LootCorpses): every dead body of the row's entry within
    // tasks::kEntrySearchYd of its point (nearest first, lowest handle on a tie: the host's own by-entry search), then the
    // row's own unit by the plan's spawn row (the spawn of the entry nearest the point, as for the boss read) when it lies
    // dead elsewhere, in the lead's map. Each carries every party member's loot view of it: lootable (a view with loot left),
    // hasItem (a view that still holds the row's item), and the members whose own navmesh path does not reach it.
    bool LootCorpses(ai::PlanStep const& step, std::vector<DungeonRun::LootCandFact>& out) override
    {
        ai::DungeonPlan const* plan = _c.rec->run.plan;
        if (!step.entry || !_c.map || !_c.lead || !plan || _c.map->GetId() != plan->map)
            return false;
        Group* group = _c.lead->GetGroup();
        if (!group)
            return false;
        std::vector<Player*> members{ _c.lead };
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (slot.guid != _c.lead->GetGUID() && members.size() < fx::kMaxMembers)
                if (Player* member = ObjectAccessor::FindPlayer(slot.guid))
                    members.push_back(member);
        auto observe = [&](Creature* body, bool planPoint)
        {
            DungeonRun::LootCandFact c;
            c.guid = _c.H(body->GetGUID());
            c.x = body->GetPositionX();
            c.y = body->GetPositionY();
            c.z = body->GetPositionZ();
            c.planPoint = planPoint;
            for (Player* member : members)
                if (Loot* loot = body->GetLootForPlayer(member))
                {
                    if (loot->isLooted())
                        continue;
                    c.lootable = true;
                    if (!step.item)
                        c.hasItem = true;
                    for (LootItem const& item : loot->items)
                        if (step.item && item.itemid == step.item && !item.is_looted)
                            c.hasItem = true;
                }
            // Each member's OWN path to the body: a bot that can walk there may loot it whatever the lead's path says. A member
            // whose path cannot be read (not in the world) is not named: unread is no verdict. This candidate list
            // still takes only a body gone from the map as gone (no estimate excludes a candidate); the loot-ahead's
            // dead engaged-unit read (OwnUnitFact::corpseRemainSec) reads the removal time for its own 5 s skip.
            // A member within the loot task's range of the body needs no path; a farther one is read toward the stand point the
            // task walks to (RemoteCommander::StandingPoint on the floor), not the body's centre, which may lie just off the navmesh.
            for (Player* member : members)
            {
                bool const withinRange = member->GetDistance(body) <= tasks::kCorpseRangeYd;
                float sx = c.x, sy = c.y, sz = c.z;
                fx::PathObs path;
                if (!withinRange)
                {
                    RemoteCommander::Point3 const stand = RemoteCommander::StandingPoint(
                        member->GetPositionX(), member->GetPositionY(), c.x, c.y, c.z);
                    sx = stand.x;
                    sy = stand.y;
                    float const ground = GetHeightCompat(_c.map, sx, sy, std::max(c.z, member->GetPositionZ()) + 1.0f, true, 12.0f);
                    sz = ground > INVALID_HEIGHT ? ground : member->GetPositionZ();
                    path = QueryPath(_c, member, sx, sy, sz);
                }
                if (!fx::LootMemberReaches(withinRange, path, sx, sy, sz))
                    c.unreachableFor.push_back(std::string(member->GetName()));
            }
            out.push_back(c);
        };
        float const px = step.x, py = step.y, pz = step.z;
        float const range = _c.lead->GetDistance(px, py, pz) + tasks::kEntrySearchYd + 1.0f;
        std::list<Creature*> bodies;
        _c.lead->GetCreatureListWithEntryInGrid(bodies, step.entry, range);
        std::vector<std::pair<float, Creature*>> atPoint;
        for (Creature* body : bodies)
        {
            if (!body || body->IsAlive())
                continue;
            float const yd = ai::PlanDistance(body->GetPositionX(), body->GetPositionY(), body->GetPositionZ(), px, py, pz);
            if (yd <= tasks::kEntrySearchYd)
                atPoint.emplace_back(yd, body);
        }
        std::sort(atPoint.begin(), atPoint.end(), [](std::pair<float, Creature*> const& a, std::pair<float, Creature*> const& b)
        {
            return a.first != b.first ? a.first < b.first : GuidKeyCompat(a.second->GetGUID()) < GuidKeyCompat(b.second->GetGUID());
        });
        for (auto const& entry : atPoint)
            observe(entry.second, true);
        // The row's own unit, dead away from the point (a unit that walked into another group's fight): the spawn row of the
        // entry nearest the point, whose creature the map holds as a corpse.
        if (uint32 const spawnId = LootSpawnOfStep(_c, step))
            if (Creature* body = _c.map->GetCreatureBySpawnId(spawnId))
                if (!body->IsAlive())
                {
                    uint64 const handle = _c.H(body->GetGUID());
                    bool listed = false;
                    for (DungeonRun::LootCandFact const& have : out)
                        listed = listed || have.guid == handle;
                    if (!listed)
                        observe(body, false);
                }
        auto addRemembered = [&](std::uint64_t handle)
        {
            ObjectGuid guid;
            if (!handle || !_c.state || !_c.state->handles.Resolve(handle, guid))
                return;
            if (Creature* body = _c.map->GetCreature(guid))
                if (!body->IsAlive() && body->GetEntry() == step.entry)
                {
                    uint64 const resolvedHandle = _c.H(body->GetGUID());
                    bool listed = false;
                    for (DungeonRun::LootCandFact const& have : out)
                        listed = listed || have.guid == resolvedHandle;
                    if (!listed)
                        observe(body, false);
                }
        };
        if (_c.rec->run.lootStepCorpse.step == _c.rec->run.step && _c.rec->run.lootStepCorpse.entry == step.entry)
            addRemembered(_c.rec->run.lootStepCorpse.guid);
        if ((_c.rec->run.lootAhead.pending || _c.rec->run.lootAhead.active) &&
            _c.rec->run.lootAhead.step == _c.rec->run.step && _c.rec->run.lootAhead.entry == step.entry)
            addRemembered(_c.rec->run.lootAhead.guid);
        return true;
    }

    // One full round of the step's own spawn patrol: its waypoint path, closed back to the first node unless it walks
    // back along itself, at the path's speed (its Velocity, else the living unit's speed, else its template's).
    bool BossPatrol(ai::PlanStep const& step, std::uint32_t& cycleMs) override
    {
        ai::DungeonPlan const* plan = _c.rec->run.plan;
        if (!step.entry || !_c.map || !plan || _c.map->GetId() != plan->map)
            return false;
        StepSpawns const spawns = SpawnsOfStep(_c, step);
        // The living boss first (a pooled boss may be up at another spot, on his own path), then the step's own row.
        std::vector<SpawnRef> const rows = SpawnsOfEntryOnMap(_c.map, step.entry);
        std::uint32_t spawnId = 0;
        for (SpawnRef const& spawn : rows)
        {
            Creature* living = _c.map->GetCreatureBySpawnId(spawn.spawnId);
            if (living && living->IsAlive())
            {
                spawnId = spawn.spawnId;
                break;
            }
        }
        if (!spawnId)
            spawnId = spawns.own;
        if (!spawnId && !rows.empty())
            spawnId = rows.front().spawnId;
        if (!spawnId)
            return false;
        return PathCycleMs(spawnId, step.entry, _c.map->GetCreatureBySpawnId(spawnId), cycleMs);
    }

    void HopCandidates(float range, float, float, float, std::vector<fx::HopObs>& out) override
    {
        perfguard::ScopedWork perfHopCandidates("pass", "run", "hop-candidates");
        Player* const lead = _c.lead;
        std::list<Unit*> hostiles;
        Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(lead, lead, range);
        Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(lead, hostiles, check);
        ++_c.R().gridScans;
        {
            perfguard::ScopedWork perfHopGrid("pass", "run", "hop-grid");
            Cell::VisitAllObjects(lead, searcher, range);
        }
        size_t paths = 0;
        for (Unit* unit : hostiles)
        {
            if (!unit->IsCreature() || !unit->GetOwnerGUID().IsEmpty() || !lead->IsHostileTo(unit) || !unit->IsAlive() || unit->IsInCombat())
                continue;
            // A training dummy is no pull: the bot refuses the order (AttackersValue::IgnoresTrainingDummy), so a walk that chose
            // one would pause on the refusal.
            if (ai::AttackersValue::IsTrainingDummyUnit(unit))
                continue;
            if (out.size() >= fx::kMaxHopUnits)
            {
                ++_c.R().listsCut;
                break;
            }
            fx::HopObs h;
            h.handle = _c.H(unit->GetGUID());
            h.entry = unit->GetEntry();
            h.x = unit->GetPositionX();
            h.y = unit->GetPositionY();
            h.z = unit->GetPositionZ();
            h.distLead = lead->GetDistance(unit);
            h.stealthed = IsStealthed(unit);
            h.evading = static_cast<Creature*>(unit)->IsInEvadeMode();
            h.attackable = !_c.judge || _c.judge->IsValidAttackTarget(unit);
            if (!h.stealthed && !h.evading && h.attackable)
            {
                ++_c.R().losQueries;
                h.los = IsWithinLOSInMapCompat(lead, unit);
                if (h.los && paths < fx::kMaxHopPaths)
                {
                    ++paths;
                    fx::PathObs const p = QueryPath(_c, lead, h.x, h.y, h.z);
                    h.pathRead = p.valid && p.points.size() >= 2;
                    h.noPath = p.noPath;
                    h.incomplete = p.incomplete;
                    h.shortcut = p.shortcut;
                    h.notUsingPath = p.notUsingPath;
                    h.endX = p.endX;
                    h.endY = p.endY;
                    h.endZ = p.endZ;
                    h.pathYd = p.lengthYd;
                    h.straightYd = ai::PlanDistance(lead->GetPositionX(), lead->GetPositionY(), lead->GetPositionZ(), h.x, h.y, h.z);
                }
            }
            out.push_back(h);
        }
    }

    bool GroundUnder(fx::CreatureObs const& o, float stepZ, float& groundZ) override
    {
        ++_c.R().heightQueries;
        groundZ = GetHeightCompat(_c.map, o.x, o.y, o.z, true, std::fabs(o.z - stepZ) + DungeonRun::kPackResidueZYd + 2.0f);
        return groundZ > INVALID_HEIGHT;
    }

    void HostilesNear(float range, std::vector<fx::ForwardObs>& out) override
    {
        Player* const lead = _c.lead;
        std::list<Unit*> around;
        Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(lead, lead, range);
        Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(lead, around, check);
        ++_c.R().gridScans;
        Cell::VisitAllObjects(lead, searcher, range);
        for (Unit* unit : around)
        {
            if (!unit->IsCreature() || !unit->IsAlive() || !lead->IsHostileTo(unit) || !unit->GetOwnerGUID().IsEmpty())
                continue;
            if (out.size() >= 4 * fx::kMaxListed)
            {
                ++_c.R().listsCut;
                break;
            }
            fx::ForwardObs o;
            o.entry = unit->GetEntry();
            o.x = unit->GetPositionX();
            o.y = unit->GetPositionY();
            o.z = unit->GetPositionZ();
            o.aggroReachYd = static_cast<Creature*>(unit)->GetAttackDistance(lead);
            out.push_back(o);
        }
    }

    bool NearbyHostiles(float x, float y, float z, float range, std::vector<fx::NearbyObs>& out) override
    {
        if (!_c.map || !GridsLoadedAround(_c.map, x, y, range))
            return false;
        std::list<Unit*> found;
        FleeRoomHostileNear check{_c.lead, x, y, z, range};
        Trinity::UnitListSearcher<FleeRoomHostileNear> searcher(_c.lead, found, check);
        ++_c.R().gridScans;
        Cell::VisitAllObjects(x, y, _c.map, searcher, range);
        if (found.size() > 4 * fx::kMaxListed)
        {
            ++_c.R().listsCut;
            return false;       // a cut list could have dropped the near one: not read, so no fear family is picked
        }
        for (Unit* unit : found)
        {
            fx::NearbyObs o;
            o.handle = _c.H(unit->GetGUID());
            o.entry = unit->GetEntry();
            o.x = unit->GetPositionX();
            o.y = unit->GetPositionY();
            o.z = unit->GetPositionZ();
            if (CreatureData const* data = static_cast<Creature*>(unit)->GetCreatureData())   // the DB row's spawn point
            {
                o.hasSpawn = true;
                o.spawnX = data->spawnPoint.GetPositionX();
                o.spawnY = data->spawnPoint.GetPositionY();
                o.spawnZ = data->spawnPoint.GetPositionZ();
            }
            out.push_back(o);
        }
        return true;
    }

    // ---- S9 (F9): objects, waits and task bags ----

    // wait_object: the spawned game object of the step's entry nearest to the step's point, within tasks::kEntrySearchYd (the same search as the open order:
    // never another object of the entry). `readable` says whether a "not found" proves it gone (Facts::objectReadable).
    fx::ObjectObs ObjectAt(ai::PlanStep const& step) override
    {
        return ReadObject(step.entry, step.x, step.y, step.z, tasks::kEntrySearchYd);
    }

    // open_proof: the success sign of a use, a spawned game object (a living creature with kPlanFlagProofCreature) of the row's one `entries` entry within
    // the row's radius of its point. Same readability as ReadObject (lead alive on the plan's map, the point in reach, the grid loaded).
    fx::ProofObs ProofAt(ai::PlanStep const& step) override
    {
        fx::ProofObs p;
        if (step.entries.empty())
            return p;
        std::uint32_t const entry = step.entries.front();
        ai::DungeonPlan const* plan = _c.rec->run.plan;
        if (step.kind == ai::PlanStepKind::UseItem)
        {
            ItemPointProof const proof = ReadItemPointProof(_c.lead, *_c.rec);
            return { proof.read, proof.up };
        }
        // A reloaded Sunken Temple instance restores the Secret Circle's DONE state but spawns no small light: the done circle proves the statue row.
        long long circle = 0;
        bool const known = InstanceData(fx::kSecretCircleData, circle);
        if (fx::ProofDoneByInstance(plan ? plan->map : 0, entry, known, circle))
        {
            p.read = true;
            p.up = true;
            return p;
        }
        if (!(step.flags & ai::kPlanFlagProofCreature))
        {
            fx::ObjectObs const o = ReadObject(entry, step.x, step.y, step.z, step.radius);
            p.read = o.readable;
            p.up = o.found;
            return p;
        }
        Player* const lead = _c.lead;
        PointReach const reach = ReachOf(step.x, step.y, step.z);
        p.read = reach.readable;
        if (!reach.searchable)
            return p;
        std::list<Creature*> found;
        ++_c.R().gridScans;
        lead->GetCreatureListWithEntryInGrid(found, entry, reach.toPoint + step.radius + 1.0f);
        for (Creature* creature : found)
            if (creature && creature->IsAlive() && DistanceTo(creature, step.x, step.y, step.z) <= step.radius)
            {
                p.up = true;
                break;
            }
        return p;
    }

    // A gossip row's door by entry within `radius` of the row's point (the door may stand farther from the NPC than a
    // row's own object; Shadowfang Keep's courtyard door is about 46 yd from the NPC).
    fx::ObjectObs ObjectNear(std::uint32_t entry, float x, float y, float z, float radius) override
    {
        return ReadObject(entry, x, y, z, radius);
    }

    // Whether a point can be read by entry at all: the lead on the plan's map and the point within ReactDistance of it (the by-entry search covers
    // only that), which is `searchable`; and whether "not found" is authoritative (the lead alive and not teleporting, the point's grid loaded),
    // `readable`. One expression for every by-entry read (an object's, a proof creature's).
    struct PointReach
    {
        float toPoint = 0.0f;
        bool searchable = false;        // the by-entry search can find something there at all
        bool readable = false;          // "not found" is authoritative (Facts::objectReadable)
    };

    PointReach ReachOf(float x, float y, float z)
    {
        Player* const lead = _c.lead;
        ai::DungeonPlan const* plan = _c.rec->run.plan;
        PointReach r;
        r.toPoint = ai::PlanDistance(lead->GetPositionX(), lead->GetPositionY(), lead->GetPositionZ(), x, y, z);
        bool const reachable = RemoteCommander::EntryPointInReach(r.toPoint, sPlayerbotAIConfig.reactDistance);
        r.searchable = reachable && plan && lead->GetMapId() == plan->map;
        r.readable = lead->IsAlive() && !lead->IsBeingTeleported() && r.searchable && _c.map && _c.map->IsGridLoaded(x, y);
        return r;
    }

    fx::ObjectObs ReadObject(std::uint32_t entry, float x, float y, float z, float radius)
    {
        fx::ObjectObs o;
        Player* const lead = _c.lead;
        PointReach const reach = ReachOf(x, y, z);
        o.readable = reach.readable;
        // A lead dead at a graveyard is on another map: the grid search would look for the plan's object around the graveyard's coordinates, not the
        // instance (and could find a spawn of the same entry there). "Not found" stays unreadable, as a dead lead's read is.
        if (!reach.searchable)
            return o;
        std::list<GameObject*> found;
        ++_c.R().gridScans;
        lead->GetGameObjectListWithEntryInGrid(found, entry, reach.toPoint + radius + 1.0f);
        GameObject* best = nullptr;
        float bestYd = 0.0f;
        for (GameObject* go : found)
        {
            if (!go || !go->isSpawned())
                continue;
            float const d = DistanceTo(go, x, y, z);
            if (d > radius)
                continue;
            if (!best || d < bestYd)
            {
                best = go;
                bestYd = d;
            }
        }
        if (best)
        {
            o.found = true;
            o.coreState = uint32(best->GetGoState());
            o.door = best->GetGoType() == GAMEOBJECT_TYPE_DOOR;
        }
        return o;
    }

    bool BlackmawSpiritDone() override
    {
        if (!_c.map || _c.map->GetId() != 2974 || _c.map != _c.lead->FindMap() ||
            !_c.rec->instanceId || _c.map->GetInstanceId() != _c.rec->instanceId)
            return false;
        InstanceMap* instance = _c.map->ToInstanceMap();
        InstanceScript* script = instance ? instance->GetInstanceScript() : nullptr;
        return script && script->GetBossState(6) == DONE; // CBMH_ENC_SPIRIT
    }

    // WC: the instance's own data by id (a hold step done by data: the Disciple of Naralex's state, Mutanus's). A map without an instance
    // script answers "not known" (eventData -1: the policy pauses and says the map has none).
    bool InstanceData(std::uint32_t id, long long& out) override
    {
        InstanceMap* instance = _c.map ? _c.map->ToInstanceMap() : nullptr;
        InstanceScript* script = instance ? instance->GetInstanceScript() : nullptr;
        if (!script)
            return false;
        out = static_cast<long long>(script->GetData(id));
        return true;
    }

    // wait_clear: the living hostile creatures within `range` of the lead (HostileCreaturesAround), engaged = in a fight with a party bot or its pet.
    void ClearHostiles(float range, std::vector<fx::ClearObs>& out) override
    {
        Player* const lead = _c.lead;
        std::list<Unit*> around;
        Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(lead, lead, range);
        Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(lead, around, check);
        ++_c.R().gridScans;
        Cell::VisitAllObjects(lead, searcher, range);
        for (Unit* unit : around)
        {
            if (!unit->IsCreature() || !unit->IsAlive() || !unit->GetOwnerGUID().IsEmpty() || !lead->IsHostileTo(unit))
                continue;
            if (out.size() >= 4 * fx::kMaxListed)
            {
                ++_c.R().listsCut;
                break;
            }
            fx::ClearObs o;
            o.x = unit->GetPositionX();
            o.y = unit->GetPositionY();
            o.z = unit->GetPositionZ();
            o.entry = unit->GetEntry();
            Creature* const creature = static_cast<Creature*>(unit);
            if (CreatureData const* data = creature->GetCreatureData())   // the DB row's spawn point
            {
                o.hasSpawn = true;
                o.spawnX = data->spawnPoint.GetPositionX();
                o.spawnY = data->spawnPoint.GetPositionY();
                o.spawnZ = data->spawnPoint.GetPositionZ();
            }
            // A waypoint patroller leaves the step's radius as it walks, so its spawn never guards the wait: the row
            // clears while it is away. A standing guard's spawn holds the row wherever a leash or a chase took it, and
            // so does a creature that only wanders at random (its walk stays around its spawn). Same read as
            // ObserveCreature's patrol role.
            o.ownWaypoint = WalksWaypointPath(creature);
            if (CreatureGroup* group = creature->GetFormation())
                if (Creature* leader = group->GetLeader())
                    if (leader != creature && leader->IsAlive() && WalksWaypointPath(leader))
                        o.followsWaypointLeader = true;
            if (unit->IsInCombat())
            {
                if (Unit* victim = unit->GetVictim())
                    o.engaged = _c.partyGuids.count(victim->GetGUID()) != 0;
                if (!o.engaged)
                    for (Unit* attacker : unit->getAttackers())
                        if (attacker && _c.partyGuids.count(attacker->GetGUID()))
                        {
                            o.engaged = true;
                            break;
                        }
            }
            out.push_back(o);
        }
    }

    // loot / open / use_item: every party bot's bags (the step's inputs it holds, and why it cannot take a task), the task module's carrier, busy bots and
    // answer, and for a loot step after a refusal the remembered corpse. False: the lead's group is gone (nothing to read).
    bool TaskBags(ai::PlanStep const& step, fx::TaskView& out) override
    {
        Player* const lead = _c.lead;
        Group* group = lead->GetGroup();
        if (!group)
            return false;
        if (step.kind != ai::PlanStepKind::Ritual && step.kind != ai::PlanStepKind::Quest)
        {
            out.inputs.push_back(step.kind == ai::PlanStepKind::Open || step.kind == ai::PlanStepKind::UseOn ? step.item : step.entry);
            if (step.param) out.inputs.push_back(step.param);
        }
        std::vector<ObjectGuid> members{ lead->GetGUID() };
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (slot.guid != lead->GetGUID() && members.size() < fx::kMaxMembers)
                members.push_back(slot.guid);
        for (ObjectGuid guid : members)
        {
            Player* bot = guid == lead->GetGUID() ? lead : ObjectAccessor::FindPlayer(guid);
            fx::BagObs b;
            b.fact.name = bot ? std::string(bot->GetName()) : std::string();
            b.fact.guid = GuidKeyCompat(guid);
            if (!bot)
                continue;                   // a member not in the world carries nothing the run can use; it is not listed
            if (!bot->IsAlive())
                b.fact.away = "dead";
            else if (!bot->IsInWorld() || bot->FindMap() != _c.map)
                b.fact.away = "not in the instance";
            for (uint32 item : out.inputs)
                if (item && bot->HasItemCount(item))
                    b.fact.held.push_back(item);
            b.hasStepItem = step.item && bot->HasItemCount(step.item);
            b.hasEntryItem = step.kind == ai::PlanStepKind::UseItem && bot->HasItemCount(step.entry);
            b.hostBot = h3::IsHostBot(bot);
            if (step.kind == ai::PlanStepKind::Quest)
            {
                b.questStatus = uint32(bot->GetQuestStatus(step.item));
                b.itemCount = step.vendorItem ? bot->GetItemCount(step.vendorItem, false) : 0;
            }
            if (tasks::Busy(_c.rec->leader, guid))
                out.busyKeys.push_back(b.fact.guid);
            out.bags.push_back(b);
        }
        tasks::TaskState const state = tasks::StateOf(_c.rec->leader);
        out.taskCarrierKey = state.carrier.IsEmpty() ? 0 : GuidKeyCompat(state.carrier);
        out.reply = state.reply;
        out.replyText = state.text;
        out.taskOrder = state.order;
        // The remembered corpse of a loot step, read only after a refusal (Commander.cpp:12815-12834): whose round-robin turn it is, and whether the item
        // is still on it.
        DungeonRun::Run const& run = _c.rec->run;
        auto readCorpse = [&](std::uint64_t handle, std::uint32_t item, fx::CorpseObs& corpse)
        {
            ObjectGuid guid;
            if (!handle || !ResolveHandle(_c.rec->leader, handle, guid) || !_c.map)
                return;
            if (Creature* body = _c.map->GetCreature(guid))
                for (ObjectGuid memberGuid : members)
                {
                    Player* member = memberGuid == lead->GetGUID() ? lead : ObjectAccessor::FindPlayer(memberGuid);
                    if (!member || !member->IsInWorld() || member->FindMap() != _c.map)
                        continue;
                    if (Loot* loot = body->GetLootForPlayer(member))
                    {
                        corpse.checked = true;
                        if (corpse.turn.empty())
                            for (fx::BagObs const& b : out.bags)
                                for (ObjectGuid slotGuid : members)
                                    if (GuidKeyCompat(slotGuid) == b.fact.guid && slotGuid == loot->roundRobinPlayer)
                                        corpse.turn = b.fact.name;
                        if (!loot->isLooted())
                            for (LootItem const& lootItem : loot->items)
                                corpse.hasItem = corpse.hasItem || (lootItem.itemid == item && !lootItem.is_looted);
                    }
                }
        };
        if (step.kind == ai::PlanStepKind::Loot && step.item && !run.lootRefusal.empty())
        {
            auto const corpse = run.corpses.find(step.entry);
            std::uint64_t const targetGuid = corpse != run.corpses.end() ? corpse->second.guid
                : run.lootOrderCorpseGuid ? run.lootOrderCorpseGuid
                : (run.lootStepCorpse.step == run.step && run.lootStepCorpse.entry == step.entry ? run.lootStepCorpse.guid : 0);
            if (targetGuid)
                readCorpse(targetGuid, step.item, out.corpse);
        }
        if ((run.lootAhead.pending || run.lootAhead.active) && run.lootAhead.item)
            readCorpse(run.lootAhead.guid, run.lootAhead.item, out.lootAheadCorpse);
        return true;
    }

    // A task whose bot is gone: the run's order is retired by the policy's own rule, and the task module drops its task and answer.
    void RetireTask() override
    {
        DungeonRun::RetireOrder(_c.rec->run);
        tasks::Cancel(_c.rec->leader);
    }

    void NotKnown(char const* field) override { NotKnownField(_c, field); }

private:
    Ctx& _c;
    Facts const& _f;
    // The current step's authored unit rows by entry: entry -> its spawn ids (see the constructor).
    std::map<std::uint32_t, std::unordered_set<std::uint32_t>> _authored;
    // ... and the exact matches alone, with entry and role, for the pack-clear hold.
    std::vector<StepPackSpawn> _packSpawnRows;
    std::vector<StepPackSpawn> _waitRows;
};

void ReadStep(Ctx& c, Facts& f)
{
    perfguard::ScopedWork perfStep("pass", "run", "step");
    DungeonRun::Run const& run = c.rec->run;
    if (DungeonRun::FactStep(run))
        c.R().stepKind = ai::PlanStepKindName(DungeonRun::FactStep(run)->kind);
    fx::LeadView lead;
    lead.x = c.lead->GetPositionX();
    lead.y = c.lead->GetPositionY();
    lead.z = c.lead->GetPositionZ();
    lead.alive = c.lead->IsAlive();
    lead.mapId = c.lead->GetMapId();
    lead.name = c.lead->GetName();
    // The step's OWN fight record (Run::stepOwnFought), one object lookup per recorded guid on the run's map: ReadStep
    // runs every tick, in and out of combat, so a pull row sees a survivor that left the pull scan. A handle past the
    // lookup cap stays Unknown, which never reads as gone. The chase veto's exemption is published from the run's own records
    // (PublishChaseRowOwn), never from these state reads: an unread or dead unit is as much the row's as a live one.
    PublishChaseRowOwn(*c.rec);
    if (c.map && run.plan && c.map->GetId() == run.plan->map && !run.stepOwnFought.empty() &&
        fx::StepFightRecordOfStep(run))
    {
        f.stepFightRead = true;
        std::size_t lookups = 0;
        // Runners first (DungeonRun::StepFightUnitRan): a unit that holds the row while the map does not find it must be
        // looked up within the budget every tick, never left Unknown behind the cap while it lies dead.
        std::vector<std::uint64_t> order;
        order.reserve(run.stepOwnFought.size());
        for (std::uint64_t handle : run.stepOwnFought)
            if (DungeonRun::StepFightUnitRan(run, handle))
                order.push_back(handle);
        for (std::uint64_t handle : run.stepOwnFought)
            if (!DungeonRun::StepFightUnitRan(run, handle))
                order.push_back(handle);
        for (std::uint64_t handle : order)
        {
            DungeonRun::OwnUnitFact fact;
            fact.guid = handle;
            if (lookups++ < fx::kStepFightLookups)
            {
                ObjectGuid guid;
                if (c.state->handles.Resolve(handle, guid))
                {
                    Unit* unit = ObjectAccessor::GetUnit(*c.lead, guid);
                    fact.state = !unit ? DungeonRun::OwnUnitState::Gone
                        : !unit->IsAlive() ? DungeonRun::OwnUnitState::Dead : DungeonRun::OwnUnitState::Alive;
                    // What the hold needs to pull and name a survivor out of every read; a unit the lookup did not
                    // find keeps none of it.
                    if (unit)
                    {
                        fact.entry = unit->GetEntry();
                        fact.x = unit->GetPositionX();
                        fact.y = unit->GetPositionY();
                        fact.z = unit->GetPositionZ();
                        // A living unit's share reads at least 1 % (LiveHealthPct): 0 is "not read", and a runner at
                        // 0.4 % read 0 and was pulled again from the pack it had fled to.
                        fact.health = DungeonRun::LiveHealthPct(unit->GetHealthPct());
                        fact.hostile = !sServerFacade.IsFriendlyTo(unit, c.lead);
                        fact.attackable = !c.judge || c.judge->IsValidAttackTarget(unit);
                        fact.evading = unit->IsCreature() && static_cast<Creature*>(unit)->IsInEvadeMode();
                        fact.fleeing = IsFleeingMob(unit);
                        fact.summon = unit->IsSummon();
                    }
                }
            }
            f.stepFightUnits.push_back(fact);
        }
    }
    CoreStepWorld world(c, f);
    fx::ReadStepFacts(f, run, lead, c.state->moveProbe, world);
    // classic_instance_city_of_dalaran: the script removes the doors as
    // soon as the square clears, usually long before we see this wait row.
    auto const* step = DungeonRun::FactStep(run);
    if (step && run.plan && run.plan->map == 2959 && lead.mapId == 2959 && c.map && c.lead->FindMap() == c.map)
        if (InstanceMap* instance = c.map->ToInstanceMap())
            if (InstanceScript* script = instance->GetInstanceScript())
            {
                if (step->kind == ai::PlanStepKind::WaitObject && step->entry == 555247 &&
                    script->GetBossState(2) == DONE && script->GetBossState(3) == DONE && script->GetBossState(4) == DONE)
                    f.eventData = DONE;
                // A fast kill may leave no corpse for the following boss row.
                if (step->kind == ai::PlanStepKind::Boss && step->entry == 247032 && script->GetBossState(1) == DONE)
                {
                    f.bossOwnDead = true;
                    f.bossOwnDeadEntry = step->entry;
                }
            }

    if ((run.lootAhead.pending || run.lootAhead.active) && run.plan && c.map && c.map->GetId() == run.plan->map)
    {
        FillLootAheadPackRows(c, run.lootAhead.x, run.lootAhead.y, run.lootAhead.z, f);
        ObjectGuid guid;
        if (c.state->handles.Resolve(run.lootAhead.guid, guid))
        {
            Creature* const body = c.map->GetCreature(guid);
            if (!body || body->IsAlive())
                f.lootAheadBodyState = DungeonRun::LootAheadBodyState::Gone;
            else
            {
                f.lootAheadBodyState = DungeonRun::LootAheadBodyState::Present;
                f.lootAheadBodyRemainSec = CorpseRemainSec(body);
            }
        }
    }
    if (ai::PlanStep const* lootStep = DungeonRun::Current(run);
        lootStep && lootStep->kind == ai::PlanStepKind::Loot && !f.lootObjectAtPoint)
    {
        FillLootAheadPackRows(c, lootStep->x, lootStep->y, lootStep->z, f);
        for (DungeonRun::LootCandFact const& cand : f.lootCands)
            FillLootAheadPackRows(c, cand.x, cand.y, cand.z, f);
        if (run.lootStepCorpse.step == run.step && run.lootStepCorpse.guid)
            FillLootAheadPackRows(c, run.lootStepCorpse.x, run.lootStepCorpse.y, run.lootStepCorpse.z, f);
    }
}
}   // namespace

LeadFloorNow ReadLeadFloorNow(Player* lead)
{
    LeadFloorNow out;
    if (!InWorldPlayer(lead))
        return out;
    out.inWorld = true;
    out.alive = lead->IsAlive();
    out.z = lead->GetPositionZ();
    fx::LeadGround const g = ReadLeadGroundOf(lead, lead->FindMap(), out.z);
    fx::LeadGroundRead const read = fx::JudgeLeadGround(out.z, g);
    out.floorZ = read.floorZ;
    out.offFloor = read.offFloor;
    out.floorUnread = read.floorUnread;
    return out;
}

// The task can tick before the next policy read. Use the same current-row
// observation at both boundaries, never the previous tick's cached result.
ItemPointProof ReadItemPointProof(Player* lead, RunRec const& rec)
{
    ai::PlanStep const* step = DungeonRun::Current(rec.run);
    if (!step || !step->openProof || step->kind != ai::PlanStepKind::UseItem || step->entries.size() != 1 ||
        !lead || !lead->IsInWorld() || !lead->IsAlive() || lead->IsBeingTeleported() || !lead->FindMap() ||
        !rec.run.plan || lead->GetMapId() != rec.run.plan->map)
        return {};
    Map* map = lead->FindMap();
    uint32 const entry = step->entries.front();
    float const distance = lead->GetExactDist(step->x, step->y, step->z);
    bool const readable = RemoteCommander::EntryPointInReach(distance, sPlayerbotAIConfig.reactDistance) &&
        map->IsGridLoaded(step->x, step->y);
    auto matches = [&](Creature* creature)
    {
        return creature && creature->GetEntry() == entry && LivingItemSummon(map->GetId(), entry,
            creature->GetEntry(), creature->IsAlive(), DistanceTo(creature, step->x, step->y, step->z), step->radius);
    };
    if (UniqueItemSummon(map->GetId(), entry))
    {
        // The script's tracked summon GUID is private. Include live summons
        // anywhere in this instance, even when kited out of the circle.
        for (auto const& pair : map->GetObjectsStore().Data.FindContainer<Creature>())
            if (matches(pair.second))
                return { true, true };
        InstanceMap* instance = map->ToInstanceMap();
        InstanceScript* script = instance ? instance->GetInstanceScript() : nullptr;
        // A completed encounter cannot be summoned again. An absent or
        // unresolved instance script cannot authorize spending the item.
        if (script && script->GetBossState(1) == DONE)
            return { true, true };
        if (!script || script->GetBossState(1) != NOT_STARTED)
            return {};
    }
    else if (readable)
    {
        std::list<Creature*> found;
        lead->GetCreatureListWithEntryInGrid(found, entry, distance + step->radius + 1.0f);
        for (Creature* creature : found)
            if (matches(creature))
                return { true, true };
    }
    return { readable, false };
}

// The flee read the stand-pull leash's tank hold takes (ReachTargetActions.cpp, #949): the same as UnitFact::fleeing.
bool UnitIsFleeing(Unit* unit)
{
    return IsFleeingMob(unit);
}

bool WaitWalkerStillVetted(Player* lead, Unit* walker)
{
    if (!lead || !walker || !walker->IsInWorld() || !walker->IsCreature() || !walker->IsAlive() || !lead->IsHostileTo(walker) ||
        walker->IsInCombat() || IsFleeingMob(walker) || lead->GetMap() != walker->GetMap())
        return false;
    Creature* const creature = static_cast<Creature*>(walker);
    if (creature->IsInEvadeMode())
        return false;
    PlayerbotAI* const leadAi = PlayerbotAIStorage::Instance().GetAI(lead);
    ai::PullStrategy* const pull = leadAi ? ai::PullStrategy::Get(leadAi) : nullptr;
    float const shot = fx::LeadShotYd(true, pull ? pull->GetRangedOpeningRange() : 0.0f);
    float const minYd = shot > 0.0f && pull ? pull->GetRangedOpeningMinRange() : 0.0f;
    float const yd = lead->GetDistance(walker);
    if (shot <= DungeonRun::kShotMarginYd || yd > DungeonRun::kWaitWalkerPullYd || yd > shot - DungeonRun::kShotMarginYd ||
        yd < minYd + DungeonRun::kWaitWalkerMinMarginYd || std::fabs(walker->GetPositionZ() - lead->GetPositionZ()) > DungeonRun::kWaitGuardZYd ||
        !IsWithinLOSInMapCompat(lead, walker))
        return false;
    Map* const map = lead->GetMap();
    float const x = walker->GetPositionX(), y = walker->GetPositionY(), z = walker->GetPositionZ();
    if (!map || !GridsLoadedAround(map, x, y, DungeonRun::kWaitWalkerPackYd))
        return false;   // an unloaded grid is skipped by the visit: no read, no pull
    std::list<Creature*> near;
    RescueHostileNear check{lead, x, y, z, DungeonRun::kWaitWalkerPackYd};
    Trinity::CreatureListSearcher<RescueHostileNear> searcher(lead, near, check);
    Cell::VisitAllObjects(x, y, map, searcher, DungeonRun::kWaitWalkerPackYd);
    for (Creature* other : near)
        if (other != creature)
            return false;
    return true;
}

bool ReadRunnerPacks(Player* lead, ObjectGuid skip, float x, float y, float z, std::vector<RunnerPackFact>& out)
{
    out.clear();
    std::vector<RunnerPackObs> packs;
    if (!ReadRunnerPacksImpl(lead, skip, x, y, z, DungeonRun::kFleeScanYd, packs))
        return false;
    for (RunnerPackObs const& p : packs)
    {
        RunnerPackFact fact;
        fact.guid = GuidKeyCompat(p.guid);
        fact.entry = p.entry;
        fact.x = p.x;
        fact.y = p.y;
        fact.z = p.z;
        fact.reachYd = p.reachYd;
        fact.inert = p.inert;
        out.push_back(fact);
    }
    return true;
}

bool NearestPointHostile(Player* lead, float x, float y, float z, PointHostileFact& out, bool* read, ai::DungeonPlan const* plan,
    bool loneTrashGate)
{
    out = PointHostileFact();
    if (read)
        *read = false;
    Map* const map = lead ? lead->FindMap() : nullptr;
    // #1013: the same load as the rescue read (ReadRescueFacts), so the note says "unread" only when the grids stay unloaded.
    if (map)
        map->LoadGridsInRange(x, y, DungeonRun::kRescueEvadeVisitYd);
    if (!map || !GridsLoadedAround(map, x, y, DungeonRun::kRescueEvadeVisitYd))
        return false;
    uint32 lowest = lead->GetLevel();
    // The same party the rescue read's reach is computed from (ReadRescueFacts: the living bots on the lead's map), not
    // every group slot: a real player's lower level would give the unit a wider radius here than the search used.
    if (Group* const group = lead->GetGroup())
        for (Group::MemberSlot const& slot : group->GetMemberSlots())
            if (Player* const member = ObjectAccessor::FindPlayer(slot.guid))
                if (member->IsInWorld() && member->IsAlive() && member->FindMap() == map &&
                    BotMgr::Instance().IsBot(member->GetGUID()) && member->GetLevel() < lowest)
                    lowest = member->GetLevel();
    float const rate = sWorld->getRate(RATE_CREATURE_AGGRO);
    std::list<Creature*> found;
    RescueHostileNear check{lead, x, y, z, DungeonRun::kRescueScanYd, lowest, plan};
    Trinity::CreatureListSearcher<RescueHostileNear> searcher(lead, found, check);
    Cell::VisitAllObjects(x, y, map, searcher, DungeonRun::kRescueEvadeVisitYd);
    // The lone-trash exception is the resume gate's read only (ReadRescueFacts): a wipe-return landing counts every
    // aggressive unit, so the note names a lone unlisted unit that holds the point.
    if (loneTrashGate)
        DropLoneTrash(found, lowest, plan);
    if (read)
        *read = true;
    std::vector<wipenote::LiveUnit> units;
    std::vector<PointHostileFact> rows;
    for (Creature* creature : found)
    {
        ai::AggroMob mob;
        mob.level = creature->GetLevel();
        mob.detectionYd = ai::kAggroDetectionYd;
        float const ownReach = ai::AggroRadius(mob, lowest, rate);
        // The hold's own storey rule (LiveHostileHoldsPoint): a floor between the unit and the point is no aggro,
        // however close it stands in 2D, so the note never names a unit that cannot wake on the point.
        fx::HoldSpot const at = CreatureHoldSpot(creature); // #1013: the read's own spot (an evading unit at its home)
        if (std::fabs(at.z - z) > ai::kAggroFloorDz)
            continue;
        float const d = ai::PlanDistance(at.x, at.y, at.z, x, y, z);
        PointHostileFact fact;
        fact.entry = creature->GetEntry();
        fact.guidLow = creature->GetGUID().GetCounter();
        fact.hpPct = uint32(creature->GetHealthPct());
        fact.x = at.x;
        fact.y = at.y;
        fact.z = at.z;
        fact.distanceYd = d;
        fact.reachYd = ownReach;
        rows.push_back(fact);
        wipenote::LiveUnit unit;
        unit.distanceYd = d;
        unit.clearYd = ownReach + DungeonRun::kLiveHostileMarginYd;
        units.push_back(unit);
    }
    // The unit the search held the point by, never a nearer short-reach one that hides it from the note.
    std::size_t const pick = wipenote::NearestHoldingUnit(units);
    if (pick == wipenote::kNoUnit)
        return false;
    out = rows[pick];
    return true;
}

// One definition for every run read of a member's tank-ness (TbRunFacts.h): `PlayerbotAI::IsTank` reads the forced role bit before the kit, so a
// bit left on a class whose kit cannot tank is not a tank (SliceHybridPolicy.h).
bool IsTankMember(Player* bot)
{
    return bot && TortoiseBots::slice::hybrid::CountsAsTank(unsigned(bot->GetClass()), PlayerbotAI::IsTank(bot));
}

// Where the tank steps off a stand it cannot see its pull from (DungeonRun::UnitFact::stepOff*): the first point on the straight way from the
// stand's point to the unit that has its line of sight, asked every 2 yd out to DungeonRun::kStandPullStepOffSearchYd, on the ground, dry,
// within 10 yd of the stand's own height. The tank walks at the unit to open, so that line is where a step off the stand gains it; a step to
// the side is not searched and reads as no point (the run pauses then rather than guess a spot by a patrol lane). One ray per point, the first
// hit ends it, so a stand whose sight is only nicked costs one or two.
bool ReadStepOffPoint(Map* map, ai::PlanStep const& stand, float ux, float uy, float uz, fx::StandPullUnitObs& o, uint32& losQueries)
{
    float const dx = ux - stand.x, dy = uy - stand.y;
    float const flat = std::hypot(dx, dy);
    if (flat < 1.0f)
        return false;
    o.stepOffRead = true;
    float const nx = dx / flat, ny = dy / flat;
    for (float yd = 2.0f; yd <= DungeonRun::kStandPullStepOffSearchYd + 0.01f; yd += 2.0f)
    {
        float const px = stand.x + nx * yd, py = stand.y + ny * yd;
        float const ground = GetHeightCompat(map, px, py, stand.z + 5.0f);
        if (ground <= INVALID_HEIGHT || std::fabs(ground - stand.z) > 10.0f)
            continue;
        if (liquid::PointRefusedOnMap(map, px, py, ground))
            continue; // never a step into lava or water
        ++losQueries;
        if (!IsInLineOfSightCompat(map, px, py, ground + 2.0f, ux, uy, uz + 2.0f))
            continue;
        o.stepOffKnown = true;
        o.stepOffX = px;
        o.stepOffY = py;
        o.stepOffZ = ground;
        return true;
    }
    return false;
}

bool ReadFacts(RunRec& rec, uint32 nowMs, DungeonRun::Facts& f, FactsReport* report)
{
    perfguard::ScopedWork perfFacts("pass", "run", "facts");
    auto const started = std::chrono::steady_clock::now();
    f = Facts();
    Ctx c;
    c.rec = &rec;
    c.nowMs = nowMs;
    c.report = report;
    if (report)
        *report = FactsReport();
    FactsTotals& totals = TotalsRw();
    ++totals.reads;
    auto finish = [&](bool readable)
    {
        FactsReport& r = c.R();
        r.leadReadable = readable;
        auto const us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();
        r.costUs = uint32(us);
        r.handlesIssued = c.state ? uint32(c.state->handles.Size()) : 0;
        totals.totalUs += r.costUs;
        totals.maxUs = std::max(totals.maxUs, r.costUs);
        totals.pathQueries += r.pathQueries;
        totals.gridScans += r.gridScans;
        if (!readable)
            ++totals.unreadable;
        return readable;
    };
    c.state = &StateOf(rec.leader);
    fx::Config const cfg = ReadConfig();
    fx::ApplyConfig(f, cfg);
    // TBF #1032: a plan that flags a row as deep water turns the swim mode on for its map, whatever the knob says.
    if (rec.run.plan)
        f.swim = ai::DungeonRunSwimOn(rec.run.plan->map);
    c.lead = ObjectAccessor::FindPlayer(rec.leader);
    if (!InWorldPlayer(c.lead) || !rec.run.plan)
    {
        f.leadAlive = false;
        if (c.lead)
            ++c.R().membersAbsent;
        return finish(false);
    }
    c.map = c.lead->GetMap();
    c.autoCc = f.autoCc;
    // A run reads this instance: the damage hook notes hits there from now on (UnitFact::reachesTarget, TbRunHurtLog.h).
    run::hurtlog::Watch(c.lead->GetInstanceId(), nowMs);
    bool playerInGroup = false;
    ReadParty(c, f, playerInGroup, cfg);
    if (f.dead > 0)
        ReadRezRoster(c, f);
    ReadLead(c, f);
    // Automatic crowd control: the tank's own selection is never picked, and a unit the map's boss tactics kill first (or must die together with) is
    // no cc target.
    if (f.autoCc)
    {
        ObjectGuid const selected = c.lead->GetTarget();
        if (!selected.IsEmpty())
            f.leadTargetGuid = c.H(selected);
        f.bossTacticNoCc = ai::GetBossTactics().NoCcEntries(c.lead->GetMapId());
    }
    if (f.anyInCombat)
    {
        ReadEngaged(c, f);
        ReadGuard(c, f);
    }
    else if (c.rec->run.fighting || !c.rec->run.ownFightGuids.empty() || !c.rec->run.fightEngagedGuids.empty() ||
        !c.rec->run.fightGraceGuids.empty() || !c.rec->run.skirmishWatchSince.empty())
    {
        f.ownFightRead = ReadOwnFightUnits(c, f.ownFightUnits);
    }
    fx::ReadLeadFacts(f, c.lo);
    // A walk point over deep water swims at the surface (AiPlayerbot.DungeonRunSwim, Facts::walkSwim): the plan points in a pool
    // stand on its floor, and WalkTo must judge the walk at the height the bot floats at, not at the floor.
    if (f.swim && rec.run.phase == DungeonRun::Phase::Walk)
    {
        liquid::LiquidProbe const probe = liquid::ProbeOnMap(c.map, rec.run.walkX, rec.run.walkY, rec.run.walkZ);
        float const collisionHeight = c.lead->GetCollisionHeight();
        if (probe.known && liquid::SwimDeepPointOf(probe.status, probe.level, probe.depthLevel, probe.typeFlags, collisionHeight,
                probe.damageSpell))
        {
            f.walkSwim = true;
            f.walkSwimX = rec.run.walkX;
            f.walkSwimY = rec.run.walkY;
            f.walkSwimPointZ = rec.run.walkZ;
            f.walkSwimZ = ai::BotSwimPolicy::SwimGoalZ(rec.run.walkZ, probe.level, probe.depthLevel, collisionHeight,
                c.lead->GetPositionZ(), false);
        }
    }
    // S9 (F9): the group's loot method (the five 1.12 methods keep their numbers; the core's personal loot reads as -1) and whether the lead leads the group
    // (Commander.cpp:11756), and the instance's doors (a lead revived in another part of the instance, Commander.cpp:11766).
    if (Group* leadGroup = c.lead->GetGroup())
    {
        f.lootMethod = tasks::PolicyLootMethod(uint32(leadGroup->GetLootMethod()));
        f.lootThreshold = uint32(leadGroup->GetLootThreshold());
        f.leadLeadsGroup = leadGroup->IsLeader(c.lead->GetGUID());
        f.lootGroupGuid = GuidKeyCompat(leadGroup->GetGUID());
    }
    if (f.leadAlive)
        f.doors = InstanceDoors(rec.run.plan->map);
    ReadStep(c, f);
    // The current row's own creatures by spawn id (the chase veto's exemption, Run::standChaseOwnSpawns): the read resolved
    // them for the run's current pull or boss row.
    DungeonRun::KeepChaseOwnSpawns(rec.run, f);
    // ... and whether the row's fight has begun at all: the chase veto bounds a fight's chase, so it stays off until the party
    // is in it (Run::standChaseFightStep), where the tank may walk its ordered pull out.
    DungeonRun::KeepChaseFightStarted(rec.run, f);
    // A stand-pull pull row: only its own formations' units (DungeonRun::ScopeStandPullFacts, the Turtle glue's call right
    // after the read; #942): units, residue and patrollers of another formation are dropped, the pack's formations are
    // kept for the step. Every other row is left as read.
    DungeonRun::ScopeStandPullFacts(rec.run, f);
    // The rest cap extension (TortoiseBots.Run.RestCapExtend): on a full-flag rest row within a window of its cap
    // (TortoiseBots.Run.RestCapSec) or past it, one grid scan for the living hostiles near the party. One holding the lead
    // bot or a living member within its own aggro reach keeps the old cap and pause; a clear read lets a still-rising rest
    // wait on. Not read (no key, no full rest row, a rest far from its cap): the policy never extends on an unread party.
    ai::PlanStep const* const restStep = DungeonRun::Current(rec.run);
    if (f.restCapExtend && c.lead->IsAlive() && rec.run.phase == DungeonRun::Phase::Rest && restStep &&
        restStep->kind == ai::PlanStepKind::Rest && (restStep->flags & ai::kPlanFlagRestFull) &&
        rec.run.restRowMs + DungeonRun::kRestCapExtendWindowMs >= DungeonRun::Tuning().restCapMs)
    {
        // The party's own spread (a member may stand a walk behind) plus one aggro reach, around the lead bot and
        // around every living member that stands farther out than the spread the lead bot's scan already covers
        // (kSeeYd + 30 within kSeeYd of it): a member beyond it is scanned at its own spot, so no member is left unscanned.
        float const restScanYd = DungeonRun::kSeeYd + 30.0f;
        float const restCoveredYd = restScanYd - DungeonRun::kSeeYd;
        std::list<Unit*> around;
        auto scanAround = [&](WorldObject const* centre)
        {
            Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(centre, c.lead, restScanYd);
            Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(c.lead, around, check);
            ++c.R().gridScans;
            Cell::VisitAllObjects(centre, searcher, restScanYd);
        };
        scanAround(c.lead);
        for (Player* bot : c.bots)
            if (bot != c.lead && bot->GetDistance(c.lead) > restCoveredYd)
                scanAround(bot);
        f.restHostileRead = true;
        for (Unit* unit : around)
        {
            if (!unit->IsCreature() || !unit->IsAlive() || !unit->GetOwnerGUID().IsEmpty() || !c.lead->IsHostileTo(unit))
                continue;
            Creature* const creature = static_cast<Creature*>(unit);
            auto const holds = [creature](Player* bot)
            {
                float const aggroReach = creature->GetAttackDistance(bot);
                return fx::Dist3(creature->GetPositionX(), creature->GetPositionY(), creature->GetPositionZ(),
                    bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()) <= aggroReach;
            };
            if (holds(c.lead))
            {
                f.restHostileNear = true;
                break;
            }
            for (Player* bot : c.bots)
                if (bot != c.lead && holds(bot))
                {
                    f.restHostileNear = true;
                    break;
                }
            if (f.restHostileNear)
                break;
        }
    }
    // The rescue's own point read, only while the run asks for it (one grid scan per request, never per tick). An approach skip
    // whose point is in sight by now is dropped by the policy before any read (StrandedTeleportTick) only until it is approved:
    // once its members are moving the skip goes on, and the lead bot's own send is judged on this read, so it is serviced then.
    // A full wipe's return (strandWipe) is read in sight too: the party revives where it fell, within kSeeYd of the point, and
    // its return is never approved first (#946, Maraudon run 13: every point went unread and the return paused).
    // rec.run.rescueScanGate says the request is the resume gate's own: only that read leaves a lone unlisted non-elite unit out.
    if (rec.run.rescueScanWanted && !(rec.run.strandApproach && !rec.run.strandWipe && !rec.run.skipApproved && f.seen) &&
        c.lead->IsAlive() &&
        c.lead->IsInWorld())
        ReadRescueFacts(c, rec.run.rescueScanX, rec.run.rescueScanY, rec.run.rescueScanZ, f, rec.run.rescueScanGate);
    else if (rec.run.lootAhead.scanWanted && c.lead->IsAlive() && c.lead->IsInWorld())
        ReadRescueFacts(c, rec.run.lootAhead.x, rec.run.lootAhead.y, rec.run.lootAhead.z, f, false);
    else if (rec.run.lootStepScanWanted && restStep && restStep->kind == ai::PlanStepKind::Loot &&
        c.lead->IsAlive() && c.lead->IsInWorld())
        ReadRescueFacts(c, rec.run.rescueScanX, rec.run.rescueScanY, rec.run.rescueScanZ, f, false);
    // The flee chase's pack read around the runner the run asked about (Run::fleeScanWanted), on the same terms.
    if (rec.run.fleeScanWanted && c.lead->IsAlive() && c.lead->IsInWorld())
        ReadFleeFacts(c, rec.run.fleeScanWanted, rec.run.fleeScanX, rec.run.fleeScanY, rec.run.fleeScanZ,
            rec.run.fleeScanYd, f);
    // The corpse regroup's own pack read around the dead lead bot's body (Run::corpseScanWanted).
    if (rec.run.corpseScanWanted && c.lead->IsInWorld())
        ReadCorpseFacts(c, rec.run.corpseScanX, rec.run.corpseScanY, rec.run.corpseScanZ, f);
    // The dead members' bodies' own pack read (Run::rezBodyScanWanted): no revive or resurrection raises a member a
    // live, unpulled pack still holds.
    if (rec.run.rezBodyScanWanted)
        ReadRezBodyFacts(c, f);
    // The stand pull's shot (#942, Commander.cpp ReadPullStand): the lead bot's ranged opening range from its own pull
    // strategy, on an authored stand-pull step and a sweeping data hold's step once its sweep is near due (DungeonRun::HoldSweepNearDue:
    // its ranged sweep pull, TBF #977) only (fx::LeadShotYd); 0 everywhere else, so plain pulls are unchanged.
    // No firing-stand reader on ForeverCore: a stand request reads as none found (fx::AnswerShotStandUnread).
    if ((DungeonRun::AuthoredStandStep(rec.run) || DungeonRun::HoldSweepNearDue(rec.run)) && c.lead->IsAlive() && c.lead->IsInWorld())
    {
        PlayerbotAI* const leadAi = PlayerbotAIStorage::Instance().GetAI(c.lead);
        ai::PullStrategy* const pull = leadAi ? ai::PullStrategy::Get(leadAi) : nullptr;
        // (GetRangedOpeningRange -> GetRangedBlocker may equip ammo on the lead bot here, as GetPullActionName already does.)
        f.leadShotYd = fx::LeadShotYd(true, pull ? pull->GetRangedOpeningRange() : 0.0f);
        // ... and, with a shot, what the gate judges each listed unit by (fx::FillStandPullUnits): the lead bot sees it
        // (the core's IsWithinLOSInMap, as the hop read and the healer-sight read ask it) and it walks a patrol (the
        // same WAYPOINT reads as ObserveCreature). Map thread, no database query.
        // #1016: the stand's own sight to the unit (a stand-pull PULL row: the plan's move row before it), asked from the stand's point at
        // eye height, not from where the tank stands: the line `stand <point> has no line of sight to <unit>` is about that point.
        ai::PlanStep const* const sightStand = DungeonRun::StandPullRowStand(rec.run);
        fx::FillStandPullUnits(f, [&c, sightStand](std::uint64_t handle, bool wantLos, fx::StandPullUnitObs& o)
        {
            ObjectGuid guid;
            if (!handle || !c.state || !c.state->handles.Resolve(handle, guid))
                return;
            Creature* const creature = ObjectAccessor::GetCreature(*c.lead, guid);
            if (!creature || !creature->IsInWorld() || !creature->IsAlive())
                return;
            o.read = true;
            o.ownWaypoint = WalksWaypointPath(creature);
            if (CreatureGroup* group = creature->GetFormation())
                if (Creature* leader = group->GetLeader())
                    o.followsWaypointLeader = leader != creature && leader->IsAlive() && WalksWaypointPath(leader);
            // The lap of the patrol it walks, from its waypoint path (the stand pull waits a full lap: #1028).
            if (o.ownWaypoint || o.followsWaypointLeader)
                o.cycleMs = PatrolLapMs(c.state, creature);
            if (wantLos)
            {
                ++c.R().losQueries;
                o.los = IsWithinLOSInMapCompat(c.lead, creature);
                if (sightStand && c.lead->GetMap())
                {
                    ++c.R().losQueries;
                    o.losStandRead = true;
                    o.losStand = IsInLineOfSightCompat(c.lead->GetMap(), sightStand->x, sightStand->y, sightStand->z + 2.0f,
                        creature->GetPositionX(), creature->GetPositionY(), creature->GetPositionZ() + 2.0f);
                    // The stand cannot see it: where the tank would step off it for the sight (the row allows a few steps only).
                    if (!o.losStand)
                        ReadStepOffPoint(c.lead->GetMap(), *sightStand, creature->GetPositionX(), creature->GetPositionY(),
                            creature->GetPositionZ(), o, c.R().losQueries);
                }
            }
        });
        // ... and, on a stand-pull PULL row with a shot out of combat (fx::StandPatrolsWanted), the other patrols the gate's
        // clearance waits for (Facts::standPatrols, #943): one grid scan of unfriendly units around the lead bot (the hop
        // and wait_clear search) out to fx::StandPatrolScanYd, the same WAYPOINT reads as above; no sight query, no
        // database query. fx::FillStandPatrols keeps the patrols on the row's floor, not the row's own, the nearest 16.
        ai::PlanStep const* const row = DungeonRun::Current(rec.run);
        if (row && fx::StandPatrolsWanted(f, rec.run))
        {
            float const range = fx::StandPatrolScanYd(f, rec.run);
            std::list<Unit*> around;
            Trinity::AnyUnfriendlyUnitInObjectRangeCheck check(c.lead, c.lead, range);
            Trinity::UnitListSearcher<Trinity::AnyUnfriendlyUnitInObjectRangeCheck> searcher(c.lead, around, check);
            ++c.R().gridScans;
            Cell::VisitAllObjects(c.lead, searcher, range);
            std::vector<fx::StandPatrolObs> seen;
            for (Unit* unit : around)
            {
                if (seen.size() >= 4 * fx::kMaxListed)
                {
                    ++c.R().listsCut;
                    break;
                }
                Creature* const creature = unit->ToCreature();
                if (!creature || !creature->GetOwnerGUID().IsEmpty() || !creature->IsAlive() || creature->IsInCombat() ||
                    !c.lead->IsHostileTo(creature) || (c.judge && !c.judge->IsValidAttackTarget(creature)))
                    continue;
                fx::StandPatrolObs o;
                o.alive = true;
                o.hostile = true;
                o.ownWaypoint = WalksWaypointPath(creature);
                if (CreatureGroup* group = creature->GetFormation())
                    if (Creature* leader = group->GetLeader())
                        o.followsWaypointLeader = leader != creature && leader->IsAlive() && WalksWaypointPath(leader);
                if (!o.ownWaypoint && !o.followsWaypointLeader)
                    continue;
                o.handle = c.H(creature->GetGUID());
                o.entry = creature->GetEntry();
                o.x = creature->GetPositionX();
                o.y = creature->GetPositionY();
                o.z = creature->GetPositionZ();
                o.distLead = c.lead->GetDistance(creature);
                o.attackable = true; // the judge's IsValidAttackTarget above
                o.formation = FormationOf(c, creature); // its pick's escort is the row's own (fx::FillStandPatrols)
                seen.push_back(o);
            }
            // The other patrol's lap (the hold on it is two laps, #1028) is read for the patrols FillStandPatrols keeps only.
            auto const lapOf = [&c](std::uint64_t handle) -> std::uint32_t
            {
                ObjectGuid guid;
                if (!handle || !c.state || !c.state->handles.Resolve(handle, guid))
                    return 0;
                return PatrolLapMs(c.state, ObjectAccessor::GetCreature(*c.lead, guid));
            };
            fx::FillStandPatrols(f, rec.run, row->z, seen, lapOf);
            // The away formation's known unit (StandPullAwayWait waits for its lap, not the fixed two loops, #1028).
            if (f.packNearestLeft.guid && f.packNearestLeft.formation)
                f.packNearestLeft.cycleMs = lapOf(f.packNearestLeft.guid);
        }
    }
    // #1043 f3: a wait_clear's returning-walker pull opens from where the party waits with the same ranged `pullback`, so the
    // wait reads the lead bot's shot too: DungeonRun::WaitWalkerToPull pulls the walker only within it and otherwise waits as
    // before, so the tank never walks at it. 0 on every other step.
    if (const ai::PlanStep* const wait = DungeonRun::Current(rec.run);
        wait && wait->kind == ai::PlanStepKind::WaitClear && c.lead->IsAlive() && c.lead->IsInWorld())
    {
        PlayerbotAI* const leadAi = PlayerbotAIStorage::Instance().GetAI(c.lead);
        ai::PullStrategy* const pull = leadAi ? ai::PullStrategy::Get(leadAi) : nullptr;
        // The walker pull's own shot (never leadShotYd: a wait_clear step's walk-back hop pulls keep the plain rules).
        f.waitWalkerShotYd = fx::LeadShotYd(true, pull ? pull->GetRangedOpeningRange() : 0.0f);
        // The opener's dead zone: a walker inside it would send the tank in for a melee `reach pull` (WaitWalkerToPull).
        f.waitWalkerShotMinYd = f.waitWalkerShotYd > 0.0f && pull ? pull->GetRangedOpeningMinRange() : 0.0f;
    }
    fx::AnswerShotStandUnread(f, rec.run.shotStandFor);
    NotKnownField(c, "members.actedMs(exact)");
    return finish(true);
}

uint64 HandleFor(ObjectGuid leader, ObjectGuid guid, uint32 nowMs)
{
    return StateOf(leader).handles.Handle(guid, nowMs);
}

bool ResolveHandle(ObjectGuid leader, uint64 handle, ObjectGuid& out)
{
    auto const it = States().find(leader);
    return it != States().end() && it->second.handles.Resolve(handle, out);
}

void PublishChaseRowOwn(RunRec& rec)
{
    ObjectGuid const leader = rec.leader;
    facts::FillChaseRowOwn(rec.run,
        [leader](uint64 handle, ObjectGuid& out) { return ResolveHandle(leader, handle, out); }, rec.chaseRowOwn);
}

void ForgetRun(ObjectGuid leader)
{
    States().erase(leader);
}

int StepMatchedMembers(RunRec const& rec, size_t stepIndex)
{
    ai::DungeonPlan const* plan = rec.run.plan;
    if (!plan || stepIndex >= plan->steps.size())
        return -1;
    Player* lead = ObjectAccessor::FindPlayer(rec.leader);
    if (!InWorldPlayer(lead) || lead->GetMapId() != plan->map)
        return -1;
    ai::PlanStep const& step = plan->steps[stepIndex];
    std::vector<StepUnit> const& rows = UnitsOfPlan(plan->name);
    int total = 0;
    for (StepUnit const& row : rows)
        if (row.leg == step.leg && row.seq == step.seq)
            ++total;
    if (!total)
        return -1;
    std::shared_ptr<PlanCheck const> const held = CheckPlanOnMap(plan->name, lead->GetMap(), false);
    if (!held)
        return -1;
    PlanCheck const& check = *held;
    int matched = 0;
    for (UnitCheck const& u : check.units)
        if (u.leg == step.leg && u.seq == step.seq && u.result != UnitResult::Missing)
            ++matched;
    return matched;
}

FactsTotals const& Totals()
{
    return TotalsRw();
}
}
}

#endif
