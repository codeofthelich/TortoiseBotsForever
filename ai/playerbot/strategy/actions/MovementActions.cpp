
#include "playerbot/GroupMembers.h"
#include "playerbot/TaxiRouteGuard.h"
#include "playerbot/playerbot.h"
#include "playerbot/GuildOrderSources.h"
#include "playerbot/PerformanceMonitor.h"
#include "MovementActions.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "playerbot/policy/combat/RangedApproachPolicy.h"
#include "playerbot/CastCancelLog.h"
#include "BossTacticsActions.h"
#include "playerbot/BossStandPolicy.h"
#include "playerbot/BossTacticsStand.h"
#include "MotionMaster.h"
#include "MovementGenerator.h"
#include "playerbot/FleeManager.h"
#include "playerbot/FightTetherGlue.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/strategy/values/Stances.h"
#include "ChaseMovementGenerator.h"
#include "FollowMovementGenerator.h"
#include "PointMovementGenerator.h"
#include "MoveSplineInit.h"
#include "MoveSpline.h"
#include "playerbot/TravelMgr.h"
#include "host/travel/TbTravelNodeCore.h"
#include "host/TbGuidKey.h"
#include "host/TbGameObjectUse.h"
#include "host/TbPerfGuard.h"
#include "host/bg/TbBgObjective.h"
#include "playerbot/GrindSpotPolicy.h"
#include "playerbot/TravelRepickPolicy.h"
#include "playerbot/TravelRouteCachePolicy.h"
#include "playerbot/AvoidAoePolicy.h"
#include "playerbot/strategy/values/NearestGameObjects.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"
#include "playerbot/PoolFleePolicy.h"
#include <optional>
#include "playerbot/CastKeepsRunningPolicy.h"
#include "playerbot/JumpPolicy.h"
#include "../../../../runtime/policy/movement/WalkModePolicy.h"
#include "../../../../runtime/policy/movement/TransportFollowPolicy.h"
#include "playerbot/policy/travel/TransportWaitPolicy.h" // the stop's own exit walks the ride's ground edge search
#include "host/TbHostTransport.h"
#include "host/TbPetSwim.h"
#include "playerbot/SwimPathPolicy.h"
#include "playerbot/policy/move/BotSwimPolicy.h"
#include "playerbot/policy/move/PathTurnSmoothingPolicy.h"
#include "SpellAuraDefines.h"
#include "playerbot/MoveFailNotePolicy.h"
#include "playerbot/PlaceUnstickPolicy.h"
#include "playerbot/policy/travel/TravelGraphGenPolicy.h" // the isolation probe's nearest-poly ceiling
#include "playerbot/policy/travel/WalkTargetOffsetPolicy.h"
#include "playerbot/policy/travel/TravelLinkPolicy.h"
#include "playerbot/policy/travel/TravelInstancePolicy.h"
#include "UseMeetingStoneAction.h"
#include "PathGenerator.h"
#include "Pet.h"
#include "playerbot/TravelLegChainPolicy.h"
// The stored route only says where to go: the dispatch replays the leg over
// the live navmesh and walks the mesh's answer (RouteReplayPolicy.h).
#include "playerbot/RouteReplayPolicy.h"
#include "playerbot/strategy/actions/MoveToTravelTargetAction.h"
#include "playerbot/MagmaHazardPolicy.h"
#include "playerbot/MovementReasonLogPolicy.h"
// The shared checked step's verdict (WalkChecked below).
#include "playerbot/LandWalkPolicy.h"
#include "playerbot/BoundRunMapGuard.h"
#include "../../../../runtime/CommandedGroupQuery.h"
#include "host/ModuleLog.h"
#include "VMapFactory.h"
#include "playerbot/BotActionLog.h"
#include "DB2Stores.h"
#include "PetPackets.h"
#include "playerbot/policy/travel/PointDangerPolicy.h"
#include "playerbot/policy/combat/RunnerLiquidPolicy.h"
#include "playerbot/policy/move/FloorLevelPolicy.h"
#include "playerbot/SteepSlopePolicy.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include "Phasing/PhasingHandler.h"

using namespace ai;

void ai::LogMovementReason(PlayerbotAI* ai, Player* bot, char const* actionName, char const* kind,
    uint32 mapId, float x, float y, float z)
{
    if (!ai || !bot || !sPlayerbotAIConfig.movementReasonLog)
        return;
    if (!ai::MovementReasonLogApplies(true, bot->IsInCombat(), bot->GetGroup() != nullptr))
        return;
    AiObjectContext* context = ai->GetAiObjectContext();
    if (!context)
        return;
    LastMovement& lastMove = context->GetValue<LastMovement&>("last movement")->Get();
    uint32 const nowMs = WorldTimer::getMSTime();
    if (!ai::MovementReasonLogDue(lastMove.movementReasonLog, nowMs))
        return;
    float const distance = ai::MovementReasonLogDistance(bot->GetPositionX(), bot->GetPositionY(),
        bot->GetPositionZ(), x, y, z);
    sLog.outString("TortoiseBots: move-reason bot=%s action=%s kind=%s target=%.1f %.1f %.1f map=%u dist=%.1f suppressed=%u",
        bot->GetName().c_str(), actionName ? actionName : "?", kind ? kind : "?", x, y, z, mapId,
        distance, lastMove.movementReasonLog.suppressed);
    lastMove.movementReasonLog.suppressed = 0;
}

namespace
{
    // The route guard's liquid vocabulary: its type flags are the classic map's bits.
    uint32 ClassicLiquidFlags(EnumFlag<map_liquidHeaderTypeFlags> flags)
    {
        uint32 legacy = 0;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Water)) legacy |= 0x08;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Ocean)) legacy |= 0x02;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Magma)) legacy |= 0x01;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::Slime)) legacy |= 0x04;
        if (flags.HasFlag(map_liquidHeaderTypeFlags::DarkWater)) legacy |= 0x10;
        return legacy;
    }

    // The core's liquid status at a point, every liquid type.
    ZLiquidStatus TerrainLiquidStatus(TerrainInfo const* terrain, float x, float y, float z, LiquidData* data = nullptr)
    {
        return const_cast<TerrainInfo*>(terrain)->GetLiquidStatus(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), x, y, z,
            map_liquidHeaderTypeFlags::AllLiquids, data);
    }

    // Swim-depth water at a point (the classic rule: the column is deeper than the body's radius).
    bool TerrainSwimmable(TerrainInfo const* terrain, float x, float y, float z, float radius = 1.5f, LiquidData* data = nullptr)
    {
        LiquidData local;
        LiquidData* liquid = data ? data : &local;
        ZLiquidStatus const status = TerrainLiquidStatus(terrain, x, y, z, liquid);
        if (status == LIQUID_MAP_IN_WATER || status == LIQUID_MAP_UNDER_WATER || status == LIQUID_MAP_WATER_WALK ||
            (status == LIQUID_MAP_ABOVE_WATER && liquid->level + 0.6f >= z))
            return liquid->level - liquid->depth_level > radius;
        return false;
    }

    // The run swim rule's water at a point (TbRunLiquid.h SwimWaterOf, with DungeonRunSwim on): a liquid present there that is
    // no magma and no dark water and whose type record names no damage spell. Water, ocean, a cave pool the game stores as slime
    // without damage and an untyped liquid pass; a damaging one does not.
    // The swim rule's kind test over one liquid read (a liquid is present in `data`).
    bool RunSwimWaterOfData(LiquidData const& data)
    {
        if (data.type_flags.HasFlag(map_liquidHeaderTypeFlags::Magma) ||
            data.type_flags.HasFlag(map_liquidHeaderTypeFlags::DarkWater))
            return false;
        if (LiquidTypeEntry const* type = sLiquidTypeStore.LookupEntry(data.entry))
            return type->SpellID == 0;
        return true;
    }

    bool RunSwimWaterAt(TerrainInfo const* terrain, float x, float y, float z)
    {
        LiquidData data{};
        ZLiquidStatus const status = TerrainLiquidStatus(terrain, x, y, z, &data);
        if (status == LIQUID_MAP_NO_WATER)
            return false;
        return RunSwimWaterOfData(data);
    }

    // Whether every sample of the line from -> to lies in the run's swim water (at most 1.5 yd apart, both ends included): the
    // lead's line a member follows when its own core route is clipped (SwimHandoffLeadRouteAllowed).
    bool RunSwimLineInWater(TerrainInfo const* terrain, WorldPosition const& from, WorldPosition const& to)
    {
        constexpr float kStepYd = 1.5f;
        float const dx = to.getX() - from.getX(), dy = to.getY() - from.getY(), dz = to.getZ() - from.getZ();
        float const length = std::sqrt(dx * dx + dy * dy + dz * dz);
        std::uint32_t const steps = static_cast<std::uint32_t>(std::ceil(length / kStepYd));
        for (std::uint32_t i = 0; i <= steps; ++i)
        {
            float const t = steps == 0 ? 0.0f : static_cast<float>(i) / static_cast<float>(steps);
            if (!RunSwimWaterAt(terrain, from.getX() + dx * t, from.getY() + dy * t, from.getZ() + dz * t))
                return false;
        }
        return true;
    }

    // Whether a creature hostile to the bot whose own combat reach touches the line, or a hazard whose range covers it, stands
    // on the line from -> to: the rules ClipPath applies to a route point (TravelNode.cpp ClipPath), read at every 1.5-yd
    // sample. ClipPath itself cannot screen this line: its window start skips the bot's own spot, so a two-point line keeps
    // only its end and every hostile or hazard on the way would go unseen.
    bool RunLeadLineBlocked(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, WorldPosition const& from,
        WorldPosition const& to)
    {
        AiObjectContext* context = ai->GetAiObjectContext();
        std::list<ObjectGuid> targets;
        if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT) && !ai->GetBot()->isDead() && !ignoreEnemyTargets)
            targets = AI_VALUE_LAZY(std::list<ObjectGuid>, "possible attack targets");
        std::list<HazardPosition> const hazards = AI_VALUE(std::list<HazardPosition>, "hazards");
        constexpr float kStepYd = 1.5f;
        float const dx = to.getX() - from.getX(), dy = to.getY() - from.getY(), dz = to.getZ() - from.getZ();
        float const length = std::sqrt(dx * dx + dy * dy + dz * dz);
        std::uint32_t const steps = static_cast<std::uint32_t>(std::ceil(length / kStepYd));
        for (std::uint32_t i = 0; i <= steps; ++i)
        {
            float const t = steps == 0 ? 0.0f : static_cast<float>(i) / static_cast<float>(steps);
            WorldPosition const p(mover->GetMapId(), from.getX() + dx * t, from.getY() + dy * t, from.getZ() + dz * t);
            for (HazardPosition const& hazard : hazards)
                if (p.sqDistance(hazard.first) <= hazard.second * hazard.second)
                    return true;
            for (ObjectGuid const& guid : targets)
            {
                if (!guid.IsCreature())
                    continue;
                Unit* const unit = ai->GetUnit(guid);
                if (!unit || unit->isDead() || unit->GetLevel() > mover->GetLevel() + 5)
                    continue;
                float const range = unit->GetCombatReach();
                if (WorldPosition(unit).sqDistance(p) > range * range)
                    continue;
                if (!unit->IsHostileTo(mover) || !unit->IsWithinLOSInMap(mover))
                    continue;
                return true;
            }
        }
        return false;
    }

    // A member's run lead: the bot-led run's leader when it is another player in the world. No lead for the lead itself.
    Player* RunLeadOf(Player* bot, PlayerbotAI* ai)
    {
        ObjectGuid const guid = TortoiseBots::BotCommands::BotLedRunLead(bot);
        if (guid.IsEmpty() || guid == bot->GetGUID())
            return nullptr;
        Unit* const unit = ai->GetUnit(guid);
        if (!unit || !unit->IsPlayer() || !unit->IsInWorld() || unit == bot)
            return nullptr;
        return unit->ToPlayer();
    }

    // The map's own height with the bot's retry of a vmap miss at the full search distance.
    float MapHeight(Map* map, float x, float y, float z, bool vmap = true, float maxSearchDist = DEFAULT_HEIGHT_SEARCH)
    {
        PhaseShift const& phaseShift = PhasingHandler::GetEmptyPhaseShift();
        float height = map->GetHeight(phaseShift, x, y, z + 2.0f, vmap, maxSearchDist);
        if (vmap && height <= INVALID_HEIGHT)
            height = map->GetHeight(phaseShift, x, y, z + 2.0f, vmap, 10000.0f);
        return height;
    }

    // Same-level floor height query (FloorLevelPolicy.h): searches downward from refZ + headroom
    // with vmaps enabled and no 10000 yd retry, rejecting points whose floor differs by more than
    // maxStepYd from refZ.
    bool SameLevelFloorHeight(Map* map, float x, float y, float refZ, float& outZ,
        float maxStepYd = ai::kFloorMaxStepYd)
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

    bool MapLineOfSight(Map const* map, float x1, float y1, float z1, float x2, float y2, float z2, bool checkDynLos = true)
    {
        return map->isInLineOfSight(PhasingHandler::GetEmptyPhaseShift(), x1, y1, z1, x2, y2, z2,
            checkDynLos ? LINEOFSIGHT_ALL_CHECKS : LINEOFSIGHT_CHECK_VMAP, VMAP::ModelIgnoreFlags::Nothing);
    }

    // The first point on the line that hits a static model; false and an untouched destination when the line is clear.
    bool LineHitPosition(Map* map, float srcX, float srcY, float srcZ, float& destX, float& destY, float& destZ, float modifyDist)
    {
        float hitX = destX, hitY = destY, hitZ = destZ;
        bool const hit = map->getObjectHitPos(PhasingHandler::GetEmptyPhaseShift(), srcX, srcY, srcZ, destX, destY, destZ,
            hitX, hitY, hitZ, modifyDist);
        if (hit)
        {
            destX = hitX;
            destY = hitY;
            destZ = hitZ;
        }
        return hit;
    }

    float BoundingRadius(WorldObject const* obj)
    {
        if (Unit const* unit = obj->ToUnit())
            return unit->GetBoundingRadius();
        return DEFAULT_PLAYER_BOUNDING_RADIUS;
    }
}

// A damaging liquid at a point (RunnerLiquidPolicy.h): the point lies in the liquid (or within a jump above its surface, the run
// liquid rule's level slack; the status BITS, as the host's liquid rule reads it) and the liquid is magma, dark water, or one whose type record names a damage spell: the liquids the
// run's swim rule refuses (RunSwimWaterAt is the complement among the liquids present). Water, ocean and a cave pool stored as
// slime without a damage spell are no damage.
// Eye height for the exit point's line of sight, yards.
static constexpr float kExitSightHeightYd = 1.5f;

static bool RunDamagingLiquidAt(TerrainInfo const* terrain, float x, float y, float z)
{
    // ONE terrain read: presence by the status bits (the core ORs OCEAN_FLOOR in near a pool's floor), then the liquid's own kind.
    LiquidData data{};
    ZLiquidStatus const status = TerrainLiquidStatus(terrain, x, y, z, &data);
    if (!ai::LiquidPresentAt(static_cast<uint32>(status), data.level, z))
        return false;
    return !RunSwimWaterOfData(data);
}

ai::RunnerChase ai::RunnerChaseNow(Player* bot, Unit* target)
{
    if (!bot || !target || !bot->GetMap())
        return ai::RunnerChase::Chase;
    TerrainInfo const* terrain = bot->GetMap()->GetTerrain();
    if (!terrain)
        return ai::RunnerChase::Chase;
    auto const damagingAt = [terrain](float x, float y, float z) { return RunDamagingLiquidAt(terrain, x, y, z); };
    return ai::DecideRunnerChase(true, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
        target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), damagingAt);
}

ai::RunnerChase ai::DecideRunnerChaseAt(Player* bot, Unit* target, bool runner, float& exitX, float& exitY, float& exitZ,
    ai::DryExitCache& cache)
{
    ai::RunnerChase decision = runner ? ai::RunnerChaseNow(bot, target) : ai::RunnerChase::Chase;   // the terrain is read for a runner only
    if (decision != ai::RunnerChase::WalkOut)
    {
        ai::DryExitCacheDrop(cache);                        // out of the liquid (or no runner): the next wet spell searches afresh
        return decision;
    }
    uint32 const nowMs = WorldTimer::getMSTime();
    if (ai::DryExitCacheNoneHeld(cache, nowMs))
        return ai::RunnerChase::Stop;                       // no exit a moment ago (or its walk was refused): no search this tick
    if (ai::DryExitCacheUsable(cache, nowMs, bot->GetPositionX(), bot->GetPositionY()))
    {
        exitX = cache.x;
        exitY = cache.y;
        exitZ = cache.z;
        return decision;
    }
    // The bot itself stands in the liquid: the nearest dry floor point around it, with line of sight from the bot (one with no
    // dry point found stops it instead). Kept while the bot stays wet (ai::DryExitCache).
    Map* const map = bot->GetMap();
    TerrainInfo const* const terrain = map->GetTerrain();
    auto const damagingAt = [terrain](float x, float y, float z) { return RunDamagingLiquidAt(terrain, x, y, z); };
    auto const floorAt = [map](float x, float y, float zHint)
    {
        float const h = GetHeightCompat(map, x, y, zHint, true, 10.0f);
        return h > INVALID_HEIGHT ? h : std::numeric_limits<float>::quiet_NaN();
    };
    float const eyeX = bot->GetPositionX(), eyeY = bot->GetPositionY(), eyeZ = bot->GetPositionZ() + kExitSightHeightYd;
    auto const visible = [map, eyeX, eyeY, eyeZ](float x, float y, float z)
    {
        return MapLineOfSight(map, eyeX, eyeY, eyeZ, x, y, z + kExitSightHeightYd);
    };
    if (!ai::FindDryExitPoint(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), floorAt, damagingAt, visible,
            exitX, exitY, exitZ))
    {
        ai::DryExitCacheHoldNone(cache, nowMs);
        return ai::RunnerChase::Stop;
    }
    ai::DryExitCacheSet(cache, exitX, exitY, exitZ, nowMs);
    return decision;
}

// Crypt stairs (issue #217): how far UpdateAllowedPositionZ may pull a navmesh
// waypoint down before the rewrite is treated as a missed floor lookup instead
// of a real ground clamp. A stair step or slope is well under this; the
// subterranean terrain fallback is not.
static constexpr float kMaxWaypointDrop = 4.0f;

// Thin floor over magma (specs/dmr-step453.md Fix B): collision (vmap-only)
// floor confirmation, in yards — probe from navmeshZ + 1.0, accept within 1.0,
// search down 2.0. VMapManager2::getHeight is a pure vmap raycast (StaticMapTree):
// VMAP_INVALID_HEIGHT_VALUE when nothing is hit (IVMapManager.h). Map::GetHeight
// is banned here: it mixes .map terrain and dynamic trees and retries a failed
// vmap lookup with a 10000 yd search.
static constexpr float kMagmaFloorProbeAboveZ = 1.0f;
static constexpr float kMagmaFloorWindowZ = 1.0f;
static constexpr float kMagmaFloorSearchDistZ = 2.0f;

// MagmaHazardPolicy.h mirrors the core's liquid values (it has no core
// includes); these pin the copies to GridMapDefines.h.
static_assert(ai::kMagmaLiquidTypeFlag == MAP_LIQUID_TYPE_MAGMA, "magma type flag differs from the core");
static_assert(ai::kSlimeLiquidTypeFlag == MAP_LIQUID_TYPE_SLIME, "slime type flag differs from the core");
static_assert(ai::kLiquidStatusWaterWalk == static_cast<uint32>(LIQUID_MAP_WATER_WALK), "water-walk status differs from the core");
static_assert(ai::kLiquidStatusInWater == static_cast<uint32>(LIQUID_MAP_IN_WATER), "in-water status differs from the core");

// One "replay kept the stored leg" line per bot per this many seconds: the
// lead measures how often the raw fallback below still runs.
static constexpr time_t kRouteReplayLogSeconds = 60;
static constexpr float kRouteReplayReachYd = 3.0f;
static constexpr float kRouteReplayReachZYd = 5.0f;

// The leg replay (RouteReplayPolicy.h): the navmesh replays the stored
// stretch instead of the spline walking the stored points. `stored` are the
// leg's points past the bot (head first); `botPos` is the live start. Tries
// the leg's end first, then nearer stored points (half the index, a bounded
// number of times), and walks the mesh's answer to the first goal it
// reaches without an absurd detour (a jump down, a gap). Sets `replayedOut`
// and `replayedGoal` (index into `stored`) then. A refused grade falls back
// to the stored points, like getPathStepFrom's own strict answer does.
static bool DispatchPointAirborne(Player* bot, WorldPosition const& pos, float& surfaceOut)
{
    surfaceOut = INVALID_HEIGHT;
    if (!bot || bot->IsFlying() || bot->GetTransport())
        return false;
    Map* const map = bot->GetMap();
    if (!map)
        return false;
    float const surface = map->GetWaterOrGroundLevel(bot->GetPhaseShift(), pos.getX(), pos.getY(), pos.getZ());
    surfaceOut = surface;
    if (!ai::StoredLegHangsInTheAir(pos.getZ(), surface))
        return false;
    WorldPosition probe = pos;
    bool const hasNavmeshFloor = probe.isMmapLoaded(bot->GetInstanceId()) &&
        probe.ClosestCorrectPoint(2.0f, 3.0f, bot->GetInstanceId()) &&
        std::fabs(probe.getZ() - pos.getZ()) <= 3.0f;
    return ai::DispatchPointHangsInTheAir(bot->IsFlying(), bot->GetTransport() != nullptr,
        pos.getZ(), surface, hasNavmeshFloor);
}

static bool ReplayStoredLeg(Player* bot, const WorldPosition& botPos, const std::vector<WorldPosition>& stored,
    std::size_t& replayedGoal, std::vector<WorldPosition>& replayedOut)
{
    replayedOut.clear();
    if (stored.size() < 2)
        return false;
    for (std::size_t goal : ai::RouteReplayGoals(stored.size()))
    {
        WorldPosition const& goalPos = stored[goal];
        if (goalPos.GetMapId() != botPos.GetMapId())
            break;
        std::vector<WorldPosition> meshPath = goalPos.getPathStepFrom(botPos, bot);
        uint32 const type = WorldPosition::LastPathStepType();
        if (type & (ai::kPathTypeNoPath | ai::kPathTypeNotUsingPath | ai::kPathTypeShortcut))
            continue;
        if (meshPath.size() < 2)
            continue;
        float storedLen = 0.0f;
        WorldPosition prev = botPos;
        for (std::size_t i = 0; i <= goal; ++i)
        {
            storedLen += prev.distance(stored[i]);
            prev = stored[i];
        }
        float meshLen = 0.0f;
        for (std::size_t i = 1; i < meshPath.size(); ++i)
            meshLen += meshPath[i - 1].distance(meshPath[i]);
        ai::RouteReplayProbe probe;
        // The mesh path ends on the mesh; a stored point sits a little beside or
        // above it, so "reached" needs room.
        probe.reachable = !(type & ai::kPathTypeIncomplete) && goalPos.isPathTo(meshPath, kRouteReplayReachYd, kRouteReplayReachZYd);
        probe.meshLengthYd = meshLen;
        probe.storedLengthYd = storedLen;
        probe.lastPoint = goal + 1 == stored.size();
        if (!ai::RouteReplayAcceptsProbe(probe))
            continue;
        replayedOut = std::move(meshPath);
        replayedGoal = goal;
        return true;
    }
    return false;
}

// One "move refused: magma" line per bot per this many seconds.
static constexpr time_t kMagmaLogSeconds = 10;

// A bot already standing in magma walks out: spline points within this many
// yards of its own spot are its current footing, not a new entry, so the
// dispatch guard lets them through instead of trapping the bot.
static constexpr float kMagmaWalkOutYd = 3.0f;

// MagmaHazardPolicy.h, MagmaRouteCheckAllowed: maps where the guard has
// actually seen magma, so an unlisted map upgrades to the full guard once its
// own liquid data answers magma. One relaxed flag per map id, written by
// whichever map thread finds the first hit and read on every follow/chase
// tick. A map is learned by MoveTo2's end-point and route checks (every move
// order) and by the melee ring; the follow/chase guard itself runs on listed
// or learned maps only. Map ids are the .map file's three digits (custom ones
// below 1000); anything past the table is simply never learned.
static constexpr uint32 kMagmaSeenMapLimit = 4096;
static std::atomic<bool> gMagmaSeenOnMap[kMagmaSeenMapLimit];

static bool MagmaSeenOnMap(uint32 mapId)
{
    return mapId < kMagmaSeenMapLimit && gMagmaSeenOnMap[mapId].load(std::memory_order_relaxed);
}

static void NoteMagmaSeenOnMap(uint32 mapId)
{
    if (mapId < kMagmaSeenMapLimit)
        gMagmaSeenOnMap[mapId].store(true, std::memory_order_relaxed);
}

// MagmaHazardPolicy.h: the follow/chase guard runs on an instance map where
// magma can be (MagmaGuardApplies, MagmaRouteCheckAllowed). Elsewhere it costs
// nothing at all, terrain queries included: MoveTo2's end-point and route
// checks still learn a map that is missing from the list.
static bool MagmaGuardOn(Player* bot)
{
    return ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()) &&
        ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()), MagmaSeenOnMap(bot->GetMapId()));
}

static void LogMagmaRefusal(Player* bot, LastMovement& lastMove, const WorldPosition& at, const char* what)
{
    time_t const now = time(nullptr);
    if (lastMove.magmaLogAt && now - lastMove.magmaLogAt < kMagmaLogSeconds)
        return;
    lastMove.magmaLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: move refused: magma at %.1f %.1f %.1f (map %u, %s)", (bot->GetName().c_str()), at.getX(),
        at.getY(), at.getZ(), at.GetMapId(), what);
}

// One row per magma decision (site, bot, x/y/z, the z the core's clamp will
// move the bot to, the navmesh z), on the same per-bot clock as the refusal
// line. Level 1: a live check must see these rows with the stock config.
static void LogMagmaMoveZ(Player* bot, LastMovement& lastMove, const char* site, float x, float y,
    ai::MagmaMoveProbe const& move)
{
    time_t const now = time(nullptr);
    if (lastMove.magmaLogAt && now - lastMove.magmaLogAt < kMagmaLogSeconds)
        return;
    lastMove.magmaLogAt = now;
    TB_LOG_BASIC("TortoiseBots: %s: magma %s at %.1f %.1f %.1f: move z %.1f, navmesh z %.1f (map %u)",
        (bot->GetName().c_str()), site, x, y, move.navmeshZ, move.moveZ, move.navmeshZ, bot->GetMapId());
}

// MagmaHazardPolicy.h: whether the route walks into a liquid hazard after dry
// ground (`hazardAt` then says roughly where: the path point ending the leg).
// ONE sampled guard for magma AND slime (round 2): the predicate asks the
// core's liquid at every CutPathBeforeMagma sample (same spacing, same
// traversal), magma always, slime too when `withSlime` (the 0x81, 0x1 and
// swim-out hand-off routes); `hazardIsSlime` tells a slime hit from magma.
static bool RouteEntersLiquidHazard(Player* bot, const WorldPosition& startPos, TravelPath& movePath,
    WorldPosition& hazardAt, bool withSlime, bool& hazardIsSlime)
{
    TerrainInfo const* terrain = bot->GetMap()->GetTerrain();
    std::vector<PathNodePoint>& points = movePath.GetPath();
    std::vector<ai::MagmaPoint> route;
    route.reserve(points.size());
    for (PathNodePoint const& p : points)
    {
        ai::MagmaPoint m;
        m.x = p.point.getX();
        m.y = p.point.getY();
        m.z = p.point.getZ();
        route.push_back(m);
    }
    ai::MagmaPoint start;
    start.x = startPos.getX();
    start.y = startPos.getY();
    start.z = startPos.getZ();
    ai::LiquidHazard hazard = ai::LiquidHazard::None;
    uint32 const mapId = bot->GetMapId();
    ai::MagmaPathCut const cut = ai::CutPathBeforeMagma(start, route, [terrain, mapId, withSlime, &hazard](ai::MagmaPoint const& m)
    {
        LiquidData liquid{};
        ZLiquidStatus const status = TerrainLiquidStatus(terrain, m.x, m.y, m.z + 0.01f, &liquid);
        if (status == LIQUID_MAP_NO_WATER)
            return false;
        ai::LiquidHazard const at = ai::ClassifyLiquidHazard(ClassicLiquidFlags(liquid.type_flags), static_cast<uint32>(status), withSlime);
        if (at == ai::LiquidHazard::None)
            return false;
        hazard = at;
        return true;
    });
    if (!cut.cut)
        return false;
    if (hazard == ai::LiquidHazard::Magma)
        NoteMagmaSeenOnMap(mapId);
    hazardIsSlime = hazard == ai::LiquidHazard::Slime;
    hazardAt = points[cut.keepPoints].point;
    return true;
}

// Ordinary moves: the same sampled guard, magma only (slime does no damage in
// this core and refusing it would strand bots in Undercity).
static bool RouteEntersMagma(Player* bot, const WorldPosition& startPos, TravelPath& movePath, WorldPosition& magmaAt)
{
    bool hazardIsSlime = false;
    return RouteEntersLiquidHazard(bot, startPos, movePath, magmaAt, false, hazardIsSlime);
}

// The magma guard refuses the whole move: nothing is dispatched (no hop to
// the dry part of the route), the caller sees MOVE_FAIL_MAGMA, and the same
// destination is refused from memory for kMagmaRefusalSeconds: from anywhere
// for an end point in magma (`origin` null), from the same origin cell only
// for a route into magma.
static void RefuseMagmaMove(Player* bot, LastMovement& lastMove, const WorldPosition& endPos, const WorldPosition& magmaAt,
    const WorldPosition* origin, const char* what)
{
    std::int64_t const now = static_cast<std::int64_t>(time(nullptr));
    lastMove.magmaRefusal = origin
        ? ai::MagmaRouteRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
              origin->getX(), origin->getY(), origin->getZ(), now)
        : ai::MagmaRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(), now);
    lastMove.moveFailReason = MOVE_FAIL_MAGMA;
    LogMagmaRefusal(bot, lastMove, magmaAt, what);
}

// The magma verdict for ONE point a dispatch is about to send the core to,
// the one-point legs included: the same lowered-z check DispatchMovement's
// waypoint loop runs per point (ai::MagmaAtMoveZ at the z the core's own clamp
// will move the bot to). Round 6's policy applies: a dry navmesh floor more
// than kMagmaDryFloorAboveYd over the clamp reroutes the point there, anything
// else writes the MagmaRefuse row and refuses the whole move before a
// generator exists. A bot already standing in lava keeps walking its own
// footing (kMagmaWalkOutYd) so the guard cannot trap it. `z` is rewritten on a
// reroute; the caller dispatches nothing on false.
static bool DispatchPointMagmaChecked(Player* bot, LastMovement& lastMove, float& x, float& y, float& z,
    const char* site)
{
    if (!ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()) || bot->GetTransport())
        return true;
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, x, y, z);
    if (!move.moveInMagma)
        return true;
    ai::MagmaMoveZPlan const plan = ai::PlanMagmaMoveZ(true, move.moveInMagma, move.navmeshDry,
        move.navmeshZ, move.moveZ);
    if (plan == ai::MagmaMoveZPlan::KeepNavmeshZ)
    {
        z = move.navmeshZ;
        LogMagmaMoveZ(bot, lastMove, site, x, y, move);
        return true;
    }
    float const dx = x - bot->GetPositionX();
    float const dy = y - bot->GetPositionY();
    bool const walkingOut = WorldPosition(bot).isInMagma(bot->GetMap()->GetTerrain()) &&
        dx * dx + dy * dy <= kMagmaWalkOutYd * kMagmaWalkOutYd;
    LogMagmaMoveZ(bot, lastMove, walkingOut ? "walking out" : site, x, y, move);
    if (walkingOut)
    {
        z = move.moveZ;
        return true;
    }
    WorldPosition const magmaAt(bot->GetMapId(), x, y, move.moveZ);
    RefuseMagmaMove(bot, lastMove, magmaAt, magmaAt, nullptr, site);
    return false;
}

// The follow slot / chase goal of HoldFollowOutOfMagma and
// HoldChaseOutOfMagma: magma at the goal, or a route to it that walks into
// magma after dry ground. The goal is probed at the z the core will MOVE the
// bot to (ai::MagmaAtMoveZ: its UpdateAllowedPositionZ clamp), not at the
// unclamped z it was planned at: a slot over a thin floor above magma reads
// dry at the navmesh z and liquid level - 2, inside the lava, at the clamp
// (RFC first-bridge deaths 2026-11-14). `moveOut` carries that probe for the
// decision log. The route is the plain PathFinder (the core's, which excludes
// no liquid) sampled by the SAME guard MoveTo uses (RouteEntersMagma), so a
// hold stands exactly where a MoveTo to that spot would be refused; the
// guard's own rules are in ai::FollowSlotHolds. `magmaAt` is the goal's move
// point or the route's first magma point, for the log.
//
// The route calculation is the expensive half and runs only where magma can
// be (MagmaRouteCheckAllowed): a listed lava instance, or a map whose own
// liquid has answered magma before. Everywhere else the goal's probe stays
// (it is one clamp and one grid read, and it is what learns a map missing
// from the list), the path is skipped.
static bool SlotGoesIntoMagma(Player* bot, const WorldPosition& slot, WorldPosition& magmaAt,
    ai::MagmaMoveProbe* moveOut = nullptr)
{
    if (!ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()))
        return false;
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, slot.getX(), slot.getY(), slot.getZ());
    if (moveOut)
        *moveOut = move;
    if (move.moveInMagma)
    {
        NoteMagmaSeenOnMap(slot.GetMapId());
        magmaAt = WorldPosition(slot.GetMapId(), slot.getX(), slot.getY(), move.moveZ);
        return true;
    }
    bool const routeCheck = ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()),
        MagmaSeenOnMap(bot->GetMapId()));
    if (!routeCheck)
        return false;
    PathGenerator path(bot);
    path.CalculatePath(slot.getX(), slot.getY(), slot.getZ(), false);
    std::vector<WorldPosition> points;
    Movement::PointsArray const& meshPoints = path.GetPath();
    points.reserve(meshPoints.size());
    for (G3D::Vector3 const& p : meshPoints)
        points.push_back(WorldPosition(slot.GetMapId(), p.x, p.y, p.z));
    if (points.size() < 2)
        return false;
    TravelPath route(std::move(points));
    return RouteEntersMagma(bot, WorldPosition(bot), route, magmaAt);
}

// A point the module can move a follower or chaser to instead of the core's
// sinking goal: (x, y) at the navmesh z the leader's own path uses, when that
// z is dry and the core's clamp there is either dry too or rescuable by the
// navmesh z (ai::PlanMagmaMoveZ: dry and more than kMagmaDryFloorAboveYd
// above the clamp). `out` is the point to dispatch; a navmesh z the move
// guard would refuse is no escape (false). One path calculation; the move
// dispatched to `out` plans its own route.
static bool DryNavmeshPoint(Player* bot, float x, float y, float zRef, WorldPosition& out)
{
    PathGenerator path(bot);
    path.CalculatePath(x, y, zRef, false);
    Movement::PointsArray const& points = path.GetPath();
    if (points.size() < 2)
        return false;
    G3D::Vector3 const& end = points.back();
    ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, end.x, end.y, end.z);
    if (!move.navmeshDry)
        return false;
    if (ai::PlanMagmaMoveZ(ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()), move.moveInMagma,
            move.navmeshDry, move.navmeshZ, move.moveZ) == ai::MagmaMoveZPlan::Refuse)
        return false;
    out = WorldPosition(bot->GetMapId(), end.x, end.y, end.z);
    return true;
}

// Mounted follow spacing: the on-foot follow slot (FollowDistance 1.5 yd) is
// smaller than a mount model, so mounted companions parked on top of the
// master and each other after every ride. Out of combat and outside
// instances a mounted bot follows this much further out (mod-playerbots
// MovementAction::Follow also widens the follow distance for mounted bots).
static constexpr float kMountedFollowSpacing = 3.0f;

void MovementAction::CreateWp(Player* wpOwner, float x, float y, float z, float o, uint32 entry, bool important)
{
    float dist = wpOwner->GetDistance(x, y, z);
    float delay = 1000.0f * dist / wpOwner->GetSpeed(MOVE_RUN) + sPlayerbotAIConfig.reactDelay;

    //if(!important)
    //    delay *= 0.25;

    Creature* wpCreature = wpOwner->SummonCreature(entry, x, y, z - 1, o, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(uint32(delay)));
    if (!wpCreature)
        return;

    ai->AddAura(wpCreature, 246);

    if (!important)
        wpCreature->SetObjectScale(0.5f);
}

// The module launches its checked path spline itself; the point generator under it is only the
// "walk in flight" marker (POINT_MOTION_TYPE, speed-change re-path on Update). The core
// PointMovementGenerator launches its own path from Initialize() on the next MotionMaster::Update,
// which stops the live player spline (PlayerSideUnit Stop) and replaces the module's checked route
// with the core pathfinder's. Reuse the spline already flying to the same destination; anything
// else (a reset after an interruption, a different spline) falls back to the core behaviour.
class DispatchedPathPointGenerator : public PointMovementGenerator
{
public:
    DispatchedPathPointGenerator(uint32 id, float x, float y, float z, MovementWalkRunSpeedSelectionMode mode)
        : PointMovementGenerator(id, x, y, z, true, {}, {}, nullptr, nullptr, mode), _x(x), _y(y), _z(z) { }

    bool Initialize(Unit* owner) override
    {
        if (!owner->movespline->Finalized())
        {
            G3D::Vector3 const& dest = owner->movespline->FinalDestination();
            float const dx = dest.x - _x;
            float const dy = dest.y - _y;
            float const dz = dest.z - _z;
            // A speed change pending since launch falls through to the core relaunch below: the reuse branch
            // would clear the pending flag (it rides in TRANSITORY) without ever applying the new speed.
            if (dx * dx + dy * dy + dz * dz < 0.01f && !HasFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING))
            {
                RemoveFlag(MOVEMENTGENERATOR_FLAG_INITIALIZATION_PENDING | MOVEMENTGENERATOR_FLAG_TRANSITORY | MOVEMENTGENERATOR_FLAG_DEACTIVATED);
                AddFlag(MOVEMENTGENERATOR_FLAG_INITIALIZED);
                if (owner->HasUnitState(UNIT_STATE_NOT_MOVE) || owner->IsMovementPreventedByCasting())
                {
                    AddFlag(MOVEMENTGENERATOR_FLAG_INTERRUPTED);
                    owner->StopMoving();
                    return true;
                }
                owner->AddUnitState(UNIT_STATE_ROAMING_MOVE);
                return true;
            }
            // Debug: another spline is still flying to a different destination, so the core point generator will
            // stop it and launch its own path (the override this helper exists to avoid). The gap says how far off.
            if (Player* bot = owner->ToPlayer())
                if (PlayerbotAI* botAi = PlayerbotAIStorage::Instance().GetAI(bot))
                    sPlayerbotAIConfig.logEvent(botAi, "WalkSplineRelaunch", std::to_string((int)std::sqrt(dx * dx + dy * dy + dz * dz)),
                        std::to_string((int)(bot->movespline->timeRemaining())));
        }
        return PointMovementGenerator::Initialize(owner);
    }

    // Any speed change (even of the run speed) makes the core point generator relaunch the spline through its own
    // pathfinder, which keeps a swimmer on the water surface instead of the module's swim depth: the bot jumped up
    // and back at each change. Taurens' run speed rose every 5 s while they swam, so they jerked every 5 s. A swim leg
    // keeps its spline; the next leg takes the new speed.
    bool Update(Unit* owner, uint32 diff) override
    {
        if (owner && owner->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) && !owner->movespline->Finalized() &&
            HasFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING))
            RemoveFlag(MOVEMENTGENERATOR_FLAG_SPEED_UPDATE_PENDING);
        return PointMovementGenerator::Update(owner, diff);
    }

private:
    float _x, _y, _z;
};

// Swimmable water at a point (water or ocean, no magma or slime), whatever its depth: its surface and floor.
bool SwimLiquidRead(TerrainInfo const* terrain, float x, float y, float z, float collisionHeight, float& level,
    float& floorZ)
{
    if (!terrain)
        return false;
    LiquidData liquid{};
    ZLiquidStatus const status = const_cast<TerrainInfo*>(terrain)->GetLiquidStatus(
        PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), x, y, z, Optional<map_liquidHeaderTypeFlags>(),
        &liquid, collisionHeight);
    bool const inWater = (status & (LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER | LIQUID_MAP_WATER_WALK)) != 0;
    if (!inWater)
        return false;
    bool const waterKind = liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Water) ||
        liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Ocean);
    bool const hazardKind = liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Magma) ||
        liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Slime);
    if (!waterKind || hazardKind)
        return false;
    level = liquid.level;
    floorZ = liquid.depth_level;
    return true;
}

// Swimming water at a point (water or ocean, no magma or slime) where a bot floating at its swim z clears the floor: the
// same depth at which a swim leg ends on the bank (FeetReachFloor), so routes, the swim state and the exit agree.
bool SwimWaterAt(TerrainInfo const* terrain, float x, float y, float z, float collisionHeight, float& level,
    float& floorZ)
{
    return SwimLiquidRead(terrain, x, y, z, collisionHeight, level, floorZ) && level > floorZ + 0.01f &&
        !BotSwimPolicy::FeetReachFloor(level, floorZ, collisionHeight);
}

bool ai::IsDeepSwimWaterAt(Player* bot, const WorldPosition& pos)
{
    Map* const map = bot ? bot->FindMap() : nullptr;
    if (!bot || !map || pos.GetMapId() != bot->GetMapId())
        return false;
    float level = 0.0f, floorZ = 0.0f;
    return SwimWaterAt(map->GetTerrain(), pos.getX(), pos.getY(), pos.getZ(), bot->GetCollisionHeight(), level, floorZ);
}

bool ai::SwimExitTailDue(Player* bot, uint32 ownSplineId)
{
    if (!bot || ownSplineId == 0 || !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING))
        return false;
    Movement::MoveSpline const& spline = *bot->movespline;
    if (!spline.Initialized() || spline.Finalized() || spline.GetId() != ownSplineId ||
        spline.timeRemaining() > TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS)
        return false;
    G3D::Vector3 const& end = spline.FinalDestination();
    return !IsDeepSwimWaterAt(bot, WorldPosition(bot->GetMapId(), end.x, end.y, end.z));
}

void ai::AdjustPetWaterRoute(WorldObject const* source, Movement::PointsArray& path)
{
    Pet const* pet = source ? dynamic_cast<Pet const*>(source) : nullptr;
    if (!pet || !pet->IsInWorld() || pet->GetTransport() || pet->IsFlying())
        return;
    Player const* owner = pet->GetOwner();
    if (!owner || !owner->GetSession() || !owner->GetSession()->IsBot())
        return;
    Map* const map = pet->FindMap();
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain)
        return;
    // Deep water is the owner's swim test; the float depth is the pet's own body: the navmesh holds water on its
    // surface, so a pet path over it would lift the pet to the surface and dive it down on every repath.
    float const ownerHeight = owner->GetCollisionHeight();
    float const petHeight = pet->GetCollisionHeight();
    for (G3D::Vector3& p : path)
    {
        float level = 0.0f, floorZ = 0.0f;
        if (!SwimWaterAt(terrain, p.x, p.y, p.z, ownerHeight, level, floorZ))
            continue;
        float const swimZ = BotSwimPolicy::SwimZ(level, petHeight);
        if (!BotSwimPolicy::RoutePointNeedsLowering(p.z, swimZ) || BotSwimPolicy::UnderGround(swimZ, floorZ))
            continue;
        p.z = swimZ;
    }
}

// A full navmesh route from `start` to `target` over the given player/pet area flags (Detour straight path, points
// clamped to the source's walkable height). Used when the core's forced-destination shortcut would cut straight
// through a bank instead of following the navmesh.
bool BuildNavMeshRoute(WorldObject* source, WorldPosition const& start, WorldPosition const& target,
    uint16 includeFlags, std::vector<WorldPosition>& out)
{
    if (!source || !source->FindMap() || source->GetTransport() || target.GetMapId() != source->GetMapId())
        return false;
    start.loadMapAndVMaps(target, source->GetInstanceId());
    tbhost::travel::NavMeshQueryScope navMesh(source->GetMapId(), source->GetInstanceId());
    if (!navMesh.Ready())
        return false;
    dtNavMeshQuery const* const query = navMesh.Query();
    dtQueryFilter filter;
    filter.setIncludeFlags(includeFlags);
    filter.setExcludeFlags(0);
    float const startPoint[VERTEX_SIZE] = { start.getY(), start.getZ(), start.getX() };
    float const endPoint[VERTEX_SIZE] = { target.getY(), target.getZ(), target.getX() };
    float const extents[VERTEX_SIZE] = { 5.0f, 10.0f, 5.0f };
    float startNearest[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    float endNearest[VERTEX_SIZE] = { 0.0f, 0.0f, 0.0f };
    dtPolyRef startRef = INVALID_POLYREF, endRef = INVALID_POLYREF;
    if (dtStatusFailed(query->findNearestPoly(startPoint, extents, &filter, &startRef, startNearest)) || !startRef ||
        dtStatusFailed(query->findNearestPoly(endPoint, extents, &filter, &endRef, endNearest)) || !endRef)
        return false;
    if (!ai::TravelGenPolySnapAllowed(startPoint[1], startNearest[1]) ||
        !ai::TravelGenPolySnapAllowed(endPoint[1], endNearest[1]))
        return false;
    if (std::hypot(endNearest[2] - endPoint[2], endNearest[0] - endPoint[0]) > 2.0f)
        return false;
    constexpr int kMaxPolys = 1024;
    dtPolyRef polys[kMaxPolys];
    int polyCount = 0;
    if (dtStatusFailed(query->findPath(startRef, endRef, startNearest, endNearest, &filter, polys, &polyCount,
            kMaxPolys)) || polyCount < 1 || polys[polyCount - 1] != endRef)
        return false;
    constexpr int kMaxPoints = 1024;
    float straight[kMaxPoints * VERTEX_SIZE];
    int straightCount = 0;
    if (dtStatusFailed(query->findStraightPath(startNearest, endNearest, polys, polyCount, straight, nullptr, nullptr,
            &straightCount, kMaxPoints)) || straightCount < 2)
        return false;
    out.clear();
    out.reserve(straightCount);
    for (int i = 0; i < straightCount; ++i)
    {
        WorldPosition p(source->GetMapId(), straight[i * VERTEX_SIZE + 2], straight[i * VERTEX_SIZE],
            straight[i * VERTEX_SIZE + 1]);
        float z = p.getZ();
        source->UpdateAllowedPositionZ(p.getX(), p.getY(), z);
        p.setZ(z);
        out.push_back(p);
    }
    out.front() = start;
    return true;
}

bool ai::PetWaterLiquidRouteCheck(WorldObject const* source, Movement::PointsArray const& path, bool waterPolys)
{
    (void)waterPolys;
    // The core calls WaterRouteAdjust only for a multi-polygon navmesh route whose polygon list crosses water; a pet
    // following its owner in open water often produces a 2-point route on one water polygon (or a straight shortcut),
    // which skipped the lowering and made the pet rise and bob at the surface. This hook sees every path, so lower
    // the pet's water points here too. Returning false keeps the core's route choice (no avoid-liquid search).
    if (!source || path.size() < 2 || !dynamic_cast<Pet const*>(source))
        return false;
    Pet* const pet = const_cast<Pet*>(dynamic_cast<Pet const*>(source));
    Movement::PointsArray& adjusted = const_cast<Movement::PointsArray&>(path);
    // A pet still on dry land following its owner into the water gets a straight two-point shortcut: the owner slot
    // is under the water surface, so the core's forced destination sees the mesh route end over a yard off and
    // replaces it with a line through the bank. Rebuild the mesh route so the pet walks to the shore and swims in.
    if (adjusted.size() == 2)
    {
        Map* const map = pet->FindMap();
        TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
        float level = 0.0f, floorZ = 0.0f;
        if (terrain &&
            !SwimLiquidRead(terrain, pet->GetPositionX(), pet->GetPositionY(), pet->GetPositionZ(),
                pet->GetCollisionHeight(), level, floorZ) &&
            SwimLiquidRead(terrain, adjusted.back().x, adjusted.back().y, adjusted.back().z,
                pet->GetCollisionHeight(), level, floorZ))
        {
            WorldPosition const start(pet->GetMapId(), pet->GetPositionX(), pet->GetPositionY(), pet->GetPositionZ());
            WorldPosition const target(pet->GetMapId(), adjusted.back().x, adjusted.back().y, adjusted.back().z);
            std::vector<WorldPosition> meshRoute;
            if (BuildNavMeshRoute(pet, start, target,
                    NAV_GROUND | NAV_GROUND_STEEP | NAV_WATER | NAV_MAGMA_SLIME | NAV_ROAD, meshRoute) &&
                meshRoute.size() >= 2)
            {
                adjusted.clear();
                adjusted.reserve(meshRoute.size());
                for (WorldPosition const& p : meshRoute)
                    adjusted.push_back(G3D::Vector3(p.getX(), p.getY(), p.getZ()));
            }
        }
    }
    G3D::Vector3 const start = adjusted.front();
    ai::AdjustPetWaterRoute(source, adjusted);
    adjusted.front() = start;
    return false;
}

// The bot's core movement flags and speed follow its swim state: SetSwim broadcasts the swim start/stop to nearby
// clients, the way a client would for a player entering water.
void SetBotSwimState(Player* bot, bool swim)
{
    if (!bot)
        return;
    if (bot->SetSwim(swim))
        bot->UpdateSpeed(MOVE_SWIM);
}

// Lowers every route point over deep swimmable water to the swim depth and marks it swimLowered (the clamp keeps it),
// returning which points are swim water for the walk/swim leg split.
std::vector<bool> LowerSwimPathForBot(Player* bot, std::vector<WorldPosition>& path)
{
    std::vector<bool> swimPoint(path.size(), false);
    Map* const map = bot ? bot->FindMap() : nullptr;
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!bot || !terrain || bot->GetTransport() || bot->IsFlying() || bot->IsInFlight())
        return swimPoint;
    float const collisionHeight = bot->GetCollisionHeight();
    for (std::size_t i = 0; i < path.size(); ++i)
    {
        WorldPosition& p = path[i];
        if (p.GetMapId() != bot->GetMapId())
            continue;
        float level = 0.0f, floorZ = 0.0f;
        if (!SwimWaterAt(terrain, p.getX(), p.getY(), p.getZ(), collisionHeight, level, floorZ))
            continue;
        swimPoint[i] = true;
        float const swimZ = BotSwimPolicy::SwimZ(level, collisionHeight);
        if (!BotSwimPolicy::RoutePointNeedsLowering(p.getZ(), swimZ) || BotSwimPolicy::UnderGround(swimZ, floorZ))
            continue;
        p.setZ(swimZ);
        p.swimLowered = true;
    }
    return swimPoint;
}

// Inserts a walk point where each swim stretch reaches the bank (BotSwimPolicy::FeetReachFloor), so the swim leg ends in the water
// on the floor and the walk leg climbs the bank from there, on the ground. A segment that leaves the liquid with no floor rising
// before it (a wall) is kept as is.
void AddSwimExitPoints(Player* bot, std::vector<WorldPosition>& path, std::vector<bool>& swimPoint)
{
    Map* const map = bot ? bot->FindMap() : nullptr;
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain || path.size() != swimPoint.size())
        return;
    float const collisionHeight = bot->GetCollisionHeight();
    for (std::size_t i = 0; i + 1 < path.size(); ++i)
    {
        if (!swimPoint[i] || swimPoint[i + 1])
            continue;
        WorldPosition const from = path[i];
        WorldPosition const to = path[i + 1];
        if (from.GetMapId() != bot->GetMapId() || to.GetMapId() != bot->GetMapId())
            continue;
        float level = 0.0f, floorZ = 0.0f;
        if (!SwimLiquidRead(terrain, from.getX(), from.getY(), from.getZ(), collisionHeight, level, floorZ))
            continue;
        // Read just under the surface: the core answers no water for a point under the floor, which the swim z is once the
        // bank rises past it.
        float const probeZ = level - 0.05f;
        float const dx = to.getX() - from.getX();
        float const dy = to.getY() - from.getY();
        float const length = std::hypot(dx, dy);
        if (length < BotSwimPolicy::kSwimExitStep)
            continue;
        enum class Probe { Swimming, Reached, Dry };
        auto probe = [&](float along, float& reachedFloor)
        {
            float probeLevel = 0.0f, probeFloor = 0.0f;
            if (!SwimLiquidRead(terrain, from.getX() + dx * along / length, from.getY() + dy * along / length, probeZ,
                    collisionHeight, probeLevel, probeFloor))
                return Probe::Dry;
            if (!BotSwimPolicy::FeetReachFloor(probeLevel, probeFloor, collisionHeight))
                return Probe::Swimming;
            reachedFloor = probeFloor;
            return Probe::Reached;
        };
        float swimmingAt = 0.0f, stopAt = -1.0f, exitAt = -1.0f, exitFloor = 0.0f;
        for (float along = BotSwimPolicy::kSwimExitStep; along < length; along += BotSwimPolicy::kSwimExitStep)
        {
            Probe const verdict = probe(along, exitFloor);
            if (verdict == Probe::Swimming)
            {
                swimmingAt = along;
                continue;
            }
            stopAt = along;
            if (verdict == Probe::Reached)
                exitAt = along;
            break;
        }
        if (stopAt < 0.0f)
            continue;
        for (int n = 0; n < BotSwimPolicy::kSwimExitRefineSteps; ++n)
        {
            float const mid = (swimmingAt + stopAt) * 0.5f;
            float midFloor = 0.0f;
            Probe const verdict = probe(mid, midFloor);
            if (verdict == Probe::Swimming)
            {
                swimmingAt = mid;
                continue;
            }
            stopAt = mid;
            if (verdict == Probe::Reached)
            {
                exitAt = mid;
                exitFloor = midFloor;
            }
        }
        if (exitAt < 0.0f || length - exitAt < BotSwimPolicy::kSwimExitStep)
            continue;

        std::vector<WorldPosition> added;
        added.emplace_back(bot->GetMapId(), from.getX() + dx * exitAt / length, from.getY() + dy * exitAt / length, exitFloor);
        float const climb = length - exitAt;
        if (climb <= BotSwimPolicy::kClimbMaxLength)
        {
            std::vector<WorldPosition> ground;
            bool leavesGround = false;
            float const searchZ = std::max({ exitFloor, to.getZ(), level }) + 2.0f;
            for (float along = BotSwimPolicy::kClimbStep; along < climb - 0.5f * BotSwimPolicy::kClimbStep;
                along += BotSwimPolicy::kClimbStep)
            {
                float const x = added.front().getX() + dx * along / length;
                float const y = added.front().getY() + dy * along / length;
                float const lineZ = exitFloor + (to.getZ() - exitFloor) * along / climb;
                float const groundZ = map->GetHeight(bot->GetPhaseShift(), x, y, searchZ, true, searchZ - exitFloor + 4.0f);
                if (groundZ <= INVALID_HEIGHT)
                {
                    ground.clear();
                    leavesGround = false;
                    break;
                }
                leavesGround = leavesGround || BotSwimPolicy::ClimbLeavesGround(lineZ, groundZ);
                ground.emplace_back(bot->GetMapId(), x, y, groundZ);
            }
            if (leavesGround)
                added.insert(added.end(), ground.begin(), ground.end());
        }
        path.insert(path.begin() + i + 1, added.begin(), added.end());
        swimPoint.insert(swimPoint.begin() + i + 1, added.size(), false);
        i += added.size();
    }
}

// Inserts a walk point where each walk stretch enters water too deep for the feet (the mirror of AddSwimExitPoints), so the
// walk leg goes on to there and the swim leg starts in deep enough water, not at the last walk point on the beach or in the
// shallows. The point is at the water surface, like the navmesh's other walk points in shallow water, a little before the limit.
void AddSwimEntryPoints(Player* bot, std::vector<WorldPosition>& path, std::vector<bool>& swimPoint)
{
    Map* const map = bot ? bot->FindMap() : nullptr;
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain || path.size() != swimPoint.size())
        return;
    float const collisionHeight = bot->GetCollisionHeight();
    for (std::size_t i = 0; i + 1 < path.size(); ++i)
    {
        if (swimPoint[i] || !swimPoint[i + 1])
            continue;
        WorldPosition const from = path[i];
        WorldPosition const to = path[i + 1];
        if (from.GetMapId() != bot->GetMapId() || to.GetMapId() != bot->GetMapId())
            continue;
        float level = 0.0f, floorZ = 0.0f;
        if (!SwimLiquidRead(terrain, to.getX(), to.getY(), to.getZ(), collisionHeight, level, floorZ))
            continue;
        // Read just under the surface, as for the exit: the shallows under it answer water, the dry bank none.
        float const probeZ = level - 0.05f;
        float const dx = to.getX() - from.getX();
        float const dy = to.getY() - from.getY();
        float const length = std::hypot(dx, dy);
        if (length < BotSwimPolicy::kSwimEntryMinWalk + BotSwimPolicy::kSwimExitStep)
            continue;
        auto swimming = [&](float along)
        {
            float probeLevel = 0.0f, probeFloor = 0.0f;
            return SwimLiquidRead(terrain, from.getX() + dx * along / length, from.getY() + dy * along / length, probeZ,
                       collisionHeight, probeLevel, probeFloor) &&
                !BotSwimPolicy::FeetReachFloor(probeLevel, probeFloor, collisionHeight);
        };
        // The swim point itself is swim water: when no step before it is, the limit lies in the last step before it (a first
        // swim point just past the limit, and the bot swam the whole beach before it).
        float walkingAt = 0.0f, entryAt = length;
        for (float along = BotSwimPolicy::kSwimExitStep; along < length; along += BotSwimPolicy::kSwimExitStep)
        {
            if (swimming(along))
            {
                entryAt = along;
                break;
            }
            walkingAt = along;
        }
        for (int n = 0; n < BotSwimPolicy::kSwimExitRefineSteps; ++n)
        {
            float const mid = (walkingAt + entryAt) * 0.5f;
            if (swimming(mid))
                entryAt = mid;
            else
                walkingAt = mid;
        }
        if (entryAt < BotSwimPolicy::kSwimEntryMinWalk)
            continue;
        // On the floor at the limit itself, the bot read as deep water where it stood and the route recomputed from under the
        // surface swam a few centimetres, forever. Also when the next swim point is right after it: the swim starts there anyway.
        float const entryAlong = std::max(0.0f, walkingAt - BotSwimPolicy::kSwimEntryMargin);
        path.insert(path.begin() + i + 1, WorldPosition(bot->GetMapId(), from.getX() + dx * entryAlong / length,
            from.getY() + dy * entryAlong / length, level));
        swimPoint.insert(swimPoint.begin() + i + 1, false);
        ++i;
    }
}

// A route that leaves deep water and then climbs a slope past what a player can walk makes the bot press against the
// bank forever. Grade its walk part from the first walk point to the end (PermissivePathWalkable's player limit).
bool SwimExitClimbTooSteep(std::vector<WorldPosition> const& path, std::vector<bool> const& swimPoint)
{
    std::size_t firstWalk = 0;
    while (firstWalk < swimPoint.size() && swimPoint[firstWalk])
        ++firstWalk;
    if (firstWalk == 0 || firstWalk >= path.size() || firstWalk + 1 >= path.size())
        return false;
    std::vector<ai::SteepGradePoint> walk;
    walk.reserve(path.size() - firstWalk);
    for (std::size_t i = firstWalk; i < path.size(); ++i)
        walk.push_back({ path[i].getX(), path[i].getY(), path[i].getZ() });
    return !ai::PermissivePathWalkable(walk);
}

// A full navmesh route to `target` that keeps off steep ground (NAV_GROUND_STEEP), so a bot leaving water reaches the
// bank at a climbable slope instead of the way straight up it. Mirrors the core's player area flags minus the steep ones.
bool FindSteepFreePath(Player* bot, WorldPosition const& target, std::vector<WorldPosition>& out)
{
    if (!bot)
        return false;
    WorldPosition const start(bot);
    return BuildNavMeshRoute(bot, start, target, NAV_GROUND | NAV_WATER | NAV_ROAD, out);
}

// A rounded-corner point must still be on walkable ground or in deep water: nearest navmesh polygon within a short
// offset, at roughly the expected height. Dry points snap onto the navmesh surface; water points keep the swim z.
bool PathTurnPointOnMesh(Player* bot, G3D::Vector3& point)
{
    Map* const map = bot ? bot->FindMap() : nullptr;
    if (!bot || !map)
        return false;
    TerrainInfo const* const terrain = map->GetTerrain();
    float level = 0.0f, floorZ = 0.0f;
    bool const swim = SwimWaterAt(terrain, point.x, point.y, point.z, bot->GetCollisionHeight(), level, floorZ);
    WorldPosition probe(bot->GetMapId(), point.x, point.y, point.z);
    if (!probe.isMmapLoaded(bot->GetInstanceId()))
        return false;
    // Roads are walkable ground of their own polygon kind: a ground-only probe failed every point on a road.
    if (!probe.ClosestCorrectPoint(swim ? 1.0f : 0.7f, swim ? 3.0f : 1.2f, bot->GetInstanceId(), swim,
            swim ? 0 : (NAV_GROUND | NAV_ROAD)))
        return false;
    if (std::hypot(probe.getX() - point.x, probe.getY() - point.y) > 0.2f)
        return false;
    if (!swim)
    {
        if (std::fabs(probe.getZ() - point.z) > 0.8f)
            return false;
        point.x = probe.getX();
        point.y = probe.getY();
        point.z = probe.getZ();
        return true;
    }
    if (!SwimWaterAt(terrain, probe.getX(), probe.getY(), probe.getZ(), bot->GetCollisionHeight(), level, floorZ))
        return false;
    point.x = probe.getX();
    point.y = probe.getY();
    point.z = BotSwimPolicy::SwimZ(level, bot->GetCollisionHeight());
    return true;
}

// Two on-mesh endpoints do not make the segment between them walkable: a rounded corner can still cut across a
// fence, a hole or an unwalkable strip between samples. The segment is walked along the navmesh surface (through
// every connected polygon it crosses) before it is launched; a failed walk keeps the original path or corner.
bool PathTurnSegmentOnMesh(Player* bot, G3D::Vector3 const& from, G3D::Vector3 const& to)
{
    tbhost::travel::NavMeshQueryScope navMesh(bot->GetMapId(), bot->GetInstanceId());
    if (!navMesh.Ready())
        return false;
    dtNavMeshQuery const* query = navMesh.Query();
    TerrainInfo const* terrain = bot->FindMap() ? bot->FindMap()->GetTerrain() : nullptr;
    float level = 0.0f, floorZ = 0.0f;
    bool const swim = terrain && SwimWaterAt(terrain, from.x, from.y, from.z, bot->GetCollisionHeight(), level, floorZ);
    dtQueryFilter filter;
    filter.setIncludeFlags(swim ? NAV_WATER : (NAV_GROUND | NAV_ROAD));
    filter.setExcludeFlags(NAV_MAGMA_SLIME | NAV_GROUND_STEEP | (swim ? 0 : NAV_WATER));
    float const startPoint[3] = { from.y, from.z, from.x };
    float const endPoint[3] = { to.y, to.z, to.x };
    float const extend[3] = { swim ? 1.0f : 0.7f, swim ? 3.0f : 1.2f, swim ? 1.0f : 0.7f };
    dtPolyRef startRef = INVALID_POLYREF;
    float startNearest[3];
    if (dtStatusFailed(query->findNearestPoly(startPoint, extend, &filter, &startRef, startNearest)) || !startRef)
        return false;
    float result[3];
    dtPolyRef visited[64];
    int visitedCount = 0;
    if (dtStatusFailed(query->moveAlongSurface(startRef, startNearest, endPoint, &filter, result, visited, &visitedCount, 64)))
        return false;
    float const dx = result[2] - to.x, dy = result[0] - to.y, dz = result[1] - to.z;
    return dx * dx + dy * dy < 0.25f && std::fabs(dz) < 1.2f;
}

// Cuts a path's waypoint corners (Chaikin): each corner is replaced by points a quarter of the way back along the
// incoming leg and out along the outgoing leg, so the bot keeps advancing while its direction changes across the
// cut instead of turning at the waypoint. Any cut that leaves the navmesh is left exactly as it was. Combat,
// instances and battlegrounds keep their raw checked routes.
void SmoothGroundPathTurns(Player* bot, std::vector<G3D::Vector3>& points)
{
    Map* const map = bot ? bot->FindMap() : nullptr;
    if (!bot || !map || points.size() < 3 || bot->IsFlying() || bot->IsInFlight() ||
        bot->IsInCombat() || bot->GetTransport() || map->IsDungeon() || bot->InBattleground())
        return;

    std::vector<G3D::Vector3> smoothed;
    smoothed.reserve(points.size() + 8);
    smoothed.push_back(points.front());
    for (std::size_t i = 1; i + 1 < points.size(); ++i)
    {
        G3D::Vector3 const& prev = points[i - 1];
        G3D::Vector3 const& cur = points[i];
        G3D::Vector3 const& next = points[i + 1];
        ai::PathTurnCut const cut = ai::ChaikinCornerCut(
            ai::PathTurnPoint{prev.x, prev.y, prev.z},
            ai::PathTurnPoint{cur.x, cur.y, cur.z},
            ai::PathTurnPoint{next.x, next.y, next.z});
        G3D::Vector3 candidateIn(cut.incoming.x, cut.incoming.y, cut.incoming.z);
        G3D::Vector3 candidateOut(cut.outgoing.x, cut.outgoing.y, cut.outgoing.z);
        if (!cut.cut || !PathTurnPointOnMesh(bot, candidateIn) || !PathTurnPointOnMesh(bot, candidateOut) ||
            !PathTurnSegmentOnMesh(bot, smoothed.back(), candidateIn) ||
            !PathTurnSegmentOnMesh(bot, candidateIn, candidateOut) ||
            !PathTurnSegmentOnMesh(bot, candidateOut, next))
        {
            smoothed.push_back(cur);
            continue;
        }
        smoothed.push_back(candidateIn);
        smoothed.push_back(candidateOut);
    }
    smoothed.push_back(points.back());
    points.swap(smoothed);
}

bool MovementAction::isPossible()
{
    return ai->CanMove();
}

bool MovementAction::isUseful()
{
    return !ai->HasStrategy("stay", ai->GetState());
}

bool MovementAction::MoveNear(uint32 mapId, float x, float y, float z, float distance)
{
    float angle = GetFollowAngle();
    float const nx = x + cos(angle) * distance;
    float const ny = y + sin(angle) * distance;
    float nz = z;
    bool const floorExempt = bot->IsFlying() || bot->IsInFlight() || bot->GetTransport() ||
        bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
        sServerFacade.IsUnderwater(bot);
    if (!floorExempt && mapId == bot->GetMapId() && !SameLevelFloorHeight(bot->GetMap(), nx, ny, z, nz))
        return false;
    return MoveTo(mapId, nx, ny, nz);
}

// A short walk that never leaves the navmesh: the path comes from the same
// query the routes use (steep ground excluded, stairs allowed), and with no
// real path the bot does not move. The point generator under the spline only
// marks a walk in flight and re-paths in the core when the bot's speed changes.
bool MovementAction::LaunchLandWalk(Player* bot, const WorldPosition& endPos, bool walk, uint32* pathTypeOut,
    char const* actionName)
{
    WorldPosition botPos(bot);
    std::vector<WorldPosition> path = endPos.getPathStepFrom(botPos, bot);
    uint32 const type = WorldPosition::LastPathStepType();
    if (pathTypeOut)
        *pathTypeOut = type;
    if (path.size() < 2)
        return false;
    WorldPosition const& reached = path.back();
    if (ai::ClassifyLandPath(type, botPos.getX(), botPos.getY(), botPos.getZ(),
            reached.getX(), reached.getY(), reached.getZ(), endPos.getX(), endPos.getY(), endPos.getZ()) !=
        ai::LandWalkVerdict::Walk)
        return false;

    PlayerbotAI* const botAi = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!botAi || !botAi->GetAiObjectContext())
        return false;
    LastMovement& lastMove = botAi->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();

    // Apply the same shaft and airborne guards as DispatchMovement so single-point
    // land walks cannot drop down a shaft or walk onto an airborne point.
    std::size_t const shaftAt = ai::FirstShaftIndex(path.size(), [&](std::size_t i, float& x, float& y, float& z)
        { x = path[i].getX(); y = path[i].getY(); z = path[i].getZ(); }, path.size());
    if (shaftAt < path.size())
    {
        TB_LOG_DETAIL("TortoiseBots: %s: land walk stops at a shaft (%.1f %.1f %.1f -> %.1f; walking %u of %u)",
            bot->GetName().c_str(), path[shaftAt - 1].getX(), path[shaftAt - 1].getY(), path[shaftAt - 1].getZ(),
            path[shaftAt].getZ(), static_cast<uint32>(shaftAt), static_cast<uint32>(path.size()));
        lastMove.shaftRefusal = ai::ShaftRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
            botPos.getX(), botPos.getY(), botPos.getZ(), WorldTimer::getMSTime());
        return false;
    }
    std::size_t const airAt = ai::FirstAirborneIndex(path.size(), [&](std::size_t i)
    {
        float surface = INVALID_HEIGHT;
        return DispatchPointAirborne(bot, path[i], surface);
    });
    if (airAt < path.size())
        return false;

    // `reached` is the point the core generator walks to, and the checked
    // step can resolve somewhere other than the asked point: it takes the
    // same magma verdict as every other launch, before the generator exists.
    float reachedX = reached.getX();
    float reachedY = reached.getY();
    float reachedZ = reached.getZ();
    if (!DispatchPointMagmaChecked(bot, lastMove, reachedX, reachedY, reachedZ, "land walk"))
        return false;

    // Keep the navmesh floor Z whenever UpdateAllowedPositionZ would pull a
    // waypoint down below a WMO floor onto subterranean terrain, or down into magma the navmesh point stood clear of.
    std::vector<G3D::Vector3> points = WorldPosition().toPointsArray(path);
    bool const magmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon()) && !bot->GetTransport();
    for (G3D::Vector3& p : points)
    {
        float const navZ = p.z;
        bot->UpdateAllowedPositionZ(p.x, p.y, p.z);
        if (navZ - p.z > kMaxWaypointDrop ||
            (magmaGuard && p.z < navZ && ai::MagmaAtMoveZ(bot, p.x, p.y, p.z).moveInMagma))
            p.z = navZ;
    }

    // Already walking our own spline to this destination in the same walk/run mode: keep it instead of
    // relaunching every turn. (The classify, shaft, airborne and magma checks above have already run for
    // this call, so retaining the checked spline here skips none of them.)
    if (bot->movespline && lastMove.splineId != 0 && lastMove.splineWalk == walk &&
        bot->movespline->Initialized() && !bot->movespline->Finalized() &&
        bot->movespline->GetId() == lastMove.splineId)
    {
        G3D::Vector3 const& fin = bot->movespline->FinalDestination();
        float const dx = fin.x - endPos.getX(), dy = fin.y - endPos.getY(), dz = fin.z - endPos.getZ();
        if (endPos.GetMapId() == bot->GetMapId() && dx * dx + dy * dy + dz * dz < 1.0f)
            return true;
    }

    bot->GetMotionMaster()->Add(new DispatchedPathPointGenerator(endPos.GetMapId(), reachedX, reachedY, reachedZ,
        walk ? MovementWalkRunSpeedSelectionMode::ForceWalk : MovementWalkRunSpeedSelectionMode::ForceRun));
    LogMovementReason(botAi, bot, actionName, "MovePoint", endPos.GetMapId(), reachedX, reachedY, reachedZ);
    SmoothGroundPathTurns(bot, points);
    Movement::MoveSplineInit init(bot);
    init.MovebyPath(points);
    init.SetWalk(walk);
    init.Launch();
    lastMove.splineId = bot->movespline->GetId();
    lastMove.splineWalk = walk;
    lastMove.splineTravel = false;
    return true;
}

// Water, transports, flight and ghosts keep their own movement.
bool MovementAction::WalkChecked(const WorldPosition& endPos, bool walk)
{
    if (!ai->CanMove() || !endPos.isValid() || endPos.GetMapId() != bot->GetMapId() ||
        bot->IsFlying() || bot->IsInFlight() || bot->GetTransport() || !bot->IsAlive() ||
        bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
        sServerFacade.IsUnderwater(bot))
        return false;

    WorldPosition botPos(bot);
    if (botPos.distance(endPos) < sPlayerbotAIConfig.targetPosRecalcDistance)
        return false;

    uint32 type = 0;
    if (!LaunchLandWalk(bot, endPos, walk, &type, getName().c_str()))
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_NO_LAND_PATH;
        AI_VALUE(LastMovement&, "last movement").movePathType = type;
        return false;
    }
    WaitForReach(botPos.distance(endPos));
    return true;
}


bool MovementAction::MoveNear(WorldObject* target, float distance, IdleMobVeto const* veto, bool supportWalkRouteGuard)
{
    if (!target)
        return false;

#ifdef MANGOS
    distance += target->getObjectBoundingRadius();
#endif

    Unit const* targetUnit = target->ToUnit();
    bool const floorExempt = bot->IsFlying() || bot->IsInFlight() || bot->GetTransport() ||
        bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
        sServerFacade.IsUnderwater(bot) || target->GetTransport() ||
        (targetUnit && (targetUnit->IsFlying() || targetUnit->IsInFlight() ||
            targetUnit->IsInWater() || targetUnit->IsUnderWater() ||
            targetUnit->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
            sServerFacade.IsUnderwater(const_cast<Unit*>(targetUnit))));

    float x = target->GetPositionX();
    float y = target->GetPositionY();
    float z = target->GetPositionZ();
    float followAngle = GetFollowAngle();
    for (float angle = followAngle; angle <= followAngle + 2 * M_PI; angle += M_PI_F / 4.0f)
    {
#ifdef CMANGOS
        float dist = distance + BoundingRadius(target);
        target->GetNearPoint(bot, x, y, z, std::min(dist, ai->GetRange("follow")), angle);
#endif
#ifdef MANGOS
        float x = target->GetPositionX() + cos(angle) * distance,
             y = target->GetPositionY()+ sin(angle) * distance,
             z = target->GetPositionZ();
#endif
        if (!floorExempt && !SameLevelFloorHeight(target->GetMap(), x, y, target->GetPositionZ(), z))
            continue;
        if (!bot->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), LINEOFSIGHT_ALL_CHECKS))
            continue;
        // #947: the flee to a member lands only on a point that wakes no unpulled pack.
        if (veto && veto->Wakes(x, y))
            continue;
        bool moved = MoveTo(target->GetMapId(), x, y, z, false, false, false, false, nullptr, supportWalkRouteGuard);
        if (moved)
            return true;
    }

    //ai->TellError("All paths not in LOS");
    return false;
}

bool MovementAction::FlyDirect(const WorldPosition &startPosition, const WorldPosition &endPosition, WorldPosition& movePosition, TravelPath movePath)
{
    //Fly directly.
    return false;
}

bool MovementAction::UseTaxi(PlayerbotAI* ai, uint32 entry, bool /*needNpc*/)
{
    // A graph flight leg boards through the W5 host seam (the core's ActivateTaxi opcode, never instant flight or a
    // teleport); a refusal fails the move so the travel layer drops the target.
    return tbhost::travel::TaxiFly(ai, entry, nullptr);
}

bool MovementAction::UseTransport(PlayerbotAI* ai, uint32 entry, WorldPosition /*dockPosition*/, WorldPosition /*exitPosition*/, bool /*doTeleport*/)
{
    // A graph transport leg arms the W5 ride (the engine tick boards, rides and leaves); the bot waits at the dock while
    // TickRide works, so this is never a boarded answer.
    tbhost::travel::RideBoard(ai, entry, nullptr);
    return false;
}

bool MovementAction::MinimalMove(PlayerbotAI* ai)
{
    if (!sPlayerbotAIConfig.enableMinimalMove)
        return false;

    auto pmo1 = sPerformanceMonitor.start(PERF_MON_ACTION, "minimalMove", ai);

    AiObjectContext* context = ai->GetAiObjectContext();
    Player* bot = ai->GetBot();
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");

    if (bot->IsInFlight())
        return false;

    if (lastMove.lastPath.empty())
        return false;

    time_t now = time(0);

    if (lastMove.nextTeleport > now)
        return false;

    lastMove.nextTeleport = now + sPlayerbotAIConfig.passiveDelay/1000; //For teleports/transports/ect

    std::vector<PathNodePoint>& path = lastMove.lastPath.GetPath();

    auto nextStep = path.begin();

    bool doDelay = true;

    //Taxi handling: Start taxi and remove path until it ends.
    if (nextStep->type == PathNodeType::NODE_FLIGHTPATH)
    {
        // Same-map only (live 2026-10-03: bots on quest/grind trips teleported
        // cross-map onto auctioneer spots). A taxi leg stamped with another
        // map id is a bad path point, not a flight: the hop below would carry
        // the bot there. Refuse it instead so the stale path is dropped and a
        // fresh destination is picked.
        if (nextStep->point.GetMapId() != bot->GetMapId())
        {
            lastMove.lastPath.clear();
            return false;
        }
        if (nextStep->point.sqDistance(bot) > INTERACTION_DISTANCE * INTERACTION_DISTANCE)
        {
            bot->TeleportTo(nextStep->point.ToWorldLocation());

            return true;
        }

        bool didTaxi = UseTaxi(ai, nextStep->entry, false);
        if (!didTaxi)
            return false; // Retain this leg: the taxi was rejected, retry later.

        for (auto& step : path)
        {
            if (step.type == PathNodeType::NODE_FLIGHTPATH && step.entry == nextStep->entry)
                continue;

            lastMove.lastPath.cutTo(step, false); //Remove path until next walk or taxi.
            break;
        }

        return true;
    }

   //Transport handling: If not on transport wait for transport and teleport on it when it's near (and cut to last transport point). If on transport wait until it is near exit and teleport to exit.
    if (nextStep != path.end() && nextStep->type == PathNodeType::NODE_TRANSPORT)
    {
        auto exitStep = std::next(nextStep);

        WorldPosition exitPos = (exitStep != path.end()) ? exitStep->point : nextStep->point;

        bool didTransport = UseTransport(ai, nextStep->entry, nextStep->point, exitPos, true);

        if (!didTransport) //We did not board yet or are on the transport so just wait.
        {
            return true;
        }

        if (bot->GetTransport()) //Just boarded
        {
            PathNodePoint lastStep = *nextStep;

            for (auto& step : path)
            {
                if (step.type == PathNodeType::NODE_TRANSPORT && step.entry == nextStep->entry)
                {
                    lastStep = step;
                    continue;
                }

                break;
            }

            lastMove.lastPath.cutTo(lastStep, false); //Remove path up to last transport point.

            return true;
        }

        //Ready to exit
        lastMove.lastPath.cutTo(*nextStep, true); //Removing boarding point.

        nextStep = path.begin();

        bot->TeleportTo(nextStep->point.ToWorldLocation());

        return true;
    }

    //Skip over stuff we don't walk.
    if (!nextStep->IsWalkable())
    {
        auto it = std::find_if(std::next(nextStep), path.end(), [](const auto& step) {
            return step.isWalkable();
        });

        if (it != path.end())
        {
            nextStep = it;
            doDelay = true;
        }
    }

    if (!nextStep->IsWalkable())
        return false;

    // Same-map only (live 2026-10-03: bots on quest/grind trips teleported
    // cross-map onto auctioneer spots). This hop stands in for a walk: a path
    // point stamped with another map id is a bad point, not a destination.
    // Drop the stale path so a fresh one is built instead of teleporting.
    if (nextStep->point.GetMapId() != bot->GetMapId())
    {
        lastMove.lastPath.clear();
        return false;
    }

    if (ai->HasPlayerNearby(nextStep->point, sWorld->getFloatConfig(CONFIG_LISTEN_RANGE_YELL)))
        return true;

    bot->TeleportTo(nextStep->point.ToWorldLocation());

    if (std::next(nextStep) == path.end())
    {
        lastMove.lastPath.clear();
        return true;
    }

    uint32 time = 0;

    for (auto it = std::next(nextStep); it != path.end(); ++it)
    {
        time += (nextStep->point.distance(bot) / bot->GetSpeed(MOVE_RUN)) * 1000;

        nextStep = it;

        if (!it->IsWalkable() || time > sPlayerbotAIConfig.passiveDelay)
            break;
    }

    lastMove.nextTeleport = now + (time / 1000);

    lastMove.lastPath.cutTo(*nextStep, false);

    return true;
}

bool MovementAction::WaitForTransport()
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");

    // Check if we need to resume transport journey
    if (!lastMove.lastTransportEntry)
        return false;

    Transport* transport = dynamic_cast<Transport*>(bot->GetTransport());

    if (!transport || transport->GetEntry() != lastMove.lastTransportEntry || lastMove.lastPath.GetPath().front().type != PathNodeType::NODE_TRANSPORT || lastMove.lastPath.GetPath().front().entry != lastMove.lastTransportEntry)
    {
        lastMove.lastTransportEntry = 0;
        return false;
    }

    TravelPath path = lastMove.lastPath;

    if(!path.UpcommingSpecialMovement(bot, 0.0f, dynamic_cast<Transport*>(bot->GetTransport())))
        return false;

    PathNodePoint dockPoint = path.GetPath().front();
    PathNodePoint telePoint = *std::next(path.GetPath().begin());

    if (!UseTransport(ai, dockPoint.entry, dockPoint.point, telePoint.point, sPlayerbotAIConfig.transportTeleportType > 0))
        return true;

    lastMove.lastTransportEntry = 0;
    return false;
}

void MovementAction::BeforeExecute()
{
    failNoteMark = AI_VALUE(LastMovement&, "last movement").moveTries;
}

std::string MovementAction::GetFailNote()
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    bool const tried = lastMove.moveTries != failNoteMark;
    return MoveFailNote(MoveFailNoteReason(failNoteMark, lastMove.moveTries, MoveFailReasonName(lastMove.moveFailReason)),
        bot->IsInWater(), bot->IsUnderWater(), bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING), tried ? lastMove.movePathType : 0);
}

std::atomic<uint32_t> MovementAction::routeReuseCount{ 0 };
std::atomic<uint32_t> MovementAction::routeRebuildCount{ 0 };

TravelPath MovementAction::ResolveMovePath(const WorldPosition& startPosition, const WorldPosition& endPosition, Unit* mover, LastMovement& lastMove)
{
    float totalDistance = startPosition.distance(endPosition);
    float maxDistChange = totalDistance * 0.1f;

    // Last long path still leads to roughly the same destination.
    if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPosition) < maxDistChange)
    {
        WorldPosition::LastPathStepType() = lastMove.cachedMovePathType;
        routeReuseCount.fetch_add(1, std::memory_order_relaxed);
        return lastMove.lastPath;
    }

    bool needsLongPath = false;

    if (startPosition.GetMapId() != endPosition.GetMapId())
        needsLongPath = true;
    else if (totalDistance > sPlayerbotAIConfig.sightDistance)
        needsLongPath = true;

    TravelPath outMovePath;

    bool const useNodeRoute = needsLongPath && !sTravelNodeMap.GetNodes().empty() && !bot->InBattleground();
    uint32 rebuiltPathType = 0;

    if (useNodeRoute)
    {
        // A route that stops short of the destination (no node route, or an incomplete
        // navmesh path) misses the check above on every turn, and rebuilding it is the
        // most expensive thing a travelling bot does. Keep walking the route it has for
        // a few seconds while the same question is asked. Nothing downstream changes:
        // the shortcut, clip and dispatch below still run each turn, so a move that
        // fails still fails (and is counted by the caller) at the same cadence.
        if (!lastMove.lastPath.empty())
        {
            WorldPosition const lastBack = lastMove.lastPath.GetBack();
            if (TravelRouteCacheDecide(lastMove.routeCache, WorldTimer::getMSTime(),
                    startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
                    endPosition.GetMapId(), endPosition.getX(), endPosition.getY(), endPosition.getZ(),
                    lastMove.lastPath.GetPath().size(),
                    lastBack.GetMapId(), lastBack.getX(), lastBack.getY(), lastBack.getZ()) == TravelRouteCacheVerdict::Reuse)
            {
                // The rebuild also left its verdict for the TravelMoveFailed row and the
                // off-graph rescue; replay it.
                TravelNodeMap::LastRouteFail() = lastMove.routeCache.routeFail;
                WorldPosition::LastPathStepType() = lastMove.cachedMovePathType;
                routeReuseCount.fetch_add(1, std::memory_order_relaxed);
                return lastMove.lastPath;
            }
        }

        outMovePath = sTravelNodeMap.GetFullPath(startPosition, endPosition, bot); //Pathfind using nodes.
    }
    else
    {
        std::vector<WorldPosition> path = startPosition.GetPathTo(endPosition, bot); //Navemesh pathfinding only.
        rebuiltPathType = WorldPosition::LastPathStepType();

        outMovePath.addPath(path);
    }

    // A route-cache hit returned above, so reaching this line means the route was planned.
    routeRebuildCount.fetch_add(1, std::memory_order_relaxed);

    if (!lastMove.lastPath.empty() && !outMovePath.empty() && lastMove.lastPath.GetBack().distance(endPosition) <= outMovePath.GetBack().distance(endPosition))
    {
        outMovePath = lastMove.lastPath;
        WorldPosition::LastPathStepType() = lastMove.cachedMovePathType;
    }
    else
        lastMove.cachedMovePathType = rebuiltPathType;

    if (useNodeRoute && !outMovePath.empty())
    {
        WorldPosition const back = outMovePath.GetBack();
        lastMove.routeCache = TravelRouteCacheStamp(WorldTimer::getMSTime(),
            startPosition.GetMapId(), startPosition.getX(), startPosition.getY(), startPosition.getZ(),
            endPosition.GetMapId(), endPosition.getX(), endPosition.getY(), endPosition.getZ(),
            back.GetMapId(), back.getX(), back.getY(), back.getZ(),
            TravelNodeMap::LastRouteFail());
    }
    else if (useNodeRoute)
        lastMove.routeCache = TravelRouteCacheEntry();

    // A NOPATH fallback carries no route at all: tag the point so the dispatch
    // below can tell it from a clipped real path and keep failing (retry/drop)
    // instead of walking toward an unreachable target forever. PORTAL with no
    // entry is not a real route node (portals/teleports always carry one).
    if (outMovePath.empty())
        outMovePath.addPoint(PathNodePoint{ endPosition, PathNodeType::NODE_STATIC_PORTAL, 0 });

    return outMovePath;
}
bool MovementAction::HandleSpecialMovement(TravelPath& path)
{
    PathNodePoint currentPoint = path.GetPath().front();
    PathNodePoint nextPoint;
    if (path.GetPath().size() > 1)
        nextPoint = *std::next(path.GetPath().begin());

    //Game object portals: walk to the object and click it through the core's typed game-object use, the way a player
    //would. The transport legs and area triggers below stay the engine's own seams.
    if (currentPoint.type == PathNodeType::NODE_STATIC_PORTAL && currentPoint.entry)
    {
        GameObjectTemplate const* data = sObjectMgr->GetGameObjectTemplate(currentPoint.entry);
        if (!data || data->type != GAMEOBJECT_TYPE_SPELLCASTER)
            return false;

        if (bot->IsMounted())
        {
            if (bot->IsFlying() && WorldPosition(bot).currentHeight() > 10.0f)
                return false;
            ai->Unmount();
        }

        for (ObjectGuid const& guid : AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los"))
        {
            GameObject* go = ai->GetGameObject(guid);
            if (!go || go->GetEntry() != currentPoint.entry)
                continue;

            if (tbhost::UseGameObject(bot, go))
                return true;
        }

        return false;
    }

    if (currentPoint.type == PathNodeType::NODE_AREA_TRIGGER)
    {
        if (currentPoint.entry)
            AI_VALUE(LastMovement&, "last area trigger").lastAreaTrigger = currentPoint.entry;
        else
            return bot->TeleportTo(nextPoint.point.GetMapId(), nextPoint.point.getX(), nextPoint.point.getY(), nextPoint.point.getZ(), nextPoint.point.getO(), TELE_TO_NONE);
    }

    //We are getting 'on' transport.
    if (nextPoint.type == PathNodeType::NODE_TRANSPORT)
    {
        bool usedTransport = UseTransport(ai, nextPoint.entry, nextPoint.point, WorldPosition(), sPlayerbotAIConfig.transportTeleportType > 0);

        uint32 lastTransportEntry = 0;

        if (usedTransport)
            AI_VALUE(LastMovement&, "last movement").lastTransportEntry = nextPoint.entry;

        WaitForReach(1000.0f);
        return true;
    }

    if (currentPoint.type == PathNodeType::NODE_TRANSPORT)
    {
        bool usedTransport = UseTransport(ai, currentPoint.entry, currentPoint.point, nextPoint.point, sPlayerbotAIConfig.transportTeleportType > 0);

        uint32 lastTransportEntry = 0;

        if (!usedTransport)
        {
            if (bot->GetTransport())
                lastTransportEntry = nextPoint.entry;
        }
        else
        {
            if (!bot->GetTransport())
            {
                // The bot rides (TickRide boards and leaves): the travel dispatch leaves it waiting at the dock.
                return true;
            }

            lastTransportEntry = nextPoint.entry;
        }

        if (lastTransportEntry)
            AI_VALUE(LastMovement&, "last movement").lastTransportEntry = lastTransportEntry;

        WaitForReach(1000.0f);
        return true;
    }

    if (nextPoint.type == PathNodeType::NODE_FLIGHTPATH && nextPoint.entry)
        return UseTaxi(ai, nextPoint.entry, true) ? true : false;

    if (nextPoint.type == PathNodeType::NODE_TELEPORT && nextPoint.entry)
    {
        // The hearthstone and the class teleports are 10 s casts: wait for the one in
        // progress instead of declining the leg, which made the travel step walk on
        // and interrupt it every few seconds (live: bots re-hearthing every ~13 s).
        Spell* currentSpell = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        if (currentSpell && currentSpell->m_spellInfo->Id == nextPoint.entry)
            return true;

        bool canCastNow = !bot->IsFlying() || WorldPosition(bot).currentHeight() < 10.0f;

        if (nextPoint.entry == ai::travel_link::kHearthstoneSpell) // Hearthstone
        {
            if (AI_VALUE2(bool, "action useful", "hearthstone") && canCastNow)
                return ai->DoSpecificAction("hearthstone", Event("move action"), true) ? true : false;
        }
        else if (sServerFacade.IsSpellReady(bot, nextPoint.entry) && canCastNow && AI_VALUE2(uint32, "has reagents for", nextPoint.entry) > 0)
        {
            if (AI_VALUE2(uint32, "current mount speed", "self target"))
            {
                ai->Unmount();
            }

            ai->RemoveShapeshift();

            // Cast directly: the "cast" chat command read the spell id as a repeat
            // count after the bot link and never found the spell.
            if (bot->isMoving())
                ai->StopMoving();

            if (ai->CastSpell(nextPoint.entry, bot))
                return true;
        }

        AI_VALUE(LastMovement&, "last movement").setPath(TravelPath());
        return false;
    }

    return false;
}

void MovementAction::UpdateFlyingState(
    WorldPosition& movePosition,
    float totalDistance,
    float originalZ,
    float maxDist,
    bool isWalking)
{
}

bool MovementAction::DispatchMovement(TravelPath movePath, bool generatePath, bool masterWalking, bool exactRoute, bool supportWalkRouteGuard, bool travelDispatch)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    LastMovement& dispatchMove = AI_VALUE(LastMovement&, "last movement");
    // The travel action chains the walk leg from the tail of our own swim leg (TravelLegChainDue): take over from the
    // live swim spline without standing still at the water's edge. Any other dispatch during a swim is no exit.
    bool const swimExitChain = ai::SwimExitTailDue(bot, dispatchMove.splineId);
    G3D::Vector3 oldSwimEnd{};
    if (swimExitChain)
        oldSwimEnd = bot->movespline->FinalDestination();

    bool const desiredWalk = ai::WalkModePolicy::DispatchWalks(masterWalking, bot->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_WALKING));

    // Already walking our own spline to this very destination (a loot/service/combat action re-issuing its
    // MoveTo every turn): keep the flying spline instead of clearing and relaunching it each turn, which read
    // as the bot stepping back and forth in place. A walk/run mode change since launch, or a destination the
    // magma verdict no longer accepts as-is, always falls through to a fresh checked dispatch below. (A
    // swim-exit takeover dispatches a different destination than the swim spline's, so it never matches here.)
    if (!movePath.GetPath().empty() && bot->movespline && dispatchMove.splineId != 0 &&
        dispatchMove.splineWalk == desiredWalk &&
        bot->movespline->Initialized() && !bot->movespline->Finalized() &&
        bot->movespline->GetId() == dispatchMove.splineId)
    {
        WorldPosition const& dest = movePath.GetPath().back().point;
        G3D::Vector3 const& fin = bot->movespline->FinalDestination();
        float const dx = fin.x - dest.getX(), dy = fin.y - dest.getY(), dz = fin.z - dest.getZ();
        if (dest.GetMapId() == bot->GetMapId() && dx * dx + dy * dy + dz * dz < 1.0f)
        {
            float checkedX = dest.getX(), checkedY = dest.getY(), checkedZ = dest.getZ();
            if (DispatchPointMagmaChecked(bot, dispatchMove, checkedX, checkedY, checkedZ, "dispatch point") &&
                std::fabs(checkedX - dest.getX()) < 0.01f && std::fabs(checkedY - dest.getY()) < 0.01f &&
                std::fabs(checkedZ - dest.getZ()) < 0.01f)
                return true;
        }
    }

    bool const desiredWalk = ai::WalkModePolicy::DispatchWalks(masterWalking, bot->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_WALKING));

    // Already walking our own spline to this very destination (a loot/service/combat action re-issuing its
    // MoveTo every turn): keep the flying spline instead of clearing and relaunching it each turn, which read
    // as the bot stepping back and forth in place. A walk/run mode change since launch, or a destination the
    // magma verdict no longer accepts as-is, always falls through to a fresh checked dispatch below. (A
    // swim-exit takeover dispatches a different destination than the swim spline's, so it never matches here.)
    if (!movePath.GetPath().empty() && bot->movespline && dispatchMove.splineId != 0 &&
        dispatchMove.splineWalk == desiredWalk &&
        bot->movespline->Initialized() && !bot->movespline->Finalized() &&
        bot->movespline->GetId() == dispatchMove.splineId)
    {
        WorldPosition const& dest = movePath.GetPath().back().point;
        G3D::Vector3 const& fin = bot->movespline->FinalDestination();
        float const dx = fin.x - dest.getX(), dy = fin.y - dest.getY(), dz = fin.z - dest.getZ();
        if (dest.GetMapId() == bot->GetMapId() && dx * dx + dy * dy + dz * dz < 1.0f)
        {
            float checkedX = dest.getX(), checkedY = dest.getY(), checkedZ = dest.getZ();
            if (DispatchPointMagmaChecked(bot, dispatchMove, checkedX, checkedY, checkedZ, "dispatch point") &&
                std::fabs(checkedX - dest.getX()) < 0.01f && std::fabs(checkedY - dest.getY()) < 0.01f &&
                std::fabs(checkedZ - dest.getZ()) < 0.01f)
                return true;
        }
    }

    mm.Clear();

    // A walk flag an action has just set (MoveToRpgTargetAction) must ride this
    // same dispatch, and a walking bot is never flipped to run here: the core
    // sends a launch's walk/run change with the pre-launch mode restored last,
    // so a run spline launched on walk flags leaves watching clients walking
    // until they reload. Leftover flags are cleared before the next tick's
    // moves are dispatched (PlayerbotAI::DoNextAction); the master's walking is
    // mimicked only through the walkDistance gate above.
    ForcedMovement moveMode = desiredWalk ? FORCED_MOVEMENT_WALK : FORCED_MOVEMENT_RUN;

    std::vector<WorldPosition> path = movePath.GetPointPath();

    // Same-map only (live 2026-10-03: cross-map walks landed on auctioneer
    // spots). A walk point stamped with another map id can never ride a
    // same-map spline: MovePoint below launches on the bot's own map, so a
    // far point with the wrong id walks somewhere unrelated instead of
    // failing. Refuse it so the travel target counts a retry and cools down.
    // Transport/scripted legs are not walks: HandleSpecialMovement consumes
    // them before this dispatch (RideTaxi/UseTransport), so skip them here.
    for (auto const& step : movePath.GetPath())
        if (step.IsWalkable() && step.point.GetMapId() != bot->GetMapId())
            return false;

    // A path that leads nowhere - empty, or only the point the bot stands on - must not be
    // launched: the core rejects a one-point spline (MoveSplineInitArgs::Validate, path[0]
    // is always the current position) and the caller would ask for the same move every
    // tick. Report the failure instead, so the travel target counts a retry and cools down.
    // A clipped route tail (or a sparse first hop cut by the gap rule) can also leave a
    // single point further ahead: that still walks via a plain MovePoint below. The
    // ResolveMovePath NOPATH fallback (a lone entry-less portal point, no route behind
    // it) is not a real path: walking it would DecRetry forever and the unreachable
    // target would never drop. Mesh-hole self-paths and cross-map stubs fail too.
    WorldPosition botPos(bot);
    bool noRouteFallback = false;
    if (!movePath.GetPath().empty())
    {
        const PathNodePoint& front = movePath.GetPath().front();
        noRouteFallback = TravelIsNoRouteFallbackPoint(movePath.GetPath().size(),
            (int)front.type, front.entry);
    }
    bool singlePointMove = !noRouteFallback && path.size() == 1 && path.front().GetMapId() == botPos.GetMapId() &&
        path.front().distance(botPos) >= sPlayerbotAIConfig.targetPosRecalcDistance;
    if (path.size() < 2 && !singlePointMove)
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_DISPATCH_SHORT;
        return false;
    }

    if (singlePointMove)
    {
        // A support walk that cannot state its route (a lone point ahead, no segment where it walks) is no walk under the guard:
        // the route is what the guard reads, so a move without one waits.
        if (supportWalkRouteGuard && ai::StandLeashRouteUnstated(ai, bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource))
        {
            dispatchMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;
            return false;
        }
        // A single point ahead cannot seed a spline (path[0] is the current
        // position). A leg the pathfinder owns (generatePath) walks as a
        // checked launch; a noPath/fly/swim leg keeps its plain MovePoint.
        // The hazard rewrite is skipped: with no segment there is nothing to
        // bend around a hazard. This point IS what the dispatch hands the
        // core (a clipped route tail can clamp into lava even when the end
        // point MoveTo2 probed was dry), so it takes the same magma verdict
        // as every spline waypoint before either launch below.
        WorldPosition movePosition = path.back();
        float airSurface = INVALID_HEIGHT;
        if (DispatchPointAirborne(bot, movePosition, airSurface))
        {
            TB_LOG_DETAIL("TortoiseBots: %s: move dispatch refuses a point in the air (%.1f %.1f %.1f, surface %.1f)",
                bot->GetName().c_str(), movePosition.getX(), movePosition.getY(), movePosition.getZ(), airSurface);
            dispatchMove.moveFailReason = MOVE_FAIL_INVALID_DEST;
            dispatchMove.setPath(TravelPath());
            return false;
        }
        // When generatePath is true, WalkChecked -> LaunchLandWalk resolves the live
        // navmesh path and checks FirstShaftIndex on actual segments; avoid refusing
        // single-point stair moves upfront on the raw chord before navmesh pathing.
        bool const singleShaftCheck = !generatePath && !bot->IsFlying() && !bot->IsInFlight() && !bot->GetTransport() && !bot->IsInWater() &&
            !bot->IsUnderWater() && !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING);
        if (singleShaftCheck && ai::SegmentIsShaft(botPos.getX(), botPos.getY(), botPos.getZ(),
                movePosition.getX(), movePosition.getY(), movePosition.getZ(), false))
        {
            TB_LOG_DETAIL("TortoiseBots: %s: single-point move dispatch stops at a shaft (%.1f %.1f %.1f -> %.1f)",
                bot->GetName().c_str(), botPos.getX(), botPos.getY(), botPos.getZ(), movePosition.getZ());
            dispatchMove.shaftRefusal = ai::ShaftRefusalFor(movePosition.GetMapId(), movePosition.getX(),
                movePosition.getY(), movePosition.getZ(), botPos.getX(), botPos.getY(), botPos.getZ(),
                WorldTimer::getMSTime());
            dispatchMove.moveFailReason = MOVE_FAIL_INVALID_DEST;
            dispatchMove.setPath(TravelPath());
            return false;
        }
        float checkedX = movePosition.getX();
        float checkedY = movePosition.getY();
        float checkedZ = movePosition.getZ();
        if (!DispatchPointMagmaChecked(bot, dispatchMove, checkedX, checkedY, checkedZ, "dispatch point"))
        {
            dispatchMove.setPath(TravelPath());
            return false;
        }
        movePosition = WorldPosition(movePosition.GetMapId(), checkedX, checkedY, checkedZ);
        if (!generatePath)
        {
            // A noPath/fly/swim leg keeps its plain launch (a MovePoint with
            // pathfinding): these legs asked for no module route, so only the
            // point itself is checked.
            uint32 moveOptions = (moveMode == FORCED_MOVEMENT_WALK) ? MOVE_WALK_MODE : MOVE_RUN_MODE;
            moveOptions |= MOVE_PATHFINDING;
            mm.MovePoint(movePosition.GetMapId(),
                movePosition.getX(),
                movePosition.getY(),
                movePosition.getZ(),
                (moveOptions & MOVE_PATHFINDING) != 0, {}, {},
                (moveOptions & MOVE_WALK_MODE) ? MovementWalkRunSpeedSelectionMode::ForceWalk : MovementWalkRunSpeedSelectionMode::ForceRun);
            WaitForReach(botPos.distance(movePosition));
            // Codex r16: a single-point walk is a guarded route too: recorded, so the supervision reads it against the live idle packs
            // (a patrol entering its route after the launch) and judges the spline the point generator launches again after an interruption.
            if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))
                ai::StandLeashRouteForget(bot);
            else if (supportWalkRouteGuard)
                ai::StandLeashRouteRemember(bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource);
            return true;
        }
        if (!WalkChecked(movePosition, moveMode == FORCED_MOVEMENT_WALK))
        {
            dispatchMove.setPath(TravelPath());
            return false;
        }
        if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))
            ai::StandLeashRouteForget(bot);
        else if (supportWalkRouteGuard)
            ai::StandLeashRouteRemember(bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource);
        return true;
    }

    // The hazard rewrite and the stored-leg replay below both re-path the
    // points; an exact route (the mine step-out's scored path) must reach the
    // spline as checked.
    bool const hazardRewrote = exactRoute ? false : GeneratePathAvoidingHazards(path);
    if (path.size() < 2)
    {
        AI_VALUE(LastMovement&, "last movement").moveFailReason = MOVE_FAIL_HAZARD_SHORT;
        return false; // the hazard rewrite left nothing to walk
    }

    // The stored stretch only says where to go: ask the live navmesh for a
    // path from the bot to the leg's end and walk that instead; when the end
    // cannot be reached, try a nearer stored point (half the index, a bounded
    // number of times). Only on land, and never over a hazard rewrite (which
    // keeps its own bent shape) or an exact route: a mesh answer over a water
    // or missing leg must never replace the stored points. The fallback keeps
    // today's stored points, rate-limited on its own stamp so the lead can
    // measure how often it still runs.
    LastMovement& replayLog = AI_VALUE(LastMovement&, "last movement");
    bool usedStoredFallback = false;
    std::size_t navmeshPointCount = 0;
    if (!exactRoute && !hazardRewrote && ai::RouteReplayApplies(hazardRewrote,
            bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
            sServerFacade.IsUnderwater(bot)))
    {
        std::vector<WorldPosition> replayPath;
        std::size_t replayedGoal = 0;
        if (ReplayStoredLeg(bot, botPos, path, replayedGoal, replayPath))
        {
            // Walk the mesh's answer to the goal, then the stored tail past
            // it: progress (makeShortCut, leg chaining) still matches the
            // bot's position to stored points within TooCloseDistance.
            navmeshPointCount = replayPath.size();
            replayPath.insert(replayPath.end(), path.begin() + replayedGoal + 1, path.end());
            path = std::move(replayPath);
        }
        else
            usedStoredFallback = true;
    }
    bool const liveNavmeshType =
        (dispatchMove.movePathType & (ai::kPathTypeNormal | ai::kPathTypeIncomplete)) != 0 &&
        (dispatchMove.movePathType & (ai::kPathTypeNoPath | ai::kPathTypeNotUsingPath | ai::kPathTypeShortcut)) == 0;
    if (!navmeshPointCount && !exactRoute && !hazardRewrote && !usedStoredFallback && liveNavmeshType)
        navmeshPointCount = path.size();

    // Refuse or trim any waypoint hanging in the air across every multi-point
    // branch (stored fallback, replayed prefix with stored tail, hazard
    // rewrite, water transition, or fresh 2-point path). Keep the grounded
    // prefix before the first airborne point in path order; fail the move
    // when none remains.
    float airSurface = INVALID_HEIGHT;
    std::size_t const airAt = ai::FirstAirborneIndex(path.size(), [&](std::size_t i)
    {
        float surface = INVALID_HEIGHT;
        bool const airborne = DispatchPointAirborne(bot, path[i], surface);
        if (airborne)
            airSurface = surface;
        return airborne;
    });
    // A stored stretch down (or up) a lift shaft is no walk: stop at its edge, the lift
    // logic (MoveToTravelTargetAction::TryMesaLift) or a re-route takes it from there.
    // Live navmesh segments (< navmeshPointCount) allow short spiral-stair steps up to
    // kNavmeshStairMaxDzYd while sheer floor drops and stored lift shafts still stop.
    bool const shaftCheck = !bot->IsFlying() && !bot->IsInFlight() && !bot->GetTransport() && !bot->IsInWater() &&
        !bot->IsUnderWater() && !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING);
    std::size_t const shaftAt = !shaftCheck ? path.size() : ai::FirstShaftIndex(path.size(), [&](std::size_t i, float& x, float& y, float& z)
        { x = path[i].getX(); y = path[i].getY(); z = path[i].getZ(); }, navmeshPointCount);
    if (shaftAt < path.size())
    {
        TB_LOG_DETAIL("TortoiseBots: %s: move dispatch stops at a shaft (%.1f %.1f %.1f -> %.1f; walking %u of %u)",
            bot->GetName().c_str(), path[shaftAt - 1].getX(), path[shaftAt - 1].getY(), path[shaftAt - 1].getZ(),
            path[shaftAt].getZ(), static_cast<uint32>(shaftAt), static_cast<uint32>(path.size()));
        path.resize(shaftAt);
        if (path.size() < 2)
        {
            WorldPosition const& shaftDest = movePath.GetBack();
            dispatchMove.shaftRefusal = ai::ShaftRefusalFor(shaftDest.GetMapId(), shaftDest.getX(), shaftDest.getY(),
                shaftDest.getZ(), botPos.getX(), botPos.getY(), botPos.getZ(), WorldTimer::getMSTime());
            replayLog.moveFailReason = MOVE_FAIL_INVALID_DEST;
            dispatchMove.setPath(TravelPath());
            return false;
        }
    }
    if (airAt < path.size())
    {
        TB_LOG_DETAIL("TortoiseBots: %s: move dispatch bypasses a point in the air (%.1f %.1f "
            "%.1f, surface %.1f; walking %u of %u)", bot->GetName().c_str(), path[airAt].getX(),
            path[airAt].getY(), path[airAt].getZ(), airSurface, static_cast<uint32>(airAt),
            static_cast<uint32>(path.size()));
        path.resize(airAt);
        if (path.size() < 2)
        {
            replayLog.moveFailReason = MOVE_FAIL_INVALID_DEST;
            dispatchMove.setPath(TravelPath());
            return false;
        }
    }
    else if (usedStoredFallback)
    {
        time_t const now = time(nullptr);
        if (now - replayLog.routeReplayLogAt >= kRouteReplayLogSeconds)
        {
            replayLog.routeReplayLogAt = now;
            TB_LOG_DETAIL("TortoiseBots: %s: route replay kept the stored leg (%u points) to %.1f %.1f %.1f",
                (bot->GetName().c_str()), static_cast<uint32>(path.size()),
                path.back().getX(), path.back().getY(), path.back().getZ());
        }
    }

    // The spline replaces path[0] with the bot's own position; a reused route after a leg stop may still start behind
    // it. Anchor on the bot and drop the leading points it already stands on, so the walk/swim split sees the real next
    // segment (a short leg near a shore would otherwise look like a zero-length leg at the bot's feet).
    WorldPosition const splineStart(bot);
    for (std::size_t i = 0; i < path.size(); ++i)
    {
        if (path[i].distance(splineStart) < 0.6f)
        {
            if (i > 0)
                path.erase(path.begin(), path.begin() + i);
            break;
        }
    }
    path.front() = splineStart;
    while (path.size() > 1 && path[1].distance(splineStart) < 0.6f)
        path.erase(path.begin() + 1);
    if (swimExitChain && path.size() >= 2)
    {
        // The smooth-cut route can start at the nearest vertex ahead (the shore point) and the spline replaces path[0]
        // with the bot; keep that shore point between the live position and the rest of the walk when it was dropped.
        WorldPosition const shore(bot->GetMapId(), oldSwimEnd.x, oldSwimEnd.y, oldSwimEnd.z);
        if (path[1].distance(shore) > 0.5f && path[1].distance(splineStart) > shore.distance(splineStart) + 0.5f)
            path.insert(path.begin() + 1, shore);
    }

    // Lower deep open water route points to the swim z and mark them (walk/swim legs are split below).
    std::vector<bool> swimPoint = LowerSwimPathForBot(bot, path);
    AddSwimExitPoints(bot, path, swimPoint);
    if (SwimExitClimbTooSteep(path, swimPoint))
    {
        WorldPosition const target = path.back();
        std::vector<WorldPosition> steepFree;
        if (FindSteepFreePath(bot, target, steepFree))
        {
            std::vector<bool> steepFreeSwim = LowerSwimPathForBot(bot, steepFree);
            AddSwimExitPoints(bot, steepFree, steepFreeSwim);
            if (!SwimExitClimbTooSteep(steepFree, steepFreeSwim))
            {
                path = std::move(steepFree);
                swimPoint = std::move(steepFreeSwim);
            }
        }
    }
    AddSwimEntryPoints(bot, path, swimPoint);
    std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(path);
    float size = WorldPosition().GetPathLength(path);

    // Hoisted for the magma floor guard below: the loop runs per path
    // point, the two liquid lookups only on a lowered point.
    TerrainInfo const* dispatchTerrain = bot->GetMap()->GetTerrain();
    bool const dispatchMagmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon());
    bool botMagmaChecked = false;
    bool botInMagma = false;

    // Only a point the route lowering moved (WorldPosition::swimLowered) is kept against the core's clamp: a shallow
    // waypoint the clamp raised from under the floor is no lowered point and takes the floor.
    for (std::size_t i = 0; i < pointPath.size(); ++i)
    {
        G3D::Vector3& p = pointPath[i];
        bool const swimLowered = i < path.size() && path[i].swimLowered;
        if (Transport* botTransport = dynamic_cast<Transport*>(bot->GetTransport()))
        {
            Position const world = botTransport->GetPositionWithOffset(Position(p.x, p.y, p.z));
            p.x = world.GetPositionX();
            p.y = world.GetPositionY();
            p.z = world.GetPositionZ();
        }
        float const navmeshZ = p.z;
        bot->UpdateAllowedPositionZ(p.x, p.y, p.z);
        // ORIGINAL clamp, before either restore path below: the magma/slime
        // classification must see what the core produced, not what the stair
        // workaround already restored.
        float const clampedZ = p.z;
        // A lowered swim point sits a body's depth under the surface; the clamp raises some water points (a WMO deck's liquid
        // level), which would put the bot back on top of the pool. Keep the lowered z; wet water is no stair floor either, so
        // the two restores below are not for it.
        bool navmeshWetWater = false;
        if (swimLowered && !bot->GetTransport() && clampedZ > navmeshZ)
            p.z = navmeshZ;
        bool const magmaFloorLowered = p.z < navmeshZ;
        bool const waypointBigDrop = navmeshZ - clampedZ > kMaxWaypointDrop;
        if (swimLowered && !bot->GetTransport() && magmaFloorLowered && waypointBigDrop)
        {
            WorldPosition const point(bot->GetMapId(), p.x, p.y, navmeshZ);
            navmeshWetWater = !point.isInMagma(dispatchTerrain) && !point.isInSlime(dispatchTerrain) &&
                (point.isInWater() || point.isUnderWater());
        }
        // Cheap first: the clamped point's liquid status is usually dry, so
        // it gates the navmesh lookup and the vmap query behind it. Both
        // WorldPosition overloads are null-terrain safe.
        bool magmaFloorClampedWet = false;
        bool magmaFloorClampedMagma = false;
        bool magmaFloorNavmeshWet = false;
        if (!bot->GetTransport() && magmaFloorLowered && dispatchMagmaGuard)
        {
            bool const clampedMagma =
                WorldPosition(bot->GetMapId(), p.x, p.y, clampedZ).isInMagma(dispatchTerrain);
            bool const clampedSlime = !clampedMagma &&
                WorldPosition(bot->GetMapId(), p.x, p.y, clampedZ).isInSlime(dispatchTerrain);
            if (clampedMagma || clampedSlime)
            {
                magmaFloorClampedWet = true;
                magmaFloorClampedMagma = clampedMagma;
                magmaFloorNavmeshWet =
                    WorldPosition(bot->GetMapId(), p.x, p.y, navmeshZ).isInMagma(dispatchTerrain);
            }
        }
        // Crypt stairs (issue #217): a 3D navmesh waypoint carries the true
        // floor elevation. UpdateAllowedPositionZ re-derives the floor with a
        // downward raycast; when that ray starts underneath an uphill step it
        // misses the structure and the waypoint is clamped to the
        // subterranean terrain fallback - the bot then walks through the
        // floor. Keep the navmesh elevation on a big dry drop only: a big
        // drop into magma/slime (an unconfirmed polygon over a hole or an
        // open liquid pool) needs the confirmed-floor path below instead.
        float stairSurface = INVALID_HEIGHT;
        bool const stairAirborne = !bot->GetTransport() && !bot->IsFlying() &&
            ai::StoredLegHangsInTheAir(navmeshZ, clampedZ) &&
            DispatchPointAirborne(bot, WorldPosition(bot->GetMapId(), p.x, p.y, navmeshZ), stairSurface);
        bool const stairRestore = !stairAirborne && ai::KeepStairNavmeshZ(magmaFloorLowered,
            navmeshZ - clampedZ > kMaxWaypointDrop, magmaFloorClampedWet || navmeshWetWater);
        if (stairRestore)
            p.z = navmeshZ;
        // Thin floor over magma (specs/dmr-step453.md Fix B): over a WMO
        // magma bed under a floor the core's GetWaterOrGroundLevel answers
        // liquid level - 2 (swim=true, LIQUID_MAP_ABOVE_WATER), inside the
        // magma; the 2.35 yd drop there is under the stair limit above.
        // Keep the navmesh floor only when the core's COLLISION (vmap-only,
        // no .map terrain, no dynamic tree) height confirms a real floor at
        // the navmesh point: a dry navmesh z alone is no proof (bridged or
        // eroded point over a hole, or a polygon a little above open lava).
        // The vmap query runs only on the guard path that would otherwise
        // restore — small drops want it (the thin floor), big drops too
        // (the hole the stair path above refused to restore blindly).
        bool magmaFloorConfirmed = false;
        bool magmaFloorGuardFire = false;
        if (!bot->GetTransport() && magmaFloorLowered && dispatchMagmaGuard && magmaFloorClampedWet &&
            !magmaFloorNavmeshWet && !stairRestore)
        {
            // VMapManager2::getHeight is a pure vmap raycast down from
            // navmeshZ + 1.0 over 2.0 yd: it reaches a thin floor at the
            // navmesh point but not the lava bed or a deck far below/above.
            // VMAP_INVALID_HEIGHT_VALUE (IVMapManager.h) means no hit.
            float const collisionFloor = VMAP::VMapFactory::createOrGetVMapManager()->getHeight(
                bot->GetMapId(), p.x, p.y, navmeshZ + kMagmaFloorProbeAboveZ, kMagmaFloorSearchDistZ);
            magmaFloorConfirmed = collisionFloor > VMAP_INVALID_HEIGHT_VALUE &&
                fabs(collisionFloor - navmeshZ) <= kMagmaFloorWindowZ;
            magmaFloorGuardFire = ai::KeepNavmeshZOverMagma(dispatchMagmaGuard, magmaFloorLowered,
                true, false, magmaFloorConfirmed);
        }
        if (magmaFloorGuardFire)
        {
            p.z = navmeshZ;
            time_t const now = time(nullptr);
            if (!dispatchMove.magmaLogAt || now - dispatchMove.magmaLogAt >= kMagmaLogSeconds)
            {
                dispatchMove.magmaLogAt = now;
                TB_LOG_DETAIL("TortoiseBots: %s: waypoint kept on the floor over magma at %.1f %.1f %.1f (clamp %.2f)",
                    (bot->GetName().c_str()), p.x, p.y, navmeshZ, clampedZ);
            }
        }
        // The spline sends this z, and the core's clamp put it in the magma:
        // over a thin floor above liquid, UpdateAllowedPositionZ answers
        // liquid level - 2 (GetWaterOrGroundLevel, swim=true), while the
        // navmesh floor the leader walks is 2 yd up (RFC first-bridge deaths
        // 2026-11-14: the follower died at surface - 2). Send the dry navmesh
        // z when it is above the clamp (the floor the leader uses), and
        // refuse the whole move otherwise: never launch a spline into lava.
        bool const magmaMoveSinks = magmaFloorClampedMagma && !stairRestore && !magmaFloorGuardFire;
        if (magmaMoveSinks && dispatchMagmaGuard)
        {
            ai::MagmaMoveProbe move;
            move.navmeshZ = navmeshZ;
            move.moveZ = clampedZ;
            move.moveInMagma = true;
            move.navmeshDry = !magmaFloorNavmeshWet;
            move.navmeshOverrides = move.navmeshDry &&
                navmeshZ - clampedZ > ai::kMagmaDryFloorAboveYd;
            ai::MagmaMoveZPlan const plan = ai::PlanMagmaMoveZ(true, move.moveInMagma,
                move.navmeshDry, move.navmeshZ, move.moveZ);
            if (plan == ai::MagmaMoveZPlan::KeepNavmeshZ)
            {
                p.z = navmeshZ;
                LogMagmaMoveZ(bot, dispatchMove, "clamped waypoint", p.x, p.y, move);
            }
            else
            {
                // A bot already standing in lava walks out: the route's first
                // points are wet because it walks them, and refusing them
                // would trap it there. Only points away from its own spot
                // (the ones it would newly walk into) are refused.
                if (!botMagmaChecked)
                {
                    botMagmaChecked = true;
                    botInMagma = WorldPosition(bot).isInMagma(dispatchTerrain);
                }
                float const dx = p.x - bot->GetPositionX();
                float const dy = p.y - bot->GetPositionY();
                bool const walkingOut = botInMagma &&
                    dx * dx + dy * dy <= kMagmaWalkOutYd * kMagmaWalkOutYd;
                LogMagmaMoveZ(bot, dispatchMove, walkingOut ? "walking out" : "clamped waypoint", p.x, p.y, move);
                if (!walkingOut)
                {
                    WorldPosition const magmaAt(bot->GetMapId(), p.x, p.y, clampedZ);
                    RefuseMagmaMove(bot, dispatchMove, magmaAt, magmaAt, nullptr, "clamped waypoint");
                    // The route is checked whole before any generator exists,
                    // so a refused waypoint launches nothing at all.
                    return false;
                }
            }
        }
    }

    // Launch one continuous walk or swim leg per dispatch: walking and swimming use different speeds and animations,
    // and the next leg starts from where this one ends on the following tick.
    // A first segment of a few centimetres that only switches between walking and swimming takes the next point's mode
    // (BotSwimPolicy::kSwimMinSwitchLeg): its spline would end at once and be dispatched again every tick.
    if (swimPoint.size() >= 2 && pointPath.size() >= 2 && swimPoint[0] != swimPoint[1] &&
        (pointPath[1] - pointPath[0]).length() < ai::BotSwimPolicy::kSwimMinSwitchLeg)
        swimPoint[0] = swimPoint[1];
    ai::BotSwimPolicy::RouteLeg leg = ai::BotSwimPolicy::FirstRouteLeg(swimPoint);
    if (swimExitChain)
    {
        // Starting from the swim leg's last water point and reaching the first walk point within a short tail: launch
        // that walk leg (and the dry stretch after it) now instead of letting the swim spline stop at the water's edge.
        std::size_t firstWalk = 0;
        while (firstWalk < swimPoint.size() && swimPoint[firstWalk])
            ++firstWalk;
        if (firstWalk < swimPoint.size())
        {
            float walkDist = 0.0f;
            WorldPosition prev = path.front();
            for (std::size_t i = 1; i <= firstWalk && i < path.size(); ++i)
            {
                walkDist += path[i].distance(prev);
                prev = path[i];
            }
            if (walkDist <= 4.0f)
            {
                leg.swim = false;
                leg.end = firstWalk;
                while (leg.end + 1 < swimPoint.size() && !swimPoint[leg.end + 1])
                    ++leg.end;
            }
        }
    }
    std::size_t const legPoints = std::min(pointPath.size(), std::max<std::size_t>(leg.end + 1, 2));
    if (legPoints < pointPath.size())
    {
        pointPath.resize(legPoints);
        path.resize(legPoints);
    }
    bool const swimLeg = leg.swim;
    float const legSpeed = swimLeg ? bot->GetSpeed(MOVE_SWIM) :
        ((moveMode == FORCED_MOVEMENT_WALK) ? bot->GetSpeed(MOVE_WALK) : bot->GetSpeed(MOVE_RUN));
    // A swim leg swims straight from point to point: no drift, no rounded corners.
    if (!swimLeg)
        SmoothGroundPathTurns(bot, pointPath);
    if (pointPath.size() >= 2)
    {
        size = 0.0f;
        for (std::size_t i = 1; i < pointPath.size(); ++i)
            size += (pointPath[i] - pointPath[i - 1]).length();
    }

    // dmn-r9c: a support walk's guard reads the route this spline walks, not the point the reach aimed at: on a switchback an
    // earlier waypoint is as close to the patient as the chosen casting point, so a route checked up to that waypoint and then
    // dispatched as a fresh path to the point can still bend through an idle pack. It reads the points the launch gets, after
    // every rewrite (resolved, hazard-rewritten, air-trimmed and height-clamped: a clamp that lowers a waypoint can bring it
    // into an idle unit's reach its unclamped height cleared), behind the bot's own 3D start, whose floor can differ from the
    // first waypoint's. A route too short to read is no walk either (the start alone states where the member stands, nothing
    // about where it goes).
    if (supportWalkRouteGuard)
    {
        std::vector<WorldPosition> walkedRoute;
        walkedRoute.reserve(pointPath.size() + 1);
        walkedRoute.push_back(botPos);
        for (G3D::Vector3 const& p : pointPath)
            walkedRoute.push_back(WorldPosition(bot->GetMapId(), p.x, p.y, p.z));
        if (walkedRoute.size() < 2 ||
            ai::StandLeashRouteVetoed(ai, bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource, walkedRoute))
        {
            dispatchMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;
            dispatchMove.setPath(TravelPath());
            return false;
        }
    }

    // The spline below is what moves the bot. The point generator stays under
    // it, aimed at the last CHECKED point: code that asks "is a walk in
    // flight" reads POINT_MOTION_TYPE (the ghost corpse run), and it re-paths
    // in the core when the speed changes. Created only here, after the magma
    // verdict, so a refused endpoint never reaches a generator and the one
    // created keeps any dry navmesh z the check restored.
    SetBotSwimState(bot, swimLeg);
    mm.Add(new DispatchedPathPointGenerator(path.back().GetMapId(), pointPath.back().x, pointPath.back().y,
        pointPath.back().z,
        (moveMode == FORCED_MOVEMENT_WALK) ? MovementWalkRunSpeedSelectionMode::ForceWalk : MovementWalkRunSpeedSelectionMode::ForceRun));

    Movement::MoveSplineInit init(bot);
    init.MovebyPath(pointPath);
    init.SetWalk(moveMode == FORCED_MOVEMENT_WALK);
    init.Launch();
    // dmn-r10: the guarded route is the spline just launched, dispatched unchanged. The point generator left under it re-paths in the core
    // after a speed change or a root; the supervision (StandLeashRouteSupervise, every engine tick) judges any other spline that takes its
    // place with the same guard and stops one that fails it.
    // A hazard step-out is recorded too, with its source: it replaces the guarded walk it interrupts, and the supervision must end the
    // record at once, not judge the escape (Codex r9).
    if (supportWalkRouteGuard ||
        ((exactRoute ? ai::StandLeashSource::Hazard : leashSource) == ai::StandLeashSource::Hazard && ai::StandLeashHoldsMember(ai, bot)))
        ai::StandLeashRouteRemember(bot, exactRoute ? ai::StandLeashSource::Hazard : leashSource);
    dispatchMove.splineId = bot->movespline->GetId();
    // Spline ownership for travel chaining (TravelLegChainDue) belongs to actual travel dispatches only; the
    // splineId stamp itself stays for every module leg (swim-state preservation reads it for all of them).
    // Travel ownership follows the dispatch's origin (the travel site passed by MoveTo2), not the action type:
    // a travel action's support walk is not a travel leg, and a travel leg dispatched through a helper is one.
    dispatchMove.splineTravel = travelDispatch;
    dispatchMove.splineWalk = moveMode == FORCED_MOVEMENT_WALK;

    if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))
        ai::StandLeashRouteForget(bot);
    // The spline keeps walking server-side; wake the next turn a margin
    // BEFORE this leg ends so the travel action can chain the next leg in
    // the same Execute instead of standing still until a fresh turn.
    if (swimLeg)
    {
        // WaitForReach counts at run speed: convert the swim leg's own time, up to its exit tail, into that distance.
        float const runSpeed = bot->GetSpeed(MOVE_RUN);
        float const swimTime = legSpeed > 0.1f ? size / legSpeed : size / runSpeed;
        float const marginTime = static_cast<float>(TRAVEL_SWIM_EXIT_CHAIN_REMAIN_MS) / 1000.0f;
        WaitForReach((swimTime > marginTime ? swimTime - marginTime : swimTime) * runSpeed);
        return true;
    }
    float const chainMarginDist = static_cast<float>(TRAVEL_LEG_CHAIN_REMAIN_MS) / 1000.0f * bot->GetSpeed(MOVE_RUN);
    // A travel leg shorter than the margin waits for its whole walk instead of waking at once in the tail window;
    // any other movement keeps the immediate wake it had before chaining existed.
    float const chainWait = size > chainMarginDist ? size - chainMarginDist
        : (travelDispatch ? size : 0.0f);
    WaitForReach(chainWait);
    return true;
}


bool ai::BotLiquidRead(Player* bot, float& level, float& floorZ, bool& hazard)
{
    level = 0.0f;
    floorZ = 0.0f;
    hazard = false;
    Map* const map = bot ? bot->GetMap() : nullptr;
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain)
        return false;
    // The liquid under the bot's own point, read the way the core reads it for the bot's own IsUnderWater (vmap liquid first, then
    // the map grid). The earlier read asked the terrain's water-or-ground level, which answers only where the map GRID is loaded: a
    // dungeon built of models alone (Blackfathom Deeps) has no grid, so it answered "invalid height" with the ground left at 0 and
    // every bot there read as "not in deep water", whatever the core said (live: 38 BreathWatchSeen rows, all deep=0, breath 0 ms).
    LiquidData liquid;
    ZLiquidStatus const status = const_cast<TerrainInfo*>(terrain)->GetLiquidStatus(bot->GetPhaseShift(), terrain->GetId(),
        bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), Optional<map_liquidHeaderTypeFlags>(), &liquid,
        bot->GetCollisionHeight());
    if (status == LIQUID_MAP_NO_WATER || status == LIQUID_MAP_ABOVE_WATER)
        return false;
    level = liquid.level;
    floorZ = liquid.depth_level;
    // Lava and slime are no water to settle onto (the liquid status bits do not say which liquid it is).
    hazard = liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Magma) || liquid.type_flags.HasFlag(map_liquidHeaderTypeFlags::Slime);
    return true;
}

bool ai::DeepWaterUnder(Player* bot, float& level, float& groundZ)
{
    if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || !bot->IsAlive() || bot->GetTransport())
        return false;
    // Only a bot whose cached liquid read says it stands in, under or on water is probed: walking on top of a deep pool is the
    // case the settle exists for, and IsInWater() alone does not report it (WATER_WALK is no IN_WATER bit).
    ZLiquidStatus const liquid = bot->GetLiquidStatus();
    if (!(liquid & (LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER | LIQUID_MAP_WATER_WALK)))
        return false;
    bool hazard = false;
    if (!BotLiquidRead(bot, level, groundZ, hazard) || hazard)
        return false;
    return level > groundZ + 0.01f && BotSwimPolicy::IsDeep(level, groundZ, bot->GetCollisionHeight());
}

bool ai::SettleSwimZ(PlayerbotAI* ai, Player* bot, Unit* anchor, float followRange)
{
    if (!ai || !bot || !bot->IsAlive() || bot->GetTransport() || bot->IsInFlight() || bot->IsFlying())
        return false;
    float level = 0.0f, groundZ = 0.0f;
    if (!DeepWaterUnder(bot, level, groundZ))
        return false;
    // In combat only a bot under water whose breath timer runs out is surfaced (a melee chase under an underwater boss would
    // drown otherwise); every other combat tick keeps the fight's own movement. The breath is the core's mirror timer; -1 means
    // it cannot drown (water breathing, dead).
    int32 const breathLeft = bot->GetMirrorTimerLeft(BREATH_TIMER);
    if (!BotSwimPolicy::CombatSettleAllowed(bot->IsInCombat(), bot->IsUnderWater(), breathLeft))
        return false;
    if (sServerFacade.isMoving(bot) || !bot->movespline->Finalized())
        return false;
#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
    if (BossMovementOwnedByTactics(ai, bot))
        return false;
#endif
    float const swimZ = BotSwimPolicy::SwimZ(level, bot->GetCollisionHeight());
    float dx = 0.0f, dy = 0.0f, dz = 0.0f;
    if (anchor && anchor != bot)
    {
        dx = anchor->GetPositionX() - bot->GetPositionX();
        dy = anchor->GetPositionY() - bot->GetPositionY();
        dz = anchor->GetPositionZ() - bot->GetPositionZ();
    }
    if (!BotSwimPolicy::ShouldSettle(true, false, bot->GetPositionZ(), swimZ, dx, dy, dz, followRange,
            bot->IsUnderWater()))
        return false;
    // Bounded: three orders in each window, so a bot that cannot surface is not ordered up every tick.
    LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    uint32 const nowMs = WorldTimer::getMSTime();
    if (!lastMove.swimSettleWindowMs ||
        WorldTimer::getMSTimeDiff(lastMove.swimSettleWindowMs, nowMs) >= BotSwimPolicy::kSettleWindowMs)
    {
        lastMove.swimSettleWindowMs = nowMs;
        lastMove.swimSettleTries = 0;
    }
    if (lastMove.swimSettleTries >= BotSwimPolicy::kSettleTriesPerWindow)
        return false;
    ++lastMove.swimSettleTries;
    bot->GetMotionMaster()->MovePoint(0, bot->GetPositionX(), bot->GetPositionY(), swimZ, false);
    LogMovementReason(ai, bot, "settle swim", "MovePoint", bot->GetMapId(),
        bot->GetPositionX(), bot->GetPositionY(), swimZ);
    return true;
}

bool ai::SurfacingForBreath(PlayerbotAI* ai)
{
    if (!ai || !ai->GetAiObjectContext())
        return false;
    LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    if (!lastMove.breathSurfaceSinceMs)
        return false;
    Player* const bot = ai->GetBot();
    // The action that owns the flag does not run while the bot is dead or its move is refused, so a surfacing can outlive the bot
    // or the water. Dropping it here lets the queued orders flow and the run's pending orders fail instead of waiting forever.
    bool const alive = bot && bot->IsAlive();
    bool const inWater = bot && bot->GetLiquidStatus() != LIQUID_MAP_NO_WATER;
    if (BotSwimPolicy::BreathSurfaceStale(alive, inWater, WorldTimer::getMSTime(), lastMove.breathSurfaceSinceMs))
    {
        lastMove.breathSurfaceSinceMs = 0;
        return false;
    }
    return true;
}

bool ai::SurfaceForBreath(PlayerbotAI* ai, Player* bot)
{
    if (!ai || !ai->GetAiObjectContext())
        return false;
    LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
    if (!bot || !ai::DungeonRunSwimOn(bot->GetMapId()) || !bot->IsAlive() || bot->GetTransport() || bot->IsInFlight() ||
        bot->IsFlying())
    {
        lastMove.breathSurfaceSinceMs = 0;
        return false;
    }
    float level = 0.0f, groundZ = 0.0f;
    bool const deep = DeepWaterUnder(bot, level, groundZ);
    // The core's own word on drowning is its under-water state, not the deep-water probe: a bot whose head is under any liquid
    // runs the breath timer, so the rule needs no depth, no liquid type and no ground read to start (live: the probe said "not
    // deep" for bots at 0 ms of breath). The probe only gives the surface level to swim to.
    bool const submerged = bot->IsUnderWater();
    if (!deep && !submerged && !lastMove.breathSurfaceSinceMs)
        return false;
    uint32 const nowMs = WorldTimer::getMSTime();
    int32 const breathLeft = bot->GetMirrorTimerLeft(BREATH_TIMER);
    // A disabled timer from water breathing is not a countdown: the bot cannot drown and keeps its fight or follow (the dead are
    // refused above). Only a disabled timer with no breathing aura is the unknown case the rule waits out.
    if (breathLeft < 0 && bot->HasAuraType(SPELL_AURA_WATER_BREATHING))
    {
        lastMove.breathSurfaceSinceMs = 0;
        lastMove.breathRetrySinceMs = 0;
        return false;
    }
    if (!submerged)
    {
        // Surfaced: the head is out of the water. While the bot is still over the pool (ABOVE_WATER), hold it there until the
        // breath is full or the minute is spent; over dry land the surfacing ends.
        if (bot->GetLiquidStatus() == LIQUID_MAP_NO_WATER)
        {
            lastMove.breathSurfaceSinceMs = 0;
            lastMove.breathRetrySinceMs = 0;
            return false;
        }
        BotSwimPolicy::BreathWatch const held = BotSwimPolicy::BreathWatchStep(false, breathLeft, nowMs,
            lastMove.breathUnderwaterSinceMs, lastMove.breathSurfaceSinceMs, lastMove.breathRetrySinceMs);
        return held == BotSwimPolicy::BreathWatch::Hold;
    }
    BotSwimPolicy::BreathWatch const step = BotSwimPolicy::BreathWatchStep(true, breathLeft, nowMs,
        lastMove.breathUnderwaterSinceMs, lastMove.breathSurfaceSinceMs, lastMove.breathRetrySinceMs);
    if (step == BotSwimPolicy::BreathWatch::None || step == BotSwimPolicy::BreathWatch::End)
        return false;
    if (step == BotSwimPolicy::BreathWatch::Surface)
    {
        TB_LOG_DETAIL("TortoiseBots: surface for breath: %s breath %d s", bot->GetName().c_str(),
            breathLeft > 0 ? breathLeft / 1000 : 0);
        // The detail line needs TB_LOG_DETAIL; the bot event row is the one a live run can always read.
        sPlayerbotAIConfig.logEvent(ai, "BreathWatchSurface", "surface",
            "breath=" + std::to_string(breathLeft) + "ms");
    }
    // The surface to swim to: the deep-water read when it holds, else the bot's own liquid read (a lava or slime pool, or a pool
    // the deep rule refuses), else a point well above the bot (the move ends at the surface).
    bool haveLevel = deep;
    if (!haveLevel)
    {
        float lvl = 0.0f, floorZ = 0.0f;
        bool hazard = false;
        if (BotLiquidRead(bot, lvl, floorZ, hazard) && lvl > bot->GetPositionZ())
        {
            level = lvl;
            haveLevel = true;
        }
    }
    float const surfaceZ = BotSwimPolicy::SurfaceTargetZ(haveLevel, level, bot->GetPositionZ());
    bot->GetMotionMaster()->MovePoint(0, bot->GetPositionX(), bot->GetPositionY(), surfaceZ, false);
    LogMovementReason(ai, bot, "surface for breath", "MovePoint", bot->GetMapId(),
        bot->GetPositionX(), bot->GetPositionY(), surfaceZ);
    return true;
}

Unit* MovementAction::GetMover(Player* bot)
{
    return bot;
}

static constexpr time_t kSwimHandoffLogSeconds = 10;

static void LogSwimHandoff(Player* bot, LastMovement& lastMove, const char* kind, const WorldPosition& endPos, float yd,
    uint32 coreType, size_t routePoints, float routeYd, const std::string& line)
{
    time_t const now = time(nullptr);
    if (lastMove.swimHandoffLogAt && now - lastMove.swimHandoffLogAt < kSwimHandoffLogSeconds)
        return;
    lastMove.swimHandoffLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: swim hand-off (%s) to %.1f %.1f %.1f, %.1f yd (core path 0x%x; own route %u points, "
        "%.1f yd; swim line: %s)", (bot->GetName().c_str()), kind, endPos.getX(), endPos.getY(), endPos.getZ(), yd, coreType,
        static_cast<uint32>(routePoints), routeYd, line.c_str());
}

// The hand-off's refusal line (round 1, Codex + Opus 2026-10-25): a stall the hand-off will not take
// logs why, rate-limited on the same stamp as a taken hand-off, so the run leader can tell a stall
// from a quiet old-style failure. `kind` names the branch that refused ("core path", "core line",
// "swim out"); `reason` names the check ("clipped", "magma", "slime").
static void LogSwimHandoffRefused(Player* bot, LastMovement& lastMove, const char* kind, const char* reason,
    const WorldPosition& endPos, uint32 coreType, size_t routePoints, float routeYd)
{
    time_t const now = time(nullptr);
    if (lastMove.swimHandoffLogAt && now - lastMove.swimHandoffLogAt < kSwimHandoffLogSeconds)
        return;
    lastMove.swimHandoffLogAt = now;
    TB_LOG_DETAIL("TortoiseBots: %s: swim hand-off refused (%s: %s) to %.1f %.1f %.1f (core path 0x%x; own route %u points, "
        "%.1f yd)", (bot->GetName().c_str()), kind, reason, endPos.getX(), endPos.getY(), endPos.getZ(), coreType,
        static_cast<uint32>(routePoints), routeYd);
}

// A hand-off leg run through the SAME ClipPath (hostile/hazard + packHold) as an ordinary route (round
// 1: the hand-off used to run before ClipPath and swim through packs, enemies and hazards). Each 2-point
// segment is clipped on its own: the brief's "2-point line" has no travelled tail, so the window start
// cannot cut it, but an enemy ("ClipPath" melee clip), a hazard or a pack hold on the segment shortens
// it and the hand-off is refused. Returns false when any segment clips.
static bool SwimHandoffLegClear(PlayerbotAI* ai, Unit* mover, bool ignoreEnemyTargets, PackHoldResult* packHold,
    const std::vector<WorldPosition>& leg)
{
    if (leg.size() < 2)
        return false;
    for (size_t i = 1; i < leg.size(); ++i)
    {
        TravelPath clipped;
        clipped.addPath({ leg[i - 1], leg[i] });
        clipped.ClipPath(ai, mover, ignoreEnemyTargets, packHold);
        // Any clip shortens the segment: the walked route would not be the validated line.
        if (clipped.GetPointPath().size() < 2)
            return false;
    }
    return true;
}

// The support walk's idle-pack guard for a hand-off line: the same one DispatchMovement runs on a finished route (the member
// first, then the line). A guarded hand-off that cannot name the route it will swim never launches it.
static bool SwimHandoffSupportWalkVetoed(PlayerbotAI* ai, Player* bot, bool supportWalkRouteGuard,
    std::vector<WorldPosition> const& line, ai::StandLeashSource source)
{
    if (!supportWalkRouteGuard)
        return false;
    // The core replaces the launched spline's first vertex with the swimmer's actual position, so the route read starts at that 3D
    // position and a first waypoint on the same ground spot is that vertex, not a second one: its own height (the swimmer can be
    // above or below it) is never what the first leg walks.
    std::vector<WorldPosition> walkedRoute;
    walkedRoute.reserve(line.size() + 1);
    WorldPosition const botPos(bot);
    walkedRoute.push_back(botPos);
    for (size_t i = 0; i < line.size(); ++i)
        if (i > 0 || !ai::StandLeashHandoffFirstIsStart(botPos.getX(), botPos.getY(), line[i].getX(), line[i].getY()))
            walkedRoute.push_back(line[i]);
    return walkedRoute.size() < 2 || ai::StandLeashRouteVetoed(ai, bot, source, walkedRoute);
}

// SwimPathPolicy.h ChooseSwimHandoff: a bot in water whose own route makes no progress hands the move to the
// core's own swim (0x81 or the mid-water 0x11 shortcut via MovePoint with pathfinding, 0x1 by walking the
// module's spline over the core's clipped points) or swims up and out to a shore point at the waterline.
// Round 1 runs every hand-off route through the SAME ClipPath (hostile/hazard + packHold) as an ordinary route,
// guards the walked 0x1 path (not the chord) against magma, and refuses slime and groundless swim-out ends. The
// cheap gates come first: a route that walks never costs a path query.
MovementAction::SwimHandoffResult MovementAction::SwimHandoff(const WorldPosition& startPos, const WorldPosition& endPos,
    TravelPath& movePath, LastMovement& lastMove, PackHoldResult* packHold, bool ignoreEnemyTargets,
    bool supportWalkRouteGuard)
{
    if (!(bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING)))
        return SwimHandoffResult::NotTaken;
    // Round 1 (a): a follow that holds before packs keeps the old behaviour: never hand off.
    if (packHold != nullptr)
        return SwimHandoffResult::NotTaken;
    std::vector<WorldPosition> const route = movePath.GetPointPath();
    ai::SwimHandoffFacts f;
    f.inWater = true;
    f.excluded = ai->IsRealPlayer() || bot->GetTransport() || bot->IsFlying() || bot->IsInFlight() ||
        endPos.GetMapId() != bot->GetMapId();
    // Round 1: a 1-point route far away is not "no progress": its distance is its progress.
    f.routeEndFromBot = route.empty() ? 0.0f : route.back().distance(startPos);
    f.endFromBot = startPos.distance(endPos);
    if (f.excluded || !(f.endFromBot > ai::kSwimNoProgressYd) || f.routeEndFromBot > ai::kSwimNoProgressYd)
        return SwimHandoffResult::NotTaken;

    PathGenerator path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.CalculatePath(endPos.getX(), endPos.getY(), endPos.getZ(), false);
    f.coreType = static_cast<uint32>(path.GetPathType());
    G3D::Vector3 const coreEnd = path.GetActualEndPosition();
    Map* const map = bot->GetMap();
    bool const isShortcut0x11 = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath);
    f.coreLineHitsModel = isShortcut0x11
        ? !MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ(),
            coreEnd.x, coreEnd.y, coreEnd.z + 0.5f, false)
        : !MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ(),
            coreEnd.x, coreEnd.y, coreEnd.z, false);
    TerrainInfo const* const terrain = map->GetTerrain();
    LiquidData here{};
    f.swimmableHere = TerrainSwimmable(terrain, startPos.getX(), startPos.getY(), startPos.getZ(), 1.5f, &here);
    f.endSwimmable = TerrainSwimmable(terrain, endPos.getX(), endPos.getY(), endPos.getZ());
    // Custom raid shaft dive (Fix 2): for the mid-water 0x11 shortcut, the end must be in water too.
    // Sampled at +0.5 yd like SwimPathFits' sight test, so the floor under the end is not read as a wall.
    if (f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath))
    {
        LiquidData endData{};
        std::uint32_t const endStatus = TerrainLiquidStatus(terrain, endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f,
            &endData);
        f.endInWater = ai::SwimSampleInWater(endStatus, ClassicLiquidFlags(endData.type_flags));
    }
    f.endGroundYd = std::sqrt(startPos.sqDistance2d(endPos));
    float const surfaceZ = here.level - ai::kSwimOutSurfaceDepthYd;
    f.endFromSurfaceYd = f.swimmableHere ? endPos.getZ() - here.level : 1000.0f;
    // Round 1: the swim-out end must have ground under it (a floor query within 1 yd below it).
    if (f.swimmableHere && !f.endSwimmable)
    {
        float const floorZ = MapHeight(map, endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f);
        f.endHasGround = floorZ > INVALID_HEIGHT && endPos.getZ() - floorZ >= 0.0f && endPos.getZ() - floorZ <= 1.0f;
    }
    else
        f.endHasGround = false;
    f.surfaceLineClear = f.swimmableHere &&
        MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ() + 0.5f,
            startPos.getX(), startPos.getY(), surfaceZ, true) &&
        MapLineOfSight(map, startPos.getX(), startPos.getY(), surfaceZ,
            endPos.getX(), endPos.getY(), endPos.getZ() + 0.5f, true);
    ai::SwimHandoff const kind = ai::ChooseSwimHandoff(f);
    // Round 1: name the stall the hand-off will not take (the brief's "model on the line, over
    // 100 yd" cases), rate-limited on the hand-off stamp. Anything else silent stays silent: it is
    // the old behaviour (on land, walking, a land line, a partial path), not a stall. Fix 2 covers the
    // 0x11 shortcut too when both ends are in water; a refused 0x11 falls through to the swim-out below.
    bool const swimShortcutWanted = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeUnderwater) ||
        (f.coreType == (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath) && f.swimmableHere && f.endInWater);
    if (kind == ai::SwimHandoff::None)
    {
        if (f.inWater && !f.excluded && f.endFromBot > ai::kSwimNoProgressYd &&
            f.routeEndFromBot <= ai::kSwimNoProgressYd && swimShortcutWanted)
        {
            if (f.coreLineHitsModel)
                LogSwimHandoffRefused(bot, lastMove, "core line", "model on the line", endPos, f.coreType,
                    route.size(), f.routeEndFromBot);
            else if (!(f.endFromBot <= ai::kSwimHandoffMaxLineYd))
                LogSwimHandoffRefused(bot, lastMove, "core line", "over 100 yd", endPos, f.coreType,
                    route.size(), f.routeEndFromBot);
        }
        return SwimHandoffResult::NotTaken;
    }

    // The 0x1 core path, as the module's own spline over the core's points (round 1 (b)/(2)):
    // the core's MovePoint would recompute a different route; the module walks exactly the path
    // it validated. It runs through the SAME ClipPath (hostile/hazard + packHold) as an ordinary
    // route; a cut route is dispatched when 2+ points remain, else the hand-off is refused.
    // path.getPath()[0] is the bot's own spot, so it is kept once, not duplicated (a zero-length
    // first leg would freeze the spline: Launch overwrites legs[0] with the live position).
    std::vector<WorldPosition> coreRoute;
    if (kind == ai::SwimHandoff::CoreLine && f.coreType == ai::kPathTypeNormal)
    {
        for (G3D::Vector3 const& p : path.GetPath())
        {
            WorldPosition const wp(bot->GetMapId(), p.x, p.y, p.z);
            if (coreRoute.empty() && wp.distance(startPos) < 0.1f)
                continue;
            coreRoute.push_back(wp);
        }
        coreRoute.insert(coreRoute.begin(), startPos);
        if (coreRoute.size() < 2)
            return SwimHandoffResult::NotTaken;
        TravelPath clipped;
        clipped.addPath(coreRoute);
        clipped.ClipPath(ai, bot, ignoreEnemyTargets, packHold);
        std::vector<WorldPosition> const kept = clipped.GetPointPath();
        if (kept.size() < coreRoute.size())
        {
            if (kept.size() < 2)
            {
                // The clip cut the core's route to nothing (an enemy or a hazard near the follower, which starts behind the lead).
                // A member of a bot-led run swims the lead's live line instead, with the swim mode on: the lead is already
                // swimming it, the line is bounded by the hand-off cap and every sample of it must lie in the run's swim water.
                // The line is a straight server spline, so it takes the core line's own checks: it must be in sight, and no
                // hostile's reach or hazard's range may touch it. A blocked or touched line keeps the old clipped refusal,
                // named after the check.
                Player* const lead = RunLeadOf(bot, ai);
                TerrainInfo const* const terrain = map->GetTerrain();
                WorldPosition const leadPos(lead ? lead->GetMapId() : bot->GetMapId(), lead ? lead->GetPositionX() : 0.0f,
                    lead ? lead->GetPositionY() : 0.0f, lead ? lead->GetPositionZ() : 0.0f);
                float const leadYd = lead ? startPos.distance(leadPos) : 0.0f;
                char const* refusal = "clipped";
                if (ai::DungeonRunSwimOn(bot->GetMapId()) && lead && lead->IsAlive() && !lead->IsBeingTeleported() &&
                    !lead->GetTransport() && !lead->IsFlying() && !lead->IsInFlight() && lead->GetMap() == map &&
                    lead->GetInstanceId() == bot->GetInstanceId() &&
                    ai::SwimHandoffLeadRouteAllowed(true, leadYd, RunSwimWaterAt(terrain, startPos.getX(), startPos.getY(), startPos.getZ()),
                        RunSwimWaterAt(terrain, leadPos.getX(), leadPos.getY(), leadPos.getZ())) &&
                    RunSwimLineInWater(terrain, startPos, leadPos))
                {
                    if (!MapLineOfSight(map, startPos.getX(), startPos.getY(), startPos.getZ(), leadPos.getX(),
                            leadPos.getY(), leadPos.getZ(), false))
                        refusal = "clipped (lead line blocked)";
                    else if (RunLeadLineBlocked(ai, bot, ignoreEnemyTargets, startPos, leadPos))
                        refusal = "clipped (lead line clipped)";
                    else
                    {
                        std::vector<WorldPosition> const leadLine{ startPos, leadPos };
                        if (SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, leadLine, leashSource))
                        {
                            lastMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;
                            lastMove.setPath(TravelPath());
                            LogSwimHandoffRefused(bot, lastMove, "lead route", "support walk pack", endPos,
                                f.coreType, route.size(), f.routeEndFromBot);
                            return SwimHandoffResult::Refused;
                        }
                        std::vector<G3D::Vector3> const pointPath = WorldPosition().toPointsArray(leadLine);
                        bot->GetMotionMaster()->Clear();
                        Movement::MoveSplineInit init(bot);
                        init.MovebyPath(pointPath);
                        init.SetWalk(false);
                        init.Launch();
                        if (supportWalkRouteGuard)
                            ai::StandLeashRouteRemember(bot, leashSource);
                        lastMove.setPath(TravelPath());
                        lastMove.movePathType = f.coreType;
                        lastMove.moveFailReason = MOVE_FAIL_NONE;
                        WaitForReach(leadYd);
                        LogSwimHandoff(bot, lastMove, "lead route", endPos, leadYd, f.coreType, route.size(), f.routeEndFromBot, "-");
                        return SwimHandoffResult::Moving;
                    }
                }
                LogSwimHandoffRefused(bot, lastMove, "core path", refusal, endPos, f.coreType, route.size(),
                    f.routeEndFromBot);
                return SwimHandoffResult::Refused;
            }
            coreRoute = kept;
        }
    }

    // The line the bot will take, for the magma/slime guard, the clip check and the spline.
    std::vector<WorldPosition> linePoints{ startPos };
    if (kind == ai::SwimHandoff::CoreLine)
    {
        if (f.coreType == ai::kPathTypeNormal)
            linePoints = coreRoute;
        else
            linePoints.push_back(WorldPosition(bot->GetMapId(), coreEnd.x, coreEnd.y, coreEnd.z));
    }
    else
    {
        if (ai::SwimOutNeedsRise(startPos.getZ(), here.level))
            linePoints.push_back(WorldPosition(bot->GetMapId(), startPos.getX(), startPos.getY(), surfaceZ));
        linePoints.push_back(endPos);
    }
    // Fix 2: the 0x11 shortcut is a straight swim line like 0x81: same ClipPath, and the magma/slime guard below
    // runs for it too.
    bool const swimShortcut = f.coreType == (ai::kPathTypeNormal | ai::kPathTypeUnderwater) || f.coreType ==
        (ai::kPathTypeNormal | ai::kPathTypeNotUsingPath);
    if (kind == ai::SwimHandoff::SwimOut || swimShortcut)
    {
        if (!SwimHandoffLegClear(ai, bot, ignoreEnemyTargets, packHold, linePoints))
        {
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "clipped", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
            return SwimHandoffResult::Refused;
        }
    }
    // Round 3 (Codex HIGH 2026-10-25): CutPathBeforeMagma spends one
    // route-wide budget of kMagmaMaxInteriorSamples interior samples (~96
    // yd); past it later legs are checked only at their endpoints, so
    // slime/magma between two safe late waypoints is missed. A hand-off route
    // longer than the budget covers at full density is refused instead (the
    // bot keeps the old behaviour); other callers keep the shared budget.
    std::vector<ai::MagmaPoint> guardRoute;
    guardRoute.reserve(linePoints.size());
    for (WorldPosition const& p : linePoints)
    {
        ai::MagmaPoint m;
        m.x = p.getX();
        m.y = p.getY();
        m.z = p.getZ();
        guardRoute.push_back(m);
    }
    if (ai::MagmaGuardApplies(map->IsDungeon()) && ai::MagmaRouteTooLongToCheck(guardRoute))
    {
        LogSwimHandoffRefused(bot, lastMove,
            kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "route too long to check", endPos,
            f.coreType, route.size(), f.routeEndFromBot);
        return SwimHandoffResult::Refused;
    }
    TravelPath line;
    line.addPath(linePoints);
    WorldPosition hazardAt;
    // Round 2: ONE sampled liquid-hazard guard for magma AND slime (Codex HIGH
    // 2026-10-25): the old waypoint-only slime loop checked only the route's
    // points, so a leg between two safe points could cross a slime pool. Now
    // the hand-off routes (0x81, 0x1, swim-out) sample every leg for slime
    // exactly as for magma (same CutPathBeforeMagma spacing and traversal);
    // slime off would be the old missed crossing.
    bool hazardIsSlime = false;
    if (ai::MagmaGuardApplies(map->IsDungeon()) &&
        RouteEntersLiquidHazard(bot, startPos, line, hazardAt, true, hazardIsSlime))
    {
        if (hazardIsSlime)
        {
            lastMove.setPath(TravelPath());
            lastMove.moveFailReason = MOVE_FAIL_MAGMA;
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "slime", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
        }
        else
        {
            lastMove.setPath(TravelPath());
            RefuseMagmaMove(bot, lastMove, endPos, hazardAt, &startPos, "swim");
            LogSwimHandoffRefused(bot, lastMove,
                kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", "magma", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
        }
        return SwimHandoffResult::Refused;
    }

    // dmn-r9c: every route a support walk's hand-off launches passes the same idle-pack guard as a dispatch: the module spline
    // over the validated points and the swim-out line are the routes it swims. The core's own re-path (0x81/0x11 MovePoint) has
    // no route to check, so it takes the unstated-route rule every unstated move takes: refused only while an idle pack stands
    // in the member's read. An empty read is nothing to wake, and refusing it would strand a leashed healer in the water for the
    // rest of the fight; the spline the core launches is recorded below and supervised like any other.
    if (kind == ai::SwimHandoff::CoreLine && f.coreType != ai::kPathTypeNormal)
    {
        if (supportWalkRouteGuard && ai::StandLeashRouteUnstated(ai, bot, leashSource))
        {
            lastMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;
            lastMove.setPath(TravelPath());
            LogSwimHandoffRefused(bot, lastMove, "core line", "support walk route not checked", endPos, f.coreType,
                route.size(), f.routeEndFromBot);
            return SwimHandoffResult::Refused;
        }
    }
    else if (SwimHandoffSupportWalkVetoed(ai, bot, supportWalkRouteGuard, linePoints, leashSource))
    {
        lastMove.moveFailReason = MOVE_FAIL_SUPPORT_WALK_PACK;
        lastMove.setPath(TravelPath());
        LogSwimHandoffRefused(bot, lastMove, kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out",
            "support walk pack", endPos, f.coreType, route.size(), f.routeEndFromBot);
        return SwimHandoffResult::Refused;
    }

    // The taken line only: a 0x11 that fell to SwimOut logs the swim-out line, never the refused shortcut.
    std::string const why = kind == ai::SwimHandoff::CoreLine && swimShortcut
        ? WorldPosition::SwimLineWhy({ startPos, linePoints.back() }, bot) : std::string("-");
    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear();
    float length = 0.0f;
    if (kind == ai::SwimHandoff::CoreLine && f.coreType == ai::kPathTypeNormal)
    {
        // Launch exactly the validated (and clipped) path: the module's own spline over those
        // points, as DispatchMovement walks an ordinary route (no fresh core recompute).
        std::vector<G3D::Vector3> pointPath = WorldPosition().toPointsArray(linePoints);
        length = WorldPosition().GetPathLength(linePoints);
        Movement::MoveSplineInit init(bot);
        init.MovebyPath(pointPath);
        init.SetWalk(false);
        init.Launch();
    }
    else if (kind == ai::SwimHandoff::CoreLine)
    {
        mm.MovePoint(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(), true, {}, {},
            MovementWalkRunSpeedSelectionMode::ForceRun);
        length = !path.GetPath().empty() ? path.GetPathLength() : f.endFromBot;
    }
    else
    {
        Movement::PointsArray points;
        for (WorldPosition& p : linePoints)
            points.push_back(p.getVector3());
        for (size_t i = 1; i < points.size(); ++i)
            length += (points[i] - points[i - 1]).length();
        Movement::MoveSplineInit init(bot);
        init.MovebyPath(points);
        init.SetWalk(false);
        init.Launch();
    }
    if (supportWalkRouteGuard)
        ai::StandLeashRouteRemember(bot, leashSource); // the guarded hand-off's spline is its checked route (a core re-path with an idle pack in the read was refused above)
    lastMove.setPath(TravelPath()); // not reused: the next try asks again
    lastMove.movePathType = f.coreType;
    lastMove.moveFailReason = MOVE_FAIL_NONE;
    WaitForReach(length);
    LogSwimHandoff(bot, lastMove, kind == ai::SwimHandoff::CoreLine ? "core line" : "swim out", endPos, length,
        f.coreType, route.size(), f.routeEndFromBot, why);
    return SwimHandoffResult::Moving;
}

 
 bool MovementAction::MoveTo2(const WorldPosition& endPosRequested, bool idle, bool react, bool noPath, bool ignoreEnemyTargets, PackHoldResult* packHold, const char* castCancelSite, std::vector<WorldPosition> const* exactRoute, bool supportWalkRouteGuard)
{
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    // A new try: its own fail reason and path type only (the FAILED line's note).
    ++lastMove.moveTries;
    lastMove.moveFailReason = MOVE_FAIL_NONE;
    lastMove.movePathType = 0;

    WorldPosition endPos(endPosRequested);
    if (!endPos.isValid())
    {
        lastMove.moveFailReason = MOVE_FAIL_INVALID_DEST;
        return false;
    }

    // dmn-r10: the ONE stand-leash policy (StandPullLeashPolicy.h StandLeashJudgeMove) is asked here, the funnel every point move, flee,
    // follow and support walk goes through, with the source the action named (leashSource). A mine step-out's scored route is a hazard
    // step: the hazard wins. Held: the move is not made. ToEdge: it is made to the point inside the stand's edge. The route guard then
    // rides this move's own dispatch whatever its caller asked for (the policy reads every member, not only the healer).
    ai::StandLeashSource const leashRow = exactRoute ? ai::StandLeashSource::Hazard : leashSource;
    bool const playerOrdered = ai::StandPullPlayerOrdered(ai, leashOrderedTarget);
    if (leashRow != ai::StandLeashSource::Hazard && endPos.GetMapId() == bot->GetMapId())
    {
        ai::StandLeashMoveVerdict const leashVerdict = ai::StandLeashJudgeDestination(ai, bot, leashRow, endPos.getX(), endPos.getY(), endPos.getZ(), leashOrderedTarget);
        if (leashVerdict.move == ai::StandLeashMove::Hold)
        {
            lastMove.moveFailReason = MOVE_FAIL_STAND_LEASH;
            return false;
        }
        if (leashVerdict.move == ai::StandLeashMove::ToEdge)
            endPos = WorldPosition(endPos.GetMapId(), leashVerdict.x, leashVerdict.y, leashVerdict.z);
    }
    if (playerOrdered)
        supportWalkRouteGuard = false;
    else
        supportWalkRouteGuard = supportWalkRouteGuard || ai::StandLeashRouteGuardOn(ai, bot, leashRow);

    // A bound run's bot never leaves the plan's map by its own move (pip S2
    // Deadmines 2026-10-26: a player's ghost outside made the follow ping-pong
    // through the portal). The cheap map compare comes first, so the run lookup
    // runs only for a cross-map destination.
    if (endPos.GetMapId() != bot->GetMapId() &&
        ai::BoundRunRefusesMapChange(bot->GetMapId(), endPos.GetMapId(), TortoiseBots::BotCommands::BoundRunPlanMap(bot)))
    {
        // A walk already headed off the map (built before the run bound it) is dropped too.
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().GetMapId() != bot->GetMapId())
        {
            lastMove.clear();
            ai->StopMoving();
        }
        lastMove.moveFailReason = MOVE_FAIL_BOUND_RUN_MAP;
        return false;
    }

    UpdateMovementState();

    if (!ai->CanMove())
    {
        lastMove.moveFailReason = MOVE_FAIL_CANT_MOVE;
        return false;
    }

    // A battleground step that must move in combat owns the bot's movement (a flag carrier running the flag home, a defender
    // returning a stolen flag): a point walk would cancel its route. It still attacks whatever comes into reach.
    if (TortoiseBots::bg::BgObjectiveWalkHolds(bot))
        return true;

    if (ai::ShaftRefusalActive(lastMove.shaftRefusal, endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
            bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), WorldTimer::getMSTime()))
    {
        lastMove.moveFailReason = MOVE_FAIL_INVALID_DEST;
        return false;
    }

    // Magma guard (MagmaHazardPolicy.h, RFC r3-19z20): on an instance map no
    // move ends in magma and no route walks into it (a bot already in magma
    // may walk out). The refusal memory is checked first: a destination
    // refused in the last kMagmaRefusalSeconds costs no terrain query.
    bool const magmaGuard = ai::MagmaGuardApplies(bot->GetMap()->IsDungeon());
    if (magmaGuard)
    {
        if (ai::MagmaRefusalActive(lastMove.magmaRefusal, endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
                bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), static_cast<std::int64_t>(time(nullptr))))
        {
            lastMove.moveFailReason = MOVE_FAIL_MAGMA;
            return false;
        }
        ai::MagmaMoveProbe const endMove = ai::MagmaAtMoveZ(bot, endPos.getX(), endPos.getY(), endPos.getZ());
        if (endMove.moveInMagma)
        {
            NoteMagmaSeenOnMap(endPos.GetMapId());
            // A dry navmesh z above the clamp is the floor the module sends
            // instead (DispatchMovement); only a clamp the navmesh cannot
            // rescue refuses the destination.
            if (ai::PlanMagmaMoveZ(true, endMove.moveInMagma, endMove.navmeshDry, endMove.navmeshZ,
                    endMove.moveZ) == ai::MagmaMoveZPlan::Refuse)
            {
                WorldPosition const magmaAt(endPos.GetMapId(), endPos.getX(), endPos.getY(), endMove.moveZ);
                LogMagmaMoveZ(bot, lastMove, "end point", endPos.getX(), endPos.getY(), endMove);
                RefuseMagmaMove(bot, lastMove, endPos, magmaAt, nullptr, "end point");
                return false;
            }
            LogMagmaMoveZ(bot, lastMove, "end point", endPos.getX(), endPos.getY(), endMove);
        }
    }

    Unit* mover = GetMover(bot);

    bool detailedMove = ai->AllowActivity(DETAILED_MOVE_ACTIVITY, true);
    if (!detailedMove && lastMove.nextTeleport)
    {
        time_t now = time(0);
        if (lastMove.nextTeleport > now)
        {
            SetDuration((lastMove.nextTeleport - now) * 1000);
            return true;
        }
    }
    else
        lastMove.nextTeleport = 0;

    if (WaitForTransport())
        return true;

    WorldPosition startPos(bot);
    float totalDistance = startPos.distance(endPos);
    float maxDistChange = totalDistance * 0.1f;

    if (totalDistance < sPlayerbotAIConfig.targetPosRecalcDistance)
    {
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPos) <= totalDistance)
            lastMove.clear();

        if (mover == bot)
            ai->StopMoving();
        else
            mover->StopMoving();

        lastMove.moveFailReason = MOVE_FAIL_ARRIVED;
        return false;
    }

    WorldPosition flyMovePosition;
    if (FlyDirect(startPos, endPos, flyMovePosition, lastMove.lastPath))
        return true;


    bool isWalking = false;

    // A caller that scored this very route (the mine step-out checks the path
    // it will walk) hands it in: the resolver below would answer with a cached
    // last path to a nearby landing, and the shortcut, the clip and the hazard
    // rewrite can all bend or cut the route back into what it was cleared of.
    bool const exactPath = exactRoute && exactRoute->size() >= 2;
    WorldPosition::LastPathStepType() = 0;
    TravelPath movePath;
    if (exactPath)
        movePath.addPath(*exactRoute);
    else
    {
        movePath = ResolveMovePath(startPos, endPos, mover, lastMove);
        lastMove.movePathType = WorldPosition::LastPathStepType();
    }

    lastMove.setPath(movePath);

    // A bot in water whose own route goes nowhere: the core's swim (SwimHandoff). Round 1: the
    // follow's packHold reaches the hand-off (a hold never hands off); the hand-off clips its own
    // route with the same ClipPath instead of running before it. Never for an exact route: the
    // hand-off would replace the scored path.
    if (!exactPath)
    {
        switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets, supportWalkRouteGuard))
        {
            case SwimHandoffResult::Moving:
                if (playerOrdered)
                    ai::StandLeashRouteForget(bot);
                LogMovementReason(ai, bot, getName().c_str(), "MoveTo", endPos.GetMapId(),
                    endPos.getX(), endPos.getY(), endPos.getZ());
                return true;
            case SwimHandoffResult::Refused: return false;
            case SwimHandoffResult::NotTaken: break;
        }
    }

    if (movePath.empty())
    {
        lastMove.moveFailReason = MOVE_FAIL_EMPTY_ROUTE;
        return false;
    }


    if (!exactPath && !bot->GetTransport())
        movePath.makeShortCut(startPos, sPlayerbotAIConfig.reactDistance, bot);

    if (movePath.empty())
    {
        lastMove.setPath(movePath);
        // The collapsed route goes nowhere: in water the core's swim may (SwimHandoff).
        switch (SwimHandoff(startPos, endPos, movePath, lastMove, packHold, ignoreEnemyTargets, supportWalkRouteGuard))
        {
            case SwimHandoffResult::Moving:
                if (playerOrdered)
                    ai::StandLeashRouteForget(bot);
                LogMovementReason(ai, bot, getName().c_str(), "MoveTo", endPos.GetMapId(),
                    endPos.getX(), endPos.getY(), endPos.getZ());
                return true;
            case SwimHandoffResult::Refused: return false;
            case SwimHandoffResult::NotTaken: break;
        }
        // No route and no swim: the caller counts the failure instead of
        // decaying its budget on a phantom success. Stamped shortcut-empty
        // (the reason made for this site), not empty-path: the route existed
        // until makeShortCut cleared it.
        lastMove.moveFailReason = MOVE_FAIL_SHORTCUT_EMPTY;
        return false;
    }


    TravelNodePathType pathType = TravelNodePathType::none;
    uint32 entry = 0;
    WorldPosition telePosition;
    bool specialMovement = movePath.UpcommingSpecialMovement(startPos, sPlayerbotAIConfig.reactDistance,bot->GetTransport());

    if (specialMovement)
    {
        bool specialOk = HandleSpecialMovement(movePath);
        if (!specialOk)
            lastMove.moveFailReason = MOVE_FAIL_SPECIAL;
        else if (playerOrdered)
            ai::StandLeashRouteForget(bot);
        return specialOk;
    }

    if (bot->GetTransport()) //Transports needed to be handled before now.
    {
        lastMove.moveFailReason = MOVE_FAIL_TRANSPORT;
        return false;
    }

    if (!movePath.empty())
    {
        lastMove.moveEvent = ai->GetLastEvent();
        lastMove.setPath(movePath);
    }

    if (!exactPath)
        movePath.ClipPath(ai, mover, ignoreEnemyTargets, packHold);

    WorldPosition magmaAt;
    if (magmaGuard && !movePath.empty() && RouteEntersMagma(bot, startPos, movePath, magmaAt))
    {
        lastMove.setPath(TravelPath()); // not reused by the next call: the whole move is refused
        RefuseMagmaMove(bot, lastMove, endPos, magmaAt, &startPos, "route");
        return false;
    }

    if(ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
    {
        for (auto& p : movePath.GetPath())
        {
            Creature* wpCreature = bot->SummonCreature(2334, p.point.getX(), p.point.getY(), p.point.getZ(), 0, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(10000));
            if (!wpCreature)
                continue;
            ai->AddAura(wpCreature, 246);
            if (p.point == movePath.GetBack())
                ai->AddAura(wpCreature, 1130);
        }
    }

    if (movePath.empty())
    {
        lastMove.moveFailReason = MOVE_FAIL_CLIPPED_EMPTY;
        return false;
    }

    if (movePath.GetFront().GetMapId() == endPos.GetMapId() && !endPos.isUnderWater())
    {
        for (auto& p : movePath.GetPath())
        {
            if (p.point.isUnderWater())
            {
                float const waterLevel = p.point.getWaterLevel();
                if (waterLevel > -100000.0f)
                {
                    p.point.setZ(BotSwimPolicy::SwimZ(waterLevel, bot->GetCollisionHeight()));
                    p.point.swimLowered = true;
                }
            }
        }
    }

    if (!react)
    {
        float fullPathDist = startPos.GetPathLength(movePath.GetPointPath());
        float waitDist = (totalDistance > sPlayerbotAIConfig.reactDistance) ? fullPathDist - 10.0f : fullPathDist;
        WaitForReach(waitDist);
    }

    if (bot == mover)
    {
        bot->SetEmoteState(EMOTE_ONESHOT_NONE);
        if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
            bot->SetStandState(UNIT_STAND_STATE_STAND);

        // dmn-r10 (Codex r10): a guarded walk may still be refused (the idle-pack route rule in the dispatch), and a refused walk leaves the
        // cast it found alone: the guarded walk's interrupt waits for its launch (below, after DispatchMovement).
        if (!supportWalkRouteGuard && bot->IsNonMeleeSpellCast(true, false, true))
        {
            // An unnamed walk still names itself: the choke point's `ai` label is left for interrupts that come from
            // outside a walk, so a caller that passes no site is not an anonymous row.
            char const* const site = castCancelSite ? castCancelSite : "move_to";
            ai->InterruptSpell(false, site, castCancelSite ? std::sqrt(startPos.sqDistance2d(endPos)) : 0.0f);
        }
    }

    // A guarded support walk never stands in for itself with a hop: the naive teleport skips every segment the guard read.
    TravelTarget* tbTarget = AI_VALUE(TravelTarget*, "travel target");
    bool const suppressShortcutTeleport = tbTarget && ai::TbTravelSuppressesShortcutTeleport(tbTarget->IsTbPinned());
    if (totalDistance > sPlayerbotAIConfig.reactDistance && !detailedMove && !supportWalkRouteGuard && !suppressShortcutTeleport)
    {
        WorldPosition teleportPosition = movePath.GetBack();
        // Only skip the walk animation via a hard teleport if nobody is
        // watching from either end -- checking just the destination let a
        // bot teleport away in full view of a player standing at its
        // current position, which reads as the bot "zooming" instantly to
        // its new spot instead of walking there.
        // Same-map only: this hop stands in for a walk. A path point stamped
        // with another map id (live 2026-10-03: a level-2 Valley of Trials bot
        // landed on map 0 at its own x,y, in the Hinterlands) must never turn
        // into a cross-continent teleport.
        float teleAirSurface = INVALID_HEIGHT;
        if (teleportPosition.GetMapId() == bot->GetMapId() &&
            !DispatchPointAirborne(bot, teleportPosition, teleAirSurface) &&
            !ai->HasPlayerNearby(teleportPosition) && !ai->HasPlayerNearby(startPos))
        {
            time_t now = time(0);
            lastMove.nextTeleport = now + (time_t)MoveDelay(startPos.distance(teleportPosition));
            bool const teleported = bot->TeleportTo(teleportPosition.GetMapId(),
                teleportPosition.getX(),
                teleportPosition.getY(),
                teleportPosition.getZ(),
                startPos.GetAngleTo(teleportPosition));
            if (teleported && playerOrdered)
                ai::StandLeashRouteForget(bot);
            return teleported;
        }
    }

    bool masterWalking = false;
    if (sPlayerbotAIConfig.walkDistance)
    {
        if (Unit* master = ai->GetMaster())
        {
            if (sServerFacade.IsFriendlyTo(bot, master) && master->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_WALKING) && sServerFacade.GetDistance2d(bot, master) < sPlayerbotAIConfig.walkDistance
                && ai->GetState() != BotState::BOT_STATE_COMBAT)
            {
                masterWalking = true;
            }
        }
    }

    bool generatePath = !noPath && !bot->IsFlying() && !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) && !bot->IsInWater() && !sServerFacade.IsUnderwater(bot);



    // DEBUG: Check for Ironforge AH roof climbing bug
    // IF Auction House is at approx -4900, -950, 500 (Military Ward)
    const float IF_AH_X = -4900.0f;
    const float IF_AH_Y = -950.0f;
    const float IF_AH_Z = 500.0f;
    const float IF_AH_MAP = 0.0f;  // Eastern Kingdoms
    const float CHECK_RADIUS = 150.0f;

    if (bot->GetMapId() == (uint32)IF_AH_MAP &&
        startPos.sqDistance2d(WorldPosition(0, IF_AH_X, IF_AH_Y, 0)) < CHECK_RADIUS * CHECK_RADIUS &&
        !movePath.empty())
    {
        // Calculate total XY distance and total Z change in path
        float totalXY = 0.0f;
        float totalZ = 0.0f;
        float maxZDelta = 0.0f;
        WorldPosition prevPos = startPos;

        for (const auto& point : movePath.GetPointPath())
        {
            float dXY = sqrtf(prevPos.sqDistance2d(WorldPosition(0, point.x, point.y, 0)));
            float dZ = fabs(point.z - prevPos.z);
            totalXY += dXY;
            totalZ += dZ;
            if (dZ > maxZDelta) maxZDelta = dZ;
            prevPos = point;
        }

        // Check if Z change is abnormally large compared to XY (climbing through roof)
        // Normal walking should have Z/X ratio < 0.5, roof climbing can be > 2.0
        bool isAbnormalClimb = (totalZ > 5.0f && totalXY > 0.1f && totalZ / totalXY > 1.5f) || maxZDelta > 50.0f;

        if (isAbnormalClimb)
        {
            bool isFromLastPath = (!lastMove.lastPath.empty() && lastMove.lastPath.GetPointPath().size() == movePath.GetPointPath().size());

            sLog.outError("[BOT PATH BUG] %s near IF AH - abnormal upward path detected!", (bot->GetName().c_str()));
            sLog.outError("[BOT PATH BUG] Bot pos: %.1f,%.1f,%.1f (map %d). Target: %.1f,%.1f,%.1f",
                bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId(),
                movePath.GetBack().x, movePath.GetBack().y, movePath.GetBack().z);
            sLog.outError("[BOT PATH BUG] Path stats: %u points, XY=%.1f, Z_total=%.1f, maxZ_delta=%.1f, ratio=%.2f",
                (uint32)movePath.GetPointPath().size(), totalXY, totalZ, maxZDelta, totalXY > 0 ? totalZ/totalXY : 0);
            sLog.outError("[BOT PATH BUG] Route type: %s (lastPath empty: %s, detailedMove: %s)",
                isFromLastPath ? "REUSED from lastPath" : "FRESH route",
                lastMove.lastPath.empty() ? "yes" : "no",
                detailedMove ? "yes" : "no");

            // Log first few path points
            char pathBuf[512];
            snprintf(pathBuf, sizeof(pathBuf), "[BOT PATH BUG] Path points: ");
            int logCount = std::min((int)movePath.GetPointPath().size(), 5);
            for (int i = 0; i < logCount; i++)
            {
                const auto& p = movePath.GetPointPath()[i];
                char pointBuf[64];
                snprintf(pointBuf, sizeof(pointBuf), "[#%d: %.1f,%.1f,%.1f] ", i, p.x, p.y, p.z);
                strncat(pathBuf, pointBuf, sizeof(pathBuf) - strlen(pathBuf) - 1);
            }
            sLog.outError("%s", pathBuf);
        }
    }
    // END DEBUG

    // The clipped route can end one step short of the destination: a single point
    // while already inside the recalc gate is the same arrival the gate above
    // reports, so stamp it arrived (DispatchMovement would reject the one-point
    // path). Anything further out keeps moving: DispatchMovement walks it as a
    // plain MovePoint.
    if (!movePath.empty() && movePath.GetPointPath().size() < 2 &&
        totalDistance < sPlayerbotAIConfig.targetPosRecalcDistance)
    {
        if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(endPos) <= totalDistance)
            lastMove.clear();

        if (mover == bot)
            ai->StopMoving();
        else
            mover->StopMoving();

        lastMove.moveFailReason = MOVE_FAIL_ARRIVED;
        return false;
    }

    bool const prevShaftSet = lastMove.shaftRefusal.set;
    uint32 const prevShaftSinceMs = lastMove.shaftRefusal.sinceMs;
    if (!DispatchMovement(movePath, generatePath, masterWalking, exactPath, supportWalkRouteGuard,
            castCancelSite && std::strcmp(castCancelSite, "move_travel") == 0))
    {
        // DispatchMovement stamps its own site (dispatch-short / hazard-short).
        // If it refused at a shaft, index the refusal by the requested endPos
        // so MoveTo2 backs off even when ClipPath shortened movePath.
        if (lastMove.shaftRefusal.set && (!prevShaftSet || lastMove.shaftRefusal.sinceMs != prevShaftSinceMs))
        {
            lastMove.shaftRefusal = ai::ShaftRefusalFor(endPos.GetMapId(), endPos.getX(), endPos.getY(), endPos.getZ(),
                startPos.getX(), startPos.getY(), startPos.getZ(), lastMove.shaftRefusal.sinceMs);
        }
        lastMove.setPath(TravelPath());
        // A dispatch-short with a NOPATH route feeds the navmesh-island clock (flag-gated inside).
        TryPlaceUnstick(lastMove);
        return false; // nowhere to go: let the caller retry later or drop the target
    }

    if (supportWalkRouteGuard && bot == mover && bot->IsNonMeleeSpellCast(true, false, true))
    {
        char const* const site = castCancelSite ? castCancelSite : "move_to";
        ai->InterruptSpell(false, site, castCancelSite ? std::sqrt(startPos.sqDistance2d(endPos)) : 0.0f);
    }

    lastMove.moveFailReason = MOVE_FAIL_NONE;
    // A launched move ends any NOPATH streak.
    if (sPlayerbotAIConfig.dungeonRunPlaceUnstick)
        ai::PlaceUnstickOnMoveResult(lastMove.placeUnstick, WorldTimer::getMSTime(), true, MOVE_FAIL_NONE, 0,
            ai::PlaceUnstickSpot());

    if (!idle)
        ClearIdleState();

    LogMovementReason(ai, bot, getName().c_str(), "MoveTo", endPos.GetMapId(),
        endPos.getX(), endPos.getY(), endPos.getZ());
    return true;
}

static_assert(ai::kPlaceUnstickFailDispatchShort == MOVE_FAIL_DISPATCH_SHORT, "PlaceUnstickPolicy.h mirrors MOVE_FAIL_DISPATCH_SHORT");
static_assert(ai::kPlaceUnstickPathNoPath == ai::TRAVEL_PATHFIND_NOPATH, "PlaceUnstickPolicy.h mirrors PATHFIND_NOPATH");

// Where the bot stands, for the navmesh-island clock.
static ai::PlaceUnstickSpot PlaceUnstickSpotOf(Player* bot)
{
    ai::PlaceUnstickSpot at;
    Map* map = bot->GetMap();
    at.inInstance = map && map->IsDungeon();
    at.mapId = bot->GetMapId();
    at.instanceId = bot->GetInstanceId();
    at.x = bot->GetPositionX();
    at.y = bot->GetPositionY();
    at.z = bot->GetPositionZ();
    return at;
}

// The core's player nearest-poly pick: the travel generator's box and 3 yd ceiling (TravelNode.cpp's FindTravelWalkPath
// mirrors the same query), so a bridge or roof overhead is not taken for the floor.
static dtPolyRef PlaceUnstickWalkPoly(dtNavMeshQuery const* query, dtQueryFilter const& filter, float const* pointYZX,
    float* nearestYZX)
{
    float const extents[VERTEX_SIZE] = {5.0f, 10.0f, 5.0f};
    dtPolyRef poly = INVALID_POLYREF;
    if (dtStatusFailed(query->findNearestPoly(pointYZX, extents, &filter, &poly, nearestYZX)) || !poly)
        return INVALID_POLYREF;
    if (!ai::TravelGenPolySnapAllowed(pointYZX[1], nearestYZX[1]))
        return INVALID_POLYREF;
    return poly;
}

// The enclosure test (PlaceUnstickRegionEnclosed): the polygons connected to startRef inside a
// kPlaceUnstickRegionRadiusYd circle around (fx, fy, fz), at most kPlaceUnstickRegionCap of them. Detour
// flags a full result buffer or node pool in the status: that is a truncated answer.
static bool PlaceUnstickRegionAround(dtNavMeshQuery const* query, dtQueryFilter const& filter, dtPolyRef startRef,
    float const* centerYZX)
{
    dtNavMesh const* const mesh = query->getAttachedNavMesh();
    dtPolyRef polys[ai::kPlaceUnstickRegionCap];
    int polyCount = 0;
    dtStatus const status = query->findPolysAroundCircle(startRef, centerYZX, ai::kPlaceUnstickRegionRadiusYd, &filter,
        polys, nullptr, nullptr, &polyCount, ai::kPlaceUnstickRegionCap);
    bool const queryOk = !dtStatusFailed(status) && polyCount > 0 && mesh;
    bool const truncated = dtStatusDetail(status, DT_BUFFER_TOO_SMALL) || dtStatusDetail(status, DT_OUT_OF_NODES);
    float maxVertexYd = 0.0f;
    for (int i = 0; queryOk && i < polyCount; ++i)
    {
        dtMeshTile const* tile = nullptr;
        dtPoly const* poly = nullptr;
        if (dtStatusFailed(mesh->getTileAndPolyByRef(polys[i], &tile, &poly)) || !tile || !poly)
            return false;
        for (unsigned int k = 0; k < poly->vertCount; ++k)
        {
            // Detour's vertices are Y, Z, X; the 2D distance is the one Detour's circle test uses.
            float const* v = &tile->verts[poly->verts[k] * 3];
            float const dy = v[0] - centerYZX[0];
            float const dx = v[2] - centerYZX[2];
            maxVertexYd = std::max(maxVertexYd, std::sqrt(dx * dx + dy * dy));
        }
    }
    return ai::PlaceUnstickRegionEnclosed(queryOk, truncated, maxVertexYd);
}

// The isolation query (PlaceUnstickStartIsolated): one navmesh path from (fx, fy, fz) to the master, with the
// core's player areas (flat and steep ground, water, magma/slime and road, PathGenerator::CreateFilter) and the
// enclosure test of the start's region. The core's NOPATH does not say which end failed; this does, and it
// reports how far the path gets from the bot. Used for the bot and, when it is not beside the island, for its pet.
static bool ProbePlaceUnstickIsolated(uint32 mapId, uint32 instanceId, float fx, float fy, float fz, Player* master)
{
    // The travel generator's query holder: the thread flag, the shared tile lock for the whole search and the
    // calling thread's own query (the shared per-instance query is not thread-safe).
    tbhost::travel::NavMeshQueryScope navMesh(mapId, instanceId);
    if (!navMesh.Ready())
        return false;

    dtNavMeshQuery const* const query = navMesh.Query();
    dtQueryFilter filter;
    filter.setIncludeFlags(NAV_GROUND | NAV_GROUND_STEEP | NAV_WATER | NAV_MAGMA_SLIME | NAV_ROAD);
    filter.setExcludeFlags(0);
    // Detour's coordinates are Y, Z, X.
    float const start[VERTEX_SIZE] = {fy, fz, fx};
    float const end[VERTEX_SIZE] = {master->GetPositionY(), master->GetPositionZ(), master->GetPositionX()};
    float startNearest[VERTEX_SIZE] = {0.0f, 0.0f, 0.0f};
    float endNearest[VERTEX_SIZE] = {0.0f, 0.0f, 0.0f};
    dtPolyRef const startRef = PlaceUnstickWalkPoly(query, filter, start, startNearest);
    if (startRef == INVALID_POLYREF)
        return ai::PlaceUnstickStartIsolated(true, false, false, false, 0.0f, false);
    dtPolyRef const endRef = PlaceUnstickWalkPoly(query, filter, end, endNearest);
    if (endRef == INVALID_POLYREF)
        return ai::PlaceUnstickStartIsolated(true, true, false, false, 0.0f, false);
    dtPolyRef polys[256];
    int polyCount = 0;
    if (dtStatusFailed(query->findPath(startRef, endRef, startNearest, endNearest, &filter, polys, &polyCount, 256)) ||
        polyCount < 1)
        return ai::PlaceUnstickStartIsolated(false, true, true, false, 0.0f, false);
    bool const reachedEnd = polys[polyCount - 1] == endRef;
    if (reachedEnd)
        return ai::PlaceUnstickStartIsolated(true, true, true, true, 0.0f, false);
    float straight[64 * VERTEX_SIZE];
    int straightCount = 0;
    if (dtStatusFailed(query->findStraightPath(startNearest, endNearest, polys, polyCount, straight, nullptr, nullptr,
            &straightCount, 64)) || straightCount < 1)
        return ai::PlaceUnstickStartIsolated(false, true, true, reachedEnd, 0.0f, false);
    // The farthest point the path reaches (its last corner), from the start.
    float const reachX = straight[(straightCount - 1) * VERTEX_SIZE + 2];
    float const reachY = straight[(straightCount - 1) * VERTEX_SIZE];
    float const reachZ = straight[(straightCount - 1) * VERTEX_SIZE + 1];
    float const reachYd = ai::PlaceUnstickDist(fx, fy, fz, reachX, reachY, reachZ);
    // The enclosure test only for a partial path that got past the 2 yd rule (bounded: one capped search).
    bool const regionEnclosed = reachYd > ai::kPlaceUnstickReachYd && PlaceUnstickRegionAround(query, filter, startRef, start);
    return ai::PlaceUnstickStartIsolated(true, true, true, reachedEnd, reachYd, regionEnclosed);
}

// Where the navmesh-island unstick puts the bot (issue #982). The summon's helper (SummonAction::FindSpotBeside) is a link stand-in on
// ForeverCore that always answers "no spot" (SliceLinkStubs.cpp), so the teleport never fired. Same spot as the follow catch-up
// (PlayerbotAI::UpdateOwnerSteps): the core's own near point behind the master, used only when it passes OwnerBesideSpotSane (floor within
// 2 yd, line of sight, level within 6 yd of him), is out of liquid and within the flat near-point bound of him; otherwise the master's own
// spot under the same checks; otherwise nothing, and the bot stays where it is.
bool MovementAction::PlaceUnstickLandingSpot(Player* master, float& x, float& y, float& z)
{
    Map* const map = bot->GetMap();
    TerrainInfo const* const terrain = map ? map->GetTerrain() : nullptr;
    if (!terrain)
        return false;
    float const mx = master->GetPositionX(), my = master->GetPositionY(), mz = master->GetPositionZ();
    // The core's near point is this far from him plus both combat reaches (GetNearPoint2D), flat: the bound is flat too.
    float const nearPointYd = std::min(ai->GetRange("follow"), 5.0f);
    float const maxFlatYd = PlaceUnstickLandMaxFlatYd(nearPointYd, master->GetCombatReach(), bot->GetCombatReach());
    auto const landingOk = [&](float px, float py, float pz)
    {
        float const floorZ = map->GetHeight(PhasingHandler::GetEmptyPhaseShift(), px, py, pz + 2.0f);
        bool const inSight = master->IsWithinLOS(px, py, pz, LINEOFSIGHT_ALL_CHECKS);
        bool const sane = OwnerBesideSpotSane(mz, pz, floorZ > INVALID_HEIGHT, floorZ, inSight);
        ZLiquidStatus const liquid = TerrainLiquidStatus(terrain, px, py, pz);
        bool const inLiquid = liquid == LIQUID_MAP_IN_WATER || liquid == LIQUID_MAP_UNDER_WATER || liquid == LIQUID_MAP_WATER_WALK;
        return PlaceUnstickLandingOk(sane, inLiquid, PlaceUnstickFlatDist(mx, my, px, py), maxFlatYd);
    };
    float nx = mx, ny = my, nz = mz;
    GetNearPointCompat(master, bot, nx, ny, nz, 0.0f, nearPointYd, master->GetOrientation() + float(M_PI));
    bool const besideOk = landingOk(nx, ny, nz);
    switch (PlaceUnstickChooseLanding(besideOk, !besideOk && landingOk(mx, my, mz)))
    {
        case PlaceUnstickLanding::Beside:
            x = nx, y = ny, z = nz;
            return true;
        case PlaceUnstickLanding::MasterSpot:
            x = mx, y = my, z = mz;
            return true;
        default:
            return false;
    }
}

// The navmesh-island unstick (walk 55 FROZEN-REPRO): a bot on a piece of navmesh with no path
// off it fails every move as dispatch-short with path type NOPATH and never moves again. After
// 10 s of that, in a dungeon or raid, with the start proven cut off, it is teleported beside its
// master: the spot PlaceUnstickLandingSpot picks, its own teleport that keeps combat
// and the pet, no whisper. The decision is PlaceUnstickPolicy.h.
bool MovementAction::TryPlaceUnstick(LastMovement& lastMove)
{
    if (!sPlayerbotAIConfig.dungeonRunPlaceUnstick)
        return false;

    uint32 const nowMs = WorldTimer::getMSTime();
    ai::PlaceUnstickState& state = lastMove.placeUnstick;
    ai::PlaceUnstickSpot const at = PlaceUnstickSpotOf(bot);
    ai::PlaceUnstickOnMoveResult(state, nowMs, false, lastMove.moveFailReason, lastMove.movePathType, at);
    if (!ai::PlaceUnstickCountsFail(lastMove.moveFailReason, lastMove.movePathType))
        return false;

    // Cheap exits before any lookup: the clock must have run its 10 s first.
    uint32 const streakMs = ai::PlaceUnstickStreakMs(state, nowMs);
    if (streakMs < ai::kPlaceUnstickStreakMs)
        return false;

    Map* map = bot->GetMap();
    if (!map || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetTransport() || bot->IsInFlight())
        return false;

    // Its master: a live bot-led run's lead for a member, and nobody for the lead itself: the `.tb master` commander is never
    // the rescue's landing spot. Otherwise the player or bot it answers to, else the group's master.
    Player* master = ai->GetMaster();
    ObjectGuid const runLead = TortoiseBots::BotCommands::BotLedRunLead(bot);
    if (!runLead.IsEmpty())
    {
        master = nullptr;
        if (runLead != bot->GetGUID())
            if (Unit* lead = ai->GetUnit(runLead); lead && lead->IsPlayer())
                master = static_cast<Player*>(lead);
    }
    else if (!master || master == bot)
        master = ai->GetGroupMaster();
    bool const hasMaster = master && master != bot && master->IsInWorld() && !master->IsBeingTeleported() &&
        master->GetMapId() == bot->GetMapId() && master->GetInstanceId() == bot->GetInstanceId() &&
        sServerFacade.IsAlive(master);

    Unit* target = AI_VALUE(Unit*, "current target");
    bool const liveTarget = target && target->IsInWorld() && target->GetMapId() == bot->GetMapId() &&
        sServerFacade.IsAlive(target);

    ai::PlaceUnstickInputs in;
    in.flagOn = true;
    in.inInstance = map->IsDungeon();
    // Only for a bot of a dungeon run (a bot-led run, paused included, or a running player-led one): any other party in a dungeon or raid
    // is never moved by this key.
    in.inDungeonRun = !runLead.IsEmpty() || TortoiseBots::BotCommands::IsInRunningDungeonRun(bot);
    in.inBattleground = bot->InBattleground() || map->IsBattleground();
    in.hasMaster = hasMaster;
    in.masterInCombat = hasMaster && master->IsInCombat();
    in.masterYd = hasMaster ? bot->GetDistance(master) : 0.0f;
    in.masterOnTransport = hasMaster && master->GetTransport() != nullptr;
    // The misuse cap: the summon command's own bound (SummonAction::Execute), or a commander-bound group.
    in.masterInSight = hasMaster && in.masterYd <= sPlayerbotAIConfig.sightDistance;
    in.runCommanded = TortoiseBots::BotCommands::IsInCommandedGroup(bot);
    in.botAlive = sServerFacade.IsAlive(bot);
    in.botCharmed = !bot->GetCharmerGUID().IsEmpty();
    in.botCharming = ai::PlaceUnstickBotPossessing(bot->GetUnitBeingMoved() == bot);
    in.botCasting = bot->IsNonMeleeSpellCast(true);
    in.masterFightNearBot = ai::PlaceUnstickIsFight(hasMaster && master->IsInCombat(), liveTarget,
        liveTarget ? bot->GetDistance(target) : 0.0f);
    in.streakMs = streakMs;
    in.teleportedBefore = state.teleported;
    in.sinceTeleportMs = nowMs - state.lastTeleportMs;

    // Every cheap gate first (isolation assumed); the navmesh query runs only when they all pass.
    in.startIsolated = true;
    if (ai::PlaceUnstickDecide(in) != ai::PlaceUnstickVerdict::Teleport)
        return false;
    in.startIsolated = ProbePlaceUnstickIsolated(bot->GetMapId(), bot->GetInstanceId(), bot->GetPositionX(),
        bot->GetPositionY(), bot->GetPositionZ(), master);
    if (ai::PlaceUnstickDecide(in) != ai::PlaceUnstickVerdict::Teleport)
    {
        // Connected (a destination off the mesh, not an island): ask again after another 10 s.
        ai::PlaceUnstickRestartStreak(state, nowMs);
        return false;
    }

    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (!PlaceUnstickLandingSpot(master, x, y, z))
    {
        ai::PlaceUnstickStamp(state, nowMs);
        return false;
    }

    ai::PlaceUnstickStamp(state, nowMs);
    float const islandX = at.x, islandY = at.y, islandZ = at.z;
    // The pet goes along only when it is stuck too: beside the island start, or cut off itself
    // (the same probe from its spot, run only for a live pet farther out).
    Pet* const pet = bot->GetPet();
    bool const petLive = pet && pet->IsInWorld() && sServerFacade.IsAlive(pet) && pet->GetMapId() == bot->GetMapId();
    float const petFromIslandYd = petLive
        ? ai::PlaceUnstickDist(pet->GetPositionX(), pet->GetPositionY(), pet->GetPositionZ(), islandX, islandY, islandZ) : 0.0f;
    bool const petIsolated = petLive && petFromIslandYd > ai::kPlaceUnstickPetNearYd &&
        ProbePlaceUnstickIsolated(pet->GetMapId(), pet->GetInstanceId(), pet->GetPositionX(), pet->GetPositionY(),
            pet->GetPositionZ(), master);
    bool const movePet = ai::PlaceUnstickMovesPet(petLive, petFromIslandYd, petIsolated);

    bot->GetMotionMaster()->Clear();
    // A rescue, not a fight change: the core's same-map teleport drops combat (CombatStop) and
    // the pet unless told not to.
    bool const moved = bot->TeleportTo(bot->GetMapId(), x, y, z, bot->GetOrientation(),
        TELE_TO_NOT_LEAVE_COMBAT | TELE_TO_NOT_UNSUMMON_PET);

    if (moved)
    {
        if (movePet)
            pet->NearTeleportTo(x, y, z, pet->GetOrientation());
        // A stay or guard point on the island would walk the bot straight back: clear only that one.
        for (char const* anchor : {"stay", "guard"})
        {
            PositionEntry pos = AI_VALUE2(PositionEntry, "pos", anchor);
            if (ai::PlaceUnstickClearsAnchor(pos.isSet(), pos.mapId == bot->GetMapId(),
                    ai::PlaceUnstickDist(pos.x, pos.y, pos.z, islandX, islandY, islandZ)))
                RESET_AI_VALUE2(PositionEntry, "pos", anchor);
        }
    }

    // One row per attempt (the 30 s cooldown is the throttle); no whisper.
    std::ostringstream row;
    row << "reason=nopath_island secs=" << (state.lastStreakMs / 1000) << " master_yd=" << static_cast<int>(in.masterYd)
        << " result=" << (moved ? "teleported" : "refused");
    sPlayerbotAIConfig.logEvent(ai, "BotUnstick", master->GetName(), row.str());
    sLog.outDetail("BotUnstick %s reason=nopath_island secs=%u master_yd=%d result=%s",
        (bot->GetName().c_str()), state.lastStreakMs / 1000, static_cast<int>(in.masterYd), moved ? "teleported" : "refused");

    if (moved)
        lastMove.clear();
    return moved;
}

bool MovementAction::MoveTo(uint32 mapId, float x, float y, float z, bool idle, bool react, bool noPath, bool ignoreEnemyTargets, const char* castCancelSite, bool supportWalkRouteGuard)
{
    TortoiseBots::perfguard::ScopedStep perfWork("movement");
    // A point on the other level of a lift place (the Undercity floor under the Ruins, a mesa
    // top) is reached by lift, whatever moves the bot there (rpg, grind, loot, travel): a plain
    // walk followed the mesh down the shaft. The lift's own walk to its stop stays on one level.
    static thread_local bool inLiftDetour = false;
    if (!inLiftDetour && !bot->GetTransport() && mapId == bot->GetMapId())
    {
        inLiftDetour = true;
        bool const lifted = MoveToTravelTargetAction::RideLiftToward(ai, WorldPosition(mapId, x, y, z));
        inLiftDetour = false;
        if (lifted)
            return true;
    }
    WorldPosition endPos(mapId, x, y, z);
    if (endPos.isValid() && mapId == bot->GetMapId())
    {
        float const totalDistance = WorldPosition(bot).distance(endPos);
        bool const isTravelSite = castCancelSite && std::strcmp(castCancelSite, "move_travel") == 0;
        bool const exactSite = (castCancelSite != nullptr && !isTravelSite) || (isTravelSite && totalDistance < 100.0f);
        Map const* map = bot->FindMap();
        if (ai::ShouldOffsetWalkTarget(map && map->Instanceable(), false, exactSite, totalDistance, sPlayerbotAIConfig.walkTargetOffset))
        {
            float dx = 0.0f, dy = 0.0f;
            ai::ComputeWalkTargetOffset(bot->GetGUID().GetCounter(), x, y, sPlayerbotAIConfig.walkTargetOffset, dx, dy);
            WorldPosition candidate(mapId, x + dx, y + dy, z);
            if (candidate.isMmapLoaded(bot->GetInstanceId()) &&
                candidate.ClosestCorrectPoint(sPlayerbotAIConfig.walkTargetOffset, sPlayerbotAIConfig.walkTargetOffset, bot->GetInstanceId()) &&
                std::fabs(candidate.getZ() - z) <= sPlayerbotAIConfig.walkTargetOffset)
            {
                endPos = candidate;
            }
        }
    }
    return MoveTo2(endPos, idle, react, noPath, ignoreEnemyTargets, nullptr, castCancelSite, nullptr, supportWalkRouteGuard);
}


bool MovementAction::MoveTo(Unit* target, float distance, const char* castCancelSite)
{
    LastMovement& unitMove = AI_VALUE(LastMovement&, "last movement");
    ++unitMove.moveTries;
    unitMove.moveFailReason = MOVE_FAIL_NONE;

    if (!target || !target->IsInWorld())
    {
        //ai->TellError("Seems I am stuck");
        unitMove.moveFailReason = MOVE_FAIL_BAD_UNIT_TARGET;
        return false;
    }

    float bx = bot->GetPositionX(), by = bot->GetPositionY(), bz = bot->GetPositionZ();
    float tx = target->GetPositionX(), ty = target->GetPositionY(), tz = target->GetPositionZ();

    if (sServerFacade.IsHostileTo(bot, target))
    {
        Stance* stance = AI_VALUE(Stance*, "stance");
        WorldPosition loc = stance->GetLocation();
        if (Formation::IsNullLocation(loc) || loc.mapId == -1)
        {
            //ai->TellError("Nowhere to move");
            unitMove.moveFailReason = MOVE_FAIL_NO_FORMATION;
            return false;
        }

        tx = loc.x;
        ty = loc.y;
        tz = loc.z;
    }

    float distanceToTarget = sServerFacade.GetDistance2d(bot, tx, ty);
    if (sServerFacade.IsDistanceGreaterThan(distanceToTarget, sPlayerbotAIConfig.targetPosRecalcDistance))
    {
        /*
        float angle = bot->GetAngle(tx, ty);
        float needToGo = distanceToTarget - distance;

        float maxDistance = ai->GetRange("spell");
        if (needToGo > 0 && needToGo > maxDistance)
            needToGo = maxDistance;
        else if (needToGo < 0 && needToGo < -maxDistance)
            needToGo = -maxDistance;

        float dx = cos(angle) * needToGo + bx;
        float dy = sin(angle) * needToGo + by;
        float dz = bz + (tz - bz) * needToGo / distanceToTarget;
        */

        float dx = tx;
        float dy = ty;
        float dz = tz;
        return MoveTo(target->GetMapId(), dx, dy, dz, false, false, false, false, castCancelSite);
    }

    return true;
}

float MovementAction::GetFollowAngle()
{
    Player* master = GetMaster();
    Group* group = master ? master->GetGroup() : bot->GetGroup();
    if (!group || group->GetMembersCount() == 1)
        return 0.0f;

    int index = 1;
    for (Player* member : LiveGroupMembers(group))
    {
        if( member == master)
            continue;

        if( member == bot)
            return 2 * M_PI / (group->GetMembersCount() -1) * index;

        index++;
    }
    return 0;
}

bool MovementAction::IsMovingAllowed(Unit* target)
{
    if (!target)
        return false;

    if (bot->GetMapId() != target->GetMapId())
        return false;

    float distance = sServerFacade.GetDistance2d(bot, target);
    if (!bot->InBattleground() && distance > sPlayerbotAIConfig.reactDistance)
        return false;

    return ai->CanMove();
}

bool MovementAction::IsMovingAllowed(uint32 mapId, float x, float y, float z)
{
    float distance = bot->GetDistance(x, y, z);
    if (!bot->InBattleground() && distance > sPlayerbotAIConfig.reactDistance)
        return false;

    return ai->CanMove();
}

bool MovementAction::Follow(Unit* target, float distance)
{
    if (!distance)
        distance = ai->GetRange("follow");
    return Follow(target, distance, GetFollowAngle());
}

void ai::UpdateBotSwimmingState(PlayerbotAI* ai, Player* bot)
{
    if (!bot || !bot->IsInWorld())
        return;
    if (ai && ai->GetAiObjectContext())
    {
        LastMovement& lastMove = ai->GetAiObjectContext()->GetValue<LastMovement&>("last movement")->Get();
        Movement::MoveSpline const& spline = *bot->movespline;
        // A module walk/swim leg already set the state it was launched with; leave it until the spline ends.
        if (lastMove.splineId != 0 && spline.Initialized() && !spline.Finalized() && spline.GetId() == lastMove.splineId)
            return;
    }
    bool swim = false;
    if (!bot->GetTransport() && !bot->IsFlying() && !bot->IsInFlight())
    {
        ZLiquidStatus const liquid = bot->GetLiquidStatus();
        if (liquid & (LIQUID_MAP_IN_WATER | LIQUID_MAP_UNDER_WATER | LIQUID_MAP_WATER_WALK))
        {
            Map* const map = bot->GetMap();
            float level = 0.0f, floorZ = 0.0f;
            bool const waterRead = SwimLiquidRead(map ? map->GetTerrain() : nullptr, bot->GetPositionX(),
                bot->GetPositionY(), bot->GetPositionZ(), bot->GetCollisionHeight(), level, floorZ);
            // Deep water at its surface swims too (WATER_WALK is not IN_WATER).
            swim = BotSwimPolicy::ShouldSwim(waterRead, level, floorZ, bot->GetCollisionHeight(), bot->IsInWater(),
                sServerFacade.IsUnderwater(bot));
        }
    }
    SetBotSwimState(bot, swim);
}

void MovementAction::UpdateMovementState()
{
    ai::UpdateBotSwimmingState(ai, bot);
}

// Where the core's follow generator paths to (FollowMovementGenerator::Update): the member's current bearing when it already stands
// within the requested angle's tolerance, else the nearer bound, at the target's near point (both combat reaches + `distance`). The
// leash's idle-pack gate asks the route to THIS point: a follow's destination is a formation slot, not the target's own position.
static void StandLeashFollowDestination(WorldObject* target, Player* bot, float distance, float angle, float& x, float& y, float& z)
{
    ChaseAngle const chaseAngle(angle);
    float const curAngle = target->GetRelativeAngle(bot);
    float tAngle = curAngle;
    if (!chaseAngle.IsAngleOkay(curAngle))
    {
        float const diffUpper = Position::NormalizeOrientation(curAngle - chaseAngle.UpperBound());
        float const diffLower = Position::NormalizeOrientation(chaseAngle.LowerBound() - curAngle);
        tAngle = diffUpper < diffLower ? chaseAngle.UpperBound() : chaseAngle.LowerBound();
    }
    target->GetNearPoint(bot, x, y, z, distance, target->ToAbsoluteAngle(tAngle));
}

bool MovementAction::Follow(Unit* target, float distance, float angle)
{
    LeashSourceScope const leashScope(*this, ai::StandLeashSource::Follow);
    // A leader on the other level of a lift place (the Undercity floor under the Ruins, a mesa
    // top): ride the lift to him. The core's follow path otherwise walks down the shaft.
    if (target && !bot->GetTransport() && MoveToTravelTargetAction::FollowViaLift(ai, target))
        return true;
    if (!ai->IsSafe(target))
        return MoveTo2(target, false, false, false, false, nullptr, "move_follow");

    MotionMaster &mm = *bot->GetMotionMaster();

    distance = distance <= target->GetBoundingRadius() ? 0 : distance - target->GetBoundingRadius();

    if (bot->IsMounted() && !bot->IsInCombat() && bot->GetMap() && !bot->GetMap()->IsDungeon())
        distance += kMountedFollowSpacing;

    UpdateMovementState();

    if (FollowOnTransport(target))
        return true;

    WorldPosition botPos(bot);
    WorldPosition tarPos(target);

    //Move to target corpse if alive.
    if (!target->IsAlive() && bot->IsAlive() && target->GetGUID().IsPlayer())
    {
        Player* pTarget = (Player*)target;

        Corpse* corpse = pTarget->GetCorpse();

        if (corpse)
        {
            WorldPosition cPos(corpse);

            if(botPos.fDist(cPos) > sPlayerbotAIConfig.spellDistance)
                return MoveTo(cPos.GetMapId(),cPos.getX(),cPos.getY(), cPos.getZ());
            return false;
        }
    }

    float tDist = botPos.fDist(tarPos);

    if (tDist > sPlayerbotAIConfig.sightDistance || (target->IsFlying() && !bot->IsFlying()) || target->IsInFlight())
    {
        if (target->GetGUID().IsPlayer())
        {
            Player* player = (Player*)target;

            if (ai->IsSafe(player))
            {
                if (PlayerbotAIStorage::Instance().GetAI(player)) //Try to move to where the bot is going if it is closer and in the same direction.
                {
                    WorldPosition longMove = PAI_VALUE(WorldPosition, "last long move");

                    if (longMove)
                    {
                        return MoveTo(longMove.GetMapId(), longMove.getX(), longMove.getY(), longMove.getZ());
                    }
                }
            }

        }
        if (!target->IsInFlight()/* || bot->GetTransport()*/)
           return MoveTo(target, ai->GetRange("follow"), "follow");
    }

    // Handle water transition
    {
        bool targetInWater = (tarPos.isInWater() || tarPos.isUnderWater()) && !botPos.isInWater() && !botPos.isUnderWater();
        bool selfInWater = (botPos.isInWater() || botPos.isUnderWater()) && !tarPos.isInWater() && !tarPos.isUnderWater();
        bool targetOnSurface = botPos.isUnderWater() && tarPos.isInWater() && !tarPos.isUnderWater();
        bool selfOnSurface = tarPos.isUnderWater() && botPos.isInWater() && !botPos.isUnderWater();
        if ((targetInWater || selfInWater || targetOnSurface || selfOnSurface) && !(tarPos.isUnderWater() && botPos.isUnderWater()))
        {
            // in or out of water
            WorldPosition moveToPos = (targetInWater || selfOnSurface) ? tarPos : botPos;
            Unit* targetToCheck = (targetInWater || selfOnSurface) ? target : bot;
            if (const TerrainInfo* terrain = moveToPos.GetTerrain())
            {
                float bottom = const_cast<TerrainInfo*>(terrain)->GetStaticHeight(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), moveToPos.getX(), moveToPos.getY(), moveToPos.getZ());
                float waterLevel = const_cast<TerrainInfo*>(terrain)->GetWaterOrGroundLevel(PhasingHandler::GetEmptyPhaseShift(), terrain->GetId(), moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(), &bottom, true);
                bool canSwimToTarget = selfOnSurface && botPos.IsInLineOfSight(tarPos);
                moveToPos.setZ(waterLevel);
                if (waterLevel > -200000.0f && waterLevel > bottom)
                {
                    PathGenerator pathfinder(bot);
                    WorldPosition::ExcludeSteepSlopes(pathfinder);
                    //Use standard pathfinder to find a route.
                    WorldPosition prevPoint = botPos;
                    pathfinder.CalculatePath(moveToPos.getX(), moveToPos.getY(), moveToPos.getZ(), tarPos.getX(), tarPos.getY(), tarPos.getZ());
                    Movement::PointsArray const& pathPoints = pathfinder.GetPath();
                    if (pathPoints.size() >= 2)
                    {
                        for (uint32 i = 1; i < pathPoints.size() - 1; i++)
                        {
                            WorldPosition pathPoint(bot->GetMapId(), pathPoints[i].x, pathPoints[i].y, pathPoints[i].z);
                            if (selfInWater)
                            {
                                if (pathPoint.isInWater())
                                {
                                    prevPoint = pathPoint;
                                    continue;
                                }
                                if (!MoveTo(prevPoint))
                                {
                                    return MoveTo(pathPoint);
                                }
                                return true;
                            }
                        }
                    }
                    moveToPos = tarPos;
                    return MoveTo(moveToPos);
                }
            }
        }
    }

    bot->SetEmoteState(EMOTE_ONESHOT_NONE);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);

    if (bot->IsNonMeleeSpellCast(true))
    {
        ai::LogCastCancelStop(ai, "follow");
        bot->CastStop();
        ai->InterruptSpell(true, "follow");
    }

    AI_VALUE(LastMovement&, "last movement").Set(target);
    ClearIdleState();

    // Creature aura keep-out: never follow into a listed creature's hazard.
    // Checked before the native follow continues, so a running follow is
    // stopped at the edge too; normal follow resumes once the goal is clear.
    if (sPlayerbotAIConfig.avoidCreatureAuras && HoldFollowOutsideKeepout(target, distance, angle))
        return true;

    // Magma guard (MagmaHazardPolicy.h, RFC first-bridge deaths 2026-11-13):
    // the native follow is not magma-sampled, and the core puts its slot on
    // the navmesh, which calls a shallow lava shelf plain ground. The slot is
    // probed at the z the core will move the bot to (its own clamp, 2 yd into
    // the magma over a thin floor, RFC 2026-11-14): a sinking slot is walked
    // at the dry navmesh z by the module, never held, and the native follow
    // resumes at the caller's distance and angle once the slot clears
    // (PlanMagmaFollow, RestoreFollow).
    // Checked before the FOLLOW_MOTION_TYPE early return, so a follow already
    // running is re-checked too.
    if (HoldFollowOutOfMagma(target, distance, angle))
        return true;

    // dmn-r11 (Codex r11 high 1, Opus F4): the native follow plans its own route like the core chase: under the stand pull's leash, with an
    // idle pack near its line to the target, no native follow starts or goes on: the guarded walk to the follow slot takes its place.
    // The follow's own edge rule sits here, not only in FollowAction::Execute: every caller of Follow() (the flee to the master among them)
    // meets it, so the supervision does not end a follow its caller starts again every tick.
    // r21: the walk is to the formation slot, not to the followed unit, so the edge rule asks the slot: a leader standing inside the stand
    // used to pass its follower a slot past the edge with both checks clear.
    // The slot costs a GetNearPoint probe on every follow: only a member the leash holds can have the judge answer anything but
    // Allow, so an ordinary follower never computes it.
    bool const leashHolds = target->IsInWorld() && target->GetMapId() == bot->GetMapId() && ai::StandLeashHoldsMember(ai, bot);
    float slotX = 0.0f, slotY = 0.0f, slotZ = 0.0f;
    if (leashHolds)
    {
        StandLeashFollowDestination(target, bot, distance, angle, slotX, slotY, slotZ);
        StandLeashMoveVerdict const followVerdict = ai::StandLeashJudgeDestination(ai, bot, StandLeashSource::Follow, slotX, slotY, slotZ);
        if (followVerdict.move == StandLeashMove::Hold)
            return false;
        if (followVerdict.move == StandLeashMove::ToEdge)
            return MoveTo(bot->GetMapId(), followVerdict.x, followVerdict.y, followVerdict.z);
        if (ai::StandLeashCoreChaseHeld(ai, bot, slotX, slotY, slotZ))
            return StandLeashGuardedFollow(slotX, slotY, slotZ);
    }

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
    {
        Unit* currentTarget = sServerFacade.GetChaseTarget(bot);
        // The Penqle generator intentionally keeps its requested angle and
        // offset private. The public target/current-motion contract is enough
        // to let the native generator continue; repeatedly replacing it while
        // following causes jitter and defeats the follow dead-zone.
        if (currentTarget && currentTarget->GetGUID() == target->GetGUID())
            return false;
    }

    // A follower stranded on a dungeon navmesh island (a dais the core follow
    // cannot leave) steps down off the edge; see StepDownOffLedge. After the
    // follow-generator guard above: an active follow move is still closing the
    // gap and must not be cleared for a new spline every tick.
    if (tDist > distance + 3.0f && StepDownOffLedge(target))
        return true;

    // Find jump shortcut
    if (ai->HasStrategy("follow jump", BotState::BOT_STATE_NON_COMBAT) && ai->AllowActivity())
    {
        WorldPosition botPos(bot);
        if (!botPos.isInWater())
        {
            bool tryJump = ai->DoSpecificAction("jump::follow", Event(), true);
            if (tryJump)
                return true;
        }
    }

    // A floor-sink guard for dungeon follow: ForeverCore's FollowMovementGenerator
    // recomputes the slot with GetNearPoint + UpdateAllowedPositionZ and can place
    // the follower off a WMO ledge or clamp it under the floor. Try side offsets
    // when the rear slot hangs off a turn/ledge so Follow keeps moving instead of stalling,
    // and preserve the resolved slot offset on thin WMO decks instead of collapsing on target.
    if (bot->GetMap() && bot->GetMap()->IsDungeon() && !bot->IsFlying() && !bot->IsInFlight() &&
        !bot->GetTransport() && !bot->IsInWater() && !bot->IsUnderWater() &&
        !bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) && !sServerFacade.IsUnderwater(bot) &&
        !target->GetTransport() && !target->IsInWater() && !target->IsUnderWater() && distance > 0.0f)
    {
        auto evalSlot = [&](float candAngle, float& outFx, float& outFy, float& outFloorZ, bool& outSameFloor, float& outClampedZ)
        {
            float fz = 0.0f;
            StandLeashFollowDestination(target, bot, distance, candAngle, outFx, outFy, fz);
            outFloorZ = target->GetPositionZ();
            outSameFloor = SameLevelFloorHeight(bot->GetMap(), outFx, outFy, target->GetPositionZ(), outFloorZ);
            outClampedZ = outSameFloor ? outFloorZ : target->GetPositionZ();
            bot->UpdateAllowedPositionZ(outFx, outFy, outClampedZ);
            return !outSameFloor || (target->GetPositionZ() - outClampedZ > kMaxWaypointDrop);
        };

        float fx = 0.0f, fy = 0.0f, slotFloorZ = target->GetPositionZ(), clampedSlotZ = target->GetPositionZ();
        bool slotSameFloor = false;
        bool slotSinks = evalSlot(angle, fx, fy, slotFloorZ, slotSameFloor, clampedSlotZ);
        if (slotSinks)
        {
            float const altOffsets[] = { M_PI_F / 4.0f, -M_PI_F / 4.0f, M_PI_F / 2.0f, -M_PI_F / 2.0f };
            for (float const delta : altOffsets)
            {
                float altX = 0.0f, altY = 0.0f, altFloorZ = 0.0f, altClampedZ = 0.0f;
                bool altSameFloor = false;
                if (!evalSlot(angle + delta, altX, altY, altFloorZ, altSameFloor, altClampedZ))
                {
                    angle += delta;
                    slotSinks = false;
                    break;
                }
            }
        }
        if (slotSinks)
        {
            if (tDist > distance + sPlayerbotAIConfig.targetPosRecalcDistance)
            {
                float const destX = slotSameFloor ? fx : target->GetPositionX();
                float const destY = slotSameFloor ? fy : target->GetPositionY();
                float const destZ = slotSameFloor ? slotFloorZ : target->GetPositionZ();
                return MoveTo(target->GetMapId(), destX, destY, destZ,
                    false, false, false, false, "move_follow");
            }
            if (slotSameFloor)
                return true;
        }
    }

    mm.Clear();
    if (target)
        mm.MoveFollow(target, distance, ChaseAngle(angle));
    return true;
}

bool MovementAction::HoldFollowOutsideKeepout(Unit* target, float distance, float angle)
{
    // Follow goal: the slot the native follow aims for (target position plus
    // `distance` at `angle` off the target's facing), else the target itself.
    // Bands and hysteresis: PlanCreatureAuraFollow (CreatureAuraKeepoutPolicy.h).
    float const slotAngle = target->GetOrientation() + angle;
    float const slotX = target->GetPositionX() + distance * cos(slotAngle);
    float const slotY = target->GetPositionY() + distance * sin(slotAngle);
    return HoldOutsideKeepout(slotX, slotY, target->GetPositionZ(), target->GetPositionX(), target->GetPositionY(),
        keepoutFollowEngaged, FOLLOW_MOTION_TYPE);
}

bool MovementAction::HoldFollowOutOfMagma(Unit* target, float distance, float angle)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    ObjectGuid const targetGuid = target->GetGUID();
    // A previous hold re-pointed the running follow at distance 0
    // (MagmaHazardPolicy.h: PlanMagmaFollow, RestoreFollow).
    bool const engaged = magmaFollowEngaged == targetGuid;

    // Where the guard runs at all (MagmaHazardPolicy.h): an instance map where
    // magma can be, a listed lava map or one a move's own check has learned.
    // The open world keeps its old movement, and an unlisted map without
    // magma answer is not queried per tick. Leaving the map ends a hold too:
    // the follow generator would keep the distance-0 goal it was handed, so
    // the caller's own slot is sent again.
    if (!MagmaGuardOn(bot))
    {
        if (!engaged)
            return false;
        magmaFollowEngaged = ObjectGuid();
        mm.Clear();
        if (target)
            mm.MoveFollow(target, distance, ChaseAngle(angle));
        return true;
    }
    // Follow goal: the slot the native follow aims for (target position plus
    // `distance` at `angle` off the target's facing), the same point
    // HoldFollowOutsideKeepout plans against.
    float const slotAngle = target->GetOrientation() + angle;
    float const slotX = target->GetPositionX() + distance * cos(slotAngle);
    float const slotY = target->GetPositionY() + distance * sin(slotAngle);
    // Per-tick cost: the memo answers first. The same slot, checked less than
    // kMagmaRecheckMs ago and not moved kMagmaRecheckYd, is a dry follow at
    // once; only a held verdict goes on to the plan, and only a due check
    // costs the bot's own liquid, the slot's route and the target's spot.
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const recheck = ai::MagmaRecheckDue(magmaFollowMemo.valid, slotX, slotY, magmaFollowMemo.x,
        magmaFollowMemo.y, nowMs, magmaFollowMemo.atMs);
    if (!recheck && !magmaFollowMemo.held)
        return false;

    // A bot already standing in magma walks out first: holding it there is a
    // death, and the MoveTo guard lets it out too (MagmaHazardPolicy.h). A
    // hold that already walks it to the target itself keeps running: that is
    // the way out.
    if (WorldPosition(bot).isInMagma())
        return engaged;

    WorldPosition magmaAt = magmaFollowMemo.hazard;
    bool slotInMagma = magmaFollowMemo.held;
    bool targetInMagma = magmaFollowMemo.targetHeld;
    if (recheck)
    {
        WorldPosition const slot(target->GetMapId(), slotX, slotY, target->GetPositionZ());
        ai::MagmaMoveProbe slotMove;
        slotInMagma = SlotGoesIntoMagma(bot, slot, magmaAt, &slotMove);
        // The target's own spot is planned against only when the slot is wet:
        // it decides between following the target itself and holding in place.
        targetInMagma = false;
        magmaFollowMemo.escape = false;
        if (slotInMagma)
        {
            // The rich row carries the clamped and navmesh heights when the
            // slot's own move point sinks; a route-only hazard keeps the
            // refusal line on the route's first magma point.
            if (slotMove.moveInMagma)
                LogMagmaMoveZ(bot, AI_VALUE(LastMovement&, "last movement"), "follow slot", slotX, slotY, slotMove);
            else
                LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            WorldPosition targetMagmaAt;
            targetInMagma = SlotGoesIntoMagma(bot, WorldPosition(target), targetMagmaAt);
            // The core slot's move point sinks (RFC first-bridge deaths
            // 2026-11-14): walk a dry navmesh point with the module instead
            // of holding. The slot itself first, else the safe side behind
            // the leader; no dry point at all holds.
            WorldPosition escape;
            if (slotMove.moveInMagma && DryNavmeshPoint(bot, slotX, slotY, target->GetPositionZ(), escape))
            {
                magmaFollowMemo.escape = true;
            }
            else if (slotMove.moveInMagma)
            {
                float const behind = target->GetOrientation() + 3.14159265f;
                float const reaches[2] = { 2.0f, 4.0f };
                for (float const reach : reaches)
                {
                    float const ex = target->GetPositionX() + reach * cos(behind);
                    float const ey = target->GetPositionY() + reach * sin(behind);
                    if (DryNavmeshPoint(bot, ex, ey, target->GetPositionZ(), escape))
                    {
                        magmaFollowMemo.escape = true;
                        break;
                    }
                }
            }
            if (magmaFollowMemo.escape)
            {
                magmaFollowMemo.escapeX = escape.getX();
                magmaFollowMemo.escapeY = escape.getY();
                magmaFollowMemo.escapeZ = escape.getZ();
            }
        }
        magmaFollowMemo.valid = true;
        magmaFollowMemo.held = slotInMagma;
        magmaFollowMemo.targetHeld = targetInMagma;
        magmaFollowMemo.x = slotX;
        magmaFollowMemo.y = slotY;
        magmaFollowMemo.hazard = magmaAt;
        magmaFollowMemo.atMs = nowMs;
    }

    // A sinking slot must not strand the follower: the module walks the dry
    // navmesh point every tick the slot stays wet (re-issued only when no
    // point move is running), and the native follow resumes at the caller's
    // distance and angle once the slot clears (RestoreFollow below).
    if (slotInMagma && magmaFollowMemo.escape)
    {
        magmaFollowEngaged = targetGuid;
        bool const walking = mm.GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        WorldPosition const escape(target->GetMapId(), magmaFollowMemo.escapeX,
            magmaFollowMemo.escapeY, magmaFollowMemo.escapeZ);
        if (!walking && !MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            ai->StopMoving();
        return true;
    }

    switch (ai::PlanMagmaFollow(slotInMagma, targetInMagma, engaged))
    {
        case ai::MagmaFollowAction::FollowUpstream:
            return false;
        case ai::MagmaFollowAction::RestoreFollow:
            // The slot cleared while the generator still follows at distance
            // 0; Follow's FOLLOW_MOTION_TYPE early return would keep it there,
            // so hand it the caller's slot again. A caller that wants distance
            // 0 already has the goal it asked for; re-dispatching would only
            // reset the generator.
            magmaFollowEngaged = ObjectGuid();
            if (distance > 0.0f)
            {
                mm.Clear();
                if (target)
                    mm.MoveFollow(target, distance, ChaseAngle(angle));
            }
            return true;
        case ai::MagmaFollowAction::HoldOnTarget:
            // The slot is magma but the target's own spot is dry and
            // reachable: follow the target itself (distance 0) until the slot
            // clears. A follow already running on that goal is left alone;
            // re-dispatching it every tick would reset the generator and
            // jitter.
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            magmaFollowEngaged = targetGuid;
            if (mm.GetCurrentMovementGeneratorType() != FOLLOW_MOTION_TYPE ||
                sServerFacade.GetChaseTarget(bot) != target)
            {
                mm.Clear();
                if (target)
                    mm.MoveFollow(target, 0.0f, ChaseAngle(0.0f));
            }
            return true;
        case ai::MagmaFollowAction::HoldInPlace:
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "follow slot");
            magmaFollowEngaged = ObjectGuid();
            ai->StopMoving();
            return true;
    }
    return false;
}

bool MovementAction::HoldChaseOutOfMagma(WorldObject* target, float distance, float angle)
{
    // Where the guard runs at all, as above.
    if (!MagmaGuardOn(bot))
        return false;
    // A zero-offset (melee) chase has no angle: the core sends the bot to a
    // random attack point on the melee ring, so the whole ring decides.
    if (!(distance > 0.0f))
        return HoldMeleeChaseOutOfMagma(target);
    // Chase goal: the slot MoveChase aims for, `distance` from the target at
    // `angle` off the target's facing, with the final angle ChaseTo hands to
    // MoveChase. MoveChase places the point `distance` plus both bounding
    // radii out (TargetedMovementGenerator's GetNearPointAroundPosition).
    // Planning against a point on the bot's side of the target instead cleared
    // a dry radial goal while the behind slot the core actually walks to sat
    // in the lava.
    float const slotDistance = distance + BoundingRadius(target) + BoundingRadius(bot);
    ai::MagmaPoint const goalPoint = ai::ChaseGoalPoint(target->GetPositionX(), target->GetPositionY(),
        target->GetOrientation(), slotDistance, angle);
    // Per-tick cost: the goal point and the memo come first (a chased target
    // barely moves between two ChaseTo ticks). A dry verdict inside the window
    // returns at once; the height query and the route run only on a held hit
    // or a due check.
    uint32 const nowMs = WorldTimer::getMSTime();
    bool const recheck = ai::MagmaRecheckDue(magmaChaseMemo.valid, goalPoint.x, goalPoint.y, magmaChaseMemo.x,
        magmaChaseMemo.y, nowMs, magmaChaseMemo.atMs);
    if (!recheck && !magmaChaseMemo.held)
        return false;
    // No tank pass: the keep-out's tank exemption is about picking up and
    // holding a mob, while lava kills a tank exactly as fast as anything else.
    // A bot already standing in magma walks out first: its own spot is no
    // reason to hold the chase.
    if (WorldPosition(bot).isInMagma())
        return false;

    WorldPosition magmaAt = magmaChaseMemo.hazard;
    bool held = magmaChaseMemo.held;
    if (recheck)
    {
        WorldPosition goal(target->GetMapId(), goalPoint.x, goalPoint.y, target->GetPositionZ());
        float ground = 0.0f;
        if (SameLevelFloorHeight(bot->GetMap(), goalPoint.x, goalPoint.y, target->GetPositionZ(), ground))
            goal.setZ(ground);
        ai::MagmaMoveProbe goalMove;
        held = SlotGoesIntoMagma(bot, goal, magmaAt, &goalMove);
        magmaChaseMemo.valid = true;
        magmaChaseMemo.held = held;
        magmaChaseMemo.x = goalPoint.x;
        magmaChaseMemo.y = goalPoint.y;
        magmaChaseMemo.hazard = magmaAt;
        magmaChaseMemo.atMs = nowMs;
        magmaChaseMemo.escape = false;
        if (held && goalMove.moveInMagma)
        {
            LogMagmaMoveZ(bot, AI_VALUE(LastMovement&, "last movement"), "chase goal", goalPoint.x, goalPoint.y,
                goalMove);
            // The core chase's own move point sinks; a dry navmesh point on
            // the goal is walked with the module instead of standing still.
            WorldPosition escape;
            if (DryNavmeshPoint(bot, goalPoint.x, goalPoint.y, target->GetPositionZ(), escape))
            {
                magmaChaseMemo.escape = true;
                magmaChaseMemo.escapeX = escape.getX();
                magmaChaseMemo.escapeY = escape.getY();
                magmaChaseMemo.escapeZ = escape.getZ();
            }
        }
    }
    if (!held)
        return false;
    if (magmaChaseMemo.escape)
    {
        bool const walking = bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        WorldPosition const escape(target->GetMapId(), magmaChaseMemo.escapeX,
            magmaChaseMemo.escapeY, magmaChaseMemo.escapeZ);
        if (!walking && !MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            ai->StopMoving();
        return true;
    }
    ai->StopMoving();
    LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "chase goal");
    return true;
}

bool MovementAction::HoldMeleeChaseOutOfMagma(WorldObject* target)
{
    Unit* const chased = dynamic_cast<Unit*>(target);
    if (!chased)
        return false;
    // The core's random attack point sits on a ring around the target: at
    // most the target radius plus the bot's combat reach out.
    float const radius = BoundingRadius(target) + std::max(bot->GetCombatReach(), 1.5f);
    uint32 const nowMs = WorldTimer::getMSTime();
    // The ring is re-sampled only when the target, its radius or the ring's
    // centre moved, or the window passed. Per-tick cost: a memo hit answers
    // before the reach check, the target's liquid and the eight samples, and
    // a dry one means the core chase runs untouched.
    bool const ringUnchanged = magmaRingMemoValid && magmaRingMemoTarget == target->GetGUID() &&
        std::fabs(radius - magmaRingMemoRadius) < 0.5f;
    bool const ringDue = ai::MagmaRecheckDue(ringUnchanged, target->GetPositionX(), target->GetPositionY(),
        magmaRingMemoX, magmaRingMemoY, nowMs, magmaRingMemoAtMs);
    if (!ringDue && !magmaRingMemoHeld)
        return false;

    // Already in melee reach of the target with line of sight: the core chase
    // does not move at all, so there is no destination to guard.
    if (bot->IsWithinMeleeRange(chased))
        return false;
    bool inMagma[ai::kMeleeRingSamples] = {};
    WorldPosition magmaAt = magmaRingMemoMagmaAt;
    if (ringDue)
    {
        // The core's random attack point can be as close as the two bounding
        // radii, so a target standing in lava has no reliably dry ring around
        // it.
        WorldPosition const targetPos(target);
        if (targetPos.isInMagma())
        {
            NoteMagmaSeenOnMap(bot->GetMapId());
            magmaRingChaseTarget = ObjectGuid();
            magmaRingMemoValid = true;
            magmaRingMemoHeld = true;
            magmaRingMemoTargetHeld = true;
            magmaRingMemoTarget = target->GetGUID();
            magmaRingMemoX = target->GetPositionX();
            magmaRingMemoY = target->GetPositionY();
            magmaRingMemoRadius = radius;
            magmaRingMemoAtMs = nowMs;
            magmaRingMemoMagmaAt = targetPos;
            ai->StopMoving();
            LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), targetPos, "melee chase ring");
            return true;
        }
        // No magma has ever answered on this map: the single target lookup
        // above is the whole guard, so no ring sampling (8 liquid and height
        // queries) on the maps that have none. The dry verdict is remembered
        // so the next ticks inside the window answer from it.
        if (!ai::MagmaRouteCheckAllowed(ai::MagmaMapLiquidListed(bot->GetMapId()), MagmaSeenOnMap(bot->GetMapId())))
        {
            magmaRingMemoValid = true;
            magmaRingMemoHeld = false;
            magmaRingMemoTargetHeld = false;
            magmaRingMemoTarget = target->GetGUID();
            magmaRingMemoX = target->GetPositionX();
            magmaRingMemoY = target->GetPositionY();
            magmaRingMemoRadius = radius;
            magmaRingMemoAtMs = nowMs;
            return false;
        }
        // A dry target spot says nothing about which bearing the core draws.
        // Each bearing is probed at the z the core will move the chaser to
        // (ai::MagmaAtMoveZ): a ring point over a thin floor above magma is
        // as deadly as one on the lava itself.
        bool magmaSeen = false;
        for (int i = 0; i < ai::kMeleeRingSamples; ++i)
        {
            ai::MagmaPoint const samplePoint = ai::MeleeRingPoint(target->GetPositionX(), target->GetPositionY(), radius, i);
            WorldPosition sample(target->GetMapId(), samplePoint.x, samplePoint.y, target->GetPositionZ());
            float ground = 0.0f;
            if (SameLevelFloorHeight(bot->GetMap(), samplePoint.x, samplePoint.y, target->GetPositionZ(), ground))
                sample.setZ(ground);
            ai::MagmaMoveProbe const move = ai::MagmaAtMoveZ(bot, sample.getX(), sample.getY(), sample.getZ());
            inMagma[i] = move.moveInMagma;
            if (inMagma[i] && !magmaSeen)
            {
                magmaAt = WorldPosition(target->GetMapId(), sample.getX(), sample.getY(), move.moveZ);
                magmaSeen = true;
            }
        }
        if (magmaSeen)
            NoteMagmaSeenOnMap(bot->GetMapId());
        magmaRingMemoValid = true;
        magmaRingMemoHeld = magmaSeen;
        magmaRingMemoTargetHeld = false;
        magmaRingMemoTarget = target->GetGUID();
        magmaRingMemoX = target->GetPositionX();
        magmaRingMemoY = target->GetPositionY();
        magmaRingMemoRadius = radius;
        magmaRingMemoAtMs = nowMs;
        for (int i = 0; i < ai::kMeleeRingSamples; ++i)
            magmaRingMemoInMagma[i] = inMagma[i];
        magmaRingMemoMagmaAt = magmaAt;
    }
    // A memo hit whose target stood in lava: the ring verdicts were not
    // sampled then, so the target's own spot decides on its own.
    if (!ringDue && magmaRingMemoTargetHeld)
    {
        magmaRingChaseTarget = ObjectGuid();
        ai->StopMoving();
        LogMagmaRefusal(bot, AI_VALUE(LastMovement&, "last movement"), magmaAt, "melee chase ring");
        return true;
    }
    ai::MeleeRingPlan const plan = ringDue ? ai::PlanMeleeRing(inMagma, target->GetAbsoluteAngle(bot))
                                           : ai::PlanMeleeRing(magmaRingMemoInMagma, target->GetAbsoluteAngle(bot));
    if (plan.step == ai::MeleeRingStep::KeepRandom)
    {
        magmaRingChaseTarget = ObjectGuid();
        return false;
    }
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (plan.step == ai::MeleeRingStep::Hold)
    {
        magmaRingChaseTarget = ObjectGuid();
        // Every core bearing lands in lava, but a dry navmesh point at the
        // target may still close the gap; holding at range strands the
        // chaser. The next tick's melee-reach check takes over once the bot
        // is there.
        WorldPosition escape;
        bool const walking = bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            sServerFacade.isMoving(bot);
        if (!walking && DryNavmeshPoint(bot, target->GetPositionX(), target->GetPositionY(),
                target->GetPositionZ(), escape) &&
            MoveTo(escape.GetMapId(), escape.getX(), escape.getY(), escape.getZ()))
            return true;
        ai->StopMoving();
        LogMagmaRefusal(bot, lastMove, magmaAt, "melee chase ring");
        return true;
    }
    // Mixed ring: chase the dry bearing nearest the bot's. MoveChase with a
    // nonzero offset honours the angle (GetNearPointAroundPosition, no random
    // step) and places the point target radius + offset + the bot's bounding
    // radius out, so this offset lands the core on the sampled bearing.
    // Accepted limit: only the destination bearing is checked. The eight
    // samples test one point on that ring per bearing; the path the core chase
    // (and the MoveTo fallback below) walks from the bot's spot to the dry
    // bearing is not sampled, so a lava pool between the bot and that bearing
    // is crossed. Sampling each spoke would be a route calculation per
    // bearing, the cost this guard exists to avoid; the MoveTo fallback keeps
    // its own MoveTo2 end-point and route guard.
    float const offset = radius - BoundingRadius(target) - BoundingRadius(bot);
    float const chaseAngle = plan.angle - target->GetOrientation();
    MotionMaster& mm = *bot->GetMotionMaster();
    // Same target and bearing as the chase already running: re-dispatching
    // would reset the generator every tick.
    if (magmaRingChaseTarget == target->GetGUID() && std::fabs(magmaRingChaseAngle - chaseAngle) < 0.01f &&
        mm.GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE && sServerFacade.GetChaseTarget(bot) == target)
        return true;
    if (!(offset > 0.0f))
    {
        // The generator adds both radii itself, so a zero offset would land
        // back in the random branch: walk to the dry bearing instead.
        ai::MagmaPoint const dry = ai::MeleeRingPoint(target->GetPositionX(), target->GetPositionY(), radius,
            plan.index);
        WorldPosition dryPoint(target->GetMapId(), dry.x, dry.y, target->GetPositionZ());
        float dryGround = 0.0f;
        if (!SameLevelFloorHeight(bot->GetMap(), dry.x, dry.y, target->GetPositionZ(), dryGround))
            return false;
        dryPoint.setZ(dryGround);
        return MoveTo(dryPoint.GetMapId(), dryPoint.getX(), dryPoint.getY(), dryPoint.getZ());
    }
    magmaRingChaseTarget = target->GetGUID();
    magmaRingChaseAngle = chaseAngle;
    bot->SetSelection(chased->GetGUID());
    bot->Attack(chased, false);
    if (offset <= 0.0f) mm.MoveChase(chased); else mm.MoveChase(chased, offset, chaseAngle);
    return true;
}

bool MovementAction::HoldChaseOutsideKeepout(WorldObject* target, float distance)
{
    // Chase goal: `distance` from the target toward the bot (the target for a
    // melee chase). Without this a melee chase never met the keep-out: the
    // hazard end-point check below in ChaseTo looks at a point `distance`
    // toward the target from the bot (the bot's own spot for melee), finds no
    // hazard there and hands the move to the core chase, which runs into
    // melee contact with the creature - inside its pulse (Maraudon live test
    // 2026-10-13: a warrior on "reach melee" stood 2-4 yd from a sludge).
    // Tanks pick up and hold mobs: their chase is never held.
    // Not for the rows that give tanks no pass (Living Poison): HoldOutsideKeepout
    // skips only the exempt rows for a tank.
    bool const tankChase = PlayerbotAI::IsTank(bot);
    if (tankChase && !CreatureAuraMapHasNonTankExemptRow(bot->GetMapId()) && !ProximityMineMapListed(bot->GetMapId()))
    {
        keepoutChaseEngaged = ObjectGuid();
        keepoutChaseHoldTarget = ObjectGuid();
        return false;
    }
    float gx = 0.0f, gy = 0.0f;
    CreatureAuraChaseGoal(bot->GetPositionX(), bot->GetPositionY(),
        target->GetPositionX(), target->GetPositionY(), distance, gx, gy);
    // The target itself is planned against first: the cached 15 yd list
    // does not see a sludge chased from farther away until the bot is almost
    // in its pulse.
    Unit* const targetUnit = target->ToUnit();
    if (!HoldOutsideKeepout(gx, gy, target->GetPositionZ(), gx, gy, keepoutChaseEngaged, CHASE_MOTION_TYPE, targetUnit, tankChase))
    {
        keepoutChaseHoldTarget = ObjectGuid();
        return false;
    }

    // Bounded hold: holding outside a ring because the target is inside is
    // no headway. After a few seconds on the same hostile current target the
    // bot sets it aside and picks another (owner decision 2026-10-13), also
    // in group dungeons where the reach give-up is off, so a self-picked
    // sludge is not kited forever. A player's attack order keeps the hold.
    uint32 const nowMs = WorldTimer::getMSTime();
    ObjectGuid const targetGuid = target->GetGUID();
    // The timer starts over for a new target and after a pause in the hold
    // (combat ended mid-hold): a later hold on the same mob must not set it
    // aside on its first tick.
    if (CreatureAuraChaseHoldRestarts(keepoutChaseHoldTarget == targetGuid, nowMs - keepoutChaseHoldLastMs))
    {
        keepoutChaseHoldTarget = targetGuid;
        keepoutChaseHoldSinceMs = nowMs;
    }
    keepoutChaseHoldLastMs = nowMs;
    bool const hostileCurrentTarget = targetUnit && targetUnit == AI_VALUE(Unit*, "current target") &&
        !sServerFacade.IsFriendlyTo(bot, targetUnit);
    bool const ordered = targetGuid == AI_VALUE(ObjectGuid, "explicit attack target");
    if (CreatureAuraSetAsideTarget(hostileCurrentTarget, ordered, nowMs - keepoutChaseHoldSinceMs))
    {
        // Its own book, read by IgnoreTarget and by the picks that bypass
        // the attackers list (the tank's victim, raid marks): all of them
        // refuse the target until the set-aside runs out.
        context->GetValue<std::map<ObjectGuid, uint32>&>("keepout set aside")->Get()[targetGuid] =
            nowMs + kCreatureAuraSetAsideMs;
        context->GetValue<ObjectGuid>("attack target")->Set(ObjectGuid());
        context->GetValue<Unit*>("current target")->Set(nullptr);
        bot->AttackStop();
        // Cached picks would hand the target back within the cache window.
        context->GetValue<std::list<ObjectGuid>>("attackers")->Reset();
        context->GetValue<std::list<ObjectGuid>>("attackers", 1)->Reset();
        context->GetValue<std::list<ObjectGuid>>("possible attack targets")->Reset();
        context->GetValue<Unit*>("dps target")->Reset();
        context->GetValue<Unit*>("dps aoe target")->Reset();
        context->GetValue<Unit*>("tank target")->Reset();
        context->GetValue<bool>("has attackers")->Reset();
        keepoutChaseHoldTarget = ObjectGuid();
        ai->TellDebug(GetMaster(), "Setting aside " + std::string(target->GetName()) +
            " - it stands in a creature aura keep-out", "debug move");
        // Once per set-aside (at most one per 3 s hold), never per tick: the
        // per-bot action log (AiPlayerbot.EnableActionLog) and the detail
        // server log, which carries the other [BOT CHASE] lines.
        botdiag::BotActionLog::Write(ai, "KEEPOUT_SET_ASIDE", "target=%s entry=%u guid=0x%llx forMs=%u",
            (target->GetName().c_str()), target->GetEntry(), (unsigned long long)targetGuid.GetCounter(),
            kCreatureAuraSetAsideMs);
        sLog.outDetail("[BOT CHASE] %s: set aside %s (entry %u) for %u ms - it stands in a creature aura keep-out",
            (bot->GetName().c_str()), (target->GetName().c_str()), target->GetEntry(), kCreatureAuraSetAsideMs);
    }
    return true;
}

bool MovementAction::HoldOutsideKeepout(float gx, float gy, float gz, float ax, float ay, ObjectGuid& engaged,
    MovementGeneratorType nativeType, Unit* first, bool tankChase)
{
    float const bx = bot->GetPositionX(), by = bot->GetPositionY();
    ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
    MotionMaster& mm = *bot->GetMotionMaster();
    auto stopNative = [&mm, nativeType]()
    {
        // Only the native follow or chase is stopped: the hold and back-off
        // moves and the step-out's strafe are point moves that never head
        // inward.
        if (mm.GetCurrentMovementGeneratorType() == nativeType)
        {
            mm.Clear();
            mm.Clear(MOTION_SLOT_DEFAULT);
            mm.MoveIdle();
        }
    };
    std::list<ObjectGuid> candidates = AI_VALUE(std::list<ObjectGuid>, "possible triggers");
    if (first && PossibleTriggersValue::KeepoutFor(first))
    {
        ObjectGuid const firstGuid = first->GetGUID();
        candidates.remove(firstGuid);
        candidates.push_front(firstGuid);
    }
    for (ObjectGuid const& guid : candidates)
    {
        Unit* unit = ai->GetUnit(guid);
        CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit);
        // #1116: a live proximity mine holds follow and chase like a keep-out
        // row, judged on the trigger's own terms (alive, hostile, no tank in
        // combat). Its ring is the keep-out, so a goal inside it is a hold.
        CreatureAuraKeepout mineRow{};
        ProximityMine const* const mine = (!row && unit && unit->IsCreature())
            ? FindProximityMine(unit->GetMapId(), unit->GetEntry()) : nullptr;
        // The arming clock decides the tank, as the step-out's trigger does: a
        // tank in combat is held out only once the mine is armed or about to be.
        bool armed = true;
        std::int32_t armingLeftMs = 0;
        if (mine && mine->armingAura)
            if (Aura* const arming = unit->GetAura(mine->armingAura))
            {
                armed = false;
                armingLeftMs = arming->GetDuration();
            }
        std::uint32_t const mineLeadMs = mine ? ProximityMineLeadTimeMs(
            ProximityMineRingYd(*mine, unit->GetCombatReach(), bot->GetCombatReach()), bot->GetSpeed(MOVE_RUN)) : 0;
        bool const mineRowInUse = mine &&
            ProximityMineAvoidedBy(true, sServerFacade.IsAlive(unit), sServerFacade.IsHostileTo(unit, bot),
                PlayerbotAI::IsTank(bot), bot->IsInCombat(), armed, armingLeftMs, mineLeadMs);
        if (mineRowInUse)
        {
            // #1116: the bands are 2D, so a mine is judged by the height of the
            // bot and of the goal it is heading for: a bot above a mine whose
            // goal stands at the mine's level is still held.
            if (!ProximityMineKeepoutRowAt(*mine, unit->GetCombatReach(), bot->GetCombatReach(),
                    ProximityMineHoldDz(unit->GetPositionZ(), bot->GetPositionZ(), gz), mineRow))
                continue;
            row = &mineRow;
        }
        else
        {
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            if (tankChase && CreatureAuraChaseExempt(*row, true))
                continue; // a tank's chase is not held at this row
        }
        bool const wasEngaged = guid == engaged;
        float const cx = unit->GetPositionX(), cy = unit->GetPositionY();
        float hx = 0.0f, hy = 0.0f;
        CreatureAuraFollowStep step = PlanCreatureAuraFollow(*row, wasEngaged, bx, by, gx, gy, cx, cy, hx, hy);
        if (step == CreatureAuraFollowStep::Follow)
            step = PlanCreatureAuraFollow(*row, wasEngaged, bx, by, ax, ay, cx, cy, hx, hy);
        if (step == CreatureAuraFollowStep::Follow)
            continue;
        engaged = guid;
        if (step == CreatureAuraFollowStep::BackOff || step == CreatureAuraFollowStep::Approach)
        {
            float pointZ = bot->GetPositionZ();
            if (SameLevelFloorHeight(bot->GetMap(), hx, hy, bot->GetPositionZ(), pointZ) &&
                MoveTo(bot->GetMapId(), hx, hy, pointZ))
                return true;
        }
        else if (step == CreatureAuraFollowStep::Hold && mm.GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
        {
            // A point move left over from before (e.g. an earlier move toward
            // the master) that ends inside the hazard is stopped too; the
            // hold and back-off moves end outside it and keep running.
            LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
            if (!lastMove.lastPath.empty())
            {
                WorldPosition const end = lastMove.lastPath.GetBack();
                float const ex = end.getX() - cx, ey = end.getY() - cy;
                float const hazard = CreatureAuraHazardRadius(*row);
                if (ex * ex + ey * ey < hazard * hazard)
                {
                    lastMove.clear();
                    ai->StopMoving();
                }
            }
        }
        // StepOut (the avoid-aoe step-out moves the bot), Hold, or no way to
        // the point: stop rather than follow or chase into the pulse.
        stopNative();
        return true;
    }
    engaged = ObjectGuid();
    return false;
}

bool MovementAction::EndPointInCreatureAuraKeepout(float x, float y, float z)
{
    if (!sPlayerbotAIConfig.avoidCreatureAuras)
        return false;
    // A tank in combat is exempt from the rows that give tanks a pass only.
    bool const tankInCombat = PlayerbotAI::IsTank(bot) && bot->IsInCombat();
    if (tankInCombat && !CreatureAuraMapHasNonTankExemptRow(bot->GetMapId()))
        return false;
    return PossibleTriggersValue::EndPointRinged(ai, x, y, z, AI_VALUE(Unit*, "current target"), tankInCombat);
}

WorldPosition CalculatePerpendicularPoint(const WorldPosition& A, const WorldPosition& B, float offset, bool left = true)
{
    WorldPosition direction = (B - A);
    if (direction)
        direction = direction/direction.size();

    WorldPosition perpendicularDirection(0,-direction.getY(), direction.getX(), direction.getZ());

    if (!left)
    {
        perpendicularDirection.setX(-perpendicularDirection.getX());
        perpendicularDirection.setY(-perpendicularDirection.getY());
    }

    return B + (perpendicularDirection * offset);
}

// dmn-r10 (Codex r10): ChaseTo (or Follow, `source`) while the leash holds the member with an idle pack near its line to the target: the
// walk is a guarded route to the goal (`distance` from the target toward the bot; the target's reach for a melee chase), never a core
// chase or follow. A generator that runs ends here (only that one); a refused walk (the destination or the route rule) is the caller's
// retry later. dmn-r11 (Opus F2): the reach is measured in 3D with both bounding radii (a target on a ledge, a big mob), and the goal
// is not sent again while a walk to it runs and the target has not moved 2 yd.
bool MovementAction::StandLeashGuardedChase(WorldObject* obj, float distance, StandLeashSource source)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    auto const generator = mm.GetCurrentMovementGeneratorType();
    if (generator == CHASE_MOTION_TYPE || generator == FOLLOW_MOTION_TYPE)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle(); // only the generator ends; the guarded walk below starts its own spline
    }
    // dmn-r11 (Opus N1): the core's GetDistance already subtracts both combat reaches (it is an edge distance): no radius is added again.
    // A melee chase is in reach when the core says so (IsWithinMeleeRange); a ranged one at its distance, in 3D.
    Unit* const chasedUnit = dynamic_cast<Unit*>(obj);
    bool const inReach = distance > 0.0f ? bot->GetDistance(obj) <= distance
                                         : (chasedUnit ? bot->IsWithinMeleeRange(chasedUnit) : bot->GetDistance(obj) <= sPlayerbotAIConfig.meleeDistance);
    if (inReach)
    {
        leashChaseGoalOn = false;
        return true; // in reach (3D): nothing to walk, and nothing to start
    }
    // The goal stands `standoff` from the target's centre toward the bot (the direction from the centres, not from the edge distance).
    float const centreDx = bot->GetPositionX() - obj->GetPositionX();
    float const centreDy = bot->GetPositionY() - obj->GetPositionY();
    float const centre2d = std::sqrt(centreDx * centreDx + centreDy * centreDy);
    float const standoff = (distance > 0.0f ? distance : sPlayerbotAIConfig.meleeDistance) * 0.8f + BoundingRadius(obj) + BoundingRadius(bot);
    float goalX = obj->GetPositionX(), goalY = obj->GetPositionY();
    if (centre2d > 0.5f)
    {
        goalX += centreDx / centre2d * standoff;
        goalY += centreDy / centre2d * standoff;
    }
    float const goalZ = obj->GetPositionZ();
    if (leashChaseGoalOn && !bot->IsStopped())
    {
        float const mx = goalX - leashChaseGoalX, my = goalY - leashChaseGoalY, mz = goalZ - leashChaseGoalZ;
        if (mx * mx + my * my + mz * mz < 4.0f)
            return true; // the guarded walk to this goal is running and its route is supervised
    }
    LeashSourceScope const leashScope(*this, source);
    bool const moved = MoveTo(obj->GetMapId(), goalX, goalY, goalZ, false, false, false, false, nullptr, true);
    leashChaseGoalOn = moved;
    leashChaseGoalX = goalX;
    leashChaseGoalY = goalY;
    leashChaseGoalZ = goalZ;
    return moved;
}

// dmn-r10 follow: the native follow plans its own route, so a pack on its line refuses it; the walk that takes its place goes to the
// formation slot the follow aimed for, never to the point on the member's side of the target (that dropped the slot, and a member
// already within the follow distance on the wrong side reported arrival on every retry). Arrival is measured at the slot; a refused
// route holds the member (true: no native follow starts, and the guarded walk is asked again on the next tick).
bool MovementAction::StandLeashGuardedFollow(float slotX, float slotY, float slotZ)
{
    MotionMaster& mm = *bot->GetMotionMaster();
    auto const generator = mm.GetCurrentMovementGeneratorType();
    if (generator == CHASE_MOTION_TYPE || generator == FOLLOW_MOTION_TYPE)
    {
        mm.Clear();
        mm.Clear(MOTION_SLOT_DEFAULT);
        mm.MoveIdle(); // only the generator ends; the guarded walk below starts its own spline
    }
    float const dx = bot->GetPositionX() - slotX, dy = bot->GetPositionY() - slotY, dz = bot->GetPositionZ() - slotZ;
    if (dx * dx + dy * dy + dz * dz <= ai::kStandLeashFollowSlotYd * ai::kStandLeashFollowSlotYd)
    {
        leashFollowGoalOn = false;
        return true; // at its slot: nothing to walk
    }
    if (leashFollowGoalOn && !bot->IsStopped())
    {
        float const mx = slotX - leashFollowGoalX, my = slotY - leashFollowGoalY, mz = slotZ - leashFollowGoalZ;
        if (mx * mx + my * my + mz * mz < 4.0f)
            return true; // the walk to this slot is running and its route is supervised
    }
    LeashSourceScope const leashScope(*this, StandLeashSource::Follow);
    bool const moved = MoveTo(bot->GetMapId(), slotX, slotY, slotZ, false, false, false, false, nullptr, true);
    leashFollowGoalOn = moved;
    leashFollowGoalX = slotX;
    leashFollowGoalY = slotY;
    leashFollowGoalZ = slotZ;
    return true; // the slot is this member's goal: a refused route holds it here
}

bool MovementAction::ChaseTo(WorldObject* obj, float distance, float angle)
{
    // Player control first: a chase of the bot's player-issued attack target carries that target identity into its moves and is
    // not the stand-pull leash's (the party's own chases keep it).
    Unit* const orderedUnit = dynamic_cast<Unit*>(obj);
    ObjectGuid const orderedTarget = orderedUnit && ai::StandPullPlayerOrdered(ai, orderedUnit->GetGUID()) ? orderedUnit->GetGUID() : ObjectGuid();
    bool const playerOrdered = !orderedTarget.IsEmpty();
    LeashOrderScope const leashOrderScope(*this, orderedTarget);

    if (!ai->CanMove())
    {
        sLog.outDetail("[BOT CHASE] %s: CanMove() blocked", (bot->GetName().c_str()));
        return false;
    }

    // The carrier's route home outranks a chase: moving would cancel the walk (host/bg/TbBgObjective.h).
    if (TortoiseBots::bg::BgObjectiveWalkHolds(bot))
        return true;

    if (!ai->IsSafe(obj))
    {
        sLog.outDetail("[BOT CHASE] %s: IsSafe() blocked", (bot->GetName().c_str()));
        return false;
    }

    // The angle MoveChase is handed is final before the guards plan against
    // the chase goal: the behind strategy replaces the caller's angle, and
    // the core treats an angle above 20 (radians) as 0.
    if (ai->HasStrategy("behind", BotState::BOT_STATE_COMBAT))
        angle = GetFollowAngle() / 3 + obj->GetOrientation() + M_PI;
    if (angle > 20)
        angle = 0;

    // Creature aura keep-out: never chase into a listed creature's pulse.
    // Before every chase branch below (the far/out-of-sight walk, the hazard
    // end-point shift and the core chase fallback, which ends in melee
    // contact with the target whatever hazard it stands in).
    if (sPlayerbotAIConfig.avoidCreatureAuras && HoldChaseOutsideKeepout(obj, distance))
        return true;

    // A live boss anchor (BossAnchorPolicy.h, Hakkar's platform): no chase to a hostile beyond its radius plus the melee
    // reach, and every chase destination stays on the circle. Without a live anchor row none of this runs.
    // The meet receiver's chase of its own meet Son inside the bounded allowance (DungeonRunSeekMeetTakeReach,
    // MeetSonChaseExempt) skips the gate and the clamps for that target only; every other chase stays anchored.
    BossAnchorCircle anchor;
    Unit* const chased = dynamic_cast<Unit*>(obj);
    const bool anchored = LiveBossAnchor(ai, bot, anchor) && !(chased && MeetSonChaseExempt(ai, bot, chased));
    if (anchored && chased && bot->IsHostileTo(chased) &&
        !AnchorAllowsChase(anchor, obj->GetPositionX(), obj->GetPositionY(), kBossAnchorChaseReachYd))
    {
        sLog.outDetail("[BOT CHASE] %s -> %s: outside the boss anchor, held", (bot->GetName().c_str()), (obj->GetName().c_str()));
        return false;
    }


    UpdateMovementState();

    bot->SetEmoteState(EMOTE_ONESHOT_NONE);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);


    // Calculate the chase position
    const WorldPosition botPosition(bot);
    const WorldPosition targetPosition(obj);
    const G3D::Vector3 botPoint = botPosition.GetVector3();
    const G3D::Vector3 targetPoint = targetPosition.GetVector3();

    const float distanceToTarget = botPosition.distance(targetPosition);

    // A target out of line of sight is approached the way a far one is: by path to the
    // target itself. The straight-line chase point below is snapped to the ground and
    // must be visible from the bot (IsValidPosition), so for a target inside a mine
    // and a bot on the hill above it that point is the hill - the bot walks there,
    // still sees nothing and repeats, or falls back to a chase that does not move.
    if (distanceToTarget > sPlayerbotAIConfig.sightDistance || !bot->IsWithinLOSInMap(obj, LINEOFSIGHT_ALL_CHECKS))
    {
        float farX = targetPosition.getX();
        float farY = targetPosition.getY();
        float farZ = targetPosition.getZ();
        if (anchored && !ClampMoveToBossAnchor(ai, bot, farX, farY, farZ))
            return false;
        return MoveTo(targetPosition.GetMapId(), farX, farY, farZ);
    }

    // dmn-r10 (Codex r10): THE gate of the core chase under a stand pull's leash. Every branch below that starts or keeps a chase
    // generator (the magma ring chase, the hazard path, the running-chase early return, the jump shortcut, the final MoveChase) is
    // behind it: a chase plans and re-plans its own route, which no idle-pack guard reads, so while the leash holds this member with an
    // idle unit in its read no core chase exists here. The goal is walked by the guarded route instead (StandLeashGuardedChase: the
    // same MoveTo2 judge and route object as the hostile reach), and StandLeashRouteSupervise ends any chase started elsewhere.
    // Codex r19: the route checked is the one the generator walks: its offset near point (distance at the final angle), not the
    // target's own position.
    if (ai::StandLeashHoldsMember(ai, bot))
    {
        float chaseX = obj->GetPositionX(), chaseY = obj->GetPositionY(), chaseZ = obj->GetPositionZ();
        if (distance > 0.0f)
            obj->GetNearPoint(bot, chaseX, chaseY, chaseZ, distance, obj->ToAbsoluteAngle(angle));
        if (!playerOrdered && ai::StandLeashCoreChaseHeld(ai, bot, chaseX, chaseY, chaseZ))
            return StandLeashGuardedChase(obj, distance);
    }

    // Magma hold (MagmaHazardPolicy.h, RFC first-bridge deaths 2026-11-13):
    // the chase goal comes off the navmesh unsampled, so a melee chase could
    // walk onto a lava-covered shelf. Here, after the far/out-of-sight
    // hand-off above (a MoveTo to the target itself, guarded by MoveTo) and
    // before the point move and core chase below; `angle` is the final one
    // MoveChase gets, so the guard plans against the slot the core walks to.
    if (HoldChaseOutOfMagma(obj, distance, angle))
        return true;

    Unit const* targetUnit = obj->ToUnit();
    bool const chaseFloorExempt = bot->IsFlying() || bot->IsInFlight() || bot->GetTransport() ||
        bot->IsInWater() || bot->IsUnderWater() || bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
        sServerFacade.IsUnderwater(bot) || obj->GetTransport() ||
        (targetUnit && (targetUnit->IsFlying() || targetUnit->IsInFlight() ||
            targetUnit->IsInWater() || targetUnit->IsUnderWater() ||
            targetUnit->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING) ||
            sServerFacade.IsUnderwater(const_cast<Unit*>(targetUnit))));

    const G3D::Vector3 directionToTarget = (targetPoint - botPoint).directionOrZero();
    G3D::Vector3 endPoint = botPoint + (directionToTarget * std::min(distance, distanceToTarget));
    WorldPosition endPosition(obj->GetMapId(), endPoint.x, endPoint.y, endPoint.z);
    bool endValid = endPosition.isValid();
    bool holdForHazard = false;
    if (!chaseFloorExempt)
    {
        float floorZ = endPoint.z;
        if (SameLevelFloorHeight(bot->GetMap(), endPoint.x, endPoint.y, endPoint.z, floorZ))
            endPosition.setZ(floorZ);
        else if (distance > 0.0f)
            endValid = false;
    }
    if (anchored && endValid)
    {
        float endX = endPosition.getX();
        float endY = endPosition.getY();
        float endZ = endPosition.getZ();
        if (anchored && !ClampMoveToBossAnchor(ai, bot, endX, endY, endZ))
            return false;
        endPosition = WorldPosition(obj->GetMapId(), endX, endY, endZ);
        endPoint = G3D::Vector3(endX, endY, endZ);
    }

    // Check if the end position is inside a hazard
    HazardPosition hazardPosition;
    if (endValid && endPosition.isValid() && IsHazardNearPosition(endPosition, &hazardPosition))
    {
        // Try to generate a nearby position outside the hazard
        const G3D::Vector3 hazardPoint = hazardPosition.first.GetVector3();
        const float hazardRangeOffset = hazardPosition.second * 1.5f;

        if (anchored)
        {
            // A live boss anchor: both dodges, left then right, are clamped onto the circle and must clear the hazard,
            // stand on the platform floor and pass the hazard and navigation checks; the first that passes is taken,
            // and with neither the chase is held this tick.
            const G3D::Vector3 left = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, true).GetVector3();
            const G3D::Vector3 right = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, false).GetVector3();
            const float dodgeXs[2] = {left.x, right.x};
            const float dodgeYs[2] = {left.y, right.y};
            float dodgeX = 0.0f;
            float dodgeY = 0.0f;
            float dodgeZ = 0.0f;
            auto const accept = [&](float px, float py)
            {
                Map* map = bot->GetMap();
                float const floor = map ? MapHeight(map, px, py, anchor.z + 5.0f) : INVALID_HEIGHT;
                if (!AnchorFloorOk(anchor, floor > INVALID_HEIGHT, floor))
                    return false;
                WorldPosition const candidate(obj->GetMapId(), px, py, floor);
                if (IsHazardNearPosition(candidate) || !IsValidPosition(candidate, botPosition))
                    return false;
                dodgeZ = floor;
                return true;
            };
            if (AnchorPickDodge(anchor, hazardPoint.x, hazardPoint.y, hazardPosition.second, dodgeXs, dodgeYs,
                    dodgeX, dodgeY, accept) < 0)
                return false;
            endPosition = WorldPosition(obj->GetMapId(), dodgeX, dodgeY, dodgeZ);
        }
        else
        {
            // The original dodge, unchanged without an anchor.
            // Generate point translated to the left
            G3D::Vector3 possibleEndPoint = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, true).GetVector3();
            float leftFloorZ = possibleEndPoint.z;
            bool const leftOnFloor = chaseFloorExempt ||
                SameLevelFloorHeight(bot->GetMap(), possibleEndPoint.x, possibleEndPoint.y, botPoint.z, leftFloorZ);

            // Check if point is valid
            WorldPosition possibleEndPosition(bot->GetMapId(), possibleEndPoint.x, possibleEndPoint.y, leftFloorZ);
            if (leftOnFloor && IsValidPosition(possibleEndPosition, botPosition))
            {
                endPosition.x = possibleEndPoint.x;
                endPosition.y = possibleEndPoint.y;
                endPosition.z = leftFloorZ;
            }
            else
            {
                // Generate point translated to the right
                possibleEndPoint = CalculatePerpendicularPoint(endPoint, hazardPoint, hazardRangeOffset, false).GetVector3();
                float rightFloorZ = possibleEndPoint.z;
                bool const rightOnFloor = chaseFloorExempt ||
                    SameLevelFloorHeight(bot->GetMap(), possibleEndPoint.x, possibleEndPoint.y, botPoint.z, rightFloorZ);
                if (rightOnFloor)
                {
                    endPosition.x = possibleEndPoint.x;
                    endPosition.y = possibleEndPoint.y;
                    endPosition.z = rightFloorZ;
                }
                else
                {
                    endValid = false;
                    holdForHazard = true;
                }
            }
        }
    }

    MotionMaster& mm = *bot->GetMotionMaster();

    // Prevent moving if requested to move into a hazard
    if (endValid && endPosition.isValid() && IsValidPosition(endPosition, botPosition))
    {
        std::vector<WorldPosition> path = botPosition.GetPathTo(endPosition,bot);
        if (!chaseFloorExempt && ai::FirstShaftIndex(path.size(), [&](std::size_t i, float& x, float& y, float& z)
                { x = path[i].getX(); y = path[i].getY(); z = path[i].getZ(); }, path.size()) < path.size())
        {
            sLog.outDetail("[BOT CHASE] %s -> %s: chase path crosses shaft, held",
                (bot->GetName().c_str()), (obj->GetName().c_str()));
            return false;
        }
        bool const hazardPath = GeneratePathAvoidingHazards(path);
        // The hazard-avoiding path inserts sideways points; under a live boss anchor every one must stay inside, or
        // the chase is held this tick.
        std::vector<std::pair<float, float>> pathXY;
        if (anchored && hazardPath)
            for (const WorldPosition& point : path)
                pathXY.emplace_back(point.getX(), point.getY());
        if (anchored && hazardPath && !AnchorPathInside(anchor, pathXY))
        {
            sLog.outDetail("[BOT CHASE] %s -> %s: hazard path leaves the boss anchor, held", (bot->GetName().c_str()),
                (obj->GetName().c_str()));
            return false;
        }
        if (hazardPath)
        {
            float distance = botPosition.GetPathLength(path);
            mm.Clear();
            mm.Clear(MOTION_SLOT_DEFAULT);
            mm.MoveIdle(); // A raw spline does not restore the default movement generator.

            std::vector<G3D::Vector3> pointsArray = WorldPosition().toPointsArray(path);
            Movement::MoveSplineInit init(bot);
            init.MovebyPath(pointsArray);
            init.Launch();
            sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f target=%.1f pts=%u wait=%.2f (MovePath)",
                (bot->GetName().c_str()), (obj->GetName().c_str()), distanceToTarget, distance, (uint32)path.size(), distance / bot->GetSpeed(MOVE_RUN));
            WaitForReach(distance);
            return true;
        }
        sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f no hazard-avoidance path (no hazards or unroutable), using MoveChase", (bot->GetName().c_str()), (obj->GetName().c_str()), distanceToTarget);
    }
    else
    {
        sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f endPos invalid, falling back", (bot->GetName().c_str()), (obj->GetName().c_str()), distanceToTarget);
    }

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE)
    {
        if (!bot->IsStopped() &&
            sServerFacade.GetChaseTarget(bot) == obj)
        {
            bot->SetSelection(obj->GetGUID()); //Needed to keep chase going in combat.
            bot->Attack((Unit*)obj, false); //Needed to keep chase going in combat.
            return true;
        }
    }

    // charge
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE && !bot->IsStopped())
    {
        return false;
    }

    if (!ai->IsSafe(obj)) return false;

    // Find jump shortcut
    if (ai->HasStrategy("follow chase", BotState::BOT_STATE_NON_COMBAT) && ai->AllowActivity())
    {
        bool tryJump = ai->DoSpecificAction("jump::chase", Event(), true);
        if (tryJump)
            return true;
    }

    if (holdForHazard) return false;

    // The core chase follows its target wherever it goes: never toward one outside a live boss anchor.
    if (anchored && !InsideAnchor(anchor, obj->GetPositionX(), obj->GetPositionY()))
        return false;

    bot->SetSelection(obj->GetGUID()); //Needed to keep chase going in combat.
    bot->Attack((Unit*)obj, false); //Needed to keep chase going in combat.

    // Inside a dungeon on a WMO floor over terrain/water, ForeverCore's MoveChase
    // clamps destinations with UpdateAllowedPositionZ and can sink bots under the
    // floor. Preserve distance/angle and route via MoveTo (KeepStairNavmeshZ) instead.
    if (bot->GetMap() && bot->GetMap()->IsDungeon() && !chaseFloorExempt)
    {
        float clampedTargetZ = obj->GetPositionZ();
        bot->UpdateAllowedPositionZ(obj->GetPositionX(), obj->GetPositionY(), clampedTargetZ);
        if (obj->GetPositionZ() - clampedTargetZ > kMaxWaypointDrop)
        {
            float destX = obj->GetPositionX();
            float destY = obj->GetPositionY();
            float destZ = obj->GetPositionZ();
            if (distance > 0.0f)
            {
                obj->GetNearPoint(bot, destX, destY, destZ, distance, obj->ToAbsoluteAngle(angle));
                float slotFloorZ = obj->GetPositionZ();
                if (SameLevelFloorHeight(bot->GetMap(), destX, destY, obj->GetPositionZ(), slotFloorZ))
                    destZ = slotFloorZ;
                else
                    destZ = obj->GetPositionZ();
            }
            if (MoveTo(obj->GetMapId(), destX, destY, destZ))
                return true;
        }
    }

    if (distance <= 0.0f) mm.MoveChase((Unit*)obj); else mm.MoveChase((Unit*)obj, distance, angle);
    float dist = sServerFacade.GetDistance2d(bot, obj);
    float distDiff = dist > distance ? dist - distance : 0.f;
    sLog.outDetail("[BOT CHASE] %s -> %s: dist=%.1f target=%.1f wait=%.2f (MoveChase)",
        (bot->GetName().c_str()), (obj->GetName().c_str()), dist, distance, distDiff / bot->GetSpeed(MOVE_RUN));
    WaitForReach(distDiff);

    return true;
}

float MovementAction::MoveDelay(float distance)
{
    return distance / bot->GetSpeed(MOVE_RUN);
}

namespace
{
    // #577: one INFO line per bot and decision change, never per tick, so the next live run reads the follow's ride
    // decisions without Detail logging. "board" is the relocation onto the master's own stopped deck spot, "leave" the
    // relocation to his settled position off every platform, "hold" a wait for a stop or a reachable master, "detach"
    // a cleared stale transport state. Returning to no decision is silent.
    enum FollowRideLog : int
    {
        FollowRideNone = 0,
        FollowRideBoard = 1,
        FollowRideLeave = 2,
        FollowRideHold = 3,
        FollowRideDetach = 4
    };

    char const* FollowRideLogName(int state)
    {
        switch (state)
        {
            case FollowRideBoard: return "board";
            case FollowRideLeave: return "leave";
            case FollowRideHold: return "hold";
            case FollowRideDetach: return "detach";
            default: return "none";
        }
    }

    void LogFollowRide(Player* bot, Unit* target, int state, float distance2d, float levelGap)
    {
        static thread_local std::unordered_map<std::uint64_t, int> lastState;
        int& last = lastState[bot->GetGUID().GetCounter()];
        if (last == state)
            return;
        last = state;
        if (state == FollowRideNone)
            return;
        sLog.outString("[W5] follow-ride bot=%s master=%s decision=%s dist2d=%.1f dz=%.1f",
            bot->GetName().c_str(), target->GetName().c_str(), FollowRideLogName(state), distance2d, levelGap);
    }

    // The master's settle watch behind TransportFollowPolicy::MasterSettled: one per bot, reset every tick the master
    // rides a platform so his step-off starts the clock. The 1 s keeps a relocation from chasing a position a teleport
    // or a fall has not finished moving.
    bool MasterSettledFor(Player* bot, Unit* target, bool masterAboard)
    {
        static thread_local std::unordered_map<std::uint64_t, ai::TransportFollowPolicy::MasterSettledWatch> watches;
        ai::TransportFollowPolicy::MasterSettledWatch& watch = watches[bot->GetGUID().GetCounter()];
        if (masterAboard)
        {
            ai::TransportFollowPolicy::ResetMasterSettled(watch);
            return false;
        }
        Player* const master = target->ToPlayer();
        bool const teleporting = master && master->IsBeingTeleported();
        return ai::TransportFollowPolicy::MasterSettled(watch,
            target->HasUnitMovementFlag(MOVEMENTFLAG_FALLING), teleporting,
            target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), WorldTimer::getMSTime());
    }

    // The board lands the bot just beside the master on the deck rather than inside him; local yards, on the platform's
    // own deck plane.
    constexpr float kBoardSpotSideOffsetYd = 0.5f;
}

// The follow step's hold while a transport decision says wait: the walk under way stops and the follow generator goes,
// so nothing carries the bot on until the decision changes (review of 3cd066baa).
void MovementAction::HoldTransportFollow()
{
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE || !bot->movespline->Finalized())
    {
        bot->GetMotionMaster()->Clear();
        bot->StopMoving();
    }
}

bool MovementAction::FollowOnTransport(Unit* target)
{
    if (!target || !bot->IsInWorld() || !target->IsInWorld() || bot->GetMapId() != target->GetMapId())
        return false;

    // #577: a passenger whose attach landed while its platform moved (a catch-up teleport onto a
    // moving lift) carries an offset off the deck (+4.4 / -3.39 yd on the Deeprun Tram) and can neither board nor step
    // off: the deck check answers "not on the deck" and the platform is the same. Put it back on the deck surface under
    // it first, or detach it when the hull has none there, and decide on the corrected state.
    WorldObject* const botPlatformObject = tbhost::ride::PlatformObjectOf(bot);
    if (botPlatformObject)
        tbhost::ride::ResetPassengerOnDeck(bot, botPlatformObject);
    // Either platform implementation counts: a ship or zeppelin, and the Deeprun Tram and the city lifts (animated
    // type-11 game objects) (review of 666975d9f, high 1). A vehicle seat is a TransportBase too: a bot carried by one
    // stays the core's vehicle business, and a master riding one has no deck to step onto.
    TransportBase* const botPlatform = PlatformOfCompat(bot);
    TransportBase* const masterPlatform = PlatformOfCompat(target);
    if ((bot->GetTransport() && !botPlatform) || (target->GetTransport() && !masterPlatform))
        return false;

    WorldObject* const masterPlatformObject = masterPlatform ? tbhost::ride::PlatformObjectOf(target) : nullptr;

    ai::TransportFollowPolicy::TransportFollowInput in;
    in.botAboard = botPlatform != nullptr;
    in.masterAboard = masterPlatform != nullptr;
    in.sameTransport = botPlatform == masterPlatform;
    in.botStaleTransport = !bot->GetTransport() && !bot->m_movementInfo.transport.guid.IsEmpty();
    // Feet to feet (review of 1139adb93): GetDistance subtracts both combat reaches.
    in.distance2d = bot->GetExactDist2d(target);
    in.levelGap = std::fabs(bot->GetPositionZ() - target->GetPositionZ());
    // The master's platform must stand at its stop before the bot is put on it; an unreadable platform reads as moving.
    if (masterPlatformObject)
        in.platformStopped = tbhost::ride::PlatformStopped(masterPlatformObject);
    // A bot aboard its own platform rides it until that platform stops; an unreadable platform never lets it off.
    in.botPlatformStopped = !in.botAboard;
    if (in.botAboard)
        in.botPlatformStopped = botPlatformObject && tbhost::ride::PlatformStopped(botPlatformObject);
    // The leave gate: the master is off every transport and his own position has held still (never falling, never a
    // teleport in flight). The watch resets while he rides, so his step-off starts the clock; the relocation below is
    // to that position alone.
    if (in.botAboard || in.masterAboard)
        in.masterSettled = MasterSettledFor(bot, target, in.masterAboard);

    switch (ai::TransportFollowPolicy::DecideTransportFollow(in))
    {
        case ai::TransportFollowPolicy::TransportFollowStep::None:
            LogFollowRide(bot, target, FollowRideNone, in.distance2d, in.levelGap);
            return false;
        case ai::TransportFollowPolicy::TransportFollowStep::DetachStale:
            // State with no transport behind it freezes every later move: drop
            // it here, without a teleport, and let ordinary following resume.
            LogFollowRide(bot, target, FollowRideDetach, in.distance2d, in.levelGap);
            ClearStaleTransportStateCompat(bot);
            return false;
        case ai::TransportFollowPolicy::TransportFollowStep::Wait:
            // Out of reach, a moving platform, or a falling master: a HOLD,
            // not a hand-off (review of 3cd066baa): the core follow checks
            // neither transports nor a falling target, so ordinary following
            // would walk a passenger off toward the master or up a lift shaft.
            // Stop and consume the follow step; this step looks again next tick.
            LogFollowRide(bot, target, FollowRideHold, in.distance2d, in.levelGap);
            HoldTransportFollow();
            return true;
        case ai::TransportFollowPolicy::TransportFollowStep::Board:
        {
            // The master's own transport offset is the only trusted deck spot: relocate the bot there (just beside him)
            // and make it a passenger. No walk, no navmesh or static-height sample; the decision has checked that the
            // platform stands at its stop.
            LogFollowRide(bot, target, FollowRideBoard, in.distance2d, in.levelGap);
            Position offset = masterPlatform->GetPositionOffsetTo(target->GetPosition());
            offset.Relocate(offset.GetPositionX() + kBoardSpotSideOffsetYd, offset.GetPositionY(),
                offset.GetPositionZ(), target->GetOrientation());
            Position const deckSpot = masterPlatform->GetPositionWithOffset(offset);
            bot->GetMotionMaster()->Clear();
            if (Map* const map = bot->GetMap())
                map->PlayerRelocation(bot, deckSpot.GetPositionX(), deckSpot.GetPositionY(), deckSpot.GetPositionZ(),
                    deckSpot.GetOrientation());
            masterPlatform->AddPassenger(bot, offset);
            // The core's transport-enter movement in the platform's frame, as a vehicle seat is entered, so every client
            // that sees the bot learns it is aboard (review of 1139adb93, high 3).
            bot->GetMotionMaster()->LaunchMoveSpline([offset](Movement::MoveSplineInit& init)
            {
                init.DisableTransportPathTransformations();
                init.MoveTo(offset.GetPositionX(), offset.GetPositionY(), offset.GetPositionZ(), false, true);
                init.SetFacing(offset.GetOrientation());
                init.SetTransportEnter();
            });
            return true;
        }
        case ai::TransportFollowPolicy::TransportFollowStep::Leave:
        {
            // The master is off every transport and settled, and this platform stands at its stop: drop the seat and
            // put the bot on his own position. No ground probe, no edge search, no walk across the boundary; the
            // platform no longer carries it, so a same-map relocation is what the host ride seam uses.
            LogFollowRide(bot, target, FollowRideLeave, in.distance2d, in.levelGap);
            bot->GetMotionMaster()->Clear();
            botPlatform->RemovePassenger(bot);
            // A same-map teleport, not a bare relocation: every client sees the bot land, and its movement info drops
            // the transport. Combat and the pet stay.
            bot->TeleportTo(bot->GetMapId(), target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(),
                target->GetOrientation(), TELE_TO_NOT_LEAVE_COMBAT | TELE_TO_NOT_UNSUMMON_PET);
            return true;
        }
    }
    return false;
}

void MovementAction::WaitForReach(float distance)
{
    float duration = 1000.0f * MoveDelay(distance) + sPlayerbotAIConfig.reactDelay;
    if (duration > sPlayerbotAIConfig.maxWaitForMove)
        duration = sPlayerbotAIConfig.maxWaitForMove;

    /*Unit* target = *ai->GetAiObjectContext()->GetValue<Unit*>("current target");
    Unit* player = *ai->GetAiObjectContext()->GetValue<Unit*>("enemy player target");
    if ((player || target) && duration > sPlayerbotAIConfig.globalCoolDown)
        duration = sPlayerbotAIConfig.globalCoolDown;*/

    if (duration < 0.0f)
        duration = 0.0f;

    SetDuration(duration);
}

void MovementAction::WaitForReach(const Movement::PointsArray& path)
{
    float distance = 0.0f;
    if(!path.empty())
    {
        const G3D::Vector3* previousPoint = &path[0];
        for (auto it = path.begin() + 1; it != path.end(); ++it)
        {
            const G3D::Vector3& pathPoint = (*it);
            distance += (*previousPoint - pathPoint).length();
            previousPoint = &pathPoint;
        }
    }

    WaitForReach(distance);
}

bool MovementAction::Flee(Unit *target)
{
    // dmn-r10: every flee walk (the lead trail, the step away, the manager's spot, the walk to a member) is the Flee source.
    LeashSourceScope const leashScope(*this, ai::StandLeashSource::Flee);
    Player* master = GetMaster();
    if (!target)
        target = master;

    if (!target)
        return false;

    if (!sPlayerbotAIConfig.fleeingEnabled)
        return false;

    LastMovement& fleeMovement = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    fleeMovement.fleeFailures.Observe(tbhost::GuidKey(target->GetGUID()),
        target->GetMapId(), sServerFacade.GetDistance2d(bot, target), nowMs, bot->movespline->GetId());

    if (!ai->CanMove())
    {
        fleeMovement.fleeFailures.Clear();
        ai->TellError(GetMaster(), "I am stuck while fleeing");
        return false;
    }

    // (#903: melee-range repositioning is not a hazard escape - stepping
    // out mid-cast cancels the bar. Finish the cast first; the trigger
    // re-fires next tick. The already-running flee above keeps running.)
    if (ai::MoveBlockedByCast(bot->IsNonMeleeSpellCast(false, true, true), false))
        return false;

    Unit* const currentVictim = target->GetThreatManager().GetLastVictim();
    const bool isTarget = currentVictim == bot;

    time_t lastFlee = AI_VALUE(LastMovement&, "last movement").lastFlee;
    time_t now = time(0);
    uint32 fleeDelay = urand(2, sPlayerbotAIConfig.returnDelay / 1000);

    // let hunter kite mob
    if (isTarget && bot->GetClass() == CLASS_HUNTER)
    {
        fleeDelay = 1;
    }

    if (lastFlee && sServerFacade.isMoving(bot))
    {
        if ((now - lastFlee) <= fleeDelay)
        {
            return true;
        }
    }

    const bool isHealer = ai->IsHeal(bot);
    const bool isTank = ai->IsTank(bot);
    const bool isDps = !isHealer && !isTank;
    const bool isRanged = ai->IsRanged(bot);
    const bool needHealer = !isHealer && AI_VALUE2(uint8, "health", "self target") < 50;

    Unit* fleeTarget = nullptr;
    Group* group = bot->GetGroup();
    // Cleared ground first: in a dungeon or raid a mob on a caster, healer or
    // ranged bot backs it off along the recorded trail before the old order runs, whose run-to-member
    // step can walk toward the next pack and whose usefulness check refuses a
    // mob that hits from melee range without standing inside the bot yet.
    // Hold position turns every self-initiated move away off.
    Map* instanceMap = bot->GetMap();
    if (isTarget && !isTank && (isRanged || isHealer) && !ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT) &&
        group && instanceMap && (instanceMap->IsDungeon() || instanceMap->IsRaid()))
    {
        bool const playerAttacker = target->IsPlayer();
        float const trailDistance = (playerAttacker || WorldPosition(bot).isOverworld())
            ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");
        IdleMobVeto const trailVeto(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets no los"), target, trailDistance);
        if (FleeAlongLeadTrail(target, trailDistance, trailVeto, nowMs))
            return true;
    }

    if (group)
    {
        Unit* spareTarget = nullptr;
        std::vector<Unit*> possibleTargets;
        const float minFleeDistance = 5.0f;
        const float maxFleeDistance = isTarget ? 40.0f : ai->GetRange("spell") * 1.5;
        const float minRangedTargetDistance = ai->GetRange("spell") / 2 + ai->GetRange("follow");

        for (Player* groupMember : LiveGroupMembers(group))
        {

            // Ignore group member if is not alive or on a different zone
            if (!groupMember || groupMember->IsBeingTeleported() || groupMember == bot || groupMember == master || !sServerFacade.IsAlive(groupMember) || bot->GetMapId() != groupMember->GetMapId())
                continue;

            // Don't flee to group member if too close or too far
            float const distanceToGroupMember = sServerFacade.GetDistance2d(bot, groupMember);
            if (distanceToGroupMember < minFleeDistance || distanceToGroupMember > maxFleeDistance)
                continue;

            if (PlayerbotAI* groupMemberBotAi = PlayerbotAIStorage::Instance().GetAI(groupMember))
            {
                // Ignore if the group member is affected by an aoe spell
                if (groupMemberBotAi->GetAiObjectContext()->GetValue<bool>("has area debuff", "self target")->Get())
                    continue;
            }

            // If the bot is currently being targeted
            if(isTarget)
            {
                // Try to flee to tank
                if (ai->IsTank(groupMember))
                {
                    float distanceToTank = sServerFacade.GetDistance2d(bot, groupMember);
                    float distanceToTarget = sServerFacade.GetDistance2d(bot, target);
                    if (distanceToTank > minFleeDistance && distanceToTank < maxFleeDistance)
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
            }
            else
            {
                // Try to flee to healers (group healers together or approach a healer if needed)
                if ((isHealer && ai->IsHeal(groupMember)) || needHealer)
                {
                    const float distanceToTarget = sServerFacade.GetDistance2d(groupMember, target);
                    if (distanceToTarget > minRangedTargetDistance && (needHealer || groupMember->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS)))
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
                // Try to flee to ranged (group ranged together)
                else if (isRanged && ai->IsRanged(groupMember))
                {
                    const float distanceToTarget = sServerFacade.GetDistance2d(groupMember, target);
                    if (distanceToTarget > minRangedTargetDistance && distanceToTarget < ai->GetRange("spell") &&
                        groupMember->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS))
                    {
                        possibleTargets.push_back(groupMember);
                    }
                }
            }
        }

        if (!possibleTargets.empty())
        {
            fleeTarget = possibleTargets[urand(0, possibleTargets.size() - 1)];
        }
        else
        {
            // If nothing was found, let's try the master
            if (master && sServerFacade.IsAlive(master) && master->IsWithinLOSInMap(target, LINEOFSIGHT_ALL_CHECKS))
            {
                // Don't flee to group member if too close or too far
                float const distanceToMaster = sServerFacade.GetDistance2d(bot, master);
                if (distanceToMaster > minFleeDistance && distanceToMaster < maxFleeDistance)
                {
                    if(isRanged)
                    {
                        const float distanceToTarget = sServerFacade.GetDistance2d(master, target);
                        if (distanceToTarget > minRangedTargetDistance && distanceToTarget < ai->GetRange("spell"))
                        {
                            fleeTarget = master;
                        }
                    }
                    else
                    {
                        fleeTarget = master;
                    }
                }
            }
        }
    }

    // #947: a member hit in a dungeon runs to a group member only where neither the way there nor the spot it lands
    // on wakes a pack nobody has pulled (an unpulled mob's aggro radius, the same veto the step-away and the lead trail
    // use). `IsDungeon()` is every dungeon or raid map and every group, not only a run's: a real player's bots in a
    // dungeon get the same protection. A member standing inside such a pack's reach (a tank fighting at its edge, a
    // healer that ran ahead) is no refuge, nor is one behind a sleeping pack: the flee goes on to the step-away below,
    // which refuses those landings too.
    IdleMobVeto const* memberVeto = nullptr;
    std::optional<IdleMobVeto> memberVetoStore;
    if (fleeTarget && instanceMap && instanceMap->IsDungeon())
    {
        if (ai::PoolFleeMemberBackedOff(fleeMovement.memberFleeRefusedMs, nowMs, fleeMovement.memberFleeRefusedKey,
                tbhost::GuidKey(fleeTarget->GetGUID())))
        {
            // A flee to a member the veto refused a moment ago is not read again: no path query every tick while the bot is hit and the
            // step-away finds nothing either.
            fleeTarget = nullptr;
        }
        else
        {
            // The walk the bot takes is the navmesh path to the member (it can bend round terrain, and an incomplete one stops short of the
            // member), so that path is read; with no path the straight line is. The sleeping mobs are picked by that walk's length, not by
            // the straight distance: a bend takes the far points beyond it.
            float const memberX = fleeTarget->GetPositionX(), memberY = fleeTarget->GetPositionY();
            std::vector<std::pair<float, float>> pathPoints;
            for (WorldPosition const& step : WorldPosition(fleeTarget->GetMapId(), memberX, memberY, fleeTarget->GetPositionZ())
                     .getPathStepFrom(WorldPosition(bot), bot))
                pathPoints.emplace_back(step.getX(), step.getY());
            float const walkYd = ai::PoolFleeWalkLength(pathPoints, bot->GetPositionX(), bot->GetPositionY(), memberX, memberY);
            memberVetoStore.emplace(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets no los"), target, walkYd);
            memberVeto = &*memberVetoStore;
            // The veto keeps the 16 nearest sleepers; a relevant one cut beyond them (Saturated) means nothing found is no proof of a clear
            // way, which refuses it.
            if (memberVeto->Saturated() || ai::PoolFleePathWakes(pathPoints, bot->GetPositionX(), bot->GetPositionY(), memberX, memberY,
                    [memberVeto](float x, float y) { return memberVeto->Wakes(x, y); }))
            {
                fleeMovement.memberFleeRefusedMs = nowMs ? nowMs : 1;
                fleeMovement.memberFleeRefusedKey = tbhost::GuidKey(fleeTarget->GetGUID());
                fleeTarget = nullptr;
            }
        }
    }

    bool succeeded = false;
    if (fleeTarget)
    {
        succeeded = MoveNear(fleeTarget, sPlayerbotAIConfig.contactDistance, memberVeto);
    }

    if (!ai->HasRealPlayerMaster() && !ai->IsRealPlayer(target))
    {
        // A flee toward a group member is already under way: keep it.
        if (succeeded)
            return true;

        bool fullDistance = false;
        if (target->IsPlayer())
            fullDistance = true;
        if (WorldPosition(bot).isOverworld())
            fullDistance = true;

        float distance = fullDistance ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");

        // Not a MoveChase at flee range: the core chase generator holds
        // position while a standing target is within 1.4x the offset, so that
        // flee "succeeded" every tick without moving. A checked point step
        // moves for real, and fails when there is nowhere to go so the
        // engine falls back to fighting.
        return FleeStepAway(target, distance);
    }

    // Generate a position to flee
    if(!succeeded)
    {
        if (lastFlee && bot->GetGroup())
        {
            if (!lastFlee)
            {
                AI_VALUE(LastMovement&, "last movement").lastFlee = now;
            }
            else
            {
                if ((now - lastFlee) > fleeDelay)
                {
                    AI_VALUE(LastMovement&, "last movement").lastFlee = 0;
                }
                else
                {
                    succeeded = false;
                }
            }
        }
        bool fullDistance = false;
        if (target->IsPlayer())
            fullDistance = true;
        if (WorldPosition(bot).isOverworld())
            fullDistance = true;

        float const fleeDistance = fullDistance ? (ai->GetRange("flee") * 2) : ai->GetRange("flee");
        FleeManager manager(bot, fleeDistance, (target ? bot->GetAbsoluteAngle(target) : 0.0f) + M_PI);
        if (!manager.isUseful())
        {
            return false;
        }

        // Around a corner the next pack has no line of sight to the bot yet,
        // so the list without the sight filter is the one that knows it.
        IdleMobVeto const idleMobs(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets no los"), target, fleeDistance);
        if (FleeAlongLeadTrail(target, fleeDistance, idleMobs, nowMs))
            return true;
        manager.SetIdleMobVeto(&idleMobs);

        if (!urand(0, 50) && ai->HasStrategy("emote", BotState::BOT_STATE_NON_COMBAT))
        {
            std::vector<uint32> sounds;
            sounds.push_back(304); // guard
            sounds.push_back(306); // flee
            ai->PlayEmote(sounds[urand(0, sounds.size() - 1)]);
        }

        float rx, ry, rz;
        if (!manager.CalculateDestination(&rx, &ry, &rz, &fleeMovement.fleeFailures, nowMs))
        {
            ai->TellError(GetMaster(), "Nowhere to flee");
            return false;
        }

        float const fleeHeading = WorldPosition(bot).GetAngleTo(
            WorldPosition(target->GetMapId(), rx, ry, rz));
        float const fleeStartDistance = sServerFacade.GetDistance2d(bot, target);
        if(MoveTo(target->GetMapId(), rx, ry, rz))
        {
            NoteFleeDispatch(target, fleeHeading, fleeStartDistance, nowMs);
            succeeded = true;
        }
    }

    return succeeded;
}

// Back off the way the group came: the leader's recorded path is ground the
// group already walked through. Farthest step first, shorter ones after it.
bool MovementAction::FleeAlongLeadTrail(Unit* target, float distance, IdleMobVeto const& idleMobs, uint32 nowMs)
{
    std::vector<FollowTrailPoint> const& trail = ai->GetLeadTrail();
    int nearest = -1;
    int const first = FollowTrailBackOffIndex(trail, bot->GetPositionX(), bot->GetPositionY(), distance, &nearest);
    if (first < 0)
        return false;

    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    WorldPosition const botPos(bot);
    float const startDistance = sServerFacade.GetDistance2d(bot, target);
    // The leash (FleeTrailPointLeashed): the nearest living tank of the group on this map, not the bot itself.
    // Dungeons only (the general flee calls this in the open world too): there no tank is looked for.
    bool tankKnown = false;
    float tankX = 0.0f, tankY = 0.0f, tankYd = 0.0f;
    Map* const leashMap = bot->GetMap();
    if (Group* group = leashMap && leashMap->IsDungeon() ? bot->GetGroup() : nullptr)
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || member == bot || !sServerFacade.IsAlive(member) || member->GetMapId() != bot->GetMapId() ||
                !ai->IsTank(member))
                continue;
            float const yd = sServerFacade.GetDistance2d(bot, member);
            if (!tankKnown || yd < tankYd)
            {
                tankKnown = true;
                tankX = member->GetPositionX();
                tankY = member->GetPositionY();
                tankYd = yd;
            }
        }
    for (int i = first; i < nearest; ++i)
    {
        FollowTrailPoint const& point = trail[static_cast<std::size_t>(i)];
        if (sServerFacade.GetDistance2d(target, point.x, point.y) < startDistance + sPlayerbotAIConfig.followDistance)
            continue;
        if (!FleeTrailPointLeashed(point.x, point.y, tankKnown, tankX, tankY))
            continue;
        float const heading = botPos.GetAngleTo(WorldPosition(bot->GetMapId(), point.x, point.y, point.z));
        if (!lm.fleeFailures.IsHeadingFree(heading, nowMs))
            continue;
        if (idleMobs.Wakes(point.x, point.y))
            continue;
        if (!target->IsWithinLOS(point.x, point.y, point.z + bot->GetCollisionHeight(), LINEOFSIGHT_ALL_CHECKS))
            continue;
        if (!MoveTo(bot->GetMapId(), point.x, point.y, point.z))
            continue;
        NoteFleeDispatch(target, heading, startDistance, nowMs);
        return true;
    }
    return false;
}

void MovementAction::NoteFleeDispatch(Unit* target, float heading, float startDistance, uint32 nowMs)
{
    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    time_t const now = time(0);
    // Count successive flee dispatches so FleeMultiplier can detect a flee loop and
    // hand priority back to spellcasting. A dispatch within the return window of the
    // previous one is "subsequent" (loop); otherwise it's a fresh flee episode.
    if (lm.lastFleeAttempt && (now - lm.lastFleeAttempt) <= (time_t)(sPlayerbotAIConfig.returnDelay / 1000))
        lm.fleeCount++;
    else
        lm.fleeCount = 1;
    lm.lastFleeAttempt = now;
    lm.lastFlee = now;
    lm.fleeFailures.BeginAttempt(tbhost::GuidKey(target->GetGUID()),
        target->GetMapId(), heading, startDistance, nowMs, bot->movespline->GetId());
    lm.lastSpreadStepMs = WorldTimer::getMSTime();
}

bool MovementAction::FleeStepAway(Unit* target, float distance)
{
    LastMovement& lm = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    // A search that just found nothing is not repeated every tick.
    if (PoolFleeSearchBackedOff(lm.fleeNoSpotMs, nowMs))
        return false;

    WorldPosition const botPos(bot);
    float const startDistance = sServerFacade.GetDistance2d(bot, target);
    // R3 (fair-fight losses): flee from the attackers' pack, not from one
    // mob. A bot between two attackers that ran from the current target
    // alone could step toward the second one (median 0 yd gained, Oct 2026
    // poll). The centroid of the live attackers is the pack's middle; the
    // single-target heading stays when there is no pack (solo target).
    float away;
    {
        // Fixed stack scratch: attacker counts are tiny and this runs every
        // flee tick, so no heap vector. Total live attackers is counted
        // separately because the centroid only sees the capped prefix.
        Unit* liveAttackers[kPoolFleeMaxPackAttackers];
        int liveCount = 0;
        int totalLive = 0;
        for (Unit* attacker : bot->getAttackers())
        {
            if (!attacker || !sServerFacade.IsAlive(attacker) || attacker->GetMapId() != bot->GetMapId())
                continue;
            ++totalLive;
            if (liveCount < kPoolFleeMaxPackAttackers)
                liveAttackers[liveCount++] = attacker;
        }
        ai::FleePackPoint pack = ai::PoolFleePackCentroid(
            ai::FleeAttackerPrefix<Unit*>{ liveAttackers, liveCount },
            [](Unit* unit, float& x, float& y) { x = unit->GetPositionX(); y = unit->GetPositionY(); return true; });
        if (pack.valid && totalLive > 1)
            away = std::atan2(bot->GetPositionY() - pack.y, bot->GetPositionX() - pack.x);
        else
            away = target->GetAbsoluteAngle(bot);
    }

    IdleMobVeto const idleMobs(ai, bot, AI_VALUE(std::list<ObjectGuid>, "possible targets"), target, distance);

    float offsets[kPoolFleeHeadingCount];
    int const count = PoolFleeHeadingOffsets(offsets);
    for (int i = 0; i < count; ++i)
    {
        float const heading = away + offsets[i];
        // Headings that just failed to gain distance are skipped; when every
        // one has failed the bot fights instead of fleeing again.
        if (!lm.fleeFailures.IsHeadingFree(heading, nowMs))
            continue;

        WorldPosition cand = botPos + WorldPosition(0, distance * cos(heading), distance * sin(heading), 0.0f);
        float const allowedStep = ai::FloorMaxStepForDistance(distance);
        float candZ = botPos.getZ();
        if (!SameLevelFloorHeight(bot->GetMap(), cand.getX(), cand.getY(), botPos.getZ(), candZ, allowedStep))
        {
            WorldPosition onMesh(bot->GetMapId(), cand.getX(), cand.getY(), botPos.getZ());
            if (!onMesh.ClosestCorrectPoint(3.0f, allowedStep, bot->GetInstanceId()) ||
                !ai::FloorHeightOnSameLevel(botPos.getZ(), onMesh.getZ(), allowedStep))
                continue;
            candZ = onMesh.getZ();
        }
        cand.setZ(candZ);
        if (cand.isInWater())
            continue;

        if (idleMobs.Wakes(cand.getX(), cand.getY()))
            continue;

        if (!bot->IsWithinLOS(cand.getX(), cand.getY(), cand.getZ() + bot->GetCollisionHeight()))
            continue;
        if (!botPos.canPathTo(cand, bot))
            continue;
        // #1049: a flee lands inside the fight tether's bound of the tank, like the lead-trail flee's leash.
        if (!ai::FightTetherAllowsPoint(ai, bot, cand.getX(), cand.getY(), cand.getZ()))
            continue;
        if (!MoveTo(bot->GetMapId(), cand.getX(), cand.getY(), cand.getZ()))
            continue;

        NoteFleeDispatch(target, heading, startDistance, nowMs);
        lm.fleeNoSpotMs = 0;
        return true;
    }

    lm.fleeNoSpotMs = nowMs ? nowMs : 1;
    return false;
}

void MovementAction::ClearIdleState()
{
    context->GetValue<time_t>("stay time")->Set(0);
    context->GetValue<ai::PositionMap&>("position")->Get()["random"].Reset();
}

bool MovementAction::IsValidPosition(const WorldPosition& position, const WorldPosition& visibleFromPosition)
{
    const WorldPosition botPosition(bot);
    return botPosition.canPathTo(position, bot) &&
           MaNGOS::IsValidMapCoord(position.getX(), position.getY(), position.getZ(), 0.0f) &&
           position.IsInLineOfSight(visibleFromPosition, bot->GetCollisionHeight()) &&
           !IsHazardNearPosition(position);
}

bool MovementAction::IsHazardNearPosition(const WorldPosition& position, HazardPosition* outHazard)
{
    AiObjectContext* context = PlayerbotAIStorage::Instance().GetAI(bot)->GetAiObjectContext();
    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");
    if (!hazards.empty())
    {
        for (const HazardPosition& hazard : hazards)
        {
            const WorldPosition& hazardPosition = hazard.first;
            const float hazardRange = hazard.second;
            const float distance = position.distance(hazardPosition);
            if (distance <= hazardRange)
            {
                if (outHazard)
                {
                    *outHazard = hazard;
                }

                return true;
            }
        }
    }

    return false;
}

bool MovementAction::StepDownOffLedge(Unit* target)
{
    // Dungeon navmeshes have islands: raised daises and ledges the mesh does
    // not link to the floor (Uldaman's Hall of the Keepers has 17, about 4 yd
    // up). A bot summoned or teleported onto one gets only a partial path to
    // its target that ends about a yard from it; the core's chase and follow
    // stand still on such a path in sight of the target and the reach waited
    // out the whole fight (Uldaman VM run 2026-10-12, the party on the dais
    // above the Rockchewer). Owner decision 2026-10-12: in dungeons only, the
    // bot steps down off the ledge like a player does. Nothing here runs
    // outside instances, and the probe is paced by ledgeStepDown so no bot
    // searches on every tick.
    if (!target || !target->IsInWorld() || target->GetMapId() != bot->GetMapId())
        return false;

    Map* map = bot->GetMap();
    if (!map || !map->IsDungeon() || bot->GetTransport() || bot->IsInFlight() || bot->IsFlying() || bot->IsInWater())
        return false;

    if (!ai->CanMove() || !ai->IsSafe(target) || bot->IsNonMeleeSpellCast(true, false, true))
        return false;

    // Not while something is hitting the bot: stepping away would drag the
    // fight off the tank, and a creature in melee contact is reachable anyway.
    bool beingHit = false;
    for (Unit* attacker : bot->getAttackers())
    {
        if (attacker && attacker->IsAlive() && attacker->IsWithinMeleeRange(bot))
        {
            beingHit = true;
            break;
        }
    }
    if (beingHit)
        return false;

    uint32 const nowMs = WorldTimer::getMSTime();
    if (!ledgeStepDown.Due(nowMs, bot->GetPositionX(), bot->GetPositionY(), tbhost::GuidKey(target->GetGUID())))
        return false;

    LedgePoint from;
    from.x = bot->GetPositionX();
    from.y = bot->GetPositionY();
    from.z = bot->GetPositionZ();
    LedgePoint goal;
    goal.x = target->GetPositionX();
    goal.y = target->GetPositionY();
    goal.z = target->GetPositionZ();

    PathGenerator path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.CalculatePath(goal.x, goal.y, goal.z, false);
    bool const incomplete = (static_cast<uint32>(path.GetPathType()) & PATHFIND_INCOMPLETE) != 0;
    float partialEndDistance = 0.0f;
    Movement::PointsArray const& points = path.GetPath();
    if (!points.empty())
    {
        // Horizontal only: the partial end sits on the navmesh, which can be a
        // yard above or below the bot's feet on stairs or slopes, and that Z
        // gap alone must not read as headway (or its absence).
        float const dx = points.back().x - from.x;
        float const dy = points.back().y - from.y;
        partialEndDistance = std::sqrt(dx * dx + dy * dy);
    }

    bool const stuck = UseLedgeStepDown(true, incomplete, partialEndDistance, beingHit);
    if (!stuck)
    {
        ledgeStepDown.Probed(nowMs, LedgeProbeResult::NotStuck);
        return false;
    }

    auto const groundAt = [map](float x, float y, float z, float& outZ)
    {
        if (!MaNGOS::IsValidMapCoord(x, y, z))
            return false;
        float const height = MapHeight(map, x, y, z + 0.5f, true, kLedgeStepMaxDrop + 2.0f);
        if (height <= INVALID_HEIGHT)
            return false;
        outZ = height;
        return true;
    };
    // No lava or slime under the landing point (GetHeight returns the bed
    // under a liquid, which can sit inside the height band) and no AoE hazard.
    auto const landingSafe = [this, map](LedgePoint const& point)
    {
        LiquidData liquid{};
        // Half a yard above the bed: a ray from exactly on it can miss its own floor (t > 0, WorldModel.cpp:75; cf. GridMap.cpp:1212).
        if (TerrainLiquidStatus(map->GetTerrain(), point.x, point.y, point.z + 0.5f, &liquid) != LIQUID_MAP_NO_WATER &&
            (ClassicLiquidFlags(liquid.type_flags) & (0x01 | 0x04)))
            return false;
        return !IsHazardNearPosition(WorldPosition(bot->GetMapId(), point.x, point.y, point.z));
    };
    // Each leg is checked low (half a yard up, so a railing or a low wall
    // blocks it) and at eye height (so a wall or an overhang does).
    float const eyeHeight = bot->GetCollisionHeight();
    auto const clearLine = [map, eyeHeight](LedgePoint const& a, LedgePoint const& b)
    {
        return MapLineOfSight(map, a.x, a.y, a.z + 0.5f, b.x, b.y, b.z + 0.5f, true) &&
            MapLineOfSight(map, a.x, a.y, a.z + eyeHeight, b.x, b.y, b.z + eyeHeight, true);
    };
    auto const pathFromLanding = [this, &goal](LedgePoint const& point)
    {
        PathGenerator probe(bot);
        WorldPosition::ExcludeSteepSlopes(probe);
        probe.CalculatePath(point.x, point.y, point.z, goal.x, goal.y, goal.z, false);
        LedgePathProbe result;
        result.normal = static_cast<uint32>(probe.GetPathType()) == PATHFIND_NORMAL;
        Movement::PointsArray const& steps = probe.GetPath();
        if (!steps.empty())
        {
            result.hasStart = true;
            result.start.x = steps.front().x;
            result.start.y = steps.front().y;
            result.start.z = steps.front().z;
        }
        return result;
    };

    LedgeStepDownChoice const choice = SelectLedgeStepDownPoint(from, goal, groundAt, landingSafe, clearLine, pathFromLanding);
    if (!choice.valid)
    {
        ledgeStepDown.Probed(nowMs, LedgeProbeResult::NoFloor);
        ai->TellDebug(GetMaster(), "Stuck on a ledge above " + std::string(target->GetName()) + " - no floor to step down to", "debug move");
        return false;
    }
    // dmn-r9c: a healer's support walk under the pull window's hold does not step down into an idle pack's aggro range; the raw
    // spline's own legs are the route, so they are checked before the launch. A refused step only stamps the probe clock.
    {
        std::vector<WorldPosition> route;
        route.emplace_back(bot->GetMapId(), from.x, from.y, from.z);
        route.emplace_back(bot->GetMapId(), choice.edge.x, choice.edge.y, choice.edge.z);
        route.emplace_back(bot->GetMapId(), choice.point.x, choice.point.y, choice.point.z);
        if (ai::StandLeashRouteVetoed(ai, bot, leashSource, route, leashOrderedTarget))
        {
            ledgeStepDown.Probed(nowMs, LedgeProbeResult::NotStuck);
            ai->TellDebug(GetMaster(), "Staying on the ledge above " + std::string(target->GetName()) +
                " - the step down crosses an idle pack", "debug move");
            return false;
        }
    }
    ledgeStepDown.Probed(nowMs, LedgeProbeResult::Stepped);

    bot->SetEmoteState(EMOTE_ONESHOT_NONE);
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
        bot->SetStandState(UNIT_STAND_STATE_STAND);

    // A raw two-leg spline, no navmesh (it has no link off the island, so a
    // path-finding move would stop at the edge again): flat out over the edge
    // at the bot's own height, then down to the floor. A straight line from
    // foot to foot would cut through the platform itself. path[0] is the
    // current position, as the core's spline expects. Both legs must have
    // length: Launch overwrites legs[0] with the live position, so a bot that
    // drifted onto the edge (or an edge sampled at the feet) would launch a
    // zero-length spline and freeze in MoveIdle.
    float const ex = choice.edge.x - from.x;
    float const ey = choice.edge.y - from.y;
    float const lx = choice.point.x - choice.edge.x;
    float const ly = choice.point.y - choice.edge.y;
    float const lz = choice.point.z - choice.edge.z;
    if (ex * ex + ey * ey < 0.01f || lx * lx + ly * ly + lz * lz < 0.01f)
        return false;
    std::vector<G3D::Vector3> legs;
    legs.push_back(G3D::Vector3(from.x, from.y, from.z));
    legs.push_back(G3D::Vector3(choice.edge.x, choice.edge.y, choice.edge.z));
    legs.push_back(G3D::Vector3(choice.point.x, choice.point.y, choice.point.z));

    MotionMaster& mm = *bot->GetMotionMaster();
    mm.Clear();
    mm.Clear(MOTION_SLOT_DEFAULT);
    mm.MoveIdle(); // A raw spline does not restore the default movement generator.
    Movement::MoveSplineInit init(bot);
    init.MovebyPath(legs);
    init.SetWalk(false);
    init.Launch();
    // Codex r14: the step's spline is a guarded route like any other: recorded, the supervision reads it again against the live idle packs
    // (a patrol that walks into a leg after the launch check).
    if (ai::StandPullPlayerOrdered(ai, leashOrderedTarget))
        ai::StandLeashRouteForget(bot);
    else if (ai::StandLeashRouteGuardOn(ai, bot, leashSource))
        ai::StandLeashRouteRemember(bot, leashSource);

    WaitForReach(std::sqrt(ex * ex + ey * ey) + std::sqrt(lx * lx + ly * ly + lz * lz));

    ai->TellDebug(GetMaster(), "Stepping down off a ledge towards " + std::string(target->GetName()), "debug move");
    sPlayerbotAIConfig.logEvent(ai, "LedgeStepDown", target->GetName(),
        "drop=" + std::to_string((int)(from.z - choice.point.z)) + "|map=" + std::to_string(bot->GetMapId()));
    return true;
}

bool MovementAction::GeneratePathAvoidingHazards(std::vector<WorldPosition>& movePath)
{
    std::list<HazardPosition> hazards = AI_VALUE(std::list<HazardPosition>, "hazards");
    if (hazards.empty())
        return false;

    std::vector<WorldPosition> collidingHazards;
    // The rewrite below moves points sideways off the navmesh route; the
    // post-pass validates each moved leg and restores this snapshot when one
    // has no real path (the callers then keep the original route).
    std::vector<WorldPosition> const originalPath = movePath;
    std::vector<WorldPosition> movedPoints;
    bool pathModified = false;

    // Start the iteration on the second point (the first and last points can't be modified)
    bool firstPoint = true;
    uint8 pointsInserted = 0;
    const uint8 maxPointsInserted = 20;
    WorldPosition previousPosition = movePath.front();
    for (uint32 i = 1; i < movePath.size() - 1; i++)
    {
        bool pointInserted = false;
        WorldPosition pathPoint = movePath[i];
        for (auto& [hazardPosition, hazardRange] : hazards)
        {
            const float hazardRangeOffset = hazardRange * 1.5f;

            // Check if the path point is inside a hazard
            {
                const float distanceToHazard = pathPoint.distance(hazardPosition);
                if (distanceToHazard <= hazardRange)
                {
                    collidingHazards.push_back(hazardPosition);

                    // Move the point out of the hazard range in perpendicular from previous point
                    // Generate point translated to the left
                    WorldPosition possiblePathPoint = CalculatePerpendicularPoint(previousPosition, hazardPosition, hazardRangeOffset, true);

                    // Check if point is valid
                    WorldPosition possiblePathPosition(bot->GetMapId(), possiblePathPoint.getX(), possiblePathPoint.getY(), possiblePathPoint.getZ());
                    if (IsValidPosition(possiblePathPosition, previousPosition))
                    {
                        pathModified = true;
                        pathPoint = possiblePathPoint;
                        movedPoints.push_back(possiblePathPoint);
                    }
                    else
                    {
                        // Generate point translated to the right
                        possiblePathPoint = CalculatePerpendicularPoint(previousPosition, hazardPosition, hazardRangeOffset, false);

                        // Check if point is valid
                        WorldPosition possiblePathPosition(bot->GetMapId(), possiblePathPoint.getX(), possiblePathPoint.getY(), possiblePathPoint.getZ());
                        if (IsValidPosition(possiblePathPosition, previousPosition))
                        {
                            pathModified = true;
                            pathPoint = possiblePathPoint;
                            movedPoints.push_back(possiblePathPoint);
                        }
                    }
                }
            }

            // Check if the line between the previous point and the current point goes through a hazard
            // Don't check for the line between the first point and second
            if (!firstPoint && (pointsInserted < maxPointsInserted))
            {
                WorldPosition directionFromPreviousPoint = (pathPoint - previousPosition);
                const float distanceToPreviousPoint = std::max(directionFromPreviousPoint.size(), 0.0001f);
                directionFromPreviousPoint = directionFromPreviousPoint / distanceToPreviousPoint;
                WorldPosition inBetweenPathPoint = previousPosition + (directionFromPreviousPoint * distanceToPreviousPoint * 0.5f);

                // Check if the point between path points is inside a hazard
                WorldPosition directionFromHazard = (inBetweenPathPoint - hazardPosition);
                const float distanceToHazard = std::max(directionFromHazard.size(), 0.0001f);
                if (distanceToHazard <= hazardRange)
                {
                    collidingHazards.push_back(hazardPosition);

                    // If so generate a new path point to go around it
                    inBetweenPathPoint = hazardPosition + ((directionFromHazard / distanceToHazard) * hazardRangeOffset);

                    // Check if the point is valid
                    WorldPosition inBetweenPathPosition(bot->GetMapId(), inBetweenPathPoint.getX(), inBetweenPathPoint.getY(), inBetweenPathPoint.getZ());
                    if (IsValidPosition(inBetweenPathPosition, previousPosition))
                    {
                        // Insert the new point to the path (before current point)
                        pathModified = true;
                        pointInserted = true;
                        movePath.insert(movePath.begin() + i, inBetweenPathPoint);
                        movedPoints.push_back(inBetweenPathPoint);
                        pointsInserted++;
                        continue;
                    }
                }
            }
        }

        if (pointInserted)
        {
            // Go back one step to validate the inserted point and move to next loop
            i--;
        }
        else
        {
            firstPoint = false;
            movePath[i] = pathPoint;
            previousPosition.x = pathPoint.getX();
            previousPosition.y = pathPoint.getY();
            previousPosition.z = pathPoint.getZ();
        }
    }

    // A moved point must lie on the navmesh and the leg into it must be a
    // real path: IsValidPosition above only proved the bot reaches it and
    // sees it from the leg start. Ask the navmesh for each moved leg; when
    // one has no path, drop the whole rewrite and keep the original route.
    if (pathModified && !movedPoints.empty() && !movePath.empty())
    {
        for (WorldPosition const& moved : movedPoints)
        {
            bool legOk = false;
            for (uint32 i = 1; i < movePath.size(); ++i)
            {
                if (!(movePath[i] == moved))
                    continue;
                std::vector<WorldPosition> leg = movePath[i - 1].GetPathTo(moved, bot);
                if (!leg.empty())
                {
                    WorldPosition const& legEnd = leg.back();
                    float const dx = legEnd.getX() - moved.getX();
                    float const dy = legEnd.getY() - moved.getY();
                    if (ai::HazardLegReaches(legEnd.GetMapId() == moved.GetMapId(),
                            dx * dx + dy * dy, legEnd.getZ() - moved.getZ()))
                    {
                        legOk = true;
                        break;
                    }
                }
            }
            if (!legOk)
            {
                movePath = originalPath;
                return false;
            }
        }
    }

    if (pathModified && !movePath.empty())
    {
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_COMBAT))
        {
            for (auto& pathPoint : movePath)
            {
                bot->SummonCreature(1, pathPoint.getX(), pathPoint.getY(), pathPoint.getZ(), 0.0f, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(5000));
            }

            for (auto& hazards : collidingHazards)
            {
                bot->SummonCreature(15631, hazards.getX(), hazards.getY(), hazards.getZ(), 0.0f, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(5000));
            }
        }

        return true;
    }

    return false;
}

bool FleeAction::Execute(Event& event)
{
    return Flee(AI_VALUE(Unit*, "current target"));
}

bool FleeAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    if (ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT))
        return false;
    // AiPlayerbot.BossStandWholeRaid: a bot on its seat does not flee, the seat is the escape (the stand action keeps
    // it there, and the reach, the dodge and the tank post's seated read already treat it as seated). The lookup runs
    // only with the key on.
    return !(sPlayerbotAIConfig.bossStandWholeRaid && FleeYieldsToStand(true, FindBossStand(ai, bot).valid));
}

bool FleeFromAreaAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    // The step-out (avoid aoe) owns a hostile ground cloud over the bot: a
    // plain flee runs in one straight line and ignores the landing filter, so
    // it can carry the bot into the next cloud. Creature-cast clouds only, the
    // same sensor the step-out uses.
    std::vector<AoeHazardCircle> clouds;
    CollectDamagingDynObjHazards(ai, bot, clouds, true);
    for (AoeHazardCircle const& cloud : clouds)
    {
        if (InsideAoeHazard(cloud, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            return false;
    }
    // A tank that holds its boss does not run off it: fleeing drops the
    // threat and drags the fight onto the casters. The step-out (avoid aoe)
    // is the tank's way out of a ground effect. Only this fallback row skips a
    // tank; the shared "flee" action (panic, outnumbered, critical health,
    // range control) keeps its own rules.
    Unit* target = AI_VALUE(Unit*, "current target");
    return !(PlayerbotAI::IsTank(bot) && target && target->GetVictim() == bot);
}

bool AvoidAoeAction::isUseful()
{
    // Stepping out of a ground hazard beats `stay` (TrapHoldMultiplier holds
    // the return walk while the stay spot remains covered).
    float radius = 0.0f;
    WorldPosition center;
    keepoutSource = ObjectGuid();
    keepoutRow = nullptr;
    hazardIsMine = false;
    // Cheap sensor first (dynobj scan the value already caches); the GO
    // and trigger scans run only when no aura already marks the bot.
    if (AvoidAuraWithDynamicObj(radius, center))
        return true;
    if (AvoidDamagingTrap(radius, center))
        return true;
    if (!AvoidTriggerNpc(radius, center))
        return false;
    // A keep-out step-out that just found no landing spot backs off briefly.
    if (!keepoutSource.IsEmpty() && WorldTimer::getMSTime() < keepoutNoLandingUntilMs)
        return false;
    return true;
}

bool AvoidAoeAction::Execute(Event& event)
{
    (void)event;
    LeashSourceScope const leashScope(*this, ai::StandLeashSource::Hazard); // a hazard step wins over the stand (the keep-out ring's rule)
    float radius = 0.0f;
    WorldPosition center;
    keepoutSource = ObjectGuid();
    keepoutRow = nullptr;
    hazardIsMine = false;
    if (!AvoidAuraWithDynamicObj(radius, center) &&
        !AvoidDamagingTrap(radius, center) &&
        !AvoidTriggerNpc(radius, center))
        return false;
    // A pet left on the boss keeps biting inside the spin: pull it out with
    // the bot when it stands inside the hazard. Packet only, no stance
    // change (the CC-discipline passive gate in CanPetAttack is untouched).
    RecallPetFromHazard(radius, center);
    AoeStepOutcome outcome = AoeStepOutcome::None;
    bool const moved = StrafeToSafety(center, radius, &outcome);
    if (!moved && !keepoutSource.IsEmpty() && keepoutRow)
        keepoutNoLandingUntilMs = CreatureAuraNoLandingUntilMs(*keepoutRow, WorldTimer::getMSTime());
    if (hazardIsMine)
        LogMineStep(outcome, moved);
    return moved;
}

void AvoidAoeAction::RecallPetFromHazard(float radius, const WorldPosition& center)
{
    Pet* pet = bot->GetPet();
    if (!pet || !pet->IsInWorld() || !sServerFacade.IsAlive(pet))
        return;
    // Only when the pet itself stands inside the hazard: no packet spam
    // when it already waits outside with the bot.
    WorldPosition petPos(pet);
    if (petPos.distance(center) > radius)
        return;
    // COMMAND_FOLLOW, the same packet ChooseTargetActions sends when the
    // fight ends: the pet breaks off and trails the stepping-out bot.
    // No stance change, so an explicitly passive pet stays passive and the
    // autonomous stance pin re-sends the attack once the bot re-engages.
    ObjectGuid const& petGuid = pet->GetGUID();
    ObjectGuid const targetGuid;
    uint8 const flag = ACT_COMMAND;
    uint32 const spellId = COMMAND_FOLLOW;
    uint32 const command = (uint32(flag) << 24) | spellId;
    WorldPackets::Pet::PetAction packet{ WorldPacket(CMSG_PET_ACTION) };
    packet.PetGUID = petGuid;
    packet.Action = command;
    packet.TargetGUID = targetGuid;
    bot->GetSession()->HandlePetAction(packet);
}

void AvoidAoeAction::LogMineStep(AoeStepOutcome outcome, bool moved)
{
    // One line per mine per 2 s: the reaction pick runs the action again every
    // tick, and a step-out spans several ticks.
    std::uint32_t const nowMs = WorldTimer::getMSTime();
    if (hazardMine == mineStepLogMine && WorldTimer::getMSTimeDiff(mineStepLogMs, nowMs) < 2000)
        return;
    mineStepLogMine = hazardMine;
    mineStepLogMs = nowMs;
    char const* const result = !moved ? "no-landing"
        : outcome == AoeStepOutcome::LastResort ? "last-resort" : "moved";
    sLog.outBasic("[BOT] mine-step %s tank=%d combat=%d mine=%u armed=%d left=%d lead=%u dist=%.1f ring=%.1f result=%s",
        bot->GetName().c_str(), PlayerbotAI::IsTank(bot) ? 1 : 0, bot->IsInCombat() ? 1 : 0,
        uint32(hazardMine.GetCounter()), hazardMineArmed ? 1 : 0, int(hazardMineLeftMs), hazardMineLeadMs,
        hazardMineDist, hazardMineRingYd, result);
}

void AvoidAoeAction::LogMineHold(ObjectGuid const& mine, float dist, float ringYd)
{
    if (!mineHoldLogged.insert(mine).second)
        return;
    sLog.outBasic("[BOT] mine-hold %s mine=%u dist=%.1f ring=%.1f",
        bot->GetName().c_str(), uint32(mine.GetCounter()), dist, ringYd);
}

bool AvoidAoeAction::AvoidAuraWithDynamicObj(float& outRadius, WorldPosition& outCenter)
{
    // Proactive: a hostile ground cloud (Poison Cloud, Blizzard, Rain of Fire,
    // Consecration) whose circle covers the bot starts the step as soon as the
    // cloud appears, before its first 1 s tick lands. The old "has area debuff"
    // gate only saw the cloud after the aura was already on the bot.
    // Creature-cast clouds only: a player's (or a pet's) ground effect is left
    // to the normal engines, so the open world and PvP stay unchanged.
    std::vector<AoeHazardCircle> clouds;
    CollectDamagingDynObjHazards(ai, bot, clouds, true);
    for (AoeHazardCircle const& circle : clouds)
    {
        if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            continue;
        outRadius = circle.radius;
        outCenter = WorldPosition(bot->GetMapId(), circle.x, circle.y, circle.z);
        return true;
    }
    return false;
}

bool AvoidAoeAction::AvoidDamagingTrap(float& outRadius, WorldPosition& outCenter)
{
    std::list<ObjectGuid> const& traps = AI_VALUE(std::list<ObjectGuid>, "nearest damaging traps");
    for (ObjectGuid const& guid : traps)
    {
        GameObject* go = ai->GetGameObject(guid);
        if (!go || !go->IsInWorld())
            continue;
        GameObjectTemplate const* goInfo = go->GetGOInfo();
        if (!goInfo || goInfo->type != GAMEOBJECT_TYPE_TRAP)
            continue;
        // The trap spell's own circle when it is an AoE at the source, the
        // GO's activation radius (1.12 traps carry no diameter) otherwise.
        float radius = DamagingTrapHazardRadius(go);
        if (!IsAvoidableAoeRadius(radius))
            continue;
        AoeHazardCircle const circle{go->GetPositionX(), go->GetPositionY(), go->GetPositionZ(), radius};
        if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            continue;
        outRadius = radius;
        outCenter = WorldPosition(go->GetMapId(), go->GetPositionX(), go->GetPositionY(), go->GetPositionZ());
        return true;
    }
    return false;
}

bool AvoidAoeAction::AvoidTriggerNpc(float& outRadius, WorldPosition& outCenter)
{
    std::list<ObjectGuid> const& triggers = AI_VALUE(std::list<ObjectGuid>, "possible triggers");
    ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
    // A hold is logged once per mine: forget a mine that left the trigger
    // list, and the whole set when the fight ends.
    if (!mineHoldLogged.empty())
    {
        if (!bot->IsInCombat())
            mineHoldLogged.clear();
        else
            for (std::set<ObjectGuid>::iterator it = mineHoldLogged.begin(); it != mineHoldLogged.end();)
            {
                bool present = false;
                for (ObjectGuid const& known : triggers)
                    if (known == *it)
                    {
                        present = true;
                        break;
                    }
                if (present)
                    ++it;
                else
                    it = mineHoldLogged.erase(it);
            }
    }
    for (ObjectGuid const& guid : triggers)
    {
        Unit* unit = ai->GetUnit(guid);
        if (!unit || !unit->IsInWorld() || !sServerFacade.IsAlive(unit))
            continue;
        // Listed permanent-aura creature (AiPlayerbot.AvoidCreatureAuras):
        // keep out to the row's keep-out radius, wider than the pulse, for
        // every role. The creature the player ordered this bot to attack is
        // left alone (the order wins).
        if (CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit))
        {
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            // A tank in combat may stand in the ring to hold its mobs.
            if (CreatureAuraCombatExempt(*row, PlayerbotAI::IsTank(bot), bot->IsInCombat()))
                continue;
            // Centre to centre, the same measure as the movement hazard.
            if (!InsideCreatureAuraKeepout(*row, WorldPosition(bot).distance(WorldPosition(unit))))
                continue;
            // A stand pull's leash owns this ring for a member in the fight: its own step-out stays within the stand's bound and clear
            // of idle packs (and holds the member when no such point exists). The scan passes the ring over and keeps looking, so a
            // ground cloud, a trap, a mine or a spin further down the list still moves the member whatever the order. The cheap
            // flags come first: the leash read only matters for a member in the fight that is not the tank.
            if (bot->IsInCombat() && !PlayerbotAI::IsTank(bot, true) && ai::StandLeashHoldsMember(ai, bot))
                continue;
            keepoutSource = guid;
            keepoutRow = row;
            outRadius = row->keepoutRadius;
            outCenter = WorldPosition(unit->GetMapId(), unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ());
            return true;
        }
        // A listed proximity mine (Gnomeregan's Dark Iron Land Mine, #1080):
        // every role but a tank with more than the lead time of arming left
        // steps out of its ring (the mine blows on the first player in range
        // once armed, so the step has to be under way before then). The ring is
        // the mine's trigger range plus both combat reaches plus a margin,
        // centre to centre in 3D.
        if (ProximityMine const* mine = unit->IsCreature() ? FindProximityMine(unit->GetMapId(), unit->GetEntry()) : nullptr)
        {
            // The arming aura's remaining duration is the only clock the mine
            // has: the tank has to start leaving before the aura ends, not
            // after, or the core can fire the mine on it first.
            bool armed = true;
            std::int32_t armingLeftMs = 0;
            if (mine->armingAura)
                if (Aura* const arming = unit->GetAura(mine->armingAura))
                {
                    armed = false;
                    armingLeftMs = arming->GetDuration();
                }
            AoeHazardCircle const circle = ProximityMineCircle(*mine, unit->GetPositionX(), unit->GetPositionY(),
                unit->GetPositionZ(), unit->GetCombatReach(), bot->GetCombatReach());
            bool const inside = InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
            std::uint32_t const leadMs = ProximityMineLeadTimeMs(circle.radius, bot->GetSpeed(MOVE_RUN));
            if (!ProximityMineAvoidedBy(sPlayerbotAIConfig.avoidCreatureAuras, true, sServerFacade.IsHostileTo(unit, bot),
                    PlayerbotAI::IsTank(bot), bot->IsInCombat(), armed, armingLeftMs, leadMs))
            {
                // A tank in combat standing in an arming mine's ring holds it
                // until the lead time: log the decision that lets it fire.
                if (inside && PlayerbotAI::IsTank(bot) && bot->IsInCombat())
                    LogMineHold(guid, bot->GetExactDist(unit), circle.radius);
                continue;
            }
            if (!inside)
                continue;
            outRadius = circle.radius;
            outCenter = WorldPosition(unit->GetMapId(), unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ());
            hazardIsMine = true;
            hazardMine = guid;
            hazardMineArmed = armed;
            hazardMineLeftMs = armingLeftMs;
            hazardMineLeadMs = leadMs;
            hazardMineDist = bot->GetExactDist(unit);
            hazardMineRingYd = circle.radius;
            return true;
        }
        // Selectable spinning bosses (Herod 8989) count; a selectable mob
        // with a permanent burning aura (Fire Shield II 184) does not — its
        // school-damage pulse keeps the invisible-emitter-only rule, or
        // melee would step out forever and never fight it.
        bool const selectable = !unit->HasUnitFlag(UNIT_FLAG_UNINTERACTIBLE);
        bool hazardFound = false;
        for (AuraEffect const* effect : unit->GetAuraEffectsByType(SPELL_AURA_PERIODIC_TRIGGER_SPELL))
        {
            if (hazardFound)
                break;
            if (!effect || effect->GetEffIndex() >= MAX_EFFECT_INDEX)
                continue;
            SpellInfo const* spellProto = effect->GetSpellInfo();
            if (!spellProto || effect->GetEffIndex() >= spellProto->GetEffects().size())
                continue;
            SpellInfo const* triggerProto = sSpellMgr->GetSpellInfo(
                spellProto->GetEffects()[effect->GetEffIndex()].TriggerSpell, DIFFICULTY_NONE);
            if (!triggerProto)
                continue;
            auto const& triggerEffects = triggerProto->GetEffects();
            size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, triggerEffects.size());
            for (size_t i = 0; i < effectCount; ++i)
            {
                SpellEffectInfo const& triggerEff = triggerEffects[i];
                // School damage lists invisible emitters only; self-centred
                // weapon-damage spins (Herod's Whirlwind 8989 -> 15578) list
                // anyone. The radius gate and the range test below are
                // unchanged.
                // A periodic tick that lays a ground cloud (effect 27) at an
                // invisible emitter's feet marks the cloud's circle too.
                if (!TriggerSpellMarksSpinHazard((int)triggerEff.Effect,
                    (int)triggerEff.TargetA.GetTarget(), (int)triggerEff.TargetB.GetTarget(), selectable) &&
                    !TriggerSpellMarksGroundHazard((int)triggerEff.Effect,
                    triggerProto->IsPositiveEffect(uint8(i)), selectable))
                    continue;
                SpellRadiusEntry const* radiusEntry = triggerEff.TargetARadiusEntry;
                float radius = radiusEntry ? radiusEntry->Radius : 0.0f;
                if (!IsAvoidableAoeRadius(radius))
                    continue;
                AoeHazardCircle const circle{unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ(), radius};
                if (!InsideAoeHazard(circle, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
                    continue;
                outRadius = radius;
                outCenter = WorldPosition(unit->GetMapId(), unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ());
                hazardFound = true;
                break;
            }
        }
        if (hazardFound)
            return true;
    }
    return false;
}

bool AvoidAoeAction::StrafeToSafety(const WorldPosition& hazardCenter, float radius, AoeStepOutcome* outcome)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    // Ordered offsets (policy): strafes off the target first, straight
    // lines after; straight landings must stay in the combat band.
    float offsets[5] = {};
    int count = 0;
    bool const melee = ai->IsMelee(bot);
    bool tanking = false;
    if (target && target->GetVictim() == bot &&
        !target->HasAuraType(SPELL_AURA_MOD_ROOT) && !target->HasAuraType(SPELL_AURA_MOD_STUN))
        tanking = true;
    // A tank whose own target stands inside the circle must drag the boss out,
    // not only itself: a plain escape step drops the boss at melee reach, i.e.
    // still inside the old cloud with the melee around it. The drag step clears
    // the circle plus both reaches.
    AoeHazardCircle const hazardCircle{hazardCenter.getX(), hazardCenter.getY(), hazardCenter.getZ(), radius};
    // Only when the drag step can reach past the landing test's need: a cloud
    // wider than the drag cap would refuse every drag landing, so the tank
    // falls back to the bot-only escape instead of the cap step.
    bool const dragTargetOut = tanking && target &&
        TankDragFitsCap(radius, target->GetCombatReach(), bot->GetCombatReach()) &&
        InsideAoeHazard(hazardCircle, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ());
    float const step = dragTargetOut
        ? TankDragStep(radius, target->GetCombatReach(), bot->GetCombatReach())
        : AoeEscapeStep(radius, sPlayerbotAIConfig.fleeDistance);
    if (!target)
    {
        // Donor shape: with no target a single away-from-hazard candidate.
        // The full anchored list would step into the zone (the ranged PI
        // slot heads away+PI = toward the center, and open-ground LOS/path
        // lets it through with no band check to reject it).
        offsets[0] = 0.0f;
        count = 1;
    }
    else if (melee)
        count = MeleeAoeCandidates(tanking, offsets);
    else
        count = RangedAoeCandidates(offsets);
    float const angleFromHazard = hazardCenter.GetAngleTo(WorldPosition(bot));
    // No target (opened on the bot, target died mid-tick): the single
    // candidate above heads straight away from the hazard — never toward it.
    float const angleToTarget = target ? bot->GetAbsoluteAngle(target) : angleFromHazard;
    const WorldPosition botPos(bot);
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
    uint32 const nowMs = WorldTimer::getMSTime();
    lastMove.fleeFailures.Observe(target ? tbhost::GuidKey(target->GetGUID()) : 0,
        bot->GetMapId(), target ? sServerFacade.GetDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
    // Unpulled-hostile guard (mirrors the FindStep aggro sense used by the
    // bomb/spread step-outs: FindStep itself lives in DungeonActions.cpp):
    // one cached "possible targets" read, no scan per candidate.
    std::list<ObjectGuid> const& possibleTargets = AI_VALUE(std::list<ObjectGuid>, "possible targets");
    // Creature aura keep-out: listed creatures other than the one stepped
    // away from (sludges stand in groups; in the Maraudon live test four
    // pulled at once). A landing clears their keep-out, or on the second
    // pass at least their pulse, so a step-out never lands in another one.
    struct OtherKeepout { WorldPosition centre; CreatureAuraKeepout const* row; };
    std::vector<OtherKeepout> otherKeepouts;
    if (sPlayerbotAIConfig.avoidCreatureAuras)
    {
        ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
        for (ObjectGuid const& guid : AI_VALUE(std::list<ObjectGuid>, "possible triggers"))
        {
            if (guid == keepoutSource)
                continue;
            Unit* unit = ai->GetUnit(guid);
            CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(unit);
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            otherKeepouts.push_back({ WorldPosition(unit), row });
        }
    }
    // Damaging circles: every trap the value lists (the one being left
    // included, so a strafe never stays inside it) and every hostile ground
    // cloud. A landing in any of them is the next fire; a friendly caster's or
    // a positive dynamic object is not a hazard.
    std::vector<AoeHazardCircle> damagingHazards;
    CollectDamagingTrapHazards(ai, bot, damagingHazards);
    std::vector<AoeHazardCircle> dynObjHazards;
    CollectDamagingDynObjHazards(ai, bot, dynObjHazards);
    damagingHazards.insert(damagingHazards.end(), dynObjHazards.begin(), dynObjHazards.end());
    // Every live proximity mine round the bot (#1080): a landing inside a mine's ring is no safer than the one being left (the
    // Agents drop one every 20-24 s, three or four stand round the tank). A scan of its own: the cached 15 yd trigger list
    // does not reach the widest landing (20 yd) plus a ring (Codex review of #1083).
    if (sPlayerbotAIConfig.avoidCreatureAuras)
    {
        for (ProximityMine const& mine : kProximityMines)
        {
            if (mine.mapId != bot->GetMapId())
                continue;
            std::list<Creature*> found;
            bot->GetCreatureListWithEntryInGrid(found, mine.entry, ProximityMineScanYd(mine, kWidestAoeStepYd));
            for (Creature* const unit : found)
                if (unit && unit->IsInWorld() && sServerFacade.IsAlive(unit) && sServerFacade.IsHostileTo(unit, bot))
                    damagingHazards.push_back(ProximityMineCircle(mine, unit->GetPositionX(), unit->GetPositionY(),
                        unit->GetPositionZ(), unit->GetCombatReach(), bot->GetCombatReach()));
        }
    }
    // Candidate point for a heading: `stepYd` from the bot, on the same-level floor.
    auto candidateAt = [&](int i, float stepYd, WorldPosition& cand)
    {
        bool const hazardAnchored = (i == count - 1) && count > 3;
        float const heading = hazardAnchored ? angleFromHazard : angleToTarget + offsets[i];
        cand = botPos + WorldPosition(0, stepYd * cos(heading), stepYd * sin(heading), 0.0f);
        float candZ = 0.0f;
        if (!SameLevelFloorHeight(bot->GetMap(), cand.getX(), cand.getY(), botPos.getZ(), candZ))
            return false;
        cand.setZ(candZ);
        return true;
    };
    // The ring a mine's escape is scored against: its route must leave the ring
    // without coming back in, stay out of every other damaging circle (the exact
    // dispatch skips the hazard rewrite) and prefer the lead time's travel.
    ai::AoeHazardCircle const mineRing{ hazardCenter.getX(), hazardCenter.getY(), hazardCenter.getZ(), radius };
    // The route's clean exit distance: -1 when it is no exit, or when it walks
    // into another damaging circle (a second mine, a trap, a ground cloud).
    auto mineRouteExitYd = [&mineRing, &damagingHazards](std::vector<WorldPosition> const& route)
    {
        std::vector<ai::AoePoint> points;
        points.reserve(route.size());
        for (WorldPosition const& p : route)
            points.push_back(ai::AoePoint{ p.getX(), p.getY(), p.getZ() });
        float const exitYd = ai::MineEscapeRouteExitYd(mineRing, points);
        if (exitYd < 0.0f)
            return -1.0f;
        for (ai::AoeHazardCircle const& hazard : damagingHazards)
            if (ai::RouteEntersAoeHazard(hazard, points))
                return -1.0f;
        return exitYd;
    };
    // A clean exit over the lead's travel is no candidate while a faster one
    // exists, but the shortest of them is kept for the last resort.
    float bestMineExitYd = 0.0f;
    WorldPosition bestMineOut(bot->GetMapId(), 0.0f, 0.0f, 0.0f);
    std::vector<WorldPosition> bestMineRoute;
    auto rememberMineExit = [&](std::vector<WorldPosition> const& route, WorldPosition const& out, float exitYd)
    {
        if (bestMineRoute.empty() || exitYd < bestMineExitYd)
        {
            bestMineExitYd = exitYd;
            bestMineOut = out;
            bestMineRoute = route;
        }
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        // First pass keeps the failed-heading veto; the retries drop it. The
        // third pass steps past a fire wider than the flee-distance escape
        // step, which is what the veto and the circles refused before.
        bool const relaxed = (pass != 0);
        float const stepYd = pass == 2 ? kAoeFallbackStepYd : step;
        for (int i = 0; i < count; ++i)
        {
            // Last slot anchors away-from-hazard; the rest anchor the target.
            // Strict = the toward-target re-approach guard only (melee index
            // 2, ranged toward/away/hazard slots): strafes and tank-fallback
            // escapes never band-reject, so a tank can always leave a zone
            // wider than the cast band.
            bool strict = melee ? (i == 2)
                : (offsets[i] == 0.0f || offsets[i] > 3.14f || (i == count - 1 && count > 3));
            WorldPosition cand;
            if (!candidateAt(i, stepYd, cand))
                continue;
            if (target && strict)
            {
                // Reach-relative (donor shape: raw target reach, not the
                // melee-range helper with its +1.33/min-5.0 padding) — on
                // large mobs/bosses the reach is 10-20 yd, and raw center
                // distance would fail every melee landing.
                float landing = sqrtf((cand.getX() - target->GetPositionX()) * (cand.getX() - target->GetPositionX()) +
                    (cand.getY() - target->GetPositionY()) * (cand.getY() - target->GetPositionY()));
                float const distFromReach = std::max(0.0f, landing - target->GetCombatReach());
                if (melee)
                {
                    if (!MeleeAoeLandingInRange(distFromReach, sPlayerbotAIConfig.tooCloseDistance))
                        continue;
                }
                else if (!RangedAoeLandingInRange(distFromReach, sPlayerbotAIConfig.tooCloseDistance, sPlayerbotAIConfig.spellDistance))
                    continue;
            }
            if (!relaxed)
            {
                float checkHeading = botPos.GetAngleTo(cand);
                if (!lastMove.fleeFailures.IsHeadingFree(checkHeading, nowMs))
                    continue;
            }
            // The landing must leave the circle being stepped out of (the
            // same centre-to-centre test the sensor used), or the next tick
            // steps out again. A tank drag must take the boss's whole body
            // out too, not only the bot. Traps and dynobjs are also in
            // damagingHazards below; a spin hazard only lives here.
            if (dragTargetOut)
            {
                if (!TankLandingDragsTargetOut(cand.distance(hazardCenter), radius,
                        target->GetCombatReach(), bot->GetCombatReach()))
                    continue;
            }
            else if (cand.distance(hazardCenter) <= radius)
                continue;
            // A mine's escape never cuts across it or lingers inside: judged on
            // the route below, the path that will be walked.
            bool inOtherKeepout = false;
            for (OtherKeepout const& other : otherKeepouts)
            {
                if (cand.distance(other.centre) <= CreatureAuraLandingClearance(*other.row, relaxed))
                {
                    inOtherKeepout = true;
                    break;
                }
            }
            if (inOtherKeepout)
                continue;
            // Trap/dynobj circle: a landing inside one is no safer than the
            // hazard being left (Jeklik's bats drop one fire after another).
            if (LandingInsideHazard(damagingHazards, cand.getX(), cand.getY(), cand.getZ()))
                continue;
            WorldPosition out = cand;
            if (!bot->IsWithinLOS(out.getX(), out.getY(), out.getZ() + bot->GetCollisionHeight()))
                continue;
            std::vector<WorldPosition> route;
            float mineExitYd = -1.0f;
            if (hazardIsMine)
            {
                route = botPos.getPathTo(out, bot);
                if (!out.isPathTo(route))
                    continue;
                mineExitYd = mineRouteExitYd(route);
                if (mineExitYd < 0.0f)
                    continue;
            }
            else if (!botPos.canPathTo(out, bot))
                continue;
            bool nearUnpulled = false;
            for (ObjectGuid const& guid : possibleTargets)
            {
                Unit* unit = ai->GetUnit(guid);
                if (!unit || !sServerFacade.IsAlive(unit) || unit == bot)
                    continue;
                if (unit->GetVictim())
                    continue;
                // The idle keep-out creature being stepped away from is not an
                // unpulled hostile to avoid: every landing is within its aggro
                // range. Other unpulled hostiles still count.
                if (guid == keepoutSource)
                    continue;
                // A proximity mine (#1080) wakes nothing: it is the hazard, the ring test above already keeps the landing out of it.
                if (unit->IsCreature() && FindProximityMine(unit->GetMapId(), unit->GetEntry()))
                    continue;
                if (sServerFacade.IsDistanceLessThan(sServerFacade.GetDistance2d(unit, out.getX(), out.getY()),
                    sPlayerbotAIConfig.aggroDistance))
                {
                    nearUnpulled = true;
                    break;
                }
            }
            if (nearUnpulled)
                continue;
            // A clean exit over the lead's travel (a wall forces the long way
            // round): no step-out while one fits, but the shortest is kept.
            if (hazardIsMine && mineExitYd > mineRing.radius + 0.5f)
            {
                rememberMineExit(route, out, mineExitYd);
                continue;
            }
            // A mine's step-out walks exactly the route that was scored: the
            // dispatcher's own resolver could answer with a cached last route to
            // this landing, and its shortcut, clip and hazard rewrite can bend
            // or cut the route back into the ring.
            bool const moved = hazardIsMine
                ? MoveTo2(out, false, IsReaction(), false, true, nullptr, nullptr, &route)
                : MoveTo(bot->GetMapId(), out.getX(), out.getY(), out.getZ(), false, IsReaction(), false, true);
            if (!moved)
                continue;
            lastMove.fleeFailures.BeginAttempt(target ? tbhost::GuidKey(target->GetGUID()) : 0,
                bot->GetMapId(), botPos.GetAngleTo(out),
                target ? sServerFacade.GetDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
            if (outcome)
                *outcome = AoeStepOutcome::Moved;
            return true;
        }
    }
    // A lethal keep-out (Living Poison) with every landing refused: step
    // straight away from the creature rather than stand in the blast. Only
    // the module's own safe-point checks stay (line of sight and a path, then
    // MoveTo); the heading veto, the target band and the unpulled-hostile
    // guard are dropped, because they are what refused the landings and
    // staying put is worse.
    if (!keepoutSource.IsEmpty() && keepoutRow && !keepoutRow->tankExempt)
    {
        float px = 0.0f, py = 0.0f;
        CreatureAuraStepAwayPoint(hazardCenter.getX(), hazardCenter.getY(), botPos.getX(), botPos.getY(),
            keepoutRow->keepoutRadius, angleFromHazard, px, py);
        WorldPosition away(bot->GetMapId(), px, py, botPos.getZ(), 0.0f);
        float awayZ = 0.0f;
        if (SameLevelFloorHeight(bot->GetMap(), away.getX(), away.getY(), botPos.getZ(), awayZ))
        {
            away.setZ(awayZ);
            if (bot->IsWithinLOS(away.getX(), away.getY(), away.getZ() + bot->GetCollisionHeight()) &&
                botPos.canPathTo(away, bot) &&
                MoveTo(bot->GetMapId(), away.getX(), away.getY(), away.getZ(), false, IsReaction(), false, true))
            {
                if (outcome)
                    *outcome = AoeStepOutcome::Moved;
                return true;
            }
        }
    }
    // Every ordered landing stands in fire: widen the search before giving up.
    // Sixteen headings all round the bot at three step lengths, nearest first,
    // then the same pick as before with one rule changed - a landing must clear
    // every damaging circle, not only the one it leaves. No such point: stay
    // where the bot is and let the next tick's sensor try again; stepping into
    // the next fire is worse than standing in this one.
    {
        float headings[kAoeFallbackHeadings] = {};
        AoeFallbackHeadings(headings);
        std::vector<AoeLanding> landings;
        // One entry per landing: the route scored for it, empty for anything
        // but a mine (whose escape is dispatched exactly).
        std::vector<std::vector<WorldPosition>> landingRoutes;
        float const steps[3] = { step, kAoeFallbackStepYd, kAoeFallbackWideStepYd };
        for (float stepYd : steps)
        {
            for (int i = 0; i < kAoeFallbackHeadings; ++i)
            {
                WorldPosition cand = botPos +
                    WorldPosition(0, stepYd * cos(headings[i]), stepYd * sin(headings[i]), 0.0f);
                float candZ = 0.0f;
                if (!SameLevelFloorHeight(bot->GetMap(), cand.getX(), cand.getY(), botPos.getZ(), candZ))
                    continue;
                cand.setZ(candZ);
                if (!bot->IsWithinLOS(cand.getX(), cand.getY(), cand.getZ() + bot->GetCollisionHeight()))
                    continue;
                std::vector<WorldPosition> route;
                if (hazardIsMine)
                {
                    route = botPos.getPathTo(cand, bot);
                    if (!cand.isPathTo(route))
                        continue;
                    float const exitYd = mineRouteExitYd(route);
                    if (exitYd < 0.0f)
                        continue;
                    if (exitYd > mineRing.radius + 0.5f)
                    {
                        rememberMineExit(route, cand, exitYd);
                        continue;
                    }
                }
                else if (!botPos.canPathTo(cand, bot))
                    continue;
                landings.push_back(AoeLanding{ cand.getX(), cand.getY(), cand.getZ() });
                if (hazardIsMine)
                    landingRoutes.push_back(std::move(route));
            }
        }
        AoeHazardCircle const current{ hazardCenter.getX(), hazardCenter.getY(), hazardCenter.getZ(), radius };
        int const pick = ChooseClearAoeLanding(damagingHazards, current, landings.data(), (int)landings.size());
        if (pick >= 0)
        {
            AoeLanding const& out = landings[pick];
            bool const moved = hazardIsMine
                ? MoveTo2(WorldPosition(bot->GetMapId(), out.x, out.y, out.z), false, IsReaction(), false, true,
                    nullptr, nullptr, &landingRoutes[pick])
                : MoveTo(bot->GetMapId(), out.x, out.y, out.z, false, IsReaction(), false, true);
            if (moved)
            {
                lastMove.fleeFailures.BeginAttempt(target ? tbhost::GuidKey(target->GetGUID()) : 0,
                    bot->GetMapId(), botPos.GetAngleTo(WorldPosition(bot->GetMapId(), out.x, out.y, out.z)),
                    target ? sServerFacade.GetDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
                if (outcome)
                    *outcome = AoeStepOutcome::Moved;
                return true;
            }
        }
    }
    // No landing out of a mine fits the lead's travel (a wall forces the long
    // way round): the shortest clean exit still beats standing in a mine that
    // is already armed.
    if (!bestMineRoute.empty() &&
        MoveTo2(bestMineOut, false, IsReaction(), false, true, nullptr, nullptr, &bestMineRoute))
    {
        lastMove.fleeFailures.BeginAttempt(target ? tbhost::GuidKey(target->GetGUID()) : 0,
            bot->GetMapId(), botPos.GetAngleTo(bestMineOut),
            target ? sServerFacade.GetDistance2d(bot, target) : 0.0f, nowMs, bot->movespline->GetId());
        if (outcome)
            *outcome = AoeStepOutcome::LastResort;
        return true;
    }
    return false;
}

bool FleeWithPetAction::Execute(Event& event)
{
    Pet* pet = bot->GetPet();
    if (pet)
    {
        UnitAI* creatureAI = ((Creature*)pet)->AI();
        if (creatureAI)
        {
            pet->SetReactState(REACT_PASSIVE);
            pet->AttackStop();
        }
    }

    return Flee(AI_VALUE(Unit*, "current target"));
}

bool RunAwayAction::Execute(Event& event)
{
    return Flee(AI_VALUE(Unit*, "master target"));
}

bool RunAwayAction::isUseful()
{
    return MovementAction::isUseful() && !ai->HasStrategy("hold position", BotState::BOT_STATE_COMBAT);
}

bool MoveToLootAction::StuckOnApproach(ObjectGuid guid, float dist3d)
{
    return ai::LootApproachStuck(approachWatchdog, tbhost::GuidKey(guid), dist3d, time(0));
}

bool MoveToLootAction::Execute(Event& event)
{
    LootObject loot = AI_VALUE(LootObject, "loot target");
    if (!loot.IsLootPossible(bot))
    {
        sLog.outDebug("[BOT LOOT] %s: MoveToLoot abort guid=%llu (IsLootPossible=false)",
            (bot->GetName().c_str()), (unsigned long long)tbhost::GuidKey(loot.guid));
        if (ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
        {
            WorldObject* wo = loot.GetWorldObject(bot);

            if (!wo)
            {
                ai->TellPlayerNoFacing(GetMaster(), "Can not move to loot " + loot.guid.ToString() +  " because it no longer exists.");
            }
            else
            {
                ai->TellPlayerNoFacing(GetMaster(), "Can not move to loot " + ChatHelper::formatWorldobject(wo) + " because it is not possible to loot.");
            }
        }

        return false;
    }

    WorldObject *wo = loot.GetWorldObject(bot);
    if (!wo)
        return false;

    float const dist3d = bot->GetDistance(wo);
    float const absDz = std::fabs(wo->GetPositionZ() - bot->GetPositionZ());
    if (ai::LootTargetOutOfReach(dist3d, absDz, sPlayerbotAIConfig.lootDistance, loot.playerOrder))
    {
        sLog.outDebug("[BOT LOOT] %s: dropping out-of-reach loot guid=%llu (dist3d=%.1f dz=%.1f max=%.1f)",
            (bot->GetName().c_str()), (unsigned long long)tbhost::GuidKey(loot.guid), dist3d, absDz, sPlayerbotAIConfig.lootDistance);
        if (LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot"))
            lootStack->Remove(loot.guid);
        context->GetValue<LootObject>("loot target")->Set(LootObject());
        return false;
    }

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("debug loot", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Moving to loot " << ChatHelper::formatWorldobject(wo);
        ai->TellPlayerNoFacing(GetMaster(), out);
    }

    bool los = sServerFacade.IsWithinLOSInMap(bot, wo);
    float dist = sServerFacade.GetDistance2d(bot, wo);
    bool const sameFloorLos = los && absDz <= INTERACTION_DISTANCE;
    bool moved = sameFloorLos ? MoveNear(wo, sPlayerbotAIConfig.contactDistance) : MoveTo(WorldPosition(wo));

    // Bounded give-up: a corpse or object the bot cannot path to must not pin the loot
    // chain (and with it the next pull) indefinitely. Count failed approaches
    // per target -- a move that failed to launch and a move that launched without
    // closing 3D distance (see StuckOnApproach); once one is abandoned, drop it
    // and clear the target so "loot" selects the next corpse. The memory lives
    // in the loot stack and ages out, so a target that becomes reachable later
    // is retried.
    if (!moved || StuckOnApproach(loot.guid, dist3d))
    {
        LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
        if (lootStack)
        {
            lootStack->NoteApproachFailure(loot.guid);
            if (lootStack->IsAbandoned(loot.guid))
            {
                sLog.outDebug("[BOT LOOT] %s: giving up on unreachable guid=%llu after repeated failed approaches",
                    (bot->GetName().c_str()), (unsigned long long)tbhost::GuidKey(loot.guid));
                lootStack->Remove(loot.guid);
                context->GetValue<LootObject>("loot target")->Set(LootObject());
            }
        }
    }

    sLog.outDebug("[BOT LOOT] %s: MoveToLoot guid=%llu dist=%.1f dz=%.1f los=%d via=%s result=%d",
        (bot->GetName().c_str()), (unsigned long long)tbhost::GuidKey(loot.guid), dist, absDz, los ? 1 : 0, sameFloorLos ? "MoveNear" : "MoveTo", moved ? 1 : 0);
    return moved;
}

bool MoveOutOfEnemyContactAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    return MoveTo(target, sPlayerbotAIConfig.contactDistance, "step_out");
}

bool MoveOutOfEnemyContactAction::isUseful()
{
    return MovementAction::isUseful() && AI_VALUE2(bool, "inside target", "current target");
}

bool SetFacingTargetAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    if (bot->IsInFlight())
        return true;
    if (bot->IsNonMeleeSpellCast(false) ||
        bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL) != nullptr ||
        !bot->IsStopped() ||
        (bot->movespline && !bot->movespline->Finalized()))
        return false;

    sServerFacade.SetFacingTo(bot, target, true);
    //SetDuration(sPlayerbotAIConfig.globalCoolDown);
    return true;
}

bool SetFacingTargetAction::isUseful()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;
    bool const autoAttacking = bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING) && bot->GetVictim() == target;
    bool const casting = bot->IsNonMeleeSpellCast(false) ||
        bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL) != nullptr;
    bool const turnInProgress = bot->movespline && !bot->movespline->Finalized();
    return melee_facing::NeedsTurn(sServerFacade.IsAlive(target),
        bot->IsWithinMeleeRange(target), AI_VALUE2(bool, "facing", "current target"), autoAttacking,
        casting, bot->IsStopped(), turnInProgress);
}

bool SetFacingTargetAction::isPossible()
{
    if (sServerFacade.IsFrozen(bot) || bot->IsPolymorphed() ||
        (sServerFacade.UnitIsDead(bot) && !bot->HasPlayerFlag(PLAYER_FLAGS_GHOST)) ||
        bot->IsBeingTeleported() ||
        bot->HasAuraType(SPELL_AURA_MOD_CONFUSE) || sServerFacade.IsCharmed(bot) ||
        bot->HasAuraType(SPELL_AURA_MOD_STUN) || bot->IsInFlight() ||
        bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
        return false;

    return true;
}

bool SetBehindTargetAction::Execute(Event& event)
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    float angle = GetFollowAngle() / 3 + target->GetOrientation() + M_PI / 2.0f;

    float distance = bot->GetMeleeRange(target) * 0.8f;
    float x = target->GetPositionX() + cos(target->GetOrientation()) * -1.0f * distance,
        y = target->GetPositionY() + sin(target->GetOrientation()) * -1.0f * distance,
        z = target->GetPositionZ();
    bool onFloor = SameLevelFloorHeight(target->GetMap(), x, y, target->GetPositionZ(), z);

    // prevent going into terrain
    float ox, oy, oz;
    target->GetPosition(ox, oy, oz);
    if (onFloor)
        LineHitPosition(target->GetMap(), ox, oy, oz + bot->GetCollisionHeight(), x, y, z, -0.5f);

    const bool isLos = onFloor && target->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), LINEOFSIGHT_ALL_CHECKS);
    // Creature aura keep-out: never end behind a mob inside a listed
    // creature's ring (the hazard check only bends the path there).
    bool moved = onFloor && !EndPointInCreatureAuraKeepout(x, y, z) && MoveTo(bot->GetMapId(), x, y, z);
    if (!moved && !isLos)
    {
        distance = sPlayerbotAIConfig.contactDistance;
        x = target->GetPositionX() + cos(angle) * distance;
        y = target->GetPositionY() + sin(angle) * distance;
        z = target->GetPositionZ();
        if (SameLevelFloorHeight(target->GetMap(), x, y, target->GetPositionZ(), z))
            moved = !EndPointInCreatureAuraKeepout(x, y, z) && MoveTo(bot->GetMapId(), x, y, z);
    }

    return moved;
}

bool SetBehindTargetAction::isUseful()
{
    if(!MovementAction::isUseful())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;

    // Mirror isPossible/Execute (donor): while the mob attacks the bot or is
    // moving, set-behind cannot act, so do not count the streak either.
    if ((target->GetVictim() && target->GetVictim()->GetGUID() == bot->GetGUID()) || target->isMoving())
        return false;

    // Issue #911: position only once in melee reach (donor shape); closing in
    // is "reach melee"'s job, which this ACTION_HIGH row used to starve.
    const bool inMeleeReach = bot->IsWithinMeleeRange(target);
    const bool alreadyBehind = !target->HasInArc(float(M_PI), bot);
    if (!inMeleeReach || alreadyBehind)
        return false;

    // Bounded per-target streak: a blocked behind spot falls back to
    // attacking from the front instead of re-issuing the move forever.
    const uint32 nowMs = WorldTimer::getMSTime();
    SetBehindStreakPoll(streak, tbhost::GuidKey(target->GetGUID()), nowMs);
    return SetBehindUseful(inMeleeReach, alreadyBehind, SetBehindStreakExpired(streak, nowMs));
}

bool SetBehindTargetAction::isPossible()
{
    if(MovementAction::isPossible())
    {
        // Check if the target is targeting the bot
        Unit* target = AI_VALUE(Unit*, "current target");
        if (target)
        {
            // If the target is a player
            Player* playerTarget = dynamic_cast<Player*>(target);
            if(playerTarget)
            {
                return bot->GetGUID() != playerTarget->GetTarget();
            }
            // If the target is a NPC
            else
            {
                return !(target->GetVictim() && (target->GetVictim()->GetGUID() == bot->GetGUID()));
            }
        }
    }

    return false;
}

bool RearFlankAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsCreature() || !sServerFacade.IsAlive(target))
        return false;
    // Front-arc-only (mirrors the trigger): the tail clause would re-fire
    // at set-behind's exact-rear destination and ping-pong every tick.
    // (1.12 HasInArc takes the target first, arc second.)
    return target->HasInArc(2.0f * (float)M_PI / 2.0f, bot);
}

bool RearFlankAction::isPossible()
{
    if (!MovementAction::isPossible() || !ai->CanMove())
        return false;
    // Tank guard (mirrors SetBehindTargetAction::isPossible): an aggro flip
    // between trigger poll and Execute must not walk a tank off its mob.
    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || !(target->GetVictim() && target->GetVictim()->GetGUID() == bot->GetGUID());
}

bool RearFlankAction::Execute(Event& event)
{
    (void)event;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !sServerFacade.IsAlive(target))
        return false;
    // Donor shape: nearest of +-frand(90, 120)-degree polar offsets at
    // meleeRange x 0.5. The sidestep lands on a flank, never through the
    // frontal cone to the exact rear point.
    float facing = target->GetOrientation();
    float flankAngle = frand((float)M_PI / 2.0f, 2.0f * (float)M_PI / 3.0f);
    float baseDist = bot->GetMeleeRange(target) * 0.5f;
    float leftX = target->GetPositionX() + cosf(facing + flankAngle) * baseDist;
    float leftY = target->GetPositionY() + sinf(facing + flankAngle) * baseDist;
    float rightX = target->GetPositionX() + cosf(facing - flankAngle) * baseDist;
    float rightY = target->GetPositionY() + sinf(facing - flankAngle) * baseDist;
    float dxl = leftX - bot->GetPositionX(), dyl = leftY - bot->GetPositionY();
    float dxr = rightX - bot->GetPositionX(), dyr = rightY - bot->GetPositionY();
    bool leftFirst = (dxl * dxl + dyl * dyl) < (dxr * dxr + dyr * dyr);
    // Resolve each flank to where the bot would really stand (ground height,
    // then pulled in by the line of sight from the mob) before the keep-out
    // check, so its 5 yd height filter judges the destination's floor, not
    // the mob's.
    float ox, oy, oz;
    target->GetPosition(ox, oy, oz);
    auto resolve = [&](float& x, float& y, float& z)
    {
        if (!SameLevelFloorHeight(target->GetMap(), x, y, oz, z))
            return false;
        LineHitPosition(target->GetMap(), ox, oy, oz + bot->GetCollisionHeight(), x, y, z, -0.5f);
        return ai::FloorHeightOnSameLevel(oz, z);
    };
    float leftZ = 0.0f, rightZ = 0.0f;
    bool const leftOk = resolve(leftX, leftY, leftZ);
    bool const rightOk = resolve(rightX, rightY, rightZ);
    // Creature aura keep-out: a flank inside a listed creature's ring is
    // refused; take the other flank, or stay put when both are ringed.
    bool const leftBad = !leftOk || EndPointInCreatureAuraKeepout(leftX, leftY, leftZ);
    bool const rightBad = !rightOk || EndPointInCreatureAuraKeepout(rightX, rightY, rightZ);
    if (leftBad && rightBad)
        return false;
    if (leftBad || rightBad)
        leftFirst = !leftBad;
    float const destX = leftFirst ? leftX : rightX;
    float const destY = leftFirst ? leftY : rightY;
    float const destZ = leftFirst ? leftZ : rightZ;
    if (!target->IsWithinLOS(destX, destY, destZ + bot->GetCollisionHeight(), LINEOFSIGHT_ALL_CHECKS))
        return false;
    return MoveTo(bot->GetMapId(), destX, destY, destZ);
}

namespace
{
struct TankFacingSnapshot
{
    tankface::Facts facts;
    std::array<Unit*, tankface::kMaxHeld> units{};
};

bool ReadTankFacing(PlayerbotAI* ai, TankFacingSnapshot& snapshot)
{
    Player* bot = ai->GetBot();
    if (!sPlayerbotAIConfig.tankFaceAway || ai->RunHoldActive() ||
        !ai->IsTank(bot) || !ai->HasStrategy("tank face", BotState::BOT_STATE_COMBAT) ||
        ai->HasStrategy("stay", BotState::BOT_STATE_COMBAT) ||
        ai->HasStrategy("wait for attack", BotState::BOT_STATE_COMBAT))
        return false;
    Unit* target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    if (!target || !target->IsCreature() || !sServerFacade.IsAlive(target) ||
        target->GetMap() != bot->GetMap() || target->GetVictim() != bot ||
        !bot->IsWithinMeleeRange(target) || target->isMoving() || !bot->GetGroup())
        return false;
    snapshot.facts.tank = {bot->GetPositionX(), bot->GetPositionY()};
    auto add = [&](Unit* unit)
    {
        unsigned i = snapshot.facts.count++;
        snapshot.units[i] = unit;
        snapshot.facts.held[i] = {{unit->GetPositionX(), unit->GetPositionY()}, bot->GetMeleeRange(unit)};
    };
    add(target);
    // Read the tank's existing attacker set, never a world scan. Distant adds
    // cannot constrain this melee sidestep; a crowd beyond the cap holds still.
    if (bot->getAttackers().size() > 64)
        return false;
    for (Unit* unit : bot->getAttackers())
    {
        if (!unit || unit == target || !unit->IsCreature() || !sServerFacade.IsAlive(unit) ||
            unit->GetMap() != bot->GetMap() || unit->GetVictim() != bot ||
            bot->GetDistance(unit) > 15.0f || std::fabs(unit->GetPositionZ()-bot->GetPositionZ()) > 5.0f)
            continue;
        if (unit->isMoving() || snapshot.facts.count == tankface::kMaxHeld)
            return false;
        add(unit);
    }
    unsigned members = 0;
    for (Player* member : LiveGroupMembers(bot->GetGroup()))
    {
        if (!member || member == bot || !sServerFacade.IsAlive(member) ||
            member->GetMap() != bot->GetMap() || bot->GetDistance(member) > 50.0f ||
            std::fabs(member->GetPositionZ()-bot->GetPositionZ()) > 5.0f)
            continue;
        snapshot.facts.party.x += member->GetPositionX();
        snapshot.facts.party.y += member->GetPositionY();
        ++members;
    }
    if (!members)
        return false;
    snapshot.facts.party.x /= members;
    snapshot.facts.party.y /= members;
    return tankface::Needed(snapshot.facts);
}
}

bool ai::TankFaceAwayNeeded(PlayerbotAI* ai)
{
    TankFacingSnapshot snapshot;
    return ReadTankFacing(ai, snapshot);
}

bool TankFaceAwayAction::Execute(Event& event)
{
    (void)event;
    std::uint32_t const now = WorldTimer::getMSTime();
    if (!tankface::Ready(facingMemory, now))
        return false;
    TankFacingSnapshot snapshot;
    if (!ReadTankFacing(ai, snapshot))
        return false;
    std::array<tankface::Choice, 3> choices;
    if (!tankface::Candidates(snapshot.facts, facingMemory, now, choices))
        return false;
    for (tankface::Choice const& choice : choices)
    {
        float x = choice.point.x, y = choice.point.y, z = bot->GetPositionZ();
        if (!SameLevelFloorHeight(bot->GetMap(), x, y, bot->GetPositionZ(), z))
            continue;
        LineHitPosition(bot->GetMap(), bot->GetPositionX(), bot->GetPositionY(),
            bot->GetPositionZ() + bot->GetCollisionHeight(), x, y, z, -0.5f);
        if (!ClampMoveToBossAnchor(ai, bot, x, y, z) ||
            std::fabs(z-bot->GetPositionZ()) > 5.0f ||
            !tankface::Safe(snapshot.facts, {x, y}) || EndPointInCreatureAuraKeepout(x, y, z))
            continue;
        bool visible = true;
        for (unsigned i = 0; i < snapshot.facts.count; ++i)
            visible = visible && snapshot.units[i]->IsWithinLOS(x, y, z + bot->GetCollisionHeight(), LINEOFSIGHT_ALL_CHECKS);
        if (!visible)
            continue;
        if (MoveTo(bot->GetMapId(), x, y, z))
        {
            // The sidestep walks the tank along the path; turn its final facing
            // back toward the mob so the tank does not end the move with its back
            // turned (the generic melee facing row covers any turn the core drops).
            sServerFacade.SetFacingTo(bot, snapshot.units[0]);
            tankface::Moved(facingMemory, now, choice.side);
            return true;
        }
    }
    tankface::Failed(facingMemory, now);
    return false;
}

bool MoveOutOfCollisionAction::Execute(Event& event)
{
    WorldPosition botPos(bot);
    float gx, gy, gz;
    gx = botPos.getX();
    gy = botPos.getY();
    gz = botPos.getZ();

    uint32 tries = 1;
    for (; tries < 10; ++tries)
    {
        WorldPosition randomPoint = botPos;
        if (randomPoint.GetReachableRandomPointOnGround(bot, ai->GetRange("follow")))
        {
            // Creature aura keep-out: try another point rather than unstack
            // into a listed creature's ring.
            if (EndPointInCreatureAuraKeepout(randomPoint.getX(), randomPoint.getY(), randomPoint.getZ()))
                continue;
            return MoveTo(bot->GetMapId(), randomPoint.getX(), randomPoint.getY(), randomPoint.getZ());
        }
    }

    // old style
    float angle = M_PI * 2000 / (float)urand(1, 1000);
    float distance = ai->GetRange("follow");
    float const oldX = bot->GetPositionX() + cos(angle) * distance;
    float const oldY = bot->GetPositionY() + sin(angle) * distance;
    float oldZ = bot->GetPositionZ();
    if (!SameLevelFloorHeight(bot->GetMap(), oldX, oldY, bot->GetPositionZ(), oldZ))
        return false;
    if (EndPointInCreatureAuraKeepout(oldX, oldY, oldZ))
        return false;
    return MoveTo(bot->GetMapId(), oldX, oldY, oldZ);
}

bool MoveOutOfCollisionAction::isUseful()
{
    if(!MovementAction::isUseful())
        return false;

    // Stepping out of a crowd is not a hazard escape, and a move mid-cast cancels the bar: a long cast
    // (a party portal at 9.9 s, a conjure at 3 s) never finished when the bot was stacked beside a player.
    // The collision trigger re-fires once the cast ends.
    if (ai::MoveBlockedByCast(bot->IsNonMeleeSpellCast(false, true, true), false))
        return false;

    return AI_VALUE2(bool, "collision", "self target") && ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get().size() < 15 &&
        ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest non bot players")->Get().size() > 0;
}

bool MoveRandomAction::Execute(Event& event)
{
    //uint32 randnum = bot->GetGUIDLow();                            //Semi-random but fixed number for each bot.
    //uint32 cycle = floor(WorldTimer::getMSTime() / (1000*60));     //Semi-random number adds 1 each minute.

    //randnum = ((randnum + cycle) % 1000) + 1;

    uint32 randnum = urand(1, 2000);

    float angle = M_PI  * (float)randnum / 1000; //urand(1, 1000);
    float distance = urand(20,200);

    return MoveTo(bot->GetMapId(), bot->GetPositionX() + cos(angle) * distance, bot->GetPositionY() + sin(angle) * distance, bot->GetPositionZ());
}

bool MoveRandomAction::isUseful()
{
    if (ai::CompanionFieldErrandBlockedByInstance(ai->HasRealPlayerMaster(), bot->GetGroup() != nullptr,
            !WorldPosition(bot).isOverworld(), bot->IsInCombat()))
        return false;
    return !ai->HasRealPlayerMaster() && ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get().size() > urand(25, 100);
}

bool IdleWanderAction::Execute(Event& event)
{
    // One short drift to a near reachable point (donor mod-playerbots
    // MoveRandomNear, same shape): 8 sampled candidates, height + static
    // line-of-sight vetted inside GetReachableRandomPointOnGround, and the
    // ordinary core path runs the winner. A bad roll returns false and the
    // next often tick tries again - never a blind walk.
    WorldPosition botPos(bot);
    WorldPosition wanderTo = botPos;
    if (!wanderTo.GetReachableRandomPointOnGround(bot, ai::IDLE_WANDER_RANGE_YD))
        return false;
    // The helper may return a point underfoot when every sample fails open;
    // standing still is not a wander.
    if (wanderTo.sqDistance2d(botPos) < 5.0f * 5.0f)
        return false;
    return MoveTo(bot->GetMapId(), wanderTo.getX(), wanderTo.getY(), wanderTo.getZ());
}

bool IdleWanderAction::isUseful()
{
    if (!MovementAction::isUseful())
        return false;
    // An order leg owns the bot's walk: the drift must not tug a farm bot
    // away from the travel move that is taking it to its zone.
    if (ai::GuildOrderLegOwnsBot(bot))
        return false;
    if (ai::CompanionFieldErrandBlockedByInstance(ai->HasRealPlayerMaster(), bot->GetGroup() != nullptr,
            !WorldPosition(bot).isOverworld(), sServerFacade.IsInCombat(bot)))
        return false;
    // No grind-target clause: a held-but-unattackable pick must not veto the
    // only motion that can break the standstill (see IdleWanderAllowed). The
    // attack row (5.0) outranks this drift (0.6), so a usable prey still wins.
    if (!ai::IdleWanderAllowed(sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster(),
        AI_VALUE(bool, "travel target active"), sServerFacade.IsInCombat(bot),
        bot->InBattleground(), WorldPosition(bot).isOverworld(),
        AI_VALUE(bool, "can move around")))
        return false;
    // A bot already walking to its held prey is not standing still: never
    // turn that approach into a drift.
    if (bot->isMoving() && AI_VALUE(Unit*, "grind target"))
        return false;
    return true;
}

bool MoveToAction::Execute(Event& event)
{
    std::list<GuidPosition> guidList = AI_VALUE_SAFE(std::list<GuidPosition>, getQualifier());

    if (guidList.empty())
        return false;

    GuidPosition guid = guidList.front();

    return MoveTo(guid.WorldPosition::GetMapId(), guid.getX(), guid.getY(), guid.getZ());
}

bool JumpAction::isUseful()
{
    return bot->IsInWorld() && ai->HasPlayerNearby() && !ai->IsJumping();
}

// The point `distance` yards ahead of the bot along its running spline (the core's own position at that time on it). False
// when the spline ends sooner.
static bool PointAheadOnSpline(Player* bot, float distance, float& x, float& y)
{
    Movement::MoveSpline const* spline = bot->movespline.get();
    if (spline->Finalized() || bot->GetTransport() || spline->Velocity() <= 0.0f)
        return false;
    int32 const ahead = int32(distance / spline->Velocity() * IN_MILLISECONDS);
    if (ahead > spline->timeRemaining())
        return false;
    Movement::Location const at = spline->ComputePosition(ahead);
    x = at.x;
    y = at.y;
    return true;
}

bool JumpAction::Execute(ai::Event &event)
{
    // Audit fix 125: no automatic jumps inside dungeons/raids (strategies);
    // an explicit player `jump` command (event has an owner) still works.
    if (!ai::JumpAllowedOnMap(bot->GetMap() && bot->GetMap()->IsDungeon(), event.GetOwner() != nullptr))
        return false;

    // don't jump while casting without real player command
    if (!event.GetOwner() && bot->IsNonMeleeSpellCast(false, false, true))
        return false;

    std::string param = event.GetParam();
    std::string qualify = getQualifier();
    std::string options = !param.empty() ? param : !qualify.empty() ? qualify : "";
    bool jumpInPlace = false;
    bool jumpBackward = false;
    bool showLanding = false;
    bool toPosition = false;

    // only show landing
    if (options.find("show") != std::string::npos && options.size() > 5)
    {
        options = options.substr(5);
        showLanding = true;
    }
    // to position
    if (options.find("position") != std::string::npos && options.size() > 9)
    {
        options = options.substr(9);
        toPosition = true;
    }
    // handle options
    if (options.empty() || options == "i" || options == "inplace")
    {
        jumpInPlace = true;
    }
    if (options == "r" || options == "random")
    {
        jumpInPlace = !sServerFacade.isMoving(bot) && bot->movespline->Finalized() && !bot->IsMounted();
        // Disable automatic standing jumps because their landing animation can end before touchdown.
        if (!event.GetOwner() && jumpInPlace)
            return false;
        jumpBackward = false;
    }
    if (options == "b" || options == "back")
    {
        jumpBackward = true;
        jumpInPlace = false;
    }
    if (options == "f" || options == "forward")
    {
        jumpInPlace = false;
        jumpBackward = false;
    }
    if (ai->HasStrategy("stay", ai->GetState()))
    {
        if (!jumpInPlace && !showLanding)
            return false;
    }

    // find jump position
    if (options == "tome" || options == "follow" || options == "chase" || toPosition)
    {
        if (options == "follow" && !(ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) || ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
            return false;

        WorldPosition const src = WorldPosition(bot);
        WorldPosition dest = WorldPosition();
        WorldPosition jumpPoint = WorldPosition();
        WorldPosition possibleLanding = WorldPosition();
        float requiredSpeed = 0.f;
        float distanceTo = 30.f;
        float distanceFrom = 30.f;

        if (options == "tome")
        {
            if (!event.GetOwner())
                return false;

            dest = WorldPosition(event.GetOwner());
        }

        if (options == "follow")
        {
            if (!ai->HasRealPlayerMaster())
                return false;

            Unit* followTarget = AI_VALUE(Unit*, "follow target");
            if (!followTarget || !ai->IsSafe(followTarget))
                return false;

            if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE &&
            (sServerFacade.GetChaseTarget(bot) != followTarget ||
            /*bot->InBattleGround() ||*/
            bot->GetTransport()))
                return false;

            // do not try if very close
            Formation* formation = AI_VALUE(Formation*, "formation");
            if (formation)
            {
                WorldPosition loc = formation->GetLocation();
                if (!Formation::IsNullLocation(loc) && loc.mapId != -1)
                {
                    if (sServerFacade.GetDistance2d(bot, loc.x, loc.y) < ai->GetRange("follow") && fabs(src.getZ() - loc.z) < ai->GetRange("follow"))
                        return false;
                }
            }

            dest = WorldPosition(followTarget);
            distanceTo = 30.f;
            distanceFrom = 40.f;
        }

        if (options == "chase")
        {
            Unit* chaseTarget = AI_VALUE(Unit*, "current target");
            if (!chaseTarget || !ai->IsSafe(chaseTarget))
                return false;

            if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE &&
            (sServerFacade.GetChaseTarget(bot) != chaseTarget ||
            /*bot->InBattleGround() ||*/
            bot->GetTransport()))
                return false;

            dest = WorldPosition(chaseTarget);
            distanceTo = 30.f;
            distanceFrom = sPlayerbotAIConfig.sightDistance;
        }

        if (toPosition)
        {
            ai::PositionMap& posMap = context->GetValue<ai::PositionMap&>("position")->Get();
            ai::PositionEntry pos = context->GetValue<ai::PositionMap&>("position")->Get()[options];
            if (!pos.isSet())
                return false;

            dest = WorldPosition(pos.Get());
            distanceTo = 50.0f;
            distanceFrom = 50.0f;
        }

        // try nearby random points
        if (!jumpPoint && ai->AllowActivity())
            jumpPoint = GetPossibleJumpStartForInRange(src, dest, possibleLanding, bot, requiredSpeed, distanceTo, distanceFrom);
        // try with pathfinder
        if (!jumpPoint)
            jumpPoint = GetPossibleJumpStartFor(src, dest, possibleLanding, bot, requiredSpeed, distanceTo, distanceFrom);
        if (jumpPoint && requiredSpeed > 0.f)
        {
            // check if jumping is much faster
            if (options == "follow" || options == "chase" || toPosition)
            {
                if (!IsJumpFasterThanWalking(src, dest, possibleLanding, bot))
                    return false;
            }
            sLog.outDebug("%s: GetPossibleJumpStartFor success! Jump speed: %f", (bot->GetName().c_str()), requiredSpeed);

            // move to jump point
            if (src != jumpPoint && src.distance(jumpPoint) > sPlayerbotAIConfig.contactDistance)
            {
                if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::string text = "Moving to jumping position!";
                    bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                }

                if (showLanding)
                {
                    Creature* wpCreature = bot->SummonCreature(2334, jumpPoint.getX(), jumpPoint.getY(), jumpPoint.getZ() - 1, bot->GetOrientation(), TEMPSUMMON_TIMED_DESPAWN, Milliseconds(3000));
                    if (wpCreature)
                        PlayerbotAI::AddAura(wpCreature, 246);

                    float pointAngle = src.GetAngleTo(jumpPoint);
                    sServerFacade.SetFacingTo(bot, pointAngle, true);
                    bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                    SetDuration(sPlayerbotAIConfig.reactDelay);
                    return true;
                }

                return MoveTo(jumpPoint.GetMapId(), jumpPoint.getX(), jumpPoint.getY(), jumpPoint.getZ());
            }
            else // jump from current position
            {
                if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::string text = "Jumping to you!";
                    bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
                }

                if (showLanding)
                {
                    Creature* wpCreature = bot->SummonCreature(2334, possibleLanding.getX(), possibleLanding.getY(), possibleLanding.getZ() - 1, bot->GetOrientation(), TEMPSUMMON_TIMED_DESPAWN, Milliseconds(3000));
                    if (wpCreature)
                        PlayerbotAI::AddAura(wpCreature, 246);

                    float pointAngle = src.GetAngleTo(possibleLanding);
                    sServerFacade.SetFacingTo(bot, pointAngle, true);
                    bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                    SetDuration(sPlayerbotAIConfig.reactDelay);
                    return true;
                }

                float pointAngle = jumpPoint.GetAngleTo(possibleLanding ? possibleLanding : dest);
                sServerFacade.SetFacingTo(bot, pointAngle, true);
                bool success = JumpTowards(jumpPoint, possibleLanding ? possibleLanding : dest, bot, requiredSpeed, possibleLanding);

                return success;
            }
        }
        return false;
    }

    float angle = bot->GetOrientation();
    if (jumpBackward)
        angle += M_PI_F;

    float jumpSpeed;
    if (jumpInPlace)
        jumpSpeed = 0.f;
    else
    {
        jumpSpeed = jumpBackward ? bot->GetSpeed(MOVE_WALK) : bot->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
    }

    // A running bot jumps along its own path and lands back on it. It does not jump when that path ends within the jump
    // and a few yards more: it would stop on landing.
    if ((options == "r" || options == "random") && !jumpInPlace && !bot->movespline->Finalized())
    {
        float const reach = jumpSpeed * 2.0f * sPlayerbotAIConfig.jumpVSpeed / 19.2911f;
        float ax, ay;
        if (!PointAheadOnSpline(bot, reach + 4.0f, ax, ay) || !PointAheadOnSpline(bot, reach, ax, ay))
            return false;
        angle = bot->GetAbsoluteAngle(ax, ay);
    }

    float timeToLand, distToLand, maxHeight;
    bool goodLanding = true;
    std::vector<WorldPosition> path;
    WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(WorldPosition(bot), bot, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
    if (jumpLanding)
    {
        // not jump randomly in the water
        if ((options == "r" || options == "random") && !event.GetOwner() && (jumpLanding.isInWater() || jumpLanding.isUnderWater()))
        {
            sLog.outDetail("%s: Jump random fail: landing in water!", (bot->GetName().c_str()));
            return false;
        }

        // only show landing
        if (showLanding || ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            Creature* wpCreature = bot->SummonCreature(2334, jumpLanding.getX(), jumpLanding.getY(), jumpLanding.getZ() - 1, bot->GetOrientation(), TEMPSUMMON_TIMED_DESPAWN, Milliseconds(3000));
            if (wpCreature)
                PlayerbotAI::AddAura(wpCreature, 246);
            if (showLanding)
            {
                WorldPosition botPos = WorldPosition(bot);
                float pointAngle = botPos.GetAngleTo(jumpLanding);
                sServerFacade.SetFacingTo(bot, pointAngle, true);
                bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                SetDuration(sPlayerbotAIConfig.reactDelay);
                return true;
            }
        }

        // set highest jump point to relocate
        WorldPosition highestPoint = jumpLanding;
        for (auto& point : path)
        {
            if (point.getZ() > highestPoint.getZ())
                highestPoint = point;
        }

        bool const jumped = DoJump(jumpLanding, highestPoint, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, jumpInPlace, jumpBackward, showLanding);

        // A player running ahead sometimes jumps two or three times in a row. The first random running jump of a series
        // draws how many follow it (each with a 30% chance, 3 jumps in all at most); the AI launches them one per turn
        // after each landing, while the bot still runs (PlayerbotAI::UpdateAI).
        if (jumped && (options == "r" || options == "random") && event.getSource() != "jump chain")
        {
            constexpr float kJumpChainChance = 0.3f;
            constexpr uint8 kJumpChainMax = 3;
            uint8 left = 0;
            if (!jumpInPlace && !bot->IsInCombat())
                while (left + 1 < kJumpChainMax && frand(0.0f, 1.0f) < kJumpChainChance)
                    ++left;
            ai->SetJumpChainLeft(left);
        }
        return jumped;
    }
    return false;
}

WorldPosition JumpAction::CalculateJumpParameters(const WorldPosition& src, Unit* jumper, float angle, float vSpeed, float hSpeed, float &timeToLand, float &distanceToLand, float &maxHeight, bool &goodLanding, std::vector<WorldPosition>& path, float maxJumpHeight)
{
    if (!jumper)
        return WorldPosition();

    // static data
    float const m_gravity = 19.2911f;
    float const timeForMaxHeight = vSpeed / m_gravity;
    float velocity = sqrt(vSpeed * vSpeed + hSpeed * hSpeed);
    double jumpVerticalAngle = 48.f * M_PI / 180; // approximate
    maxHeight = vSpeed * timeForMaxHeight - m_gravity * timeForMaxHeight * timeForMaxHeight / 2;

    // jump in place
    if (hSpeed == 0.f)
    {
        timeToLand = timeForMaxHeight * 2;
        distanceToLand = 0.f;

        // calculate collision up
        float ox, oy, oz;
        ox = src.getX();
        oy = src.getY();
        oz = src.getZ() + 0.5f;
        float fx = ox;
        float fy = oy;
        float fz = oz + maxHeight + jumper->GetCollisionHeight();
        if (LineHitPosition(jumper->GetMap(), ox, oy, oz, fx, fy, fz, -0.5f))
        {
            // hit object above
            goodLanding = false;
            timeToLand = JumpAction::CalculateJumpTime(fz - oz, vSpeed, true);
            maxHeight = fz;
            return WorldPosition(src.GetMapId(), fx, fy, fz - CONTACT_DISTANCE - jumper->GetCollisionHeight());
        }
        else
        {
            // can jump full height and back
            goodLanding = true;
            maxHeight = fz;
            return src;
        }
    }

    float vsin = sin(angle);
    float vcos = cos(angle);

    // calculate approximate distance on ideal surface
    float rough_distance = 2 * timeForMaxHeight * hSpeed;

    // calculate collision
    float const path_part = rough_distance / 10.0f;
    float check_dist = path_part;
    float ox, oy, oz;
    ox = src.getX();
    oy = src.getY();
    oz = src.getZ() + 0.5f;
    bool foundCollision = false;
    for (auto i = 1; i <= 30; i++)
    {
        // not found - calculate very far
        if (i >= 25 && check_dist > (rough_distance + path_part))
        {
            sLog.outDetail("%s: Jump checks too many, possible no collision!", (jumper->GetName().c_str()));
            check_dist += rough_distance;
        }

        float fx = src.getX() + check_dist * vcos;
        float fy = src.getY() + check_dist * vsin;
        float fz = src.getZ() + 0.5f + float((check_dist * tan(jumpVerticalAngle)) - (m_gravity * check_dist * check_dist)/(2 * velocity * velocity * cos(jumpVerticalAngle) * cos(jumpVerticalAngle)));

        // add collision height while ascending
        bool ascending = fz > src.getZ() && check_dist < (rough_distance / 2);
        if (ascending)
            fz += jumper->GetCollisionHeight();

        // add some collision distances
        fx += jumper->GetBoundingRadius() * vcos;
        fy += jumper->GetBoundingRadius() * vsin;

        foundCollision = LineHitPosition(jumper->GetMap(), ox, oy, oz, fx, fy, fz, -0.5f);

        if (!foundCollision)
        {
            // check distanct collision
            if (ascending)
                fz += jumper->GetCollisionHeight();

            fx += jumper->GetBoundingRadius() * vcos;
            fy += jumper->GetBoundingRadius() * vsin;

            foundCollision = LineHitPosition(jumper->GetMap(), ox, oy, oz + 0.5f, fx, fy, fz, -0.5f);

            if (!foundCollision)
            {
                fx -= jumper->GetBoundingRadius() * vcos;
                fy -= jumper->GetBoundingRadius() * vsin;
                if (ascending)
                    fz -= jumper->GetCollisionHeight();
            }
        }

        path.push_back(WorldPosition(src.GetMapId(), fx, fy, fz));

        // vmaps collision not found - check maps (terrain or water)
        if (!foundCollision && !ascending)
        {
            // check ground below current previous point
            float prevGroundZ = oz;
            float nextGroundZ = fz;
            jumper->UpdateAllowedPositionZ(ox, oy, prevGroundZ);
            jumper->UpdateAllowedPositionZ(fx, fy, nextGroundZ);
            // calculated point is lower than terrain - land on terrain
            if (fz < nextGroundZ && oz > prevGroundZ)
            {
                foundCollision = true;
                fx = ox;
                fy = oy;
                fz = prevGroundZ;
            }
        }

        if (maxJumpHeight > 0.f && fabs(src.getZ() - fz) > maxJumpHeight)
            return WorldPosition();

        // vmaps collision found
        if (foundCollision)
        {
            // hit something while ascending
            if (ascending)
            {
                goodLanding = false;
                // reduce landing height by collision height
                float fz_mod = fz - CONTACT_DISTANCE - jumper->GetCollisionHeight();
                LineHitPosition(jumper->GetMap(), fx, fy, fz, fx, fy, fz_mod, -0.5f);
                fz = fz_mod;
                //fz = fz - CONTACT_DISTANCE - jumper->GetCollisionHeight();
            }

            WorldPosition destination = WorldPosition(src.GetMapId(), fx, fy ,fz);
            if (!IsJumpSafe(src, destination, jumper))
                return WorldPosition();

            distanceToLand = sqrtf(src.sqDistance2d(destination));
            timeToLand = CalculateJumpTime(fz - (src.getZ() + 0.5f), vSpeed, ascending);

            // some error in time calculations - cancel the jump
            if (timeToLand == 0.f)
                return WorldPosition();

            // maybe hit a wall while descending
            if (goodLanding)
            {
                float groundZ = destination.getZ() + 0.5f;
                if (!destination.isInWater())
                    jumper->UpdateAllowedPositionZ(destination.getX(), destination.getY(), groundZ);
                // set to fall after land if not at the ground
                if (groundZ < destination.getZ() && fabs(oz - destination.getZ()) > 5.0f)
                {
                    goodLanding = false;
                }
            }

            maxHeight = fz;
            return destination;
        }

        ox = fx;
        oy = fy;
        oz = fz/* + 0.5f*/;

        check_dist += path_part;
    }

    sLog.outDetail("%s: Jump collision fail to calculate!", (jumper->GetName().c_str()));
    timeToLand = 0.f;
    distanceToLand = 0.f;
    return WorldPosition();
}

float JumpAction::CalculateJumpTime(float srcZ, float destZ, float vSpeed, float hSpeed, float distance)
{
    double jumpVerticalAngle = 48.6717 * M_PI / 180;
    float m_gravity = 19.2911f;
    float timeForMaxHeight = vSpeed / m_gravity;
    float rough_distance = 2 * timeForMaxHeight * hSpeed;
    bool ascending = destZ > srcZ && distance < (rough_distance / 2);
    float jumpTime = 0.f;
    float sqroot = vSpeed * vSpeed - (m_gravity * 2 * (destZ - srcZ));
    // some collision error allowing jump above max height
    if (sqroot < 0.f)
    {
        sLog.outDetail("Jump above max height! srcZ: %f, destZ: %f, distance: %f", srcZ, destZ, distance);
        return 0.f;
    }

    if (ascending)
    {
        jumpTime = (vSpeed - sqrtf(sqroot)) / m_gravity;
    }
    else
        jumpTime = (vSpeed + sqrtf(sqroot)) / m_gravity;

    return jumpTime;
}

float JumpAction::CalculateJumpTime(float z_diff, float vSpeed, bool ascending)
{
    float m_gravity = 19.2911f;
    float jumpTime = 0.f;
    float sqroot = vSpeed * vSpeed - (m_gravity * 2 * (z_diff));
    // some collision error allowing jump above max height
    if (sqroot < 0.f)
    {
        sLog.outDetail("Jump above max height!");
        return 0.f;
    }

    if (ascending)
    {
        jumpTime = (vSpeed - sqrtf(sqroot)) / m_gravity;
    }
    else
        jumpTime = (vSpeed + sqrtf(sqroot)) / m_gravity;

    return jumpTime;
}

bool JumpAction::IsJumpSafe(const WorldPosition &src, const WorldPosition &dest, Unit* jumper)
{
    return CanLand(dest, jumper) && IsNotMagmaSlime(dest, jumper);
}

bool JumpAction::CanWalkTo(const WorldPosition &src, const WorldPosition &dest, Unit* jumper, float maxDistance)
{
    if (!src || !dest)
        return false;

    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    std::vector<WorldPosition> path = dest.GetPathStepFrom(src, jumper, true);
    if (path.empty())
    {
        sLog.outDetail("%s: Jump CanWalkTo Fail! No Path!", (jumper->GetName().c_str()));
        return false;
    }

    float pathLength = src.GetPathLength(path);
    // todo add config
    if (pathLength > maxDistance)
    {
        sLog.outDetail("%s: Jump CanWalkTo Fail! Path is too big! Max Distance: %f, Path Distance %f", (jumper->GetName().c_str()), maxDistance, pathLength);
        return false;
    }

    return true;
}

bool JumpAction::IsJumpFasterThanWalking(const WorldPosition& src, const WorldPosition& dest, const WorldPosition& jumpLanding, Unit* jumper, float maxDistance)
{
    if (!src || !dest || !jumpLanding)
        return false;

    if (src.GetMapId() != dest.GetMapId() || src.GetMapId() != jumpLanding.GetMapId())
        return false;

    // landing too far from destination
    if (dest.fDist(jumpLanding) > maxDistance)
        return false;

    std::vector<WorldPosition> pathWalk = dest.GetPathStepFrom(src, jumper, true);
    std::vector<WorldPosition> pathJump = dest.GetPathStepFrom(jumpLanding, jumper, true);
    if (pathJump.empty())
        return false;
    if (pathWalk.empty())
        return true;

    float pathLengthWalk = src.GetPathLength(pathWalk);
    float pathLengthJump = jumpLanding.GetPathLength(pathJump);

    if (pathLengthWalk > 20.f && pathLengthWalk > (pathLengthJump * 2))
    {
        sLog.outDebug("%s: Jump IsJumpFasterThanWalking Jumping is faster than walking! Walk Distance: %f, Jump Distance: %f", (jumper->GetName().c_str()), pathLengthWalk, pathLengthJump);
        return true;
    }

    sLog.outDebug("%s: Jump IsJumpFasterThanWalking Jumping is slower than walking! Walk Distance: %f, Jump Distance: %f", (jumper->GetName().c_str()), pathLengthWalk, pathLengthJump);
    return false;
}

bool JumpAction::CanLand(const ai::WorldPosition &dest, Unit *jumper)
{
    // do not let jump to abyss
    float mapHeightCheck = MapHeight(jumper->GetMap(), dest.getX(), dest.getY(), dest.getZ() + 0.5f);
    if (mapHeightCheck <= INVALID_HEIGHT)
    {
        sLog.outDetail("%s: Jump Fail! Invalid landing height: %f", (jumper->GetName().c_str()), mapHeightCheck);
        return false;
    }
    return true;
}

bool JumpAction::IsNotMagmaSlime(const WorldPosition &dest, Unit *jumper)
{
    if (const TerrainInfo* terrain = dest.GetTerrain())
    {
        LiquidData data;
        if (TerrainLiquidStatus(terrain, dest.getX(), dest.getY(), dest.getZ(), &data) == LIQUID_MAP_NO_WATER)
            return true;

        if (ClassicLiquidFlags(data.type_flags) & (0x01 | 0x04))
        {
            sLog.outDetail("%s: Jump Fail! Landing is Magma or Slime!", (jumper->GetName().c_str()));
            return false;
        }
    }

    return true;
}

bool JumpAction::CanJumpTo(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possiblelanding, float& jumpAngle, Unit* jumper, float jumpSpeed, float maxDistance)
{
    if (!src || !dest)
        return false;

    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    // some preparation
    static float m_gravity = 19.2911f;
    float timeForMaxHeight = sPlayerbotAIConfig.jumpVSpeed / m_gravity;
    float maxHeight = sPlayerbotAIConfig.jumpVSpeed * timeForMaxHeight - m_gravity * timeForMaxHeight * timeForMaxHeight / 2;

    // can't jump too high
    if ((src.getZ() + maxHeight) < dest.getZ())
        return false;

    float destAngle = src.GetAngleTo(dest);
    for (float angle = destAngle; angle <= destAngle + 2 * M_PI; angle += M_PI_F / 4.0f)
    {
        float timeToLand, distToLand;
        bool goodLanding = true;
        std::vector<WorldPosition> path;
        WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(src, jumper, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
        if (jumpLanding && CanWalkTo(jumpLanding, dest, jumper, maxDistance))
        {
            jumpAngle = angle;
            possiblelanding = jumpLanding;
            return true;
        }
    }

    return false;
}

bool JumpAction::JumpTowards(const ai::WorldPosition &src, const ai::WorldPosition &dest, Unit* jumper, float jumpSpeed, bool preSetLanding)
{
    if (src.GetMapId() != dest.GetMapId())
        return false;

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return false;

    bool jumpInPlace = false;
    bool jumpBackward = false;

    float angle = src.GetAngleTo(dest);

    float timeToLand, distToLand, maxHeight;
    bool goodLanding = true;
    std::vector<WorldPosition> path;
    WorldPosition jumpLanding = JumpAction::CalculateJumpParameters(src, jumper, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, path);
    sLog.outDebug("%s: JumpTowards attempt! Jump speed: %f", (bot->GetName().c_str()), jumpSpeed);
    if (jumpLanding && goodLanding)
    {
        // set highest jump point to relocate
        WorldPosition highestPoint = dest;
        for (auto& point : path)
        {
            if (point.getZ() > highestPoint.getZ())
                highestPoint = point;
        }

        return DoJump((preSetLanding ? dest : jumpLanding), highestPoint, angle, sPlayerbotAIConfig.jumpVSpeed, jumpSpeed, timeToLand, distToLand, maxHeight, goodLanding, jumpInPlace, jumpBackward, false);
    }

    sLog.outDetail("%s: Jump ForwardTo Fail!", (jumper->GetName().c_str()));
    return false;
}

bool JumpAction::DoJump(const WorldPosition &dest, const WorldPosition& highestPoint, float angle, float vSpeed, float hSpeed, float timeToLand, float distanceToLand, float maxHeight, bool goodLanding, bool jumpInPlace, bool jumpBackward, bool showOnly)
{
    if (!dest)
        return false;

    WorldPosition landing = dest;

    // fix height
    if (goodLanding && !dest.isInWater())
    {
        float ox = dest.getX();
        float oy = dest.getY();
        float oz = dest.getZ() + 0.5f;
        bot->UpdateAllowedPositionZ(ox, oy, oz);
        // The landing came out of a collision test against the world; this is only meant to
        // settle it onto the floor. Where the map's floor lookup misses the structure the bot
        // lands on (a WMO deck over terrain: a custom cave, Stormwind's streets and canal
        // edges) UpdateAllowedPositionZ answers with the TERRAIN far below - same family as
        // the waypoint clamp of issue #217. A correction of more than kMaxWaypointDrop is a
        // missed floor, not a floor: keep the computed landing.
        if (oz < dest.getZ() - kMaxWaypointDrop)
            oz = dest.getZ();
        landing = WorldPosition(dest.GetMapId(), ox, oy, oz);
    }

    // ForeverCore: one core jump spline to the landing. The host's flight watcher keeps IsJumping up for the flight
    // and lands it with the core's own fall damage, so no landing deadline or jump packet is needed here.
    ai->InterruptSpell(false, "jump");
    // A moving jump keeps the bot's own move: the core's jump spline goes over it, and the core resumes it from the
    // landing, so a running bot runs on. Clearing it made the bot stop where it landed until its next AI turn.
    bool const inPlace = jumpInPlace || hSpeed <= 0.0f;
    // A running bot runs on to where it was heading as soon as it lands (the host's flight watcher sends it there).
    ai->SetRunOnAfterJump(WorldPosition());
    if (!inPlace && !bot->movespline->Finalized())
    {
        G3D::Vector3 const end = bot->movespline->FinalDestination();
        ai->SetRunOnAfterJump(WorldPosition(bot->GetMapId(), end.x, end.y, end.z));
        // The run on waits under the jump: the core starts it on its first motion update after the landing (the host's
        // flight watcher sees a bot about once a second, far too late to restart it without a stop). A chase or a follow
        // already waits there and goes on after its target: it is kept, not replaced by a run to a fixed point.
        MovementGeneratorType const under = bot->GetMotionMaster()->GetCurrentMovementGeneratorType();
        if (under != CHASE_MOTION_TYPE && under != FOLLOW_MOTION_TYPE)
        {
            bot->GetMotionMaster()->MovePoint(0, end.x, end.y, end.z, true);
            LogMovementReason(ai, bot, getName().c_str(), "MovePoint", bot->GetMapId(), end.x, end.y, end.z);
        }
    }
    if (inPlace)
    {
        // A bot standing in a fight keeps its chase under the jump (it resumes after the landing); any other move stops.
        MovementGeneratorType const held = bot->GetMotionMaster()->GetCurrentMovementGeneratorType();
        if (held != CHASE_MOTION_TYPE && held != FOLLOW_MOTION_TYPE)
            ai->StopMoving();
        // The client only shows a jump it gets a spline for, and the core refuses a jump without horizontal speed: a
        // jump in place lands a hair in front of the bot, on its own floor. The bot's server height often comes from its
        // last path points, a little above the real floor: the landing is settled onto the floor like a running jump's,
        // or the jump ended in the air (the client played the landing early, then dropped the bot to the floor).
        float const o = bot->GetOrientation();
        float lx = bot->GetPositionX() + 0.05f * cos(o);
        float ly = bot->GetPositionY() + 0.05f * sin(o);
        float const z = bot->GetPositionZ();
        float lz = z + 0.5f;
        bot->UpdateAllowedPositionZ(lx, ly, lz);
        // No floor found leaves the search height untouched, half a yard up: the jump would end in the air. A floor missed
        // under a building (see the running jump) answers far below. Both keep the bot's own height.
        if (lz > z + 0.45f || lz < z - kMaxWaypointDrop)
            lz = z;
        landing = WorldPosition(bot->GetMapId(), lx, ly, lz);
    }

    // A jump that hit something ends above the floor: the landing block then simulates the drop from there.
    if (!goodLanding)
        ai->SetFallAfterJump();

    // The flight time, not the horizontal speed: MoveJump derives the spline's duration from the 3D distance, so a speed
    // makes a landing below the take-off fly longer and arc higher than the jump it stands for. With the duration the
    // spline follows the same parabola the landing was computed on, at any drop; the core's 50 yd/s speed cap must not
    // apply either. The arc never goes above the jump's own apex, a player's jump height: a long drop otherwise arcs up.
    float const apex = std::max(1.0f, vSpeed * vSpeed / (2.0f * 19.2911f));
    Milliseconds const airTime = Milliseconds(ai::JumpArc::SplineDurationMs(timeToLand));
    bot->GetMotionMaster()->MoveJump(EVENT_JUMP, landing.ToPosition(), airTime, {}, apex, {}, false, true);

    // The landing animation, timed per model: each race and sex has its own, of its own length, and the client's own end
    // of a jump does not always fit it either. Seen in game, running:
    //   male tauren: the running landing fits 30 ms early; female tauren, night elf, undead: at the touchdown;
    //   human: 30 ms early; orc: none (its running landing looked like a stop, its own standing one is fine);
    //   gnome male, troll: fine as they are.
    // Running jumps play the jump-land-run animation; offsets are from the touchdown. A standing jump keeps the client's own
    // landing: a jump-end animation sent near its touchdown left some bots hanging in the air in the client.
    struct LandAnim { uint8 race; uint8 gender; bool runPlay; int32 runOffsetMs; };
    static constexpr LandAnim kLandAnims[] = {
        { RACE_TAUREN,        GENDER_MALE,   true,  -30 },
        { RACE_TAUREN,        GENDER_FEMALE, true,    0 },
        { RACE_NIGHTELF,      GENDER_MALE,   true,    0 },
        { RACE_NIGHTELF,      GENDER_FEMALE, true,    0 },
        { RACE_UNDEAD_PLAYER, GENDER_MALE,   true,    0 },
        { RACE_UNDEAD_PLAYER, GENDER_FEMALE, true,    0 },
        { RACE_ORC,           GENDER_MALE,   false,   0 },
        { RACE_ORC,           GENDER_FEMALE, false,   0 },
        { RACE_HUMAN,         GENDER_MALE,   true,  -30 },
        { RACE_HUMAN,         GENDER_FEMALE, true,  -30 },
        { RACE_GNOME,         GENDER_MALE,   true,    0 },
    };
    LandAnim anim = { 0, 0, true, 0 };   // every other model: the landing at the touchdown
    for (LandAnim const& row : kLandAnims)
        if (row.race == bot->GetRace() && row.gender == bot->GetNativeGender())
            anim = row;
    Player* const jumper = bot;
    bool const ownShape = !bot->IsMounted() && bot->GetShapeshiftForm() == FORM_NONE;
    auto playLanding = [&](Emote emote, int32 offsetMs)
    {
        bot->m_Events.AddEventAtOffset([jumper, emote]()
        {
            if (jumper->IsAlive() && !jumper->IsMounted())
                jumper->HandleEmoteCommand(emote);
        }, Milliseconds(std::max<int64>(0, int64(airTime.count()) + offsetMs)));
    };

    // A running bot's run waits under the jump. The core would restart it only on the motion update after the jump ends, and the
    // client shows the landing as a stop until then: the run takes over just before the touchdown instead, timed by the bot's
    // own event queue (each world tick). The jump starts now, so the hand-over is timed from its real start.
    if (!inPlace && ai->HasRunOnAfterJump())
    {
        bot->GetMotionMaster()->Update(0);
        Milliseconds const handOver(std::max<int64>(0, int64(airTime.count()) - 50));
        bot->m_Events.AddEventAtOffset([jumper]()
        {
            MotionMaster* mm = jumper->GetMotionMaster();
            if (mm->GetCurrentMovementGeneratorType() != EFFECT_MOTION_TYPE)
                return;   // the jump is over or something replaced it
            mm->Remove(EFFECT_MOTION_TYPE);
            mm->Update(0);   // the run under it starts here, from the jump's last inches
        }, handOver);
        if (anim.runPlay && ownShape)
            playLanding(EMOTE_ONESHOT_JUMPLANDRUN, anim.runOffsetMs);
    }

    if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
    {
        std::string text = "Jump: distance: " + std::to_string(distanceToLand) + " speed: " + std::to_string(hSpeed);
        bot->Say(text, (bot->GetTeam() == ALLIANCE ? LANG_COMMON : LANG_ORCISH));
    }

    return true;
}

WorldPosition JumpAction::GetPossibleJumpStartFor(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possibleLanding, Unit* jumper, float &requiredSpeed, float distanceTo, float distanceFrom)
{
    if (!src || !dest)
        return WorldPosition();

    if (src.GetMapId() != dest.GetMapId())
        return WorldPosition();

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return WorldPosition();

    float jumpAngle;
    // try jump from where at
    if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, bot->GetSpeed(MOVE_WALK), distanceFrom))
    {
        requiredSpeed = bot->GetSpeed(MOVE_WALK);
        return src;
    }
    else
    {
        // try slow jump
        if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom))
        {
            requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
            return src;
        }
    }

    // try find a closer point
    std::vector<WorldPosition> path = dest.GetPathStepFrom(src, jumper);

    // no path found closer to it...
    if (path.empty() || path.size() == 2)
    {
        sLog.outDetail("%s: Jump Fail! Can't pathfind closer!", (jumper->GetName().c_str()));
        return WorldPosition();
    }

    float pathLength = src.GetPathLength(path);
    for (auto& p : path)
    {
        if (p.fDist(src) > distanceTo)
            break;

        // try slow jump
        if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, bot->GetSpeed(MOVE_WALK), distanceFrom))
        {
            requiredSpeed = bot->GetSpeed(MOVE_WALK);
            return p;
        }
        else
        {
            // try fast jump
            if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom))
            {
                requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
                return p;
            }
            else
                continue;
        }
    }

    sLog.outDetail("%s: GetPossibleJumpStartFor Failed to find jump point!", (jumper->GetName().c_str()));
    return WorldPosition();
}

WorldPosition JumpAction::GetPossibleJumpStartForInRange(const WorldPosition& src, const WorldPosition& dest, WorldPosition& possibleLanding, Unit* jumper, float& requiredSpeed, float distanceTo, float distanceFrom)
{
    if (!src || !dest)
        return WorldPosition();

    if (src.GetMapId() != dest.GetMapId())
        return WorldPosition();

    if (src.fDist(dest) > sPlayerbotAIConfig.sightDistance)
        return WorldPosition();

    float jumpAngle;
    // try jump from where at
    if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeed(MOVE_WALK), distanceFrom))
    {
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            jumper->SummonCreature(VISUAL_WAYPOINT, src.getX(), src.getY(), src.getZ(), 0, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(10000));
        }
        requiredSpeed = jumper->GetSpeed(MOVE_WALK);
        return src;
    }
    else
    {
        // try slow jump
        if (CanJumpTo(src, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom))
        {
            if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
            {
                jumper->SummonCreature(VISUAL_WAYPOINT, src.getX(), src.getY(), src.getZ(), 0, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(10000));
            }
            requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
            return src;
        }
    }

    // try find a point in range to jump from

    // some limitations
    /*if (range > 40.0f)
        range = 40.0f;
    if (range < 0.1f)
        range = 5.0f;*/

    std::vector<WorldPosition> jumpPoints;

    float gx, gy, gz;
    gx = src.getX();
    gy = src.getY();
    gz = src.getZ();

    uint32 tries = 1;
    uint32 successes = 0;
    uint32 attempts = 0;
    uint32 startTime = WorldTimer::getMSTime();
    for (; tries < 500; ++tries)
    {
        WorldPosition randomPoint = src;
        Player const* jumperPlayer = jumper && jumper->IsPlayer() ? static_cast<Player const*>(jumper) : nullptr;
        if (randomPoint.GetReachableRandomPointOnGround(jumperPlayer, distanceTo))
        {
            WorldPosition p = randomPoint;
            gx = p.getX();
            gy = p.getY();
            gz = p.getZ();
            ++attempts;
            if (attempts >= 100)
                break;

            // point is not reachable
            if (!CanWalkTo(src, p, jumper))
                continue;

            if (CanJumpTo(p, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom))
            {
                requiredSpeed = jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed;
                jumpPoints.push_back(p);
            }
            else
                continue;

            if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
            {
                jumper->SummonCreature(VISUAL_WAYPOINT, gx, gy, gz, 0, TEMPSUMMON_TIMED_DESPAWN, Milliseconds(10000));
            }
            ++successes;
            if (successes >= 10)
                break;
        }
    }

    if (!jumpPoints.empty())
    {
        WorldPosition closest = src.closestSq(jumpPoints);
        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            Creature* wpCreature = bot->SummonCreature(15631, closest.getX(), closest.getY(), closest.getZ(), closest.getO(), TEMPSUMMON_TIMED_DESPAWN, Milliseconds(2000));
            if (wpCreature)
                wpCreature->SetObjectScale(0.2f);
        }

        // recalculate to get landing and angle
        CanJumpTo(closest, dest, possibleLanding, jumpAngle, jumper, jumper->GetSpeedRate(MOVE_RUN) * sPlayerbotAIConfig.jumpHSpeed, distanceFrom);
        return closest;
    }

    sLog.outDetail("%s: GetPossibleJumpStartFor Failed to find jump point!", (jumper->GetName().c_str()));
    return WorldPosition();
}

bool AvoidEliteAction::Execute(Event& event)
{
    Unit* elite = AI_VALUE(Unit*, "dangerous elite");
    if (!elite)
        return false;

    // Straight away from the elite first, then fanning out to the sides.
    WorldPosition const from(elite);
    float const away = from.getAngleTo(WorldPosition(bot));
    float const stepYd = ai::ROAMING_ELITE_AVOID_YD + 15.0f;
    for (float turn : { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f })
    {
        float const x = from.getX() + stepYd * cos(away + turn);
        float const y = from.getY() + stepYd * sin(away + turn);
        float z = bot->GetPositionZ();
        if (SameLevelFloorHeight(bot->GetMap(), x, y, bot->GetPositionZ(), z) &&
            MoveTo(bot->GetMapId(), x, y, z, false, false, false, true))
            return true;
    }
    return false;
}

// #947 (liquid r2/r3): a running unit the reach action would not chase (ai::RunnerChaseNow, the reach action's own read; it answers Stop:
// a bot in the liquid itself is walked out by the reach action and keeps the target) is no pick, in the finish pick, the tank's own
// pick, the tank assist and the DPS tournaments alike: the reach action stops the bot at the edge and drops the order, and the next pick
// would take the same unit again, so a mob that hits the healer was never reached (and the tank built no threat on its other mobs). A bot
// already in position (ranged in range and sight, melee in melee range and sight) is not vetoed: the reach action does not move it, and
// it hits the unit across or at the edge of the pool. Terrain is read for a running unit only.
bool ai::RunnerNotPicked(PlayerbotAI* ai, Player* bot, Unit* unit)
{
    if (!ai || !bot || !unit || !AttackersValue::IsRunningMob(unit))
        return false;
    bool const inLos = bot->IsWithinLOSInMap(unit, LINEOFSIGHT_ALL_CHECKS);
    bool const inPosition = ai->IsRanged(bot)
        ? ai::RangedApproachInPosition(bot->GetDistance(unit), ai->GetRange("spell"), inLos)
        : (inLos && bot->IsWithinMeleeRange(unit));
    return ai::RunnerPickVetoed(inPosition, ai::RunnerChaseNow(bot, unit));
}
