#pragma once
#include <cstdint>
#include <limits>

#include "VendorWeaponUpgradePolicy.h"
#include "runtime/PoolGearTopUpPolicy.h"

// Pure rules for the vendor gear-upgrade path of a free pool bot (issue
// #1284): a bot standing at a weapon/armour vendor while it has an empty or
// clearly outdated grey/white slot may spend its own spare gold on the best
// item that fits its level, class and role. Nothing is granted: the price
// comes out of the bot's purse, inside the existing "free money for gear"
// budget, and the item level respects the auction-buyer style cap.
//
// Core-free so the standalone g++ policy test can include it directly.

namespace ai
{
    // ItemPrototype.h ItemClass values.
    constexpr uint32_t VENDOR_GEAR_CLASS_WEAPON = 2;
    constexpr uint32_t VENDOR_GEAR_CLASS_ARMOR = 4;

    // True for every weapon, shield or armour piece the vendor pass may
    // consider. Tools and ammo keep the weapon-policy exclusions.
    inline bool IsVendorGearUpgradeCandidate(uint32_t itemClass, uint32_t itemSubClass)
    {
        if (itemClass == VENDOR_GEAR_CLASS_WEAPON)
            return IsVendorWeaponUpgradeCandidate(itemClass, itemSubClass);
        return itemClass == VENDOR_GEAR_CLASS_ARMOR;
    }

    // The slot wants an upgrade with the same rule as the pool gear top-up:
    // an empty slot, or a grey/white piece clearly below the bot's level.
    // Green or better is never replaced by this pass.
    inline bool VendorGearSlotWantsUpgrade(bool hasItem, uint32_t quality, uint32_t itemLevel,
        uint32_t botLevel)
    {
        return TortoiseBots::PoolGearTopUpSlot(hasItem, quality, itemLevel, botLevel);
    }

    // Highest item level the vendor pass may buy: bot level plus the
    // configured allowance, bounded by the global gear ceiling when set.
    // Mirrors the AH market buyer's MaxBuyItemLevel rule.
    inline uint32_t VendorGearItemLevelCap(uint32_t botLevel, uint32_t maxAboveLevel,
        uint32_t globalMaxItemLevel = 0)
    {
        uint64_t const cap = static_cast<uint64_t>(botLevel) + maxAboveLevel;
        uint32_t maxItemLevel = cap > std::numeric_limits<uint32_t>::max()
            ? std::numeric_limits<uint32_t>::max()
            : static_cast<uint32_t>(cap);
        if (globalMaxItemLevel > 0 && maxItemLevel > globalMaxItemLevel)
            maxItemLevel = globalMaxItemLevel;
        return maxItemLevel;
    }

    inline bool VendorGearItemLevelAllowed(uint32_t itemLevel, uint32_t botLevel,
        uint32_t maxAboveLevel, uint32_t globalMaxItemLevel = 0)
    {
        return itemLevel <= VendorGearItemLevelCap(botLevel, maxAboveLevel, globalMaxItemLevel);
    }

    // The bot must hold the price and have it inside the gear budget ("free
    // money for gear"): both the live purse and the budget are checked.
    inline bool VendorGearUpgradeAffordable(uint64_t price, uint64_t botMoney,
        uint64_t freeMoneyForGear)
    {
        return price <= botMoney && price <= freeMoneyForGear;
    }
}
