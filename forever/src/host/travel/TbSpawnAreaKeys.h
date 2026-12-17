#pragma once

// A gather spawn's area, read from the terrain once and kept (review of 64145bd1f, high). The background node search
// never reads the terrain: the core frees unreferenced terrain grids on the world thread (TerrainMgr::Update, after the
// map threads have joined), so a read from a worker thread could use a grid being freed. A bot's own update runs on a
// map thread, which never overlaps that cleanup: the area key is read there, kept per spawn for the life of the server
// (spawns are static, owned by TravelMgr), and the worker judges a spawn only through its kept key
// (TbGatherTripPlan.h kGatherAreaMissMax and ReaskAfterAreaFill). The read happens only where the bot's own map has the
// spawn's grid loaded (review of 789d83666): no terrain file is loaded on the bot's thread, and the kept area is the
// loaded tile's real one, WMO included (TbGatherTripPlan.h AreaReadAllowed).

#include "playerbot/WorldPosition.h"

#include <cstdint>

class Map;
class Player;
class PlayerbotAI;

namespace tbhost
{
namespace travel
{

// A copy of a spawn's position whose area is the kept key: GetArea, GetAreaLevel and the level/area rules built on them
// read no terrain through it.
class KeptAreaPosition : public ai::WorldPosition
{
public:
    KeptAreaPosition(ai::WorldPosition const& spawn, uint16_t areaKey) : ai::WorldPosition(spawn), _areaKey(areaKey) {}
    uint16 getAreaFlag() const override { return _areaKey; }

private:
    uint16_t _areaKey;
};

// The kept key of a spawn, if any. Any thread.
bool KeptAreaKey(ai::WorldPosition const* spawn, uint16_t& key);

// Reads the spawn's area and keeps it, only where the bot's own map has the spawn's grid loaded (review of 789d83666):
// a loaded map grid holds its terrain tile, map and vmap, so the read loads no file (TerrainInfo::GetGrid would, on
// this thread) and sees the WMO area (TerrainInfo::GetAreaId asks the vmap before it loads a missing tile, so a cold
// read could keep the outdoor area for good). Returns false, keeping nothing, anywhere else: the spawn stays missing
// and a later collection reads it once a bot or player has its grid loaded. A bot's update thread only, never a worker.
bool KeepAreaKey(ai::WorldPosition const* spawn, Map const* botMap, uint16_t& key);

// The spawn with its kept area, reading and keeping it first when there is none and its grid is loaded. With neither,
// the area is unknown (key 0, not kept): the level and zone rules treat an unknown area as passing, as they do for
// any point without one. The node search proposes only spawns with a kept key, so a trip normally has one. A bot's
// update thread only.
KeptAreaPosition SpawnWithKeptArea(ai::WorldPosition const* spawn, Map const* botMap);

// A node of game-object entry `goEntry` stands at `spawn`: one in the bot's sight list is within the spot radius of that
// spawn itself (TbGatherTripPlan.h NodeStandsAtSpawn), not merely somewhere in sight. A bot's update thread only.
bool GatherNodeStandsAt(PlayerbotAI* ai, uint32_t goEntry, ai::WorldPosition const& spawn);

// The herb or ore spawn at `spawn` can stand right now (issue #1261): nearly every node spawn is pooled, and a pool keeps
// only a few of its members spawned, so most static spawn points of a node are empty at any moment. Live when one of the
// gather spawns at that point is unpooled or its pool has it spawned, and it is not waiting on a respawn timer. Pool and
// respawn state live on the map, not in its grids, so this answers for an unloaded grid too. A point on another map than
// the bot's, or with no gather spawn there, reads live (nothing known). A bot's update thread only.
bool GatherSpawnLive(Player* bot, ai::WorldPosition const& spawn);

// The pick refused this herb or ore spawn (a static TravelMgr spawn) at its route or navmesh gate: keep it in the bot's
// probe slot with every other refusal from here and drop the stored answer, so the next search skips them all before its
// cut (reviews of a592825b0 and 42152385, TbGatherTripPlan.h RefusalsStillHold). A bot's update thread only.
void NoteGatherSpawnUnreachable(PlayerbotAI* ai, Player const* bot, uint32_t purpose, ai::WorldPosition const& spawn);

} // namespace travel
} // namespace tbhost
