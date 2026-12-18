
#include "playerbot/playerbot.h"
#include "playerbot/PerformanceMonitor.h"
#include "AhAction.h"
#include "playerbot/strategy/values/ItemCountValue.h"
#include "playerbot/RandomItemMgr.h"
#include "playerbot/strategy/values/BudgetValues.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/strategy/ItemVisitors.h"
#include "playerbot/TravelMgr.h"
#include "playerbot/ChatLinkScan.h"
#include "host/TbAhHelpers.h"
#include "runtime/policy/ah/AhSellPolicy.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbHostAuction.h"
#include "host/TbHostAhMarketBuyPure.h"
#include "host/gear/TbGearSourceTier.h"
#include "runtime/GearEffectiveLevelPolicy.h"
#include "AuctionHouseMgr.h"

#include <unordered_map>

using namespace ai;

#include "host/TbAhActionHelpers.h"

namespace
{
std::string TrimCopy(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.pop_back();
    return s;
}

std::string LowerCopy(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Creature* FindNearbyAuctioneer(PlayerbotAI* ai, Player* bot)
{
    std::list<ObjectGuid> npcs = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("nearest npcs")->Get();
    for (ObjectGuid const& guid : npcs)
        if (Creature* npc = tbhost::ah::NpcIfCanInteract(bot, guid))
            return npc;
    return nullptr;
}

uint64 LowestMarketUnitPrice(std::vector<tbhost::ah::AhListingView> const& listings)
{
    uint64 best = 0;
    for (tbhost::ah::AhListingView const& l : listings)
    {
        if (l.unitPrice == 0)
            continue;
        if (best == 0 || l.unitPrice < best)
            best = l.unitPrice;
    }
    return best;
}

bool MatchesItemQuery(Item* item, std::string const& query)
{
    if (!item)
        return false;
    std::string const q = TrimCopy(query);
    if (q.empty() || q == "vendor" || q == "all")
        return true;
    ItemTemplate const* proto = item->GetTemplate();
    if (!proto)
        return false;
    if (std::all_of(q.begin(), q.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        return proto->GetId() == static_cast<uint32>(std::stoul(q));
    return LowerCopy(proto->GetDefaultLocaleName()).find(LowerCopy(q)) != std::string::npos;
}

bool CanUseItemNow(Player* bot, ItemTemplate const* proto, uint32& outEffectiveRequiredLevel)
{
    outEffectiveRequiredLevel = TortoiseBots::GearEffectiveRequiredLevel(tbhost::GetItemRequiredLevel(proto),
        proto->GetBaseItemLevel());
    if (outEffectiveRequiredLevel > bot->GetLevel())
        return false;
    if (bot->CanUseItem(proto) != EQUIP_ERR_OK)
        return false;
    uint32 const skill = proto->GetSkill();
    return skill == 0 || bot->GetSkillValue(skill) != 0;
}
} // namespace

bool AhAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    std::string text = TrimCopy(event.GetParam());

    tbhost::ah::SetLastFailCode(bot, "");
    if (!tbhost::ah::IsWorldAuctionEnabled())
    {
        tbhost::ah::SetLastFailCode(bot, "auction-disabled");
        ai->TellPlayerNoFacing(requester, "Auction house is disabled");
        return false;
    }

    tbhost::ah::ConfirmPendingPosts(bot);

    Creature* auctioneer = FindNearbyAuctioneer(ai, bot);
    if (!auctioneer)
    {
        tbhost::ah::SetLastFailCode(bot, "no-auctioneer");
        ai->TellPlayerNoFacing(requester, "Cannot find faction auctioneer nearby");
        return false;
    }

    bool const doneAuction = ExecuteCommand(requester, text, auctioneer);

    // Park the AH purpose after a fruitless RPG seller visit so the bot does not
    // keep re-picking the auction house while every item fails deposit/price checks.
    if (!doneAuction && LowerCopy(text) == "vendor" && event.getSource() == "rpg action" && getName() == "ah")
    {
        std::string const purposeKey = std::to_string(static_cast<uint32>(TravelDestinationPurpose::AH));
        SET_AI_VALUE2(bool, "no active travel destinations", purposeKey, true);
        SET_AI_VALUE2(time_t, "manual time", "no travel purpose until::" + purposeKey, time(0) + 10 * MINUTE);
    }

    return doneAuction;
}

bool AhAction::ExecuteCommand(Player* requester, std::string text, Unit* auctioneerUnit)
{
    Creature* auctioneer = auctioneerUnit ? auctioneerUnit->ToCreature() : nullptr;
    if (!auctioneer || !tbhost::ah::IsFactionAuctionHouse(auctioneer))
        return false;

    std::string const trimmed = TrimCopy(text);
    if (LowerCopy(trimmed) == "list")
    {
        uint32 soldCount = 0;
        std::vector<tbhost::ah::AhOwnedView> const owned = tbhost::ah::Owned(bot, auctioneer, &soldCount);
        std::ostringstream out;
        out << "AH owned=" << owned.size() << " sold=" << soldCount;
        for (tbhost::ah::AhOwnedView const& o : owned)
            out << " [id=" << o.auctionId << " item=" << o.itemId << " x" << o.count << " price=" << o.buyoutOrUnitPrice << "]";
        ai->TellPlayerNoFacing(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        return true;
    }

    std::string itemFilter = trimmed;
    if (LowerCopy(itemFilter) == "sell")
        itemFilter.clear();
    else if (LowerCopy(itemFilter).rfind("sell ", 0) == 0)
        itemFilter = TrimCopy(itemFilter.substr(5));

    std::string const lowerFilter = LowerCopy(itemFilter);
    bool const isExplicitSell = !itemFilter.empty() && lowerFilter != "vendor" && lowerFilter != "all";

    std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", "all");
    uint32 freeMoney = AI_VALUE2(uint32, "free money for", static_cast<uint32>(NeedMoneyFor::ah));
    bool postedAny = false;
    std::string lastSellFail;

    for (Item* item : items)
    {
        if (!item || !MatchesItemQuery(item, itemFilter))
            continue;

        ItemTemplate const* proto = item->GetTemplate();
        if (!proto)
            continue;

        // Order stock is never listed, whatever the item class and whatever
        // an explicit sell word says.
        if (tbhost::guild_orders::IsItemReservedForOrder(bot, proto->GetId()))
        {
            if (lastSellFail.empty())
                lastSellFail = "order-stock";
            continue;
        }

        RESET_AI_VALUE2(ItemUsage, "item usage", ItemQualifier(item).GetQualifier());
        ItemUsage const usage = AI_VALUE2(ItemUsage, "item usage", ItemQualifier(item).GetQualifier());
        bool const isUpgrade = (usage == ItemUsage::ITEM_USAGE_EQUIP || usage == ItemUsage::ITEM_USAGE_BAD_EQUIP);
        uint32 const stackable = tbhost::GetItemStackable(proto);
        bool const isCommodity = stackable > 1;
        uint32 const count = item->GetCount();
        uint64 const deposit = tbhost::ah::GetDeposit(bot, auctioneer, item, count, kAhDefaultRunTimeMinutes, isCommodity);
        std::vector<tbhost::ah::AhListingView> const market = tbhost::ah::QueryMarketByItemId(bot, auctioneer, proto->GetId());

        AhSellInput in;
        in.itemId = proto->GetId();
        in.itemClass = proto->GetClass();
        in.maxStackSize = stackable;
        in.count = count;
        in.vendorSellPrice = proto->GetSellPrice();
        in.depositTotal = deposit;
        in.marketLowestUnitPrice = LowestMarketUnitPrice(market);
        in.unitValue = tbhost::ah::UnitValue(proto);
        in.freeMoneyForAh = freeMoney;
        in.soulbound = item->IsSoulBound();
        in.equipped = item->IsEquipped();
        in.conjured = proto->HasFlag(ITEM_FLAG_CONJURED);
        in.nonEmptyBag = item->IsNotEmptyBag();
        in.isW6aUpgrade = isUpgrade;
        in.blacklisted = AhItemSellBlacklisted(proto->GetId(), sPlayerbotAIConfig.ahSellBlacklist);
        in.reservedTradeGood = tbhost::ah::IsTradeGoodReserved(bot, proto->GetId(), proto->GetClass());
        in.explicitItem = isExplicitSell;
        in.isUsageAh = (usage == ItemUsage::ITEM_USAGE_AH);
        in.isProfessionTool = IsAhProfessionTool(proto->GetId(), ItemUsageValue::IsCraftingTool(proto->GetId()));
        bool const keepsItem = usage != ItemUsage::ITEM_USAGE_AH && usage != ItemUsage::ITEM_USAGE_BROKEN_AH &&
            usage != ItemUsage::ITEM_USAGE_VENDOR && usage != ItemUsage::ITEM_USAGE_NONE;
        in.unusableGear = AhMarketGearSellable(proto->GetClass(), proto->GetQuality(), item->IsSoulBound(),
            item->IsEquipped(), proto->HasFlag(ITEM_FLAG_CONJURED), item->IsNotEmptyBag(),
            in.isProfessionTool, in.reservedTradeGood, keepsItem);
        in.worldAuctionEnabled = tbhost::ah::IsWorldAuctionEnabled();

        AhSellDecision const decision = DecideAhSell(in);
        if (!decision.shouldPost)
        {
            if (lastSellFail.empty())
                lastSellFail = decision.reason;
            continue;
        }

        std::string failReason;
        if (tbhost::ah::PostFromDecision(bot, auctioneer, item, count, decision, &failReason))
        {
            postedAny = true;
            if (deposit <= freeMoney)
                freeMoney -= static_cast<uint32>(deposit);
            else
                freeMoney = 0;
            if (isExplicitSell)
                break;
        }
        else if (!failReason.empty())
        {
            lastSellFail = failReason;
        }
    }

    if (!postedAny && !lastSellFail.empty())
        tbhost::ah::SetLastFailCode(bot, lastSellFail);

    return postedAny;
}

bool AhAction::PostItem(Player* /*requester*/, Item* /*item*/, uint32 /*price*/, Unit* /*auctioneer*/, uint32 /*time*/)
{
    return false;
}


bool AhBidAction::ExecuteCommand(Player* requester, std::string text, Unit* auctioneerUnit)
{
    Creature* auctioneer = auctioneerUnit ? auctioneerUnit->ToCreature() : nullptr;
    if (!auctioneer || !tbhost::ah::IsFactionAuctionHouse(auctioneer))
        return false;

    std::string query = TrimCopy(text);
    if (LowerCopy(query).rfind("buy ", 0) == 0)
        query = TrimCopy(query.substr(4));

    uint32 requestedQty = 0;
    size_t const lastSpace = query.rfind(' ');
    if (lastSpace != std::string::npos)
    {
        std::string const tail = TrimCopy(query.substr(lastSpace + 1));
        if (!tail.empty() && std::all_of(tail.begin(), tail.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        {
            requestedQty = static_cast<uint32>(std::stoul(tail));
            query = TrimCopy(query.substr(0, lastSpace));
        }
    }

    if (query.empty())
        return false;

    if (LowerCopy(query) == "vendor")
    {
        static uint32 vendorPageOffset = 0;
        uint32 const offset = vendorPageOffset;
        uint32 totalBuckets = 0;
        std::vector<tbhost::ah::AhListingView> page =
            tbhost::ah::QueryMarketByName(bot, auctioneer, "", offset, &totalBuckets);
        vendorPageOffset = tbhost::ah_market::NextPageOffset(offset, page.empty(), totalBuckets);
        if (page.empty() && offset > 0)
            page = tbhost::ah::QueryMarketByName(bot, auctioneer, "", 0);

        std::vector<tbhost::ah::AhListingView> cheapestPerItem;
        std::unordered_map<uint32, size_t> itemIndex;
        for (tbhost::ah::AhListingView const& l : page)
        {
            if (l.itemId == 0 || l.isCommodity || l.buyoutPrice == 0 || l.isOwn)
                continue;
            auto inserted = itemIndex.emplace(l.itemId, cheapestPerItem.size());
            if (inserted.second)
                cheapestPerItem.push_back(l);
            else if (l.buyoutPrice < cheapestPerItem[inserted.first->second].buyoutPrice)
                cheapestPerItem[inserted.first->second] = l;
        }

        uint32 const budget = AI_VALUE2(uint32, "free money for", static_cast<uint32>(NeedMoneyFor::ah));
        bool const worldAuctionEnabled = tbhost::ah::IsWorldAuctionEnabled();
        uint32 probed = 0;
        std::string lastFailReason;

        for (tbhost::ah::AhListingView const& l : cheapestPerItem)
        {
            if (probed >= tbhost::ah_market::kBuyCandidatesPerPage)
                break;

            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(l.itemId);
            if (!proto)
                continue;

            uint64 const unitValue = tbhost::ah::UnitValue(proto);
            uint64 const maxUnitPrice = AhComputeMaxUnitPrice(unitValue, proto->GetBuyPrice(), proto->GetSellPrice());

            tbhost::ah_market::BuyCandidateInput candIn;
            candIn.itemClass = proto->GetClass();
            candIn.inventoryType = static_cast<uint32>(proto->GetInventoryType());
            candIn.quality = proto->GetQuality();
            candIn.itemLevel = proto->GetBaseItemLevel();
            candIn.botLevel = bot->GetLevel();
            candIn.canUse = CanUseItemNow(bot, proto, candIn.requiredLevel);
            candIn.hasNonOwnListing = true;
            candIn.unitPrice = l.buyoutPrice;
            candIn.maxUnitPrice = maxUnitPrice;
            candIn.maxSpendPerBot = sPlayerbotAIConfig.ahMarketMaxSpendPerBot;
            candIn.botMoney = bot->GetMoney();
            candIn.maxSpendPercentOfGold = sPlayerbotAIConfig.ahMarketMaxSpendPercent;
            candIn.maxItemLevelAboveLevel = sPlayerbotAIConfig.ahMarketBuyMaxItemLevelAboveLevel;
            candIn.globalMaxItemLevel = sPlayerbotAIConfig.randomGearMaxLevel;
            candIn.isPvp = TortoiseBots::gear::GearItemIsPvp(proto->GetId());
            candIn.isRaid = TortoiseBots::gear::GearItemIsRaid(proto->GetId());
            if (!tbhost::ah_market::IsBuyOfferEligible(candIn))
                continue;
            if (budget < l.buyoutPrice)
                continue;

            ++probed;
            if (AI_VALUE2(ItemUsage, "item usage", ItemQualifier(l.itemId).GetQualifier()) != ItemUsage::ITEM_USAGE_EQUIP)
                continue;
            uint8 slot = ItemUsageValue::GetPreferredEquipSlot(bot, nullptr, proto, ai);
            if (slot == NULL_SLOT || slot >= EQUIPMENT_SLOT_END)
                continue;
            if (Item* oldItem = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            {
                if (ItemTemplate const* oldProto = oldItem->GetTemplate())
                {
                    candIn.hasEquipped = true;
                    candIn.equippedItemLevel = oldProto->GetBaseItemLevel();
                    candIn.equippedQuality = oldProto->GetQuality();
                }
            }
            candIn.coreUpgrade = true;
            if (!tbhost::ah_market::IsBuyCandidate(candIn))
                continue;

            AhBuyInput in;
            in.auctionId = l.auctionId;
            in.itemId = l.itemId;
            in.isCommodity = false;
            in.isOwnAuction = false;
            in.buyoutOrUnitPrice = l.buyoutPrice;
            in.isNeededMatOrExplicit = true;
            in.budgetCopper = budget;
            in.maxUnitPrice = maxUnitPrice;
            in.worldAuctionEnabled = worldAuctionEnabled;
            in.count = l.count ? l.count : 1;

            AhBuyDecision const decision = DecideAhBuy(in);
            if (!decision.shouldBuy)
            {
                lastFailReason = decision.reason;
                continue;
            }

            std::string failReason;
            if (tbhost::ah::BuyFromDecision(bot, auctioneer, l, decision, &failReason))
            {
                if (proto->GetClass() == ITEM_CLASS_WEAPON || proto->GetClass() == ITEM_CLASS_ARMOR)
                    ai->DoSpecificAction("equip upgrades", Event(), true);
                std::ostringstream out;
                out << "Bought item=" << l.itemId << " x" << decision.buyQuantity << " for " << decision.totalPrice << "c on AH";
                ai->TellPlayerNoFacing(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                return true;
            }
            if (!failReason.empty())
                lastFailReason = failReason;
        }

        tbhost::ah::SetLastFailCode(bot, lastFailReason.empty() ? "no-upgrade" : lastFailReason);
        return false;
    }

    std::vector<tbhost::ah::AhListingView> listings;
    if (std::all_of(query.begin(), query.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
    {
        listings = tbhost::ah::QueryMarketByItemId(bot, auctioneer, static_cast<uint32>(std::stoul(query)));
    }
    else
    {
        std::vector<tbhost::ah::AhListingView> const raw = tbhost::ah::QueryMarketByName(bot, auctioneer, query);
        std::vector<AhItemCandidate> candidates;
        candidates.reserve(raw.size());
        for (tbhost::ah::AhListingView const& l : raw)
        {
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(l.itemId);
            if (!proto)
                continue;
            candidates.push_back({ l.itemId, proto->GetDefaultLocaleName() });
        }
        AhResolveItemResult const resolved = ResolveAhBuyItemId(query, candidates);
        if (!resolved.ok)
        {
            tbhost::ah::SetLastFailCode(bot, resolved.failCode);
            ai->TellPlayerNoFacing(requester, std::string("AH buy failed: ") + resolved.failCode);
            return false;
        }
        for (tbhost::ah::AhListingView const& l : raw)
            if (l.itemId == resolved.itemId)
                listings.push_back(l);
    }

    if (listings.empty())
    {
        tbhost::ah::SetLastFailCode(bot, "no-match");
        return false;
    }

    std::sort(listings.begin(), listings.end(), [](tbhost::ah::AhListingView const& a, tbhost::ah::AhListingView const& b)
    {
        return a.unitPrice < b.unitPrice;
    });

    uint32 const budget = AI_VALUE2(uint32, "free money for", static_cast<uint32>(NeedMoneyFor::anything));
    bool const worldAuctionEnabled = tbhost::ah::IsWorldAuctionEnabled();
    std::string lastFailReason;

    for (tbhost::ah::AhListingView const& l : listings)
    {
        if (l.isOwn || l.unitPrice == 0)
            continue;

        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(l.itemId);
        uint64 const unitValue = proto ? tbhost::ah::UnitValue(proto) : 0;
        uint64 const buyPrice = proto ? proto->GetBuyPrice() : 0;
        uint64 const sellPrice = proto ? proto->GetSellPrice() : 0;

        AhBuyInput in;
        in.auctionId = l.auctionId;
        in.itemId = l.itemId;
        in.isCommodity = l.isCommodity;
        in.isOwnAuction = l.isOwn;
        in.buyoutOrUnitPrice = l.isCommodity ? l.unitPrice : l.buyoutPrice;
        in.isNeededMatOrExplicit = true;
        in.budgetCopper = budget;
        in.maxUnitPrice = AhComputeMaxUnitPrice(unitValue, buyPrice, sellPrice);
        in.worldAuctionEnabled = worldAuctionEnabled;

        if (l.isCommodity)
        {
            uint32 const want = requestedQty ? requestedQty : 1;
            in.count = AhClampCommodityBuyQty(want, l.count, l.unitPrice, budget);
        }
        else
        {
            in.count = l.count ? l.count : 1;
        }

        AhBuyDecision const decision = DecideAhBuy(in);
        if (!decision.shouldBuy)
        {
            lastFailReason = decision.reason;
            continue;
        }

        std::string failReason;
        if (tbhost::ah::BuyFromDecision(bot, auctioneer, l, decision, &failReason))
        {
            if (!l.isCommodity && proto &&
                (proto->GetClass() == ITEM_CLASS_WEAPON || proto->GetClass() == ITEM_CLASS_ARMOR))
                ai->DoSpecificAction("equip upgrades", Event(), true);
            std::ostringstream out;
            out << "Bought item=" << l.itemId << " x" << decision.buyQuantity << " for " << decision.totalPrice << "c on AH";
            ai->TellPlayerNoFacing(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            return true;
        }
        if (!failReason.empty())
            lastFailReason = failReason;
    }

    if (!lastFailReason.empty())
        tbhost::ah::SetLastFailCode(bot, lastFailReason);

    return false;
}


bool AhBidAction::BidItem(Player* /*requester*/, AuctionEntry* /*auction*/, uint32 /*price*/, Unit* /*auctioneer*/, bool /*isBuyout*/, std::string /*reason*/)
{
    return false;
}


bool AhCancelAction::ExecuteCommand(Player* requester, std::string text, Unit* auctioneerUnit)
{
    Creature* auctioneer = auctioneerUnit ? auctioneerUnit->ToCreature() : nullptr;
    if (!auctioneer || !tbhost::ah::IsFactionAuctionHouse(auctioneer))
        return false;

    std::string target = TrimCopy(text);
    if (LowerCopy(target).rfind("cancel ", 0) == 0)
        target = TrimCopy(target.substr(7));

    bool const cancelAll = target.empty() || LowerCopy(target) == "all";
    uint32 targetId = 0;
    if (!cancelAll && std::all_of(target.begin(), target.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        targetId = static_cast<uint32>(std::stoul(target));

    std::vector<tbhost::ah::AhOwnedView> const owned = tbhost::ah::Owned(bot, auctioneer, nullptr);
    bool anyCancelled = false;
    for (tbhost::ah::AhOwnedView const& o : owned)
    {
        if (!cancelAll && targetId && o.auctionId != targetId)
            continue;
        if (!cancelAll && !targetId)
        {
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(o.itemId);
            if (!proto || LowerCopy(proto->GetDefaultLocaleName()).find(LowerCopy(target)) == std::string::npos)
                continue;
        }
        std::string failReason;
        if (tbhost::ah::Cancel(bot, auctioneer, o.auctionId, o.itemId, &failReason))
        {
            anyCancelled = true;
            std::ostringstream out;
            out << "Cancelled auction id=" << o.auctionId << " item=" << o.itemId;
            ai->TellPlayerNoFacing(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            if (targetId)
                break;
        }
    }
    return anyCancelled;
}

bool AhCancelAction::CancelAuctionEntry(Player* /*requester*/, AuctionEntry* /*auction*/, Unit* /*auctioneer*/)
{
    return false;
}


