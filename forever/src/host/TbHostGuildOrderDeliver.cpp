#include "host/TbHostGuildOrderDeliver.h"
#include "host/TbHostGuildOrderAccess.h"
#include "host/TbHostGuildOrderFarm.h"
#include "host/TbHostTaxi.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/actions/ChooseTravelTargetAction.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/policy/travel/TravelRouteDangerPolicy.h"
#include "PlayerbotAIStorage.h"

#include "runtime/GuildOrderDeliveryPolicy.h"
#include "runtime/GuildOrderStore.h"
#include "runtime/GuildOrderTravelPolicy.h"

#include "Guild.h"
#include "GuildMgr.h"
#include "DB2Stores.h"
#include "GameTime.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

// The prelude's sLog is its printf proxy, which TC_LOG_*'s `Log* logInstance = sLog;` cannot take; put the core's
// logger back for this file's own lines (as TbHostGuildOrderFarm.cpp).
#undef sLog
#define sLog Log::instance()

namespace tbhost
{
namespace guild_order_deliver
{

namespace
{

// The travel target counts the point reached inside this radius and hands
// over to the local walk (the delivery provider reaches 300 yd).
constexpr float kDeliveryReachYd = 30.0f;
// A point this close to hostile town guards is not a delivery point: the
// walk would cross their camp.
constexpr float kGuardedTownScanYd = 60.0f;
// A trip at least this long is one a real player would fly; below it the bot
// walks (the flight planner's own minimum, FlightErrandPolicy.h).
constexpr float kDeliveryFlyTripYd = 1500.0f;

// One delivery point the walk may still use. Delivery points are taken from
// the boot destination map, so no database read runs here.
struct Candidate
{
    uint32_t mapId = 0;
    uint32_t zoneId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float sqDistance = 0.0f;
    bool banker = false;
};

class DeliveryDestination final : public ai::TravelDestination
{
public:
    DeliveryDestination(uint32_t purpose, ai::WorldPosition const& point)
        : purpose(purpose), point(point) {}

    std::string GetTitle() const override { return "guild order delivery"; }
    std::string GetShortName() const override
    {
        return purpose == uint32(ai::TravelDestinationPurpose::Mail) ? "mailbox" : "guild vault";
    }
    int32_t GetEntry() const override { return 0; }
    ai::TravelDestinationPurpose GetPurpose() const override
    {
        return ai::TravelDestinationPurpose(purpose);
    }

    bool IsIn(ai::WorldPosition const& pos, float radius = 0.0f) const override
    {
        if (pos.GetMapId() != point.GetMapId())
            return false;
        float const reach = radius > 0.0f ? radius : kDeliveryReachYd;
        return point.sqDistance2d(pos) <= reach * reach;
    }
    bool IsPossible(ai::PlayerTravelInfo const&) const override { return true; }
    // Combat is not a reason to forget the trip: a bot that fights its way
    // through a zone must keep walking to the same point afterwards.
    bool IsActive(Player* bot, ai::PlayerTravelInfo const&) const override
    {
        return bot && bot->IsAlive();
    }

    ai::WorldPosition& Point() { return point; }
    ai::WorldPosition const& Point() const { return point; }

private:
    uint32_t purpose = 0;
    ai::WorldPosition point;
};

struct Trip
{
    uint32_t itemId = 0;
    TravelMode mode = TravelMode::Any;
    bool built = false;
    bool lentTravelOnce = false;
    // The walk to one candidate started here, in server uptime ms. This is a
    // no-progress clock: every tick that brings the bot at least
    // kDeliveryProgressYd closer restarts it, and only a walk that stops
    // closing the gap hands the stock over from where the bot stands.
    uint32_t armedAtMs = 0;
    // Whole-walk clock: set when the first candidate is armed, never reset by
    // a reroute or a point change, cleared only with the trip. The no-progress
    // clock above restarts on progress, so a bot fighting around the same spot
    // would otherwise walk for the order's whole clock.
    uint32_t walkStartedAtMs = 0;
    // Last heartbeat write to the order row while walking.
    uint32_t lastRowWriteMs = 0;
    // Closest this walk has come to the current candidate (< 0: not measured).
    float bestDistanceYd = -1.0f;
    // Three road deaths changed this walk: the next target must be flown even
    // where a walk would pass, until the bot reaches a point or the leg ends.
    bool rerouteFlight = false;
    std::vector<Candidate> candidates;
    size_t index = 0;
    std::unique_ptr<DeliveryDestination> destination;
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


// The zone a point sits in (its area's parent), 0 when the area row is
// missing. A delivery leg prefers a point in the bot's own zone: a straight
// line to a mailbox across a zone wall is not the walk a player means.
uint32_t ZoneOf(ai::WorldPosition const& point)
{
    AreaTableEntry const* area = point.GetArea();
    return area ? (area->ParentAreaID ? area->ParentAreaID : area->ID) : 0;
}

// Mailboxes and guild vaults on the bot's own non-continent map. The boot
// destination index only carries maps 0/1, so on an open-world custom map such
// as Zephras Isle the order found no point at all and stopped with "cannot:
// travel" while standing next to one. The points are still walked to through
// the travel target, so the route and flight gates below stay in charge.
void CollectCurrentMapObjects(Player* bot, uint32_t goType, bool banker, size_t limit, std::vector<Candidate>& out)
{
    if (!bot || bot->GetMapId() <= 1)
        return;
    Map* map = bot->FindMap();
    if (!map || map->IsDungeon() || map->IsBattlegroundOrArena())
        return;

    uint32_t const mapId = bot->GetMapId();
    ai::WorldPosition const botPos(bot);
    std::vector<Candidate> found;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllGameObjectData())
    {
        if (data.mapId != mapId)
            continue;
        GameObjectTemplate const* info = sObjectMgr->GetGameObjectTemplate(data.id);
        if (!info || info->type != goType)
            continue;

        ai::AsyncGuidPosition point(ai::GuidPosition(
            ObjectGuid::Create<HighGuid::GameObject>(data.mapId, data.id, spawnId),
            ai::WorldPosition(data.mapId, data.spawnPoint.GetPositionX(), data.spawnPoint.GetPositionY(),
                data.spawnPoint.GetPositionZ(), data.spawnPoint.GetOrientation())));
        if (!point.isValid() || point.IsEventUnspawned())
            continue;

        point.FetchArea();
        if (point.IsEnemyHomeZoneFor(bot->GetTeam()))
            continue;
        if (point.IsGuardedHostileTownFor(bot, kGuardedTownScanYd, false))
            continue;

        Candidate candidate;
        candidate.mapId = mapId;
        candidate.zoneId = ZoneOf(point);
        candidate.x = point.getX();
        candidate.y = point.getY();
        candidate.z = point.getZ();
        candidate.sqDistance = point.sqDistance2d(botPos);
        candidate.banker = banker;
        found.push_back(candidate);
    }

    std::sort(found.begin(), found.end(),
        [](Candidate const& a, Candidate const& b) { return a.sqDistance < b.sqDistance; });
    if (found.size() > limit)
        found.resize(limit);
    out.insert(out.end(), found.begin(), found.end());
}

// Whether the map has a mailbox spawn at all, regardless of phase, reach or
// guards. The isolated-map portal exit is only the fallback when this is
// false; a map that owns a mailbox must let the order's travel try it first.
bool MapHasMailboxSpawn(uint32_t mapId)
{
    for (auto const& record : sObjectMgr->GetAllGameObjectData())
    {
        GameObjectData const& data = record.second;
        if (data.mapId != mapId)
            continue;
        GameObjectTemplate const* info = sObjectMgr->GetGameObjectTemplate(data.id);
        if (info && info->type == GAMEOBJECT_TYPE_MAILBOX)
            return true;
    }
    return false;
}

// One spawn point per destination entry, nearest first, on the bot's own
// continent. A point in the opposing faction's home territory or beside its
// town guards is skipped: a mailbox in an enemy camp is not worth the walk.
void CollectPoints(Player* bot, uint32_t purpose, std::vector<int32> const& entries, bool banker,
    size_t limit, std::vector<Candidate>& out)
{
    ai::PlayerTravelInfo const info(bot);
    ai::WorldPosition const botPos(bot);
    std::vector<Candidate> found;
    for (ai::TravelDestination* dest : sTravelMgr.GetDestinations(info, purpose, entries, false, 0.0f))
    {
        if (!dest)
            continue;
        Candidate best;
        float bestDistance = FLT_MAX;
        for (ai::WorldPosition* point : dest->GetPoints())
        {
            if (!point || point->GetMapId() != bot->GetMapId())
                continue;
            if (point->IsEnemyHomeZoneFor(bot->GetTeam()))
                continue;
            if (point->IsGuardedHostileTownFor(bot, kGuardedTownScanYd, false))
                continue;
            float const distance = point->sqDistance2d(botPos);
            if (distance >= bestDistance)
                continue;
            bestDistance = distance;
            best.mapId = point->GetMapId();
            best.zoneId = ZoneOf(*point);
            best.x = point->getX();
            best.y = point->getY();
            best.z = point->getZ();
            best.sqDistance = distance;
            best.banker = banker;
        }
        if (bestDistance < FLT_MAX)
            found.push_back(best);
    }

    if (purpose == uint32(ai::TravelDestinationPurpose::Mail))
        CollectCurrentMapObjects(bot, GAMEOBJECT_TYPE_MAILBOX, false, limit, found);
    else if (purpose == uint32(ai::TravelDestinationPurpose::GuildVault))
        CollectCurrentMapObjects(bot, GAMEOBJECT_TYPE_GUILD_BANK, true, limit, found);

    std::sort(found.begin(), found.end(),
        [](Candidate const& a, Candidate const& b) { return a.sqDistance < b.sqDistance; });
    if (found.size() > limit)
        found.resize(limit);
    out.insert(out.end(), found.begin(), found.end());
}

// Whether the bot can fly to a point: it knows a taxi node near it and the
// taxi graph joins that node to the bot's own master. The nearest node to a
// mailbox is often one the bot never visited, so the nearest KNOWN node is
// what it can actually land on. A point at the bot's node is already there.
bool FlyableTo(Player* bot, uint32_t botTaxiNode, Candidate const& point)
{
    if (!bot)
        return false;
    uint32_t const node = tbhost::taxi::NearestKnownNode(bot, point.mapId, point.x, point.y, point.z);
    if (!node)
        return false;
    if (node == botTaxiNode)
        return true;
    if (!botTaxiNode)
        return false;
    return tbhost::taxi::NodeRoute(bot, botTaxiNode, node).size() >= 2;
}

void BuildCandidates(Player* bot, uint64_t guildId, TravelMode mode, std::vector<Candidate>& out)
{
    // The cap applies after the reachable filter: a nearer point the bot
    // cannot fly to must not push a flyable one out of the list.
    // A banked reagent needs a tab the crafter can withdraw from; a finished
    // delivery only needs a tab it may deposit into.
    bool const bankUsable = mode == TravelMode::BankerOnly ? HasWithdrawableBankTab(bot, guildId)
                                                           : HasUsableBankTab(bot, guildId);
    std::vector<Candidate> bankers;
    std::vector<Candidate> mail;
    if (bankUsable && mode != TravelMode::MailboxOnly)
        CollectPoints(bot, uint32(ai::TravelDestinationPurpose::GuildVault), {}, true, 16, bankers);
    if (mode != TravelMode::BankerOnly)
        CollectPoints(bot, uint32(ai::TravelDestinationPurpose::Mail), {}, false, 16, mail);
    std::vector<Candidate> pool;
    pool.reserve(bankers.size() + mail.size());
    pool.insert(pool.end(), bankers.begin(), bankers.end());
    pool.insert(pool.end(), mail.begin(), mail.end());
    out.clear();
    if (pool.empty())
        return;

    // A far point the bot cannot fly to is a walk across hostile ground. Keep
    // it only when nothing better exists, so a delivery from a far zone uses
    // a mailbox on a flight route instead of dying on the road; with no
    // flyable point at all the nearest ones stay and the bot walks.
    Team const team = bot->GetTeam();
    uint32_t const botTaxiNode = sObjectMgr->GetNearestTaxiNode(bot->GetPositionX(), bot->GetPositionY(),
        bot->GetPositionZ(), bot->GetMapId(), team);
    auto reachable = [&](Candidate const& point)
    {
        return point.sqDistance < kDeliveryFlyTripYd * kDeliveryFlyTripYd ||
            FlyableTo(bot, botTaxiNode, point);
    };
    if (std::any_of(pool.begin(), pool.end(), reachable))
        pool.erase(std::remove_if(pool.begin(), pool.end(), [&](Candidate const& point) { return !reachable(point); }),
            pool.end());

    std::vector<Candidate> keptBankers, keptMail;
    for (Candidate const& point : pool)
        (point.banker ? keptBankers : keptMail).push_back(point);

    // The planned hand-off: the guild bank unless it is unusable, unnamed,
    // or the mailbox is much closer. Each group stays nearest-first. An
    // interim reagent's mode pins the planned kind: the bank for a banked
    // reagent, the mailbox for a mailed one.
    float const bankYd = keptBankers.empty() ? -1.0f : std::sqrt(keptBankers.front().sqDistance);
    float const mailYd = keptMail.empty() ? -1.0f : std::sqrt(keptMail.front().sqDistance);
    bool const preferMail = mode == TravelMode::MailboxOnly ||
        (mode == TravelMode::Any && TortoiseBots::GuildOrders::DeliveryPrefersMail(bankUsable, bankYd, mailYd));

    // A point in the bot's own zone is the walk a player means: the straight
    // line to a mailbox in the next zone can cross a mountain wall (the live
    // r6 deliveries walked into one and timed out on the way). Only the
    // planned kind is reordered; the other stays whole as the fallback.
    // Same-zone points come first, never alone: a mailbox 1,600 yd across the
    // zone can be unreachable while a flyable one in the next zone is not
    // (w12 Prayercrest fought through the same camp for 22 minutes), and the
    // walk leg spends the refused point and takes the next.
    uint32_t const botZone = ZoneOf(ai::WorldPosition(bot));
    if (botZone)
    {
        std::vector<Candidate>& planned = preferMail ? keptMail : keptBankers;
        std::stable_partition(planned.begin(), planned.end(),
            [botZone](Candidate const& point) { return point.zoneId == botZone; });
    }

    auto cap = [](std::vector<Candidate>& group, size_t limit)
    {
        if (group.size() > limit)
            group.resize(limit);
    };
    cap(keptBankers, 4);
    cap(keptMail, 6);

    out.clear();
    out.reserve(keptBankers.size() + keptMail.size());
    if (preferMail)
    {
        out.insert(out.end(), keptMail.begin(), keptMail.end());
        out.insert(out.end(), keptBankers.begin(), keptBankers.end());
    }
    else
    {
        out.insert(out.end(), keptBankers.begin(), keptBankers.end());
        out.insert(out.end(), keptMail.begin(), keptMail.end());
    }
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

// Whether arming this candidate left the bot a walk it may take. A refused
// point is spent by the caller and the next candidate tried; the last one
// answers "cannot: travel" and the host mails the stock from where it stands.
enum class SetTargetOutcome : uint8_t
{
    Placed = 0,
    RouteRefused = 1,
    Unavailable = 2,
    HandOver = 3, // the rerouted walk has no flight plan: mail from here
};

SetTargetOutcome SetTarget(Player* bot, Trip& trip)
{
    if (!trip.destination || trip.index >= trip.candidates.size())
        return SetTargetOutcome::Unavailable;
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!ai)
        return SetTargetOutcome::Unavailable;
    ai::AiObjectContext* context = ai->GetAiObjectContext();
    if (!context)
        return SetTargetOutcome::Unavailable;
    ai::Value<ai::TravelTarget*>* value = context->GetValue<ai::TravelTarget*>("travel target");
    ai::TravelTarget* target = value ? value->Get() : nullptr;
    if (!target || target->IsTbPinned())
        return SetTargetOutcome::Unavailable;

    Candidate const& candidate = trip.candidates[trip.index];
    // The delivery leg sets its own target, so it must run the order route
    // gate too: the shared gate's +5 level margin admits the corridors that
    // killed r12 deliveries, and only the farm leg was checking. A walk
    // through ground above the bot's level is a flight case; with no flight
    // plan the point is refused so the next (or the instant mail) takes over.
    std::string blocker;
    // Strict order mode: a box inside the bot's own high-level start zone is
    // judged on its ground (the walk-out exemption would let the 1,200-yd
    // Dustwallow walk through, and it never flies because the fare node is
    // the box); outside the start zone the walk-out exemption still applies.
    bool const routeSafe = ai::SharedOrderRouteIsSurvivable(
        bot, &trip.destination->Point(), blocker, -1, false);
    bool const startsAboveLevel = ai::TravelRouteAreaTooHighForOrder(
        ai::WorldPosition(bot).GetAreaLevel(), bot->GetLevel());
    bool const wantsFlight = TortoiseBots::GuildOrders::OrderTravelWantsFlight(
        routeSafe, startsAboveLevel, trip.rerouteFlight);

    target->SetTarget(trip.destination.get(), &trip.destination->Point());
    target->SetRetry(true, 0);
    target->SetRetry(false, 0);
    // The delivery row pins the engine's trip to its own phase, like the farm
    // leg's condition: the trip never idles out as a leisure stay, and no
    // other purpose's request takes the travel target while it runs. The
    // value caches for ten seconds; force it now, or a stale "working" answer
    // cools the trip down for a minute on its very first status check.
    std::vector<std::string> conditions;
    if (ai::Value<bool>* delivering = context->GetValue<bool>("has guild order delivery"))
    {
        delivering->Reset();
        if (delivering->Get())
            conditions.emplace_back("has guild order delivery");
    }
    // A working order walking to a vault for a reagent is not delivering:
    // the same leg must stay pinned under the working-order condition or the
    // travel layer idles it out as a leisure stay.
    if (conditions.empty())
        conditions.emplace_back("has guild travel order");
    target->SetConditions(conditions);
    if (ai::Value<std::string>* purpose = context->GetValue<std::string>("manual string", "future travel purpose"))
        purpose->Set("guild order");
    if (ai::Value<std::string>* detail = context->GetValue<std::string>("manual string", "future travel detail"))
        detail->Set(trip.candidates[trip.index].banker ? "guild vault" : "guild mail");
    // A far delivery point is a flight trip like any other long walk: the
    // flight master is the intermediate target and the bot flies instead of
    // crossing several hostile zones on foot. An unsafe or high walk forces
    // the plan where the landing still passes the planner's own gates.
    bool const planned = ai::DecideFlightPlanForTarget(ai, bot, target, wantsFlight);
    // A rerouted walk whose flight plan cannot be made is the road that just
    // killed the bot: walking it again is the death loop (Sylvaril:
    // delivery-reroute-flight planned=0 twice). The stock goes by instant mail
    // from wherever the bot stands; no mailbox walk is needed.
    if (trip.rerouteFlight && !planned)
    {
        TC_LOG_INFO("tortoisebots",
            "[W9] delivery-reroute-blocked bot={} id={} zone={} index={} planned=0: no flight out of the killing road; mailing from here",
            bot->GetName(), trip.itemId, candidate.zoneId, trip.index);
        DropTarget(bot, trip);
        return SetTargetOutcome::HandOver;
    }
    if (TortoiseBots::GuildOrders::OrderTravelRefused(routeSafe, planned))
    {
        TC_LOG_INFO("tortoisebots",
            "[W9] delivery-route-blocked bot={} id={} zone={} index={} blocker={}",
            bot->GetName(), trip.itemId, candidate.zoneId, trip.index, blocker);
        DropTarget(bot, trip);
        return SetTargetOutcome::RouteRefused;
    }
    if (trip.rerouteFlight)
    {
        TC_LOG_INFO("tortoisebots",
            "[W9] delivery-reroute-flight bot={} id={} zone={} planned={}",
            bot->GetName(), trip.itemId, candidate.zoneId, planned ? 1 : 0);
    }
    else if (wantsFlight && (routeSafe || planned))
    {
        TC_LOG_INFO("tortoisebots",
            "[W9] delivery-route-flight bot={} id={} zone={} safe={} start_high={} planned={}",
            bot->GetName(), trip.itemId, candidate.zoneId, routeSafe ? 1 : 0, startsAboveLevel ? 1 : 0,
            planned ? 1 : 0);
    }
    return SetTargetOutcome::Placed;
}

} // namespace

// A bought tab the bot's live rank may deposit into (the rank's tab rights,
// cached a minute); the deposit itself still answers through the provider,
// so a tab that fills up mid-walk falls back to mail.
bool HasUsableBankTab(Player* bot, uint64_t guildId)
{
    return tbhost::guild_order_access::HasUsableGuildBank(
        bot, guildId, tbhost::guild_order_access::GuildBankOp::Deposit);
}

bool HasWithdrawableBankTab(Player* bot, uint64_t guildId)
{
    return tbhost::guild_order_access::HasUsableGuildBank(
        bot, guildId, tbhost::guild_order_access::GuildBankOp::Withdraw);
}

HandOffDistances NearestHandOffDistances(Player* bot, uint64_t guildId)
{
    HandOffDistances out;
    if (!bot || !guildId)
        return out;
    // Reuse the walk's own candidate collection: the vault purpose resolves
    // the ForeverCore vault gameobjects and mail resolves the mailboxes, both
    // also on a non-continent map that the boot index does not carry.
    std::vector<Candidate> bankers;
    if (HasUsableBankTab(bot, guildId))
        CollectPoints(bot, uint32(ai::TravelDestinationPurpose::GuildVault), {}, true, 16, bankers);
    std::vector<Candidate> mail;
    CollectPoints(bot, uint32(ai::TravelDestinationPurpose::Mail), {}, false, 16, mail);
    for (Candidate const& point : bankers)
        out.bankYd = std::min(out.bankYd, std::sqrt(point.sqDistance));
    for (Candidate const& point : mail)
        out.mailYd = std::min(out.mailYd, std::sqrt(point.sqDistance));
    return out;
}

bool HasMailboxOnCurrentMap(Player* bot)
{
    if (!bot)
        return false;
    uint32_t const mapId = bot->GetMapId();
    static std::mutex cacheMutex;
    static std::unordered_map<uint32_t, bool> cache;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto const it = cache.find(mapId);
        if (it != cache.end())
            return it->second;
    }
    bool const found = MapHasMailboxSpawn(mapId);
    std::lock_guard<std::mutex> lock(cacheMutex);
    cache[mapId] = found;
    return found;
}

bool StepTravel(Player* bot, uint32_t botGuidLow, uint64_t guildId, uint32_t itemId, std::string& outReason,
    TravelMode mode)
{
    outReason.clear();
    if (!bot || !bot->IsInWorld() || !bot->FindMap())
    {
        outReason = "not-in-world";
        return false;
    }
    // A companion is lent the walk like the farm trip; a stay or guard is
    // the player's own order and the delivery does not fight it.
    PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
    if (!tbhost::guild_order_farm::CanDriveFarmTrip(ai))
    {
        outReason = "cannot: travel";
        return false;
    }
    if (!botGuidLow || !itemId)
    {
        outReason = "cannot: travel";
        return false;
    }

    std::lock_guard<std::mutex> lock(TripMutex());
    std::unique_ptr<Trip>& tripPtr = Trips()[botGuidLow];
    if (tripPtr && (tripPtr->itemId != itemId || tripPtr->mode != mode))
    {
        DropTarget(bot, *tripPtr);
        tripPtr.reset();
    }
    if (!tripPtr)
        tripPtr = std::make_unique<Trip>();
    Trip& trip = *tripPtr;
    trip.itemId = itemId;
    trip.mode = mode;
    if (tbhost::guild_order_farm::LendTripMovement(bot, ai))
        trip.lentTravelOnce = true;

    if (!trip.built)
    {
        BuildCandidates(bot, guildId, mode, trip.candidates);
        trip.built = true;
    }
    if (trip.candidates.empty())
    {
        outReason = "cannot: travel";
        return false;
    }

    ai::WorldPosition const botPos(bot);

    // A delivery walk that keeps dying on the road changes the way it travels
    // like the farm approach does: the death spot stays avoided, the next
    // target is flown, and a second death verdict hands the stock over from
    // here. The point already in reach is not rerouted: the bot can hand in
    // there on the next tick.
    bool const atCurrentPoint = trip.index < trip.candidates.size() &&
        trip.candidates[trip.index].mapId == bot->GetMapId() &&
        ai::WorldPosition(trip.candidates[trip.index].mapId, trip.candidates[trip.index].x,
            trip.candidates[trip.index].y, trip.candidates[trip.index].z).sqDistance2d(botPos) <=
            kDeliveryReachYd * kDeliveryReachYd;
    if (!atCurrentPoint)
    {
        uint32_t deathMapId = 0;
        uint32_t deathCount = 0;
        float deathX = 0.0f;
        float deathY = 0.0f;
        TortoiseBots::GuildOrders::DeliveryDeathMove const deathMove =
            TortoiseBots::GuildOrders::TakeDeliveryDeathMove(botGuidLow, deathMapId, deathX, deathY,
                &deathCount);
        if (deathMove == TortoiseBots::GuildOrders::DeliveryDeathMove::HandOver)
        {
            DropTarget(bot, trip);
            trip.destination.reset();
            trip.armedAtMs = 0;
            trip.bestDistanceYd = -1.0f;
            trip.rerouteFlight = false;
            outReason = "cannot: deaths";
            TC_LOG_INFO("tortoisebots",
                "[W9] delivery-death-giveup bot={} id={} deaths={}",
                bot->GetName(), trip.itemId, deathCount);
            return false;
        }
        if (deathMove == TortoiseBots::GuildOrders::DeliveryDeathMove::Reroute)
        {
            ai->MarkDeathSpotAvoided(deathMapId, deathX, deathY, uint32_t(GameTime::GetGameTimeMS()));
            DropTarget(bot, trip);
            trip.destination.reset();
            trip.armedAtMs = 0;
            trip.bestDistanceYd = -1.0f;
            trip.rerouteFlight = true;
            TC_LOG_INFO("tortoisebots",
                "[W9] delivery-reroute bot={} id={} deaths={} reason=deaths",
                bot->GetName(), trip.itemId, deathCount);
        }
    }

    // The bot changed continent (a death at a spirit healer, a teleport, an
    // instance): the old map's points cannot be walked to any more. Rebuild
    // for the new map instead of walking into the sea.
    if (trip.index < trip.candidates.size() && trip.candidates[trip.index].mapId != bot->GetMapId())
    {
        DropTarget(bot, trip);
        trip.destination.reset();
        trip.candidates.clear();
        trip.built = false;
        trip.index = 0;
        trip.bestDistanceYd = -1.0f;
        trip.armedAtMs = 0;
        BuildCandidates(bot, guildId, mode, trip.candidates);
        trip.built = true;
        if (trip.candidates.empty())
        {
            outReason = "cannot: travel";
            return false;
        }
    }

    // The no-progress clock: a tick that closes the gap restarts it, so a
    // walk that is fighting its way across a zone (or reviving after a
    // death) keeps going; only a bot that stops getting closer times out and
    // hands the stock over from where it stands. The wall clock alone sent
    // every live delivery to the fallback that way.
    if (trip.index < trip.candidates.size() && trip.armedAtMs)
    {
        Candidate const& current = trip.candidates[trip.index];
        ai::WorldPosition const point(current.mapId, current.x, current.y, current.z);
        if (TortoiseBots::GuildOrders::DeliveryWalkProgressed(trip.bestDistanceYd,
                std::sqrt(point.sqDistance2d(botPos))))
            trip.armedAtMs = GameTime::GetGameTimeMS();
        uint32_t const noProgressSec = (GameTime::GetGameTimeMS() - trip.armedAtMs) / 1000;
        if (TortoiseBots::GuildOrders::DeliveryWalkStalled(noProgressSec))
        {
            DropTarget(bot, trip);
            trip.destination.reset();
            trip.armedAtMs = 0;
            trip.bestDistanceYd = -1.0f;
            outReason = "cannot: travel";
            return false;
        }
    }

    // The whole walk is bounded even while every stretch keeps closing the
    // gap: fights and revives at the same camp restart the no-progress clock
    // forever. When the cap is spent the stock is mailed from where the bot
    // stands; instant mail needs no mailbox.
    if (trip.walkStartedAtMs)
    {
        uint32_t const walkedSec = (GameTime::GetGameTimeMS() - trip.walkStartedAtMs) / 1000;
        if (TortoiseBots::GuildOrders::DeliveryWalkExpired(walkedSec))
        {
            TC_LOG_INFO("tortoisebots", "[W9] delivery-walk-timeout bot={} id={} secs={} index={}/{}",
                bot->GetName(), trip.itemId, walkedSec, trip.index, trip.candidates.size());
            DropTarget(bot, trip);
            trip.destination.reset();
            trip.armedAtMs = 0;
            trip.bestDistanceYd = -1.0f;
            outReason = "cannot: travel";
            return false;
        }
    }

    // A point the bot already reached (but still could not hand in: the
    // spawn is gone, behind geometry, or across a zone line) is spent.
    if (trip.index < trip.candidates.size())
    {
        Candidate const& current = trip.candidates[trip.index];
        ai::WorldPosition const point(current.mapId, current.x, current.y, current.z);
        if (point.sqDistance2d(botPos) <= kDeliveryReachYd * kDeliveryReachYd)
        {
            DropTarget(bot, trip);
            trip.destination.reset();
            trip.armedAtMs = 0;
            trip.bestDistanceYd = -1.0f;
            trip.rerouteFlight = false;
            ++trip.index;
        }
    }

    for (;;)
    {
        if (trip.index >= trip.candidates.size())
        {
            outReason = "cannot: travel";
            return false;
        }
        Candidate const& candidate = trip.candidates[trip.index];
        bool const fresh = !trip.destination;
        if (fresh)
        {
            trip.destination = std::make_unique<DeliveryDestination>(
                candidate.banker ? uint32(ai::TravelDestinationPurpose::GuildVault)
                                 : uint32(ai::TravelDestinationPurpose::Mail),
                ai::WorldPosition(candidate.mapId, candidate.x, candidate.y, candidate.z));
            trip.armedAtMs = GameTime::GetGameTimeMS();
            if (!trip.walkStartedAtMs)
                trip.walkStartedAtMs = trip.armedAtMs;
            trip.bestDistanceYd = std::sqrt(
                ai::WorldPosition(candidate.mapId, candidate.x, candidate.y, candidate.z).sqDistance2d(botPos));
        }

        ai::TravelTarget* target = TravelTargetFor(bot);
        if (!target)
        {
            outReason = "cannot: travel";
            return false;
        }

        // The travel target's clock is twice the straight walk; fights, a
        // death and the flight-master staging outlast it on a real trip. Its
        // expiry, and the cooldown the engine parks a destination in after a
        // stop, are re-armed rather than spent, so the walk stays on one
        // mailbox instead of jumping to a farther one. A point the engine
        // dropped after its failed-move budget is spent: retrying it walks
        // into the same wall.
        ai::TravelDestination* const held = target->GetDestination();
        bool const samePoint = held == trip.destination.get();
        bool const nullDestination = !held || dynamic_cast<ai::NullTravelDestination*>(held) != nullptr;
        bool const targetActive = target->IsActive() &&
            target->GetStatus() != ai::TravelStatus::TRAVEL_STATUS_COOLDOWN;
        TortoiseBots::GuildOrders::DeliveryTripAction const step =
            TortoiseBots::GuildOrders::DeliveryTripStep(samePoint, targetActive, nullDestination);
        // A fresh candidate is always armed; one the engine dropped for its
        // failed moves is replaced on the next pass.
        if (fresh || step == TortoiseBots::GuildOrders::DeliveryTripAction::ReArm)
        {
            SetTargetOutcome const placed = SetTarget(bot, trip);
            if (placed == SetTargetOutcome::Unavailable)
            {
                outReason = "cannot: travel";
                return false;
            }
            if (placed == SetTargetOutcome::RouteRefused)
            {
                // The walk above the bot's level has no flight plan: spend the
                // point (the next candidate may be flyable) instead of walking
                // the corridor that killed the last delivery.
                DropTarget(bot, trip);
                trip.destination.reset();
                ++trip.index;
                continue;
            }
            if (placed == SetTargetOutcome::HandOver)
            {
                // The rerouted walk has no flight plan: do not walk the road
                // that already killed the bot. Mail the stock from here.
                DropTarget(bot, trip);
                trip.destination.reset();
                trip.armedAtMs = 0;
                trip.bestDistanceYd = -1.0f;
                trip.rerouteFlight = false;
                outReason = "cannot: deaths";
                return false;
            }
            break;
        }
        if (step == TortoiseBots::GuildOrders::DeliveryTripAction::Keep)
            break;
        // The engine still holds this destination: let go of it before it is
        // freed, or the next read of the travel target uses freed memory.
        DropTarget(bot, trip);
        trip.destination.reset();
        ++trip.index;
    }

    outReason = "walking";
    return true;
}

bool WalkState(Player* bot, DeliveryWalkState& out)
{
    out = DeliveryWalkState();
    if (!bot)
        return false;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it == Trips().end() || !it->second)
        return false;
    Trip const& trip = *it->second;
    if (!trip.destination || trip.index >= trip.candidates.size())
        return false;
    Candidate const& candidate = trip.candidates[trip.index];
    out.walking = true;
    out.banker = candidate.banker;
    out.itemId = trip.itemId;
    out.pointIndex = trip.index;
    out.pointCount = trip.candidates.size();
    out.noProgressSec = trip.armedAtMs ? (GameTime::GetGameTimeMS() - trip.armedAtMs) / 1000 : 0;
    out.walkedSec = trip.walkStartedAtMs ? (GameTime::GetGameTimeMS() - trip.walkStartedAtMs) / 1000 : 0;
    ai::WorldPosition const point(candidate.mapId, candidate.x, candidate.y, candidate.z);
    out.distanceYd = std::sqrt(point.sqDistance2d(ai::WorldPosition(bot)));
    return true;
}

bool TakeWalkRowWrite(uint32_t botGuidLow, uint32_t nowMs)
{
    if (!botGuidLow)
        return false;
    std::lock_guard<std::mutex> lock(TripMutex());
    auto const it = Trips().find(botGuidLow);
    if (it == Trips().end() || !it->second)
        return false;
    Trip& trip = *it->second;
    if (!trip.destination || trip.index >= trip.candidates.size())
        return false;
    if (!TortoiseBots::GuildOrders::DeliveryRowWriteDue(trip.lastRowWriteMs, nowMs))
        return false;
    trip.lastRowWriteMs = nowMs;
    return true;
}

void ClearTrip(Player* bot)
{
    if (!bot)
        return;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    TortoiseBots::GuildOrders::ForgetDeliveryDeathWatch(botGuidLow);
    std::lock_guard<std::mutex> lock(TripMutex());
    auto it = Trips().find(botGuidLow);
    if (it == Trips().end())
        return;
    if (it->second)
    {
        DropTarget(bot, *it->second);
        if (it->second->lentTravelOnce)
            if (PlayerbotAI* ai = PlayerbotAIStorage::Instance().GetAI(bot);
                ai && !ai->HasStrategy("travel", BotState::BOT_STATE_NON_COMBAT))
                ai->ChangeStrategy("-travel once", BotState::BOT_STATE_NON_COMBAT);
    }
    Trips().erase(it);
}

void ForgetTrip(uint32_t botGuidLow)
{
    if (!botGuidLow)
        return;
    TortoiseBots::GuildOrders::ForgetDeliveryDeathWatch(botGuidLow);
    std::lock_guard<std::mutex> lock(TripMutex());
    Trips().erase(botGuidLow);
}

// The order tick is gated out while the bot moves (TickBotMgr only ticks a
// moving bot whose row is Working), and a delivery walk is movement: the
// walk's own whole-walk bound then never runs, and a bot that circles or
// fights its way around one point stays Delivering forever (Doric's 80
// minutes, Sylvaril's death loop). This watch runs on every alive bot outside
// that gate and ends the walk at the same bound: the row is marked to mail the
// stock from where the bot stands, and the trip is dropped so the bot stops
// moving and the next ungated tick can hand it over.
bool TickDeliveryWatch(Player* bot)
{
    if (!bot || !bot->IsAlive() || !bot->IsInWorld() || bot->IsInCombat())
        return false;
    DeliveryWalkState walk;
    if (!WalkState(bot, walk) || !walk.walking)
        return false;
    if (!TortoiseBots::GuildOrders::DeliveryWalkExpired(walk.walkedSec))
        return false;
    uint32_t const botGuidLow = bot->GetGUID().GetCounter();
    if (!TortoiseBots::GuildOrders::NoteDeliveryWalkOverdue(botGuidLow))
        return false;
    TC_LOG_INFO("tortoisebots",
        "[W9] delivery-walk-cap bot={} id={} secs={} index={}/{}: the walk outlived its bound while moving; handing the stock over from here",
        bot->GetName(), walk.itemId, walk.walkedSec, walk.pointIndex, walk.pointCount);
    ClearTrip(bot);
    return true;
}

} // namespace guild_order_deliver
} // namespace tbhost
