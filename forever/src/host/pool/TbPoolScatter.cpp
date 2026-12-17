// The login scatter of a fresh pool bot and the scheduler's one-time correction of a misplaced pool bot: the
// level-fitting point pick and the teleport. Rules and marker are in runtime/PoolSpawnPolicy.h and
// host/pool/TbPoolSpawn.cpp.
#include "host/TbCoreGlue.h"
#include "host/pool/TbPoolScatter.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/pool/TbPoolDayRhythm.h"
#include "host/pool/TbPoolLineageStore.h"
#include "host/pool/TbPoolSpawn.h"

#include "Config.h"
#include "Log.h"
#include "Map.h"
#include "Player.h"
#include "Random.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/WorldPosition.h"
#include "playerbot/policy/rpg/ZoneMigratePolicy.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/PlayerbotAIStorage.h"
#include "runtime/PoolSpawnPolicy.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace TortoiseBots
{
namespace poolspawn
{
namespace
{
constexpr float kHostileTownRadiusYd = 120.0f;
constexpr float kPointSlackZ = 2.0f;
// A missed scatter is retried at this rate; the misplaced-zone sweep reads every bot this often.
constexpr std::int64_t kScatterRetryDelayMs = 60 * 1000;
constexpr std::int64_t kMisplacedCheckIntervalMs = 60 * 1000;
char const* const kKeyScatterMinLevel = "TortoiseBots.Pool.ScatterMinLevel";

std::uint32_t ScatterMinLevel()
{
    return NormalizeScatterMinLevel(sConfigMgr->GetIntDefault(kKeyScatterMinLevel, static_cast<int>(kScatterMinLevel), true));
}

std::int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Per-bot scatter bookkeeping for this server run: a scatter that missed is retried until it lands, and a bot that was
// moved once is not moved again by the sweep.
struct State
{
    std::unordered_map<std::uint32_t, std::int64_t> retryDueMs;
    std::unordered_map<std::uint32_t, std::int64_t> nextCheckMs;
    std::unordered_set<std::uint32_t> settled;
};

State& Store()
{
    static State state;
    return state;
}

// Fisher-Yates over the destination list; a walk of the whole shuffled list finds a fitting destination whenever one
// exists, which the old fixed number of random tries did not.
template <typename T>
void Shuffle(std::vector<T>& items)
{
    for (std::size_t left = items.size(); left > 1; --left)
        std::swap(items[left - 1], items[urand(0, static_cast<uint32>(left - 1))]);
}

// The point must stand on an overworld map with loaded terrain and navmesh, and its spawn Z must sit on the ground or
// water surface the core reports. A point that is stale, in the air or under the world is dropped rather than moving a
// bot there. loadMapAndVMap loads the navmesh tile; getTerrain then resolves the grid and the height.
bool IsUsablePoint(ai::WorldPosition const& point)
{
    if (!point.isOverworld() || !point.isValid() || !point.loadMapAndVMap(0))
        return false;

    if (!point.getTerrain())
        return false;

    // The position helpers answer the ground and the water-or-ground surface; the first is the floor the point must not
    // be under, the second the highest surface (water included) it must not be far above.
    float const groundZ = point.getGroundLevel();
    float const maxZ = point.getWaterLevel();
    return groundZ > INVALID_HEIGHT && maxZ > INVALID_HEIGHT &&
        point.getZ() >= groundZ && point.getZ() <= maxZ + kPointSlackZ;
}

// A point's zone is its parent area; a sub-zone's own id is the fallback when the client names no parent.
uint32 ZoneIdOf(AreaTableEntry const* area)
{
    return area->ParentAreaID ? area->ParentAreaID : area->ID;
}

// The travel chooser's own destination list, filtered and terrain-checked here. Every miss is fail-closed: `why` says
// what the last pass found, and the caller keeps the bot where it stands.
bool PickLevelFittingPoint(Player* bot, ai::WorldPosition& chosen, std::string& why)
{
    // OnLogin runs before BotMgr has built the bot's brain, so the snapshot carries the three facts the unfiltered
    // search reads instead of dereferencing an AI that is not there yet.
    ai::PlayerTravelInfo info(ai::WorldPosition(bot), bot->GetLevel(), bot->GetTeam());
    // `allMaps`: a bot that spawned on an island start (map 2991 has no destination and no portal path) must still be
    // able to reach a level-fitting zone on either continent.
    ai::DestinationList const destinations = sTravelMgr.GetDestinations(info,
        static_cast<uint32>(ai::TravelDestinationPurpose::GenericRpg), {}, false, 0.0f, true);
    if (destinations.empty())
    {
        why = "no generic role-play destination is loaded";
        return false;
    }

    ai::DestinationList order = destinations;
    Shuffle(order);

    std::int32_t const botLevel = static_cast<std::int32_t>(bot->GetLevel());
    bool terrainMiss = false;
    for (ai::TravelDestination* destination : order)
    {
        if (!destination)
            continue;

        std::vector<ai::WorldPosition*> const& points = destination->GetPoints();
        if (points.empty())
            continue;

        // A random start then every point once: no copy of the list, and no point is left untried.
        std::size_t const start = urand(0, static_cast<uint32>(points.size() - 1));
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            ai::WorldPosition* point = points[(start + i) % points.size()];
            if (!point || point->getAreaFlag() == 0)
                continue;
            AreaTableEntry const* area = point->GetArea();
            if (!area)
                continue;

            uint32 const zoneId = ZoneIdOf(area);
            if (sPlayerbotAIConfig.IsExcludedZone(zoneId) || sPlayerbotAIConfig.IsExcludedZone(area->ID))
                continue;
            if (!sPlayerbotAIConfig.allowIsolatedCustomStartingZones &&
                (PlayerbotAIConfig::IsIsolatedCustomZone(zoneId) || PlayerbotAIConfig::IsIsolatedCustomZone(area->ID)))
                continue;
            if (ai::IsNoLevellingZone(zoneId))
                continue;
            if (point->IsEnemyHomeZoneFor(info.GetTeam()))
                continue;
            // Never land a fresh bot among hostile town guards: it would wake up fighting the town.
            if (sPlayerbotAIConfig.avoidHostileTowns &&
                point->IsGuardedHostileTownFor(bot, kHostileTownRadiusYd, false))
                continue;

            std::int32_t areaLevel = 0;
            if (!sTravelMgr.TryGetValidatedAreaLevel(area->ID, areaLevel))
                continue;
            if (!ai::LevelFittingTeleportAllowsZone(areaLevel, botLevel, point->HasAreaFlag(AreaFlags::LinkedChat)))
                continue;

            if (!IsUsablePoint(*point))
            {
                terrainMiss = true;
                continue;
            }

            chosen = *point;
            return true;
        }
    }

    why = terrainMiss ? "every level-fitting destination point failed the terrain check"
                      : "no point in a level-fitting zone was valid";
    return false;
}

ai::Value<ai::TravelTarget*>* TravelTargetValue(PlayerbotAI* ai)
{
    if (!ai)
        return nullptr;
    return ai->GetAiObjectContext()->GetValue<ai::TravelTarget*>("travel target");
}

// A bot walking to a target is on a trip; the pool never teleports it away from one. WORK and COOLDOWN are stationary.
bool OnActiveTrip(PlayerbotAI* ai)
{
    ai::Value<ai::TravelTarget*>* const holder = TravelTargetValue(ai);
    if (!holder)
        return false;
    ai::TravelTarget* const target = holder->Get();
    if (!target)
        return false;
    ai::TravelStatus const status = target->GetStatus();
    return status == ai::TravelStatus::TRAVEL_STATUS_PREPARE ||
        status == ai::TravelStatus::TRAVEL_STATUS_READY ||
        status == ai::TravelStatus::TRAVEL_STATUS_TRAVEL;
}

// A target left behind would walk the bot straight back to the zone it was just moved out of.
void DropTravelTarget(PlayerbotAI* ai)
{
    ai::Value<ai::TravelTarget*>* const holder = TravelTargetValue(ai);
    if (!holder)
        return;
    ai::TravelTarget* const target = holder->Get();
    if (!target)
        return;
    sTravelMgr.SetNullTravelTarget(target);
    target->SetStatus(ai::TravelStatus::TRAVEL_STATUS_EXPIRED);
    target->SetExpireIn(1000);
}

bool MoveToLevelFittingZone(Player* bot, char const* kind)
{
    ai::WorldPosition chosen;
    std::string why;
    if (!PickLevelFittingPoint(bot, chosen, why))
    {
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: {} pool bot {} (level {}) stays at its position: {}", kind, bot->GetName(),
            bot->GetLevel(), why);
        return false;
    }

    WorldLocation const destination(chosen.getMapId(), chosen.getX(), chosen.getY(), chosen.getZ(), bot->GetOrientation());
    if (!bot->TeleportTo(destination, TELE_TO_NONE))
    {
        Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
            "TortoiseBots: {} pool bot {} (level {}) stays at its position: the core refused the teleport to "
            "map {} {:.1f} {:.1f} {:.1f}", kind, bot->GetName(), bot->GetLevel(), chosen.getMapId(), chosen.getX(),
            chosen.getY(), chosen.getZ());
        return false;
    }

    Log::instance()->OutMessage("tortoisebots", LOG_LEVEL_INFO,
        "TortoiseBots: {} pool bot {} (level {}) scattered to map {} {:.1f} {:.1f} {:.1f}", kind, bot->GetName(),
        bot->GetLevel(), chosen.getMapId(), chosen.getX(), chosen.getY(), chosen.getZ());
    return true;
}

// The one move a due scatter makes. False = the bot may not be moved right now; true = a move was attempted, whether it
// landed or not (the caller's per-pass budget counts the attempt).
bool AttemptScatter(Player* bot, bool fresh, std::int64_t now)
{
    std::uint32_t const key = static_cast<uint32>(bot->GetGUID().GetCounter());
    State& state = Store();

    // A retry runs after the brain is built: do not pull a bot out of a trip or an errand it started since login.
    if (!fresh)
    {
        PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(bot);
        if (!ai || OnActiveTrip(ai) || pool::dayrhythm::Busy(bot))
            return false;
    }

    bool const pool = BotMgr::Instance().IsPoolBot(bot->GetGUID());
    bool const hasMaster = !BotMgr::Instance().MasterOf(bot->GetGUID()).IsEmpty();
    bool const lineageAlt = pool::lineage::store::IsAlt(key);
    bool const pinned = sRandomBotFacade.IsPinnedBot(key);
    bool const headless = bot->GetSession() != nullptr && bot->GetSession()->IsBot();
    if (!ScatterFreshPoolBotAllowed(true, headless, pool, hasMaster, lineageAlt, bot->GetGroup() != nullptr,
            pinned, bot->IsAlive(), bot->IsInWorld(), bot->IsBeingTeleported(),
            sPlayerbotAIConfig.enableRandomTeleports, bot->GetLevel(), ScatterMinLevel())
        || bot->IsInCombat())
        return false;

    if (MoveToLevelFittingZone(bot, fresh ? "fresh" : "retried"))
    {
        state.settled.insert(key);
        state.retryDueMs.erase(key);
    }
    else
        state.retryDueMs[key] = now + kScatterRetryDelayMs;
    return true;
}
} // namespace

void ScatterFreshBot(Player* bot)
{
    if (!bot)
        return;

    std::uint32_t const key = static_cast<uint32>(bot->GetGUID().GetCounter());
    State& state = Store();
    bool const fresh = TakeFreshSpawnScatter(bot);
    if (state.settled.count(key))
    {
        state.retryDueMs.erase(key);
        return;
    }

    std::int64_t const now = NowMs();
    auto const due = state.retryDueMs.find(key);
    bool const retry = due != state.retryDueMs.end() && now >= due->second;
    if (!fresh && !retry)
        return;

    (void)AttemptScatter(bot, fresh, now);
}

bool ScatterSweepBot(Player* bot)
{
    if (!bot || !sPlayerbotAIConfig.enableRandomTeleports)
        return false;

    std::uint32_t const key = static_cast<uint32>(bot->GetGUID().GetCounter());
    State& state = Store();
    if (state.settled.count(key) || ClaimLifecycle::Instance().IsClaimed(key))
        return false;
    std::int64_t const now = NowMs();

    // The scatter this bot's login owed and missed comes first: retry it before the one-time misplaced-zone repair.
    auto const due = state.retryDueMs.find(key);
    if (due != state.retryDueMs.end() && now >= due->second)
    {
        state.retryDueMs[key] = now + kScatterRetryDelayMs;
        return AttemptScatter(bot, false, now);
    }

    auto& next = state.nextCheckMs[key];
    if (now < next)
        return false;
    next = now + kMisplacedCheckIntervalMs;

    if (!bot->IsInWorld() || bot->IsBeingTeleported() || !bot->IsAlive() || bot->IsInCombat())
        return false;
    Map* const map = bot->GetMap();
    if (!map || map->Instanceable() || bot->InBattleground() || bot->GetGroup() || bot->GetTransport())
        return false;

    PlayerbotAI* const ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return false;   // the brain is still building: another pass will see it

    std::int32_t zoneLevel = 0;
    if (std::uint32_t const zoneId = bot->GetZoneId())
        sTravelMgr.TryGetValidatedAreaLevel(zoneId, zoneLevel);
    bool const misplaced = PoolBotZoneMisplaced(zoneLevel, bot->GetLevel(), ai::WorldPosition(bot).isOverworld(),
        ScatterMinLevel());
    if (!misplaced)
        return false;

    bool const pool = BotMgr::Instance().IsPoolBot(bot->GetGUID());
    bool const hasMaster = !BotMgr::Instance().MasterOf(bot->GetGUID()).IsEmpty();
    bool const lineageAlt = pool::lineage::store::IsAlt(key);
    bool const pinned = sRandomBotFacade.IsPinnedBot(key);
    bool const headless = bot->GetSession() != nullptr && bot->GetSession()->IsBot();
    if (!MisplacedPoolBotMoveAllowed(sPlayerbotAIConfig.enableRandomTeleports, headless, pool, hasMaster, lineageAlt,
            pinned, bot->IsAlive(), bot->IsInWorld(), bot->IsBeingTeleported(), bot->IsInCombat(),
            pool::dayrhythm::Busy(bot), OnActiveTrip(ai), misplaced))
        return false;

    if (MoveToLevelFittingZone(bot, "misplaced"))
    {
        DropTravelTarget(ai);
        state.settled.insert(key);
    }
    return true;
}
} // namespace poolspawn
} // namespace TortoiseBots

#endif
