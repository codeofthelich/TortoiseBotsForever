#pragma once

// Pure rules for the automatic auction-house buyer scan. No core includes:
// forever/tools/test_ah_market_buy_policy.cpp builds this header on its own.

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>

namespace tbhost
{
namespace ah_market
{

// TbHostAuction::QueryMarketByName keeps the first 50 buckets of the house page.
inline constexpr std::uint32_t kMarketPageBuckets = 50;
// The bot's own "item usage" verdict is the expensive probe; cap how many a page may ask.
inline constexpr std::uint32_t kBuyCandidatesPerPage = 8;

// Values mirror ItemTemplate.h's enums on ForeverCore (ItemClass, InventoryType, ItemQuality).
inline constexpr std::uint32_t kItemClassWeapon = 2;
inline constexpr std::uint32_t kItemClassArmor = 4;
inline constexpr std::uint32_t kInventoryNonEquip = 0;
inline constexpr std::uint32_t kQualityUncommon = 2;

// AiPlayerbot.AhMarketChanceBuy: one percentage roll per buyer considered in a market pass.
inline bool BuyChancePasses(std::uint32_t chancePercent, std::uint32_t roll0to99)
{
    return chancePercent >= 100 || roll0to99 < chancePercent;
}

// The highest item level a bot of `botLevel` may buy: level + the configured
// allowance, still bounded by the global gear ceiling when one is set.
inline std::uint32_t MaxBuyItemLevel(std::uint32_t botLevel, std::uint32_t maxAboveLevel,
    std::uint32_t globalMaxItemLevel = 0)
{
    std::uint64_t const cap = static_cast<std::uint64_t>(botLevel) + maxAboveLevel;
    std::uint32_t maxItemLevel = cap > std::numeric_limits<std::uint32_t>::max()
        ? std::numeric_limits<std::uint32_t>::max()
        : static_cast<std::uint32_t>(cap);
    if (globalMaxItemLevel > 0 && maxItemLevel > globalMaxItemLevel)
        maxItemLevel = globalMaxItemLevel;
    return maxItemLevel;
}

// The copper a bot may spend on one offer when the cap is a percentage of
// its current gold. 0 disables the percentage cap.
inline std::uint64_t MaxGoldSpend(std::uint64_t botMoney, std::uint32_t percentOfGold)
{
    if (percentOfGold == 0)
        return std::numeric_limits<std::uint64_t>::max();
    if (percentOfGold >= 100)
        return botMoney;
    return (botMoney / 100) * percentOfGold + ((botMoney % 100) * percentOfGold) / 100;
}

struct BuyCandidateInput
{
    std::uint32_t itemClass = 0;
    std::uint32_t inventoryType = 0;
    std::uint32_t quality = 0;
    std::uint32_t requiredLevel = 0;
    std::uint32_t botLevel = 1;
    bool canUse = false;
    bool hasNonOwnListing = false; // a listing of this item not owned by the bot or its account
    std::uint64_t unitPrice = 0;   // cheapest such listing
    std::uint64_t maxUnitPrice = 0; // ai::AhComputeMaxUnitPrice for the item
    std::uint64_t maxSpendPerBot = 0; // AiPlayerbot.AhMarketMaxSpendPerBot, 0 = no cap
    std::uint32_t itemLevel = 0;
    std::uint32_t maxItemLevelAboveLevel = 0;
    std::uint32_t globalMaxItemLevel = 0;
    std::uint64_t botMoney = 0;
    std::uint32_t maxSpendPercentOfGold = 0; // AiPlayerbot.AhMarketMaxSpendPercent, 0 = off
    bool isPvp = false;
    bool isRaid = false;
    bool hasEquipped = false;
    std::uint32_t equippedItemLevel = 0;
    std::uint32_t equippedQuality = 0;
    bool coreUpgrade = true; // class/role/slot verdict from ItemUsage == EQUIP
};

// Cheap checks that do not need the bot's item-usage probe: an affordable,
// usable, non-PvP/non-raid uncommon-or-better weapon or armour piece inside
// the bot's item-level band.
inline bool IsBuyOfferEligible(BuyCandidateInput const& in)
{
    if (!in.hasNonOwnListing || !in.canUse)
        return false;
    if (in.inventoryType == kInventoryNonEquip)
        return false;
    if (in.itemClass != kItemClassWeapon && in.itemClass != kItemClassArmor)
        return false;
    if (in.quality < kQualityUncommon)
        return false;
    if (in.isPvp || in.isRaid)
        return false;
    if (in.requiredLevel > in.botLevel)
        return false;
    if (in.itemLevel > MaxBuyItemLevel(in.botLevel, in.maxItemLevelAboveLevel, in.globalMaxItemLevel))
        return false;
    if (in.unitPrice == 0 || in.unitPrice > in.maxUnitPrice)
        return false;
    if (in.maxSpendPerBot > 0 && in.unitPrice > in.maxSpendPerBot)
        return false;
    if (in.maxSpendPercentOfGold > 0 && in.unitPrice > MaxGoldSpend(in.botMoney, in.maxSpendPercentOfGold))
        return false;
    return true;
}

// Empty slot, or a clearly better piece than the worn one. `coreUpgrade`
// carries the class/role/spec legality and the stat-weight win from the
// engine's ItemUsage probe; the quality/item-level comparison keeps a lower
// piece from replacing a better one when the probe only sees a stat tie.
inline bool IsBuyUpgrade(bool hasEquipped, bool coreUpgrade, std::uint32_t newItemLevel,
    std::uint32_t newQuality, std::uint32_t oldItemLevel, std::uint32_t oldQuality)
{
    if (!coreUpgrade)
        return false;
    if (!hasEquipped)
        return true;
    if (newQuality > oldQuality || newItemLevel > oldItemLevel)
        return true;
    return newQuality == oldQuality && newItemLevel == oldItemLevel;
}

// Only a non-own, affordable, usable, in-band, non-PvP/non-raid weapon or
// armour piece that is an upgrade is worth a purchase.
inline bool IsBuyCandidate(BuyCandidateInput const& in)
{
    if (!IsBuyOfferEligible(in))
        return false;
    return IsBuyUpgrade(in.hasEquipped, in.coreUpgrade, in.itemLevel, in.quality,
        in.equippedItemLevel, in.equippedQuality);
}

// Buckets are paged by offset; an empty page or a next offset at/after the house's bucket total means the scan
// reached the end and starts over. Never hand the core an offset past its buckets (its result range does not
// clamp the offset and would read past the bucket list).
inline std::uint32_t NextPageOffset(std::uint32_t offset, bool pageEmpty, std::uint32_t totalBuckets = 0)
{
    if (pageEmpty)
        return 0;
    std::uint32_t const next = offset + kMarketPageBuckets;
    return (totalBuckets && next >= totalBuckets) ? 0 : next;
}

// One cursor per auction house: buyers rotating between different houses must not consume each other's pages.
class HousePageCursors
{
public:
    std::uint32_t Offset(std::uint32_t houseId) const
    {
        auto const it = offsets.find(houseId);
        return it == offsets.end() ? 0 : it->second;
    }

    void Advance(std::uint32_t houseId, std::uint32_t offset, bool pageEmpty, std::uint32_t totalBuckets = 0)
    {
        offsets[houseId] = NextPageOffset(offset, pageEmpty, totalBuckets);
    }

private:
    std::unordered_map<std::uint32_t, std::uint32_t> offsets;
};

} // namespace ah_market
} // namespace tbhost
