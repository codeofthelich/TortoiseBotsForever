// ForeverCore side of the both-core helpers of the travel slice W4, round A1 (the node graph: TravelNode.cpp).
// Turtle side: ai/cmangos-compat-wl4n.h (same names and signatures; each is the call the file always made, or the answer that
// leaves the Turtle behaviour untouched). Both are found through ai/playerbot/TbCompatWL4n.h (`__has_include`).
//
// Round A2 owns the WL4 pair (the destination table, zone levels); this is A1's own pair so the two rounds never edit one file.
// The area-trigger entry helpers TravelNode.cpp uses are the W1 pair's (AreaTriggerAtCompat and friends in TbCompat_W1.h).
// Notes: forever/docs/W4-A1-NOTES.md.
#pragma once

#include <memory>
#include <string>

#include "MMapManager.h" // MMapManager: the navmesh and per-tile probe of the generator
#include "host/travel/TbTravelNodeCore.h" // tbhost::travel::NavMeshTileLoaded: the probe (detour tile indices, 64x64 guard)
#include "host/TbWorldQueryHelpers.h" // WorldQueryCompat: the single-table SELECT guard (backticked table and column names)
#include "host/TbQuestLogHelpers.h" // LegacyFormatW3: printf formatting for the saver's INSERT/UPDATE statements
#include "host/TbTravelHelpers.h" // CreatureLevelMaxWL4: the classic creature level (round A2)
// W5T: the travel graph's flight and transport legs board through the W5 host seams.
#include "host/TbHostTaxi.h"
#include "host/TbHostTransport.h"
#include "playerbot/policy/travel/CreatureLevelPolicy.h"
// The per-link flight decision (known ends, fare, faction, classic maps).
#include "playerbot/policy/travel/TaxiChoicePolicy.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h"
#include "playerbot/policy/travel/TravelGraphPolicy.h"
// The old size format of a log line (T `SIZEFMTD`, shared/Util.h). ForeverCore logs through a printf Format, so the size_t
// conversion is the same one.
#ifndef SIZEFMTD
#define SIZEFMTD "%zu"
#endif

// ===============================================================================================================
// THE NODE STORE (TravelNodeMap::loadNodeStore, saveNodeStore)
// ===============================================================================================================
// A read of ai_playerbot_travelnode, _link or _path. The guard first asks information_schema whether the table and every column
// the query names exist: ForeverCore's connection ABORTS THE SERVER on a missing table or column (MySQLConnection.cpp:703-705),
// Turtle logs and answers null. A missing table therefore reads as "no rows" here (schemaMissing), which is what the loader
// already handles: the travel graph stays empty and travel does nothing.
inline QueryResult TravelNodeQueryCompat(char const* sql, bool* schemaMissing = nullptr)
{
    return WorldQueryCompat(sql, schemaMissing);
}

// A server set up without the module's SQL has no travel tables, so the first-start generation could never save its graph.
// When generation is on, the loader creates the three empty tables first (the same statements forever/sql/world ships).
inline void TravelNodeEnsureTablesCompat()
{
    static char const* const statements[] = {
        "CREATE TABLE IF NOT EXISTS `ai_playerbot_travelnode` ( `id` mediumint unsigned NOT NULL, `name` varchar(1024) NOT NULL, `map_id` mediumint unsigned NOT NULL, `x` float NOT NULL, `y` float NOT NULL, `z` float NOT NULL, `linked` tinyint unsigned NOT NULL DEFAULT 0, PRIMARY KEY (`id`) ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb3;",
        "CREATE TABLE IF NOT EXISTS `ai_playerbot_travelnode_link` ( `node_id` mediumint unsigned NOT NULL, `to_node_id` mediumint unsigned NOT NULL, `type` tinyint unsigned NOT NULL DEFAULT 0, `object` bigint unsigned NOT NULL DEFAULT 0, `distance` float NOT NULL DEFAULT 0, `swim_distance` float NOT NULL DEFAULT 0, `extra_cost` float NOT NULL DEFAULT 0, `calculated` tinyint unsigned NOT NULL DEFAULT 0, `max_creature_0` tinyint unsigned NOT NULL DEFAULT 0, `max_creature_1` tinyint unsigned NOT NULL DEFAULT 0, `max_creature_2` tinyint unsigned NOT NULL DEFAULT 0, PRIMARY KEY (`node_id`, `to_node_id`) ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb3;",
        "CREATE TABLE IF NOT EXISTS `ai_playerbot_travelnode_path` ( `node_id` mediumint unsigned NOT NULL, `to_node_id` mediumint unsigned NOT NULL, `nr` mediumint unsigned NOT NULL, `map_id` mediumint unsigned NOT NULL, `x` float NOT NULL, `y` float NOT NULL, `z` float NOT NULL, PRIMARY KEY (`node_id`, `to_node_id`, `nr`) ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb3;",
    };
    for (char const* statement : statements)
        WorldDatabase.DirectExecute(statement);
}

// Are the three travel-node tables, with every column the saver writes, there? Asked once before the first write: a statement
// naming a missing table or column aborts ForeverCore (the same rule WorldQueryCompat follows for reads), so the save is skipped
// with one line instead (does less; the graph in memory is unaffected).
inline bool TravelNodeStoreWritableCompat()
{
    return WorldSchemaHasCompat("ai_playerbot_travelnode", { "id", "name", "map_id", "x", "y", "z", "linked" }) &&
        WorldSchemaHasCompat("ai_playerbot_travelnode_link",
            { "node_id", "to_node_id", "type", "object", "distance", "swim_distance", "extra_cost", "calculated",
              "max_creature_0", "max_creature_1", "max_creature_2" }) &&
        WorldSchemaHasCompat("ai_playerbot_travelnode_path", { "node_id", "to_node_id", "nr", "map_id", "x", "y", "z" });
}

// The saver's one transaction. The save writes a whole graph (hundreds of thousands of path rows): as autocommit statements that
// is an hour-class stall on the world thread, and a crash between the DELETEs and the last INSERT leaves empty tables. So the
// DELETEs and every INSERT are appended to one transaction (TravelDbBeginCompat) that commits on the calling thread when the
// saver is done (TravelDbCommitCompat): the tables hold the old graph or the whole new one.
inline WorldDatabaseTransaction& TravelNodeTransactionCompat()
{
    static WorldDatabaseTransaction transaction;
    return transaction;
}

inline void TravelDbBeginCompat()
{
    TravelNodeTransactionCompat() = WorldDatabase.BeginTransaction();
}

inline void TravelDbCommitCompat()
{
    WorldDatabaseTransaction& transaction = TravelNodeTransactionCompat();
    if (!transaction)
        return;

    WorldDatabase.DirectCommitTransaction(transaction);
    transaction.reset();
}

// One write of the saver (after TravelNodeStoreWritableCompat): printf formats (the Turtle rules) sent as text, because
// ForeverCore's PExecute takes `{}` formats and would silently drop the arguments. Inside the saver's transaction it is appended to
// it; outside one it is a DirectExecute on the calling thread. THE raw statements of this pair, named in
// tools/test_forever_no_direct_queries.py with their count.
template <class... Args>
inline void TravelNodeExecuteCompat(char const* format, Args... args)
{
    std::string const sql = LegacyFormatW3(format, args...);
    WorldDatabaseTransaction& transaction = TravelNodeTransactionCompat();
    if (transaction)
        transaction->Append(sql.c_str());
    else
        WorldDatabase.DirectExecute(sql.c_str());
}

// ===============================================================================================================
// THE GENERATOR'S PASSES (generateWalkPaths, generateHelperNodes, removeUselessPaths, calculatePathCosts)
// ===============================================================================================================
// May the per-map passes of the node generator run on worker threads? On Turtle they always did (std::async), and the navmesh
// calls are safe there. On ForeverCore a PathGenerator must query its map on that map's update thread (PathGenerator.h: the
// closed-door and liquid checks read the map's game objects), so every pass runs on the calling (world) thread: false. The
// graph is generated in the generation boot only (decision D3), so nothing waits on a server with players.
inline bool TravelGenParallelCompat()
{
    return false;
}

// Load the map data under one grid of a map, the way the core loads it when an object is added to that grid
// (Map::EnsureGridCreated, Map.cpp:302-303: TerrainInfo::LoadMapAndVMap + LoadMMap). ForeverCore loads it per instance id.
// Used by the generation boot (round B) for the far ends of the paths it builds: PathGenerator needs the navmesh tile and the
// terrain grid of both ends. False when the map has no terrain (the caller does less: no path from that tile).
inline bool MmapTileLoadCompat(uint32 mapId, uint32 instanceId, int x, int y)
{
    std::shared_ptr<TerrainInfo> terrain = TerrainMgr::Instance().LoadTerrain(mapId);
    if (!terrain)
        return false;

    terrain->LoadMapAndVMap(x, y);
    terrain->LoadMMap(instanceId, x, y);
    return true;
}

// ===============================================================================================================
// THE LINK TYPES THE ROUTE MAY USE (TravelNodePath::getCost, the A* of TravelNodeMap::getRoute)
// ===============================================================================================================
// `pathType` is TravelNodePathType as its number (0 none, 1 walk, 2 areaTrigger, 3 transport, 4 flightPath, 5 teleportSpell,
// 6 staticPortal). On ForeverCore every known type is a route candidate (ai::travel_graph::LinkUsableOnForever): flights
// board through tbhost::taxi::Fly, rides through tbhost::ride, area triggers only when their record, map, conditions and
// tram rule pass, teleport spells only when the bot can cast them, and static portals through the core's typed game-object
// use. Those per-bot checks live in TravelNodePath::getCost; reachability (TravelNode::getNodeMap) and the map transfers
// (TravelMgr::LoadMapTransfers) ask the bot-less type rule. On Turtle every type stays usable, as it always was.
inline bool TravelLinkUsableCompat(uint8 pathType)
{
    return ai::travel_graph::LinkUsableOnForever(pathType);
}

// May the loader keep a link of an unknown or invalid type (0 or past static portal)? ForeverCore refuses it when the graph is built
// (counted, one log line), so no route and no map transfer can come from it. Turtle loads its rows as it always did.
inline bool TravelLoaderChecksLinkTypeCompat()
{
    return true;
}

// May the loader keep a walk link that joins two maps, or whose path runs through a point on another map? A walk is costed as
// `distance` yards on foot, so such a row (one bad row from the generator is enough) would leave the bot standing at the node: ForeverCore
// skips it, one log line counts them. Turtle loads its rows as it always did.
inline bool TravelLoaderChecksWalkMapsCompat()
{
    return true;
}

// The Deeprun Tram exit: a TeleportTo outside the logged rescue, which decision D4 does not allow. Off until W5 brings the transport
// legs (and with them a way into the tram); a free bot already inside is left to the host's stuck rescue. Turtle keeps the exit.
inline bool TravelTramExitAllowedCompat()
{
    return false;
}

// The A* adds the hearthstone edge and the class-teleport edges for a bot that can take them (their baseline minute and
// (10 - deaths) minute costs), and spellcaster portals are clicked through the core's typed game-object use.
inline bool TravelTeleportLinksCompat()
{
    return true;
}

// ===============================================================================================================
// AREA TRIGGERS (TravelCostContext::canUseAreaTrigger, getAreaTriggerId, LeaveDeeprunTram)
// ===============================================================================================================
// The box centre an area trigger teleport is used from: T `box_x/box_y/box_z`, F the DBC `Pos` (DB2Structure.h:166).
inline void AreaTriggerBoxPosCompat(AreaTriggerEntry const* entry, float& x, float& y, float& z)
{
    x = entry ? entry->Pos.X : 0.0f;
    y = entry ? entry->Pos.Y : 0.0f;
    z = entry ? entry->Pos.Z : 0.0f;
}

// Does the DBC know this area trigger id? ForeverCore's teleport needs both this entry and the world DB's
// areatrigger_teleport row (ObjectMgr::GetAreaTrigger). The bot's own conditions are asked at planning time in
// TravelCostContext::canUseAreaTrigger (CONDITION_SOURCE_TYPE_AREATRIGGER_CLIENT_TRIGGERED, the source the core checks
// when the bot crosses the trigger). Turtle keeps the legacy teleport-record lookup of the path code.
inline bool AreaTriggerKnownCompat(uint32 id)
{
    return sAreaTriggerStore.LookupEntry(id) != nullptr;
}

// Whether a position is inside an area trigger's zone. ForeverCore has no static zone test for a DBC AreaTriggerEntry (the
// check lives in the world-thread handler), so a trigger is not treated as being at the point: the path keeps walking and the
// core teleports the bot when it crosses the trigger (does less). Turtle keeps the legacy test.
inline bool AreaTriggerZoneContainsCompat(AreaTriggerEntry const* /*entry*/, uint32 /*mapId*/, float /*x*/, float /*y*/, float /*z*/, float /*radius*/)
{
    return false;
}

// ===============================================================================================================
// CREATURES AND THEIR SPAWNS (TravelNodePath::calculateCost, generateNpcNodes, generateStartNodes)
// ===============================================================================================================
// The entry of a spawn: T `creature_id[0]`, F SpawnData::id (SpawnData.h:135).
inline uint32 SpawnEntryCompat(CreatureData const& data) { return data.id; }

// The template's fields the node generator names: T `entry/name/npc_flags/rank`, F `Entry/Name/npcflag/Classification`.
inline uint32 CreatureTemplateEntryCompat(CreatureTemplate const* info) { return info->Entry; }
inline std::string CreatureTemplateNameCompat(CreatureTemplate const* info) { return info->Name; }
inline uint64 CreatureTemplateNpcFlagsCompat(CreatureTemplate const* info) { return info->npcflag; }
inline uint32 CreatureTemplateRankCompat(CreatureTemplate const* info) { return uint32(info->Classification); }
// The highest level of the template, for the creature scan of a link's cost (max_creature_0..2). ForeverCore has no template level:
// the classic level of the entry is the helper A2 merged (CreatureLevelMaxWL4 = `creature_classic_level`). An entry without a row is
// not rated (0: it adds no threat reading; the unknown level of the destination rules, kUnknown, must never reach a link's cost).
// A constant 0 here stored 0,0,0 on every link and made the creature cost modifier always 1 (a level-5 bot routed through a level-50
// camp as through an empty road).
inline uint32 CreatureTemplateMaxLevelCompat(CreatureTemplate const* info)
{
    return info ? ai::travel_level::ThreatLevelOf(CreatureLevelMaxWL4(info->Entry)) : 0u;
}

// The NPC service flags of a template. T `UNIT_NPC_FLAG_SPIRITHEALER/SPIRITGUIDE` (0x20/0x40), F `UNIT_NPC_FLAG_SPIRIT_HEALER`
// (0x4000) and no guide flag at all.
inline bool NpcFlagIsInnkeeperCompat(uint64 flags) { return (flags & UNIT_NPC_FLAG_INNKEEPER) != 0; }
inline bool NpcFlagIsFlightMasterCompat(uint64 flags) { return (flags & UNIT_NPC_FLAG_FLIGHTMASTER) != 0; }
inline bool NpcFlagIsSpiritHealerCompat(uint64 flags) { return (flags & UNIT_NPC_FLAG_SPIRIT_HEALER) != 0; }
inline bool NpcFlagIsSpiritGuideCompat(uint64 /*flags*/) { return false; }

// ===============================================================================================================
// GAME OBJECTS (the static portal and transport generators)
// ===============================================================================================================
// Whether a static portal may be used by this bot: T reads the template's faction, F's GameObjectTemplate has no faction.
// The planner only checks that the object is still a spellcaster; the core's interaction and use handlers refuse a bot that
// may not click it, and the move fails then. Turtle keeps the legacy faction check.
inline bool GameObjectFactionAllowsCompat(GameObjectTemplate const* /*data*/, Player* /*bot*/) { return true; }

// The spell of a GAMEOBJECT_TYPE_SPELLCASTER: T `spellcaster.spellId`, F `spellCaster.spell` (GameObjectData.h:412).
inline uint32 GameObjectSpellcasterSpellCompat(GameObjectTemplate const* data) { return data->spellCaster.spell; }

// The taxi path of a transport game object: T `moTransport.taxiPathId`, F `moTransport.taxiPathID` (GameObjectData.h:349).
inline uint32 GameObjectMoTransportTaxiPathCompat(GameObjectTemplate const* data) { return data->moTransport.taxiPathID; }

// The landing position of a spell: T `GetSpellTargetPosition(id)` (the first effect), F takes the effect index too
// (SpellMgr.h:695); effect 0 is the one the legacy call answered.
inline SpellTargetPosition const* SpellTargetPositionCompat(uint32 spellId)
{
    return sSpellMgr->GetSpellTargetPosition(spellId, EFFECT_0);
}

// ===============================================================================================================
// TAXI TABLES (getCost, getPrice, generateTaxiPaths)
// ===============================================================================================================
inline uint32 TaxiPathFromCompat(TaxiPathEntry const* path) { return path->FromTaxiNode; }
inline uint32 TaxiPathToCompat(TaxiPathEntry const* path) { return path->ToTaxiNode; }
inline uint32 TaxiPathPriceCompat(TaxiPathEntry const* path) { return path->Cost; }
inline uint32 TaxiNodeMapIdCompat(TaxiNodesEntry const* node) { return node->ContinentID; }
inline float TaxiNodeXCompat(TaxiNodesEntry const* node) { return node->Pos.X; }
inline float TaxiNodeYCompat(TaxiNodesEntry const* node) { return node->Pos.Y; }
inline float TaxiNodeZCompat(TaxiNodesEntry const* node) { return node->Pos.Z; }
inline bool PlayerTaxiMaskKnowsCompat(Player* bot, uint32 node) { return bot->m_taxi.IsTaximaskNodeKnown(node); }
// F's path node list is a vector of pointers (DB2Stores.h:375), T's a Path of values.
inline uint32 TaxiPathNodeMapIdCompat(TaxiPathNodeList const& nodes, std::size_t i) { return nodes[i]->ContinentID; }
inline float TaxiPathNodeXCompat(TaxiPathNodeList const& nodes, std::size_t i) { return nodes[i]->Loc.X; }
inline float TaxiPathNodeYCompat(TaxiPathNodeList const& nodes, std::size_t i) { return nodes[i]->Loc.Y; }
inline float TaxiPathNodeZCompat(TaxiPathNodeList const& nodes, std::size_t i) { return nodes[i]->Loc.Z; }
inline uint32 TaxiPathNodeDelayCompat(TaxiPathNodeList const& nodes, std::size_t i) { return nodes[i]->Delay; }
// A path that skips a point number leaves a null slot: sTaxiPathNodesByPath is resized by the
// table's path length and filled at the node's own index (DB2Stores.cpp:1638-1642).
inline bool TaxiPathNodePresentCompat(TaxiPathNodeList const& nodes, std::size_t i) { return i < nodes.size() && nodes[i] != nullptr; }
// ===============================================================================================================
// W5T: THE PER-LINK CHECKS AND THE EXECUTOR (TravelNodePath::getCost, MovementAction::UseTaxi/UseTransport)
// ===============================================================================================================
class PlayerbotAI;

// A stored flight link may carry this bot when it knows the destination and can pay the fare; the departure node need not be
// known (the executor learns it from the flight master), while both factions and the classic maps are still checked. The
// fare is the path's own price, like the legacy check below it in getCost. A refused link costs -1 and the A* routes around
// it (cannot: travel).
inline bool TravelFlightLinkUsableCompat(Player* bot, TaxiPathEntry const* taxiPath, uint32 cGold)
{
    if (!bot || !taxiPath)
        return false;
    uint32 const fromId = TaxiPathFromCompat(taxiPath);
    uint32 const toId = TaxiPathToCompat(taxiPath);
    TaxiNodesEntry const* fromNode = sTaxiNodesStore.LookupEntry(fromId);
    TaxiNodesEntry const* toNode = sTaxiNodesStore.LookupEntry(toId);
    bool const cheater = bot->isTaxiCheater();
    uint32 const teamIdx = bot->GetTeam() == ALLIANCE ? 1 : 0;
    ai::FlightLinkAccess access;
    access.toKnown = cheater || PlayerTaxiMaskKnowsCompat(bot, toId);
    access.fareCopper = TaxiPathPriceCompat(taxiPath);
    access.botMoneyCopper = cGold;
    access.fromFactionOk = fromNode && fromNode->MountCreatureID[teamIdx] != 0;
    access.toFactionOk = toNode && toNode->MountCreatureID[teamIdx] != 0;
    access.fromClassic = fromNode && ai::IsClassicContinentMap(TaxiNodeMapIdCompat(fromNode));
    access.toClassic = toNode && ai::IsClassicContinentMap(TaxiNodeMapIdCompat(toNode));
    return ai::DecideFlightLinkUsable(access).action == ai::TaxiChoiceResult::Fly;
}

// Boards a graph flight leg through the W5 host seam: learn the master's node when it is new (the legacy executor
// learns it too), then fly the core's own ActivateTaxi path. Never instant flight or teleport: the bot flies for real
// and TickLandingWatch logs the landing. Always handled here, so the legacy body below never runs on ForeverCore.
// False is the refusal (unknown node, fare, the master out of reach): the move fails and the travel layer drops the
// target (cannot: travel).
inline bool TravelTaxiFlyCompat(PlayerbotAI* ai, uint32 pathId, bool* handled)
{
    if (handled)
        *handled = true;
    Player* bot = ai ? ai->GetBot() : nullptr;
    TaxiPathEntry const* taxiPath = bot ? sTaxiPathStore.LookupEntry(pathId) : nullptr;
    if (!taxiPath)
        return false;
    Creature* npc = tbhost::taxi::NearestFlightMaster(bot);
    if (!npc)
        return false;
    uint32 const nodeId = tbhost::taxi::NodeOfFlightMaster(bot, npc);
    if (nodeId && !bot->isTaxiCheater() && !PlayerTaxiMaskKnowsCompat(bot, nodeId))
        tbhost::taxi::Learn(bot, npc);
    std::string fail;
    return tbhost::taxi::Fly(bot, npc, TaxiPathToCompat(taxiPath), &fail);
}

// Arms a graph transport leg (boat, zeppelin, tram) through the W5 host seam: the engine tick boards the stopped
// transport where it stands, rides it and leaves at the destination dock (walk on, board where it stands). Always
// returns false: the bot waits at the dock while TickRide works, so no call site may read this as boarded, and no
// legacy teleport ever runs for the wait (TravelTransportTeleportCompat). A refused StartRide is the host's own
// [W5] ride-refused line; the bot keeps waiting (cannot: travel, never a silent success).
inline bool TravelRideBoardCompat(PlayerbotAI* ai, uint32 entry, bool* handled)
{
    if (handled)
        *handled = true;
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !entry || tbhost::ride::IsOnBoard(bot))
        return false;
    std::string fail;
    tbhost::ride::StartRide(bot, entry, &fail);
    return false;
}

// The legacy executor teleports a waiting bot to the far dock (TransportTeleportType 2). On ForeverCore the bot rides
// instead, so that teleport never runs in travel. Turtle keeps it.
inline bool TravelTransportTeleportCompat()
{
    return false;
}

// ===============================================================================================================
// THE START POSITION OF A RACE AND CLASS (generateStartNodes)
// ===============================================================================================================
// T `mapId/positionX/positionY/positionZ/orientation`, F PlayerInfo::createPosition.Loc (ObjectMgr.h:704-712).
inline uint32 PlayerInfoMapIdCompat(PlayerInfo const* info) { return info->createPosition.Loc.GetMapId(); }
inline float PlayerInfoXCompat(PlayerInfo const* info) { return info->createPosition.Loc.GetPositionX(); }
inline float PlayerInfoYCompat(PlayerInfo const* info) { return info->createPosition.Loc.GetPositionY(); }
inline float PlayerInfoZCompat(PlayerInfo const* info) { return info->createPosition.Loc.GetPositionZ(); }
inline float PlayerInfoOrientationCompat(PlayerInfo const* info) { return info->createPosition.Loc.GetOrientation(); }

// ===============================================================================================================
// THE FIGHT GATES OF THE DUNGEON-FOLLOW HOLD (TravelPath::ClipBeforePack) AND THE STACK DISTANCES
// ===============================================================================================================
// Can this creature start a fight with `target`: T CanInitiateAttack(), F CanStartAttack (Creature.h:334), each core's own rule.
inline bool CreatureCanInitiateAttackCompat(Creature* creature, Unit* target) { return creature->CanStartAttack(target, false); }

// The combat reach of `from` against `to`: T takes the target (and the extra flags), F reads the unit's own reach (Unit.h).
inline float CombatReachToCompat(Unit* from, Unit* /*to*/) { return from->GetCombatReach(); }

// ===============================================================================================================
// THE GENERATOR'S NAVMESH SEARCHES (TravelNode.cpp's first-boot walk linking, WorldPosition::isMmapLoaded)
// ===============================================================================================================
// One map's navmesh for the generator's own Detour queries, held under the navmesh read lock: no tile load or unload can
// change the mesh while a query runs, and the query is the calling thread's own (the query MMapManager hands out per
// instance is shared and not thread-safe, MMapManager.h:69-71). GetNavMesh (MMapManager.h:72) answers null until the map's
// mesh data exists, which the caller's tile load creates.
class TravelGenNavMeshCompat
{
public:
    TravelGenNavMeshCompat(uint32 mapId, uint32 instanceId)
    {
        MMAP::MMapManager* mmap = MMAP::MMapManager::instance();
        _mesh = mmap ? mmap->GetNavMesh(mapId, instanceId) : nullptr;
        _ready = _mesh && dtStatusSucceed(_query.init(_mesh, kMaxNodes));
    }

    bool Ready() const { return _ready; }
    dtNavMesh* Mesh() const { return _mesh; }
    dtNavMeshQuery const* Query() const { return &_query; }

private:
    // The core's own instance query node pool (MMapManager.cpp:39: long bot routes ran out at 1024).
    static constexpr int kMaxNodes = 8192;
    // The documented pattern for a search off a map-update thread (MMapManager.h:107-112): the thread flag, then the
    // shared tile lock for the whole search.
    MMAP::ScopedThreadNavMeshQuery _threadQuery;
    MMAP::NavMeshReadLock _lock;
    dtNavMesh* _mesh = nullptr;
    dtNavMeshQuery _query;
    bool _ready = false;
};

// Is the navmesh tile of this grid loaded? The mesh existing is not enough: loadMapAndVMap skips a tile whose probe answers
// yes (WorldPosition.cpp), and a Detour query over a missing tile finds no polygon.
inline bool NavMeshTileLoadedCompat(uint32 mapId, uint32 instanceId, int gridX, int gridY,
    float pointX, float pointY, float pointZ)
{
    return tbhost::travel::NavMeshTileLoaded(mapId, instanceId, gridX, gridY, pointX, pointY, pointZ);
}
