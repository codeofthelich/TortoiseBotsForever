#include "host/TbCoreGlue.h"
#include "host/TbPerfGuard.h"
#include "host/travel/TbTravelNodeCore.h"
#include "WorldPosition.h"
#include "GuidPosition.h"
#include "playerbot/PlayerbotAI.h"
#include "playerbot/TravelMgr.h"
#include "TravelNode.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/SwimPathPolicy.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/policy/travel/TownGuardNamePolicy.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h"

#include "Map.h"

#include "World.h"
#include "CellImpl.h"
#include "ObjectAccessor.h"
#include "playerbot/policy/death/SafeRevivePolicy.h"
#include "playerbot/PullAggroEstimatePolicy.h"
#include "Transport.h"

#include "MMapManager.h"
#include "MMapManager.h"
#include "MapDefines.h"
#include "EnumFlag.h"
#include "Optional.h"
#include "PhasingHandler.h"

#include "VMapFactory.h"
#include "VMapManager.h"

#include <numeric>
#include <iomanip>
#include <cstring>
#include <mutex>
#include <unordered_set>

using namespace ai;
using namespace MaNGOS;

// SwimPathPolicy.h keeps the 1.12 liquid numbering; the core numbers the types its own way (ReadLiquid re-encodes).
static_assert(ai::kLiquidNoWater == LIQUID_MAP_NO_WATER && ai::kLiquidAboveWater == LIQUID_MAP_ABOVE_WATER &&
    ai::kLiquidWaterWalk == LIQUID_MAP_WATER_WALK && ai::kLiquidInWater == LIQUID_MAP_IN_WATER &&
    ai::kLiquidUnderWater == LIQUID_MAP_UNDER_WATER,
    "SwimPathPolicy.h liquid states out of step with the core's GridMapDefines.h");
static_assert(ai::kSteepPathNoPath == PATHFIND_NOPATH,
    "SteepSlopePolicy.h NOPATH out of step with the core's PathFinder.h");

namespace
{
    // The liquid types as the module's policies number them (SwimPathPolicy.h, MagmaHazardPolicy.h keep the 1.12
    // numbers); the core numbers them its own way, so a core read is re-encoded here.
    constexpr uint32 kLiquidMagma = 0x01;
    constexpr uint32 kLiquidOcean = 0x02;
    constexpr uint32 kLiquidSlime = 0x04;
    constexpr uint32 kLiquidWater = 0x08;

    static_assert(ai::kLiquidTypeMagma == kLiquidMagma && ai::kLiquidTypeOcean == kLiquidOcean &&
        ai::kLiquidTypeSlime == kLiquidSlime && ai::kLiquidTypeWater == kLiquidWater &&
        ai::kSwimLiquidRequest == 0,
        "SwimPathPolicy.h liquid types out of step with the module's liquid reads");
    constexpr uint32 kLiquidDarkWater = 0x10;
    constexpr uint32 kAllLiquids = kLiquidWater | kLiquidMagma | kLiquidOcean | kLiquidSlime;

    struct LiquidRead
    {
        uint32 typeFlags = 0;
        uint32 entry = 0;
        float level = 0.0f;
        float depthLevel = 0.0f;
    };

    map_liquidHeaderTypeFlags CoreLiquidFlags(uint32 legacy)
    {
        map_liquidHeaderTypeFlags flags = map_liquidHeaderTypeFlags::NoWater;
        if (legacy & kLiquidWater) flags |= map_liquidHeaderTypeFlags::Water;
        if (legacy & kLiquidOcean) flags |= map_liquidHeaderTypeFlags::Ocean;
        if (legacy & kLiquidMagma) flags |= map_liquidHeaderTypeFlags::Magma;
        if (legacy & kLiquidSlime) flags |= map_liquidHeaderTypeFlags::Slime;
        if (legacy & kLiquidDarkWater) flags |= map_liquidHeaderTypeFlags::DarkWater;
        return flags;
    }

    uint32 LegacyLiquidFlags(EnumFlag<map_liquidHeaderTypeFlags> flags)
    {
        uint32 legacy = 0;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Water)) legacy |= kLiquidWater;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Ocean)) legacy |= kLiquidOcean;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Magma)) legacy |= kLiquidMagma;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Slime)) legacy |= kLiquidSlime;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::DarkWater)) legacy |= kLiquidDarkWater;
        return legacy;
    }

    // The liquid at a point. A zero request is "no type filter" (the legacy rule); a non-zero mask filters type by type.
    ZLiquidStatus ReadLiquid(TerrainInfo const* terrain, float x, float y, float z, uint32 request, LiquidRead* data = nullptr)
    {
        Optional<map_liquidHeaderTypeFlags> requested;
        if (request)
            requested = CoreLiquidFlags(request);
        LiquidData out;
        ZLiquidStatus const status = const_cast<TerrainInfo*>(terrain)->GetLiquidStatus(PhasingHandler::GetEmptyPhaseShift(),
            terrain->GetId(), x, y, z, requested, &out);
        if (data)
        {
            data->typeFlags = LegacyLiquidFlags(out.type_flags);
            data->entry = out.entry;
            data->level = out.level;
            data->depthLevel = out.depth_level;
        }
        return status;
    }

    // A creature above normal rank: elite, rare elite, rare, or the boss flag on its base difficulty.
    bool CreatureAboveNormal(CreatureTemplate const* info)
    {
        switch (info->Classification)
        {
            case CreatureClassifications::Elite:
            case CreatureClassifications::RareElite:
            case CreatureClassifications::Obsolete:
            case CreatureClassifications::Rare:
                return true;
            default:
                break;
        }
        CreatureDifficulty const* difficulty = info->GetDifficulty(DIFFICULTY_NONE);
        return difficulty && (difficulty->TypeFlags & CREATURE_TYPE_FLAG_BOSS_MOB) != 0;
    }

    // A tile whose file is missing or unreadable does not appear later in a running server, so a failed (map, x, y) is
    // remembered: the engine asks on every getMap/getHeight/path query. Only the answers that name the FILE are kept;
    // a navmesh library error at that moment is tried again.
    constexpr std::size_t MaxFailedNavTiles = 16384;
    std::mutex failedNavTilesLock;
    std::unordered_set<uint64> failedNavTiles;
    uint64 FailedNavTileKey(uint32 mapId, int x, int y) { return (uint64(mapId) << 32) | (uint64(uint16(x)) << 16) | uint64(uint16(y)); }

    bool NavMeshLoadTile(uint32 mapId, uint32 instanceId, int x, int y)
    {
        uint64 const key = FailedNavTileKey(mapId, x, y);
        {
            std::lock_guard<std::mutex> guard(failedNavTilesLock);
            if (failedNavTiles.count(key))
                return false;
        }

        MMAP::LoadResult const result = MMAP::MMapManager::instance()->loadMap(sWorld->GetDataPath(), mapId, instanceId, x, y);
        if (result == MMAP::LoadResult::Success || result == MMAP::LoadResult::AlreadyLoaded)
        {
            // The first-boot build keeps a bounded working set of the tiles it loads (GenTileScope): no grid owns a tile
            // it asked for, so nothing else would ever unload it. Outside the build both calls do nothing.
            if (result == MMAP::LoadResult::Success)
                tbhost::travel::GenTileOpened(mapId, x, y);
            else
                tbhost::travel::GenTileTouched(mapId, x, y);
            return true;
        }

        if (result == MMAP::LoadResult::FileNotFound || result == MMAP::LoadResult::VersionMismatch || result == MMAP::LoadResult::ReadFromFileFailed)
        {
            std::lock_guard<std::mutex> guard(failedNavTilesLock);
            if (failedNavTiles.size() < MaxFailedNavTiles)
            {
                failedNavTiles.insert(key);
                TC_LOG_DEBUG("tortoisebots", "navmesh tile map {} {},{} not loaded (result {}): not asked again", mapId, x, y, int(result));
            }
        }
        return false;
    }

    dtNavMeshQuery const* NavMeshQuery(uint32 mapId, uint32 instanceId)
    {
        return MMAP::MMapManager::instance()->GetNavMeshQuery(mapId, mapId, instanceId);
    }

    // The core's straight swim answer (SwimPathPolicy.h) for `bot`: every leg of
    // the path in water or ocean (no magma, no slime) at every sample, and in the
    // bot's sight (vmaps and dynamic objects, half a yard up). False for a bot on
    // a transport, out of the world, or on another map than the path.
    bool SwimPathFits(const std::vector<WorldPosition>& path, const Unit* bot)
    {
        if (!bot || dynamic_cast<Transport*>(bot->GetTransport()) || path.size() < 2)
            return false;
        Map* const map = bot->FindMap();
        TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
        if (!terrain)
            return false;
        auto const liquidAt = [terrain](float x, float y, float z, uint32 request, uint32& typeFlags)
        {
            LiquidRead data;
            uint32 const status = static_cast<uint32>(ReadLiquid(terrain, x, y, z, request, &data));
            typeFlags = status != LIQUID_MAP_NO_WATER ? data.typeFlags : 0;
            return status;
        };
        for (size_t i = 1; i < path.size(); ++i)
        {
            WorldPosition const& a = path[i - 1];
            WorldPosition const& b = path[i];
            if (a.GetMapId() != map->GetId() || b.GetMapId() != map->GetId())
                return false;
            if (!ai::SwimLineInWater(a.getX(), a.getY(), a.getZ(), b.getX(), b.getY(), b.getZ(), liquidAt))
                return false;
            if (!map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), a.getX(), a.getY(), a.getZ() + 0.5f,
                    b.getX(), b.getY(), b.getZ() + 0.5f, LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
                return false;
        }
        return true;
    }

    // The map's floor under a point, with the retry of a vmap miss at the full search distance (the route lowering's floor).
    float RouteFloorHeight(Map* map, float x, float y, float z)
    {
        PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
        float height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, DEFAULT_HEIGHT_SEARCH);
        if (height <= INVALID_HEIGHT)
            height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, 10000.0f);
        return height;
    }

    // Lowers a route over deep water to the swim z (SwimPathPolicy.h LowerSwimRoute): the core's navmesh holds deep water on its
    // surface, so a route point over a pool would send the bot walking on top of the water. Only water and ocean count (the swim
    // line's own rule); a point over magma, slime or dry land keeps its z. The bot's collision height sets the float depth, as in
    // the core's own bands. Every point the lowering moved is marked (WorldPosition::swimLowered) for the move dispatch; the knob
    // off keeps today's routes.
    void LowerSwimRouteFor(Unit const* bot, std::vector<WorldPosition>& path)
    {
        if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || dynamic_cast<Transport*>(bot->GetTransport()) || path.empty())
            return;
        Map* const map = bot->FindMap();
        TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
        if (!terrain)
            return;
        auto const levelFloorAt = [map, terrain](float x, float y, float z, float& level, float& floorZ)
        {
            LiquidRead data;
            if (ReadLiquid(terrain, x, y, z, ai::kSwimLiquidRequest, &data) == LIQUID_MAP_NO_WATER)
                return false;
            if (!(data.typeFlags & (ai::kLiquidTypeWater | ai::kLiquidTypeOcean)) ||
                (data.typeFlags & (ai::kLiquidTypeMagma | ai::kLiquidTypeSlime)))
                return false;
            level = data.level;
            floorZ = RouteFloorHeight(map, x, y, z);
            return true;
        };
        std::vector<float> before;
        before.reserve(path.size());
        for (WorldPosition const& p : path)
            before.push_back(p.z);
        ai::LowerSwimRoute(path, levelFloorAt, bot->GetCollisionHeight());
        for (std::size_t i = 0; i < path.size(); ++i)
            path[i].swimLowered = path[i].z != before[i];
    }
}

// The core reads behind the position helpers (WorldPosition.h).
TerrainInfo const* WorldPosition::TerrainOf(Map const* map, uint32 mapId)
{
    if (map)
        return map->GetTerrain();
    static std::mutex lock;
    static std::unordered_map<uint32, std::shared_ptr<TerrainInfo>> kept;
    std::lock_guard<std::mutex> guard(lock);
    std::shared_ptr<TerrainInfo>& slot = kept[mapId];
    if (!slot)
        slot = TerrainMgr::Instance().LoadTerrain(mapId);
    return slot.get();
}

bool WorldPosition::TerrainInWater(TerrainInfo const* terrain, float x, float y, float z)
{
    return const_cast<TerrainInfo*>(terrain)->IsInWater(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), x, y, z);
}

bool WorldPosition::TerrainUnderWater(TerrainInfo const* terrain, float x, float y, float z)
{
    return const_cast<TerrainInfo*>(terrain)->IsUnderWater(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), x, y, z);
}

float WorldPosition::TerrainWaterOrGroundLevel(TerrainInfo const* terrain, float x, float y, float z, float* ground)
{
    return const_cast<TerrainInfo*>(terrain)->GetWaterOrGroundLevel(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), x, y, z, ground);
}

// The bot asks from z + 2 and, when the vmap answers no floor, once more with the infinite range: a bot standing on a
// floor under the terrain surface (a mine mouth, a building) would otherwise read "no height".
float WorldPosition::TerrainHeight(Map* map, float x, float y, float z, float maxSearchDist)
{
    PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
    float height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, maxSearchDist);
    if (height <= INVALID_HEIGHT)
        height = map->GetHeight(phaseShift, x, y, z + 2.0f, true, 10000.0f);
    return height;
}

float WorldPosition::BoundedTerrainHeight(Map* map, float x, float y, float z, float maxSearchDist)
{
    PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
    return map->GetHeight(phaseShift, x, y, z + 2.0f, true, maxSearchDist);
}

bool WorldPosition::ResolveSameLevelFloorHeight(Map* map, float x, float y, float refZ, float& outZ, float maxStepYd)
{
    if (!map || !MaNGOS::IsValidMapCoord(x, y, refZ))
        return false;
    PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
    return ai::ResolveFloorHeightAtLevel(refZ, x, y, outZ,
        [map, &phaseShift](float qx, float qy, float startZ, float maxDist)
        {
            return map->GetHeight(phaseShift, qx, qy, startZ, true, maxDist);
        },
        ai::kFloorSearchHeadroomYd, maxStepYd);
}

bool WorldPosition::MapLineOfSight(Map const* map, float x1, float y1, float z1, float x2, float y2, float z2)
{
    return map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), x1, y1, z1, x2, y2, z2,
        LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
}

bool WorldPosition::MapLineOfSightHit(Map* map, float x1, float y1, float z1, float& x2, float& y2, float& z2)
{
    float hitX = x2, hitY = y2, hitZ = z2;
    bool const hit = map->getObjectHitPos(PhasingHandler::GetEmptyPhaseShift(), x1, y1, z1, x2, y2, z2, hitX, hitY, hitZ, 0.0f);
    if (hit)
    {
        x2 = hitX;
        y2 = hitY;
        z2 = hitZ;
    }
    return hit;
}

uint32 WorldPosition::FirstInstanceId(uint32 mapId)
{
    uint32 instanceId = 0;
    bool found = false;
    sMapMgr->DoForAllMapsWithMapId(mapId, [&](Map* map)
    {
        if (!found)
        {
            instanceId = map->GetInstanceId();
            found = true;
        }
    });
    return instanceId;
}

float WorldPosition::VisibilityDistance(Map const* map, bool overworld)
{
    if (map)
        return map->GetVisibilityRange();
    return sWorld->getFloatConfig(overworld ? CONFIG_MAX_VISIBILITY_DISTANCE_CONTINENT : CONFIG_MAX_VISIBILITY_DISTANCE_INSTANCE);
}

uint16 WorldPosition::AreaKeyAt(uint32 mapId, float x, float y, float z)
{
    return uint16(TerrainMgr::Instance().GetAreaId(PhasingHandler::GetEmptyPhaseShift(), mapId, x, y, z));
}

WorldPosition::WorldPosition(const uint32 mapId, const GuidPosition& guidP, uint32 instanceId)
{
    if (guidP.mapId !=0 || guidP.x != 0 || guidP.y != 0 || guidP.z !=0) {
        set(WorldPosition(guidP.mapId, guidP.x, guidP.y, guidP.z, guidP.o));
        return;
    }

    set(ObjectGuid(guidP), guidP.mapId, instanceId);
 }

void WorldPosition::set(const ObjectGuid& guid, const uint32 mapId, const uint32 instanceId)
{
    switch (guid.GetHigh())
    {
    case HighGuid::Player:
    {
        Player* player = ObjectAccessor::FindPlayer(guid);
        if (player)
        {
            set(player);
            return;
        }
        break;
    }
    case HighGuid::GameObject:
    {
        // A spawn record by a bare guid counter is not derivable from a ForeverCore guid: the spawn id is not the counter.
        // The live map object is: a game object guid built by the map resolves to it while its map holds the object.
        if (Map* map = sMapMgr->FindMap(mapId, instanceId))
        {
            if (GameObject* go = map->GetGameObject(guid))
            {
                set(go);
                return;
            }
        }
        break;
    }
    case HighGuid::Creature:
    {
        setMapId(mapId);
        setX(1); //Pretend to know so map can be loaded.
        if (Map* map = getMap(instanceId))
        {
            Creature* creature = guid.IsPet() ? static_cast<Creature*>(map->GetPet(guid)) : map->GetCreature(guid);
            if (creature)
            {
                set(creature);
                return;
            }
        }
        break;
    }
    case HIGHGUID_TRANSPORT:
    case HighGuid::Transport:
    case HighGuid::Item:
    case HighGuid::Pet:
    case HighGuid::DynamicObject:
    case HighGuid::Corpse:
        set(WorldPosition());
        return;
    }

    set(WorldPosition());
}

WorldPosition::WorldPosition(const std::vector<WorldPosition*>& list, const WorldPositionConst conType)
{
    uint32 size = list.size();
    if (size == 0)
        return;
    else if (size == 1)
        set(*list.front());
    else if (conType == WP_RANDOM)
        set(*list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
        set(std::accumulate(list.begin(), list.end(), WorldPosition(list[0]->GetMapId(), 0, 0, 0, 0), [size](WorldPosition i, WorldPosition* j) {i.x += j->getX() / size; i.y += j->getY() / size; i.z += j->getZ() / size; i.o += j->getO() / size; return i; }));
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(*pos.closestSq(list));
    }
}

WorldPosition::WorldPosition(const std::vector<WorldPosition>& list, const WorldPositionConst conType)
{
    uint32 size = list.size();
    if (size == 0)
        return;
    else if (size == 1)
        set(list.front());
    else if (conType == WP_RANDOM)
        set(list[urand(0, size - 1)]);
    else if (conType == WP_CENTROID)
        set(std::accumulate(list.begin(), list.end(), WorldPosition(list[0].GetMapId(), 0, 0, 0, 0), [size](WorldPosition i, WorldPosition j) {i.x += j.getX() / size; i.y += j.getY() / size; i.z += j.getZ() / size; i.o += j.getO() / size; return i; }));
    else if (conType == WP_MEAN_CENTROID)
    {
        WorldPosition pos = WorldPosition(list, WP_CENTROID);
        set(pos.closestSq(list));
    }
}

float WorldPosition::distance(const WorldPosition& to) const
{
    if(mapId == to.GetMapId())
        return relPoint(to).size();

    //this -> mapTransfer | mapTransfer -> center
    return sTravelMgr.MapTransDistance(*this, to);
};

float WorldPosition::fDist(const WorldPosition& to) const
{
    if (mapId == to.GetMapId())
        return sqrt(sqDistance2d(to));

    //this -> mapTransfer | mapTransfer -> center
    return sTravelMgr.MapTransDistance(*this, to);
};

//When moving from this along list return last point that falls within range.
//Distance is move distance along path.
WorldPosition WorldPosition::lastInRange(const std::vector<WorldPosition>& list, const float minDist, const float maxDist) const
{
    WorldPosition rPoint;

    float startDist = 0.0f;

    //Enter the path at the closest point.
    for (auto& p : list)
    {
        float curDist = distance(p);
        if (startDist < curDist || p == list.front())
            startDist = curDist + 0.1f;
    }

    float totalDist = 0.0f;

    //Follow the path from the last nearest point
    //Return last point in range.
    for (auto& p : list)
    {
        float curDist = distance(p);

        if (totalDist > 0) //We have started the path. Keep counting.
            totalDist += p.distance(*std::prev(&p, 1));

        if (curDist == startDist) //Start the path here.
            totalDist = startDist;

        if (minDist > 0 && totalDist < minDist)
            continue;

        if (maxDist > 0 && totalDist > maxDist)
            continue; //We do not break here because the path may loop back and have a second startDist point.

        rPoint = p;
    }

    return rPoint;
};

//Todo: remove or adjust to above standard.
WorldPosition WorldPosition::firstOutRange(const std::vector<WorldPosition>& list, const float minDist, const float maxDist) const
{
    WorldPosition rPoint;

    for (auto& p : list)
    {
        if (minDist > 0 && distance(p) < minDist)
            return p;

        if (maxDist > 0 && distance(p) > maxDist)
            return p;

        rPoint = p;
    }

    return rPoint;
}

//Returns true if (on the x-y plane) the position is inside the three points.
bool WorldPosition::isInside(const WorldPosition* p1, const WorldPosition* p2, const WorldPosition* p3) const
{
    if (getMapId() != p1->GetMapId() != p2->GetMapId() != p3->GetMapId())
        return false;

    float d1, d2, d3;
    bool has_neg, has_pos;

    d1 = mSign(p1, p2);
    d2 = mSign(p2, p3);
    d3 = mSign(p3, p1);

    has_neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    has_pos = (d1 > 0) || (d2 > 0) || (d3 > 0);

    return !(has_neg && has_pos);
}

void WorldPosition::distancePartition(const std::vector<float>& distanceLimits, WorldPosition* to, std::vector<std::vector<WorldPosition*>>& partitions) const
{
    float dist = distance(*to);

    for (uint8 l = 0; l < distanceLimits.size(); l++)
        if (dist <= distanceLimits[l])
            partitions[l].push_back(to);
}

std::vector<std::vector<WorldPosition*>> WorldPosition::distancePartition(const std::vector<float>& distanceLimits, std::vector<WorldPosition*> points) const
{
    std::vector<std::vector<WorldPosition*>> partitions;

    for (auto lim : distanceLimits)
        partitions.push_back({});

    for (auto& point : points)
    {
        distancePartition(distanceLimits, point, partitions);
    }

    return partitions;
}

std::vector<WorldPosition*> WorldPosition::GetNextPoint(std::vector<WorldPosition*> points, uint32 amount) const {
    std::vector<WorldPosition*> retVec;

    if (points.size() < 2)
    {
        retVec.push_back(points[0]);
        return retVec;
    }

    retVec = points;

    std::vector<uint32> weights;

    std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [this](WorldPosition* point) { return 200000 / (1 + this->distance(*point)); });

    //If any weight is 0 add 1 to all weights.
    for (auto& w : weights)
    {
        if (w > 0)
            continue;

        std::for_each(weights.begin(), weights.end(), [](uint32& d) { d += 1; });
        break;

    }

    std::mt19937 gen(time(0));

    WeightedShuffle(retVec.begin(), retVec.end(), weights.begin(), weights.end(), gen);

    return retVec;
}

std::vector<WorldPosition> WorldPosition::GetNextPoint(std::vector<WorldPosition> points, uint32 amount) const {
    std::vector<WorldPosition> retVec;

    if (points.size() < 2)
    {
        if (points.size() == 1)
            retVec.push_back(points[0]);
        return retVec;
    }

    retVec = points;


    std::vector<uint32> weights;

    //List of weights based on distance (Gausian curve that starts at 100 and lower to 1 at 1000 distance)
    //std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [center](WorldPosition point) { return 1 + 1000 * exp(-1 * pow(point.distance(center) / 400.0, 2)); });

    //List of weights based on distance (Twice the distance = half the weight). Caps out at 200.0000 range.
    std::transform(retVec.begin(), retVec.end(), std::back_inserter(weights), [this](WorldPosition point) { return 200000 / (1 + this->distance(point)); });

    //If any weight is 0 add 1 to all weights.
    for (auto& w : weights)
    {
        if (w > 0)
            continue;

        std::for_each(weights.begin(), weights.end(), [](uint32& d) { d += 1; });
        break;

    }

    std::mt19937 gen(time(0));

    WeightedShuffle(retVec.begin(), retVec.end(), weights.begin(), weights.end(), gen);

    return retVec;
}

bool WorldPosition::IsInStaticLineOfSight(WorldPosition pos, float heightMod) const
{
    if (mapId != pos.mapId)
    {
        return false;
    }

    float srcX = x;
    float srcY = y;
    float srcZ = z + heightMod;
    float dstX = pos.x;
    float dstY = pos.y;
    float dstZ = pos.z + heightMod;

    return VMAP::VMapFactory::createOrGetVMapManager()->isInLineOfSight(mapId, srcX, srcY, srcZ, dstX, dstY, dstZ, VMAP::ModelIgnoreFlags::Nothing);
}

float WorldPosition::projectOnSegment(const WorldPosition& p1, const WorldPosition& p2) const
{
    if (p1.GetMapId() != p2.GetMapId() || p1.GetMapId() != getMapId())
        return 0.0f;

    float dx = p2.x - p1.x;
    float dy = p2.y - p1.y;
    float dz = p2.z - p1.z;

    float lenSq = dx * dx + dy * dy + dz * dz;
    if (lenSq == 0.0f)
        return 0.0f; // p1 and p2 are the same point

    return ((x - p1.x) * dx + (y - p1.y) * dy + (z - p1.z) * dz) / lenSq;
}

G3D::Vector3 WorldPosition::getVector3() const
{
    return G3D::Vector3(x, y, z);
}

std::string WorldPosition::print(uint8 precision, bool onlyXyz) const
{
    std::ostringstream out;

    if (!onlyXyz)
        out << mapId << ";";

    out << std::fixed << std::setprecision(precision);
    out << x;
    out << ';' << y;
    out << ';' << z;

    if (!onlyXyz)
        out << ';' << o;

    return out.str();
}

void WorldPosition::printWKT(const std::vector<WorldPosition>& points, std::ostringstream& out, const uint32 dim, const bool loop)
{
    switch (dim) {
    case 0:
        if(points.size() == 1)
            out << "\"POINT(";
        else
            out << "\"MULTIPOINT(";
        break;
    case 1:
        out << "\"LINESTRING(";
        break;
    case 2:
        out << "\"POLYGON((";
    }

    for (auto& p : points)
        out << p.getDisplayX() << " " << p.getDisplayY() << (!loop && &p == &points.back() ? "" : ",");

    if (loop)
        out << points.front().getDisplayX() << " " << points.front().getDisplayY();

    out << (dim == 2 ? "))\"," : ")\",");
}

WorldPosition WorldPosition::getDisplayLocation() const
{
    WorldPosition mapOffset = sTravelNodeMap.getMapOffset(getMapId());
    return offset(mapOffset);
};

AreaTableEntry const* WorldPosition::GetArea() const
{
    // getAreaFlag returns an area *flag*; GetById expects an area *id*. Handing
    // one to the other returns whatever area happens to carry that number as its
    // id - a position in the Barrens reported "Silverpine Forest". The warning
    // was already written into isEnemyHomeZoneFor below, which works around it,
    // but this function was left as it was and everything else went on using it.
    //
    // What it cost: TravelMgr::IsLocationLevelValid measures a travel point
    // against the level of the area it sits in, so quest turn-ins were being
    // judged by an unrelated zone's level and discarded.
    return sAreaTableStore.LookupEntry(getAreaFlag());
}

bool WorldPosition::isEnemyHomeZoneFor(Team team) const
{
    AreaTableEntry const* area = sAreaTableStore.LookupEntry(getAreaFlag());
    if (!area)
        return false;

    uint32 areaTeam = area->FactionGroupMask;
    if (areaTeam == AREATEAM_NONE && area->ParentAreaID)
        if (AreaTableEntry const* zone = sAreaTableStore.LookupEntry(area->ParentAreaID))
            areaTeam = zone->FactionGroupMask;

    return (areaTeam == AREATEAM_ALLY  && team == HORDE)
        || (areaTeam == AREATEAM_HORDE && team == ALLIANCE);
}

std::once_flag WorldPosition::s_hostileTownOnceFlag;
std::unordered_map<WorldPosition::HostileTownCellKey, std::vector<WorldPosition::HostileTownGuard>, WorldPosition::HostileTownCellKeyHash> WorldPosition::s_hostileTownCells[2];
size_t WorldPosition::s_hostileTownGuards[2] = { 0, 0 };
std::atomic<bool> WorldPosition::s_hostileTownIndexBuilt{ false };
std::once_flag WorldPosition::s_pointDangerOnceFlag;
std::unordered_map<WorldPosition::PointDangerCellKey, std::vector<WorldPosition::PointDangerSpawn>, WorldPosition::PointDangerCellKeyHash> WorldPosition::s_pointDangerCells;

// One-pass build over the static spawn table (~88k rows): template + faction
// lookups only, no world objects, no DB, no map loads. Runs once via call_once
// on the first hostile-town query (creature data is loaded by then); bot AI
// runs on parallel map threads, so no double-checked locking — after the build
// the maps are immutable and queries never take a lock.
void WorldPosition::EnsureHostileTownIndex()
{
    std::call_once(s_hostileTownOnceFlag, []()
    {
        // Build into locals, then move in: readers only ever run after
        // call_once returns, so they see the full index or (before the first
        // build finishes) block inside call_once — never a half-built map.
        std::unordered_map<HostileTownCellKey, std::vector<HostileTownGuard>, HostileTownCellKeyHash> cells[2];
        size_t guards[2] = { 0, 0 };
        struct HostileTownBuildWorker
        {
            std::unordered_map<HostileTownCellKey, std::vector<HostileTownGuard>, HostileTownCellKeyHash>* cells;
            size_t* guards;
            bool operator()(std::pair<ObjectGuid::LowType const, CreatureData> const& dataPair)
            {
                uint32 entry = dataPair.second.id;
                if (!entry)
                    return false;
                WorldPosition const spawnLocation = SpawnLocation(dataPair.second);
                uint32 mapId = spawnLocation.mapId;
                // Open world only: battleground/dungeon sentries (e.g. AV map 30
                // bunkers) are objectives, not towns — indexing them would make
                // bots refuse to assault towers as "hostile towns".
                if (mapId != 0 && mapId != 1)
                    return false;
                CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);
                if (!info || !info->faction)
                    return false;
                // Civilians never guard: excludes vendors/quest NPCs whose name
                // happens to contain a guard word (e.g. Fanny Forgeguard 62463,
                // an Ironforge vendor). Note some "Guard"-labeled quest NPCs ARE
                // civilian-flagged (Guard Parker 464) — they don't aggro, out.
                if ((info->flags_extra & CREATURE_FLAG_EXTRA_CIVILIAN) != 0)
                    return false;
                // Guard identity: CREATURE_FLAG_EXTRA_GUARD bit OR a guard-title
                // name match. The DB is inconsistent: Splintertree 12903, Nijel's
                // 8151, Guard Clarke 934, all Braves/Grunts/Watchers/Elites/
                // Cavalrymen carry 0x80000 (PVP) WITHOUT 0x400, yet kill bots.
                // Titles cover EN + FR/DE/ES client locales. strstr cost is
                // build-time only.
                bool isGuard = (info->flags_extra & CREATURE_FLAG_EXTRA_GUARD) != 0 ||
                    sPlayerbotAIConfig.IsExtraTownGuard(entry);
                if (!isGuard && !info->Name.empty())
                    isGuard = ai::TownGuardNameIsGuardTitle(info->Name.c_str());
                if (!isGuard)
                    return false;
                // Faction routing (data-driven, core IsHostileTo: enemy/friend
                // lists first, then hostile mask). Player templates: 1 = Alliance,
                // 2 = Horde.
                FactionTemplateEntry const* ally = sFactionTemplateStore.LookupEntry(1);
                FactionTemplateEntry const* horde = sFactionTemplateStore.LookupEntry(2);
                FactionTemplateEntry const* guardFaction = info->faction ? sFactionTemplateStore.LookupEntry(info->faction) : nullptr;
                if (!ally || !horde || !guardFaction)
                    return false;
                auto hostileTo = [](FactionTemplateEntry const* guard, FactionTemplateEntry const* player)
                {
                    return guard->IsHostileTo(player);
                };
                // Neutral-town bruisers: guard-bit faction neutral to BOTH baseline
                // templates (Booty Bay 121, Gadgetzan 475, Ratchet 637, Everlook
                // 854 — all our 1 / hostile 8). They kill whoever fights in town
                // regardless of standing, so both teams avoid them unconditionally
                // (query skips the live check for these).
                bool neutralBruiser = !hostileTo(guardFaction, ally) && !hostileTo(guardFaction, horde);
                // Opposing-faction guard: hostile to T, NOT hostile to T's enemy
                // (keeps out monster-team mobs that hate everyone — no town).
                // Faction id stored for the query-time live check (bot hostile to
                // the guard faction via template, at-war or forced-rank).
                bool threatensAlly = hostileTo(guardFaction, ally) && !hostileTo(guardFaction, horde);
                bool threatensHorde = hostileTo(guardFaction, horde) && !hostileTo(guardFaction, ally);
                if (!neutralBruiser && !threatensAlly && !threatensHorde)
                    return false;
                // Query radius is 2D (sqDistance2d at IsValid). Store the exact
                // position so the query does the exact 2D distance check.
                HostileTownCellKey key{ mapId,
                    HostileTownCellCoord(spawnLocation.x),
                    HostileTownCellCoord(spawnLocation.y) };
                auto push = [&](uint32 teamIdx)
                {
                    cells[teamIdx][key].push_back(HostileTownGuard{ spawnLocation.x, spawnLocation.y, info->faction, neutralBruiser });
                    ++guards[teamIdx];
                };
                if (neutralBruiser)
                {
                    push(0);
                    push(1);
                }
                else
                {
                    if (threatensAlly)
                        push(0);
                    if (threatensHorde)
                        push(1);
                }
                return false;
            }
        };
        HostileTownBuildWorker worker{ cells, guards };
        for (auto const& pair : sObjectMgr->GetAllCreatureData())
            if (worker(pair))
                break;
        s_hostileTownCells[0] = std::move(cells[0]);
        s_hostileTownCells[1] = std::move(cells[1]);
        s_hostileTownGuards[0] = guards[0];
        s_hostileTownGuards[1] = guards[1];
        s_hostileTownIndexBuilt.store(true, std::memory_order_release);
    });
}

// One-pass build over the static spawn table (~88k rows): template + faction
// lookups only, no world objects, no DB, no map loads. Runs once via call_once
// on the first point-danger query (creature data is loaded by then); bot AI
// runs on parallel map threads, so no double-checked locking - after the build
// the map is immutable and queries never take a lock.
void WorldPosition::EnsurePointDangerIndex()
{
    std::call_once(s_pointDangerOnceFlag, []()
    {
        std::unordered_map<PointDangerCellKey, std::vector<PointDangerSpawn>, PointDangerCellKeyHash> cells;
        struct PointDangerBuildWorker
        {
            std::unordered_map<PointDangerCellKey, std::vector<PointDangerSpawn>, PointDangerCellKeyHash>* cells;
            bool operator()(std::pair<ObjectGuid::LowType const, CreatureData> const& dataPair)
            {
                uint32 entry = dataPair.second.id;
                if (!entry)
                    return false;
                WorldPosition const spawnLocation = SpawnLocation(dataPair.second);
                uint32 mapId = spawnLocation.mapId;
                if (mapId != 0 && mapId != 1)
                    return false;
                CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate(entry);
                if (!info || (info->flags_extra & CREATURE_FLAG_EXTRA_CIVILIAN) != 0)
                    return false;
                // Invisible triggers never aggro.
                if ((info->flags_extra & CREATURE_FLAG_EXTRA_TRIGGER) != 0)
                    return false;
                if (info->type == CREATURE_TYPE_CRITTER)
                    return false;
                FactionTemplateEntry const* spawnFaction = info->faction ? sFactionTemplateStore.LookupEntry(info->faction) : nullptr;
                if (!spawnFaction)
                    return false;
                FactionTemplateEntry const* ally = sFactionTemplateStore.LookupEntry(1);
                FactionTemplateEntry const* horde = sFactionTemplateStore.LookupEntry(2);
                if (!ally || !horde)
                    return false;
                // Static hostility per side (same reaction the target selection
                // applies): a neutral-to-everyone spawn (wildlife on a neutral
                // template) counts for neither side and never bars a point.
                bool const toAlly = ally->IsHostileTo(spawnFaction);
                bool const toHorde = horde->IsHostileTo(spawnFaction);
                if (!toAlly && !toHorde)
                    return false;
                PointDangerCellKey key{ mapId,
                    PointDangerCellCoord(spawnLocation.x),
                    PointDangerCellCoord(spawnLocation.y) };
                (*cells)[key].push_back(PointDangerSpawn{ spawnLocation.x,
                    spawnLocation.y, toAlly, toHorde, 0,
                    CreatureAboveNormal(info) });
                return false;
            }
        };
        PointDangerBuildWorker worker{ &cells };
        for (auto const& pair : sObjectMgr->GetAllCreatureData())
            if (worker(pair))
                break;
        s_pointDangerCells = std::move(cells);
    });
}

uint32 WorldPosition::getHighestHostileLevelNear(float radius, Team botTeam) const
{
    // O(1)-ish lock-free cell lookup after the one-time build: the query cell
    // + neighbours within radius, exact 2D distance per spawn. Static template
    // reaction only (no reputation traffic, no map loads, no per-query
    // allocation): sub-10 pool bots have no meaningful standings, and the
    // caller only runs this gate for pool bots below level 10.
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return 0;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 minCX = PointDangerCellCoord(x - radius);
    int32 maxCX = PointDangerCellCoord(x + radius);
    int32 minCY = PointDangerCellCoord(y - radius);
    int32 maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    uint32 highest = 0;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                float dx = spawn.x - x;
                float dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                if (spawn.levelMax > highest)
                    highest = spawn.levelMax;
            }
        }
    return highest;
}

uint32 WorldPosition::getHighestHostileEliteLevelNear(float radius, Team botTeam) const
{
    // Same cell walk as getHighestHostileLevelNear, elite spawns only: one
    // extra bool per stored spawn, no second index, no per-query allocation.
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return 0;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 minCX = PointDangerCellCoord(x - radius);
    int32 maxCX = PointDangerCellCoord(x + radius);
    int32 minCY = PointDangerCellCoord(y - radius);
    int32 maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    uint32 highest = 0;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!spawn.elite)
                    continue;
                if (!(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                float dx = spawn.x - x;
                float dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                if (spawn.levelMax > highest)
                    highest = spawn.levelMax;
            }
        }
    return highest;
}
uint32 WorldPosition::getHostileSpawnCountNear(float radius, Team botTeam) const
{
    // Same cell walk as getHighestHostileLevelNear, count instead of level:
    // the revive judge asks whether anything hostile is spawned on a point, not
    // what it is worth.
    if (botTeam != ALLIANCE && botTeam != HORDE)
        return 0;
    EnsurePointDangerIndex();
    bool const isHorde = botTeam == HORDE;
    int32 minCX = PointDangerCellCoord(x - radius);
    int32 maxCX = PointDangerCellCoord(x + radius);
    int32 minCY = PointDangerCellCoord(y - radius);
    int32 maxCY = PointDangerCellCoord(y + radius);
    float const radiusSq = radius * radius;
    uint32 count = 0;
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = s_pointDangerCells.find(PointDangerCellKey{ mapId, cx, cy });
            if (it == s_pointDangerCells.end())
                continue;
            for (auto const& spawn : it->second)
            {
                if (!(isHorde ? spawn.hostileToHorde : spawn.hostileToAlliance))
                    continue;
                float dx = spawn.x - x;
                float dy = spawn.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                ++count;
            }
        }
    return count;
}

// Diagnostics only: 0 until the one-time build completes (callers must check
// IsHostileTownIndexBuilt() first). After the build the maps are immutable, so
// size reads need no lock.
size_t WorldPosition::GetHostileTownIndexCells()
{
    if (!s_hostileTownIndexBuilt.load(std::memory_order_acquire))
        return 0;
    return s_hostileTownCells[0].size() + s_hostileTownCells[1].size();
}

size_t WorldPosition::GetHostileTownIndexGuards()
{
    if (!s_hostileTownIndexBuilt.load(std::memory_order_acquire))
        return 0;
    return s_hostileTownGuards[0] + s_hostileTownGuards[1];
}

bool WorldPosition::isGuardedHostileTownFor(Player const* bot, float radius, bool neutralTowns) const
{
    if (!bot)
        return false;
    FactionTemplateEntry const* botFaction = bot->GetFactionTemplateEntry();
    return IsGuardedHostileTownForFaction(bot->GetTeam(), botFaction ? botFaction->ID : 0, radius, neutralTowns);
}

bool WorldPosition::IsGuardedHostileTownForFaction(Team team, uint32 factionTemplateId, float radius, bool neutralTowns) const
{
    // O(1)-ish lock-free cell lookup after the one-time build: the query cell
    // + neighbours within radius, exact 2D distance per guard, then the
    // hostility check below. No level gate: same-level enemy towns (Lakeshire
    // 55s, Splintertree 40s) kill too. No spawn-table walk, no DB, no map
    // loads, no per-query allocation. Static data only (the index is built
    // once under call_once): safe from a background search.
    if (team != ALLIANCE && team != HORDE)
        return false;
    EnsureHostileTownIndex();
    uint32 teamIdx = HostileTownTeamIndex(team);
    int32 minCX = HostileTownCellCoord(x - radius);
    int32 maxCX = HostileTownCellCoord(x + radius);
    int32 minCY = HostileTownCellCoord(y - radius);
    int32 maxCY = HostileTownCellCoord(y + radius);
    float const radiusSq = radius * radius;
    FactionTemplateEntry const* botFaction = sFactionTemplateStore.LookupEntry(factionTemplateId);
    auto const& cells = s_hostileTownCells[teamIdx];
    for (int32 cx = minCX; cx <= maxCX; ++cx)
        for (int32 cy = minCY; cy <= maxCY; ++cy)
        {
            auto it = cells.find(HostileTownCellKey{ mapId, cx, cy });
            if (it == cells.end())
                continue;
            for (auto const& guard : it->second)
            {
                float dx = guard.x - x;
                float dy = guard.y - y;
                if (dx * dx + dy * dy > radiusSq)
                    continue;
                // Neutral-town bruisers (Booty Bay/Gadgetzan/Ratchet/Everlook)
                // kill whoever fights in town regardless of standing: always
                // guarded inside the radius.
                if (guard.neutralBruiser)
                {
                    if (neutralTowns)
                        return true;
                    continue;
                }
                // Hostile to the bot when the bot's faction template is hostile to
                // the guard's. (The live standing calls the Player version made -
                // forced rank, at war - also answered "guarded", so the answer was
                // always this static one.)
                FactionTemplateEntry const* guardFaction = sFactionTemplateStore.LookupEntry(guard.factionTemplate);
                if (!guardFaction || !botFaction)
                    continue;
                if (!botFaction->IsHostileTo(guardFaction))
                    continue;
                return true;
            }
        }
    return false;
}

std::string WorldPosition::getAreaName(const bool fullName, const bool zoneName) const
{
    if (!isOverworld())
    {
        MapEntry const* map = sMapStore.LookupEntry(getMapId());
        if (map)
        {
            char const* name = map->MapName[LOCALE_enUS];
            return name ? name : "";
        }
    }

    AreaTableEntry const* area = GetArea();

    if (!area)
        return "";

    char const* areaText = area->AreaName[LOCALE_enUS];
    std::string areaName = areaText ? areaText : "";

    if (fullName)
    {
        uint16 zoneId = area->ParentAreaID;

        while (zoneId > 0)
        {
            AreaTableEntry const* parentArea = sAreaTableStore.LookupEntry(zoneId);

            if (!parentArea)
                break;

            char const* parentText = parentArea->AreaName[LOCALE_enUS];
            std::string subAreaName = parentText ? parentText : "";

            if (zoneName)
                areaName = subAreaName;
            else
                areaName = subAreaName + " " + areaName;

            zoneId = parentArea->ParentAreaID;
        }
    }

    return areaName;
}

int32 WorldPosition::getAreaLevel() const
{
    if (mapId == 609)
        return 1;

    if(GetArea())
        return sTravelMgr.GetAreaLevel(GetArea()->ID);

    return 0;
}

bool WorldPosition::HasAreaFlag(const AreaFlags flag) const
{
    AreaTableEntry const* areaEntry = GetArea();
    if (areaEntry)
    {
        if (areaEntry->ParentAreaID)
            areaEntry = sAreaTableStore.LookupEntry(areaEntry->ParentAreaID);

        if (areaEntry && (areaEntry->Flags[0] & uint32(flag)) != 0)
            return true;
    }

    return false;
}

bool WorldPosition::HasFaction(const Team team) const
{
    AreaTableEntry const* areaEntry = GetArea();
    if (areaEntry)
    {
        if (areaEntry->FactionGroupMask == 2 && team == ALLIANCE)
            return true;
        if (areaEntry->FactionGroupMask == 4 && team == HORDE)
            return true;
        if (areaEntry->FactionGroupMask == 6)
            return true;
    }
    return false;
}

std::set<Transport*> WorldPosition::getTransports(uint32 entry)
{
    std::set<Transport*> transports;
    sMapMgr->DoForAllMapsWithMapId(getMapId(), [&](Map* map)
    {
        for (Transport* transport : map->GetTransports())
            if (transport && (!entry || transport->GetEntry() == entry))
                transports.insert(transport);
    });

    if (transports.empty() || !entry) //Elevators&rams
    {
        // gopair->first is a bare spawn id, not an ObjectGuid. Handing it over
        // straight compiled - ObjectGuid has a converting constructor from uint64 -
        // but produced a guid whose high bits are 0 instead of HIGHGUID_GAMEOBJECT,
        // so GetGameObject could never match it and this branch always came back
        // empty. Built properly it needs the entry too, which is gopair->second.id.
        for (auto gopair : getGameObjectsNear(0.0f, entry))
        {
            Map* map = getMap(getFirstInstanceId());
            if (GameObject* go = map ? map->GetGameObjectBySpawnId(gopair->first) : nullptr)
                if (Transport* transport = dynamic_cast<Transport*>(go))
                    transports.insert(transport);
        }
    }

    return transports;
}

void WorldPosition::CalculatePassengerPosition(Transport* transport)
{
    Position const world = transport->GetPositionWithOffset(Position(x, y, z, o));
    x = world.GetPositionX();
    y = world.GetPositionY();
    z = world.GetPositionZ();
    o = world.GetOrientation();
}

void WorldPosition::CalculatePassengerOffset(Transport* transport)
{
    Position const local = transport->GetPositionOffsetTo(Position(x, y, z, o));
    x = local.GetPositionX();
    y = local.GetPositionY();
    z = local.GetPositionZ();
    o = local.GetOrientation();
}

bool WorldPosition::isOnTransport(Transport* transport)
{
    if (!transport)
        return false;

    WorldPosition trans(transport);

    if (distance(trans) > 40.0f)
        return false;

    WorldPosition below(*this);

    below.setZ(below.getZ() - 5.0f);

    bool result0 = VMAP::VMapFactory::createOrGetVMapManager()->getObjectHitPos(mapId, x, y, z + 0.5f, below.getX(), below.getY(), below.getZ(), below.x, below.y, below.z, 0.0f);

    if (result0)
        return false;

    return GetHitPosition(below);
}

float WorldPosition::GetTransporFloorOffset(uint32 entry)
{
    auto data = sGOStorage.LookupEntry<GameObjectTemplate>(entry);
    switch (data->displayId)
    {
        case 3831: //Subway
            return -10.0f;
        case 807: //Vator
            return -1.25f;
        case 455: //Undervator
            return -0.46f;
        case 3015: //Boat
            return 6.0f;
        case 3031: //Zepelin
            return -17.0f;
        case 7087: //Moonspray
            return 4.88f;
        default:
            return 0.0f;
    }

    return 0.0f;
}

bool WorldPosition::SetOnTransport(Transport* transport, int32 startHeight, int32 endHeight)
{
    if (!transport)
        return false;

    WorldPosition transPos(transport);

    transPos.SetTranpotHeightToFloor(transport->GetEntry());

    if (sqDistance2d(transPos) > 1600)
        return false;

    WorldPosition start(*this), below(*this);

    start.setZ(transPos.getZ() + startHeight);
    below.setZ(transPos.getZ() + endHeight);

    bool result = VMAP::VMapFactory::createOrGetVMapManager()->getObjectHitPos(mapId, x, y, z, below.getX(), below.getY(), below.getZ(), below.x, below.y, below.z, 0.0f);

    if (result)
        return false;

    bool gotHit = start.GetHitPosition(below);

    if (gotHit)
        set(below);

    return gotHit;
}

WorldPosition WorldPosition::RandomPointOnTrans(Transport* transport, uint32 radius)
{
    std::vector<WorldPosition> path;
    return RandomPointOnTrans(transport, radius, nullptr, path);
}

WorldPosition WorldPosition::RandomPointOnTrans(Transport* transport, uint32 radius, Player* botForPath, std::vector<WorldPosition>& path)
{
    Transport* oldTrans = botForPath ? dynamic_cast<Transport*>(botForPath->GetTransport()) : nullptr;

    if (!transport)
        return WorldPosition();

    WorldPosition transPos(transport);
    transPos.SetTranpotHeightToFloor(transport->GetEntry());
    WorldPosition bestPos;
    std::vector<WorldPosition> bestPath;

    bool wantThisPoint = false;

    uint32 tries = 0;

    for (uint32 i = 0; i < 100; i++)
    {
        WorldPosition pos = transPos + WorldPosition(0, irand(-radius, radius), irand(-radius, radius));

        pos.SetOnTransport(transport, 1, -1);

        tries++;

        if (pos.getZ() < transPos.getZ() - 1.0f)
            continue;

        if (pos.getZ() > transPos.getZ() + 1.0f)
            continue;

        pos += WorldPosition(0, 0, 0, 0.1f);

        if (!pos.isOnTransport(transport))
            continue;

        bestPos = pos;

        if (botForPath)
        {
            botForPath->SetTransport(transport);

            std::vector<WorldPosition> posPath = pos.getPathStepFrom(WorldPosition(botForPath), botForPath, false);

            if (posPath.empty())
                continue;

            WorldPosition wantedEnd = pos;
            wantedEnd.CalculatePassengerOffset(transport);

            if (wantedEnd.sqDistance(posPath.back()) > 5.0f)
                continue;

            bestPath = posPath;
        }

        if (bestPath.size() > 2)
            break;
    }

    if (botForPath)
        botForPath->SetTransport(oldTrans);

    path = bestPath;

    return bestPos;
}

std::vector<GridCoord> WorldPosition::getGridPairs(const WorldPosition& secondPos) const
{
    std::vector<GridCoord> retVec;

    int lx = std::min(getGridPair().x_coord, secondPos.getGridPair().x_coord);
    int ly = std::min(getGridPair().y_coord, secondPos.getGridPair().y_coord);
    int ux = std::max(getGridPair().x_coord, secondPos.getGridPair().x_coord);
    int uy = std::max(getGridPair().y_coord, secondPos.getGridPair().y_coord);
    int border = 1;

    lx = std::min(std::max(border, lx), MAX_NUMBER_OF_GRIDS - border);
    ly = std::min(std::max(border, ly), MAX_NUMBER_OF_GRIDS - border);
    ux = std::min(std::max(border, ux), MAX_NUMBER_OF_GRIDS - border);
    uy = std::min(std::max(border, uy), MAX_NUMBER_OF_GRIDS - border);

    for (int x = lx - border; x <= ux + border; x++)
    {
        for (int y = ly - border; y <= uy + border; y++)
        {
            retVec.push_back(GridCoord(x, y));
        }
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromGridPair(const GridCoord& gridPair, uint32 mapId)
{
    std::vector<WorldPosition> retVec;
    GridCoord g(0, 0);

    for (uint32 d = 0; d < 4; d++)
    {
        g = gridPair;

        if (d == 1 || d == 2)
            g.inc_x(1);
        if (d == 2 || d == 3)
            g.inc_y(1);

        retVec.push_back(WorldPosition(mapId, g));
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::fromCellPair(const CellCoord& cellPair) const
{
    std::vector<WorldPosition> retVec;
    CellCoord p(0, 0);

    for (uint32 d = 0; d < 4; d++)
    {
        p = cellPair;

        if (d == 1 || d == 2)
            p.inc_x(1);
        if (d == 2 || d == 3)
            p.inc_y(1);

        retVec.push_back(WorldPosition(getMapId(), p));
    }
    return retVec;
}

std::vector<WorldPosition> WorldPosition::gridFromCellPair(const CellCoord& cellPair) const
{
    Cell c(cellPair);

    return fromGridPair(GridCoord(c.GridX(), c.GridY()), getMapId());
}

std::vector<std::pair<int,int>> WorldPosition::getmGridPairs(const WorldPosition& secondPos) const
{
    std::vector<mGridPair> retVec;

    int lx = std::min(getmGridPair().first, secondPos.getmGridPair().first);
    int ly = std::min(getmGridPair().second, secondPos.getmGridPair().second);
    int ux = std::max(getmGridPair().first, secondPos.getmGridPair().first);
    int uy = std::max(getmGridPair().second, secondPos.getmGridPair().second);
    int border = 1;

    lx = std::min(std::max(border, lx), MAX_NUMBER_OF_GRIDS - border);
    ly = std::min(std::max(border, ly), MAX_NUMBER_OF_GRIDS - border);
    ux = std::min(std::max(border, ux), MAX_NUMBER_OF_GRIDS - border);
    uy = std::min(std::max(border, uy), MAX_NUMBER_OF_GRIDS - border);

    for (int x = lx - border; x <= ux + border; x++)
    {
        for (int y = ly - border; y <= uy + border; y++)
        {
            retVec.push_back(std::make_pair(x, y));
        }
    }

    return retVec;
}

std::vector<WorldPosition> WorldPosition::frommGridPair(const mGridPair& gridPair, uint32 mapId)
{
    std::vector<WorldPosition> retVec;
    mGridPair g;

    for (uint32 d = 0; d < 4; d++)
    {
        g = gridPair;

        if (d == 1 || d == 2)
            g.second++;
        if (d == 2 || d == 3)
            g.first++;

        retVec.push_back(WorldPosition(mapId, g));
    }

    return retVec;
}

bool WorldPosition::isVmapLoaded(uint32 /*mapId*/, int /*x*/, int /*y*/)
{
    // Penqle has no IsTileLoaded equivalent; assume true.
    return true;
}

bool WorldPosition::isMmapLoaded(uint32 mapId, uint32 instanceId, int x, int y)
{
    // The mesh existing does not mean this tile is loaded: the generator (and any long path) asks about far grids before
    // loading them. Probe the tile itself; pulling a quarter grid into the tile keeps calcTileLoc from flooring a boundary
    // corner into the neighbouring one.
    WorldPosition corner(mapId, mGridPair(x, y));
    return tbhost::travel::NavMeshTileLoaded(mapId, instanceId, x, y,
        corner.getX() - SIZE_OF_GRIDS / 4.0f, corner.getY() - SIZE_OF_GRIDS / 4.0f, corner.getZ());
}

bool WorldPosition::isMmapLoaded(uint32 instanceId) const
{
    int gridX = 0;
    int gridY = 0;
    if (!ai::TravelGenPointToGrid(x, y, MAX_NUMBER_OF_GRIDS, SIZE_OF_GRIDS, gridX, gridY))
        return false;

    return isMmapLoaded(getMapId(), instanceId, gridX, gridY);
}

bool WorldPosition::loadMapAndVMap(uint32 mapId, uint32 instanceId, int x, int y)
{
    std::string logName = "load_map_grid.csv";

    if (!ai::TravelGenGridInBounds(x, y, MAX_NUMBER_OF_GRIDS))
        return false;

    bool hasMmap = false;
    if (mapId == 0 || mapId == 1)
        hasMmap = isMmapLoaded(mapId, 0, x, y);
    else
        hasMmap = isMmapLoaded(mapId, instanceId, x, y);

    if (hasMmap)
        return true;

    if (sTravelMgr.IsBadMmap(mapId, x, y))
        return false;

    bool isLoaded = false;

    if (!hasMmap)
    {
        // Penqle owns one navmesh per map; instances do not need a separate load.
        isLoaded = NavMeshLoadTile(mapId, instanceId, x, y);

        //if (!isLoaded)
        //    sTravelMgr.AddBadMmap(mapId, x, y);
    }

    //if (!hasVmap)
    //{
    //    loadVMap(mapId, x, y);
    //}

    if (sPlayerbotAIConfig.hasLog(logName))
    {
        std::ostringstream out;
        out << sPlayerbotAIConfig.GetTimestampStr();
        out << "+00,\"mmap\", " << x << "," << y << "," << (sTravelMgr.IsBadMmap(mapId, x, y) ? "0" : "1") << ",";
        printWKT(frommGridPair(mGridPair(x, y), mapId), out, 1, true);
        sPlayerbotAIConfig.log(logName, out.str().c_str());
    }

    return isLoaded;
}

void WorldPosition::loadMapAndVMaps(const WorldPosition& secondPos, uint32 instanceId) const
{
    for (auto& grid : getmGridPairs(secondPos))
    {
        loadMapAndVMap(getMapId(), instanceId, grid.first, grid.second);
    }
}

void WorldPosition::unloadMapAndVMaps(uint32 mapId)
{
    // The first-boot build loaded a map's navmesh tiles itself, so it is the one that has to give them back: a tile the
    // build asked for has no owning grid, and the core's grid collector never frees it.
    tbhost::travel::GenTilesReleaseMap(mapId);
}

bool WorldPosition::loadVMap(uint32 mapId, int x, int y)
{
    if (isVmapLoaded(mapId, x, y))
        return true;

    return VMAP::VMapFactory::createOrGetVMapManager()->loadMap(sWorld->GetDataPath(), mapId, uint32(x), uint32(y)) == VMAP::LoadResult::Success;
}

std::vector<WorldPosition> WorldPosition::fromPointsArray(const std::vector<G3D::Vector3>& path) const
{
    std::vector<WorldPosition> retVec;
    for (auto p : path)
        retVec.push_back(WorldPosition(getMapId(), p.x, p.y, p.z, getO()));

    return retVec;
}

std::vector<G3D::Vector3> WorldPosition::toPointsArray(const std::vector<WorldPosition>& path) const
{
    std::vector<G3D::Vector3> retVec;
    for (auto p : path)
        retVec.push_back(p.getVector3());

    return retVec;
}

bool WorldPosition::IsSwimLine(const std::vector<WorldPosition>& path, const Unit* bot)
{
    return SwimPathFits(path, bot);
}

std::string WorldPosition::SwimLineWhy(const std::vector<WorldPosition>& path, const Unit* bot)
{
    if (!bot || dynamic_cast<Transport*>(bot->GetTransport()) || path.size() < 2)
        return "no line";
    Map* const map = bot->FindMap();
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain)
        return "no terrain";
    auto const liquidAt = [terrain](float x, float y, float z, uint32 request, uint32& typeFlags)
    {
        LiquidRead data;
        uint32 const status = static_cast<uint32>(ReadLiquid(terrain, x, y, z, request, &data));
        typeFlags = status != LIQUID_MAP_NO_WATER ? data.typeFlags : 0;
        return status;
    };
    for (size_t i = 1; i < path.size(); ++i)
    {
        WorldPosition const& a = path[i - 1];
        WorldPosition const& b = path[i];
        if (a.GetMapId() != map->GetId() || b.GetMapId() != map->GetId())
            return "other map";
        uint32 status = 0, flags = 0;
        float sx = 0.0f, sy = 0.0f, sz = 0.0f;
        int const failing = ai::SwimLineFirstFailing(a.getX(), a.getY(), a.getZ(), b.getX(), b.getY(), b.getZ(),
            liquidAt, status, flags, sx, sy, sz);
        if (failing == -2)
            return "longer than 80 yd";
        if (failing >= 0)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(1) << "sample " << failing << " of "
                << ai::SwimSampleCount(a.distance(b)) << " at " << sx << " " << sy << " " << sz
                << ": liquid status " << status << ", type flags " << flags;
            return out.str();
        }
        if (!map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), a.getX(), a.getY(), a.getZ() + 0.5f,
                b.getX(), b.getY(), b.getZ() + 0.5f, LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
            return "out of sight at +0.5 yd";
    }
    return "ok";
}

// The core's PathGenerator has no steep-slope exclusion (the navmesh probe is not ported).
void WorldPosition::ExcludeSteepSlopes(PathGenerator&) { }
 bool WorldPosition::FellBackToPermissive(PathType strictType)
 {
     return ai::ShouldRetryPermissive(static_cast<std::uint32_t>(strictType));
 }
 bool WorldPosition::PermissivePathWalkable(Movement::PointsArray const& path)
 {
     std::vector<ai::SteepGradePoint> line;
     line.reserve(path.size());
     for (G3D::Vector3 const& p : path)
         line.push_back({p.x, p.y, p.z});
     return ai::PermissivePathWalkable(line);
 }
 bool WorldPosition::PermissivePathWalkable(std::vector<WorldPosition> const& path)
 {
     std::vector<ai::SteepGradePoint> line;
     line.reserve(path.size());
     for (WorldPosition const& p : path)
         line.push_back({p.getX(), p.getY(), p.getZ()});
     return ai::PermissivePathWalkable(line);
 }

std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, std::unique_ptr<PathGenerator>& pathfinder, const Unit* bot, bool forceNormalPath) const
{
    TortoiseBots::perfguard::ScopedStep perfWork("pathfind");
    std::hash<std::thread::id> hasher;
    uint32 instanceId;
    if (sTravelNodeMap.gethasToGen())
        instanceId = 0;
    else if (!bot || bot->GetMapId() != startPos.GetMapId())
        instanceId = hasher(std::this_thread::get_id());
    else
        instanceId = bot->GetInstanceId();
    //Load mmaps and vmaps between the two points.

    loadMapAndVMaps(startPos, instanceId);

    Movement::PointsArray points;
    PathType type;

    WorldPosition start = startPos, end = *this;

    if (bot && dynamic_cast<Transport*>(bot->GetTransport()))
    {
        Transport* const transport = dynamic_cast<Transport*>(bot->GetTransport());
        start.CalculatePassengerOffset(transport);
        end.CalculatePassengerOffset(transport);
    }

    // One query: ForeverCore's PathGenerator has no steep-slope exclusion (ExcludeSteepSlopes is empty here), so the
    // strict-then-permissive retry the Turtle build runs would repeat the identical search and double every failed step.
    pathfinder->CalculatePath(start.getX(), start.getY(), start.getZ(), end.getX(), end.getY(), end.getZ(), false);
    points = pathfinder->GetPath();

    if (bot && dynamic_cast<Transport*>(bot->GetTransport()))
    {
        Transport* const transport = dynamic_cast<Transport*>(bot->GetTransport());
        for (auto& p : points)
        {
            Position const world = transport->GetPositionWithOffset(Position(p.x, p.y, p.z));
            p.x = world.GetPositionX();
            p.y = world.GetPositionY();
            p.z = world.GetPositionZ();
        }
    }

    type = PathType(static_cast<uint32>(pathfinder->GetPathType()));
    LastPathStepType() = static_cast<uint32>(type);

    std::vector<WorldPosition> retvec = fromPointsArray(points);

    // A partial path that stops in the water short of a point in the water swims
    // on toward it, at most 5 yd a step. Only when the whole straight line from the
    // path's end to the point is a swim line (SwimPathFits: every 2 yd sample in
    // water or ocean, no magma or slime, in sight). It used to ask only the two
    // ends (WorldPosition::isUnderWater, a water | ocean request the vmap refuses
    // for every Blackfathom Deeps liquid) and the sight line: a dry or magma
    // middle passed, and in BFD it never fired (Codex review 2026-10-23).
    if (type == PATHFIND_INCOMPLETE && !retvec.empty())
    {
        WorldPosition lastPoint = retvec.back();

        float dist = lastPoint.distance(end);

        if (dist < 50.0f && SwimPathFits({ lastPoint, end }, bot))
        {
            if (dist < 5.0f)
                retvec.push_back(end);
            else
            {
                WorldPosition stepPoint = lastPoint + ((end - lastPoint) / dist * 5.0f);
                retvec.push_back(stepPoint);
            }

            LowerSwimRouteFor(bot, retvec);
            return retvec;
        }
    }

    // A navmesh path (NORMAL, or INCOMPLETE unless a complete one is wanted), or
    // the core's straight swim answer (NORMAL|UNDERWATER, NORMAL|NOT_USING_PATH)
    // when its whole line lies in water and in sight (SwimPathPolicy.h). The
    // same answer on land (no mmaps, a no-movement area) stays refused.
    PathStepVerdict const verdict = ClassifyPathStepType(static_cast<uint32>(type), forceNormalPath);
    bool const swimLine = verdict == PathStepVerdict::KeepIfSwimLine && SwimPathFits(retvec, bot);
    if (KeepPathStep(static_cast<uint32>(type), forceNormalPath, swimLine, swimLine))
    {
        LowerSwimRouteFor(bot, retvec);
        return retvec;
    }

    return {};
}

std::vector<WorldPosition> WorldPosition::getPathStepFrom(const WorldPosition& startPos, const Unit* bot, bool forceNormalPath) const
{
    std::unique_ptr<PathGenerator> pathfinder = std::make_unique<PathGenerator>(bot);
    return getPathStepFrom(startPos, pathfinder, bot, forceNormalPath);
}

bool WorldPosition::isPathTo(const std::vector<WorldPosition>& path, float const maxDistance, float const maxZDistance) const
{
    float realMaxDistance = maxDistance ? maxDistance : sPlayerbotAIConfig.targetPosRecalcDistance;
    return !path.empty() && path.back().GetMapId() == getMapId() && sqDistance2d(path.back()) < realMaxDistance * realMaxDistance && abs(path.back().getZ() - getZ()) < maxZDistance;
};

// The query Player::UpdateTerainEnvironmentFlags makes before it sets
// ENVIRONMENT_FLAG_IN_MAGMA (z + 0.01, all liquids), read by the same rule.
bool WorldPosition::isInMagma(const TerrainInfo* terrain) const
{
    if (!terrain)
        return false;
    LiquidRead liquid;
    ZLiquidStatus const status = ReadLiquid(terrain, x, y, z + 0.01f, kAllLiquids, &liquid);
    if (status == LIQUID_MAP_NO_WATER)
        return false;
    return ai::IsMagmaHazard(liquid.typeFlags, static_cast<uint32>(status));
}
// Same rule as isInMagma, for the slime type flag: the DispatchMovement
// restore gate classifies a wet clamp on clampedZ, and slime is no safer a
// floor signal than magma there. Route refusal stays magma-only (slime does
// no damage in this core); callers keep using isInMagma for that.
bool WorldPosition::isInSlime(const TerrainInfo* terrain) const
{
    if (!terrain)
        return false;
    LiquidRead liquid;
    ZLiquidStatus const status = ReadLiquid(terrain, x, y, z + 0.01f, kAllLiquids, &liquid);
    if (status == LIQUID_MAP_NO_WATER)
        return false;
    return ai::IsSlimeHazard(liquid.typeFlags, static_cast<uint32>(status));
}

// The point the core will move a server-moved player to: its own
// UpdateAllowedPositionZ clamp (swim=true, so a point over liquid answers
// liquid level - 2 wherever the liquid lies under the floor), then the core's
// in-magma rule at that height.
MagmaMoveProbe ai::MagmaAtMoveZ(Unit* mover, float x, float y, float z)
{
    MagmaMoveProbe probe;
    probe.navmeshZ = z;
    probe.moveZ = z;
    Map* const map = mover ? mover->FindMap() : nullptr;
    if (!map)
        return probe;
    mover->UpdateAllowedPositionZ(x, y, probe.moveZ);
    TerrainInfo const* const terrain = map->GetTerrain();
    probe.moveInMagma = WorldPosition(mover->GetMapId(), x, y, probe.moveZ).isInMagma(terrain);
    probe.navmeshDry = !WorldPosition(mover->GetMapId(), x, y, z).isInMagma(terrain);
    probe.navmeshOverrides = probe.moveInMagma && probe.navmeshDry &&
        z - probe.moveZ > ai::kMagmaDryFloorAboveYd;
    return probe;
}

bool WorldPosition::setAtWaterSurface()
{
    // One terrain lookup instead of one per query; getTerrain() resolves the
    // map every time.
    TerrainInfo const* terrain = getTerrain();
    if (!terrain)
        return false;

    if (!TerrainInWater(terrain, x, y, z) && !TerrainUnderWater(terrain, x, y, z))
        return false;

    float waterLevel = TerrainWaterOrGroundLevel(terrain, x, y, z);
    if (waterLevel > -100000.0f)
    {
        z = waterLevel + 0.5f;
        return true;
    }
    return false;
}


bool WorldPosition::cropPathTo(std::vector<WorldPosition>& path, const float maxDistance) const
{
    float realMaxDistance = maxDistance ? maxDistance : sPlayerbotAIConfig.targetPosRecalcDistance;

    if (path.empty())
        return false;

   auto bestPos = std::min_element(path.begin(), path.end(), [this](WorldPosition i, WorldPosition j) {return this->sqDistance(i) < this->sqDistance(j); });

   if (bestPos == path.end())
       return false;

   bool insRange = this->sqDistance(*bestPos) <= realMaxDistance * realMaxDistance;

   path.erase(std::next(bestPos), path.end());

   return insRange;
}

//A sequential series of pathfinding attempts. Returns the complete path and if the patfinder eventually found a way to the destination.
std::vector<WorldPosition> WorldPosition::getPathFromPath(const std::vector<WorldPosition>& startPath, const Unit* bot, uint8 maxAttempt) const
{
    //We start at the end of the last path.
    WorldPosition currentPos = startPath.back();

    //No pathfinding across maps.
    if (getMapId() != currentPos.GetMapId())
        return { };

    std::vector<WorldPosition> subPath, fullPath = startPath;

    std::hash<std::thread::id> hasher;
    uint32 instanceId;
    if (sTravelNodeMap.gethasToGen())
        instanceId = 0;
    else if (!bot || bot->GetMapId() != currentPos.GetMapId())
        instanceId = hasher(std::this_thread::get_id());
    else
        instanceId = bot->GetInstanceId();
    //Load mmaps and vmaps between the two points.

    std::unique_ptr<PathGenerator> pathfinder = nullptr;

    if (bot && instanceId == bot->GetInstanceId())
        pathfinder = std::make_unique<PathGenerator>(bot);
    else
    {
        if (!bot)
            return {};
        pathfinder = std::make_unique<PathGenerator>(bot);
    }

    //Limit the pathfinding attempts
    for (uint32 i = 0; i < maxAttempt; i++)
    {
        //Try to pathfind to this position.
        subPath = getPathStepFrom(currentPos, pathfinder, bot);

        //If we could not find a path return what we have now.
        if (subPath.empty() || currentPos.distance(subPath.back()) < sPlayerbotAIConfig.targetPosRecalcDistance)
            break;

        //Append the path excluding the start (this should be the same as the end of the startPath)
        fullPath.insert(fullPath.end(), std::next(subPath.begin(), 1), subPath.end());

        //Are we there yet?
        if (isPathTo(subPath))
            break;

        //Continue pathfinding.
        currentPos = subPath.back();
    }

    return fullPath;
}

bool WorldPosition::ClosestCorrectPoint(float maxRange, float maxHeight, uint32 instanceId, bool includeWater, uint16 includeFlagsOverride)
{
    ASSERT(std::isfinite(x) && std::isfinite(y) && std::isfinite(z));

    dtNavMeshQuery const* query = NavMeshQuery(getMapId(), instanceId);

    // isMmapLoaded only tests that the mesh is loaded, not that a query object exists for the map: no query means no corrected point (R9: this was a
    // MANGOS_ASSERT, which aborts the server on both cores when the query is missing).
    if (!query || !query->getAttachedNavMesh())
        return false;

    float curPoint[VERTEX_SIZE] = {y, z, x };
    float extend[VERTEX_SIZE] = { maxRange, maxHeight, maxRange };
    float newPoint[VERTEX_SIZE];

    dtQueryFilter filter;
    dtPolyRef polyRef = INVALID_POLYREF;

    // Walkable ground that is not steep, the same ground ExcludeSteepSlopes plans over: magma, slime and water were never
    // walkable here either. A swimming path point is checked on the water polygons instead.
    uint16 const includeFlags = includeFlagsOverride ? includeFlagsOverride : (includeWater ? NAV_WATER : NAV_GROUND);
    uint16 const excludeFlags = NAV_MAGMA_SLIME | NAV_GROUND_STEEP | (includeWater ? 0 : NAV_WATER);
    filter.setIncludeFlags(includeFlags);
    filter.setExcludeFlags(excludeFlags);

    dtStatus dtResult = query->findNearestPoly(curPoint, extend, &filter, &polyRef, newPoint);

    // Refuse before the copy: findNearestPoly leaves newPoint uninitialized when it fails or finds no polygon, and every caller
    // that kept the object on false must keep its own point, not garbage.
    if (!dtStatusSucceed(dtResult) || polyRef == INVALID_POLYREF)
        return false;

    y = newPoint[0];
    z = newPoint[1];
    x = newPoint[2];

    return true;
}

bool WorldPosition::GetReachableRandomPointOnGround(const Player* bot, const float radius, const bool randomRange)
{
    if (radius <= 0.0f)
        return false;

    Map* map = getMap(bot ? bot->GetInstanceId() : getFirstInstanceId());
    if (!map)
        return false;

    WorldPosition const start = *this;
    uint32 const attempts = 8;
    for (uint32 attempt = 0; attempt < attempts; ++attempt)
    {
        float const angle = rand_norm() * 2.0f * M_PI_F;
        float const distance = randomRange ? radius * rand_norm() : radius;

        WorldPosition candidate = start;
        candidate.x += cos(angle) * distance;
        candidate.y += sin(angle) * distance;
        float floorZ = 0.0f;
        if (!ResolveSameLevelFloorHeight(map, candidate.x, candidate.y, start.z, floorZ))
            continue;
        candidate.z = floorZ;

        // The core has no navmesh random-point query. Height plus static VMap
        // line of sight is the strongest generic terrain contract available to
        // the module; the caller still performs ordinary core pathfinding.
        if (!std::isfinite(candidate.z) || candidate.z <= INVALID_HEIGHT || !candidate.isValid())
            continue;
        if (!start.IsInStaticLineOfSight(candidate))
            continue;

        *this = candidate;
        return true;
    }

    return false;
}

bool WorldPosition::isUnderground() const
{
    float groundZ = TerrainHeight(getMap(getFirstInstanceId()), x, y, z+0.5f, DEFAULT_HEIGHT_SEARCH), maxZ;
    maxZ = TerrainWaterOrGroundLevel(getTerrain(), x, y, z + 0.5f, &groundZ);

    if (maxZ > INVALID_HEIGHT)
    {
        if (z + 0.5f > maxZ)
            return false;
        else if (z < groundZ)
            return true;
    }

    return true;
}

std::vector<WorldPosition> WorldPosition::ComputePathToRandomPoint(const Player* bot, const float radius, const bool randomRange)
{
    WorldPosition start = *this;

    float angle = rand_norm() * 2 * M_PI_F;
    float range = radius;

    if (randomRange)
        range *= rand_norm();

    x += range * cos(angle);
    y += range * sin(angle);

    std::unique_ptr<PathGenerator> pathfinder = std::make_unique<PathGenerator>(bot);

    std::vector<WorldPosition> path = getPathStepFrom(start, pathfinder, bot);

    if (path.size())
        set(path.back());
    else
        set(start);

    return path;
}

uint32 WorldPosition::getUnitsAggro(const std::list<ObjectGuid>& units, const Player* bot) const
{
    uint32 count = 0;
    for (auto guid : units)
    {
        Unit* unit = GuidPosition(guid,bot).GetUnit(bot->GetInstanceId());

        if (!unit) continue;

        // A hostile, aggressive creature pulls from the range it wakes on, not from melee range: counting only melee range let a
        // ghost revive inside the camp that killed it and die again within seconds. The waking range is the core's own
        // (PullAggroEstimatePolicy.h AggroWakeRangeYd: GetAttackDistance, the creature's combat distance and both bodies'
        // combat reaches, in every direction), plus the revive slack for a mob that wanders in while the fresh bot stands at
        // half health (SafeRevivePolicy.h).
        float attackDistance = unit->GetMeleeRange(bot);
        if (Creature const* creature = unit->ToCreature())
            if (creature->HasReactState(REACT_AGGRESSIVE) && creature->IsHostileTo(bot))
                attackDistance = std::max(attackDistance, ai::AggroWakeRangeYd(creature->GetAttackDistance(bot),
                    creature->m_CombatDistance, creature->GetCombatReach(), bot->GetCombatReach()) +
                    TortoiseBots::kReviveAggroMarginYd);
        if (this->sqDistance(unit) > attackDistance * attackDistance)
            continue;

        count++;
    }

    return count;
};



bool FindPointCreatureData::operator()(std::pair<ObjectGuid::LowType const, CreatureData> const& dataPair)
{
    WorldPosition const spawnLocation = WorldPosition::SpawnLocation(dataPair.second);
    if (!entry || dataPair.second.id == entry)
        if ((!point || spawnLocation.mapId == point.GetMapId()) && (!radius || point.sqDistance(WorldPosition(spawnLocation.mapId, spawnLocation.x, spawnLocation.y, spawnLocation.z)) < radius * radius))
        {
            data.push_back(&dataPair);
        }

    return false;
}

bool FindPointGameObjectData::operator()(std::pair<ObjectGuid::LowType const, GameObjectData> const& dataPair)
{
    WorldPosition const spawnLocation = WorldPosition::SpawnLocation(dataPair.second);
    if (!entry || dataPair.second.id == entry)
        if ((!point || spawnLocation.mapId == point.GetMapId()) && (!radius || point.sqDistance(WorldPosition(spawnLocation.mapId, spawnLocation.x, spawnLocation.y, spawnLocation.z)) < radius * radius))
        {
            data.push_back(&dataPair);
        }

    return false;
}

std::vector<std::pair<ObjectGuid::LowType const, CreatureData> const*> WorldPosition::getCreaturesNear(const float radius, const uint32 entry) const
{
    FindPointCreatureData worker(*this, radius, entry);
    for (auto const& pair : sObjectMgr->GetAllCreatureData())
        if (worker(pair))
            break;
    return worker.GetResult();
}

std::vector<std::pair<ObjectGuid::LowType const, GameObjectData> const*> WorldPosition::getGameObjectsNear(const float radius, const uint32 entry) const
{
    FindPointGameObjectData worker(*this, radius, entry);
    for (auto const& pair : sObjectMgr->GetAllGameObjectData())
        if (worker(pair))
            break;
    return worker.GetResult();
}
