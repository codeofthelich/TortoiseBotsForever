// The automatic auction-house seller sweep: once per AiPlayerbot.AhMarketInterval, up to AhMarketBatchSize free
// bots with sellable loot either post at the auctioneer they stand next to, are lifted onto the same-map auctioneer
// their trip is heading for or onto a same-map house within reach, or walk to one within 500 yd of their own zone,
// then post through the priced seller action (`ah vendor`, AhSellPolicy). A lifted bot holds a trading lease until
// the post, so the engine leaves it alone. No item is created and no auction is written directly: the existing host
// seam and the core handlers do the work.
#include "host/TbCoreGlue.h"
#include "host/TbBackpackSlots.h"
#include "host/TbHostAhMarket.h"
#include "host/TbHostAhMarketBuy.h"

#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/TbHostAhMarketPure.h"
#include "host/TbHostAuction.h"
#include "host/TbHostCapitalErrands.h"
#include "host/TbHostGuildMail.h"
#include "host/TbHostGuildOrderDisenchant.h"
#include "host/TbHostGuildOrderEnchant.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostProfession.h"

#include "slice/SliceLog.h"

#include "Bag.h"
#include "Creature.h"
#include "GameTime.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "SharedDefines.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/ah/AhSellPolicy.h"
#include "runtime/policy/ah/AhSellerTeleportPolicy.h"
#include "runtime/policy/ah/TradingLeasePolicy.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace tbhost
{
namespace ah_market
{
namespace
{

using ::ai::slice::LogInfo;

constexpr float kAuctioneerSearchYd = 500.0f;
// A lift lands at the auctioneer's customer spot (CustomerSpot); this bound only has to cover the landing offset.
constexpr float kLiftPostSearchYd = 30.0f;
// How far in front of an auctioneer its customers stand: past its counter, within the interaction distance (5 yd).
constexpr float kCustomerSpotYd = 3.5f;
// The customer spot's floor may differ from the auctioneer's by this much (a step); more is another floor.
constexpr float kCustomerSpotMaxDropYd = 2.0f;

// Where a bot stands to use an auctioneer: in front of it, on its customers' side of the counter, facing it. The
// auctioneer's own spot is behind its counter, where a player cannot go: bots lifted or walked there stood behind the
// counter. Without a floor in front, or with a wall between, the auctioneer's own spot, as before.
Position CustomerSpot(Creature* auctioneer)
{
    float const o = auctioneer->GetOrientation();
    float const x = auctioneer->GetPositionX() + std::cos(o) * kCustomerSpotYd;
    float const y = auctioneer->GetPositionY() + std::sin(o) * kCustomerSpotYd;
    float z = auctioneer->GetPositionZ() + 0.5f;
    auctioneer->UpdateAllowedPositionZ(x, y, z);
    if (std::fabs(z - auctioneer->GetPositionZ()) > kCustomerSpotMaxDropYd || !auctioneer->IsWithinLOS(x, y, z + 1.5f))
        return auctioneer->GetPosition();
    return Position(x, y, z, o + float(M_PI)); // normalized by Position
}

void WalkToCustomerSpot(Player* bot, Creature* auctioneer)
{
    Position const spot = CustomerSpot(auctioneer);
    bot->GetMotionMaster()->MovePoint(0, spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ());
}

struct BotMarketState
{
    bool walking = false;
    ObjectGuid target;
    uint64_t startedAtMs = 0;
    uint64_t nextTryMs = 0;
    // Set by a lift; the bot waits at the house (its engine paused) until the post, this lease or the gate ends.
    uint64_t leaseUntilMs = 0;
};

struct SweepCycle
{
    uint64_t lastCycleMs = 0;
    uint32_t nextIndex = 0;
    bool announced = false;
};

std::unordered_map<ObjectGuid, BotMarketState>& States()
{
    static std::unordered_map<ObjectGuid, BotMarketState> map;
    return map;
}

SweepCycle& Cycle()
{
    static SweepCycle cycle;
    return cycle;
}

template <typename Fn>
void ForEachBagItem(Player* bot, Fn&& fn)
{
    for (uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
    {
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            fn(item);
    }
    for (uint8_t bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
    {
        Bag* bag = bot->GetBagByPos(bagSlot);
        if (!bag)
            continue;
        for (uint32_t slot = 0; slot < bag->GetBagSize(); ++slot)
        {
            if (Item* item = bag->GetItemByPos(slot))
                fn(item);
        }
    }
}

bool IsFoodOrWaterOrAmmo(ItemTemplate const* proto)
{
    if (!proto)
        return false;
    if (proto->GetClass() == ITEM_CLASS_PROJECTILE)
        return true;
    return proto->GetClass() == ITEM_CLASS_CONSUMABLE &&
        (proto->GetSubClass() == ITEM_SUBCLASS_FOOD_DRINK || proto->GetSubClass() == ITEM_SUBCLASS_CONSUMABLE_OTHER);
}

// The coarse pre-check the capital AH errand uses: it only has to prove that walking there can post something;
// AhSellPolicy makes the real per-item decision.
bool HasSellableStock(Player* bot)
{
    bool found = false;
    ForEachBagItem(bot, [&](Item* item)
    {
        if (found)
            return;
        ItemTemplate const* proto = item->GetTemplate();
        if (!proto)
            return;
        if (item->IsSoulBound() || proto->GetClass() == ITEM_CLASS_QUEST ||
            proto->GetQuality() < ITEM_QUALITY_UNCOMMON)
            return;
        if (ai::IsAhProfessionTool(proto->GetId(), false) || IsFoodOrWaterOrAmmo(proto))
            return;
        found = true;
    });
    return found;
}

bool BusyElsewhere(Player* bot)
{
    return errands::HasActiveErrand(bot) || prof::HasActiveErrand(bot) ||
        guild_mail::HasActiveErrand(bot) || guild_orders::HasActiveDisenchantErrand(bot) ||
        guild_orders::HasActiveEnchantErrand(bot) ||
        guild_orders::FindOrder(bot->GetGUID().GetCounter()).has_value();
}

bool OpenWorldMap(Player* bot)
{
    Map* map = bot ? bot->FindMap() : nullptr;
    return map && !map->IsDungeon() && !map->IsBattleground();
}

SweepCandidateInput BuildCandidate(Player* bot)
{
    SweepCandidateInput in;
    // Pool bots only: an owned alt playing on its own never uses the auction house (TB B9).
    in.freeBot = TortoiseBots::BotMgr::Instance().IsFreePoolBot(bot->GetGUID());
    in.inWorld = bot->IsInWorld();
    in.alive = bot->IsAlive();
    in.inCombat = bot->IsInCombat();
    in.casting = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL) != nullptr;
    in.inDuel = bot->duel != nullptr;
    in.grouped = bot->GetGroup() != nullptr;
    in.openWorldMap = OpenWorldMap(bot);
    in.busyElsewhere = BusyElsewhere(bot);
    if (in.freeBot && in.inWorld && in.alive && !in.inCombat && !in.casting && !in.inDuel &&
        !in.grouped && in.openWorldMap && !in.busyElsewhere)
        in.hasSellableStock = HasSellableStock(bot);
    return in;
}

void StartWalk(Player* bot, Creature* auctioneer, BotMarketState& state, uint64_t nowMs, uint64_t retryMs)
{
    state.walking = true;
    state.target = auctioneer->GetGUID();
    state.startedAtMs = nowMs;
    state.nextTryMs = nowMs + retryMs;
    if (bot->isMoving())
        bot->StopMoving();
    WalkToCustomerSpot(bot, auctioneer);
}

// A lift stores the house it moved the bot to, when it had one. A trip lift lands on the destination itself, so the
// house is found beside the bot once the teleport has finished (an empty target).
void StartLift(Player* bot, ObjectGuid const& target, BotMarketState& state, uint64_t nowMs, uint32_t intervalMs)
{
    state.walking = false;
    state.target = target;
    state.nextTryMs = nowMs + intervalMs;
    state.leaseUntilMs = nowMs + ai::TradingTripLeaseMs(intervalMs);
    LogInfo(std::string("[W8] ah-market bot=") + bot->GetName() + " kind=sell result=lifted");
}

void ContinueWalk(Player* bot, BotMarketState& state, uint64_t nowMs, uint64_t retryMs)
{
    auto finish = [&](char const* result, std::string const& reason)
    {
        std::string line = std::string("[W8] ah-market bot=") + bot->GetName() + " kind=sell result=" + result;
        if (!reason.empty())
            line += std::string(" reason=") + reason;
        LogInfo(line);
        ClearBotAhMarket(bot->GetGUID());
    };

    if (!bot->IsAlive() || bot->IsInCombat() || bot->duel != nullptr)
    {
        finish("failed", "interrupted");
        return;
    }
    if (WalkTimedOut(nowMs, state.startedAtMs))
    {
        finish("failed", "timeout");
        return;
    }

    Creature* auctioneer = ObjectAccessor::GetCreature(*bot, state.target);
    if (!auctioneer || !auctioneer->IsInWorld() || auctioneer->GetMap() != bot->FindMap())
    {
        finish("failed", "no-auctioneer");
        return;
    }

    if (bot->GetDistance(auctioneer) > INTERACTION_DISTANCE)
    {
        if (!bot->isMoving())
            WalkToCustomerSpot(bot, auctioneer);
        return;
    }

    bot->StopMoving();
    bool const posted = TortoiseBots::engine::RunAction(bot, "ah", "vendor");
    state.nextTryMs = nowMs + retryMs;
    std::string reason;
    if (!posted)
    {
        reason = ah::TakeLastFailCode(bot);
        if (reason.empty())
            reason = "unknown";
    }
    finish(posted ? "posted" : "refused", reason);
}

// A lifted bot stands at the house with its engine paused until the next seller pass, then posts through the same
// action as a walk arrival. The trading lease bounds the wait if the house or the bot disappears first.
void ContinueLift(Player* bot, BotMarketState& state, uint64_t nowMs, uint64_t retryMs)
{
    auto finish = [&](char const* result, std::string const& reason)
    {
        std::string line = std::string("[W8] ah-market bot=") + bot->GetName() + " kind=sell result=" + result;
        if (!reason.empty())
            line += std::string(" reason=") + reason;
        LogInfo(line);
        ClearBotAhMarket(bot->GetGUID());
    };

    if (!bot->IsAlive() || bot->IsInCombat() || bot->duel != nullptr)
    {
        finish("failed", "interrupted");
        return;
    }
    if (!ah::IsWorldAuctionEnabled())
    {
        finish("failed", "auction-disabled");
        return;
    }
    if (nowMs >= state.leaseUntilMs)
    {
        finish("failed", "lease-expired");
        return;
    }
    if (nowMs < state.nextTryMs)
        return;

    Creature* auctioneer = state.target.IsEmpty()
        ? ah::FindNearestFactionAuctioneer(bot, kLiftPostSearchYd)
        : ObjectAccessor::GetCreature(*bot, state.target);
    if (!auctioneer || !auctioneer->IsInWorld() || auctioneer->GetMap() != bot->FindMap())
    {
        finish("failed", "no-auctioneer");
        return;
    }
    if (bot->GetDistance(auctioneer) > INTERACTION_DISTANCE)
    {
        if (!bot->isMoving())
            WalkToCustomerSpot(bot, auctioneer);
        return;
    }

    bot->StopMoving();
    bool const posted = TortoiseBots::engine::RunAction(bot, "ah", "vendor");
    state.nextTryMs = nowMs + retryMs;
    std::string reason;
    if (!posted)
    {
        reason = ah::TakeLastFailCode(bot);
        if (reason.empty())
            reason = "unknown";
    }
    finish(posted ? "posted" : "refused", reason);
}

void RunCycle(uint64_t nowMs)
{
    SweepCycle& cycle = Cycle();
    cycle.lastCycleMs = nowMs;

    uint32_t const intervalSeconds = ClampIntervalSeconds(sPlayerbotAIConfig.ahMarketInterval);
    uint32_t const batch = ClampBatchSize(sPlayerbotAIConfig.ahMarketBatchSize);
    uint64_t const retryMs = IntervalMs(intervalSeconds);
    if (!cycle.announced)
    {
        cycle.announced = true;
        LogInfo(std::string("TortoiseBots: ah-market on interval=") + std::to_string(intervalSeconds) +
            " batch=" + std::to_string(batch));
    }

    TortoiseBots::BotMgr& mgr = TortoiseBots::BotMgr::Instance();
    std::vector<Player*> eligible;
    for (ObjectGuid const& guid : mgr.BotGuids())
    {
        Player* bot = mgr.FindBot(guid);
        if (!bot || bot->IsBeingTeleported())
            continue;
        if (!IsSweepCandidate(BuildCandidate(bot)))
            continue;
        eligible.push_back(bot);
    }

    if (eligible.empty())
    {
        cycle.nextIndex = 0;
        LogInfo(std::string("[W8] ah-market interval=") + std::to_string(intervalSeconds) +
            " eligible=0 picked=0 posted=0 walking=0 lifted=0 skipped=0");
        RunBuyStep();
        return;
    }

    size_t const size = eligible.size();
    uint32_t const start = cycle.nextIndex % static_cast<uint32_t>(size);
    uint32_t considered = 0;
    uint32_t picked = 0;
    uint32_t posted = 0;
    uint32_t walking = 0;
    uint32_t lifted = 0;
    uint32_t skipped = 0;

    for (size_t offset = 0; offset < size && considered < batch; ++offset)
    {
        Player* bot = eligible[(start + offset) % size];
        ++considered;

        auto& state = States()[bot->GetGUID()];
        if (nowMs < state.nextTryMs || state.walking || state.leaseUntilMs != 0)
        {
            ++skipped;
            continue;
        }

        Creature* auctioneer = ah::FindNearestFactionAuctioneer(bot, kAuctioneerSearchYd);
        // A bot already on an auction-house trip has a house to lift it onto even when that house is out of the
        // search window: the trip's own destination, on the bot's map only (AhSellerTeleportPolicy).
        TortoiseBots::engine::AuctionHouseTrip const trip = TortoiseBots::engine::ReadAuctionHouseTrip(bot);
        bool const tripLiftAllowed = trip.active &&
            ai::AhSellerTeleportAllowed(bot->GetMapId(), trip.mapId, true, 0.0f);
        if (!auctioneer && !tripLiftAllowed)
        {
            state.nextTryMs = nowMs + retryMs;
            ++skipped;
            LogInfo(std::string("[W8] ah-market bot=") + bot->GetName() +
                " kind=sell result=skipped reason=no-auctioneer");
            continue;
        }

        ++picked;
        float const distanceToHouseYd = auctioneer ? bot->GetDistance(auctioneer) : 0.0f;
        if (auctioneer && distanceToHouseYd <= INTERACTION_DISTANCE)
        {
            bot->StopMoving();
            bool const ok = TortoiseBots::engine::RunAction(bot, "ah", "vendor");
            state.nextTryMs = nowMs + retryMs;
            if (ok)
                ++posted;
            std::string line = std::string("[W8] ah-market bot=") + bot->GetName() + " kind=sell result=" +
                (ok ? "posted" : "refused");
            if (!ok)
            {
                std::string reason = ah::TakeLastFailCode(bot);
                line += std::string(" reason=") + (reason.empty() ? "unknown" : reason);
            }
            LogInfo(line);
        }
        else if (auctioneer && ai::AhSellerTeleportAllowed(bot->GetMapId(), auctioneer->GetMapId(),
                     trip.active, distanceToHouseYd) &&
                 bot->TeleportTo(WorldLocation(auctioneer->GetMapId(), CustomerSpot(auctioneer))))
        {
            StartLift(bot, auctioneer->GetGUID(), state, nowMs, static_cast<uint32_t>(retryMs));
            ++lifted;
        }
        else if (tripLiftAllowed &&
                 bot->TeleportTo(trip.mapId, trip.x, trip.y, trip.z, trip.orientation))
        {
            StartLift(bot, ObjectGuid(), state, nowMs, static_cast<uint32_t>(retryMs));
            ++lifted;
        }
        else if (auctioneer)
        {
            StartWalk(bot, auctioneer, state, nowMs, retryMs);
            ++walking;
            LogInfo(std::string("[W8] ah-market bot=") + bot->GetName() + " kind=sell result=walking");
        }
        else
        {
            state.nextTryMs = nowMs + retryMs;
            ++skipped;
            LogInfo(std::string("[W8] ah-market bot=") + bot->GetName() +
                " kind=sell result=skipped reason=no-auctioneer");
        }
    }

    cycle.nextIndex = AdvanceRotation(start, considered, static_cast<uint32_t>(size));
    LogInfo(std::string("[W8] ah-market interval=") + std::to_string(intervalSeconds) +
        " eligible=" + std::to_string(size) + " picked=" + std::to_string(picked) +
        " posted=" + std::to_string(posted) + " walking=" + std::to_string(walking) +
        " lifted=" + std::to_string(lifted) + " skipped=" + std::to_string(skipped));

    RunBuyStep();
}

bool MarketEnabled()
{
    return sPlayerbotAIConfig.ahMarketEnabled && ah::IsWorldAuctionEnabled();
}

} // namespace

void Tick(Player* bot, uint32_t /*diffMs*/)
{
    if (!bot || !bot->IsInWorld() || !bot->FindMap() || bot->IsBeingTeleported())
        return;
    if (!sPlayerbotAIConfig.ahMarketEnabled)
    {
        // A walk or lift owns the bot's engine; dropping the state hands it back instead of freezing it.
        if (States().find(bot->GetGUID()) != States().end())
            ClearBotAhMarket(bot->GetGUID());
        return;
    }

    uint64_t const nowMs = GameTime::GetGameTimeMS();
    auto state = States().find(bot->GetGUID());
    if (state != States().end() && state->second.leaseUntilMs != 0)
    {
        ContinueLift(bot, state->second, nowMs, IntervalMs(sPlayerbotAIConfig.ahMarketInterval));
        return;
    }
    if (state != States().end() && state->second.walking)
    {
        if (!ah::IsWorldAuctionEnabled())
        {
            ClearBotAhMarket(bot->GetGUID());
            return;
        }
        ContinueWalk(bot, state->second, nowMs, IntervalMs(sPlayerbotAIConfig.ahMarketInterval));
        return;
    }

    if (!SweepCycleDue(nowMs, Cycle().lastCycleMs, sPlayerbotAIConfig.ahMarketInterval))
        return;

    if (!MarketEnabled())
    {
        // One check per interval while the gate is off; enabling it takes effect on the next one.
        Cycle().lastCycleMs = nowMs;
        return;
    }
    RunCycle(nowMs);
}

bool HasActiveErrand(Player const* bot)
{
    if (!bot)
        return false;
    auto const itr = States().find(bot->GetGUID());
    return itr != States().end() && (itr->second.walking || itr->second.leaseUntilMs != 0);
}

void ClearBotAhMarket(ObjectGuid const& botGuid)
{
    States().erase(botGuid);
}

} // namespace ah_market
} // namespace tbhost
