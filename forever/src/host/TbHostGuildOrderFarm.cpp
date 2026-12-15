#include "host/TbHostGuildOrderFarm.h"
#include "host/TbHostGuildOrderFarmPure.h"

#include "host/TbEngineBrain.h"
#include "host/TbHostGuildOrderDrop.h"
#include "host/TbHostGuildOrderSkin.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbSqlNames.h"
#include "host/TbHostTaxi.h"
#include "host/TbTravelHelpers.h"

#include "playerbot/GuildOrderSources.h"
#include "playerbot/PlayerbotAI.h"
#include "PlayerbotAIStorage.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/actions/ChooseTravelTargetAction.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/TravelNode.h"
#include "playerbot/policy/profession/ProfessionPickPolicy.h"
#include "playerbot/policy/travel/TravelRouteDangerPolicy.h"
#include "runtime/GuildOrderContract.h"
#include "runtime/GuildOrderGiveUpPolicy.h"
#include "runtime/GuildOrderSourcesPolicy.h"
#include "runtime/GuildOrderStore.h"
#include "runtime/GuildOrderTravelPolicy.h"
#include "runtime/policy/provision/GatherToolPolicy.h"

#include "CellImpl.h"
#include "Creature.h"
#include "CreatureData.h"
#include "DB2Stores.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Log.h"
#include "Maps/Map.h"
#include "Maps/TerrainMgr.h"
#include "Pools/PoolMgr.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SharedDefines.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// The prelude's sLog is its printf proxy, which TC_LOG_*'s `Log* logInstance = sLog;` cannot take; put the core's
// logger back for this file's own lines (as TbHostTravelPurposes.cpp).
#undef sLog
#define sLog Log::instance()

using namespace TortoiseBots::GuildOrders;

namespace
{

// A node spawn point the trip may walk to. Only the open continents are
// indexed, so a zone is always on the bot's own map before the trip starts.
struct FarmPoint
{
    uint32_t mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    // The gameobject spawn row of a herb or ore node; 0 for a creature point.
    uint64_t spawnId = 0;
};

// One herb or ore node template: the item each loot row can yield and what
// the node's lock asks from the gatherer.
struct NodeEntry
{
    uint32_t entry = 0; // gameobject template entry
    uint32_t skillId = 0;
    uint32_t reqSkill = 0;
    std::vector<std::pair<uint32_t, float>> items; // itemId, best chance percent
};

// One hostile creature spawn on the danger grid: its classic level, whether it
// is an elite, and which player faction it attacks on sight.
struct DangerSpawn
{
    uint8_t level = 0;
    bool elite = false;
    bool hostileAlly = false;
    bool hostileHorde = false;
};

// The danger grid's cell: small enough that a spot reads only the creatures
// around it, large enough that a spot touches a handful of cells.
constexpr float kDangerCellYd = 40.0f;

// The normal travel layer's hostile-town point rule: a spot within guard
// reach of a town of the other faction is no place to walk to or work.
constexpr float kHostileTownPointYd = 60.0f;

bool InGuardedHostileTown(Player* bot, uint32_t mapId, float x, float y, float z)
{
    if (!bot)
        return false;
    return TortoiseBots::engine::AvoidHostileTowns() &&
        TortoiseBots::engine::IsGuardedHostileTownFor(bot, mapId, x, y, z, kHostileTownPointYd);
}

// Pool membership and respawn times live on the map, not in its loaded grids,
// so this answers for a node whose grid is unloaded. A point on another map
// says nothing about this map's pools, so it stays eligible.
bool NodePointLive(Map* map, FarmPoint const& point)
{
    if (point.spawnId == 0 || !map || map->GetId() != point.mapId)
        return true;
    bool const pooled = sPoolMgr->IsPartOfAPool<GameObject>(point.spawnId) != 0;
    bool const pooledSpawned = !pooled || map->GetPoolData().IsSpawnedObject<GameObject>(point.spawnId);
    return tbhost::guild_order_farm::FarmNodeLive(point.spawnId, pooled, pooledSpawned,
        std::int64_t(map->GetGORespawnTime(point.spawnId)), std::int64_t(GameTime::GetGameTime()));
}

uint64_t CellKey(uint32_t mapId, float x, float y, float cellYd)
{
    int32_t const cx = int32_t(std::floor(x / cellYd));
    int32_t const cy = int32_t(std::floor(y / cellYd));
    return (uint64_t(mapId) << 48) | (uint64_t(uint32_t(cx) & 0xFFFFFFu) << 24) | uint64_t(uint32_t(cy) & 0xFFFFFFu);
}

struct FarmSourceIndex
{
    bool built = false;
    // Every hostile creature spawn of the two continents by danger cell: the
    // spot planner reads how dangerous the ground around a spot is.
    std::unordered_map<uint64_t, std::vector<DangerSpawn>> dangerCells;
    std::unordered_map<uint32_t, std::vector<ai::GuildOrderEntrySource>> byItem;
    std::unordered_map<int32_t, std::vector<ai::GuildOrderZoneSlice>> zonesByEntry;
    std::unordered_map<int32_t, std::unordered_map<uint32_t, std::vector<FarmPoint>>> pointsByEntryZone;
    // Items only excluded-rank creatures supply (elite, rare-elite, boss): the
    // plan says `elite` for them instead of `nosource`.
    std::unordered_set<uint32_t> eliteItems;
};

std::mutex& IndexMutex()
{
    static std::mutex mutex;
    return mutex;
}

FarmSourceIndex& Index()
{
    static FarmSourceIndex index;
    return index;
}

// Live node spawns of one item in one zone, with the same pool and respawn
// test the point pick uses. Pool membership and respawn times come from the
// map, so the count never loads a grid. -1 when there is nothing to count: the
// zone has no node spawn rows on the bot's map, or the map is not loaded yet.
int32_t CountLiveZoneNodes(FarmSourceIndex const& index, uint32_t itemId, uint32_t zoneId,
    uint32_t mapId, Map* map)
{
    if (!map || map->GetId() != mapId)
        return -1;
    auto const found = index.byItem.find(itemId);
    if (found == index.byItem.end())
        return -1;
    std::unordered_set<int32_t> seen;
    uint32_t total = 0;
    uint32_t live = 0;
    for (ai::GuildOrderEntrySource const& source : found->second)
    {
        if (!seen.insert(source.entry).second)
            continue;
        auto const entry = index.pointsByEntryZone.find(source.entry);
        if (entry == index.pointsByEntryZone.end())
            continue;
        auto const zone = entry->second.find(zoneId);
        if (zone == entry->second.end())
            continue;
        for (FarmPoint const& point : zone->second)
        {
            if (point.mapId != mapId || point.spawnId == 0)
                continue;
            ++total;
            if (NodePointLive(map, point))
                ++live;
        }
    }
    return total ? int32_t(live) : -1;
}

// ---------------------------------------------------------------------------------------------------------------------
// The node loot tables. One guarded read of the two tables, then the item
// chances of a node's loot id with one level of reference resolution. The
// world resolves a single indirection, and a nested reference is not promised
// by a farm plan either.
// ---------------------------------------------------------------------------------------------------------------------

struct LootRow
{
    uint32_t itemId = 0;
    float chance = 0.0f;
    uint8_t group = 0;
    bool reference = false;
};

using LootRows = std::unordered_map<uint32_t, std::vector<LootRow>>;

void LoadLootRows(char const* tableName, LootRows& out)
{
    std::string const sql = std::string("SELECT `Entry`, `ItemType`, `Item`, `Chance`, `QuestRequired`, `GroupId` FROM `") +
        tableName + "`";
    bool schemaMissing = false;
    QueryResult result = TbSqlNames::Query(sql.c_str(), &schemaMissing);
    if (schemaMissing || !result)
        return;

    do
    {
        Field* fields = result->Fetch();
        LootRow row;
        uint32_t const lootId = fields[0].GetUInt32();
        int32_t const itemType = fields[1].GetInt32();
        uint32_t const itemId = fields[2].GetUInt32();
        row.chance = fields[3].GetFloat();
        bool const questOnly = fields[4].GetBool();
        row.group = fields[5].GetUInt8();
        if (!lootId || !itemId || questOnly || (itemType != 0 && itemType != 1))
            continue;
        row.itemId = itemId;
        row.reference = itemType == 1;
        out[lootId].push_back(row);
    } while (result->NextRow());
}

struct LootChances
{
    std::unordered_map<uint32_t, float> best;
};

// Every item of one loot id with its chance percent. `multiplier` is the gate
// of the reference row that led here (1.0 at the top). Rows in a group share
// the group's budget; an explicit chance is its own, a zero chance is the
// even split of the group.
void CollectChances(LootRows const& rows, LootRows const& references, uint32_t lootId, float multiplier,
    int depth, LootChances& out)
{
    if (!lootId || depth <= 0 || multiplier <= 0.0f)
        return;
    auto const found = rows.find(lootId);
    if (found == rows.end())
        return;

    std::unordered_map<uint8_t, uint32_t> groupSizes;
    for (LootRow const& row : found->second)
        if (row.group)
            ++groupSizes[row.group];

    for (LootRow const& row : found->second)
    {
        float gate = row.chance;
        if (gate <= 0.0f && row.group)
        {
            uint32_t const size = groupSizes[row.group];
            gate = size ? 100.0f / float(size) : 0.0f;
        }
        if (gate <= 0.0f)
            continue;
        float const chance = (gate >= 100.0f ? 100.0f : gate) * multiplier;
        if (row.reference)
        {
            CollectChances(references, references, row.itemId, chance / 100.0f, depth - 1, out);
            continue;
        }
        auto const known = out.best.find(row.itemId);
        if (known == out.best.end() || chance > known->second)
            out.best[row.itemId] = chance;
    }
}

std::vector<NodeEntry> LoadNodeEntries(LootRows const& goLoot, LootRows const& refLoot)
{
    std::vector<NodeEntry> out;
    for (auto const& [entry, info] : sObjectMgr->GetGameObjectTemplates())
    {
        if (info.type != GAMEOBJECT_TYPE_CHEST)
            continue;
        uint32_t const lootId = info.GetLootId();
        if (!lootId)
            continue;

        LockEntry const* lock = sLockStore.LookupEntry(info.GetLockId());
        if (!lock)
            continue;
        uint32_t skillId = 0;
        uint32_t reqSkill = 0;
        for (uint32_t i = 0; i < MAX_LOCK_CASE; ++i)
        {
            if (lock->Type[i] != LOCK_KEY_SKILL)
                continue;
            skillId = uint32_t(SkillByLockType(LockType(lock->Index[i])));
            reqSkill = std::max<uint32_t>(1, lock->Skill[i]);
            break;
        }
        if (skillId != TortoiseBots::prof::SkillMining && skillId != TortoiseBots::prof::SkillHerbalism)
            continue;

        LootChances chances;
        CollectChances(goLoot, refLoot, lootId, 1.0f, 3, chances);
        if (chances.best.empty())
            continue;

        NodeEntry node;
        node.entry = entry;
        node.skillId = skillId;
        node.reqSkill = reqSkill;
        for (auto const& [itemId, chance] : chances.best)
            if (chance > 0.0f)
                node.items.emplace_back(itemId, chance);
        if (!node.items.empty())
            out.push_back(std::move(node));
    }
    return out;
}

// A node spawn inside an instance is not outdoor farm ground. The Deadmines
// entrance area carries the dungeon flag while its zone resolves as its own
// id, so the area and every zone it belongs to are checked, not the id alone.
bool AreaIsInstance(AreaTableEntry const* area)
{
    for (uint32_t depth = 0; area && depth < 8; ++depth)
    {
        if (area->GetFlags().HasFlag(AreaFlags::OnMapDungeon))
            return true;
        if (!area->ParentAreaID)
            break;
        area = sAreaTableStore.LookupEntry(area->ParentAreaID);
    }
    return false;
}

// The area id an instance map itself is named by: a node spawn there resolves
// to that zone even when its area row does not carry the dungeon flag.
std::unordered_set<uint32_t> InstanceAreaIds()
{
    std::unordered_set<uint32_t> out;
    for (MapEntry const* map : sMapStore)
        if (map && map->IsDungeon() && map->AreaTableID)
            out.insert(map->AreaTableID);
    return out;
}

// A zone's reach rule: a near zone is walked, so only the point matters. A
// far one needs a flight to a KNOWN node near the zone (a flight leg may not
// land on an unknown node; the boarding master is learned on the spot) that
// the taxi graph joins to the bot's master, and the landing has to save a
// long walk. The node is the nearest one the bot knows, not necessarily the
// zone's own flight master: landing a little short still beats walking.
bool FarmZoneTravelPossible(Player* bot, uint32_t mapId, float x, float y, float z,
    float nearestSq, uint32_t botTaxiNode)
{
    if (!bot || !bot->IsInWorld() || mapId != bot->GetMapId() || nearestSq < 0.0f)
        return false;
    float const walkYd = std::sqrt(nearestSq);
    if (walkYd < TortoiseBots::GuildOrders::kFarmWalkReachYd)
        return true;
    uint32_t const zoneNode = tbhost::taxi::NearestKnownNode(bot, mapId, x, y, z);
    if (!botTaxiNode || !zoneNode)
        return false;
    // The bot already stands at this node: a second leg says nothing.
    if (zoneNode == botTaxiNode)
        return true;
    // A multi-hop taxi route is a flight too: the core's handler builds it
    // from the boarding master to the known destination node.
    if (tbhost::taxi::NodeRoute(bot, botTaxiNode, zoneNode).size() < 2)
        return false;

    TaxiNodesEntry const* master = sTaxiNodesStore.LookupEntry(botTaxiNode);
    TaxiNodesEntry const* landing = sTaxiNodesStore.LookupEntry(zoneNode);
    if (!master || !landing)
        return false;

    TortoiseBots::GuildOrders::FarmZoneTravelInputs reach;
    reach.onBotMap = true;
    reach.walkYd = walkYd;
    reach.destinationKnown = true;
    reach.routeFound = true;
    reach.toMasterYd = WorldPosition(bot).distance(
        WorldPosition(master->ContinentID, master->Pos.X, master->Pos.Y, master->Pos.Z));
    reach.fromLandingYd = WorldPosition(landing->ContinentID, landing->Pos.X, landing->Pos.Y, landing->Pos.Z)
        .distance(WorldPosition(mapId, x, y, z));
    return TortoiseBots::GuildOrders::FarmZoneTravelReachable(reach);
}

// Cached node-graph journey to one spawn: the rank only needs the comparison,
// and a bot that stands still would otherwise pay a fresh A* for every zone on
// every plan tick.
struct FarmRouteCost
{
    bool found = false;
    float seconds = 0.0f;
    uint32_t expiresMs = 0;
};

std::mutex& FarmRouteCostMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<uint64_t, FarmRouteCost>& FarmRouteCosts()
{
    static std::unordered_map<uint64_t, FarmRouteCost> costs;
    return costs;
}

// 100 yd cells on both ends: the rank only needs to know which journey is
// shorter, and a bot walking within a cell must not pay for a fresh A* every
// plan tick.
uint64_t FarmRouteCostKey(Player* bot, uint32_t mapId, float x, float y, float z)
{
    auto cell = [](float value) { return uint32_t(int32_t(std::floor(value / 100.0f))); };
    uint64_t hash = bot->GetGUID().GetCounter() * 0x9E3779B97F4A7C15ull;
    auto mix = [&hash](uint64_t value) { hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2); };
    mix(bot->GetMapId());
    mix(cell(bot->GetPositionX()));
    mix(cell(bot->GetPositionY()));
    mix(bot->GetPositionZ() > 0.0f ? 1u : 0u);
    mix(mapId);
    mix(cell(x));
    mix(cell(y));
    mix(cell(z));
    return hash;
}

// Seconds of one node route: the graph's own edge costs (walk time, flight
// time, boat and portal time, level penalties) plus the straight-line legs
// outside the graph, from the bot to the first node and from the last node to
// the spawn. The A* only walks edges this bot may take; a missing or refused
// edge contributes nothing rather than dropping the whole route.
float FarmRouteEdgeSeconds(Player* bot, ai::TravelNodeRoute& route, WorldPosition const& from,
    WorldPosition const& to)
{
    ai::TravelCostContext context(bot);
    uint32_t const gold = bot->GetMoney();
    float total = 0.0f;
    std::vector<ai::TravelNode*>& nodes = route.getNodes();
    for (size_t i = 1; i < nodes.size(); ++i)
    {
        ai::TravelNode* const prev = nodes[i - 1];
        ai::TravelNode* const next = nodes[i];
        if (!prev || !next || !prev->hasPathTo(next))
            continue;
        ai::TravelNodePath* const path = prev->getPathTo(next);
        float const cost = path ? path->getCost(context, gold) : -1.0f;
        if (cost > 0.0f)
            total += cost;
    }
    float const speed = std::max(1.0f, context.speed);
    if (!nodes.empty() && nodes.front() && nodes.front()->getPosition())
        total += from.distance(*nodes.front()->getPosition()) / speed;
    if (!nodes.empty() && nodes.back() && nodes.back()->getPosition())
        total += to.distance(*nodes.back()->getPosition()) / speed;
    return total;
}

// Travel time of the node-graph route from the bot to one spawn, in seconds.
// The graph already refuses links this bot cannot use (unknown taxi node, no
// fare, landing in a hostile town for the trip rule) and prices walking,
// flights, boats and portals, so the sum is the journey the travel layer would
// actually take. The nearest nodes on each end are tried rather than the full
// position search: the walk legs are priced straight-line, so no navmesh is
// asked on a plan tick (the travel action checks the real walk when it moves).
// `true` means the graph has a route; `false` leaves the caller to price the
// direct walk the pathfinder falls back to.
bool FarmRouteSeconds(Player* bot, uint32_t mapId, float x, float y, float z, float& seconds)
{
    seconds = -1.0f;
    if (!bot || !bot->IsInWorld() || !bot->FindMap() || mapId != bot->GetMapId())
        return false;

    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    uint64_t const key = FarmRouteCostKey(bot, mapId, x, y, z);
    {
        std::lock_guard<std::mutex> lock(FarmRouteCostMutex());
        auto& cache = FarmRouteCosts();
        auto const it = cache.find(key);
        if (it != cache.end() && int32_t(nowMs - it->second.expiresMs) < 0)
        {
            seconds = it->second.seconds;
            return it->second.found;
        }
        if (cache.size() > 20000)
            cache.clear();
    }

    WorldPosition const from(bot);
    WorldPosition const to(mapId, x, y, z);
    bool found = false;
    float best = -1.0f;
    {
        // The map may still be generated: one shared lock for the whole read,
        // the same way getFullPath guards its getRoute call.
        std::shared_lock<std::shared_timed_mutex> lock(sTravelNodeMap.m_nMapMtx);
        // getNodes() sorts every node of the map by distance to the point.
        std::vector<ai::TravelNode*> const startNodes = sTravelNodeMap.getNodes(from);
        std::vector<ai::TravelNode*> const endNodes = sTravelNodeMap.getNodes(to);
        size_t const startCount = std::min<size_t>(3, startNodes.size());
        size_t const endCount = std::min<size_t>(3, endNodes.size());
        for (size_t i = 0; i < startCount && !found; ++i)
            for (size_t j = 0; j < endCount && !found; ++j)
            {
                ai::TravelNode* const start = startNodes[i];
                ai::TravelNode* const end = endNodes[j];
                if (!start || !end || start == end)
                    continue;
                // The travel layer's own position search tries the nearest
                // node combinations in this order and takes the first one
                // that has a route; the same answer is what it will travel.
                ai::TravelNodeRoute route = sTravelNodeMap.getRoute(start, end, bot);
                if (route.isEmpty())
                {
                    route.cleanTempNodes();
                    continue;
                }
                best = FarmRouteEdgeSeconds(bot, route, from, to);
                route.cleanTempNodes();
                found = true;
            }
    }

    std::lock_guard<std::mutex> lock(FarmRouteCostMutex());
    FarmRouteCosts()[key] = FarmRouteCost{ found, found ? best : 0.0f, nowMs + 3 * 60 * 1000 };
    seconds = found ? best : -1.0f;
    return found;
}

// The journey a farm zone is ranked by: the graph route when the bot's graph
// has one, else the direct walk the travel layer falls back to. A zone with no
// spawn on the bot's map has no journey (negative). `graphRoute` says the
// travel layer's own route exists, which is also its reachability answer.
float FarmZoneTravelSeconds(Player* bot, uint32_t mapId, float x, float y, float z, float nearestSq,
    bool& graphRoute)
{
    graphRoute = false;
    if (!bot || nearestSq < 0.0f)
        return -1.0f;
    float graphSeconds = 0.0f;
    if (FarmRouteSeconds(bot, mapId, x, y, z, graphSeconds))
    {
        graphRoute = true;
        return graphSeconds;
    }
    return std::sqrt(nearestSq) / std::max(1.0f, bot->GetSpeed(MOVE_RUN));
}

// Every creature spawn of the two continents that attacks a player faction on
// sight, by danger cell. Critters and creatures without a classic level are
// left out; the grid holds levels and flags only, never a live creature.
void IndexDangerSpawns(FarmSourceIndex& index)
{
    FactionTemplateEntry const* ally = sFactionTemplateStore.LookupEntry(1);  // Human
    FactionTemplateEntry const* horde = sFactionTemplateStore.LookupEntry(2); // Orc
    if (!ally || !horde)
        return;
    std::unordered_map<uint32_t, std::optional<DangerSpawn>> byEntry;
    uint32_t spawns = 0;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        (void)spawnId;
        if (data.mapId > 1)
            continue;
        auto known = byEntry.find(data.id);
        if (known == byEntry.end())
        {
            std::optional<DangerSpawn> facts;
            CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(data.id);
            std::pair<std::uint8_t, std::uint8_t> const* level = sObjectMgr->GetCreatureClassicLevel(data.id);
            FactionTemplateEntry const* faction = info ? sFactionTemplateStore.LookupEntry(info->faction) : nullptr;
            if (info && level && level->second && faction && info->type != CREATURE_TYPE_CRITTER)
            {
                DangerSpawn spawn;
                spawn.level = level->second;
                spawn.elite = CreatureRankExcludedFromSoloFarm(uint32_t(info->Classification));
                spawn.hostileAlly = faction->IsHostileTo(ally);
                spawn.hostileHorde = faction->IsHostileTo(horde);
                if (spawn.hostileAlly || spawn.hostileHorde)
                    facts = spawn;
            }
            known = byEntry.emplace(data.id, facts).first;
        }
        if (!known->second)
            continue;
        index.dangerCells[CellKey(data.mapId, data.spawnPoint.GetPositionX(), data.spawnPoint.GetPositionY(),
            kDangerCellYd)].push_back(*known->second);
        ++spawns;
    }
    TC_LOG_INFO("tortoisebots", "[W9] farm danger grid: {} hostile spawns in {} cells", spawns,
        uint32_t(index.dangerCells.size()));
}

// One farm spot of an item: a spot cell's order sources on one continent.
struct FarmSpot
{
    uint32_t mapId = 0;
    uint32_t zoneId = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f; // the cell's first source spawn: a point the bot can walk to
    float yield = 0.0f;                 // expected items per visit: the sum of the spawns' chances
    std::vector<SpotGuard> guardsAlly;  // hostile spawns around the spot, per player faction
    std::vector<SpotGuard> guardsHorde;
};

struct FarmSpots
{
    std::vector<FarmSpot> spots;
    std::unordered_map<uint64_t, size_t> byCell; // spot cell key -> spots index
};

using FarmSpotsPtr = std::shared_ptr<FarmSpots const>;

// The item's spots, built once from the source index and the danger grid.
FarmSpotsPtr SpotsFor(uint32_t itemId)
{
    static std::mutex mutex;
    static std::unordered_map<uint32_t, FarmSpotsPtr> cache;
    std::lock_guard<std::mutex> lock(mutex);
    if (auto const hit = cache.find(itemId); hit != cache.end())
        return hit->second;

    auto built = std::make_shared<FarmSpots>();
    FarmSourceIndex const& index = Index();
    if (auto const sources = index.byItem.find(itemId); sources != index.byItem.end())
    {
        uint8_t sourceFlags = 0;
        for (ai::GuildOrderEntrySource const& source : sources->second)
            sourceFlags |= source.flag;
        // A herb or ore spot is graded as the camp it sits in, not only the
        // pulls that reach the node (w15: a mithril node inside Azshara's
        // satyr camp read as safe because the camp stood just past the 120-yd
        // pull ring). A drop or skin spot is a hunt: its ring stays the pull
        // reach, or the creatures it is ordered to kill would count as guards.
        float const dangerYd = FarmSpotDangerRingYd(sourceFlags);
        std::unordered_set<int32_t> seen;
        for (ai::GuildOrderEntrySource const& source : sources->second)
        {
            if (!seen.insert(source.entry).second)
                continue;
            auto const zones = index.pointsByEntryZone.find(source.entry);
            if (zones == index.pointsByEntryZone.end())
                continue;
            float const chance = std::min(100.0f, std::max(0.0f, source.chance)) / 100.0f;
            for (auto const& [zoneId, points] : zones->second)
                for (FarmPoint const& point : points)
                {
                    uint64_t const key = CellKey(point.mapId, point.x, point.y, kFarmSpotCellYd);
                    auto [slot, fresh] = built->byCell.emplace(key, built->spots.size());
                    if (fresh)
                    {
                        FarmSpot spot;
                        spot.mapId = point.mapId;
                        spot.zoneId = zoneId;
                        spot.x = point.x;
                        spot.y = point.y;
                        spot.z = point.z;
                        built->spots.push_back(spot);
                    }
                    built->spots[slot->second].yield += chance;
                }
        }
        // The ground around each spot: the danger cells under the spot cell
        // and a ring around it - the pull reach for a hunt, the whole camp
        // for a node (FarmSpotDangerRingYd).
        for (FarmSpot& spot : built->spots)
        {
            float const left = std::floor(spot.x / kFarmSpotCellYd) * kFarmSpotCellYd - dangerYd;
            float const bottom = std::floor(spot.y / kFarmSpotCellYd) * kFarmSpotCellYd - dangerYd;
            for (float dx = 0.0f; dx < kFarmSpotCellYd + 2.0f * dangerYd; dx += kDangerCellYd)
                for (float dy = 0.0f; dy < kFarmSpotCellYd + 2.0f * dangerYd; dy += kDangerCellYd)
                {
                    auto const cell = index.dangerCells.find(
                        CellKey(spot.mapId, left + dx + 1.0f, bottom + dy + 1.0f, kDangerCellYd));
                    if (cell == index.dangerCells.end())
                        continue;
                    for (DangerSpawn const& d : cell->second)
                    {
                        if (d.hostileAlly)
                            spot.guardsAlly.push_back({ d.level, d.elite });
                        if (d.hostileHorde)
                            spot.guardsHorde.push_back({ d.level, d.elite });
                    }
                }
        }
    }
    FarmSpotsPtr const out = built;
    cache.emplace(itemId, out);
    return out;
}

bool SpotDangerousFor(FarmSpot const& spot, Team team, uint32_t botLevel)
{
    return FarmSpotDangerous(team == ALLIANCE ? spot.guardsAlly : spot.guardsHorde, botLevel);
}

// One safe spot a zone's plan-time route probe may test, best score first.
struct FarmRouteSpot
{
    uint32_t mapId = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float score = 0.0f;
};

// The three best safe spots are enough to answer "can the trip get into this
// zone": every spot in a zone shares its last road, and the travel pick walks
// down the same score order when its first point is refused.
constexpr size_t kFarmRouteProbeSpots = 3;

std::mutex& FarmRouteProbeMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<uint32_t, std::vector<TortoiseBots::GuildOrders::FarmRouteProbe>>& FarmRouteProbes()
{
    static std::unordered_map<uint32_t, std::vector<TortoiseBots::GuildOrders::FarmRouteProbe>> probes;
    return probes;
}

// The remembered plan-time verdict for this order and start cell, if fresh.
bool RememberedFarmRouteVerdict(Player* bot, uint32_t itemId, uint32_t zoneId, uint32_t nowMs,
    bool& reachable, float& routeYd, float& routeSeconds)
{
    using namespace TortoiseBots::GuildOrders;
    if (!bot || !nowMs)
        return false;
    int32_t const cellX = FarmRouteProbeCell(bot->GetPositionX());
    int32_t const cellY = FarmRouteProbeCell(bot->GetPositionY());
    uint32_t const mapId = bot->GetMapId();
    std::lock_guard<std::mutex> lock(FarmRouteProbeMutex());
    auto const it = FarmRouteProbes().find(bot->GetGUID().GetCounter());
    if (it == FarmRouteProbes().end())
        return false;
    for (FarmRouteProbe const& probe : it->second)
    {
        if (FarmRouteProbeMatches(probe, itemId, zoneId, mapId, cellX, cellY) &&
            FarmRouteProbeFresh(probe, nowMs))
        {
            reachable = probe.reachable;
            routeYd = probe.routeYd;
            routeSeconds = probe.routeSeconds;
            return true;
        }
    }
    return false;
}

void RememberFarmRouteVerdict(Player* bot, uint32_t itemId, uint32_t zoneId, uint32_t nowMs,
    float routeYd, float routeSeconds, bool reachable)
{
    using namespace TortoiseBots::GuildOrders;
    if (!bot || !nowMs)
        return;
    int32_t const cellX = FarmRouteProbeCell(bot->GetPositionX());
    int32_t const cellY = FarmRouteProbeCell(bot->GetPositionY());
    uint32_t const mapId = bot->GetMapId();
    std::lock_guard<std::mutex> lock(FarmRouteProbeMutex());
    auto& probes = FarmRouteProbes()[bot->GetGUID().GetCounter()];
    for (FarmRouteProbe& probe : probes)
    {
        if (FarmRouteProbeMatches(probe, itemId, zoneId, mapId, cellX, cellY))
        {
            probe.checkedAtMs = nowMs;
            probe.routeYd = routeYd;
            probe.routeSeconds = routeSeconds;
            probe.reachable = reachable;
            return;
        }
    }
    probes.push_back(FarmRouteProbe{ itemId, zoneId, mapId, cellX, cellY, nowMs, routeSeconds, routeYd, reachable });
    if (probes.size() <= 64)
        return;
    for (size_t i = 0; i < probes.size();)
    {
        if (FarmRouteProbeFresh(probes[i], nowMs))
            ++i;
        else
            probes.erase(probes.begin() + i);
    }
    if (probes.size() > 64)
        probes.erase(probes.begin());
}

} // namespace

namespace ai
{

// The boot-time farm source index: herb and ore node templates (chest nodes
// whose lock asks Herbalism or Mining), the item each loot row can yield, and
// the spawn points per zone on the two open continents. One pass over the
// templates and one over the game-object spawns; no database read per tick.
void BuildGuildOrderSourceIndex()
{
    std::lock_guard<std::mutex> lock(IndexMutex());
    FarmSourceIndex& index = Index();
    if (index.built)
        return;
    index.built = true;

    LootRows goLoot;
    LootRows refLoot;
    LoadLootRows("gameobject_loot_template", goLoot);
    LoadLootRows("reference_loot_template", refLoot);
    if (goLoot.empty())
        TC_LOG_ERROR("tortoisebots", "TortoiseBots: gameobject_loot_template is missing or empty: guild farm orders plan no herb or ore zone");

    std::vector<NodeEntry> nodes = LoadNodeEntries(goLoot, refLoot);
    if (nodes.empty())
        TC_LOG_INFO("tortoisebots", "[W9] farm zones: no herb or ore node has loot");

    std::unordered_set<uint32_t> wanted;
    for (NodeEntry const& node : nodes)
    {
        wanted.insert(node.entry);

        int32_t const entry = -int32_t(node.entry);
        for (auto const& [itemId, chance] : node.items)
        {
            if (!DropChanceFarmable(chance, false))
                continue;
            ai::GuildOrderEntrySource source;
            source.entry = entry;
            source.flag = node.skillId == TortoiseBots::prof::SkillHerbalism ? uint8_t(SourceHerb) : uint8_t(SourceOre);
            source.chance = chance;
            source.skillId = node.skillId;
            source.reqSkill = node.reqSkill;

            std::vector<ai::GuildOrderEntrySource>& list = index.byItem[itemId];
            auto const known = std::find_if(list.begin(), list.end(),
                [&](ai::GuildOrderEntrySource const& row)
                {
                    return row.entry == source.entry && row.flag == source.flag;
                });
            if (known == list.end())
                list.push_back(source);
            else
                known->chance = std::max(known->chance, source.chance);
        }
    }

    // A skin item is a farm source through the creatures whose corpse yields
    // it: the same index the loot gate reads, so both always name the same
    // mobs. Creatures carry their own level, unlike nodes.
    tbhost::guild_order_skin::LoadSkinSources();
    std::unordered_set<uint32_t> skinEntries;
    for (auto const& [itemId, sources] : tbhost::guild_order_skin::SkinSourcesSnapshot())
    {
        for (tbhost::guild_order_skin::SkinSource const& skin : sources)
        {
            if (!DropChanceFarmable(skin.chance, false))
                continue;
            ai::GuildOrderEntrySource source;
            source.entry = int32_t(skin.entry);
            source.flag = uint8_t(SourceSkin);
            source.chance = skin.chance;
            source.level = skin.level;
            source.skillId = TortoiseBots::prof::SkillSkinning;
            source.reqSkill = skin.reqSkill;

            std::vector<ai::GuildOrderEntrySource>& list = index.byItem[itemId];
            auto const known = std::find_if(list.begin(), list.end(),
                [&](ai::GuildOrderEntrySource const& row)
                {
                    return row.entry == source.entry && row.flag == source.flag;
                });
            if (known == list.end())
                list.push_back(source);
            else
                known->chance = std::max(known->chance, source.chance);
            skinEntries.insert(skin.entry);
        }
    }

    // A trade good is a farm source through the creatures that drop it. No
    // profession is involved; the creature's level carries the kill gate.
    tbhost::guild_order_drop::LoadDropSources();
    std::unordered_set<uint32_t> dropEntries;
    for (auto const& [itemId, sources] : tbhost::guild_order_drop::DropSourcesSnapshot())
    {
        for (tbhost::guild_order_drop::DropSource const& drop : sources)
        {
            ai::GuildOrderEntrySource source;
            source.entry = int32_t(drop.entry);
            source.flag = uint8_t(SourceDrop);
            source.chance = drop.chance;
            source.level = drop.level;
            if (CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(drop.entry))
                source.rank = uint32_t(info->Classification);

            std::vector<ai::GuildOrderEntrySource>& list = index.byItem[itemId];
            auto const known = std::find_if(list.begin(), list.end(),
                [&](ai::GuildOrderEntrySource const& row)
                {
                    return row.entry == source.entry && row.flag == source.flag;
                });
            if (known == list.end())
                list.push_back(source);
            else
                known->chance = std::max(known->chance, source.chance);
            dropEntries.insert(drop.entry);
        }
    }
    index.eliteItems = tbhost::guild_order_drop::EliteDropItemsSnapshot();
    for (uint32_t itemId : tbhost::guild_order_skin::EliteSkinItemsSnapshot())
        index.eliteItems.insert(itemId);
    std::unordered_set<uint32_t> const preyEntries = [&]()
    {
        std::unordered_set<uint32_t> all = skinEntries;
        all.insert(dropEntries.begin(), dropEntries.end());
        return all;
    }();

    // The area table rows are read per spawn; the two continents' terrain is
    // held for the pass so each area flag is a grid read (the same shape the
    // travel destination index uses).
    std::vector<std::shared_ptr<TerrainInfo>> terrain;
    for (uint32_t mapId : { 0u, 1u })
        if (std::shared_ptr<TerrainInfo> continent = TerrainMgr::Instance().LoadTerrain(mapId))
            terrain.push_back(continent);

    std::unordered_map<uint32_t, int32_t> zoneLevels;
    std::unordered_set<uint32_t> const instanceAreas = InstanceAreaIds();
    uint32_t points = 0;

    auto noteSpawn = [&](int32_t entry, AsyncGuidPosition& point, AreaTableEntry const* area, uint64_t spawnId) -> bool
    {
        // ForeverCore's WorldPosition carries an AreaTable id (TerrainInfo::GetAreaId),
        // not the classic area *bit* a stored fish row uses.
        if (!area || AreaIsInstance(area))
            return false;
        uint32_t const rawAreaId = AreaIdWL4(area);
        bool const bridgeZone = sPlayerbotAIConfig.IsWalkBridgeZone(rawAreaId) ||
            (area->ParentAreaID && sPlayerbotAIConfig.IsWalkBridgeZone(area->ParentAreaID));
        uint32_t const zoneId = TortoiseBots::GuildOrders::NormalizeFarmZoneId(rawAreaId,
            area->ParentAreaID, bridgeZone);
        if (!zoneId || instanceAreas.count(zoneId) || !FarmZoneMapSoloWalkable(point.WorldPosition::GetMapId()))
            return false;
        // One shared list: an order never plans a source in an excluded zone,
        // and the same list keeps the delivery destination chooser out.
        if (sPlayerbotAIConfig.IsExcludedZone(zoneId) || sPlayerbotAIConfig.IsExcludedZone(area->ID))
            return false;

        auto& slices = index.zonesByEntry[entry];
        auto slice = std::find_if(slices.begin(), slices.end(),
            [zoneId](ai::GuildOrderZoneSlice const& row) { return row.zoneId == zoneId; });
        if (slice == slices.end())
        {
            ai::GuildOrderZoneSlice row;
            row.zoneId = zoneId;
            row.mapId = point.WorldPosition::GetMapId();
            row.x = point.getX();
            row.y = point.getY();
            row.z = point.getZ();
            // The spawn's area is often a sub-area that carries no team; it
            // inherits its zone's, exactly as WorldPosition::isEnemyHomeZoneFor
            // reads it. Without the fallback a Horde zone's sub-area planned
            // as contested and an Alliance bot was sent there.
            uint32_t const team = AreaTeamInheritedWL4(area);
            if (team & AREATEAM_ALLY)
                row.team |= 1 << 0;
            if (team & AREATEAM_HORDE)
                row.team |= 1 << 1;
            slices.push_back(row);
            slice = slices.end() - 1;

            auto const knownLevel = zoneLevels.find(zoneId);
            if (knownLevel != zoneLevels.end())
            {
                slice->zoneLevel = knownLevel->second;
            }
            else
            {
                int32_t level = 0;
                // The zone row first, the spawn's sub-area second: the travel
                // route is gated on the area level of the zones it crosses, so
                // a sub-area that reports a lower level than its parent let the
                // planner call a zone safe that the walk then refused (and the
                // order moved zone after zone at its edge).
                if (!sTravelMgr.TryGetValidatedAreaLevel(zoneId, level) || level <= 0)
                    if (!sTravelMgr.TryGetValidatedAreaLevel(uint32_t(point.GetAreaFlag()), level))
                        level = 0;
                slice->zoneLevel = level;
                zoneLevels[zoneId] = level;
            }
        }
        ++slice->spawns;

        FarmPoint farmPoint;
        farmPoint.mapId = point.WorldPosition::GetMapId();
        farmPoint.x = point.getX();
        farmPoint.y = point.getY();
        farmPoint.z = point.getZ();
        farmPoint.spawnId = spawnId;
        index.pointsByEntryZone[entry][zoneId].push_back(farmPoint);
        ++points;
        return true;
    };

    for (auto const& [spawnId, data] : sObjectMgr->GetAllGameObjectData())
    {
        if (data.mapId > 1 || !wanted.count(data.id))
            continue;

        AsyncGuidPosition point(GuidPosition(
            ObjectGuid::Create<HighGuid::GameObject>(data.mapId, data.id, spawnId),
            WorldPosition(data.mapId, data.spawnPoint.GetPositionX(), data.spawnPoint.GetPositionY(),
                data.spawnPoint.GetPositionZ(), data.spawnPoint.GetOrientation())));
        if (!point.isValid() || point.IsEventUnspawned())
            continue;
        point.FetchArea();

        uint32_t const areaId = uint32_t(point.GetAreaFlag());
        noteSpawn(-int32_t(data.id), point, areaId ? sAreaTableStore.LookupEntry(areaId) : nullptr, spawnId);
    }

    // Creature spawns for the skin and drop sources: one zone slice per
    // creature entry and the points the leg can walk to.
    uint32_t skinPoints = 0;
    uint32_t dropPoints = 0;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        if (data.mapId > 1 || !preyEntries.count(data.id))
            continue;

        AsyncGuidPosition point(GuidPosition(
            ObjectGuid::Create<HighGuid::Creature>(data.mapId, data.id, spawnId),
            WorldPosition(data.mapId, data.spawnPoint.GetPositionX(), data.spawnPoint.GetPositionY(),
                data.spawnPoint.GetPositionZ(), data.spawnPoint.GetOrientation())));
        if (!point.isValid() || point.IsEventUnspawned())
            continue;
        point.FetchArea();

        uint32_t const areaId = uint32_t(point.GetAreaFlag());
        if (!noteSpawn(int32_t(data.id), point, areaId ? sAreaTableStore.LookupEntry(areaId) : nullptr, 0))
            continue;
        // A creature can be both a skin and a drop source; the point is one
        // walk either way.
        if (skinEntries.count(data.id))
            ++skinPoints;
        else
            ++dropPoints;
    }

    IndexDangerSpawns(index);

    uint32_t zones = 0;
    for (auto const& [entry, slices] : index.zonesByEntry)
        zones += uint32_t(slices.size());
    TC_LOG_INFO("tortoisebots", "[W9] farm zones: {} items, {} node entries, {} prey entries ({} drop), {} zone slices, {} spawn points ({} skin, {} drop)",
        uint32_t(index.byItem.size()), uint32_t(nodes.size()), uint32_t(preyEntries.size()),
        uint32_t(dropEntries.size()), zones, points, skinPoints, dropPoints);
}

bool GuildOrderSourcesReady()
{
    return Index().built && !Index().byItem.empty();
}

// The engine's travel pick asks the same index the farm leg plans from. It
// used to hit a slice stand-in that answered "no sources", so every order
// destination search found nothing usable in the planned zone, counted a
// failed search, and rotated the plan within three picks.
std::vector<GuildOrderEntrySource> GuildOrderSourcesFor(uint32_t itemId)
{
    FarmSourceIndex const& index = Index();
    auto const found = index.byItem.find(itemId);
    return found == index.byItem.end() ? std::vector<GuildOrderEntrySource>() : found->second;
}

std::vector<GuildOrderZoneSlice> GuildOrderZonesFor(int32_t entry)
{
    FarmSourceIndex const& index = Index();
    auto const found = index.zonesByEntry.find(entry);
    return found == index.zonesByEntry.end() ? std::vector<GuildOrderZoneSlice>() : found->second;
}

// Can the order leg get into this zone now? Runs the same gate the travel
// pick runs on SetTarget: the travel graph's route, or, when that route is
// refused, a taxi the order trip may board. Probed on the zone's best safe
// spots, in the order the farm leg would walk them; remembered per order and
// start cell so replans do not re-run A* and the terrain checks.
bool FarmZoneRouteReachable(Player* bot, uint32_t itemId, uint32_t zoneId,
    std::vector<FarmRouteSpot> const& spots, uint32_t nowMs, float& routeYd, float& routeSeconds)
{
    routeYd = -1.0f;
    routeSeconds = -1.0f;
    bool reachable = false;
    if (!bot || !bot->IsAlive())
        return false;
    if (RememberedFarmRouteVerdict(bot, itemId, zoneId, nowMs, reachable, routeYd, routeSeconds))
        return reachable;
    for (FarmRouteSpot const& spot : spots)
    {
        ai::WorldPosition point(spot.mapId, spot.x, spot.y, spot.z);
        float length = -1.0f;
        float seconds = -1.0f;
        std::string blocker;
        if (ai::SharedOrderRouteLength(bot, &point, length, blocker, &seconds))
        {
            routeYd = length;
            routeSeconds = seconds;
            reachable = true;
            break;
        }
        uint32_t fromNode = 0, toNode = 0;
        if (ai::EvaluateFlightPlan(bot, point, true, true, fromNode, toNode, &length, &seconds))
        {
            routeYd = length;
            routeSeconds = seconds;
            reachable = true;
            break;
        }
    }
    RememberFarmRouteVerdict(bot, itemId, zoneId, nowMs, routeYd, routeSeconds, reachable);
    return reachable;
}

TortoiseBots::GuildOrders::SourcePlan PlanGuildOrderSources(Player* bot, uint32_t itemId,
    TortoiseBots::GuildOrders::OrderType type, bool rankByTravelRoute)
{
    using namespace TortoiseBots::GuildOrders;
    SourcePlan plan;
    if (!bot || !itemId)
    {
        plan.verdict = OrderReason::NoSource;
        return plan;
    }
    if (type != OrderType::Farm)
    {
        plan.verdict = OrderReason::NoSource;
        return plan;
    }

    FarmSourceIndex const& index = Index();
    if (!index.built)
    {
        plan.verdict = OrderReason::NoSource;
        return plan;
    }
    auto const found = index.byItem.find(itemId);
    if (found == index.byItem.end())
    {
        // Every source is an elite, rare-elite or boss creature the planner
        // will not send a solo bot at: say that instead of "no source".
        plan.verdict = index.eliteItems.count(itemId) ? OrderReason::Elite : OrderReason::NoSource;
        return plan;
    }

    struct ZoneAccum
    {
        uint32_t spawns = 0;
        float chance = 0.0f;
        float nearest = 0.0f;
        bool hasNearest = false;
        uint8_t sources = 0;
        uint32_t level = 0;
        // The zone's own ground level, from the spawn areas: a creature the
        // bot may kill can stand in a zone far above it (a level 1 rabbit in
        // the Plaguelands), so the source's level never grades the ground.
        uint32_t groundLevel = 0;
        uint32_t sampleMapId = 0;
        float sampleX = 0.0f, sampleY = 0.0f, sampleZ = 0.0f;
        bool hasSample = false;
    };

    uint32_t const botLevel = bot->GetLevel();
    Team const team = bot->GetTeam();
    WorldPosition const botPos(bot);
    bool const lowGatherLevel = botLevel < kGatherTripMinLevel;
    // The flight master a far trip would take off from, read once per plan.
    uint32_t const botTaxiNode = sObjectMgr->GetNearestTaxiNode(botPos.getX(), botPos.getY(),
        botPos.getZ(), botPos.GetMapId(), team);

    bool sawAny = false;
    bool sawFarmSource = false;
    bool sawDropSource = false;
    bool sawInRange = false;
    bool unskilledRangeFail = false;
    bool skinToolChecked = false;
    bool hasSkinTool = false;
    uint8_t skillFail = 0;
    uint8_t usableSources = 0;
    uint32_t usableMinLevel = 0;
    uint32_t usableSkillId = 0;
    uint32_t usableSkillValue = 0;
    uint8_t fallbackSources = 0;
    uint32_t fallbackMinLevel = 0;
    uint32_t fallbackSkillId = 0;
    uint32_t fallbackSkillValue = 0;
    std::unordered_map<uint32_t, ZoneAccum> zones;

    for (GuildOrderEntrySource const& source : found->second)
    {
        if (source.flag != SourceHerb && source.flag != SourceOre && source.flag != SourceSkin &&
            source.flag != SourceDrop)
            continue;
        bool const skin = source.flag == SourceSkin;
        bool const drop = source.flag == SourceDrop;
        // A creature the bot cannot attack is no farm source: the grind
        // target would refuse it and the leg would park on its zone. A
        // neutral beast (boar, sheep) is attackable when the order chose it.
        if ((skin || drop) && !ai::GuildOrderPreyAttackableByBot(bot, source.entry))
            continue;
        sawAny = true;
        sawFarmSource = true;
        sawDropSource = sawDropSource || drop;

        auto const entryZones = index.zonesByEntry.find(source.entry);
        if (entryZones == index.zonesByEntry.end())
            continue;

        for (GuildOrderZoneSlice const& slice : entryZones->second)
        {
            if (!FarmZoneMapSoloWalkable(slice.mapId))
                continue;
            bool const enemyHome = team == ALLIANCE ? (slice.team & (1 << 1)) != 0
                                                    : (slice.team & (1 << 0)) != 0;
            if (enemyHome)
                continue;
            if (slice.spawns == 0)
                continue;
            // A creature carries its own level; a node is graded by its zone.
            uint32_t const sourceLevel = (skin || drop)
                ? source.level
                : (slice.zoneLevel > 0 ? uint32_t(slice.zoneLevel) : 0);
            if (!sourceLevel)
                continue;

            fallbackSources |= source.flag;
            if (!fallbackMinLevel || sourceLevel < fallbackMinLevel)
                fallbackMinLevel = sourceLevel;
            if (source.skillId != SKILL_NONE &&
                (fallbackSkillId == 0 || source.reqSkill < fallbackSkillValue))
            {
                fallbackSkillId = source.skillId;
                fallbackSkillValue = source.reqSkill;
            }

            // A drop source is a kill, not a gather: its level gate is the
            // bot's own kill window, and the gather-trip floor does not apply.
            bool const levelFits = drop ? DropSourceLevelFits(sourceLevel, botLevel)
                                        : SourceLevelFits(sourceLevel, botLevel);
            if (!levelFits)
            {
                if (source.skillId == SKILL_NONE && !drop)
                    unskilledRangeFail = true;
                continue;
            }
            sawInRange = true;
            if (lowGatherLevel && !drop)
                continue;
            if (source.skillId != SKILL_NONE)
            {
                if (!bot->HasSkill(source.skillId))
                {
                    skillFail = 2;
                    continue;
                }
                if (bot->GetSkillValue(source.skillId) < source.reqSkill)
                {
                    skillFail = std::max<uint8_t>(skillFail, 1);
                    continue;
                }
            }
            // The corpse cannot be skinned without a knife: refuse the plan
            // rather than send the bot to a kill it cannot finish. A missing
            // knife reads as no source; the skill itself is fine.
            if (skin)
            {
                if (!skinToolChecked)
                {
                    hasSkinTool = TortoiseBots::HasAnyTool(
                        [bot](uint32_t id) { return bot->HasItemCount(id, 1); }, TortoiseBots::kSkinningKnifeIds);
                    skinToolChecked = true;
                }
                if (!hasSkinTool)
                    continue;
            }

            usableSources |= source.flag;
            if (!usableMinLevel || sourceLevel < usableMinLevel)
                usableMinLevel = sourceLevel;
            if (source.skillId != SKILL_NONE &&
                (usableSkillId == 0 || source.reqSkill > usableSkillValue))
            {
                usableSkillId = source.skillId;
                usableSkillValue = source.reqSkill;
            }

            // The farm leg walks the bot's own continent. A zone on another
            // map can never be farmed by it, so the plan does not offer one:
            // an order accepted for it would sit until its clock ran out.
            // Reached after the level and skill checks so the refusal reason
            // still names a source the bot could use elsewhere.
            if (slice.mapId != botPos.GetMapId())
                continue;

            ZoneAccum& accum = zones[slice.zoneId];
            accum.spawns += slice.spawns;
            accum.chance = std::max(accum.chance, source.chance);
            accum.sources |= source.flag;
            accum.level = std::max<uint32_t>(accum.level, sourceLevel);
            if (slice.zoneLevel > 0)
                accum.groundLevel = std::max<uint32_t>(accum.groundLevel, uint32_t(slice.zoneLevel));
            // The slice is on the bot's map (another map was skipped above),
            // so it is a candidate for the nearest spawn the leg walks to.
            float const dx = slice.x - botPos.getX();
            float const dy = slice.y - botPos.getY();
            float const dz = slice.z - botPos.getZ();
            float const distance = dx * dx + dy * dy + dz * dz;
            if (!accum.hasNearest || distance < accum.nearest)
            {
                accum.nearest = distance;
                accum.hasNearest = true;
                accum.sampleMapId = slice.mapId;
                accum.sampleX = slice.x;
                accum.sampleY = slice.y;
                accum.sampleZ = slice.z;
                accum.hasSample = true;
            }
        }
    }

    if (zones.empty())
    {
        plan.sources = fallbackSources;
        plan.minLevel = fallbackMinLevel;
        plan.skillId = fallbackSkillId;
        plan.skillValue = fallbackSkillValue;
        plan.verdict = OrderVerdict(lowGatherLevel && sawFarmSource && !sawDropSource, skillFail, sawInRange, sawAny,
            unskilledRangeFail);
        return plan;
    }

    plan.sources = usableSources;
    plan.minLevel = usableMinLevel;
    plan.skillId = usableSkillId;
    plan.skillValue = usableSkillValue;
    plan.verdict = OrderReason::None;

    // Each zone's best spot on the bot's map that the bot can farm safely:
    // expected items per minute, the walk there included.
    std::unordered_map<uint32_t, float> bestSpot;
    std::unordered_map<uint32_t, std::vector<FarmRouteSpot>> routeSpots;
    std::unordered_set<uint32_t> spotZones;
    std::unordered_set<uint32_t> safeSpotZones;
    if (FarmSpotsPtr const spots = SpotsFor(itemId))
        for (FarmSpot const& spot : spots->spots)
        {
            if (!zones.count(spot.zoneId))
                continue;
            spotZones.insert(spot.zoneId);
            if (SpotDangerousFor(spot, team, botLevel) ||
                InGuardedHostileTown(bot, spot.mapId, spot.x, spot.y, spot.z))
                continue;
            safeSpotZones.insert(spot.zoneId);
            if (spot.mapId != botPos.GetMapId())
                continue;
            float const distance = std::sqrt(botPos.sqDistance2d(ai::WorldPosition(spot.mapId, spot.x, spot.y, spot.z)));
            float const score = FarmSpotScore(spot.yield, distance);
            float& best = bestSpot[spot.zoneId];
            best = std::max(best, score);
            if (rankByTravelRoute)
                routeSpots[spot.zoneId].push_back({ spot.mapId, spot.x, spot.y, spot.z, score });
        }
    // The travel pick walks a zone's safe spots in score order; the plan-time
    // route probe tests the same first few before dropping the zone.
    if (rankByTravelRoute)
        for (auto& [zoneId, spots] : routeSpots)
        {
            std::sort(spots.begin(), spots.end(), [](FarmRouteSpot const& a, FarmRouteSpot const& b)
            {
                return a.score > b.score;
            });
            if (spots.size() > kFarmRouteProbeSpots)
                spots.resize(kFarmRouteProbeSpots);
        }

    // A farm order the bot cannot survive is refused, not started: every spot
    // of every planned zone has creatures too strong or elite for this bot (a
    // level 20 bot told to farm an item that only drops around level 50 mobs).
    if (type == OrderType::Farm && !spotZones.empty() && safeSpotZones.empty())
    {
        plan.sources = usableSources;
        plan.minLevel = usableMinLevel;
        plan.verdict = OrderReason::Dangerous;
        return plan;
    }

    for (auto const& [zoneId, accum] : zones)
    {
        FarmZone zone;
        zone.zoneId = zoneId;
        zone.chance = uint8_t(std::min(100.0f, std::floor(accum.chance)));
        zone.score = ZoneScore(accum.spawns, accum.chance);
        zone.onBotMap = accum.hasNearest;
        zone.distanceSq = accum.hasNearest ? accum.nearest : -1.0f;
        zone.sources = accum.sources;
        // The ground the bot has to survive is the zone's own: the source
        // level only names the creature farmed there, not the mobs beside it
        // (a level 1 critter stands in the Plaguelands too). With the ground
        // unknown, the zone is not safe: the source level is evidence about
        // the item, not about the walk in (Hyjal's 616 read the item level and
        // sent a low bot into the zone's elites).
        FarmGroundVerdict const ground = FarmGroundSafety(int32_t(accum.groundLevel), botLevel);
        zone.zoneLevel = ground.level;
        zone.safe = ground.safe;
        if (auto const spot = bestSpot.find(zoneId); spot != bestSpot.end())
            zone.spotScore = spot->second;
        // Every spot of the zone on the bot's map is dangerous for it: the
        // zone level may read fine, the ground does not.
        else if (spotZones.count(zoneId) && !safeSpotZones.count(zoneId))
            zone.safe = false;
        // Herb and ore zones rank on the nodes that are up now, counted once
        // here from the map's pools and respawns. Skin and drop zones carry no
        // node rows and keep the unknown (-1).
        if ((accum.sources & (SourceHerb | SourceOre)) != 0)
            zone.liveNodes = CountLiveZoneNodes(index, itemId, zoneId, botPos.GetMapId(), bot->GetMap());
        // The travel pick fills both from its plan-time probe below, so it
        // pays one route computation per zone. The other callers price the
        // graph here and keep the taxi gate as the no-graph fallback.
        if (accum.hasSample && !rankByTravelRoute)
        {
            bool graphRoute = false;
            zone.travelSeconds = FarmZoneTravelSeconds(bot, accum.sampleMapId, accum.sampleX,
                accum.sampleY, accum.sampleZ, accum.nearest, graphRoute);
            zone.reachable = graphRoute || FarmZoneTravelPossible(bot, accum.sampleMapId,
                accum.sampleX, accum.sampleY, accum.sampleZ, accum.nearest, botTaxiNode);
        }
        else
            zone.reachable = false;
        plan.zones.push_back(zone);
    }

    // Only zones the bot can survive are offered: a death move may land on
    // any listed zone, and a zone above the bot's level is a corpse run, not
    // a farm. An item with no safe zone is refused rather than planned.
    size_t kept = 0;
    for (FarmZone const& zone : plan.zones)
        if (zone.safe)
            plan.zones[kept++] = zone;
    plan.zones.resize(kept);
    if (plan.zones.empty())
    {
        plan.verdict = OrderReason::Dangerous;
        return plan;
    }

    uint32_t const nowMs = GameTime::GetGameTimeMS();
    std::vector<uint8_t> unreachable;
    unreachable.reserve(plan.zones.size());
    for (FarmZone const& zone : plan.zones)
        unreachable.push_back(FarmZoneSkipped(FarmZoneFailures(bot->GetGUID().GetCounter(), zone.zoneId), nowMs) ? 1 : 0);
    DropUnreachableFarmZones(plan.zones, unreachable);

    // The travel pick only offers a zone the leg can actually enter now: the
    // travel graph's route, or a taxi an order trip can board. Without this
    // the plan kept offering route-blocked zones, SetTarget refused every
    // point three times, and the leg rotated to the next blocked zone.
    if (rankByTravelRoute && !plan.zones.empty())
    {
        std::vector<FarmRouteSpot> const noSpots;
        for (FarmZone& zone : plan.zones)
        {
            auto const found = routeSpots.find(zone.zoneId);
            float routeYd = -1.0f;
            float routeSeconds = -1.0f;
            zone.reachable = FarmZoneRouteReachable(bot, itemId, zone.zoneId,
                found == routeSpots.end() ? noSpots : found->second, nowMs, routeYd, routeSeconds);
            zone.routeYd = routeYd;
            zone.travelSeconds = routeSeconds;
        }
        unreachable.clear();
        for (FarmZone const& zone : plan.zones)
            unreachable.push_back(zone.reachable ? 0 : 1);
        DropUnreachableFarmZones(plan.zones, unreachable);
    }

    std::sort(plan.zones.begin(), plan.zones.end(), FarmZoneBefore);
    plan.bestChance = plan.zones.empty() ? 0.0f : zones[plan.zones.front().zoneId].chance;
    return plan;
}

bool GuildOrderPreyAttackableByBot(Player* bot, int32_t entry)
{
    using namespace TortoiseBots::GuildOrders;
    if (!bot || entry <= 0)
        return false;
    CreatureTemplate const* prey = sObjectMgr->GetCreatureTemplate(uint32_t(entry));
    if (!prey)
        return false;
    FactionTemplateEntry const* botFaction = bot->GetFactionTemplateEntry();
    FactionTemplateEntry const* preyFaction = sFactionTemplateStore.LookupEntry(prey->faction);
    if (!botFaction || !preyFaction)
        return false;

    auto masks = [](FactionTemplateEntry const* faction)
    {
        FactionTemplateMasks out;
        out.faction = faction->Faction;
        out.ourMask = faction->FactionGroup;
        out.hostileMask = faction->EnemyGroup;
        out.friendMask = faction->FriendGroup;
        for (uint32_t i = 0; i < 4; ++i)
        {
            out.enemyFaction[i] = faction->Enemies[i];
            out.friendFaction[i] = faction->Friend[i];
        }
        return out;
    };
    return FactionTemplatesAttackable(masks(botFaction), masks(preyFaction));
}

} // namespace ai

namespace tbhost
{
namespace guild_order_farm
{

namespace
{

// The bot is within this many yards of a spot before the leg calls the spot
// searched: the 150-yard node scan then covers the whole farm point.
constexpr float kArriveYd = 30.0f;
// Standing at a spot with no node in sight this long marks the spot empty;
// three empty spots in a row move the order to the next planned zone. A skin
// spot has no node to look for: it is checked for a living source instead.
constexpr uint32_t kSpotDwellMs = 15 * 1000;
// Travel-target drops of one farm point before the leg retires it. The travel
// layer spends its whole failed-move budget (six failed moves) before it
// drops a target, so three drops are far past a transient miss and mean this
// point cannot be walked to from here.
constexpr uint32_t kFarmPointDropsBeforeRetire = 3;
// The skin spot's creatures are fought from this reach; the grind target's
// own scan is shorter, so a spot with none of them left is given up.
constexpr float kSkinSpotScanYd = 60.0f;
// A drop spot is hunted through the same wide reach the order's hunt target
// uses (kOrderDropHuntYd), so the dwell does not give up a spot whose prey
// stands outside the free grind's 60 yd candidate scan.
using TortoiseBots::GuildOrders::kOrderDropHuntYd;

// A travel destination for one farm spot: the same point every tick, and the
// trip is over when the bot stands beside it. The engine's travel layer walks
// it (mount, path) and its arrival handling reads these answers.
class FarmZoneDestination final : public ai::TravelDestination
{
public:
    FarmZoneDestination(uint32_t zoneId, ai::WorldPosition const& point, bool skin, bool drop)
        : zoneId(zoneId), point(point), skin(skin), drop(drop) {}

    std::string GetTitle() const override
    {
        return skin ? "guild order skin zone" : (drop ? "guild order drop zone" : "guild order farm zone");
    }
    std::string GetShortName() const override
    {
        return skin ? "skin zone" : (drop ? "drop zone" : "farm zone");
    }
    int32_t GetEntry() const override { return int32_t(zoneId); }
    ai::TravelDestinationPurpose GetPurpose() const override
    {
        if (skin)
            return ai::TravelDestinationPurpose::GatherSkinning;
        return drop ? ai::TravelDestinationPurpose::Grind : ai::TravelDestinationPurpose::GatherHerbalism;
    }

    bool IsIn(ai::WorldPosition const& pos, float radius = 0.0f) const override
    {
        if (pos.GetMapId() != point.WorldPosition::GetMapId())
            return false;
        float const reach = radius > 0.0f ? radius : kArriveYd;
        return point.sqDistance2d(pos) <= reach * reach;
    }
    bool IsPossible(ai::PlayerTravelInfo const&) const override { return true; }
    bool IsActive(Player* bot, ai::PlayerTravelInfo const&) const override
    {
        // A skin or drop spot stays active in combat: the fight is the work.
        // The node spot goes inactive so its gather leg keeps precedence.
        return bot && bot->IsAlive() && (skin || drop || !bot->IsInCombat());
    }

    ai::WorldPosition& Point() { return point; }
    ai::WorldPosition const& Point() const { return point; }

private:
    uint32_t zoneId = 0;
    ai::WorldPosition point;
    bool skin = false;
    bool drop = false;
};

// A living creature within the spot's reach whose corpse the order can skin:
// the spot still has work, so the leg waits for the kill instead of moving on.
bool LivingSkinSourceNear(Player* bot)
{
    if (!bot || !bot->FindMap())
        return false;
    std::list<Creature*> creatures;
    Trinity::AnyUnitInObjectRangeCheck check(bot, kSkinSpotScanYd);
    Trinity::CreatureListSearcher<Trinity::AnyUnitInObjectRangeCheck> searcher(bot, creatures, check);
    Cell::VisitAllObjects(bot, searcher, kSkinSpotScanYd);
    for (Creature* creature : creatures)
        if (creature && (creature->IsAlive() || creature->HasUnitFlag(UNIT_FLAG_SKINNABLE)) &&
            ai::GuildOrderSkinMobFor(bot, creature->GetEntry()))
            return true;
    return false;
}

// A living creature within the drop spot's reach that drops the order item:
// the spot still has work, so the leg waits for the kill instead of moving on.
bool LivingDropSourceNear(Player* bot)
{
    if (!bot || !bot->FindMap())
        return false;
    std::list<Creature*> creatures;
    Trinity::AnyUnitInObjectRangeCheck check(bot, kOrderDropHuntYd);
    Trinity::CreatureListSearcher<Trinity::AnyUnitInObjectRangeCheck> searcher(bot, creatures, check);
    Cell::VisitAllObjects(bot, searcher, kOrderDropHuntYd);
    for (Creature* creature : creatures)
        if (creature && creature->IsAlive() && ai::GuildOrderDropMobFor(bot, creature->GetEntry()) &&
            bot->IsValidAttackTarget(creature))
            return true;
    return false;
}

struct Trip
{
    uint32_t itemId = 0;
    uint32_t zoneId = 0;
    bool skin = false;
    bool drop = false;
    std::vector<FarmPoint> points;
    std::unordered_set<size_t> tried;
    size_t pointIndex = size_t(-1);
    uint32_t pointSinceMs = 0;
    // The bags gained the order item in the current zone: drops and skins
    // too. The outer tick persists the same fact on the row; this trip-local
    // copy feeds the rules in the tick that saw the gain.
    bool gainedInZone = false;
    // Worked time in the zone, started only once the bot stands in it: the
    // walk there is not an hour of farming.
    uint32_t zoneSinceMs = 0;
    uint32_t lastCount = 0;
    // The kit had no travel strategy, so this trip lends the bot "travel once";
    // clearing the trip takes it back. A lifted follow row is remembered for
    // the order's whole run, not the trip (see LiftedFollow).
    bool lentTravelOnce = false;
    // Planless time (no zone the bot can use right now), for the grace that
    // keeps a login tick off the need list. 0 = a zone is available.
    uint32_t noPlanSinceMs = 0;
    // Failed local node searches for the item: after one, the leg travels
    // instead of retrying a node it cannot work.
    uint32_t gatherMissItemId = 0;
    uint32_t gatherMisses = 0;
    uint32_t gatherMissMs = 0;
    // Set while the travel target points at `destination`. The travel layer
    // drops a target after its failed-move budget runs out; a drop of ours is
    // a point this trip cannot walk to from here. A few drops retire the
    // point like an empty search instead of re-arming the same wall forever.
    bool armed = false;
    uint32_t pointDrops = 0;
    // Travel-layer wall clock: where the bot stood when the current travel leg
    // last made progress and since when it has not. A travel target that stays
    // armed while the bot stands still (the arrival radius, a mesh hole, a
    // flight master the engine never boards) is dropped and re-armed instead
    // of being retried forever; a few stalls move the zone.
    float lastMoveX = 0.0f;
    float lastMoveY = 0.0f;
    uint32_t lastMoveMs = 0;
    uint32_t travelStalls = 0;
    // The current point is a staged flight master: a standstill there means
    // the taxi never boards, and a second two-minute wait proves nothing new.
    bool flightPlanned = false;
    bool stallFlightTried = false;
    // Order-margin refusals on this zone's points. The first retires the point
    // and forces a flight; a refusal after that is a zone with no way in.
    uint32_t routeRefusals = 0;
    // The next SetTarget must plan a flight even where the walk is safe: the
    // leg was stalled on foot, or the zone it leaves killed the bot.
    bool forceFlight = false;
    // The ms clock when this trip started a hearth to escape a zone with no
    // reachable flight master. While the settle window holds, the leg leaves
    // the bot to the cast and the teleport instead of re-arming the walk.
    uint32_t hearthEscapeMs = 0;
    std::unique_ptr<FarmZoneDestination> destination;
};

std::mutex& TripMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<uint32_t, std::unique_ptr<Trip>>& Trips()
{
    static std::unordered_map<uint32_t, std::unique_ptr<Trip>> trips;
    return trips;
}

// The bag count NoteFarmBagGain saw last for one bot, and which order zone it
// belonged to. A different item or zone seeds a fresh line instead of
// comparing against the old order's bags.
struct GainBaseline
{
    uint32_t itemId = 0;
    uint32_t zoneId = 0;
    uint32_t count = 0;
};

std::unordered_map<uint32_t, GainBaseline>& GainBaselines()
{
    static std::unordered_map<uint32_t, GainBaseline> baselines;
    return baselines;
}

// Bots whose follow row this leg lifted for an order trip. The entry outlives
// the trip itself: a delivering order still owns the bot's walk, so follow
// comes back only once the row is over (RestoreLiftedFollow).
std::unordered_set<uint32_t>& LiftedFollow()
{
    static std::unordered_set<uint32_t> bots;
    return bots;
}

// An approach the leg already changed after three deaths at one place. The
// note outlives the trip (ClearTrip drops the walk): the next tick's fresh
// trip has to know it must not walk the same corridor again, and a repeat
// cluster at the same place means the alternate approach failed too.
struct ApproachReroute
{
    uint32_t itemId = 0;
    uint32_t zoneId = 0;
    uint32_t mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    uint32_t notedMs = 0;
};

std::mutex& RerouteMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<uint32_t, ApproachReroute>& Reroutes()
{
    static std::unordered_map<uint32_t, ApproachReroute> reroutes;
    return reroutes;
}

// True while the leg is taking the alternate approach to this zone.
bool ApproachRerouteActive(uint32_t botGuidLow, uint32_t itemId, uint32_t zoneId, uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(RerouteMutex());
    auto const it = Reroutes().find(botGuidLow);
    if (it == Reroutes().end())
        return false;
    ApproachReroute const& reroute = it->second;
    return reroute.itemId == itemId && reroute.zoneId == zoneId &&
        nowMs - reroute.notedMs <= TortoiseBots::GuildOrders::kOrderDeathPlaceWindowMs;
}

// Remember an approach verdict. True when one is already on record for this
// leg inside the window: the forced flight or alternate corridor did not
// break the loop, so another try only feeds the same road. The deaths of one
// verdict can stand far apart (every ambush on the way), so the repeat is
// keyed by the leg, not by the exact place.
bool NoteApproachReroute(uint32_t botGuidLow, uint32_t itemId, uint32_t zoneId, uint32_t mapId,
    float x, float y, uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(RerouteMutex());
    auto& reroutes = Reroutes();
    auto const it = reroutes.find(botGuidLow);
    if (it != reroutes.end())
    {
        ApproachReroute const& prev = it->second;
        if (prev.itemId == itemId && prev.zoneId == zoneId && prev.notedMs &&
            nowMs - prev.notedMs <= TortoiseBots::GuildOrders::kOrderDeathPlaceWindowMs)
            return true;
    }
    ApproachReroute& reroute = reroutes[botGuidLow];
    reroute.itemId = itemId;
    reroute.zoneId = zoneId;
    reroute.mapId = mapId;
    reroute.x = x;
    reroute.y = y;
    reroute.notedMs = nowMs;
    return false;
}

void ClearApproachReroute(uint32_t botGuidLow)
{
    std::lock_guard<std::mutex> lock(RerouteMutex());
    Reroutes().erase(botGuidLow);
}

// A zone move the death rule made: the leg left a zone because it kept killing
// the bot, so the next approach to that zone flies (when a flight plan exists)
// instead of walking the ground that produced the deaths. The note outlives
// the trip (the death move clears the walk) and ends on the next arrival.
struct ZoneDeathFlight
{
    uint32_t itemId = 0;
    uint32_t zoneId = 0;
    uint32_t notedMs = 0;
};

// Long enough for a corpse run, rescue and the next living travel tick; the
// note is always cleared by an arrival or a fresh leg, so the window only
// guards against a stale flag after a cancel.
constexpr uint32_t kZoneDeathFlightMs = 60 * 60 * 1000;

std::mutex& ZoneFlightMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<uint32_t, ZoneDeathFlight>& ZoneFlights()
{
    static std::unordered_map<uint32_t, ZoneDeathFlight> flights;
    return flights;
}

void NoteZoneDeathFlight(uint32_t botGuidLow, uint32_t itemId, uint32_t zoneId, uint32_t nowMs)
{
    if (!botGuidLow || !itemId || !zoneId)
        return;
    std::lock_guard<std::mutex> lock(ZoneFlightMutex());
    ZoneDeathFlight& flight = ZoneFlights()[botGuidLow];
    flight.itemId = itemId;
    flight.zoneId = zoneId;
    flight.notedMs = nowMs;
}

bool ZoneDeathFlightActive(uint32_t botGuidLow, uint32_t itemId, uint32_t zoneId, uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(ZoneFlightMutex());
    auto const it = ZoneFlights().find(botGuidLow);
    if (it == ZoneFlights().end())
        return false;
    ZoneDeathFlight const& flight = it->second;
    return flight.itemId == itemId && flight.zoneId == zoneId && flight.notedMs &&
        nowMs - flight.notedMs <= kZoneDeathFlightMs;
}

void ClearZoneDeathFlight(uint32_t botGuidLow)
{
    std::lock_guard<std::mutex> lock(ZoneFlightMutex());
    ZoneFlights().erase(botGuidLow);
}

std::vector<FarmPoint> PointsFor(uint32_t itemId, uint32_t zoneId, uint32_t mapId)
{
    std::vector<FarmPoint> points;
    FarmSourceIndex const& index = Index();
    auto const found = index.byItem.find(itemId);
    if (found == index.byItem.end())
        return points;
    std::unordered_set<int32_t> seen;
    for (ai::GuildOrderEntrySource const& source : found->second)
    {
        if (!seen.insert(source.entry).second)
            continue;
        auto const entry = index.pointsByEntryZone.find(source.entry);
        if (entry == index.pointsByEntryZone.end())
            continue;
        auto const zone = entry->second.find(zoneId);
        if (zone == entry->second.end())
            continue;
        for (FarmPoint const& point : zone->second)
            if (point.mapId == mapId)
                points.push_back(point);
    }
    return points;
}

ai::TravelTarget* TravelTargetFor(Player* bot)
{
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return nullptr;
    ai::AiObjectContext* context = ai->GetAiObjectContext();
    if (!context)
        return nullptr;
    ai::Value<ai::TravelTarget*>* value = context->GetValue<ai::TravelTarget*>("travel target");
    return value ? value->Get() : nullptr;
}

void DropTarget(Player* bot, Trip& trip)
{
    ai::TravelTarget* target = TravelTargetFor(bot);
    if (!target || !trip.destination)
        return;
    if (target->GetDestination() == trip.destination.get())
        sTravelMgr.SetNullTravelTarget(target);
}

bool SetTarget(Player* bot, Trip& trip, bool& routeRefused)
{
    routeRefused = false;
    if (!trip.destination)
        return false;
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return false;
    ai::AiObjectContext* context = ai->GetAiObjectContext();
    if (!context)
        return false;
    ai::Value<ai::TravelTarget*>* value = context->GetValue<ai::TravelTarget*>("travel target");
    ai::TravelTarget* target = value ? value->Get() : nullptr;
    if (!target || target->IsTbPinned())
        return false;
    // A dead bot cannot walk or board; arm the trip after the revive so the
    // route and flight verdict is made on live ground, not from the corpse.
    if (!bot->IsAlive())
        return false;

    // The farm leg used to set its target directly and so missed the travel
    // layer's route gate. Check the order walk here: a route through ground
    // above the bot's level is a flight case (or a refused point), never a
    // walk. The destination itself is already held to zone level <= bot level
    // by FarmZoneSafe; this is the corridor between the bot and that zone.
    uint32_t const botGuidLow = uint32_t(bot->GetGUID().GetCounter());
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    bool const approachReroute = trip.itemId && trip.zoneId &&
        ApproachRerouteActive(botGuidLow, trip.itemId, trip.zoneId, nowMs);
    bool const zoneDeathFlight = trip.itemId && trip.zoneId &&
        ZoneDeathFlightActive(botGuidLow, trip.itemId, trip.zoneId, nowMs);
    bool const stallFlight = trip.forceFlight;
    trip.forceFlight = false;
    // A started hearth owns the leg until it lands: re-arming the walk now
    // would send the bot back toward the ground it is escaping.
    if (HearthEscapeSettling(nowMs, trip.hearthEscapeMs))
        return false;
    std::string blocker;
    bool const routeSafe = ai::SharedOrderRouteIsSurvivable(bot, &trip.destination->Point(), blocker);
    bool const startsAboveLevel = ai::TravelRouteAreaTooHighForOrder(
        ai::WorldPosition(bot).GetAreaLevel(), bot->GetLevel());
    bool const wantsFlight =
        OrderTravelWantsFlight(routeSafe, startsAboveLevel, approachReroute || zoneDeathFlight || stallFlight);

    target->SetTarget(trip.destination.get(), &trip.destination->Point());
    // A fresh trip starts with a fresh retry budget: SetTarget resets the
    // move count but deliberately keeps the destination re-point count.
    target->SetRetry(true, 0);
    target->SetRetry(false, 0);
    // The condition keeps the engine's own trip bookkeeping on the order leg:
    // an order trip never idles out as an empty leisure stay, and another
    // purpose's request stands down while it runs.
    target->SetConditions({ "has guild travel order" });
    if (ai::Value<std::string>* purpose = context->GetValue<std::string>("manual string", "future travel purpose"))
        purpose->Set("guild order");
    // A far farm point is a flight trip like any other long walk: the flight
    // master is the intermediate target and the bot flies instead of crossing
    // several hostile zones on foot. A leg whose approach already killed the
    // bot three times at one place boards even where the landing saves little:
    // the flight is there to leave that road, not to shorten the walk. The
    // same force applies to a walk route the order margin refuses, and to a
    // bot already standing above its level: it flies out instead of walking.
    bool const planned = ai::DecideFlightPlanForTarget(ai, bot, target, wantsFlight);
    trip.flightPlanned = planned;
    // Already on the ground the death move chose: nothing to escape. This is
    // also the arrival tick, when the flag is cleared below.
    bool const inOrderZone = trip.zoneId != 0 && BotFarmZoneId(bot) == trip.zoneId;
    if (HearthEscapeWanted(zoneDeathFlight, planned, inOrderZone))
    {
        // The ground that killed the bot has no reachable flight master, so
        // the walk out is the same road again (round 23: Wolffury hopped four
        // zones and Doric eight). The stone is the escape; when it cannot
        // start (missing, cooling down, in combat) the walk below still moves
        // the leg instead of parking it here.
        bool const started = !bot->IsInCombat() &&
            ai->DoSpecificAction("hearthstone", ai::Event("guild order farm escape"), true);
        if (started)
        {
            TC_LOG_INFO("tortoisebots", "[W9] zone-death-hearth bot={} item={} from={} zone={} ok=1",
                bot->GetName(), trip.itemId, BotFarmZoneId(bot), trip.zoneId);
            trip.hearthEscapeMs = nowMs ? nowMs : 1;
            DropTarget(bot, trip);
            trip.armed = false;
            trip.lastMoveMs = 0;
            return false;
        }
    }
    if (approachReroute)
        TC_LOG_INFO("tortoisebots", "[W9] reroute-flight bot={} item={} zone={} planned={}",
            bot->GetName(), trip.itemId, trip.zoneId, planned ? 1 : 0);
    else if (zoneDeathFlight)
        TC_LOG_INFO("tortoisebots", "[W9] zone-death-flight bot={} item={} zone={} planned={} safe={}",
            bot->GetName(), trip.itemId, trip.zoneId, planned ? 1 : 0, routeSafe ? 1 : 0);
    else if (stallFlight)
        TC_LOG_INFO("tortoisebots", "[W9] stall-flight bot={} item={} zone={} safe={} planned={}",
            bot->GetName(), trip.itemId, trip.zoneId, routeSafe ? 1 : 0, planned ? 1 : 0);
    else if (wantsFlight && (routeSafe || planned))
        TC_LOG_INFO("tortoisebots", "[W9] route-flight bot={} item={} zone={} safe={} start_high={} planned={}",
            bot->GetName(), trip.itemId, trip.zoneId, routeSafe ? 1 : 0, startsAboveLevel ? 1 : 0,
            planned ? 1 : 0);

    if (OrderTravelRefused(routeSafe, planned))
    {
        TC_LOG_INFO("tortoisebots", "[W9] route-blocked bot={} item={} zone={} blocker={}",
            bot->GetName(), trip.itemId, trip.zoneId, blocker);
        routeRefused = true;
        return false;
    }
    return true;
}

void ClearSpot(Trip& trip)
{
    trip.pointIndex = size_t(-1);
    trip.pointSinceMs = 0;
    trip.flightPlanned = false;
    trip.stallFlightTried = false;
}

// The worked clock starts on arrival, not on zone selection: the trip there
// is not farming time. The bag baseline is seeded when the zone is picked (a
// step reading), so an item looted on the way there still counts as the zone's
// first gain instead of being swallowed by an arrival snapshot. Returns true
// when the zone just gained, so the row can remember the zone paid even when
// this tick's farm step did not see the bag delta.
bool StartZoneClockOnArrival(Trip& trip, uint32_t nowMs, uint32_t bagCount)
{
    if (!trip.zoneSinceMs)
    {
        trip.zoneSinceMs = nowMs;
        trip.routeRefusals = 0;
        if (bagCount > trip.lastCount)
        {
            trip.lastCount = bagCount;
            trip.gainedInZone = true;
            return true;
        }
        return false;
    }
    if (bagCount > trip.lastCount)
    {
        trip.lastCount = bagCount;
        trip.zoneSinceMs = nowMs;
        trip.gainedInZone = true;
        trip.routeRefusals = 0;
        return true;
    }
    return false;
}

void NoteTripPlanMissing(uint32_t botGuidLow, uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    std::unique_ptr<Trip>& trip = Trips()[botGuidLow];
    if (!trip)
        trip = std::make_unique<Trip>();
    if (!trip->noPlanSinceMs)
        trip->noPlanSinceMs = nowMs ? nowMs : 1;
}

void NoteTripPlanAvailable(uint32_t botGuidLow)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it != Trips().end() && it->second)
        it->second->noPlanSinceMs = 0;
}

bool TripPlanGraceHolds(uint32_t botGuidLow, uint32_t nowMs)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it == Trips().end() || !it->second)
        return false;
    return TortoiseBots::GuildOrders::FarmPlanGraceActive(it->second->noPlanSinceMs, nowMs);
}

} // namespace

// Whether the order trip can move this bot. A free bot runs the leisure
// travel strategy. A companion keeps the follow kit, so the trip lends it
// "travel once" and lifts its follow row while the trip runs; a stay, a guard
// or a wander leash under a real master is the player's own movement order
// and the leg does not fight it (the order refuses instead of stalling).
bool CanDriveFarmTrip(PlayerbotAI* ai)
{
    if (!ai)
        return false;
    if (ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT))
        return true;
    if (ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("guard", BotState::BOT_STATE_NON_COMBAT))
        return false;
    return !ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT) || !ai->HasRealPlayerMaster();
}

namespace
{
// Caller holds TripMutex.
bool LendTripMovementLocked(Player* bot, PlayerbotAI* ai)
{
    if (!bot || !ai || ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT))
        return false;
    bool lent = false;
    if (!ai->HasStrategy("travel once", BotState::BOT_STATE_NON_COMBAT))
    {
        ai->ChangeStrategy("+travel once", BotState::BOT_STATE_NON_COMBAT);
        lent = true;
    }
    if (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT))
    {
        ai->ChangeStrategy("-follow", BotState::BOT_STATE_NON_COMBAT);
        LiftedFollow().insert(bot->GetGUID().GetCounter());
    }
    return lent;
}
} // namespace

bool LendTripMovement(Player* bot, PlayerbotAI* ai)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    return LendTripMovementLocked(bot, ai);
}
uint32_t BotFarmZoneId(Player* bot)
{
    if (!bot || !bot->IsInWorld())
        return 0;
    // Some ground carries no area row (a seam between zones): no zone then.
    AreaTableEntry const* area = WorldPosition(bot).GetArea();
    return area ? AreaZoneIdOrSelfWL4(area) : 0;
}

void NoteFarmBagGain(Player* bot, uint32_t botGuidLow, uint32_t itemId)
{
    if (!bot || !botGuidLow || !itemId || !bot->IsInWorld())
        return;
    // Only a gain in the order's own planned zone says that zone still pays:
    // the walk there, a repair stop, or a city bank says nothing about it.
    std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(botGuidLow);
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm ||
        row->itemId != itemId || !row->farmZoneId)
        return;
    uint32_t const zoneId = BotFarmZoneId(bot);
    if (!zoneId || zoneId != row->farmZoneId)
        return;

    uint32_t const bagCount = tbhost::guild_orders::BotBagItemCount(bot, itemId);
    bool gained = false;
    {
        std::lock_guard<std::mutex> lock(TripMutex());
        GainBaseline& base = GainBaselines()[botGuidLow];
        if (base.itemId != itemId || base.zoneId != zoneId)
        {
            // First read of this order's bags in this zone: this tick is the
            // line, not a gain.
            base.itemId = itemId;
            base.zoneId = zoneId;
            base.count = bagCount;
            return;
        }
        if (bagCount <= base.count)
        {
            // A delivery, a sale or a mail hand-over lowered the line; the
            // next real gain is measured from there.
            base.count = bagCount;
            return;
        }
        base.count = bagCount;
        gained = true;
    }
    if (gained)
        TortoiseBots::GuildOrders::NoteFarmZoneGathered(botGuidLow, zoneId);
}

bool OrderPreyHuntActive(Player* bot)
{
    if (!bot || !bot->IsAlive() || !bot->IsInWorld())
        return false;
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(uint32_t(bot->GetGUID().GetCounter()));
    if (it == Trips().end() || !it->second)
        return false;
    Trip const& trip = *it->second;
    if ((!trip.drop && !trip.skin) || !trip.destination)
        return false;
    ai::WorldPosition const& point = trip.destination->Point();
    if (point.GetMapId() != bot->GetMapId() || BotFarmZoneId(bot) != trip.zoneId)
        return false;
    return point.sqDistance2d(ai::WorldPosition(bot)) <= kOrderDropHuntYd * kOrderDropHuntYd;
}

void NoteGatherMiss(uint32_t botGuidLow, uint32_t itemId)
{
    if (!botGuidLow || !itemId)
        return;
    std::lock_guard<std::mutex> lock(TripMutex());
    std::unique_ptr<Trip>& trip = Trips()[botGuidLow];
    if (!trip)
        trip = std::make_unique<Trip>();
    if (trip->gatherMissItemId != itemId)
    {
        trip->gatherMissItemId = itemId;
        trip->gatherMisses = 0;
    }
    if (trip->gatherMisses < UINT32_MAX)
        ++trip->gatherMisses;
    trip->gatherMissMs = uint32_t(GameTime::GetGameTimeMS());
}

bool LocalGatherBlocked(uint32_t botGuidLow, uint32_t itemId)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it == Trips().end() || !it->second || it->second->gatherMissItemId != itemId)
        return false;
    return TortoiseBots::GuildOrders::LocalGatherBlocked(it->second->gatherMisses, it->second->gatherMissMs,
        uint32_t(GameTime::GetGameTimeMS()));
}

void NoteGatherLanded(uint32_t botGuidLow, uint32_t itemId)
{
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it == Trips().end() || !it->second || it->second->gatherMissItemId != itemId)
        return;
    it->second->gatherMisses = 0;
}

bool RecordsPointFailure(Player* bot, uint32_t pointZoneId)
{
    if (!bot || !pointZoneId)
        return false;
    std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(bot->GetGUID().GetCounter());
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm)
        return false;
    // The point belongs to a zone the order works only when the bot stands
    // there: a mesh hole on the way in is the trip's problem, not the zone's.
    return row->farmZoneId == pointZoneId && BotFarmZoneId(bot) == pointZoneId;
}

bool CanFarmItem(Player* bot, uint32_t itemId, uint8_t* outSources)
{
    if (outSources)
        *outSources = 0;
    if (!bot || !itemId)
        return false;
    SourcePlan plan = ai::PlanGuildOrderSources(bot, itemId, OrderType::Farm, false);
    // The same rule the running leg obeys: the trip walks the bot's own
    // continent. A plan whose only zones lie across the sea can never be
    // walked, so a sub-order candidate standing here must not be promised it.
    DropCrossSeaFarmZones(plan.zones);
    bool const usable = !plan.zones.empty() && plan.zones.front().onBotMap;
    // Only a usable plan's sources count: a skill-gated node the bot cannot
    // walk to must not make the candidate look like a gatherer.
    if (outSources && usable)
        for (FarmZone const& zone : plan.zones)
            *outSources |= zone.sources;
    return usable;
}

// Every zone in the plan already proved unreachable for this order (a stalled
// trip or two dead target points): no pick can work, so the leg must run and
// end the order with the travel verdict instead of parking it as if the item
// had no source.
bool PlanZonesUnreachable(uint32_t botGuidLow, std::vector<FarmZone> const& zones, uint32_t nowMs)
{
    if (zones.empty())
        return false;
    for (FarmZone const& zone : zones)
        if (!FarmZoneSkipped(FarmZoneFailures(botGuidLow, zone.zoneId), nowMs))
            return false;
    return true;
}

bool HasFarmPlan(Player* bot, uint32_t itemId)
{
    if (!bot || !itemId)
        return false;
    std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(bot->GetGUID().GetCounter());
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm || !row->itemId)
        return false;
    // The leg walks the bot through the engine's travel target, so the engine
    // must be attached and the trip must be able to move it.
    if (!CanDriveFarmTrip(PlayerbotAIStorage::Instance().GetAI(bot)))
        return false;
    SourcePlan const plan = ai::PlanGuildOrderSources(bot, itemId, OrderType::Farm, false);
    std::vector<FarmZone> zones = plan.zones;
    DropCrossSeaFarmZones(zones);
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    if (!zones.empty() && zones.front().onBotMap)
    {
        NoteTripPlanAvailable(botGuidLow);
        return true;
    }
    // Every planned zone is marked unreachable: there is a plan, the leg just
    // cannot travel it. Answering false here would park the order on the need
    // list as a missing source; the leg runs instead and ends it as
    // cant/noprogress with the travel reason.
    if (PlanZonesUnreachable(botGuidLow, zones, nowMs))
    {
        NoteTripPlanAvailable(botGuidLow);
        return true;
    }
    // The item has herb or ore sources, but no zone fits the bot right now:
    // the first tick after a login can see neither the map nor the terrain.
    // Keep that tick off the need list for the grace instead of parking the
    // order on the ten-minute ladder for one bad read.
    auto const sources = Index().byItem.find(itemId);
    if (sources == Index().byItem.end())
        return false;
    NoteTripPlanMissing(botGuidLow, nowMs);
    return TripPlanGraceHolds(botGuidLow, nowMs);
}

bool StepTravel(Player* bot, uint32_t botGuidLow, uint32_t itemId, std::string& outReason)
{
    using namespace TortoiseBots::GuildOrders;
    outReason.clear();
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
    {
        outReason = "not-in-world";
        return false;
    }
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!CanDriveFarmTrip(ai))
    {
        outReason = "cannot: travel";
        return false;
    }
    std::optional<OrderRecord> row = tbhost::guild_orders::FindOrder(botGuidLow);
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm || !row->itemId)
    {
        outReason = "not-farm";
        return false;
    }

    SourcePlan plan = ai::PlanGuildOrderSources(bot, itemId, OrderType::Farm, false);
    DropCrossSeaFarmZones(plan.zones);

    uint32_t const nowMs = GameTime::GetGameTimeMS();
    // Every zone the plan can offer is already marked unreachable for this
    // order (a stalled trip or two dead farm points): no pick can work, so the
    // order ends with the travel verdict a player can act on instead of
    // cycling the same dead zones for the rest of the hour.
    if (PlanZonesUnreachable(botGuidLow, plan.zones, nowMs))
    {
        TC_LOG_INFO("tortoisebots", "[W9] farm-zones-unreachable bot={} item={} zones={}: every planned zone is marked unreachable; the order ends cant",
            bot->GetName(), itemId, plan.zones.size());
        GiveUpFarmLeg(bot, botGuidLow, itemId);
        outReason = "cannot: travel";
        return false;
    }
    uint32_t const bagCount = tbhost::guild_orders::BotBagItemCount(bot, itemId);
    uint32_t const botZoneId = BotFarmZoneId(bot);

    // Giving the leg up clears this trip under the same lock: release it first.
    std::unique_lock<std::mutex> lock(TripMutex());
    std::unique_ptr<Trip>& tripPtr = Trips()[botGuidLow];
    if (!tripPtr)
        tripPtr = std::make_unique<Trip>();
    Trip& trip = *tripPtr;

    if (trip.itemId != itemId)
    {
        // The trip belongs to the old item; the local-gather misses are per
        // item and survive when they already belong to the new one.
        DropTarget(bot, trip);
        trip.zoneId = 0;
        trip.points.clear();
        trip.tried.clear();
        trip.pointIndex = size_t(-1);
        trip.pointSinceMs = 0;
        trip.zoneSinceMs = 0;
        trip.gainedInZone = false;
        trip.lastCount = 0;
        trip.destination.reset();
        trip.armed = false;
        trip.pointDrops = 0;
        trip.lastMoveMs = 0;
        trip.travelStalls = 0;
        trip.forceFlight = false;
        trip.hearthEscapeMs = 0;
        trip.itemId = itemId;
        if (trip.gatherMissItemId != itemId)
        {
            trip.gatherMissItemId = 0;
            trip.gatherMisses = 0;
        }
    }

    if (plan.zones.empty() || !plan.zones.front().onBotMap)
    {
        // No zone on this continent: the host leg does not cross the sea. The
        // plan can also be missing for one tick after a login (map or terrain
        // not ready); the grace keeps that tick off the need list.
        if (!trip.noPlanSinceMs)
            trip.noPlanSinceMs = nowMs ? nowMs : 1;
        outReason = "cannot: travel";
        return false;
    }
    trip.noPlanSinceMs = 0;

    uint32_t zoneId = row->farmZoneId;
    bool listed = false;
    size_t listedIndex = 0;
    for (size_t i = 0; i < plan.zones.size(); ++i)
        if (plan.zones[i].zoneId == zoneId)
        {
            listed = true;
            listedIndex = i;
            break;
        }
    bool const acrossSea = listed && !plan.zones[listedIndex].onBotMap;
    bool const inZone = zoneId != 0 && botZoneId == zoneId;

    // The worked clock is per zone and starts on arrival: walking or flying
    // to the zone is not an hour of farming. A new item in the bags starts it
    // over too. The death counter on the row is what happened at one place on
    // the whole leg; the move rule below reads it with the zone the bot stood
    // in at death (see DeathMovesFarmZone).
    if (zoneId != 0 && trip.zoneId == zoneId)
    {
        if (inZone)
        {
            if (StartZoneClockOnArrival(trip, nowMs, bagCount))
                TortoiseBots::GuildOrders::NoteFarmZoneGathered(botGuidLow, zoneId);
            // The alternate approach worked: stop forcing the flight and
            // stop reporting the move that got the bot here.
            ClearApproachReroute(botGuidLow);
            ClearZoneDeathFlight(botGuidLow);
            if (row->reason == OrderReason::ZoneDeaths)
                TortoiseBots::GuildOrders::NoteFarmReason(botGuidLow, OrderReason::None);
        }
        else
        {
            trip.zoneSinceMs = 0;
            trip.gainedInZone = false;
        }
    }
    uint32_t const workedSec = (inZone && trip.zoneSinceMs) ? (nowMs - trip.zoneSinceMs) / 1000 : 0;
    // Three deaths since the zone last paid send the leg one step on. The
    // farm step checks this before it gathers too, so a bot that keeps a node
    // in reach cannot sit in the ground that keeps killing it; this read
    // remains for the worked-hour move that only the travel decision owns.
    ZoneMoveTrigger trigger = inZone ? ClassifyZoneMove(workedSec, row->deathsInZone)
        : ZoneMoveTrigger::None;
    // A zone that yielded once keeps the leg through a few empty spots, but
    // not through a dry spell: once it has paid nothing for the dry bound the
    // zone is re-planned like any other. The worked clock restarts on every
    // new item, so a zone that still produces never reaches this.
    if (trigger == ZoneMoveTrigger::None && inZone && FarmZoneDry(workedSec, row->farmZoneGathered || trip.gainedInZone))
        trigger = ZoneMoveTrigger::NoProgress;

    // A herb or ore zone whose nodes are all spent or pooled away pays nothing
    // until one respawns. When another planned zone has a node up now, leave
    // this one instead of walking its dead points; the plan ranks live zones
    // first at a similar journey, so that zone is the next live one, not just
    // the next entry.
    size_t noNodePick = plan.zones.size();
    if (trigger == ZoneMoveTrigger::None && inZone && listed && plan.zones[listedIndex].liveNodes == 0)
    {
        noNodePick = NextLiveZonePick(plan.zones,
            NextZonePick(true, listedIndex, row->zoneIndex, plan.zones.size()), zoneId);
        if (noNodePick < plan.zones.size())
            trigger = ZoneMoveTrigger::NoNodes;
    }

    // A slow or stalled trip is not the zone running dry: the plan holds the
    // zone until a farm rule moves it (three empty searches, three deaths, an
    // hour without a new item) or the plan itself drops it. Rotating on travel
    // time burned the whole plan in minutes while the bot was still on its way.
    // A re-plan can re-order the list, but a zone the leg is already
    // travelling to stays the target while the plan still lists it: chasing
    // every re-plan restarts the walk and the bot never arrives. A zone the
    // plan no longer lists at all has run dry, or the bot no longer stands on
    // its continent; the next one runs. Without that a cross-continent move
    // left the row pointing at a zone the plan could never name again, so the
    // leg walked forever at a point on another map.
    bool const planDropped = !listed;
    if (zoneId == 0 || acrossSea || trigger != ZoneMoveTrigger::None || planDropped)
    {
        // A one-zone plan has nowhere to move from its own worked hour: the
        // verdict ends the leg instead of wrapping to the same zone every tick.
        // Only the plan's own listed zone: a plan that dropped the zone has a
        // different one to run, and that zone is a real move, not a wrap.
        if (listed && OneZonePlanWorkedOut(plan.zones.size(), trigger))
        {
            lock.unlock();
            GiveUpFarmLeg(bot, botGuidLow, itemId);
            outReason = "cannot: travel";
            return false;
        }
        // The plan is exhausted with no zone landed: end the leg with a clear
        // reason instead of walking (or standing) on the same plan forever.
        if (SearchZoneMovesExhaustPlan(row->searchZoneMoves, plan.zones.size()))
        {
            lock.unlock();
            GiveUpFarmLeg(bot, botGuidLow, itemId);
            outReason = "cannot: travel";
            return false;
        }

        size_t const pick = trigger == ZoneMoveTrigger::NoNodes && noNodePick < plan.zones.size()
            ? noNodePick
            : NextFarmZonePick(plan.zones,
                NextZonePick(listed, listedIndex, row->zoneIndex, plan.zones.size()),
                row->farmZoneLeftId);
        if (pick >= plan.zones.size())
        {
            lock.unlock();
            GiveUpFarmLeg(bot, botGuidLow, itemId);
            outReason = "cannot: travel";
            return false;
        }
        uint32_t const nextZone = plan.zones[pick].zoneId;
        if (trigger == ZoneMoveTrigger::NoNodes)
            TC_LOG_INFO("tortoisebots", "[W9] zone-no-nodes bot={} item={} zone={} next={} live=0: no node of the item is up here; moving on",
                bot->GetName(), itemId, zoneId, nextZone);
        // A failed-search clear zeroes the row's zone, so the re-pick of the
        // same zone arrives as nextZone != zoneId; it is still the same ground.
        bool const reArmsSameZone = nextZone != 0 && nextZone == trip.zoneId;
        TortoiseBots::GuildOrders::SetFarmZone(botGuidLow, nextZone, plan.zones[pick].chance,
            uint32_t(pick), itemId, zoneId, FarmZoneMoveReason(zoneId, listed, acrossSea, trigger));
        if (nextZone != zoneId)
        {
            DropTarget(bot, trip);
            ClearSpot(trip);
            trip.zoneId = nextZone;
            trip.lastCount = bagCount;
            trip.points.clear();
            trip.tried.clear();
            trip.destination.reset();
            trip.armed = false;
            trip.pointDrops = 0;
            trip.travelStalls = 0;
            trip.lastMoveMs = 0;
            trip.routeRefusals = 0;
            // A one-zone plan re-arms the same zone; its worked-hour clock
            // keeps running, because that verdict is what ends it.
            if (!reArmsSameZone)
            {
                trip.zoneSinceMs = 0;
                trip.gainedInZone = false;
            }
            zoneId = nextZone;
        }
        else
        {
            // One-zone plan (or the same zone wrapped around by a farm rule):
            // restart the worked clock so the rule does not fire every tick.
            trip.zoneSinceMs = 0;
            trip.gainedInZone = false;
            trip.lastCount = bagCount;
        }
    }

    if (trip.zoneId != zoneId)
    {
        DropTarget(bot, trip);
        ClearSpot(trip);
        trip.zoneId = zoneId;
        trip.lastCount = bagCount;
        trip.points.clear();
        trip.tried.clear();
        trip.destination.reset();
        trip.armed = false;
        trip.pointDrops = 0;
        trip.travelStalls = 0;
        trip.lastMoveMs = 0;
        trip.routeRefusals = 0;
    }
    for (FarmZone const& zone : plan.zones)
        if (zone.zoneId == zoneId)
        {
            // Mixed node zones farm the node: skins and drops fill from the
            // fights either way. A skin source outranks a drop source (the
            // corpse still has to be emptied, and the body loot rolls
            // normally), and both outrank a node.
            bool const nodeSource = (zone.sources & (SourceHerb | SourceOre)) != 0;
            trip.skin = !nodeSource && (zone.sources & SourceSkin) != 0;
            trip.drop = !nodeSource && !trip.skin && (zone.sources & SourceDrop) != 0;
            break;
        }
    if (trip.points.empty())
        trip.points = PointsFor(itemId, zoneId, bot->GetMapId());

    if (trip.points.empty())
    {
        // The plan promises spawns here but the point index has none: count
        // it as a failed search so the zone moves on.
        TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId);
        outReason = "walking";
        return true;
    }

    ai::WorldPosition const botPos(bot);
    if (trip.pointIndex < trip.points.size())
    {
        FarmPoint const& point = trip.points[trip.pointIndex];
        ai::WorldPosition const target(point.mapId, point.x, point.y, point.z);
        // The dwell clock runs from the first arrival: a fight or a short
        // wander that steps the bot out of the arrival ring must not restart
        // it, or a bot that keeps leaving the spot never gives it up (round
        // 14: 30 min circling one empty Sungrass spot). The gather search
        // reaches 150 yd around the bot, so the spot was searched either way.
        if (trip.pointSinceMs || target.sqDistance2d(botPos) <= kArriveYd * kArriveYd)
        {
            if (!trip.pointSinceMs)
                trip.pointSinceMs = nowMs;
            if (nowMs - trip.pointSinceMs >= kSpotDwellMs)
            {
                // A node spot was already searched by the gather leg every
                // tick, so the dwell means it is empty. A skin or drop spot is
                // given up only with none of the order's creatures left alive
                // around it; otherwise the bot is still fighting or waiting
                // for a respawn.
                bool const preyNear = trip.skin ? LivingSkinSourceNear(bot)
                    : (trip.drop ? LivingDropSourceNear(bot) : false);
                if (!preyNear)
                {
                    // A drop or skin spot's empty dwell is only a verdict once
                    // the bot has worked the zone: the first dwells happen while
                    // prey is still being found or respawning, and counting
                    // them tripped the three-empty rule in a live zone.
                    uint32_t const zoneDwellSec =
                        trip.zoneSinceMs ? (nowMs - trip.zoneSinceMs) / 1000 : 0;
                    trip.tried.insert(trip.pointIndex);
                    TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId,
                        trip.drop || trip.skin, zoneDwellSec);
                    DropTarget(bot, trip);
                    ClearSpot(trip);
                    trip.destination.reset();
                    trip.armed = false;
                    trip.pointDrops = 0;
                    outReason = "walking";
                    return true;
                }
                trip.pointSinceMs = nowMs;
            }
        }
    }

    if (trip.pointIndex >= trip.points.size())
    {
        // A node whose pool member or respawn is elsewhere stands empty; a
        // walk there is wasted. Skin and drop points carry no node spawn id
        // and stay eligible. With no live node in the zone, fall back to every
        // point rather than leaving the zone unwalked.
        Map* const map = bot->GetMap();
        std::vector<char> live(trip.points.size(), 1);
        uint32_t nodeCount = 0;
        uint32_t liveCount = 0;
        for (size_t i = 0; i < trip.points.size(); ++i)
            if (trip.points[i].spawnId != 0)
            {
                ++nodeCount;
                live[i] = NodePointLive(map, trip.points[i]) ? 1 : 0;
                liveCount += live[i];
            }
        bool const onlyLive = nodeCount > 0 && liveCount > 0;
        if (nodeCount > 0)
            TC_LOG_INFO("tortoisebots", "[W9] live-nodes bot={} item={} zone={} live={} total={}",
                bot->GetName(), itemId, zoneId, liveCount, uint32_t(trip.points.size()));

        size_t best = size_t(-1);
        // A spot where the bot keeps dying is left out while the death memory
        // holds it; with every spot there, the search below still picks one.
        // The next spot is the one with the most expected items per minute,
        // the walk included; a spot the bot cannot farm safely is left out.
        PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(bot);
        uint32_t const deathNowMs = WorldTimer::getMSTime();
        FarmSpotsPtr const spots = SpotsFor(itemId);
        float bestScore = -1.0f;
        for (size_t i = 0; i < trip.points.size(); ++i)
        {
            if ((onlyLive && !live[i]) || trip.tried.count(i))
                continue;
            FarmPoint const& point = trip.points[i];
            if (botAi && botAi->IsDeathSpotAvoided(point.mapId, point.x, point.y, deathNowMs))
                continue;
            // A camp that killed the bot on this leg stays out for the whole
            // order: a zone or route move resets the death count, and without
            // this the picker walked straight back into the same camp.
            if (TortoiseBots::GuildOrders::FarmLegDeathSpotNear(botGuidLow, itemId,
                    point.mapId, point.x, point.y))
                continue;
            if (InGuardedHostileTown(bot, point.mapId, point.x, point.y, point.z))
                continue;
            ai::WorldPosition const candidate(point.mapId, point.x, point.y, point.z);
            float const distance = candidate.sqDistance2d(botPos);
            float yield = 0.01f;
            if (spots)
                if (auto const cell = spots->byCell.find(CellKey(point.mapId, point.x, point.y, kFarmSpotCellYd));
                    cell != spots->byCell.end())
                {
                    FarmSpot const& spot = spots->spots[cell->second];
                    if (SpotDangerousFor(spot, bot->GetTeam(), bot->GetLevel()))
                        continue;
                    yield = spot.yield;
                }
            float const score = FarmSpotScore(yield, std::sqrt(distance));
            if (best == size_t(-1) || score > bestScore)
            {
                best = i;
                bestScore = score;
            }
        }
        if (best == size_t(-1))
        {
            // Every spot in the zone was searched empty: try them again rather
            // than pinning the bot at a spot it already checked. A spot among
            // hostile town guards always stays out, and so does the ground a
            // death on this leg left; with every spot refused, the search
            // fails and the zone moves. Inside the AI's own death memory the
            // farthest point wins, because the bot stands where it just died
            // and the nearest point is that camp.
            trip.tried.clear();
            float nearestSq = -1.0f;
            for (size_t i = 0; i < trip.points.size(); ++i)
            {
                if (onlyLive && !live[i])
                    continue;
                FarmPoint const& point = trip.points[i];
                if (InGuardedHostileTown(bot, point.mapId, point.x, point.y, point.z))
                    continue;
                if (botAi && botAi->IsDeathSpotAvoided(point.mapId, point.x, point.y, deathNowMs))
                    continue;
                if (TortoiseBots::GuildOrders::FarmLegDeathSpotNear(botGuidLow, itemId,
                        point.mapId, point.x, point.y))
                    continue;
                ai::WorldPosition const candidate(point.mapId, point.x, point.y, point.z);
                float const distance = candidate.sqDistance2d(botPos);
                if (nearestSq < 0.0f || distance < nearestSq)
                {
                    best = i;
                    nearestSq = distance;
                }
            }
            if (best == size_t(-1))
            {
                float farthestSq = -1.0f;
                for (size_t i = 0; i < trip.points.size(); ++i)
                {
                    if (onlyLive && !live[i])
                        continue;
                    FarmPoint const& point = trip.points[i];
                    if (InGuardedHostileTown(bot, point.mapId, point.x, point.y, point.z))
                        continue;
                    if (TortoiseBots::GuildOrders::FarmLegDeathSpotNear(botGuidLow, itemId,
                            point.mapId, point.x, point.y))
                        continue;
                    ai::WorldPosition const candidate(point.mapId, point.x, point.y, point.z);
                    float const distance = candidate.sqDistance2d(botPos);
                    if (distance > farthestSq)
                    {
                        best = i;
                        farthestSq = distance;
                    }
                }
            }
        }

        if (best == size_t(-1))
        {
            // Every spot of this zone sits among guards of the other faction:
            // there is nowhere safe to farm here, so this counts as a failed
            // search and the plan moves on instead of walking into the town.
            TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId);
            DropTarget(bot, trip);
            ClearSpot(trip);
            trip.destination.reset();
            trip.armed = false;
            trip.pointDrops = 0;
            outReason = "walking";
            return true;
        }

        DropTarget(bot, trip);
        trip.destination.reset();
        FarmPoint const& point = trip.points[best];
        trip.destination = std::make_unique<FarmZoneDestination>(zoneId,
            ai::WorldPosition(point.mapId, point.x, point.y, point.z), trip.skin, trip.drop);
        trip.pointIndex = best;
        trip.pointSinceMs = 0;
        // A fresh point starts a fresh drop budget and a fresh stall clock: a
        // stall on the way to the previous point is a verdict on that point.
        trip.pointDrops = 0;
        trip.travelStalls = 0;
        trip.lastMoveMs = 0;
        trip.flightPlanned = false;
        trip.stallFlightTried = false;
        trip.armed = false;
    }

    if (!trip.destination)
    {
        outReason = "cannot: travel";
        return false;
    }

    // The walker is the travel strategy's own action. A companion keeps the
    // follow kit (no leisure travel), so the trip lends it "travel once" and
    // lifts the follow row: the follow leash outranks the walk and would pull
    // the bot back before it ever reached the zone. `.bot go` does the same
    // for a one-off trip; follow comes back once the order is over, as a
    // delivery walk still owns the bot (RestoreLiftedFollow).
    if (LendTripMovementLocked(bot, ai))
        trip.lentTravelOnce = true;

    ai::TravelTarget* target = TravelTargetFor(bot);
    bool targetOurs = target && target->GetDestination() == trip.destination.get() && target->IsActive();
    if (targetOurs && trip.armed)
    {
        // The order tick only runs for a bot that is not moving, so a bot seen
        // here is standing still with a travel target still aimed ahead of it:
        // the arrival radius, a mesh hole, or a flight master the engine never
        // boards (Doric stood at one for eighty minutes). Only travel counts
        // as progress: standing on the spot is the spot's own business (dwell,
        // gather, fight).
        ai::WorldPosition const& point = trip.destination->Point();
        // A fight is not a travel verdict: the bot stands still on purpose.
        // Reset the progress baseline so the combat time never counts as a
        // stalled walk once the fight ends.
        if (bot->IsInCombat())
            trip.lastMoveMs = 0;
        bool const atPoint = point.GetMapId() == botPos.GetMapId() &&
            point.sqDistance2d(botPos) <= kArriveYd * kArriveYd;
        if (atPoint)
            trip.lastMoveMs = 0;
        else if (!trip.lastMoveMs)
        {
            trip.lastMoveX = botPos.getX();
            trip.lastMoveY = botPos.getY();
            trip.lastMoveMs = nowMs ? nowMs : 1;
        }
        else
        {
            float const dx = botPos.getX() - trip.lastMoveX;
            float const dy = botPos.getY() - trip.lastMoveY;
            if (dx * dx + dy * dy >= kFarmTravelStallMoveYd * kFarmTravelStallMoveYd)
            {
                trip.lastMoveX = botPos.getX();
                trip.lastMoveY = botPos.getY();
                trip.lastMoveMs = nowMs;
            }
            else if (FarmTravelStalled(true, trip.lastMoveMs, nowMs))
            {
                Creature* master = tbhost::taxi::NearestFlightMaster(bot, 60.0f);
                bool const flightPoint = trip.flightPlanned || trip.stallFlightTried;
                ++trip.travelStalls;
                TC_LOG_INFO("tortoisebots",
                    "[W9] farm-travel-stall bot={} item={} zone={} stalls={} dist={} at_master={} flight={} flight_planned={}",
                    bot->GetName(), itemId, zoneId, trip.travelStalls,
                    uint32_t(std::sqrt(point.sqDistance2d(botPos))), master ? master->GetEntry() : 0,
                    bot->IsInFlight() ? 1 : 0, trip.flightPlanned ? 1 : 0);
                DropTarget(bot, trip);
                trip.armed = false;
                trip.lastMoveMs = 0;
                uint32_t const zoneDwellSec =
                    trip.zoneSinceMs ? (nowMs - trip.zoneSinceMs) / 1000 : 0;
                bool const arrivedInZone = BotFarmZoneId(bot) == zoneId;
                if (flightPoint)
                {
                    // The point was a flight master and the taxi still never
                    // boarded; a second wait at the same master only spends
                    // another two minutes. Retire the point as a travel-stuck
                    // search: docking and model details left bots standing at
                    // Everlook for ten to forty minutes apiece.
                    trip.travelStalls = 0;
                    if (trip.pointIndex != size_t(-1))
                        trip.tried.insert(trip.pointIndex);
                    TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId,
                        trip.drop || trip.skin, zoneDwellSec, arrivedInZone, true);
                    DropTarget(bot, trip);
                    ClearSpot(trip);
                    trip.destination.reset();
                    outReason = "walking";
                    return true;
                }
                if (FarmTravelStallMovesZone(trip.travelStalls))
                {
                    // Three stalls on one spot: the travel layer cannot get the
                    // bot there from here. Retire it like an empty search so
                    // the picker changes point, and the zone on the third.
                    trip.travelStalls = 0;
                    TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId,
                        trip.drop || trip.skin, zoneDwellSec, arrivedInZone, true);
                    DropTarget(bot, trip);
                    ClearSpot(trip);
                    trip.destination.reset();
                    outReason = "walking";
                    return true;
                }
                // Re-arm below with a fresh budget: the next SetTarget must
                // plan a flight so a standstill at a flight master becomes a
                // boarding attempt instead of another two idle minutes. Keep
                // the retry sticky so a second standstill on this point, even
                // without a taxi plan, retires it at once.
                trip.stallFlightTried = true;
                trip.forceFlight = true;
                targetOurs = false;
            }
        }
    }
    if (targetOurs)
    {
        trip.armed = true;
    }
    else
    {
        if (trip.armed && bot->IsAlive())
        {
            // The travel layer let our target go without an arrival: its
            // failed-move budget ran out on this point. Retiring the point
            // after a few drops turns a mesh hole on the way in into the
            // failed search that moves the zone, instead of re-arming the
            // same wall with a fresh budget every tick.
            if (++trip.pointDrops >= kFarmPointDropsBeforeRetire)
            {
                trip.tried.insert(trip.pointIndex);
                TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId);
                DropTarget(bot, trip);
                ClearSpot(trip);
                trip.destination.reset();
                trip.armed = false;
                trip.pointDrops = 0;
                outReason = "walking";
                return true;
            }
        }
        bool routeRefused = false;
        if (SetTarget(bot, trip, routeRefused))
            trip.armed = true;
        else if (routeRefused)
        {
            // The order margin refused this point's walk and no flight plan
            // exists. The first refusal retires the point and asks the next
            // one for a flight first: the point is unreachable, but the zone
            // may still have a way in. Only a refusal after that retry is a
            // zone verdict, so one bad point cannot move a farmable zone.
            if (trip.pointIndex != size_t(-1))
                trip.tried.insert(trip.pointIndex);
            ++trip.routeRefusals;
            if (trip.routeRefusals > 1)
            {
                uint32_t const zoneDwellSec =
                    trip.zoneSinceMs ? (nowMs - trip.zoneSinceMs) / 1000 : 0;
                TortoiseBots::GuildOrders::NoteSearchFailed(botGuidLow, zoneId,
                    trip.drop || trip.skin, zoneDwellSec, BotFarmZoneId(bot) == zoneId, true);
            }
            else
                trip.forceFlight = true;
            DropTarget(bot, trip);
            ClearSpot(trip);
            trip.destination.reset();
            trip.armed = false;
            trip.pointDrops = 0;
            outReason = "walking";
            return true;
        }
    }
    outReason = "walking";
    return true;
}

void ClearTrip(Player* bot)
{
    if (!bot)
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    std::lock_guard<std::mutex> lock(TripMutex());
    GainBaselines().erase(botGuidLow);
    auto it = Trips().find(botGuidLow);
    if (it == Trips().end())
        return;
    if (it->second)
    {
        DropTarget(bot, *it->second);
        if (it->second->lentTravelOnce)
        {
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
                ai && !ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT))
                ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
        }
    }
    Trips().erase(it);
}

// Three deaths since the zone last paid move the leg on even while the bot is
// still gathering there: the travel step only runs when no node is in reach,
// so a bot with a node beside it never met the rule and walked back into the
// same mobs after every revive. Inside the planned zone the store groups the
// deaths by place, so three ambushes far apart do not move a healthy zone;
// outside it every death feeds one approach verdict, because the bot is not
// farming yet and another plan entry lies behind the same road. An approach
// verdict changes the way the leg travels (a forced flight, the death spot
// avoided) instead of moving the plan to another zone the bot cannot reach; a
// second verdict on that road ends the leg. The caller runs it at the start of
// the farm step, before the recovery and local-gather gates.
bool DeathMovesFarmZone(Player* bot, uint32_t botGuidLow, uint32_t itemId)
{
    using namespace TortoiseBots::GuildOrders;
    if (!bot || !bot->IsInWorld() || !botGuidLow || !itemId)
        return false;
    std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(botGuidLow);
    if (!row || row->state != OrderState::Working || row->type != OrderType::Farm ||
        row->itemId != itemId || !row->farmZoneId)
        return false;
    uint32_t const zoneId = row->farmZoneId;
    if (!row->deathsInZone)
        return false;
    uint32_t const nowMs = uint32_t(GameTime::GetGameTimeMS());
    uint32_t deathMapId = 0;
    float deathX = 0.0f;
    float deathY = 0.0f;
    bool inFarmZone = false;
    bool const haveDeathPlace = LastFarmDeathPlace(botGuidLow, deathMapId, deathX, deathY, inFarmZone);
    // The road count belongs to the approach: a bot that finally stands in
    // the zone it was walking to has spent that verdict. Clear it before the
    // threshold read, or the first tick in the zone would move it out again.
    if (row->deathsInZone && haveDeathPlace && !inFarmZone && BotFarmZoneId(bot) == zoneId)
    {
        ClearFarmRoadDeaths(botGuidLow, zoneId);
        return false;
    }
    if (row->deathsInZone < kZoneMoveDeaths)
        return false;
    // The route probe needs a living position: a dead bot reads every zone
    // unreachable, which would spend the verdict on "no zone right now". The
    // first tick after the revive takes it, on the ground the bot actually
    // stands on.
    if (!bot->IsAlive())
        return false;
    // Deaths while the bot stood outside its planned zone are a verdict on
    // the approach, not on the zone: another entry of the plan lies behind
    // the same road, so picking it only re-walks the ground that keeps killing
    // the bot. Change the way the leg travels (the next SetTarget forces a
    // flight, and the death spot stays avoided); a second verdict on that road
    // means the alternate route failed too and the leg ends instead of
    // feeding it. Inside the zone the same memory refuses the spot too: an
    // Environment death loop has no killer kind to blacklist, only a place.
    bool const approach = haveDeathPlace && ApproachDeathsMoveRoute(row->deathsInZone, inFarmZone);
    if (haveDeathPlace)
    {
        if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot))
            ai->MarkDeathSpotAvoided(deathMapId, deathX, deathY, nowMs);
    }
    if (approach)
    {
        // Another planned zone is a better answer than re-arming the camp the
        // bot keeps dying before: the spot picker only changes the cluster
        // inside the same zone, and that cluster lies behind the same road.
        // Round 16 Fyran died five times at the Blackrock camp, rerouted once,
        // and gave up at 5/10 with 103 minutes of the order left. Ranked by
        // the route the travel pick uses, so a zone the bot cannot enter is
        // not offered (w15 Corin). Only a plan with no other reachable entry,
        // or one whose other entries a death move already left, keeps the
        // one-reroute-then-give-up rule: there is no safer ground to walk to.
        SourcePlan approachPlan = ai::PlanGuildOrderSources(bot, itemId, OrderType::Farm, true);
        DropCrossSeaFarmZones(approachPlan.zones);
        bool const sameZoneOnly = approachPlan.zones.size() == 1 &&
            approachPlan.zones.front().zoneId == zoneId;
        size_t const otherPick = sameZoneOnly || approachPlan.zones.empty()
            ? approachPlan.zones.size()
            : DeathMoveZonePick(approachPlan.zones, zoneId, row->deathLeftZones.data(),
                row->deathLeftZoneCount);
        if (sameZoneOnly || approachPlan.zones.empty() || otherPick >= approachPlan.zones.size())
        {
            if (NoteApproachReroute(botGuidLow, itemId, zoneId, deathMapId, deathX, deathY, nowMs))
            {
                TC_LOG_INFO("tortoisebots", "[W9] route-giveup bot={} item={} zone={} deaths={} reason=deaths approach=1",
                    bot->GetName(), itemId, zoneId, row->deathsInZone);
                GiveUpFarmLeg(bot, botGuidLow, itemId);
                return true;
            }
            // The row says why the route changed while the order works; the next
            // arrival clears it.
            NoteFarmReason(botGuidLow, OrderReason::ZoneDeaths);
            // Re-arm the leg on the same zone: the fresh approach starts with the
            // death count and the worked clock cleared and the trip forgotten.
            SetFarmZone(botGuidLow, zoneId, row->farmChance, row->zoneIndex, itemId, zoneId);
            // The row keeps the death count for a same-zone pick, so the
            // re-armed approach clears it deliberately: without this the rule
            // fired every tick and the bot never left the camp.
            ClearFarmRoadDeaths(botGuidLow, zoneId);
            ClearTrip(bot);
            NoteGatherMiss(botGuidLow, itemId);
            TC_LOG_INFO("tortoisebots", "[W9] route-move bot={} item={} zone={} deaths={} reason=deaths approach=1",
                bot->GetName(), itemId, zoneId, row->deathsInZone);
            return true;
        }
        // Fall through to the plan move below: it records this zone as left
        // for deaths and picks another entry, a different approach.
    }
    // Rank by the route the travel pick uses, not by zone level alone: the
    // unranked plan offered Stonetalon's ground under the hostile town guards,
    // SetTarget refused the walk, and every approach verdict re-armed an
    // unreachable zone until the leg gave up (w15 Corin). A zone the bot
    // cannot enter is no death move.
    SourcePlan plan = ai::PlanGuildOrderSources(bot, itemId, OrderType::Farm, true);
    DropCrossSeaFarmZones(plan.zones);
    // A one-zone plan, or no planned zone the bot can reach right now, has no
    // other ground to move to: change the spot cluster instead of ending the
    // leg or re-arming the camp. The spot picker refuses every hunting ground
    // a death on this leg left, so the same zone is farmed elsewhere. An empty
    // plan that still carries a verdict (dangerous, no source) has nowhere to
    // go, and a move would only re-arm a zone the plan does not offer.
    bool const oneZone = plan.zones.size() == 1 && plan.zones.front().zoneId == zoneId;
    bool const keepZone = plan.zones.empty() ? plan.verdict == OrderReason::None : oneZone;
    if (plan.zones.empty() && !keepZone)
        return false;
    auto giveUpForDeaths = [&](char const* cause)
    {
        TC_LOG_INFO("tortoisebots", "[W9] death-zones-exhausted bot={} item={} zone={} deaths={} plan={} cause={} reason=noprogress",
            bot->GetName(), itemId, zoneId, row->deathsInZone, plan.zones.size(), cause);
        GiveUpFarmLeg(bot, botGuidLow, itemId);
    };
    // Remember the zone the deaths move the leg out of before picking, so the
    // next death move cannot walk back into it. A full history cannot promise
    // that any more: the leg ends instead of cycling.
    if (!keepZone && !NoteFarmDeathZone(botGuidLow, itemId, zoneId))
    {
        giveUpForDeaths("history-full");
        return true;
    }
    // The safest zone of the plan the leg has not already left for deaths:
    // lower ground first, and never a zone a death move left before.
    size_t const pick = keepZone ? 0
        : DeathMoveZonePick(plan.zones, zoneId, row->deathLeftZones.data(), row->deathLeftZoneCount);
    if (!keepZone && pick >= plan.zones.size())
    {
        // Every other zone of the plan was left for deaths already: no safer
        // ground is left to walk to, so the leg ends noprogress instead of
        // cycling the same zones for the rest of the order clock.
        giveUpForDeaths("all-left");
        return true;
    }
    uint32_t const nextZone = keepZone ? zoneId : plan.zones[pick].zoneId;
    // The row says why the zone or route changed while the order works; the
    // next arrival clears it.
    NoteFarmReason(botGuidLow, OrderReason::ZoneDeaths);

    // The bot stands beside the nodes that kept it in the ground that killed
    // it: block the local search for one pause so the leg moves on instead of
    // gathering there again. Clear the trip first; it also forgets the
    // per-bot state the block lives in.
    if (nextZone == zoneId)
    {
        // A plan with no other reachable zone cannot move the zone; it changes
        // the spot cluster (the picker's death ground refuses the camp).
        // Reporting that as a zone move ("from=1 to=1") re-armed the same camp
        // every three deaths, so the fresh approach starts with the death
        // count and the worked clock cleared and the trip forgotten.
        SetFarmZone(botGuidLow, zoneId, row->farmChance, row->zoneIndex, itemId, zoneId);
        // Same zone, fresh approach: clear the count deliberately (the row
        // keeps it for a same-zone pick).
        ClearFarmRoadDeaths(botGuidLow, zoneId);
        ClearTrip(bot);
        NoteGatherMiss(botGuidLow, itemId);
        TC_LOG_INFO("tortoisebots", "[W9] route-move bot={} item={} zone={} deaths={} reason=deaths",
            bot->GetName(), itemId, zoneId, row->deathsInZone);
        return true;
    }
    // Moving to another plan zone is the alternate approach: a forced flight
    // to the zone the leg just left must not pull the bot back. The move and
    // its reason go to the store in one write: the row carries why the zone
    // changed and the [W9] zone-move line names it. The old approach verdict
    // dies with the old route, or a return to that zone later would give up
    // on its first approach death.
    ClearApproachReroute(botGuidLow);
    // The bot leaves ground that kept killing it: the next SetTarget must plan
    // a flight to the new zone instead of walking out through the same ambush.
    NoteZoneDeathFlight(botGuidLow, itemId, nextZone, nowMs);
    SetFarmZone(botGuidLow, nextZone, plan.zones[pick].chance, uint32_t(pick), itemId, zoneId,
        OrderReason::ZoneDeaths);
    ClearTrip(bot);
    NoteGatherMiss(botGuidLow, itemId);
    return true;
}

void RestoreLiftedFollow(Player* bot)
{
    if (!bot)
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    {
        std::lock_guard<std::mutex> lock(TripMutex());
        auto const it = LiftedFollow().find(botGuidLow);
        if (it == LiftedFollow().end())
            return;
        std::optional<OrderRecord> const row = tbhost::guild_orders::FindOrder(botGuidLow);
        if (row && !row->cancelled && !IsFinished(row->state))
            return;
        LiftedFollow().erase(it);
    }
    // Outside the lock: adding a strategy runs the engine's own hooks. A bot
    // that left its party for good (a free bot, an alt playing on its own) has
    // a kit of its own now and must not be handed a follow with no master; a
    // bot still in the party, or still bound to a real player the engine keeps
    // after an ungroup, gets the row back.
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!bot->GetGroup() && (!ai || !ai->GetMaster()))
        return;
    if (ai && !ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT))
        ai->ChangeStrategy("+follow", BotState::BOT_STATE_NON_COMBAT);
}

void ForgetTrip(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    {
        std::lock_guard<std::mutex> lock(TripMutex());
        Trips().erase(botGuidLow);
        GainBaselines().erase(botGuidLow);
        LiftedFollow().erase(botGuidLow);
    }
    ClearApproachReroute(botGuidLow);
    ClearZoneDeathFlight(botGuidLow);
}

} // namespace guild_order_farm
} // namespace tbhost
