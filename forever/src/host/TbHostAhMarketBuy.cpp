// Buyer half of the automatic auction-house market: on a passed AiPlayerbot.AhMarketChanceBuy roll, free bots
// already standing at a faction auctioneer page the house, filter every item of the page cheaply, ask their own
// item-usage value about the affordable in-band weapon/armour candidates and buy a real upgrade through the existing
// `ah bid` action. It never teleports, walks or creates an item; own and same-account listings are skipped. A bought
// upgrade is equipped at once (the bid action runs `equip upgrades`) and logged with its slot and item-level change.
#include "host/TbCoreGlue.h"
#include "host/TbHostAhMarketBuy.h"
#include "host/TbHostAhMarketBuyPure.h"
#include "host/TbHostAhMarketPure.h"

#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/TbHostAuction.h"
#include "host/TbHostCapitalErrands.h"
#include "host/TbHostGuildMail.h"
#include "host/TbHostGuildOrderDisenchant.h"
#include "host/TbHostGuildOrderEnchant.h"
#include "host/TbHostGuildOrders.h"
#include "host/TbHostProfession.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/gear/TbGearSourceTier.h"

#include "slice/SliceLog.h"

#include "Creature.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "Map.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Random.h"
#include "SharedDefines.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/policy/ah/AhBuyPolicy.h"
#include "playerbot/strategy/AiObjectContext.h"
#include "playerbot/strategy/Value.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "runtime/GearEffectiveLevelPolicy.h"
#include "runtime/PlayerbotAIStorage.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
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

struct BuyerCycle
{
    HousePageCursors pages;
    std::uint32_t nextBuyer = 0;
};

BuyerCycle& Cycle()
{
    static BuyerCycle cycle;
    return cycle;
}

struct PageItem
{
    std::uint32_t itemId = 0;
    std::uint64_t cheapest = 0;
};

struct BuyerCandidate
{
    Player* bot = nullptr;
    Creature* auctioneer = nullptr;
};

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

// The organic model: a bot that reached the auctioneer on its own feet (an AH errand, the seller sweep, or standing
// in its capital). No walking and no teleport here.
bool AtFactionAuctioneer(Player* bot, Creature*& auctioneer)
{
    auctioneer = ah::FindNearestFactionAuctioneer(bot, INTERACTION_DISTANCE);
    return auctioneer && bot->GetDistance(auctioneer) <= INTERACTION_DISTANCE;
}

bool IsBuyerCandidate(Player* bot, Creature*& auctioneer)
{
    if (!bot->IsInWorld() || !bot->IsAlive() || bot->IsInCombat() || bot->duel != nullptr || bot->isMoving())
        return false;
    if (!TortoiseBots::BotMgr::Instance().IsFreePoolBot(bot->GetGUID()))
        return false;
    if (bot->GetGroup() != nullptr || !OpenWorldMap(bot) || BusyElsewhere(bot))
        return false;
    return AtFactionAuctioneer(bot, auctioneer);
}

std::vector<BuyerCandidate> FindBuyers()
{
    std::vector<BuyerCandidate> candidates;
    for (ObjectGuid const& guid : TortoiseBots::BotMgr::Instance().BotGuids())
    {
        Player* bot = TortoiseBots::BotMgr::Instance().FindBot(guid);
        if (!bot || bot->IsBeingTeleported())
            continue;
        Creature* house = nullptr;
        if (!IsBuyerCandidate(bot, house))
            continue;
        candidates.push_back({ bot, house });
    }
    return candidates;
}

// One cheapest non-own single-item price per item id, in the page's order (buckets are ordered by item id).
std::vector<PageItem> GroupPage(std::vector<ah::AhListingView> const& page)
{
    std::vector<PageItem> items;
    std::unordered_map<std::uint32_t, std::size_t> index;
    for (ah::AhListingView const& listing : page)
    {
        if (listing.itemId == 0 || listing.isCommodity || listing.buyoutPrice == 0)
            continue;
        if (listing.isOwn) // own or same-account, per TbHostAuction's listing view
            continue;
        auto inserted = index.emplace(listing.itemId, items.size());
        if (inserted.second)
            items.push_back({ listing.itemId, listing.buyoutPrice });
        else
            items[inserted.first->second].cheapest = std::min(items[inserted.first->second].cheapest, listing.buyoutPrice);
    }
    return items;
}

bool IsUpgradeFor(Player* buyer, std::uint32_t itemId)
{
    PlayerbotAI* pai = PlayerbotAIStorage::Instance().GetAI(buyer);
    if (!pai || !pai->GetAiObjectContext())
        return false;
    ai::Value<ai::ItemUsage>* value = pai->GetAiObjectContext()->GetValue<ai::ItemUsage>(
        "item usage", ai::ItemQualifier(itemId).GetQualifier());
    return value && value->Get() == ai::ItemUsage::ITEM_USAGE_EQUIP;
}

bool CanUseNow(Player* buyer, ItemTemplate const* proto, std::uint32_t& effectiveRequiredLevel)
{
    effectiveRequiredLevel = TortoiseBots::GearEffectiveRequiredLevel(tbhost::GetItemRequiredLevel(proto),
        proto->GetBaseItemLevel());
    if (effectiveRequiredLevel > buyer->GetLevel())
        return false;
    if (buyer->CanUseItem(proto) != EQUIP_ERR_OK)
        return false;
    std::uint32_t const skill = proto->GetSkill();
    if (skill != 0 && buyer->GetSkillValue(skill) == 0)
        return false;
    return true;
}

BuyCandidateInput MakeOfferInput(Player* buyer, ItemTemplate const* proto, std::uint64_t price)
{
    BuyCandidateInput in;
    in.itemClass = proto->GetClass();
    in.inventoryType = static_cast<std::uint32_t>(proto->GetInventoryType());
    in.quality = proto->GetQuality();
    in.itemLevel = proto->GetBaseItemLevel();
    in.botLevel = buyer->GetLevel();
    in.canUse = CanUseNow(buyer, proto, in.requiredLevel);
    in.hasNonOwnListing = true;
    in.unitPrice = price;
    in.maxUnitPrice = ai::AhComputeMaxUnitPrice(ah::UnitValue(proto), proto->GetBuyPrice(), proto->GetSellPrice());
    in.maxSpendPerBot = sPlayerbotAIConfig.ahMarketMaxSpendPerBot;
    in.botMoney = buyer->GetMoney();
    in.maxSpendPercentOfGold = sPlayerbotAIConfig.ahMarketMaxSpendPercent;
    in.maxItemLevelAboveLevel = sPlayerbotAIConfig.ahMarketBuyMaxItemLevelAboveLevel;
    in.globalMaxItemLevel = sPlayerbotAIConfig.randomGearMaxLevel;
    in.isPvp = TortoiseBots::gear::GearItemIsPvp(proto->GetId());
    in.isRaid = TortoiseBots::gear::GearItemIsRaid(proto->GetId());
    in.coreUpgrade = false;
    return in;
}

void BuyFor(Player* buyer, Creature* auctioneer, std::uint32_t maxOperations, std::uint64_t budgetUs,
    std::uint32_t chance, std::uint32_t roll)
{
    std::uint32_t const houseId = ah::FactionHouseId(auctioneer);
    std::uint32_t const offset = Cycle().pages.Offset(houseId);
    std::uint32_t totalBuckets = 0;
    std::vector<ah::AhListingView> const page = ah::QueryMarketByName(buyer, auctioneer, "", offset, &totalBuckets);
    Cycle().pages.Advance(houseId, offset, page.empty(), totalBuckets);
    std::vector<PageItem> const items = GroupPage(page);

    auto const started = std::chrono::steady_clock::now();
    std::uint32_t scanned = 0;
    std::uint32_t probed = 0;
    std::uint32_t bought = 0;
    std::uint64_t spent = 0;

    for (PageItem const& item : items)
    {
        ++scanned;
        if (probed >= maxOperations || probed >= kBuyCandidatesPerPage)
            break;

        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item.itemId);
        if (!proto || !tbhost::IsItemTemplateUsable(proto))
            continue;

        BuyCandidateInput in = MakeOfferInput(buyer, proto, item.cheapest);
        if (!IsBuyOfferEligible(in))
            continue;

        if (probed > 0)
        {
            auto const elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started).count();
            if (elapsedUs >= static_cast<std::int64_t>(budgetUs))
                break;
        }
        ++probed;

        if (!IsUpgradeFor(buyer, item.itemId))
            continue;

        PlayerbotAI* pai = PlayerbotAIStorage::Instance().GetAI(buyer);
        if (!pai)
            continue;
        uint8 slot = ai::ItemUsageValue::GetPreferredEquipSlot(buyer, nullptr, proto, pai);
        if (slot == NULL_SLOT || slot >= EQUIPMENT_SLOT_END)
            continue;
        Item* oldItem = buyer->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (oldItem && oldItem->GetTemplate())
        {
            in.hasEquipped = true;
            in.equippedItemLevel = oldItem->GetTemplate()->GetBaseItemLevel();
            in.equippedQuality = oldItem->GetTemplate()->GetQuality();
        }
        in.coreUpgrade = true;
        if (!IsBuyCandidate(in))
            continue;
        if (buyer->GetMoney() < item.cheapest)
            continue;

        std::uint64_t const moneyBefore = buyer->GetMoney();
        std::string const itemParam = std::to_string(item.itemId);
        if (!TortoiseBots::engine::RunAction(buyer, "ah bid", itemParam.c_str()))
            continue;

        ++bought;
        if (moneyBefore > buyer->GetMoney())
            spent += moneyBefore - buyer->GetMoney();
        std::uint32_t const oldIlvl = in.hasEquipped ? in.equippedItemLevel : 0;
        LogInfo(std::string("[W8] ah-market-buy bot=") + buyer->GetName() + " item=" +
            std::to_string(item.itemId) + " price=" + std::to_string(item.cheapest) +
            " slot=" + std::to_string(slot) + " old_ilvl=" + std::to_string(oldIlvl) +
            "->" + std::to_string(in.itemLevel));
        break;
    }

    LogInfo(std::string("[W8] ah-market-buy bot=") + buyer->GetName() + " chance=" + std::to_string(roll) +
        "/" + std::to_string(chance) + " page=" + std::to_string(offset) +
        " items=" + std::to_string(items.size()) + " scanned=" + std::to_string(scanned) +
        " probed=" + std::to_string(probed) + " bought=" + std::to_string(bought) +
        " spent=" + std::to_string(spent));
}

} // namespace

void RunBuyStep()
{
    if (!sPlayerbotAIConfig.ahMarketBuyer)
        return;

    std::vector<BuyerCandidate> const candidates = FindBuyers();
    if (candidates.empty())
    {
        LogInfo("[W8] ah-market-buy buyer=none page=0 scanned=0 bought=0");
        return;
    }

    std::uint32_t const chance = std::min<std::uint32_t>(sPlayerbotAIConfig.ahMarketChanceBuy, 100);
    std::uint32_t const batch = ClampBatchSize(sPlayerbotAIConfig.ahMarketBatchSize);
    std::uint32_t const maxOperations = std::clamp<std::uint32_t>(sPlayerbotAIConfig.ahMarketMaxOperations, 1, 256);
    std::uint64_t const budgetUs = std::clamp<std::uint32_t>(sPlayerbotAIConfig.ahMarketBudgetUs, 100, 20000);

    std::uint32_t const size = static_cast<std::uint32_t>(candidates.size());
    std::uint32_t const start = Cycle().nextBuyer % size;
    std::uint32_t const consider = std::min(batch, size);
    Cycle().nextBuyer = (start + consider) % size;

    for (std::uint32_t i = 0; i < consider; ++i)
    {
        BuyerCandidate const& candidate = candidates[(start + i) % size];
        std::uint32_t const roll = urand(0, 99);
        if (!BuyChancePasses(chance, roll))
        {
            LogInfo(std::string("[W8] ah-market-buy bot=") + candidate.bot->GetName() + " chance=" +
                std::to_string(roll) + "/" + std::to_string(chance) + " result=skipped");
            continue;
        }
        BuyFor(candidate.bot, candidate.auctioneer, maxOperations, budgetUs, chance, roll);
    }
}

} // namespace ah_market
} // namespace tbhost
