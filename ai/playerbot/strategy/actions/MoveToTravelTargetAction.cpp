
#include "playerbot/GroupMembers.h"
#include "playerbot/TaxiRouteGuard.h"
#include "playerbot/playerbot.h"
#include "MoveToTravelTargetAction.h"
#include "ChooseTravelTargetAction.h"
#include "TalkToQuestGiverAction.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomBotFacade.h"
#include "playerbot/TakerReachabilityCache.h"
#include "playerbot/ServerFacade.h"
#include "host/TbBehaviourStats.h"
#include "host/TbHostGuildOrderFarm.h"
#include "host/TbHostTaxi.h"
#include "host/TbHostTransport.h"
#include "playerbot/LootObjectStack.h"
#include "PathGenerator.h"
#include "playerbot/TravelMgr.h"
#include "host/travel/TbTravelNodeCore.h"
#include "playerbot/TravelRepickPolicy.h"
#include "playerbot/RouteReplayPolicy.h"
#include "playerbot/TravelLegChainPolicy.h"
#include "playerbot/policy/travel/TravelRoutePolicy.h"
#include "playerbot/policy/travel/FlightErrandPolicy.h"
#include "playerbot/policy/travel/BotPartyLeaderTravelPolicy.h"
#include "playerbot/policy/travel/OrderFocusPolicy.h"
#include "playerbot/policy/travel/MesaLiftPolicy.h"
#include "playerbot/strategy/values/BudgetValues.h"
#include "playerbot/strategy/values/FreeMoveValues.h"
#include "GuildOrderBuyAction.h"
#include "runtime/GuildOrderGiveUpPolicy.h"
#include "runtime/GuildOrderSourcesPolicy.h"
#include "runtime/GuildOrderStore.h"
#include "runtime/HireLifecycle.h"
#include "runtime/AltBotService.h"
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include "DB2Stores.h"
#include "Globals/ObjectMgr.h"
#include "MoveSplineInit.h"
#include "Transport.h"

using namespace ai;

bool StartLiftTestTrip(Player* bot, Player* requester, std::string const& destination)
{
    PlayerbotAI* botAI = PlayerbotAIStorage::Instance().GetAI(bot);
    return botAI && !botAI->HasRealPlayerMaster() &&
        botAI->DoSpecificAction("go", ai::Event("go", "travel " + destination, requester), true);
}

// Stuck-hand-in fallback (TrySettleUnreachableHandIn). Several bots on the live
// realm walked to a taker they could never reach - the Tower of Azora's Antonas
// Riftgaze, whose navmesh tile has no walkable route to the NPC; every bot stalls
// 18-29 yd away, at the same height, and none ever handed the quest in. Two
// signals settle such a trip, both scoped to a masterless pool bot with a
// finished, rewardable quest:
//
//   * one navmesh probe to the taker itself, the moment the trip comes within
//     range: no complete path to interaction distance means the hand-in is paid
//     now. The answer is shared process-wide (TakerReachabilityCache), so the
//     whole pool settles without each bot running its own query.
//   * the no-progress counters below (a failed move, or the same taker picked
//     again) as the fallback for a taker the probe still calls walkable.
static constexpr float AUTO_HAND_IN_RANGE = 100.0f;           // the bot is at the taker, only the last step fails
static constexpr uint32 AUTO_HAND_IN_FAILS = 3;               // failed moves/re-picks inside one episode
static constexpr time_t AUTO_HAND_IN_AGE = 90;                // seconds since the episode's first failed move
static constexpr time_t AUTO_HAND_IN_PATH_CHECK = 60;         // seconds between navmesh probes for one taker
static constexpr int32 AUTO_HAND_IN_EPISODE = 10 * MINUTE;    // no failed move for this long ends the episode
static constexpr int32 AUTO_HAND_IN_PARK = 30 * MINUTE;       // the quest's hand-in travel park, set when it fires

// The flight plan's node position is DBC data, not the NPC's spawn: a bot can
// stand at the flight master and be tens of yards from the node position
// (inside the tower, a different floor). Boarding is gated by the NPC
// interaction check, so this only has to be wide enough to cover the mismatch.
static constexpr float kFlightBoardNodeSlackYd = 40.0f;

// No-displacement watchdog: a move that reports success while the bot stands
// still (spline into geometry, collapsed shortcut) must fill the same failure
// budget a refused move does. Same anchor + window as the "move to loot"
// watchdog (MovementActions.cpp): a walking bot covers this in about a
// second, so only a bot that truly stands still ever trips it.
static constexpr float TRAVEL_NO_PROGRESS_RADIUS = 2.0f;  // yards
static constexpr time_t TRAVEL_NO_PROGRESS_TIMEOUT = 5;   // seconds

// The hand-in destination a travel target is currently carrying, when it is a
// taker trip a pool bot could hand in. nullptr for every other purpose.
static QuestTravelDestination* HandInTakerDestination(TravelTarget* target, std::string const& purpose)
{
    if (purpose != "quest")
        return nullptr;

    QuestTravelDestination* destination = dynamic_cast<QuestTravelDestination*>(target->GetDestination());
    if (!destination || destination->GetPurpose() != TravelDestinationPurpose::QuestTaker)
        return nullptr;

    return destination;
}

// The taker a hand-in trip keeps failing to reach, when the fallback may act on
// it: a masterless pool bot carrying a finished, rewardable quest, standing
// within range of the taker but not yet at interaction distance. nullptr for
// anything else, including a bot that has already reached the taker.
static Creature* StuckHandInTaker(PlayerbotAI* ai, uint32 questId, int32 takerEntry)
{
    if (takerEntry <= 0)
        return nullptr;

    Player* bot = ai->GetBot();

    // Pool bots with no real master only. A hired or player-commanded bot keeps the
    // normal hand-in: its master may be walking it to the taker.
    if (!sPlayerbotAIConfig.botQuestLogUpkeep || ai->HasActivePlayerMaster() || !sRandomBotFacade.IsRandomBot(bot))
        return nullptr;

    // Only a finished quest the bot can be paid for right now.
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest || bot->GetQuestStatus(questId) != QUEST_STATUS_COMPLETE || bot->GetQuestRewardStatus(questId) || !bot->CanRewardQuest(quest, false))
        return nullptr;

    Creature* taker = bot->FindNearestCreature((uint32)takerEntry, AUTO_HAND_IN_RANGE);
    if (!taker)
        return nullptr;

    // Reaching interaction distance disproves an earlier mark: the taker is
    // walkable to after all, so the whole pool may walk it again. (Bots only get
    // here on a live hand-in trip, so this is the one place a stale mark - a fixed
    // mesh, a moved spawn - can be retired early.)
    if (bot->GetDistance(taker) <= INTERACTION_DISTANCE)
    {
        TakerReachabilityCache::Instance().Clear(takerEntry);
        return nullptr;
    }

    return taker;
}

// One navmesh query to the taker's own position, the same query the movement
// generator makes. NOPATH is a hole in the mesh, and a partial path
// (INCOMPLETE) or a path that simply ends beyond interaction range both mean the
// bot can never talk to the NPC from ground it is able to stand on. When the
// query did not use the navmesh at all (a tile that is not loaded), it has
// nothing to say and the trip keeps its normal walk.
static bool TakerUnwalkable(Player* bot, Creature* taker)
{
    PathGenerator path(bot);
    WorldPosition::ExcludeSteepSlopes(path);
    path.CalculatePath(taker->GetPositionX(), taker->GetPositionY(), taker->GetPositionZ(), false);

    PathType const type = PathType(static_cast<uint32>(path.GetPathType()));
    if (type & PATHFIND_NOT_USING_PATH)
        return false;

    if (type & PATHFIND_NOPATH)
        return true;

    G3D::Vector3 const end = path.GetActualEndPosition();
    return taker->GetDistance(end.x, end.y, end.z) > INTERACTION_DISTANCE;
}

// Pay the quest out without a talk and stop the search from offering this taker
// again for a while. `reason` lands in the QuestAutoHandIn event.
bool MoveToTravelTargetAction::SettleUnreachableTakerHandIn(PlayerbotAI* ai, uint32 questId, int32 takerEntry, std::string const& reason)
{
    Player* bot = ai->GetBot();
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest)
        return false;

    // Park this quest's hand-in travel (per quest, not the whole purpose): the taker
    // is not walkable to, so the search must stop offering it. Read by
    // RequestQuestTravelTargetAction. The nearby-service hand-in does not read the
    // park, so a bot that does end up next to its taker is still paid normally.
    ai->GetAiObjectContext()->GetValue<time_t>("manual time", "no quest hand in until::" + std::to_string(questId))->Set(time(0) + AUTO_HAND_IN_PARK);

    Creature* taker = bot->FindNearestCreature((uint32)takerEntry, AUTO_HAND_IN_RANGE);
    if (!taker)
        return false;

    // Same reward path as a talk-in: the reward choice (best item for the class and
    // spec) and the core Player::RewardQuest call, which carries the XP, money and
    // reputation. Returns false when no reward was actually given.
    if (!TalkToQuestGiverAction::RewardFinishedQuest(ai, quest, taker))
        return false;

    sPlayerbotAIConfig.logEvent(ai, "QuestAutoHandIn", quest->GetLogTitle(),
        std::to_string(questId) + ":" + std::to_string(takerEntry) + ":" + reason);

    return true;
}

void MoveToTravelTargetAction::CountHandInNoProgress(PlayerbotAI* ai, uint32 questId, int32 takerEntry)
{
    if (!StuckHandInTaker(ai, questId, takerEntry))
        return;

    // Failure episode, keyed per quest: one unreachable taker cannot settle another
    // quest's hand-in, and a repeatable quest gets a fresh episode once a window
    // passes without a failed move. The value counts failed moves and re-picks,
    // the data holds the episode's first failure.
    Player* bot = ai->GetBot();
    std::string const key = "quest hand in fail::" + std::to_string(questId);
    uint32 const fails = sRandomBotFacade.GetValue(bot, key);
    std::string const sinceStr = sRandomBotFacade.GetData(bot->GetGUID().GetCounter(), key);
    time_t const since = sinceStr.empty() ? time(0) : static_cast<time_t>(std::strtoul(sinceStr.c_str(), nullptr, 10));
    sRandomBotFacade.SetValue(bot, key, fails + 1, std::to_string(since), AUTO_HAND_IN_EPISODE);
}

bool MoveToTravelTargetAction::TrySettleUnreachableHandIn(TravelTarget* target, std::string const& purpose)
{
    QuestTravelDestination* destination = HandInTakerDestination(target, purpose);
    if (!destination)
        return false;

    uint32 const questId = destination->GetQuestId();
    int32 const takerEntry = destination->GetEntry();

    Creature* taker = StuckHandInTaker(ai, questId, takerEntry);
    if (!taker)
        return false;

    time_t const now = time(0);
    Player* bot = ai->GetBot();

    // One navmesh probe answers the whole pool: the mark a previous probe left
    // settles this hand-in now, without touching the query.
    if (TakerReachabilityCache::Instance().IsUnreachable(takerEntry, now))
        return SettleUnreachableTakerHandIn(ai, questId, takerEntry, "nopath");

    // Otherwise probe once per bot per taker: a reachable taker must not be
    // queried every tick while the bot walks the last stretch to it.
    AiObjectContext* context = ai->GetAiObjectContext();
    std::string const probeKey = "taker navmesh probe::" + std::to_string(takerEntry);
    bool const probeDue = !context->HasValue("manual time", probeKey) ||
        context->GetValue<time_t>("manual time", probeKey)->Get() <= now - AUTO_HAND_IN_PATH_CHECK;

    if (probeDue)
    {
        context->GetValue<time_t>("manual time", probeKey)->Set(now);

        if (TakerUnwalkable(bot, taker))
        {
            TakerReachabilityCache::Instance().MarkUnreachable(takerEntry, now);
            return SettleUnreachableTakerHandIn(ai, questId, takerEntry, "nopath");
        }
    }

    // Fallback for a taker the probe called walkable (or has not probed yet):
    // three failed moves or re-picks without ever reaching interaction range.
    std::string const key = "quest hand in fail::" + std::to_string(questId);
    uint32 const fails = sRandomBotFacade.GetValue(bot, key);
    if (fails < AUTO_HAND_IN_FAILS)
        return false;

    std::string const sinceStr = sRandomBotFacade.GetData(bot->GetGUID().GetCounter(), key);
    time_t const since = sinceStr.empty() ? now : static_cast<time_t>(std::strtoul(sinceStr.c_str(), nullptr, 10));
    if (now - since < AUTO_HAND_IN_AGE)
        return false;

    return SettleUnreachableTakerHandIn(ai, questId, takerEntry, "unreachable");
}

// A service NPC inside its arrival radius counts as arrived, even when the
// walk point sits inside geometry (the Orgrimmar auctioneer stalls: the bot
// 5-8 yd out, path "incomplete"). Creature entries resolve by spawn lookup
// in the wide arrival radius; game-object mailboxes by entry; a
// destination with no NPC entry falls back to the destination point
// itself. Arrival flips the target to WORK so the service action runs.
bool MoveToTravelTargetAction::CheckServiceArrival(TravelTarget* target, std::string const& purpose)
{
    if (!target || !target->GetDestination())
        return false;
    if (!ServiceTripArrivalApplies(ServiceTripIsServicePurpose(purpose),
            static_cast<uint32>(target->GetDestination()->GetPurpose())))
        return false;

    int32 const entry = target->GetEntry();
    WorldPosition const location = *target->getPosition();

    if (entry == 0)
    {
        if (location.GetMapId() != bot->GetMapId())
            return false;
        if (WorldPosition(bot).distance(location) > SERVICE_TRIP_COUNTER_ARRIVAL_YD)
            return false;
        target->SetStatus(TravelStatus::TRAVEL_STATUS_WORK);
        return true;
    }

    if (entry > 0)
    {
        CreatureTemplate const* info = sObjectMgr->GetCreatureTemplate((uint32)entry);
        uint32 const flags = info ? info->npcflag : 0;
        float const arrival = ServiceTripArrivalRadius(flags);
        if (bot->FindNearestCreature((uint32)entry, arrival))
        {
            target->SetStatus(TravelStatus::TRAVEL_STATUS_WORK);
            return true;
        }
        return false;
    }

    if (bot->FindNearestGameObject((uint32)-entry, SERVICE_TRIP_COUNTER_ARRIVAL_YD))
    {
        target->SetStatus(TravelStatus::TRAVEL_STATUS_WORK);
        return true;
    }
    return false;
}

// Land on the navmesh, not on the npc's own spot: npcs on upper floors and
// balconies the mmaps never meshed (Stormwind trainers) left the bot above
// the mesh, where every path probe fails and the bot stood until rescued.
// Narrowest height window first, and the landing must walk back to the npc:
// with one 60 yd window the nearest poly under a Stormwind trainer was the
// mesh beneath the city, and 94 of 174 rescues (live 2026-10-09) landed
// there and failed every move again.
static bool FindRescueLanding(Player* bot, WorldPosition const& location, WorldPosition& landing)
{
    if (!location.isMmapLoaded(bot->GetInstanceId()))
        return false;
    for (float const height : { 5.0f, 15.0f, 30.0f, 60.0f })
    {
        WorldPosition candidate = location;
        if (!candidate.ClosestCorrectPoint(30.0f, height, bot->GetInstanceId()))
            continue;
        if (location.isPathTo(candidate.GetPathTo(location, bot), 10.0f, 10.0f))
        {
            landing = candidate;
            return true;
        }
    }
    return false;
}

// Rescue for a service trip at the drop threshold (IsMaxRetry): teleport to
// the exact destination point instead of dropping + parking. Same
// unwatched-either-end rule as the passive walk hop in MoveTo2, same map
// only (a walk hop stands in for a walk; cross-map never does), random
// masterless pool bot only, once per 30 min. The order-vendor leg is picked
// forced, so its pin is exempt here: the drop below unforces anyway and
// every re-pick re-forces. The rescue clears the move budget like a fresh
// pick so the next tick walks the last yards instead of dropping at once;
// the event makes it measurable.
bool MoveToTravelTargetAction::TryRescueServiceTrip(TravelTarget* target, std::string const& purpose)
{
    if (!target || !target->GetDestination())
        return false;
    if (!ServiceTripArrivalApplies(ServiceTripIsServicePurpose(purpose),
            static_cast<uint32>(target->GetDestination()->GetPurpose())))
        return false;
    if (!target->IsMaxRetry(true))
        return false;
    if (ai::TbTravelSuppressesRescueTeleport(target->IsTbPinned()))
        return false;
    if (target->IsForced() && !ai::ServiceTripRescueIgnoresForced(purpose))
        return false;

    WorldPosition location = *target->getPosition();
    if (location.GetMapId() != bot->GetMapId())
        return false;
    if (!bot->IsAlive() || bot->IsInCombat() || bot->IsInFlight() || bot->IsBeingTeleported())
        return false;
    if (ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot) || ai->IsFreeBotLeadingBotParty())
        return false;
    WorldPosition const botPos(bot);
    if (ai->HasPlayerNearby(botPos, sPlayerbotAIConfig.reactDistance) || ai->HasPlayerNearby(location, sPlayerbotAIConfig.reactDistance))
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();
    time_t const now = time(0);
    if (AI_VALUE2(time_t, "manual time", "service trip rescue") + SERVICE_TRIP_RESCUE_COOLDOWN_SEC > now)
        return false;

    WorldPosition landing;
    if (!FindRescueLanding(bot, location, landing))
        return false;
    location = landing;

    if (!bot->TeleportTo(location.GetMapId(), location.getX(), location.getY(), location.getZ(),
        WorldPosition(bot).GetAngleTo(location)))
        return false;

    SET_AI_VALUE2(time_t, "manual time", "service trip rescue", now);
    target->SetRetry(true, 0);
    sPlayerbotAIConfig.logEvent(ai, "ServiceTripTeleport", purpose,
        std::to_string((int32)WorldPosition(bot).distance(location)));
    return true;
}

// Stuck-travel teleport (AiPlayerbot.StuckTravelTeleport, default on),
// after mod-playerbots NewRpgBaseAction::MoveFarTo: a trip that has made no
// progress until the drop threshold (IsMaxRetry: six failed or no-progress
// moves) teleports to its destination instead of dropping. It closes the
// open-sea standstill: a pool bot swimming at sea level has no walkable mesh
// in reach, so the step, the mesh hop and the trap rescues all refuse, and
// every re-pick fails the same way until the long-stuck rescue (live
// 2026-10-11: 15 runs of 3+ min at z -2, about 102 bot-min). Masterless pool
// bots only (never a real master, an owned or a hired bot), same map, nobody
// watching either end, once per STUCK_TRAVEL_RESCUE_COOLDOWN_SEC per bot.
// Lands on the mesh next to the destination like the service rescue, or on
// the nearest route node within STUCK_TRAVEL_NODE_RANGE_YD of it.
static constexpr time_t STUCK_TRAVEL_RESCUE_COOLDOWN_SEC = 10 * MINUTE;
static constexpr float STUCK_TRAVEL_NODE_RANGE_YD = 200.0f;

bool MoveToTravelTargetAction::TryRescueStuckTravel(TravelTarget* target, std::string const& purpose)
{
    if (!sPlayerbotAIConfig.stuckTravelTeleport)
        return false;
    if (!target->IsMaxRetry(true) || target->IsForced() || ai::TbTravelSuppressesRescueTeleport(target->IsTbPinned()))
        return false;

    WorldPosition const location = *target->getPosition();
    if (location.GetMapId() != bot->GetMapId())
        return false;
    if (!bot->IsAlive() || bot->IsInCombat() || bot->InBattleground() || bot->IsInFlight() ||
        bot->IsBeingTeleported() || bot->GetTransport())
        return false;
    // Issue #872: an alt-bot gets the pool's same-map stuck recovery (C22).
    if (ai->HasRealPlayerMaster() ||
        (!TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()) &&
         (ai->IsOwnedBot() || !sRandomBotFacade.IsRandomBot(bot))) ||
        TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) ||
        ai->IsFreeBotLeadingBotParty())
        return false;
    WorldPosition const botPos(bot);
    bool const watched = ai->HasPlayerNearby(botPos, sPlayerbotAIConfig.reactDistance) ||
        ai->HasPlayerNearby(location, sPlayerbotAIConfig.reactDistance);
    bool botAirborne = false;
    if (watched && !bot->IsFlying())
    {
        if (Map* const map = bot->GetMap())
        {
            float const surface = map->GetWaterOrGroundLevel(bot->GetPhaseShift(),
                botPos.getX(), botPos.getY(), botPos.getZ());
            if (ai::StoredLegHangsInTheAir(botPos.getZ(), surface))
            {
                WorldPosition probe = botPos;
                bool const hasNavmeshFloor = probe.isMmapLoaded(bot->GetInstanceId()) &&
                    probe.ClosestCorrectPoint(2.0f, 3.0f, bot->GetInstanceId()) &&
                    std::fabs(probe.getZ() - botPos.getZ()) <= 3.0f;
                botAirborne = ai::DispatchPointHangsInTheAir(bot->IsFlying(), bot->GetTransport() != nullptr,
                    botPos.getZ(), surface, hasNavmeshFloor);
            }
        }
    }
    bool const blockedByWatch = ai::StuckTravelRescueWatched(watched, botAirborne);
    if (ai::WatchedRescueMayStep(blockedByWatch, target->IsForced()))
    {
        // A watched rescue refuses the teleport but the walk is unwatched:
        // stepping toward the target instead of returning silently keeps
        // the bot progressing (and logging) instead of freezing in place.
        if (TryStepTowardTarget(location))
        {
            target->SetRetry(true, 1);
            return true;
        }
        return false;
    }
    if (blockedByWatch)
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();
    time_t const now = time(0);
    if (AI_VALUE2(time_t, "manual time", "stuck travel rescue") + STUCK_TRAVEL_RESCUE_COOLDOWN_SEC > now)
        return false;

    WorldPosition landing;
    std::string landedOn = "mesh";
    if (!FindRescueLanding(bot, location, landing))
    {
        bool found = false;
        for (TravelNode* node : sTravelNodeMap.getNodes(location, STUCK_TRAVEL_NODE_RANGE_YD))
        {
            if (node->IsTransport())
                continue;
            landing = *node->getPosition();
            found = true;
            break;
        }
        if (!found || (!botAirborne && ai->HasPlayerNearby(landing, sPlayerbotAIConfig.reactDistance)))
            return false;
        landedOn = "node";
    }

    if (!bot->TeleportTo(landing.GetMapId(), landing.getX(), landing.getY(), landing.getZ(), botPos.GetAngleTo(landing)))
        return false;

    SET_AI_VALUE2(time_t, "manual time", "stuck travel rescue", now);
    target->SetRetry(true, 0);
    noProgressArmed = false;
    sPlayerbotAIConfig.logEvent(ai, "StuckTravelTeleport", purpose,
        std::to_string((int32)botPos.distance(landing)) + ":" + landedOn + ":" +
        std::to_string((int32)botPos.getZ()) + ">" + std::to_string((int32)location.getZ()));
    return true;
}

// Called once per target on its first failed move (retry 2) with the navmesh
// verdict. Bots with a real master, in a battleground or in combat are left
// alone, like the other rescues. A rescue that does not move the bot still
// resets the streak, so the next try needs three fresh failures. The
// streak lives in the facade value store, like "stuck keep count".
// Off-graph trap (no route node in walking reach, e.g. Lapidis Isle): hearth
// and repop keep the bot on the island when its graveyard is there (live
// 2026-10-09: every repop landed at the island graveyard and the bot walked
// back to the shore). A masterless pool bot nobody watches goes to the nearest
// route node instead, from where every route works.
bool MoveToTravelTargetAction::TeleportToNearestRouteNode()
{
    if (ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot) || ai->IsFreeBotLeadingBotParty() ||
        bot->IsBeingTeleported() || bot->IsInFlight())
        return false;
    WorldPosition const botPos(bot);
    if (ai->HasPlayerNearby(botPos, sPlayerbotAIConfig.reactDistance))
        return false;

    for (TravelNode* node : sTravelNodeMap.getNodes(botPos))
    {
        if (node->IsTransport())
            continue;
        WorldPosition const nodePos = *node->getPosition();
        // A node within 300 yd means a mesh pocket on a mapped continent
        // (Stormwind floors, live 2026-10-09: 88-127 yd), not an island: the
        // regular hearth/repop rescue handles those without a teleport.
        if (nodePos.distance(botPos) < 300.0f)
            return false;
        if (ai->HasPlayerNearby(nodePos, sPlayerbotAIConfig.reactDistance))
            return false;
        if (!bot->TeleportTo(nodePos.GetMapId(), nodePos.getX(), nodePos.getY(), nodePos.getZ(), botPos.GetAngleTo(nodePos)))
            return false;
        sPlayerbotAIConfig.logEvent(ai, "OffGraphTeleport", node->getName(), std::to_string((int32)nodePos.distance(botPos)));
        return true;
    }
    return false;
}

bool MoveToTravelTargetAction::TryRescueNoPathTrap(bool noPath, bool offGraph, std::string const& purpose)
{
    if (ai->HasRealPlayerMaster() || bot->InBattleground() || bot->IsInCombat() || !bot->IsAlive())
        return false;
    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
    if (travelTarget && ai::TbTravelSuppressesRescueTeleport(travelTarget->IsTbPinned()))
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();
    time_t const now = time(0);
    WorldPosition const botPos(bot);
    int32 streak = AI_VALUE2(int32, "manual int", "nopath trap streak");
    WorldPosition const anchor = AI_VALUE2(WorldPosition, "custom position", "nopath trap anchor");
    time_t const since = AI_VALUE2(time_t, "manual time", "nopath trap since");

    bool const nearAnchor = anchor.isValid() && botPos.GetMapId() == anchor.GetMapId() &&
        botPos.sqDistance2d(anchor) <= NOPATH_TRAP_RADIUS_YD * NOPATH_TRAP_RADIUS_YD;
    bool const sameFloor = !anchor.isValid() ||
        fabs(botPos.getZ() - anchor.getZ()) <= NOPATH_TRAP_FLOOR_Z_YD;
    int32 const next = NoPathTrapStreak(streak, noPath, nearAnchor, now - since > NOPATH_TRAP_WINDOW_SECONDS, sameFloor);
    if (noPath && next == 1)
    {
        SET_AI_VALUE2(WorldPosition, "custom position", "nopath trap anchor", botPos);
        SET_AI_VALUE2(time_t, "manual time", "nopath trap since", now);
    }
    SET_AI_VALUE2(int32, "manual int", "nopath trap streak", next);
    if (!IsNoPathTrapped(next))
        return false;

    SET_AI_VALUE2(int32, "manual int", "nopath trap streak", 0);
    sPlayerbotAIConfig.logEvent(ai, "NoPathTrapRescue", purpose, std::to_string(next));
    if (offGraph && TeleportToNearestRouteNode())
    {
        if (TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target"))
            sTravelMgr.SetNullTravelTarget(travelTarget);
        return true;
    }
    Event rescueEvent("travel nopath trapped");
    return ai->DoSpecificAction("unstuck", rescueEvent, true);
}

bool MoveToTravelTargetAction::TravelLegChainDue(PlayerbotAI* ai, Player* bot)
{
    // Pure walk legs chain early; the tail of our own swim leg that ends on a walk point chains its walk leg too
    // (below), so the bot steps out of the water without stopping. Combat moves re-target every turn and a dungeon or
    // grouped wait stands still by design.
    if (!bot || bot->IsInCombat() || bot->IsInFlight() || bot->IsFlying() ||
        bot->IsMounted() || bot->IsBeingTeleported() || bot->GetTransport() ||
        bot->InBattleground())
        return false;
    if (bot->GetMap() && bot->GetMap()->IsDungeon())
        return false;
    if (Group* group = bot->GetGroup())
        if (!group->IsLeader(bot->GetGUID()))
            return false;
    if (ai->GetState() == BotState::BOT_STATE_COMBAT)
        return false;

    // Chain only after a leg was successfully dispatched: a failed move (or
    // a path with fewer than 2 points) never chains, so the caller's retry
    // counting and target drop behave exactly as before.
    AiObjectContext* context = ai->GetAiObjectContext();
    LastMovement const& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (lastMove.moveFailReason != MOVE_FAIL_NONE)
        return false;
    if (lastMove.lastPath.GetPath().size() < 2)
        return false;
    for (PathNodePoint const& point : lastMove.lastPath.GetPath())
        if (!point.IsWalkable())
            return false;

    Movement::MoveSpline const& spline = *bot->movespline;
    if (!spline.Initialized() || spline.Finalized())
        return false;
    bool const ownLeg = lastMove.splineId != 0 && spline.GetId() == lastMove.splineId;
    if (!ownLeg || !lastMove.splineTravel)
        return false;
    // A leg that already ends at the travel destination must not chain: dispatching again would relaunch the
    // same final walk in the tail window instead of simply arriving.
    if (TravelTarget* target = AI_VALUE(TravelTarget*, "travel target"))
    {
        WorldPosition const& dest = *target->getPosition();
        G3D::Vector3 const& fin = spline.FinalDestination();
        float const dx = fin.x - dest.getX(), dy = fin.y - dest.getY(), dz = fin.z - dest.getZ();
        if (dest.GetMapId() == bot->GetMapId() && dx * dx + dy * dy + dz * dz < 1.0f)
            return false;
    }
    // Only the last fraction of our own swim leg whose end is a walk (shore/shallow) point chains its walk leg:
    // DispatchMovement takes over from the live swim spline just before it ends.
    if (bot->HasUnitMovementFlag(MOVEMENTFLAG_SWIMMING))
        return ai::SwimExitTailDue(bot, lastMove.splineId);
    if (bot->IsInWater() || bot->IsUnderWater())
        return false;
    // A short leg cannot chain: every new dispatch to the same destination would still have <= 1.5 s left, so the
    // action would chain again next turn (every ~100 ms) and replace the spline non-stop until arrival.
    if (spline.Duration() <= 2 * TRAVEL_LEG_CHAIN_REMAIN_MS)
        return false;
    return TravelLegChainDecide(ownLeg, spline.timeRemaining(), spline.Initialized(), spline.Finalized())
        == TravelLegChainVerdict::Chain;
}

bool MoveToTravelTargetAction::TravelMoveMadeNoProgress()
{
    time_t const now = time(0);
    LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");

    // A scheduled teleport-hop wait stands still by design: the bot jumped
    // forward and the next move goes out once the hop's travel time passes.
    if (lastMove.nextTeleport > now)
        return false;

    // A transport leg (boat/dock wait) stands still by design.
    for (PathNodePoint const& point : lastMove.lastPath.GetPath())
        if (point.type == PathNodeType::NODE_TRANSPORT)
            return false;

    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    float const dx = x - noProgressX;
    float const dy = y - noProgressY;
    bool const anchored = noProgressArmed &&
        dx * dx + dy * dy <= TRAVEL_NO_PROGRESS_RADIUS * TRAVEL_NO_PROGRESS_RADIUS;
    if (!anchored)
    {
        noProgressArmed = true;
        noProgressX = x;
        noProgressY = y;
        noProgressSince = now;
        return false;
    }

    if (now - noProgressSince < TRAVEL_NO_PROGRESS_TIMEOUT)
        return false;

    // Stood inside the radius for the whole window while moves kept
    // reporting success: count it and start a new window, so a continued
    // stand keeps filling the failure budget below.
    noProgressSince = now;
    return true;
}

// Flight plan: decided ONCE per travel target (item 5) in
// DecideFlightPlanForTarget below, stored on manual values, and only read
// (never recomputed) on travel ticks. Walk-to-master staging (item 4): when
// a plan exists the bot walks to the flight master as its intermediate move
// target until inside interaction range, then boards. All zone/level reads
// use the startup taxi-node zone cache (item 6) - no GetArea/vmap on ticks.
static bool ReadFlightPlan(PlayerbotAI* ai, uint32& fromNode, uint32& toNode)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    int32 from = AI_VALUE2(int32, "manual int", "flight from node");
    int32 to = AI_VALUE2(int32, "manual int", "flight to node");
    if (from <= 0 || to <= 0 || from == to)
        return false;
    fromNode = (uint32)from;
    toNode = (uint32)to;
    return true;
}

static void ClearFlightPlan(PlayerbotAI* ai)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    SET_AI_VALUE2(int32, "manual int", "flight from node", (int32)0);
    SET_AI_VALUE2(int32, "manual int", "flight to node", (int32)0);
    SET_AI_VALUE2(int32, "manual int", "flight board fail node", (int32)0);
}

// One live log line per plan when the staged boarding does not happen: the
// ticket gate and the walk can both stand still without saying why.
static void NoteFlightBoardFail(PlayerbotAI* ai, Player* bot, uint32 fromNode,
    WorldPosition const& botLocation, bool atMaster, char const* why)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    if (AI_VALUE2(int32, "manual int", "flight board fail node") == (int32)fromNode)
        return;
    SET_AI_VALUE2(int32, "manual int", "flight board fail node", (int32)fromNode);
    TaxiNodesEntry const* node = sTaxiNodesStore.LookupEntry(fromNode);
    float dist = -1.0f;
    if (node && node->ContinentID == botLocation.GetMapId())
    {
        float const dx = node->Pos.X - botLocation.getX();
        float const dy = node->Pos.Y - botLocation.getY();
        float const dz = node->Pos.Z - botLocation.getZ();
        dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    sLog.outString("[W9] flight-board-fail bot=%s node=%u dist=%d at_master=%d why=%s",
        bot->GetName().c_str(), fromNode, int32(dist >= 0.0f ? std::lround(dist) : -1),
        atMaster ? 1 : 0, why ? why : "");
}

// The evaluation behind DecideFlightPlanForTarget, without touching the
// stored plan: the farm planner asks it whether a zone's spot could be flown
// to before it offers the zone. Uses the startup taxi-node zone cache and
// validated area levels only - no WorldPosition::GetArea, no vmap load; the
// taxi graph route (one Dijkstra over its ~100 nodes) is read once per call,
// never on travel ticks.
bool ai::EvaluateFlightPlan(Player* bot, WorldPosition const& location, bool orderTrip, bool force,
    uint32_t& plannedFromNode, uint32_t& plannedToNode, float* routeYdOut, float* routeSecondsOut)
{
    plannedFromNode = 0;
    plannedToNode = 0;
    if (routeYdOut)
        *routeYdOut = -1.0f;
    if (routeSecondsOut)
        *routeSecondsOut = -1.0f;
    PlayerbotAI* ai = bot ? PlayerbotAIStorage::Instance().GetAI(bot) : nullptr;
    if (!ai)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();
    if (ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot) || ai->IsFreeBotLeadingBotParty())
        return false;
    if (!bot->IsAlive())
        return false;
    WorldPosition const botLocation(bot);
    float const tripDistance = botLocation.distance(location);
    if (tripDistance < ai::FLIGHT_TRANSPORT_MIN_TRIP_YD)
        return false;

    uint32 const teamIdx = bot->GetTeam() == ALLIANCE ? 1 : 0;

    // Board at the nearest node that actually carries this team's mount: the
    // plain nearest node can be the other faction's master at the same hub
    // (Flame Crest: the Horde node 76 yd away, no mount for an Alliance bot),
    // and a plan from it can never board. The plain answer is kept whenever
    // it is boardable, so only the unusable case grows a walk to the next
    // master; a map with no team master keeps the refusal code.
    uint32 fromNode = sObjectMgr->GetNearestTaxiNode(botLocation.getX(), botLocation.getY(),
        botLocation.getZ(), botLocation.GetMapId(), bot->GetTeam());
    TaxiNodesEntry const* fromEntry = fromNode ? sTaxiNodesStore.LookupEntry(fromNode) : nullptr;
    if (!fromEntry || !fromEntry->MountCreatureID[teamIdx])
    {
        uint32 const boardable = tbhost::taxi::NearestBoardingNode(bot, botLocation.GetMapId(),
            botLocation.getX(), botLocation.getY(), botLocation.getZ());
        if (boardable)
        {
            fromNode = boardable;
            fromEntry = sTaxiNodesStore.LookupEntry(fromNode);
        }
    }

    // An order trip farms where its order says, however low the zone: the
    // source planner already vetted the ground, so the leisure outgrown rule
    // does not veto flying there.

    // A flight leg may only land on a node the bot knows. The nearest node to
    // the destination is often one it has never visited; the nearest KNOWN
    // node is what a player would fly to and walk the rest. When none is
    // known the plain nearest node is kept for the refusal code alone. An
    // order trip lands at a node whose remaining walk is clear of hostile
    // town guards where there is one: the closest node can sit beyond an
    // enemy camp the bot would then walk through.
    uint32 const destNearestNode = sObjectMgr->GetNearestTaxiNode(location.getX(), location.getY(),
        location.getZ(), location.GetMapId(), bot->GetTeam());
    uint32 toNode = orderTrip
        ? tbhost::taxi::NearestKnownNodeAvoidingTowns(bot, location.GetMapId(), location.getX(),
            location.getY(), location.getZ())
        : 0;
    if (!toNode)
        toNode = tbhost::taxi::NearestKnownNode(bot, location.GetMapId(), location.getX(),
            location.getY(), location.getZ());
    if (!toNode)
        toNode = destNearestNode;
    TaxiNodesEntry const* toEntry = toNode ? sTaxiNodesStore.LookupEntry(toNode) : nullptr;

    // The route the core's own ActivateTaxi handler boards: multi-hop through
    // any node, as long as the destination is known. Its fare is the sum of
    // the edges' prices.
    std::vector<uint32_t> const route = tbhost::taxi::NodeRoute(bot, fromNode, toNode);
    uint32 fare = 0;
    for (size_t i = 1; i < route.size(); ++i)
    {
        uint32 pathId = 0;
        uint32 cost = 0;
        sObjectMgr->GetTaxiPath(route[i - 1], route[i], pathId, cost);
        fare += cost;
    }

    // The plan's cost signal for a zone reached by air: walk to the master,
    // the boarded route's legs, then the landing walk. Same yards as the
    // graph's walk route, so the planner compares the journeys it can take.
    float flightYd = -1.0f;
    float taxiLegsYd = 0.0f;
    if (fromEntry)
    {
        flightYd = botLocation.distance(
            WorldPosition(fromEntry->ContinentID, fromEntry->Pos.X, fromEntry->Pos.Y, fromEntry->Pos.Z));
        for (size_t i = 1; i < route.size(); ++i)
        {
            TaxiNodesEntry const* legFrom = sTaxiNodesStore.LookupEntry(route[i - 1]);
            TaxiNodesEntry const* legTo = sTaxiNodesStore.LookupEntry(route[i]);
            if (!legFrom || !legTo)
                continue;
            float const legYd = WorldPosition(legFrom->ContinentID, legFrom->Pos.X, legFrom->Pos.Y,
                legFrom->Pos.Z).distance(WorldPosition(legTo->ContinentID, legTo->Pos.X, legTo->Pos.Y,
                    legTo->Pos.Z));
            flightYd += legYd;
            taxiLegsYd += legYd;
        }
        if (toEntry)
            flightYd += WorldPosition(toEntry->ContinentID, toEntry->Pos.X, toEntry->Pos.Y, toEntry->Pos.Z)
                .distance(location);
    }

    // Zone ids AND area levels both come from startup caches: the node-zone
    // cache (DBC node -> zone, built from loaded terrain at startup) and the
    // validated zone-level table. No WorldPosition::GetArea, no vmap load.
    uint32 const destZoneId = toNode ? sTravelMgr.GetTaxiNodeZoneId(toNode) : 0;
    int32 destAreaLevel = 0;
    bool const destZoneLevel = destZoneId &&
        sTravelMgr.TryGetValidatedAreaLevel(destZoneId, destAreaLevel) && destAreaLevel > 0;
    AreaTableEntry const* destZone = destZoneId ? sAreaTableStore.LookupEntry(destZoneId) : nullptr;
    bool const destZoneIsCapital = destZone && (destZone->Flags[0] & uint32(AreaFlags::LinkedChat)) != 0;
    // Bot's own tile is always resident (the bot stands on it): no vmap load.
    bool const botInCapital = botLocation.HasAreaFlag(AreaFlags::LinkedChat);

    ai::FlightPlanFacts facts;
    facts.boardingMaster = fromNode && fromEntry && fromEntry->MountCreatureID[teamIdx] &&
        fromEntry->ContinentID == botLocation.GetMapId();
    facts.destinationNode = toNode && toEntry && toNode != fromNode && toEntry->MountCreatureID[teamIdx];
    facts.destinationKnown = toNode && bot->m_taxi.IsTaximaskNodeKnown(toNode);
    facts.route = route.size() >= 2;
    facts.destinationUsable = destZoneLevel &&
        ai::FlightTransportDestinationUsable(bot->GetLevel(), botInCapital, destAreaLevel, destZoneIsCapital,
            orderTrip);
    // The leg has to save a long walk over walking straight there: the walk
    // to the master is a detour, so it comes off the saved distance.
    float walkToMasterYd = tripDistance;
    if (fromEntry)
        walkToMasterYd = botLocation.distance(
            WorldPosition(fromEntry->ContinentID, fromEntry->Pos.X, fromEntry->Pos.Y, fromEntry->Pos.Z));
    float const walkFromTakeoffYd = std::max(0.0f, tripDistance - walkToMasterYd);
    facts.legWorthwhile = toEntry && ai::FlightTransportLegWorthwhile(tripDistance, walkFromTakeoffYd,
        WorldPosition(toEntry->ContinentID, toEntry->Pos.X, toEntry->Pos.Y, toEntry->Pos.Z).distance(location));
    uint32 const trainerReserve = AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::spells);
    facts.affordable = ai::FlightTransportAffordable(bot->GetMoney(), fare, trainerReserve);
    facts.forced = force;

    if (!ai::DecideFlightTransportPlan(facts).planned)
        return false;

    if (routeYdOut)
        *routeYdOut = flightYd;
    if (routeSecondsOut)
    {
        // The two walk legs at run speed; the boarded legs at the travel
        // layer's taxi route cost, the same value its flight edges use.
        float const landingYd = toEntry
            ? WorldPosition(toEntry->ContinentID, toEntry->Pos.X, toEntry->Pos.Y, toEntry->Pos.Z)
                .distance(location)
            : 0.0f;
        *routeSecondsOut = (walkToMasterYd + landingYd) / std::max(1.0f, bot->GetSpeed(MOVE_RUN)) +
            ai::GetTaxiRouteCost(taxiLegsYd);
    }
    plannedFromNode = fromNode;
    plannedToNode = toNode;
    return true;
}

// Decide-once evaluation for the CURRENT travel target. Called exactly when
// a new target is set (ChooseTravelTargetAction::setNewTarget), never on
// travel ticks. Stores the verdict on manual values; the farm planner's
// EvaluateFlightPlan above runs the same facts without a target or storage.
bool ai::DecideFlightPlanForTarget(PlayerbotAI* ai, Player* bot, TravelTarget const* target, bool force)
{
    if (!ai)
        return false;
    AiObjectContext* context = ai->GetAiObjectContext();
    ClearFlightPlan(ai);
    if (!bot || !target || !target->getPosition())
        return false;
    // An order trip farms where its order says, however low the zone: the
    // source planner already vetted the ground, so the leisure outgrown rule
    // does not veto flying there.
    bool const orderTrip =
        AI_VALUE2(std::string, "manual string", "future travel purpose") == "guild order";
    uint32_t fromNode = 0;
    uint32_t toNode = 0;
    if (!EvaluateFlightPlan(bot, *target->getPosition(), orderTrip, force, fromNode, toNode))
        return false;
    SET_AI_VALUE2(int32, "manual int", "flight from node", (int32)fromNode);
    SET_AI_VALUE2(int32, "manual int", "flight to node", (int32)toNode);
    return true;
}

static bool TryBoardFlightToTarget(PlayerbotAI* ai, Player* bot, TravelTarget* target,
    WorldPosition const& botLocation, WorldPosition const& location)
{
    AiObjectContext* context = ai->GetAiObjectContext();
    if (ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot))
        return false;
    if (ai->IsFreeBotLeadingBotParty())
    {
        ClearFlightPlan(ai);
        return false;
    }
    if (!bot->IsAlive() || bot->IsInCombat())
        return false;
    if (bot->IsInFlight() || bot->IsBeingTeleported())
        return false;
    if (!target || !target->getPosition())
        return false;

    // Decide-once: read the stored plan, never recompute.
    uint32 fromNode = 0;
    uint32 toNode = 0;
    if (!ReadFlightPlan(ai, fromNode, toNode))
        return false;

    TaxiNodesEntry const* fromEntry = sTaxiNodesStore.LookupEntry(fromNode);
    TaxiNodesEntry const* toEntry = sTaxiNodesStore.LookupEntry(toNode);
    if (!fromEntry || !toEntry)
    {
        ClearFlightPlan(ai);
        return false;
    }
    if (!bot->m_taxi.IsTaximaskNodeKnown(toNode))
    {
        ClearFlightPlan(ai);
        return false;
    }
    // The plan names the destination; the core builds the complete route
    // (multi-hop through any node). Refuse a route with a repaired path.
    std::vector<uint32_t> const route = tbhost::taxi::NodeRoute(bot, fromNode, toNode);
    if (route.size() < 2 || !ai::BotTaxiRouteAllowed(route))
    {
        ClearFlightPlan(ai);
        return false;
    }

    WorldPosition const masterPos(fromEntry->ContinentID, fromEntry->Pos.X, fromEntry->Pos.Y, fromEntry->Pos.Z);
    if (masterPos.GetMapId() != botLocation.GetMapId())
    {
        ClearFlightPlan(ai);
        return false;
    }

    // Board only with a usable flight master beside the bot. The plan's node
    // position comes from the DBC and can sit well inside the tower or on a
    // different height than the NPC the bot talks to, so the node distance is
    // only a sanity gate: GetNPCIfCanInteractWith below still enforces the
    // core's own interaction range, and Learn/Fly refuse an unreachable
    // master. At 5 yd (INTERACTION_DISTANCE) a bot standing at the master in
    // the tower never boarded at all (Doric: 80 minutes at one).
    if (botLocation.distance(masterPos) > kFlightBoardNodeSlackYd)
    {
        NoteFlightBoardFail(ai, bot, fromNode, botLocation, false, "node-far");
        return false;
    }

    std::list<ObjectGuid> npcs = AI_VALUE(std::list<ObjectGuid>, "nearest npcs");
    Creature* flightMaster = nullptr;
    for (ObjectGuid guid : npcs)
    {
        flightMaster = bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_FLIGHTMASTER, UNIT_NPC_FLAG_2_NONE);
        if (flightMaster)
            break;
    }
    if (!flightMaster)
    {
        NoteFlightBoardFail(ai, bot, fromNode, botLocation, false, "no-master");
        return false;
    }
    if (tbhost::taxi::NodeOfFlightMaster(bot, flightMaster) != fromNode)
    {
        // The plan was staged at a node this master does not serve (a shared
        // hub's other-faction master): boarding would learn the wrong node.
        NoteFlightBoardFail(ai, bot, fromNode, botLocation, true, "wrong-node");
        return false;
    }

    ai->RemoveShapeshift();
    ai->Unmount();
    // Learn the master's own node (the one the bot stands at) and board the
    // core's own ActivateTaxi handler, which pays the fare and flies the
    // complete route; never instant flight or a teleport.
    tbhost::taxi::Learn(bot, flightMaster);
    std::string failCode;
    if (!tbhost::taxi::Fly(bot, flightMaster, toNode, &failCode))
    {
        NoteFlightBoardFail(ai, bot, fromNode, botLocation, true, failCode.c_str());
        ClearFlightPlan(ai);
        return false;
    }
    ai::BotInstantFlightFinish(bot, route);

    sPlayerbotAIConfig.logEvent(ai, "TaxiFlight", fromEntry->Name[LOCALE_enUS], toEntry->Name[LOCALE_enUS]);
    bool const counted = !ai->HasActivePlayerMaster() && !bot->InBattleground();
    tbhost::behaviour::NoteTrip(counted, tbhost::behaviour::TFlight);
    ClearFlightPlan(ai);
    return true;
}

// A pool bot whose travel move found no route used to stand and drop the
// target (44% of move failures were nopath, live 2026-10-09). Two cheap steps
// instead, like mod-playerbots NewRpgBaseAction::MoveFarTo:
//  - standing off the walkable mesh (water, under a city, a balcony): hop to
//    the nearest walkable spot within 15 yd;
//  - otherwise walk to a reachable point in the cone toward the target that
//    ends at least 5 yd closer, and try again from there. Every step must
//    close the gap, so the walk cannot loop.
bool MoveToTravelTargetAction::TryStepTowardTarget(WorldPosition const& location)
{
    if (ai->HasRealPlayerMaster() || !sRandomBotFacade.IsFreeBot(bot) || bot->InBattleground() ||
        bot->IsInCombat() || !bot->IsAlive() || bot->IsInFlight() || bot->GetTransport() ||
        location.GetMapId() != bot->GetMapId())
        return false;

    WorldPosition const botPos(bot);
    if (!botPos.isMmapLoaded(bot->GetInstanceId()))
        return false;

    WorldPosition onMesh = botPos;
    if (!onMesh.ClosestCorrectPoint(2.0f, 3.0f, bot->GetInstanceId()))
    {
        WorldPosition hop = botPos;
        if (!hop.ClosestCorrectPoint(15.0f, 10.0f, bot->GetInstanceId()))
            return false;
        // A dock, pier or other off-mesh footing answers the same corrected point every tick. Hopping there
        // again teleports nowhere and clears the move budget, so the travel target never drops: refuse the
        // repeat and let the failed moves accumulate (#1152, Rageie at Rut'theran).
        time_t const now = time(nullptr);
        if (ai::MeshHopRepeats(lastHopX, lastHopY, lastHopZ, lastHopAt, hop.getX(), hop.getY(), hop.getZ(), now))
            return false;
        TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");
        if (travelTarget && ai::TbTravelSuppressesRescueTeleport(travelTarget->IsTbPinned()))
            return false;
        if (!ai->HasPlayerNearby(botPos, sPlayerbotAIConfig.reactDistance) &&
            bot->TeleportTo(hop.GetMapId(), hop.getX(), hop.getY(), hop.getZ(), bot->GetOrientation()))
        {
            lastHopX = hop.getX();
            lastHopY = hop.getY();
            lastHopZ = hop.getZ();
            lastHopAt = now;
            sPlayerbotAIConfig.logEvent(ai, "TravelMeshHop", std::to_string((int32)botPos.distance(hop)), "");
            return true;
        }
        return false;
    }

    float const gap = botPos.distance(location);
    float const baseAngle = botPos.getAngleTo(location);
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        float const angle = baseAngle + (rand_norm() - 0.5f) * M_PI_F;
        float const reach = std::min(gap, 40.0f + rand_norm() * 40.0f);
        WorldPosition stone(bot->GetMapId(), botPos.getX() + cos(angle) * reach, botPos.getY() + sin(angle) * reach, botPos.getZ());
        if (!stone.ClosestCorrectPoint(10.0f, 30.0f, bot->GetInstanceId()))
            continue;
        std::vector<WorldPosition> path = botPos.GetPathTo(stone, bot);
        if (path.size() < 2)
            continue;
        WorldPosition const end = path.back();
        if (end.distance(location) + 5.0f >= gap)
            continue;

        // The stone is navmesh-verified (ClosestCorrectPoint + a 2-point
        // route); WalkChecked re-proves the launch in the core with steep
        // slopes excluded, so a NOPATH/shortcut still refuses.
        if (!WalkChecked(end))
            continue;
        // WalkChecked waits for the reach (capped at a few seconds); the walk
        // itself may take longer.
        return true;
    }
    return false;
}

// Lift rides are for masterless pool bots and autonomous alt-bots
// (issue #872, the pool's same-map stuck recovery C22), never hired ones, and
// only when the bot is free to move.
static bool MayRideLift(PlayerbotAI* ai, Player* bot)
{
    AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    TravelTarget* travelTarget = context ? context->GetValue<TravelTarget*>("travel target")->Get() : nullptr;
    if (ai::TbTravelAllowsLift(travelTarget && travelTarget->IsTbPinned(),
            bot->IsAlive(), bot->IsInCombat(), bot->IsInFlight(), bot->IsBeingTeleported(), bot->GetTransport() != nullptr))
        return true;
    // Every bot that walks a travel leg rides: pool, alt, free, hired and player-led bots alike.
    // Limited to some kinds of bot, the rest walked off the Ruins toward an Undercity errand and
    // slid or hopped down the hub instead (a bot following its master boards with him instead,
    // MovementAction::FollowOnTransport).
    return !(!bot->IsAlive() || bot->IsInCombat() || bot->IsInFlight() || bot->IsBeingTeleported() || bot->GetTransport());
}

static std::string LiftLogPos(WorldPosition const& pos)
{
    return std::to_string((int32)pos.getX()) + " " + std::to_string((int32)pos.getY()) + " " + std::to_string((int32)pos.getZ());
}

// Undercity doors animate with their cabins. Only the frame is used, as the fixed piece of the shaft the bot waits
// beside: the opening times belong to the client's animation and are not worth a second table here.
static uint32 MesaLiftDoorEntry(ai::LiftCar const& car, bool top)
{
    switch (car.entry)
    {
        case 20649: return top ? 20650 : 20651;
        case 20652: return top ? 20653 : 20654;
        case 20655: return top ? 20656 : 20657;
        default: return 0;
    }
}

// A type-11 lift's server object has no stop flag to trust: the animation is the client's, and the module's animation
// table would be a second copy of the same timing to drift from. A platform whose height has not changed for 300 ms is
// parked, on any car and any lift. The state is the action's, one sample per pass.
static bool LiftPlatformStopped(float z, uint32 now, float& lastZ, bool& sampled, uint32& stableMs, uint32& sampledAtMs)
{
    uint32 const dt = sampledAtMs ? now - sampledAtMs : 0;
    sampledAtMs = now ? now : 1;
    // A sample older than a second is stale: the car may have moved away and back while no pass ran, so an unchanged
    // height over the gap proves nothing about being parked now.
    if (sampled && dt <= 1000 && std::fabs(z - lastZ) <= 0.05f)
        stableMs += dt;
    else
    {
        lastZ = z;
        sampled = true;
        stableMs = 0;
    }
    return stableMs >= 300;
}

// `staged` puts the walk on the shaft.
bool MoveToTravelTargetAction::TryMesaLift(WorldPosition const& location, float& x, float& y, float& z, bool& staged)
{
    // Zones only matter for the zone lifts; look the goal's up only then.
    uint32 const botZone = bot->GetZoneId();
    uint32 goalZone = 0;
    if (botZone == ai::kBarrensZone || botZone == ai::kThousandNeedlesZone)
        if (AreaTableEntry const* area = location.GetArea())
            goalZone = area->ParentAreaID ? area->ParentAreaID : area->ID;
    ai::MesaLiftPick const pick = ai::MesaLiftFor(bot->GetMapId(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), botZone,
        location.GetMapId(), location.getX(), location.getY(), location.getZ(), goalZone);
    if (pick.dir == ai::MesaLiftDir::None || !MayRideLift(ai, bot))
        return false;

    bool const fromTop = pick.dir == ai::MesaLiftDir::Down;
    uint32 const now = WorldTimer::getMSTime();
    // The shaft nearest the bot, kept once picked: re-picking walked the bot back and forth between the two shafts.
    if (waitLift != pick.lift || waitFromTop != fromTop)
    {
        waitLift = pick.lift;
        waitFromTop = fromTop;
        waitCar = ai::NearestLiftCar(*pick.lift, bot->GetPositionX(), bot->GetPositionY());
        // urand takes unsigned bounds: 0..300 hundredths, shifted to a yard and a half either way.
        waitOffsetX = float(urand(0, 300)) / 100.0f - 1.5f;
        waitOffsetY = float(urand(0, 300)) / 100.0f - 1.5f;
        platformSampled = false;
        platformStableMs = 0;
        platformSampleMs = 0;
    }
    int const carIndex = waitCar;
    ai::LiftCar const& car = pick.lift->cars[carIndex];
    float const levelZ = ai::LiftLevelZ(car, fromTop);
    WorldPosition stop(bot->GetMapId(), car.x, car.y, levelZ);
    if (uint32 const entry = MesaLiftDoorEntry(car, fromTop))
        if (GameObject const* gate = bot->FindNearestGameObject(entry, 40.0f))
        {
            Position const& frame = gate->GetStationaryPosition();
            float const dx = frame.GetPositionX() - car.x;
            float const dy = frame.GetPositionY() - car.y;
            float const length = std::hypot(dx, dy);
            if (length > 0.0f)
                stop = WorldPosition(bot->GetMapId(), frame.GetPositionX() + 2.0f * dx / length,
                    frame.GetPositionY() + 2.0f * dy / length, stop.getZ());
        }
    // A player waits near the shaft, a step before or past it, not squared on one tile.
    stop = WorldPosition(bot->GetMapId(), stop.getX() + waitOffsetX, stop.getY() + waitOffsetY, stop.getZ());
    if (stop.isMmapLoaded(bot->GetInstanceId()))
        stop.ClosestCorrectPoint(8.0f, 6.0f, bot->GetInstanceId());

    staged = true;
    WorldPosition const botPos(bot);
    GameObject* carObject = nullptr;
    bool const nativePassengers = pick.lift->nativePassengers;

    if (nativePassengers)
    {
        // The core carries the passenger, so there is no step to walk onto a moving deck: the bot waits on the landing
        // (the shaft's foot) and boards when the platform stands parked at this landing's level, then walks inside
        // it on the platform's frame. No deck sample: a lift's collision is not reliable enough to raycast.
        if (botPos.sqDistance2d(stop) > 4.0f || std::fabs(botPos.getZ() - stop.getZ()) > 6.0f)
        {
            x = stop.getX();
            y = stop.getY();
            z = stop.getZ();
            return false;
        }
        // Waiting for the car is done on foot: no mount on the landing or the deck, whatever brought the bot here mounted.
        ai->Unmount();
        carObject = bot->FindNearestGameObject(car.entry, 150.0f);
        if (!carObject)
        {
            SetDuration(500);
            return true;
        }
        float const deckZ = carObject->GetPositionZ();
        bool const stopped = LiftPlatformStopped(deckZ, now, platformZ, platformSampled, platformStableMs, platformSampleMs);
        // The deck is compared to the landing's level, not to the bot's feet: the landing floor can sit below the
        // parked deck, and waiting for the bot's own height held boarding forever.
        if (!stopped || std::fabs(deckZ - levelZ) > 1.5f)
        {
            SetDuration(250);
            return true;
        }
        noProgressArmed = false;
        ai->StopMoving();
        // A follower's follow generator would walk the bot off the car a tick later: drop every generator before the
        // attach, so the only spline that runs is the one below.
        bot->GetMotionMaster()->Clear();
        bot->GetMotionMaster()->MoveIdle();
        if (!tbhost::ride::AttachPassengerOnLift(bot, carObject, /*clampToCabin=*/false))
        {
            SetDuration(500);
            return true;
        }
        // The deck has no server collision, so the bot cannot walk onto it before boarding: it is attached where it
        // stands (no snap) and this walk carries it from the landing into the cabin. A spline launched on a passenger
        // is a transport-frame spline (Unit::UpdateSplinePosition writes the local offset back), so the rider really
        // walks and stays carried.
        {
            Position const entry = bot->m_movementInfo.transport.pos;
            // A ring around the middle, well clear of the rim: 0.15 to 0.55 yd out, sixteen directions, so a full lift
            // looks like the players' own spread without anyone standing at the edge.
            constexpr float kSides = 0.39269908f;
            float const angle = float(urand(0, 15)) * kSides;
            float const radius = 0.15f + 0.1f * float(urand(0, 4));
            Position const cabin(radius * std::cos(angle), radius * std::sin(angle), entry.GetPositionZ(),
                entry.GetOrientation());
            if (cabin.GetExactDist2d(&entry) >= 0.1f)
                // The speed a player has holding forward (the run speed, not the walk toggle): the whole boarding and
                // step-off uses it, so the bot moves at its normal pace on the lift.
                bot->GetMotionMaster()->LaunchMoveSpline([cabin](Movement::MoveSplineInit& init)
                {
                    init.DisableTransportPathTransformations();
                    init.MoveTo(cabin.GetPositionX(), cabin.GetPositionY(), cabin.GetPositionZ(), false, true);
                    init.SetWalk(false);
                });
        }

        rideLift = pick.lift;
        rideMapId = bot->GetMapId();
        rideCar = carIndex;
        waitLift = nullptr;
        rideToTop = !fromTop;
        rideCarGuid = carObject->GetGUID();
        rideGoal = location;
        rideBoardZ = deckZ;
        rideBoardMs = now;
        rideLostMs = 0;
        sPlayerbotAIConfig.logEvent(ai, "MesaLift", pick.lift->name, std::string(fromTop ? "board-down:" : "board-up:") +
            std::to_string(carIndex) + ":" + LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(location));
        SetDuration(250);
        return true;
    }

    // The other lifts (nativePassengers off): the core moves no passenger, so the module rides the bot along the animation.
    uint32 const parkedLeft = ai::LiftParkedLeft(car, now, fromTop);
    float const step = std::hypot(bot->GetPositionX() - car.x, bot->GetPositionY() - car.y);
    uint32 const walkMs = step > 1.5f ? uint32(step / std::max(bot->GetSpeed(MOVE_RUN), 1.0f) * 1000.0f) + 300 : 0;
    bool const walkedOntoCar = parkedLeft >= walkMs + 1000 && walkMs > 0 &&
        WalkChecked(WorldPosition(bot->GetMapId(), car.x, car.y, car.z + ai::LiftCarOffset(car, now)));
    switch (ai::DecideLiftBoard(parkedLeft, walkMs, walkedOntoCar, botPos.sqDistance2d(stop)))
    {
        case ai::LiftBoardAction::Wait:
        {
            uint32 const wait = parkedLeft ? parkedLeft : ai::LiftUntilParked(car, now, fromTop);
            SetDuration(std::min<uint32>(wait + 100, 2000));
            return true;
        }
        case ai::LiftBoardAction::WalkOntoCar:
            SetDuration(walkMs);
            return true;
        case ai::LiftBoardAction::WalkToStop:
            x = stop.getX();
            y = stop.getY();
            z = stop.getZ();
            return false;
        case ai::LiftBoardAction::Board:
            break;
    }

    // Stand at the shaft from here on, never walk on toward the goal: past the shaft the mesh climbs the lift path in
    // the air.
    noProgressArmed = false;
    carObject = bot->FindNearestGameObject(car.entry, 150.0f);
    if (!carObject)
    {
        SetDuration(2000);
        return true;
    }
    ai->StopMoving();
    // A follower's core follow generator would walk it off the car a tick later (the ride then
    // aborts): drop every generator, the ride moves the bot from here.
    bot->GetMotionMaster()->Clear();
    bot->GetMotionMaster()->MoveIdle();
    bot->m_movementInfo.transport.guid = carObject->GetGUID();
    bot->m_movementInfo.transport.pos.Relocate(0.0f, 0.0f, 0.0f, bot->GetOrientation());
    bot->m_movementInfo.transport.time = now;
    bot->GetMap()->PlayerRelocation(bot, car.x, car.y, car.z + ai::LiftCarOffset(car, now), bot->GetOrientation());

    rideLift = pick.lift;
    rideMapId = bot->GetMapId();
    rideCar = carIndex;
    waitLift = nullptr;
    rideToTop = !fromTop;
    rideCarGuid = carObject->GetGUID();
    rideGoal = location;
    sPlayerbotAIConfig.logEvent(ai, "MesaLift", pick.lift->name, std::string(fromTop ? "board-down:" : "board-up:") +
        std::to_string(carIndex) + ":" + LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(location));
    SetDuration(std::min<uint32>(ai::LiftUntilParked(car, now, rideToTop) + 100, 2000));
    return true;
}

// A bot has no gravity: detached in the air at the platform's height it would simply hang there. Every way off the ride
// therefore puts it on the floor of the nearer level, the one it boarded at or the one it was heading to.
static void PutBotOnLiftFloor(Player* bot, ai::LiftCar const& car, bool rideToTop, float rideBoardZ, float nearZ,
    float x, float y)
{
    float const destZ = ai::LiftLevelZ(car, rideToTop);
    float const levelZ = std::fabs(nearZ - rideBoardZ) <= std::fabs(nearZ - destZ) ? rideBoardZ : destZ;
    WorldPosition floor(bot->GetMapId(), x, y, levelZ);
    if (!floor.isMmapLoaded(bot->GetInstanceId()) ||
        !floor.ClosestCorrectPoint(8.0f, 6.0f, bot->GetInstanceId()))
    {
        bot->GetMap()->PlayerRelocation(bot, x, y, levelZ, bot->GetOrientation());
        return;
    }
    bot->GetMap()->PlayerRelocation(bot, floor.getX(), floor.getY(), floor.getZ(), bot->GetOrientation());
}

bool MoveToTravelTargetAction::RecoverLiftRide()
{
    if (!bot || !bot->IsInWorld() || !bot->GetTransport() || bot->GetTransGUID().IsEmpty() || !bot->GetMap())
        return false;
    GameObject* platform = bot->GetMap()->GetGameObject(bot->GetTransGUID());
    if (!platform)
        return false;
    // A follower aboard with its leader is the transport follow's passenger, not a ride to recover here.
    if (Player* master = ai->GetMaster(); master && master->GetTransport() == bot->GetTransport())
        return false;

    ai::MesaLift const* foundLift = nullptr;
    int foundCar = 0;
    auto consider = [&](ai::MesaLift const& candidate)
    {
        for (int i = 0; i < candidate.carCount; ++i)
        {
            ai::LiftCar const& car = candidate.cars[i];
            if (car.entry == platform->GetEntry() &&
                std::hypot(platform->GetPositionX() - car.x, platform->GetPositionY() - car.y) < 10.0f)
            {
                foundLift = &candidate;
                foundCar = i;
                return;
            }
        }
    };
    for (ai::Mesa const& mesa : ai::kMesas)
        for (int i = 0; i < mesa.liftCount; ++i)
            consider(mesa.lifts[i]);
    if (!foundLift)
        for (ai::ZoneLift const& link : ai::kZoneLifts)
            consider(*link.lift);
    if (!foundLift || !foundLift->nativePassengers)
        return false;

    ai::LiftCar const& car = foundLift->cars[foundCar];
    float const deckZ = platform->GetPositionZ();
    rideLift = foundLift;
    rideMapId = bot->GetMapId();
    rideCar = foundCar;
    rideCarGuid = bot->GetTransGUID();
    rideGoal = WorldPosition(bot);
    rideToTop = std::fabs(deckZ - ai::LiftLevelZ(car, true)) < std::fabs(deckZ - ai::LiftLevelZ(car, false));
    rideBoardZ = deckZ;
    // Preserve the intended landing: the destination level is the side the bot's travel target lies on and the
    // boarding level is the opposite one. Recovering with the current deck as both would step off at the wrong
    // level (or only at the timeout, after riding back).
    if (TravelTarget* target = AI_VALUE(TravelTarget*, "travel target"))
    {
        WorldPosition const& dest = *target->getPosition();
        if (dest.GetMapId() == bot->GetMapId())
        {
            rideGoal = dest;
            rideToTop = std::fabs(dest.getZ() - ai::LiftLevelZ(car, true)) < std::fabs(dest.getZ() - ai::LiftLevelZ(car, false));
            rideBoardZ = ai::LiftLevelZ(car, !rideToTop);
        }
    }
    rideBoardMs = WorldTimer::getMSTime();
    rideLostMs = 0;
    platformSampled = false;
    platformStableMs = 0;
    platformSampleMs = 0;
    sPlayerbotAIConfig.logEvent(ai, "MesaLift", foundLift->name, "recovered:" + LiftLogPos(WorldPosition(bot)));
    return true;
}

// One tick of a ride. A native ride is the core's: the bot is a passenger and the platform carries it, so this only
// watches for the stop that means the other level and steps the bot off once the landing is known. The other lifts
// follow the animation here. A ride cut short (teleport, death, the passenger dropped) leaves the car at its level.
bool MoveToTravelTargetAction::ContinueMesaLiftRide()
{
    std::string const liftName(rideLift->name);
    WorldPosition const goal = rideGoal;
    ai::LiftCar const& car = rideLift->cars[rideCar];
    uint32 const now = WorldTimer::getMSTime();
    float const carZ = car.z + ai::LiftCarOffset(car, now);
    bool const nativePassengers = rideLift->nativePassengers;
    bool const placeable = bot->IsInWorld() && !bot->IsBeingTeleported() && bot->GetMapId() == rideMapId;

    if (nativePassengers)
    {
        GameObject* platform = placeable ? bot->GetMap()->GetGameObject(rideCarGuid) : nullptr;
        if (!platform)
        {
            // The core already removed the passenger when the platform was deleted (and on the teleport that made
            // this ride unplaceable): GetTransport may point at the destroyed transport here, so never call through it.
            if (placeable)
                PutBotOnLiftFloor(bot, car, rideToTop, rideBoardZ, rideBoardZ, car.x, car.y);
            sPlayerbotAIConfig.logEvent(ai, "MesaLift", liftName, "aborted:no-platform:" + LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(goal));
            rideLift = nullptr;
            rideLostMs = 0;
            return true;
        }
        noProgressArmed = false;
        float const deckZ = platform->GetPositionZ();
        bool const stopped = LiftPlatformStopped(deckZ, now, platformZ, platformSampled, platformStableMs, platformSampleMs);
        if (bot->GetTransGUID() != rideCarGuid)
        {
            // A dropped passenger hangs at the shaft (the car's xy, left behind as the deck moves on); a displaced
            // bot stands somewhere else: far from the shaft, aboard another transport, or grounded at a station
            // level while the car is at the other one. Only the latter ends the ride where it stands - the dropped
            // passenger falls through to the grace reattach / nearest-floor recovery below.
            float const toCarYd = std::hypot(bot->GetPositionX() - car.x, bot->GetPositionY() - car.y);
            bool const atStationLevel = std::fabs(bot->GetPositionZ() - ai::LiftLevelZ(car, true)) < 2.0f ||
                std::fabs(bot->GetPositionZ() - ai::LiftLevelZ(car, false)) < 2.0f;
            if (bot->GetTransport() || toCarYd > 10.0f ||
                (atStationLevel && std::fabs(bot->GetPositionZ() - deckZ) > 10.0f))
            {
                sPlayerbotAIConfig.logEvent(ai, "MesaLift", liftName, "aborted:displaced:" + LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(goal));
                rideLift = nullptr;
                rideLostMs = 0;
                return true;
            }
            // A movement artefact can drop the passenger for a tick: put it back while the platform is there, and give
            // up only after a grace, so a ride does not end at the platform edge.
            if (!rideLostMs)
                rideLostMs = now ? now : 1;
            if (tbhost::ride::AttachPassengerOnLift(bot, platform))
                rideLostMs = 0;
            else if (now - rideLostMs > 2000)
            {
                // A lost passenger is not carried and does not fall: put it on the floor of the nearest level.
                PutBotOnLiftFloor(bot, car, rideToTop, rideBoardZ, deckZ, platform->GetPositionX(), platform->GetPositionY());
                sPlayerbotAIConfig.logEvent(ai, "MesaLift", liftName, "aborted:lost:" + LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(goal));
                rideLift = nullptr;
                rideLostMs = 0;
                return true;
            }
        }
        else
            rideLostMs = 0;

        // The platform comes to rest a few dozen yards from where the bot boarded: that is the other level. A ride
        // that outlasts the car's own cycle is stuck there: put the bot down rather than keep it aboard.
        bool const otherLevel = stopped && std::fabs(deckZ - rideBoardZ) >= 5.0f;
        bool const timedOut = now - rideBoardMs > ai::LiftPeriod(car) + 5000;
        if (!otherLevel && !timedOut)
        {
            SetDuration(250);
            return true;
        }
        // Step off only once the landing is known: a lift that cannot put its rider down keeps it aboard instead of
        // dropping it in the air — unless the car already stands at the destination level, where the recovery below
        // puts the bot on that level's floor instead of riding back down.
        WorldPosition off(bot->GetMapId(), platform->GetPositionX(), platform->GetPositionY(), deckZ);
        // Seed the landing search toward the goal side of the shaft: the station entrance (the bridge at the bottom
        // of Thunder Bluff) is the only way off the deck toward the goal, so the bot steps off that way instead of
        // to whichever mesh point happens to be nearest the centre.
        if (goal.GetMapId() == bot->GetMapId())
        {
            float const toGoalX = goal.getX() - off.getX();
            float const toGoalY = goal.getY() - off.getY();
            float const toGoal = std::hypot(toGoalX, toGoalY);
            if (toGoal > 6.0f)
                off = WorldPosition(bot->GetMapId(), off.getX() + 6.0f * toGoalX / toGoal,
                    off.getY() + 6.0f * toGoalY / toGoal, deckZ);
        }
        bool const hasOff = off.isMmapLoaded(bot->GetInstanceId()) &&
            off.ClosestCorrectPoint(8.0f, 6.0f, bot->GetInstanceId());
        if (!hasOff && !timedOut && !otherLevel)
        {
            SetDuration(250);
            return true;
        }
        if (bot->GetTransport())
            bot->GetTransport()->RemovePassenger(bot);
        rideLift = nullptr;
        rideLostMs = 0;
        if (hasOff)
        {
            // Walk off the deck to the landing: a jump there read as a teleport. The landing can sit below the deck,
            // so the step-off distance includes the height: skipping it for a small horizontal step left the detached
            // bot suspended at deck height. A straight walk is enough (the deck is off the mesh, a pathfinder would
            // only fail from there).
            float const stepDx = off.getX() - bot->GetPositionX();
            float const stepDy = off.getY() - bot->GetPositionY();
            float const stepDz = off.getZ() - bot->GetPositionZ();
            float const stepOut = std::sqrt(stepDx * stepDx + stepDy * stepDy + stepDz * stepDz);
            if (stepOut > 0.5f)
            {
                // Same pace as the cabin walk, top or bottom: a player holding forward (run speed). The navmesh path
                // takes the long way round the shaft fence at the bottom and reads as slow motion.
                bot->GetMotionMaster()->MovePoint(0, off.getX(), off.getY(), off.getZ(), /*generatePath=*/false,
                    {}, {}, MovementWalkRunSpeedSelectionMode::ForceRun);
                SetDuration(uint32(stepOut / std::max(bot->GetSpeed(MOVE_RUN), 1.0f) * 1000.0f) + 300);
            }
            else
                SetDuration(250);
        }
        else
            PutBotOnLiftFloor(bot, car, rideToTop, rideBoardZ, deckZ, platform->GetPositionX(), platform->GetPositionY());
        sPlayerbotAIConfig.logEvent(ai, "MesaLift", liftName,
            std::string(!otherLevel ? "aborted:timeout:" : (rideToTop ? "arrived-up:" : "arrived-down:")) +
            LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(goal));
        return true;
    }

    bool const onCar = bot->m_movementInfo.transport.guid == rideCarGuid;
    bool const drifted = onCar && ai::LiftRideDrifted(bot->GetPositionX(), bot->GetPositionY(), car.x, car.y);
    bool const abort = !onCar || !placeable || !bot->IsAlive() || drifted;
    bool const arrived = ai::LiftParkedLeft(car, now, rideToTop) > 0;

    noProgressArmed = false;
    if (!arrived && !abort)
    {
        // Follow the car's animation: the core moves no passenger on these lifts.
        bot->GetMap()->PlayerRelocation(bot, car.x, car.y, carZ, bot->GetOrientation());
        SetDuration(std::min<uint32>(ai::LiftUntilParked(car, now, rideToTop) + 100, 2000));
        return true;
    }

    bool const top = arrived ? rideToTop :
        fabs(carZ - ai::LiftLevelZ(car, true)) < fabs(carZ - ai::LiftLevelZ(car, false));
    if (onCar)
        bot->m_movementInfo.ResetTransport();
    if (placeable && !drifted)
    {
        // Off the car where it stands, then walk onto the station floor (or place directly onto it if the shaft centre
        // has no navmesh path out).
        float const levelZ = ai::LiftLevelZ(car, top);
        bot->GetMap()->PlayerRelocation(bot, car.x, car.y, levelZ, bot->GetOrientation());
        WorldPosition off(bot->GetMapId(), car.x, car.y, levelZ);
        bool const hasOff = off.isMmapLoaded(bot->GetInstanceId()) &&
            off.ClosestCorrectPoint(8.0f, 6.0f, bot->GetInstanceId());
        bool const walkedOff = hasOff && WalkChecked(off);
        switch (ai::DecideLiftStepOff(hasOff, walkedOff))
        {
            case ai::LiftStepOffAction::WalkOff:
            {
                float const step = std::hypot(off.getX() - car.x, off.getY() - car.y);
                SetDuration(uint32(step / std::max(bot->GetSpeed(MOVE_RUN), 1.0f) * 1000.0f) + 300);
                break;
            }
            case ai::LiftStepOffAction::PlaceOnOff:
                bot->GetMap()->PlayerRelocation(bot, off.getX(), off.getY(), off.getZ(), bot->GetOrientation());
                break;
            case ai::LiftStepOffAction::None:
                break;
        }
    }
    sPlayerbotAIConfig.logEvent(ai, "MesaLift", liftName, std::string(arrived ? (top ? "arrived-up:" : "arrived-down:") : "aborted:") +
        LiftLogPos(WorldPosition(bot)) + ">" + LiftLogPos(goal));
    rideLift = nullptr;
    return true;
}

// One arrived guild-order trip on the auction leg: an auctioneer in reach
// hands the leg to the buy action (the streak clears), any other arrival
// counts, and the leg moves down the ladder at the visit limit.
static void CountGuildOrderAuctionArrival(PlayerbotAI* ai, Player* bot)
{
    using namespace TortoiseBots::GuildOrders;
    std::optional<OrderRecord> record = Find(bot->GetGUID().GetCounter());
    if (!record || record->state != OrderState::Working || record->supplyStep != SupplyStep::AuctionHouse)
        return;
    switch (ClassifyAuctionArrival(GuildOrderAuctioneerNear(ai, bot) != nullptr, record->arrivedAuctionVisits,
        sPlayerbotAIConfig.guildOrderAuctionVisits))
    {
        case AuctionArrival::Reset:
            NoteArrivedAuctionVisit(bot->GetGUID().GetCounter(), true);
            break;
        case AuctionArrival::Count:
            NoteArrivedAuctionVisit(bot->GetGUID().GetCounter(), false);
            break;
        case AuctionArrival::CountAndExit:
            NoteArrivedAuctionVisit(bot->GetGUID().GetCounter(), false);
            AdvanceGuildOrderAfterAuction(ai, bot, *record, OrderReason::NoAuctioneer);
            break;
    }
}

bool MoveToTravelTargetAction::RidingLift(PlayerbotAI* ai)
{
    AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context)
        return false;
    MoveToTravelTargetAction* move = dynamic_cast<MoveToTravelTargetAction*>(context->GetAction("move to travel target"));
    if (!move)
        return false;
    // A rebuilt action loses the ride state while the core still carries the bot: recover it here, before any
    // veto/follow trigger reads IsRidingLift, so the ride is never treated as not-a-ride meanwhile.
    if (!move->IsRidingLift())
        move->RecoverLiftRide();
    return move->IsRidingLift();
}

bool MoveToTravelTargetAction::FollowViaLift(PlayerbotAI* ai, Unit* leader)
{
    AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context || !leader || leader->GetMapId() != ai->GetBot()->GetMapId())
        return false;
    // A leader aboard is boarded with by the transport follow (MovementAction::FollowOnTransport).
    if (leader->GetTransport() || !leader->m_movementInfo.transport.guid.IsEmpty())
        return false;
    return RideLiftToward(ai, WorldPosition(leader));
}

bool MoveToTravelTargetAction::RideLiftToward(PlayerbotAI* ai, WorldPosition const& goal)
{
    AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context || !ai->GetBot() || goal.GetMapId() != ai->GetBot()->GetMapId())
        return false;
    MoveToTravelTargetAction* move = dynamic_cast<MoveToTravelTargetAction*>(context->GetAction("move to travel target"));
    if (!move)
        return false;
    if (!move->IsRidingLift())
        move->RecoverLiftRide();
    if (move->IsRidingLift())
        return false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool staged = false;
    if (move->TryMesaLift(goal, x, y, z, staged))
        return true;
    if (!staged)
        return false;
    Player* bot = ai->GetBot();
    return move->MoveTo(bot->GetMapId(), x, y, z);
}

bool MoveToTravelTargetAction::Execute(Event& event)
{
    if (!rideLift)
        RecoverLiftRide();
    if (rideLift)
        return ContinueMesaLiftRide();

    TravelTarget* target = AI_VALUE(TravelTarget*, "travel target");

    if (target->GetStatus() == TravelStatus::TRAVEL_STATUS_READY)
    {
        ai->TellDebug(ai->GetMaster(), "The target is ready to travel start now.", "debug travel");
        target->SetStatus(TravelStatus::TRAVEL_STATUS_TRAVEL);
    }

    TravelStatus const statusBeforeCheck = target->GetStatus();
    target->CheckStatus();
    // A guild-order trip the walk itself finished (the destination radius
    // beat the NPC lookup: the auctioneer is out of arrival range,
    // despawned or behind geometry) still counts as an arrival. Once per
    // trip: only the tick that flips it to WORK counts.
    if (statusBeforeCheck == TravelStatus::TRAVEL_STATUS_TRAVEL &&
        target->GetStatus() == TravelStatus::TRAVEL_STATUS_WORK &&
        AI_VALUE2(std::string, "manual string", "future travel purpose") == "guild order")
        CountGuildOrderAuctionArrival(ai, bot);

    // Queue the arrived gather node at once so the loot chain (6.0-8.0) owns
    // the next tick before RPG or AttackAnything (5.0) walks the bot away.
    if (statusBeforeCheck == TravelStatus::TRAVEL_STATUS_TRAVEL &&
        target->GetStatus() == TravelStatus::TRAVEL_STATUS_WORK &&
        GatherTravelDestination::AsNode(target->GetDestination()))
        ai->DoSpecificAction("add gathering loot", Event("travel"), true);

    if (target->GetStatus() != TravelStatus::TRAVEL_STATUS_TRAVEL)
        return true;

    WorldPosition botLocation(bot);
    WorldPosition location = *target->getPosition();

    // Decide-once flight plan (items 4-5): when the stored plan names a
    // flight, steer to the flight master as the intermediate move target
    // until inside interaction range, then board. The walk below aims at the
    // (x, y, z, mapId) locals, which the staging overwrites with the master.
    float x = location.getX();
    float y = location.getY();
    float z = location.getZ();
    float mapId = location.GetMapId();
    uint32 planFrom = 0;
    uint32 planTo = 0;
    // Re-read after a possible clear above: a stale plan drops out here
    // and the walk below targets the final destination.
    bool hasFlightPlan = ReadFlightPlan(ai, planFrom, planTo);
    if (hasFlightPlan && ai->IsFreeBotLeadingBotParty())
    {
        ClearFlightPlan(ai);
        hasFlightPlan = false;
    }
    if (hasFlightPlan)
    {
        if (TryBoardFlightToTarget(ai, bot, target, botLocation, location))
            return true;

        TaxiNodesEntry const* stageEntry = sTaxiNodesStore.LookupEntry(planFrom);
        if (!stageEntry || stageEntry->ContinentID != botLocation.GetMapId())
        {
            // Stale plan (cross-map master): drop it so the walk below resumes
            // toward the final destination. An unlearned boarding node is not
            // stale: the executor learns it at the flight master.
            ClearFlightPlan(ai);
        }
        else
        {
            // The DBC node can sit a floor below the master the bot must talk
            // to (Everlook: node z 701.6, plaza z 725). Walk to the loaded
            // NPC when the grid has it; the DBC position is the fallback for
            // a grid that has not loaded yet, retried next tick.
            uint32_t stageMapId = stageEntry->ContinentID;
            float stageX = stageEntry->Pos.X;
            float stageY = stageEntry->Pos.Y;
            float stageZ = stageEntry->Pos.Z;
            if (tbhost::taxi::FlightMasterAtNode(bot, planFrom, stageMapId, stageX, stageY, stageZ))
            {
                x = stageX;
                y = stageY;
                z = stageZ;
                mapId = stageMapId;
            }
            else
            {
                x = stageEntry->Pos.X;
                y = stageEntry->Pos.Y;
                z = stageEntry->Pos.Z;
                mapId = stageEntry->ContinentID;
            }
        }
        hasFlightPlan = ReadFlightPlan(ai, planFrom, planTo);
    }

    bool liftStaged = false;
    if (!hasFlightPlan && TryMesaLift(location, x, y, z, liftStaged))
        return true;

    Group* group = bot->GetGroup();
    if (!ai::TbTravelSuppressesGroupMovement(target->IsTbPinned()) &&
        ai->IsFreeBotLeadingBotParty() && !bot->IsInCombat())
    {
        for (Player* member : LiveGroupMembers(group))
        {
            if (member == bot || !member->IsInWorld() || member->IsBeingTeleported())
                continue;

            PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
            bool const memberFollows = !memberAi ||
                memberAi->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
                memberAi->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT);

            bool const sameMap = member->GetMapId() == bot->GetMapId() &&
                member->GetInstanceId() == bot->GetInstanceId();
            float memberDistance = 0.0f;
            if (sameMap)
            {
                WorldPosition const memberPos(member);
                float const distToLeader = botLocation.distance(memberPos);
                memberDistance = (location.GetMapId() == memberPos.GetMapId())
                    ? std::min(distToLeader, location.distance(memberPos))
                    : distToLeader;
            }

            if (!ai::LeaderShouldWaitForMember(sameMap, memberFollows, member->IsAlive(), memberDistance))
                continue;

            if (bot->isMoving())
                ai->StopMoving();

            uint32 const randomDelay = sPlayerbotAIConfig.maxWaitForMove * (urand(80, 120) / 100.0f);
            target->SetExpireIn(target->GetTimeLeft() + randomDelay);
            SetDuration(randomDelay);
            noProgressArmed = false;
            return true;
        }
    }
    else if (ai->IsGroupLeader() && !urand(0, 1) && !bot->IsInCombat())
    {
        for (Player* member : LiveGroupMembers(group))
        {
            if (member == bot)
                continue;

            if (!member->IsAlive())
                continue;

            if (!member->isMoving())
                continue;

            if (PlayerbotAIStorage::Instance().GetAI(member) &&
                !(PlayerbotAIStorage::Instance().GetAI(member)->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) || PlayerbotAIStorage::Instance().GetAI(member)->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
                continue;

            WorldPosition memberPos(member);
            WorldPosition targetPos = *target->getPosition();

            float memberDistance = std::min(botLocation.distance(memberPos), location.distance(memberPos));

            if (memberDistance < 50.0f)
                continue;
            if (memberDistance > sPlayerbotAIConfig.reactDistance * 20)
                continue;

           // float memberAngle = botLocation.GetAngleBetween(targetPos, memberPos);

           // if (botLocation.GetMapId() == targetPos.GetMapId() && botLocation.GetMapId() == memberPos.GetMapId() && memberAngle < M_PI_F / 2) //We are heading that direction anyway.
           //     continue;

            if (!urand(0, 5))
            {
                std::ostringstream out;
                if ((ai->GetMaster() && !bot->GetGroup()->IsMember(ai->GetMaster()->GetGUID())) || !ai->HasActivePlayerMaster())
                    out << "Waiting a bit for ";
                else
                    out << "Please hurry up ";

                out << member->GetName();

                if (PlayerbotAIStorage::Instance().GetAI(bot) && !ai->HasActivePlayerMaster())
                {
                    out << " who is " << round(memberDistance) << "y away";
                    if (!memberPos.GetAreaName().empty())
                        out << " in " << memberPos.GetAreaName();
                }

                // "Waiting a bit for X" is AI narration between pool bots while a
                // group travels together: nobody asked to read it. A real player
                // waiting on their own party still gets the nudge.
                if (isRealPlayer_Helper(GetMaster()))
                    ai->TellPlayerNoFacing(GetMaster(), out, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            }

            // Introduce a random delay between 80% and 120% of maxWaitForMove to make waiting more natural
            uint32 randomDelay = sPlayerbotAIConfig.maxWaitForMove * (urand(80, 120) / 100.0f);
            target->SetExpireIn(target->GetTimeLeft() + randomDelay);

            SetDuration(randomDelay);

            // Occasionally face the member and perform an emote
            if (urand(0, 3) == 0) { // 25% chance to emote
                bot->SetFacingToObject(member);
                uint32 emoteChoice = urand(0, 2);
                switch (emoteChoice) {
                    case 0:
                        bot->HandleEmoteCommand(EMOTE_ONESHOT_POINT);
                        break;
                    case 1:
                        bot->HandleEmoteCommand(EMOTE_ONESHOT_TALK);
                        break;
                    case 2:
                        bot->HandleEmoteCommand(EMOTE_ONESHOT_EXCLAMATION);
                        break;
                }
            }

            // Waiting for a group member stands still by design: disarm the
            // no-displacement watchdog so the first tick after the wait does
            // not read the wait itself as a stuck move.
            noProgressArmed = false;

            return true;
        }
    }

    std::string const purpose = AI_VALUE2(std::string, "manual string", "future travel purpose");

    // A hand-in trip that has come within range of a taker the navmesh cannot
    // reach is settled here, before the bot walks another lap around it.
    if (TrySettleUnreachableHandIn(target, purpose))
        return false;

    // A service NPC already in reach counts as arrived, even when the walk
    // point below sits inside geometry. Runs before the jitter so the
    // arrival verdict never depends on the re-rolled point. A guild-order
    // arrival counts on the auction leg unless an auctioneer is in reach:
    // reaching the point is not reaching the auctioneer.
    if (!hasFlightPlan && CheckServiceArrival(target, purpose))
    {
        if (purpose == "guild order")
            CountGuildOrderAuctionArrival(ai, bot);
        return true;
    }

    // With a flight plan or a lift ride the bot walks to the master or the
    // lift station (x/y/z/mapId staged above), so the arrival jitter below
    // must not re-aim at the final destination.
    if (!target->IsTbPinned() && !hasFlightPlan && !liftStaged && botLocation.GetMapId() == location.GetMapId() && botLocation.sqDistance2d(location) < 10000.0f)
    {
        float maxDistance = target->GetDestination()->GetRadiusMin();

        // One stable approach per (bot, destination) pair (donor
        // mod-playerbots MoveToTravelTargetAction, same for every purpose):
        // re-rolling the walk point every re-entry oscillates between
        // points and never converges when one lands inside geometry - or
        // walks the bot back and forth across a platform edge (Dolanaar
        // tree-platform env deaths, Oct 2026 pool). Service trips keep
        // their tested helper; every other purpose gets the same shape.
        float dx = 0.0f, dy = 0.0f;
        ServiceTripStableOffset(bot->GetGUID().GetCounter(), target->GetEntry(),
            location.getX(), location.getY(), maxDistance, dx, dy);
        x += dx;
        y += dy;

        // Land the walk point on the mesh, not inside the counter or above
        // the floor: the NPC's own z can sit above unmeshed space
        // (Stormwind upper floors). A snapped point keeps the stable x/y
        // approach; a failed snap keeps the raw point, exactly as before.
        WorldPosition walkPoint(mapId, x, y, z);
        if (walkPoint.isMmapLoaded(bot->GetInstanceId()) &&
            walkPoint.ClosestCorrectPoint(maxDistance, maxDistance, bot->GetInstanceId()) &&
            fabs(walkPoint.getZ() - z) <= maxDistance)
        {
            x = walkPoint.getX();
            y = walkPoint.getY();
            z = walkPoint.getZ();
        }

        if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
        {
            std::ostringstream out;
            out << "Moving to ";
            out << target->GetDestination()->GetTitle();
            if (!(*target->getPosition() == WorldPosition()))
            {
                out << " at " << uint32(target->getPosition()->distance(bot)) << "y";
            }
            if (target->GetStatus() != TravelStatus::TRAVEL_STATUS_EXPIRED)
                out << " for " << (target->GetTimeLeft() / 1000) << "s";
            if (target->GetRetryCount(true))
                out << " (move retry: " << target->GetRetryCount(true) << ")";
            else if (target->GetRetryCount(false))
                out << " (retry: " << target->GetRetryCount(false) << ")";
            ai->TellPlayerNoFacing(GetMaster(), out);
        }
    }

    // A step toward the target (TryStepTowardTarget) is still walking: let it finish
    // instead of clearing it with a move that already found no route.
    if (bot->isMoving() && AI_VALUE2(time_t, "manual time", "travel step until") > time(0))
        return true;

    TravelNodeMap::LastRouteFail().clear();
    bool const wasMoving = bot->isMoving();
    int32 const remainBefore = (bot->movespline && bot->movespline->Initialized() && !bot->movespline->Finalized())
        ? bot->movespline->timeRemaining() : -1;
    bool canMove = MoveTo(mapId, x, y, z, false, false, false, false, "move_travel");
    if (canMove)
    {
        // Record the travel destination itself (not this leg's staging point, e.g. a lift foot on the way): a
        // replacement order is told by the target changing, not by the leg ending somewhere else.
        LastMovement& lastMove = AI_VALUE(LastMovement&, "last movement");
        lastMove.travelDestSet = true;
        lastMove.travelDestMapId = location.GetMapId();
        lastMove.travelDestX = location.getX();
        lastMove.travelDestY = location.getY();
        lastMove.travelDestZ = location.getZ();
    }
    // Debug for the walk stutter: a travel move dispatched while the previous spline was still walking. Remaining
    // <= 1500 ms is the intended tail chain (routine, unlogged); anything larger is the old mid-walk re-dispatch
    // that made a mini-step and is logged.
    if (canMove && wasMoving && remainBefore > TRAVEL_LEG_CHAIN_REMAIN_MS)
        sPlayerbotAIConfig.logEvent(ai, "TravelMidWalk", purpose,
            "remain=" + std::to_string(remainBefore) + " dist=" + std::to_string((int)botLocation.distance(location)));

    // A move that reports success while the bot does not displace (a spline
    // launched into geometry, a collapsed shortcut) fills the failure budget
    // like a refused move: each phantom success used to decay it instead, so
    // the 6-fail drop below never fired and the bot stood until the TRAVEL
    // timeout. The drop, the purpose park and the kind blacklist then engage
    // exactly as for a refused move; nothing is re-armed.
    bool const noProgress = canMove && TravelMoveMadeNoProgress();

    // A pool bot's hand-in trip keeps its move budget while it is getting
    // closer: 5 yd nearer the taker than ever before on this trip clears the
    // failures so far (HandInTripProgressed, donor MoveFarTo). Only a walk
    // that stops closing the gap reaches the drop and the 5-min quest park.
    if (sRandomBotFacade.IsFreeBot(bot) && !ai->HasRealPlayerMaster() &&
        HandInTakerDestination(target, purpose) &&
        HandInTripProgressed(target->HandInBestDistance(), botLocation.distance(location)))
        target->SetRetry(true, 0);

    if (!canMove || noProgress)
    {
        target->IncRetry(true);

        // One line per travel target rather than per attempt: a wedged bot
        // re-enters this action every tick, and IncRetry steps by 2, so the
        // first failure is exactly 2. The drop below carries the final depth.
        // The info2 field stays the remaining distance (parsers read it), with
        // the path bucket from a fresh navmesh probe appended after a colon
        // (nopath = mesh hole, incomplete = partial path, not-using-path =
        // unloaded tile, complete = full path whose dispatch still failed;
        // crossmap = destination on another map, never probed). Finding 14:
        // without it NOPATH vs INCOMPLETE vs mmap-hole cannot be separated
        // from the CSV. A second colon carries which return-false site fired
        // in MoveTo2/DispatchMovement (LastMovement::moveFailReason, stamped
        // right before each `return false`), so a "complete" probe over a
        // clipped route is separable from a dispatch that truly reached the
        // goal and failed. A third colon carries the bot/target height pair
        // (botZ>targetZ, whole yards), so an above-the-mesh trap reads
        // straight off the row. Parsers reading `dist:pathtag` keep working:
        // the reason and the heights are only ever appended after the tag.
        if (target->GetRetryCount(true) == 2)
        {
            std::string failDetail = std::to_string((int32)botLocation.distance(location));
            failDetail += ":";
            // The navmesh verdict for the blacklist below: only a same-map
            // probe ran on the mesh at all (cross-map is never probed, an
            // unloaded tile reports not-using-path and has nothing to say).
            std::string pathTag;
            if (location.GetMapId() != bot->GetMapId())
                pathTag = "crossmap";
            else
            {
                PathGenerator probe(bot);
                WorldPosition::ExcludeSteepSlopes(probe);
                probe.CalculatePath(location.getX(), location.getY(), location.getZ(), false);
                pathTag = TravelMoveFailPathTag((uint32_t)static_cast<uint32>(probe.GetPathType()));
            }
            // A guild-order farm trip the mesh cannot reach says so about that
            // target point: the planner leaves the zone out once another point
            // in it failed too, so one hole does not cost the zone's other
            // farm spots. Only a point in the zone the bot already works
            // counts: a mesh hole on the way there is the trip's problem, not
            // the zone's, and counting it moved the leg from zone to zone
            // before it ever farmed one.
            if (purpose == "guild order" && TortoiseBots::GuildOrders::TravelPathUnreachable(pathTag))
            {
                AreaTableEntry const* area = location.GetArea();
                uint32_t const zoneId = area ? (area->ParentAreaID ? area->ParentAreaID : area->ID) : 0;
                if (zoneId && tbhost::guild_order_farm::RecordsPointFailure(bot, zoneId))
                    TortoiseBots::GuildOrders::NoteFarmZoneTargetFailed(bot->GetGUID().GetCounter(), zoneId,
                        location.GetMapId(), location.getX(), location.getY(), location.getZ());
            }
            bool const noPath = pathTag == "nopath";
            if (noPath && target->GetDestination() &&
                ai::PurposeRemembersUnreachablePoints(target->GetDestination()->GetPurpose() == TravelDestinationPurpose::GatherFishing,
                    target->GetDestination()->GetPurpose() == TravelDestinationPurpose::GenericRpg))
                sTravelMgr.NoteUnreachablePoint(location);
            failDetail += pathTag;
            failDetail += ":";
            failDetail += MoveFailReasonName(AI_VALUE(LastMovement&, "last movement").moveFailReason);
            failDetail += ":";
            failDetail += std::to_string((int32)botLocation.getZ()) + ">" + std::to_string((int32)location.getZ());
            // Fifth field: why the node route was empty (TravelNodeMap::getRoute), when one was asked for.
            if (!TravelNodeMap::LastRouteFail().empty())
                failDetail += ":" + TravelNodeMap::LastRouteFail();
            sPlayerbotAIConfig.logEvent(ai, "TravelMoveFailed", purpose, failDetail);

            // Give up the kind like a wedged combat target: a mesh-proven
            // hole to a grind spot blacklists the creature kind for five
            // minutes (the reach-action window), so the re-pick after the
            // coming drop walks a different kind instead of the same spot.
            // Without it the bot drops, re-picks the identical target and
            // fires "move stuck" resets in place indefinitely.
            if (TravelMoveFailBlacklistsKind(!ai->HasRealPlayerMaster() && sRandomBotFacade.IsFreeBot(bot),
                dynamic_cast<GrindTravelDestination*>(target->GetDestination()) != nullptr,
                noPath, target->GetEntry()))
            {
                AiObjectContext* context = ai->GetAiObjectContext();
                uint32 const nowMs = WorldTimer::getMSTime();
                context->GetValue<std::map<uint32, uint32>&>("unreachable entries")->Get()[(uint32)target->GetEntry()] =
                    nowMs + 5 * MINUTE * IN_MILLISECONDS;
                ai->TellDebug(ai->GetMaster(), "Giving up on this hunting ground - no path there.", "debug travel");
            }


            // A bot that cannot walk to any route node is trapped the same way:
            // islands with no nodes (Lapidis Isle, live 2026-10-09) failed every
            // off-island target as "not-using-path" + startwalk at the shore and
            // never counted toward the trap streak.
            std::string const& routeFail = TravelNodeMap::LastRouteFail();
            bool const offGraph = routeFail == "startwalk" || routeFail == "nostartnode";
            if (TryRescueNoPathTrap(noPath || offGraph, offGraph, purpose))
                return false;
        }

        // A step toward the target (or a hop back onto the mesh) replaces the
        // drop. The odd count keeps the first-failure row from repeating.
        if (!canMove && TryStepTowardTarget(location))
        {
            target->SetRetry(true, 1);
            return true;
        }

        // A failed move toward a hand-in taker is one no-progress episode for that
        // quest, the same episode a re-picked taker counts (ChooseTravelTargetAction).
        // Settling on it pays the quest, so nothing is left to walk to and the next
        // tick may pick again.
        if (QuestTravelDestination* destination = HandInTakerDestination(target, purpose))
            CountHandInNoProgress(ai, destination->GetQuestId(), destination->GetEntry());

        if (TrySettleUnreachableHandIn(target, purpose))
            return false;

        // A stuck service trip teleports to its destination instead of
        // dropping + parking (owner request): unwatched, same map, random
        // masterless pool bot, once per 30 min. A refused or failed rescue
        // falls through to the ordinary drop below.
        if (TryRescueServiceTrip(target, purpose))
            return true;

        // Any other stuck trip of a masterless pool bot teleports to
        // its destination instead of dropping (AiPlayerbot.StuckTravelTeleport).
        if (TryRescueStuckTravel(target, purpose))
            return true;

        if (target->IsMaxRetry(true))
        {
            if (target->IsTbPinned())
            {
                target->FinishTbTravel("given-up", "unreachable");
                return false;
            }
            ai->TellDebug(ai->GetMaster(), "The target is unreachable, dropping it so other travel still works.", "debug travel");
            // Six failed moves in a row means this spot is effectively
            // unreachable from here (no path, other continent, geometry).
            // Drop the target outright and blacklist just this purpose for 5
            // min (the per-kind give-up window, ReachTargetActions.h): other
            // purposes (vendor/repair/quest/grind) stay requestable, and the
            // same destination is not re-picked at once. A COOLDOWN on the
            // active target would instead freeze ALL travel (IsActive stays
            // true, requests gate on it) for the whole window.
            sPlayerbotAIConfig.logEvent(ai, "TravelTargetDropped", purpose, std::to_string(target->GetRetryCount(true)));
            // A workshop leg remembers its own point: the purpose park below
            // only delays the re-pick, which then offers the same forge
            // again. Inside smelt range the bot crafts from where it stands,
            // so only a still-distant drop writes the point off.
            bool const orderLeg = purpose == "order focus" || purpose == "order vendor";
            bool const orderFocusTrip = purpose == "order focus";
            if (ai::FocusDropMarksSpot(orderFocusTrip, botLocation.distance(location)))
                ai->MarkUnreachableFocusSpot(location.GetMapId(), location.getX(), location.getY(),
                    WorldTimer::getMSTime());
            target->SetForced(false);
            sTravelMgr.SetNullTravelTarget(target);
            RESET_AI_VALUE(bool, "travel target active");
            // Time-boxed, not permanent: ManualSetValue has no expiry, so
            // record when the blacklist was set and let the request gate clear
            // it after 5 min. Filed under the park key the gate reads back
            // ("quest" for the quest errand, which carries no qualifier), so
            // an empty purpose parks the quest errand instead of nothing.
            // The park survives picks of other purposes (no blanket
            // ClearValues on the pick path); only this purpose stands down.
            // A dropped workshop leg re-picks after a minute: the order makes
            // no progress while parked, so the next forge must come soon.
            // A stuck drop is not an arrival: the bot never reached the
            // destination, so the auction-leg visit count stays untouched.
            // Real arrivals count (and exit) in CountGuildOrderAuctionArrival.
            std::string const parkKey = TravelPurposeParkKey(purpose);
            SET_AI_VALUE2(bool, "no active travel destinations", parkKey, true);
            SET_AI_VALUE2(time_t, "manual time", "no travel purpose until::" + parkKey,
                time(0) + (orderFocusTrip ? ai::ORDER_FOCUS_PARK_SECONDS : orderLeg ? TortoiseBots::GuildOrders::kOrderLegParkSeconds : 5 * MINUTE));
            if (DropParkClearsTrainerMoneyPark(parkKey))
                SET_AI_VALUE2(bool, "manual bool", "trainer park needs money", false);
        }
    }
    else
        target->DecRetry(true);

    if (ai->HasStrategy("debug move", BotState::BOT_STATE_NON_COMBAT))
    {
        WorldPosition* pos = target->getPosition();
        GuidPosition* guidP = dynamic_cast<GuidPosition*>(pos);

        std::string name = (guidP && guidP->GetWorldObject(bot->GetInstanceId())) ? chat->formatWorldobject(guidP->GetWorldObject(bot->GetInstanceId())) : "travel target";

        if (mapId == bot->GetMapId())
        {
            ai->Poi(x, y, name);
        }
        else
        {
            LastMovement& lastMove = *context->GetValue<LastMovement&>("last movement");
            if (!lastMove.lastPath.empty() && lastMove.lastPath.GetBack().distance(location) < 20.0f)
            {
                for (auto& p : lastMove.lastPath.GetPointPath())
                {
                    if (p.GetMapId() == bot->GetMapId())
                        ai->Poi(p.getX(), p.getY(), name);
                }
            }
        }
    }

    return canMove;
}

bool MoveToTravelTargetAction::isUseful()
{
    if (!rideLift)
        RecoverLiftRide();
    if (rideLift) // a bot on a lift car rides it to the end
        return true;

    if (TravelBlockedInsideInstance(ai))
        return false;

    if (!bot->IsAlive()) // a ghost travelling or picking fights instead of going for its corpse
        return false;

    if (!ai->AllowActivity(TRAVEL_ACTIVITY))
        return false;

    if (!AI_VALUE(bool, "travel target traveling") && AI_VALUE(TravelTarget*, "travel target")->GetStatus() != TravelStatus::TRAVEL_STATUS_READY)
        return false;

    if (bot->IsInFlight())
        return false;

    // Leg chaining: a turn that lands while the current leg's spline is
    // nearly finished stays useful so Execute dispatches the NEXT leg in the
    // same turn instead of waiting for the leg to end (~3 s still on a busy
    // realm). Walk legs, and the tail of a swim leg that ends on the bank: the
    // helper refuses combat, flight paths, mounts, transports, dungeon and
    // group-wait moves, and any other swim.
    bool const legChainDue = bot->isMoving() && TravelLegChainDue(ai, bot);
    // A replacement travel order interrupts the leg still walking: its destination is not the one the current
    // leg was dispatched to, so Execute may dispatch it in this turn instead of finishing the old walk first.
    bool newTravelOrder = false;
    if (bot->isMoving() && !legChainDue)
    {
        LastMovement const& lastMove = AI_VALUE(LastMovement&, "last movement");
        // Only the travel leg this order replaces may be interrupted: a spline another action launched
        // (loot, service, combat) is not this leg, whatever destination it was dispatched to.
        bool const onTravelLeg = lastMove.splineTravel && lastMove.splineId != 0 && bot->movespline &&
            bot->movespline->Initialized() && !bot->movespline->Finalized() &&
            bot->movespline->GetId() == lastMove.splineId;
        if (onTravelLeg && lastMove.travelDestSet)
        {
            TravelTarget* target = AI_VALUE(TravelTarget*, "travel target");
            WorldPosition const& dest = *target->getPosition();
            WorldPosition const dispatched(lastMove.travelDestMapId, lastMove.travelDestX, lastMove.travelDestY, lastMove.travelDestZ);
            newTravelOrder = dest.GetMapId() != lastMove.travelDestMapId || dest.distance(dispatched) > 1.0f;
        }
    }
    // Never re-dispatch a travel leg mid-walk: a new dispatch makes the core stop the live player spline and
    // relaunch, which read as a little step every MaxWaitForMove. The previous guard checked a position timestamp
    // that only moves once a minute (CurrentPositionValue.minChangeInterval = 60), so it stopped protecting after 10 s.
    if (bot->isMoving() && !legChainDue && !newTravelOrder)
        return false;

    if (!AI_VALUE(bool, "can move around"))
        return false;

    TravelTarget* travelTarget = AI_VALUE(TravelTarget*, "travel target");

    // Follow bots stay with their master instead of walking order legs, but a
    // masterless bot's wander is free movement, not a leash: it must walk them.
    if (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) || (ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT) && ai->HasRealPlayerMaster()))
    {
        auto conditions = travelTarget->GetConditions();
        for (auto& cond : conditions)
        {
            if (cond == "has guild travel order" ||
                cond == "has guild order delivery" ||
                cond == "should travel named::order focus" ||
                cond == "should travel named::order vendor")
                return false;
        }
    }

    if (bot->GetGroup() && !bot->GetGroup()->IsLeader(bot->GetGUID()))
        if (ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
            ai->HasStrategy("stay", BotState::BOT_STATE_NON_COMBAT) ||
            ai->HasStrategy("guard", BotState::BOT_STATE_NON_COMBAT) ||
            (ai->IsInBotLedBotParty() && ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT)))
            if (!travelTarget->IsForced())
                return false;

    WorldPosition travelPos(*travelTarget->getPosition());

    if (!ai::TbTravelSuppressesGroupMovement(travelTarget->IsTbPinned()) &&
        travelPos.isDungeon() && bot->GetGroup() && bot->GetGroup()->IsLeader(bot->GetGUID()) && sTravelMgr.MapTransDistance(bot, travelPos, true) < sPlayerbotAIConfig.sightDistance && !AI_VALUE2(bool, "group and", "near leader"))
        return false;

    if (!travelTarget->IsTbPinned() && AI_VALUE(bool, "can loot"))
        return false;

    if (!travelTarget->IsTbPinned() && AI_VALUE(bool, "has available loot"))
    {
        LootObject lootObject = AI_VALUE(LootObjectStack*, "available loot")->GetLoot(sPlayerbotAIConfig.lootDistance);
        if (lootObject.IsLootPossible(bot))
            return false;
    }

    if (!travelTarget->IsForced() && !travelTarget->IsTbPinned())
        if (!CanFreeMoveValue::CanFreeMoveTo(ai, *travelTarget->getPosition()))
            return false;

    return true;
}
