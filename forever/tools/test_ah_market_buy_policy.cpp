// Pure unit tests for the automatic AH market buyer rules (TbHostAhMarketBuyPure.h).
// Build & run from repo root:
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_ah_market_buy_policy.cpp -o /tmp/test_ah_market_buy_policy && /tmp/test_ah_market_buy_policy

#include "forever/src/host/TbHostAhMarketBuyPure.h"

#include <cassert>
#include <cstdint>
#include <iostream>

int main()
{
    int passed = 0;
    using namespace tbhost::ah_market;

    BuyCandidateInput base;
    base.itemClass = kItemClassWeapon;
    base.inventoryType = 13; // INVTYPE_WEAPON
    base.quality = kQualityUncommon;
    base.requiredLevel = 10;
    base.botLevel = 20;
    base.itemLevel = 15;
    base.maxItemLevelAboveLevel = 5;
    base.canUse = true;
    base.hasNonOwnListing = true;
    base.unitPrice = 300;
    base.maxUnitPrice = 300;

    // 1. Failing case first: a listing over the price ceiling is never a candidate (the `ah bid` action would refuse it).
    {
        assert(IsBuyCandidate(base));
        BuyCandidateInput over = base;
        over.unitPrice = 301;
        assert(!IsBuyCandidate(over));
        ++passed;
    }

    // 2. Only a non-own, usable, equippable, uncommon-or-better weapon or armour piece the bot can wear is considered.
    {
        struct Block { std::uint32_t BuyCandidateInput::*field; std::uint32_t value; char const* name; };
        Block itemBlocks[] = {
            { &BuyCandidateInput::itemClass, 7, "trade goods class" },
            { &BuyCandidateInput::itemClass, 0, "consumable class" },
            { &BuyCandidateInput::quality, 1, "common quality" },
            { &BuyCandidateInput::inventoryType, kInventoryNonEquip, "non-equip inventory type" },
            { &BuyCandidateInput::requiredLevel, 21, "required level above the bot" },
        };
        for (Block const& b : itemBlocks)
        {
            BuyCandidateInput in = base;
            in.*(b.field) = b.value;
            if (IsBuyCandidate(in))
            {
                std::cerr << "candidate accepted with " << b.name << "\n";
                return 1;
            }
        }

        BuyCandidateInput noUse = base;
        noUse.canUse = false;
        assert(!IsBuyCandidate(noUse));
        BuyCandidateInput ownOnly = base;
        ownOnly.hasNonOwnListing = false;
        assert(!IsBuyCandidate(ownOnly));
        BuyCandidateInput armor = base;
        armor.itemClass = kItemClassArmor;
        armor.inventoryType = 5; // INVTYPE_CHEST
        assert(IsBuyCandidate(armor));
        BuyCandidateInput uncommon = base;
        uncommon.quality = 3;
        assert(IsBuyCandidate(uncommon));
        ++passed;
    }

    // 3. AiPlayerbot.AhMarketMaxSpendPerBot caps a single purchase; 0 means no cap.
    {
        BuyCandidateInput capped = base;
        capped.maxSpendPerBot = 250;
        assert(!IsBuyCandidate(capped));
        capped.unitPrice = 250;
        assert(IsBuyCandidate(capped));
        BuyCandidateInput unlimited = capped;
        unlimited.maxSpendPerBot = 0;
        unlimited.unitPrice = 100000;
        unlimited.maxUnitPrice = 100000;
        assert(IsBuyCandidate(unlimited));
        ++passed;
    }

    // 4. The chance roll is per pass: 0 never buys, 100 always does, otherwise the roll is compared as a percentage.
    {
        assert(!BuyChancePasses(0, 0));
        assert(!BuyChancePasses(0, 99));
        assert(BuyChancePasses(100, 99));
        assert(BuyChancePasses(100, 0));
        assert(BuyChancePasses(10, 9));
        assert(!BuyChancePasses(10, 10));
        assert(!BuyChancePasses(50, 50));
        assert(BuyChancePasses(50, 49));
        ++passed;
    }

    // 5. Pages advance by the bucket cap and restart after an empty page or at the house's bucket total
    // (so an offset past the last bucket is never handed to the core).
    {
        assert(NextPageOffset(0, false) == kMarketPageBuckets);
        assert(NextPageOffset(kMarketPageBuckets, false) == 2 * kMarketPageBuckets);
        assert(NextPageOffset(150, true) == 0);
        assert(NextPageOffset(0, false, 70) == kMarketPageBuckets);
        assert(NextPageOffset(kMarketPageBuckets, false, 70) == 0);
        assert(NextPageOffset(0, false, kMarketPageBuckets) == 0);
        assert(NextPageOffset(0, false, kMarketPageBuckets + 1) == kMarketPageBuckets);
        ++passed;
    }

    // 6. Each auction house keeps its own page cursor: alternating buyers at two houses still reach every page.
    {
        HousePageCursors pages;
        std::uint32_t const houseA = 2;
        std::uint32_t const houseB = 6;
        std::uint32_t const total = 2 * kMarketPageBuckets;
        assert(pages.Offset(houseA) == 0);
        assert(pages.Offset(houseB) == 0);
        for (int pass = 0; pass < 4; ++pass)
        {
            std::uint32_t const houseId = (pass % 2 == 0) ? houseA : houseB;
            std::uint32_t const offset = pages.Offset(houseId);
            assert(offset == ((pass / 2) % 2 == 0 ? 0 : kMarketPageBuckets));
            pages.Advance(houseId, offset, false, total);
        }
        pages.Advance(houseA, 0, false, total);
        pages.Advance(houseB, kMarketPageBuckets, true, total);
        assert(pages.Offset(houseB) == 0);
        assert(pages.Offset(houseA) == kMarketPageBuckets);
        ++passed;
    }

    // 7. Item level band: level + RandomGearMaxItemLevelAboveLevel, with the optional global ceiling.
    {
        BuyCandidateInput in = base;
        in.maxItemLevelAboveLevel = 5;
        in.itemLevel = 25;
        assert(IsBuyCandidate(in));
        in.itemLevel = 26;
        assert(!IsBuyCandidate(in));
        in.itemLevel = 22;
        in.globalMaxItemLevel = 22;
        assert(IsBuyCandidate(in));
        in.itemLevel = 23;
        assert(!IsBuyCandidate(in));
        ++passed;
    }

    // 8. PvP and raid offers are never bought; usable-now (required level) is enforced.
    {
        BuyCandidateInput pvp = base;
        pvp.isPvp = true;
        assert(!IsBuyCandidate(pvp));
        BuyCandidateInput raid = base;
        raid.isRaid = true;
        assert(!IsBuyCandidate(raid));
        BuyCandidateInput tooHigh = base;
        tooHigh.requiredLevel = 21;
        assert(!IsBuyCandidate(tooHigh));
        ++passed;
    }

    // 9. Upgrade: an empty slot takes a usable offer; an occupied slot needs a
    // class/role upgrade and a piece clearly better than the worn one.
    {
        BuyCandidateInput empty = base;
        empty.hasEquipped = false;
        empty.coreUpgrade = true;
        assert(IsBuyCandidate(empty));
        BuyCandidateInput notCore = empty;
        notCore.coreUpgrade = false;
        assert(!IsBuyCandidate(notCore));
        BuyCandidateInput worn = base;
        worn.hasEquipped = true;
        worn.coreUpgrade = true;
        worn.itemLevel = 15;
        worn.quality = 2;
        worn.equippedItemLevel = 15;
        worn.equippedQuality = 2;
        assert(IsBuyCandidate(worn)); // a stat-weight win at the same ilvl/quality
        worn.equippedQuality = 3;
        assert(!IsBuyCandidate(worn)); // lower quality, same ilvl
        worn.itemLevel = 16;
        worn.equippedItemLevel = 16;
        worn.equippedQuality = 3;
        assert(!IsBuyCandidate(worn)); // still lower quality at the same ilvl
        worn.itemLevel = 17;
        assert(IsBuyCandidate(worn)); // higher item level wins
        worn.itemLevel = 14;
        worn.equippedItemLevel = 16;
        worn.quality = 2;
        worn.equippedQuality = 2;
        assert(!IsBuyCandidate(worn)); // lower ilvl and same quality
        ++passed;
    }

    // 10. Budget: a percentage of current gold, the per-bot cap and the price ceiling all bound an offer.
    {
        BuyCandidateInput in = base;
        in.botMoney = 10000; // 1g
        in.maxSpendPercentOfGold = 25;
        in.unitPrice = 2500;
        in.maxUnitPrice = 100000;
        assert(IsBuyCandidate(in));
        in.unitPrice = 2501;
        assert(!IsBuyCandidate(in));
        in.maxSpendPercentOfGold = 0; // disabled
        assert(IsBuyCandidate(in));
        in.maxSpendPerBot = 2000;
        assert(!IsBuyCandidate(in));
        in.unitPrice = 2000;
        assert(IsBuyCandidate(in));
        in.botMoney = 0;
        in.maxSpendPerBot = 0;
        in.maxSpendPercentOfGold = 25;
        in.unitPrice = 1;
        assert(!IsBuyCandidate(in));
        assert(MaxGoldSpend(10000, 25) == 2500);
        assert(MaxGoldSpend(99, 50) == 49);
        assert(MaxBuyItemLevel(25, 1) == 26);
        ++passed;
    }

    std::cout << "PASS: test_ah_market_buy_policy (" << passed << " checks, 0 failed)\n";
    return 0;
}
