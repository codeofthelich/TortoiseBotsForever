#pragma once

#include <algorithm>
#include <cstdint>

namespace ai
{
    inline uint32_t const kAhSellBlacklistDefault = 18256;

    // Owner-editable blocklist (AiPlayerbot.AhSellBlacklist): exact id match.
    // Works on any id container so bot inventory, vendor-flip and synthetic
    // supply checks share this one rule.
    template <typename Container>
    inline bool AhItemSellBlacklisted(uint32_t itemId, Container const& blacklist)
    {
        return std::find(blacklist.begin(), blacklist.end(), itemId) != blacklist.end();
    }

    // Owner rule: an item has unlimited vendor stock when ANY vendor sells it
    // without a stock limit, even if other vendors limit it (Imbued Vial:
    // 60 unlimited rows alongside 14 limited ones still counts).
    inline bool AhUnlimitedVendorStock(bool soldByAnyVendorWithoutLimit)
    {
        return soldByAnyVendorWithoutLimit;
    }

    // A green/blue weapon or armour piece the bot will not wear (not soulbound,
    // not equipped, not a quest/keep/upgrade item, not a tool or reserved trade
    // good) is worth listing even when the item-usage value would vendor it.
    inline bool AhMarketGearSellable(std::uint32_t itemClass, std::uint32_t quality, bool soulbound,
        bool equipped, bool conjured, bool nonEmptyBag, bool professionTool, bool reservedTradeGood, bool wantedByBot)
    {
        constexpr std::uint32_t kClassWeapon = 2;
        constexpr std::uint32_t kClassArmor = 4;
        constexpr std::uint32_t kQualityUncommon = 2;
        if (itemClass != kClassWeapon && itemClass != kClassArmor)
            return false;
        if (quality < kQualityUncommon)
            return false;
        if (soulbound || equipped || conjured || nonEmptyBag)
            return false;
        if (professionTool || reservedTradeGood || wantedByBot)
            return false;
        return true;
    }
} // namespace ai
