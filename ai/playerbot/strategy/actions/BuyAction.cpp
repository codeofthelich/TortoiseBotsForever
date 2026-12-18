
#include "playerbot/playerbot.h"
#include "playerbot/PerformanceMonitor.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbFeedback.h"
#include "BuyAction.h"
#include "SellAction.h"
#include "host/TbTownHelpers.h"
#include "playerbot/strategy/ItemVisitors.h"
#include "playerbot/strategy/values/ItemCountValue.h"
#include "playerbot/strategy/values/BudgetValues.h"
#include "../../policy/gear/VendorWeaponUpgradePolicy.h"
#include "../../policy/gear/VendorGearUpgradePolicy.h"
#include "Item.h"
#include "../../policy/gear/VendorBuyPolicy.h"
#include "../../policy/gear/SpecWeaponPolicy.h"
#include "runtime/policy/provision/AmmoCheatPolicy.h"
#include "playerbot/RandomItemMgr.h"
#include "runtime/HireLifecycle.h"
#include "playerbot/strategy/values/MountValues.h"
#include "../../../../runtime/AltBotService.h"
#include "../../../../runtime/AltBotPolicy.h"

using namespace ai;

bool BuyAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    // Issue #872: autonomous alts spend gold on trainer spells, repair and
    // flight paths only - never mount, bags, respec or other vendor buys
    // (B11). Companion orders via explicit item links keep today's behaviour;
    // the autonomous gate below only narrows the "buy useful" automation and
    // the weapon-upgrade pass.
    bool const isAltBot = TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID());
    bool buyUseful = false;
    ItemIds itemIds;
    std::string link = event.GetParam();

    if (link == "vendor")
        buyUseful = true;
    else
    {
        itemIds = chat->parseItems(link);
    }

    std::list<ObjectGuid> vendors = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest npcs")->Get();
    bool vendored = false, result = false;
    bool boughtWeapon = false;
    bool moneyNoted = false;   // one "cannot afford" notice per run, whatever number of vendors the bot visits

    UsageBoughtList bought;

    for (std::list<ObjectGuid>::iterator i = vendors.begin(); i != vendors.end(); ++i)
    {
        ObjectGuid vendorguid = *i;
        Creature *pCreature = tbhost::town::NpcIfCanInteract(bot, vendorguid, UNIT_NPC_FLAG_VENDOR);
        if (!pCreature)
            continue;
        // #404: skip flagged-but-stockless NPCs (e.g. entry 1650, no npc_vendor rows) so bots
        // neither buy from nor greet an error-spam vendor; quest service on the same NPC is unaffected.
        if (!SellAction::HasVendorStock(pCreature))
            continue;

        vendored = true;

        if (buyUseful)
        {
            //Items are evaluated from high-level to low level.
            //For each item the bot checks again if an item is useful.
            //Bot will buy until no useful items are left.

            VendorItemData const* tItems = pCreature->GetVendorItems();
            VendorItemData const* vItems = {};
            std::vector<VendorItem const*> m_items_sorted = tbhost::town::VendorItems(pCreature);
            if (m_items_sorted.empty())
                continue;

            m_items_sorted.erase(std::remove_if(m_items_sorted.begin(), m_items_sorted.end(), [](VendorItem const* i) {ItemTemplate const* proto = sObjectMgr->GetItemTemplate(i->item); return !proto; }), m_items_sorted.end());

            if (m_items_sorted.empty())
                continue;
            // #427: order vendor stock by live stat-weight score (best upgrade
            // first) with an item-level fallback when either side scores 0,
            // ported from donor BuyAction.cpp:69-88. Shields first for a
            // shieldless shield-spec bot (owner matrix: a prot bot must ALWAYS
            // have a shield), then the weight order. One weight lookup per
            // item per visit (O(stock)); the loop below reuses no cache.
            uint32 buySpecId = sRandomItemMgr.GetPlayerSpecId(bot, ai);
            if (!buySpecId)
                buySpecId = sRandomItemMgr.GetFallbackSpecId(bot->GetClass());
            bool const buyShieldNeed = ai::SpecUsesShieldOffHand(bot->GetClass(), sRandomItemMgr.GetSpecName(buySpecId)) &&
                !bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
            std::unordered_map<uint32, uint32> vendorScores;
            vendorScores.reserve(m_items_sorted.size());
            for (VendorItem const* scored : m_items_sorted)
                vendorScores[scored->item] = sRandomItemMgr.GetLiveStatWeight(bot, scored->item);
            std::sort(m_items_sorted.begin(), m_items_sorted.end(), [&vendorScores, buyShieldNeed](VendorItem const* i, VendorItem const* j)
            {
                ItemTemplate const* pi = sObjectMgr->GetItemTemplate(i->item);
                ItemTemplate const* pj = sObjectMgr->GetItemTemplate(j->item);
                if (!pi || !pj)
                    return false;
                uint32 const ri = ai::VendorShieldRank(buyShieldNeed, pi->GetClass(), pi->GetSubClass());
                uint32 const rj = ai::VendorShieldRank(buyShieldNeed, pj->GetClass(), pj->GetSubClass());
                if (ri != rj)
                    return ri < rj;
                return VendorBuyRanksFirst(vendorScores[i->item], pi->GetBaseItemLevel(), vendorScores[j->item], pj->GetBaseItemLevel());
            });

            bool const poolGearBuyer = !isAltBot && !ai->HasActivePlayerMaster() && !ai->HasRealPlayerMaster() &&
                sRandomBotFacade.IsRandomBot(bot) && !TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID());
            bool boughtGear = false;
            Player* const gearBot = bot;
            auto weakGearSlot = [gearBot](uint8 slot)
            {
                if (slot == EQUIPMENT_SLOT_BODY || slot == EQUIPMENT_SLOT_TABARD)
                    return false;
                Item* worn = gearBot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
                ItemTemplate const* wornProto = worn ? worn->GetTemplate() : nullptr;
                return ai::VendorGearSlotWantsUpgrade(wornProto != nullptr,
                    wornProto ? wornProto->GetQuality() : 0,
                    wornProto ? wornProto->GetBaseItemLevel() : 0, gearBot->GetLevel());
            };

            for (auto& tItem : m_items_sorted)
            {
                if (!(tItem && tbhost::town::CheckVendorItemAllowed(bot, pCreature, *tItem)))
                    continue;
                ItemTemplate const* proto = sObjectMgr->GetItemTemplate(tItem->item);
                if (!proto)
                    continue;

                // reputation discount
                uint32 price = uint32(floor(proto->GetBuyPrice() * bot->GetReputationPriceDiscount(pCreature)));

                // Owned and hired bots keep the earned vendor->AH flip of
                // limited-supply stock. A bot on the item cheat gets its stock
                // seeded without gold, so buying to relist only burns the
                // trainer purse.
                bool const canFlipAH = ai::VendorBuyAllowsAhFlip(ai->HasCheat(BotCheatMask::item)) &&
                    ItemUsageValue::IsWorthBuyingFromVendorToResellAtAH(proto, tItem->maxcount > 0);

                // Pool-bot gear pass (issue #1284): an empty or clearly outdated
                // grey/white slot is filled with the best vendor piece the bot
                // can use now, inside its gear budget and the buyer-style item
                // level cap. The cost is paid from the bot's own purse.
                if (!boughtGear && poolGearBuyer &&
                    ai::IsVendorGearUpgradeCandidate(proto->GetClass(), proto->GetSubClass()) &&
                    !ai->HasItemInInventory(proto->GetId()) &&
                    ai::VendorGearItemLevelAllowed(proto->GetBaseItemLevel(), bot->GetLevel(),
                        sPlayerbotAIConfig.ahMarketBuyMaxItemLevelAboveLevel,
                        sPlayerbotAIConfig.randomGearMaxLevel))
                {
                    uint8 const slot = ItemUsageValue::GetPreferredEquipSlot(bot, nullptr, proto, ai);
                    if (slot != NULL_SLOT && weakGearSlot(slot) &&
                        (proto->GetClass() != ITEM_CLASS_ARMOR ||
                            sRandomItemMgr.ShouldEquipArmorForSpec(bot->GetClass(), buySpecId, proto)))
                    {
                        ItemQualifier gearQualifier(proto->GetId());
                        if (ItemUsageValue::QueryItemUsageForEquip(gearQualifier, bot, ai) == ItemUsage::ITEM_USAGE_EQUIP)
                        {
                            RESET_AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::gear);
                            uint32 const gearBudget = AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::gear);
                            if (ai::VendorGearUpgradeAffordable(price, bot->GetMoney(), gearBudget) &&
                                BuyItem(requester, pCreature, tItems, vendorguid, proto, bought, ItemUsage::ITEM_USAGE_EQUIP))
                            {
                                result = true;
                                boughtGear = true;
                                RESET_AI_VALUE2(ItemUsage, "item usage", tItem->item);
                                RESET_AI_VALUE2(std::list<Item*>, "inventory items", ChatHelper::formatItem(proto));
                                RESET_AI_VALUE2(uint32, "free money for", (uint32)NeedMoneyFor::gear);
                                ai->DoSpecificAction("equip upgrades", event, true);
                            }
                        }
                    }
                }

                // Pool-bot weapon/shield upgrade pass: runs before the usage loop so
                // NONE-classified vendor stock is reached too. A vendor weapon or
                // shield the bot does not own can still be a real upgrade by the
                // same rules the equip audit uses (spec-allowed type, usable now,
                // better by scoring, via QueryItemUsageForEquip). Money for the
                // next trainer ranks comes first. At most one weapon per visit;
                // owned/mastered/hired bots never spend gold this way. A shield
                // spec never buys an off-hand weapon: the slot-aware audit
                // answers NONE for it (it would only ping-pong the shield), so
                // the gold stays for the shield (sorted first above).
                bool const vendorOffHandWeapon = proto->GetClass() == ITEM_CLASS_WEAPON &&
                    ai::SpecUsesShieldOffHand(bot->GetClass(), sRandomItemMgr.GetSpecName(buySpecId));
                if (!result && !boughtWeapon && !vendorOffHandWeapon && !isAltBot && IsVendorWeaponUpgradeCandidate(proto->GetClass(), proto->GetSubClass()) &&
                    !ai->HasActivePlayerMaster() && !ai->HasRealPlayerMaster() &&
                    sRandomBotFacade.IsRandomBot(bot) &&
                    !TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) &&
                    !ai->HasItemInInventory(proto->GetId()))
                {
                    ItemQualifier weaponQualifier(proto->GetId());
                    if (ItemUsageValue::QueryItemUsageForEquip(weaponQualifier, bot, ai) == ItemUsage::ITEM_USAGE_EQUIP)
                    {
                        RESET_AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::spells);
                        uint32 spellReserve = AI_VALUE2(uint32, "total money needed for", (uint32)NeedMoneyFor::spells);
                        if (VendorWeaponUpgradeAffordable(price, bot->GetMoney(), spellReserve))
                        {
                            if (BuyItem(requester, pCreature, tItems, vendorguid, proto, bought, ItemUsage::ITEM_USAGE_EQUIP))
                            {
                                result = true;
                                boughtWeapon = true;
                                RESET_AI_VALUE2(ItemUsage, "item usage", tItem->item);
                                RESET_AI_VALUE2(std::list<Item*>, "inventory items", ChatHelper::formatItem(proto));
                                ai->DoSpecificAction("equip upgrades", event, true);
                            }
                        }
                    }
                }

                // mod-playerbots BuyAction.cpp:94-101: one purchase per item
                // per visit, up to 10 only for stackable stock (consumables,
                // ammo, reagents); the usage re-check below stops earlier
                // once the bot holds what it needs.
                uint32 const maxPurchases = ai::VendorBuyMaxPurchases(tbhost::GetItemStackable(proto));
                bool const isAmmo = proto->GetClass() == ITEM_CLASS_PROJECTILE ||
                    (proto->GetClass() == ITEM_CLASS_WEAPON && proto->GetSubClass() == ITEM_SUBCLASS_WEAPON_THROWN);

                for (uint32 n = 0; n < maxPurchases; ++n) //Buy until no longer usefull/possible
                {
                    ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", tItem->item);

                    uint32 moneyKey = 0;
                    bool usageAllowed = true;
                    switch (usage)
                    {
                        // #427: donor BuyAction.cpp:140-147 maps REPLACE/EQUIP/
                        // BAD/BROKEN to the gear budget. Our classifier has no
                        // REPLACE (EQUIP covers it), so the gear set is
                        // EQUIP/BAD_EQUIP/BROKEN_EQUIP; BROKEN_AH stays unbought.
                        case ItemUsage::ITEM_USAGE_EQUIP:
                        case ItemUsage::ITEM_USAGE_BAD_EQUIP:
                        case ItemUsage::ITEM_USAGE_BROKEN_EQUIP: moneyKey = (uint32)NeedMoneyFor::gear; break;
                        case ItemUsage::ITEM_USAGE_USE: moneyKey = (uint32)NeedMoneyFor::consumables; break;
                        case ItemUsage::ITEM_USAGE_SKILL: moneyKey = (uint32)NeedMoneyFor::tradeskill; break;
                        case ItemUsage::ITEM_USAGE_AMMO: moneyKey = (uint32)NeedMoneyFor::ammo; break;
                        case ItemUsage::ITEM_USAGE_QUEST:
                        case ItemUsage::ITEM_USAGE_FORCE_NEED:
                        case ItemUsage::ITEM_USAGE_FORCE_GREED: moneyKey = (uint32)NeedMoneyFor::anything; break;
                        case ItemUsage::ITEM_USAGE_AH:
                            usageAllowed = canFlipAH;
                            moneyKey = (uint32)NeedMoneyFor::anything;
                            break;
                        default: usageAllowed = false; break;
                    }
                    if (!usageAllowed)
                        break;
                    // Issue #872 (B11): autonomous alts never buy gear, ammo,
                    // consumables, tradeskill stock or AH flips from a vendor.
                    // Trainer spells are taught by TrainerAction, not bought
                    // here, so refusing every usage in this loop is exact.
                    if (isAltBot && event.getSource() == "rpg action")
                        break;

                    // Gold affordability
                    RESET_AI_VALUE2(uint32, "free money for", moneyKey);
                    uint32 money = AI_VALUE2(uint32, "free money for", moneyKey);
                    if (price > money)
                    {
                        // The bot decided it wants this and has not got the gold: the failure the tell row reports. The
                        // purchase never reaches the core (the budget gate stops it), so the notice is queued here.
                        if (!moneyNoted)
                        {
                            tbhost::feedback::NoteBuyFailure(bot, BUY_ERR_NOT_ENOUGHT_MONEY);
                            moneyNoted = true;
                        }
                        break;
                    }


                    if (usage == ItemUsage::ITEM_USAGE_USE && ItemUsageValue::CurrentStacks(ai, proto) >= 1)
                        break;

                    // Ammo is capped by what the bot carries: an EQUIP answer
                    // (empty ammo slot / better tier) is met from a stack
                    // already in the bags, and the AMMO restock answer already
                    // counts carried stacks against the 8/2 need. Item-cheat
                    // bots, whose equipped stack refills every tick, also buy
                    // at most one ammo stack per cooldown per bot, not per
                    // visit (live pool: 17 Razor Arrow stacks in 2 min while
                    // the rpg buy re-fired at the same vendor).
                    bool const itemCheat = ai->HasCheat(BotCheatMask::item);
                    if (isAmmo && !ai::VendorAmmoBuyAllowed(usage == ItemUsage::ITEM_USAGE_AMMO,
                            ItemUsageValue::CurrentStacks(ai, proto), itemCheat, (int64_t)time(0),
                            (int64_t)AI_VALUE2(time_t, "manual time", "cheat ammo buy ready")))
                        break;

                    // Stop buying reagents/recipes once we have 1 stack
                    if (usage == ItemUsage::ITEM_USAGE_SKILL && ItemUsageValue::CurrentStacks(ai, proto) >= 1)
                        break;

                    bool didBuy = false;
                    didBuy = BuyItem(requester, pCreature, tItems, vendorguid, proto, bought, usage);
                    if (!didBuy)
                        didBuy = BuyItem(requester, pCreature, vItems, vendorguid, proto, bought, usage);

                    result |= didBuy;
                    if (!didBuy)
                        break;

                    if (isAmmo && itemCheat)
                        SET_AI_VALUE2(time_t, "manual time", "cheat ammo buy ready",
                            time(0) + ai::CHEAT_AMMO_BUY_COOLDOWN_SECONDS);

                    RESET_AI_VALUE2(ItemUsage, "item usage", tItem->item);
                    RESET_AI_VALUE2(std::list<Item*>, "inventory items", ChatHelper::formatItem(proto));
                    RESET_AI_VALUE(std::vector<MountValue>, "mount list");

                    if (VendorBuyUsesGearBudget(static_cast<uint32_t>(usage))) //Equip upgrades and stop buying this time.
                    {
                        RESET_AI_VALUE2(ItemUsage, "item usage", tItem->item);
                        ai->DoSpecificAction("equip upgrades", event, true);
                        result = true;
                        break;
                    }

                }
            }

        }
        else
        {
            if (itemIds.empty())
                return false;

            for (ItemIds::iterator i = itemIds.begin(); i != itemIds.end(); i++)
            {
                uint32 itemId = *i;
                const ItemTemplate* proto = sObjectMgr->GetItemTemplate(itemId);
                if (!proto)
                    continue;

                result |= BuyItem(requester, pCreature, pCreature->GetVendorItems(), vendorguid, proto, bought);
                if (!result)
                    result |= BuyItem(requester, pCreature, nullptr, vendorguid, proto, bought);

                if (!result)
                {
                    std::ostringstream out; out << "Nobody sells " << ChatHelper::formatItem(proto) << " nearby";
                    ai->TellPlayer(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                }
            }
        }
    }

    if (!vendored)
    {
        ai->TellError(requester, "There are no vendors nearby");
        return false;
    }
    else
    {
        for (auto& [usage, boughtList] : bought)
        {
            for (auto& [id, count] : boughtList)
            {
                ItemQualifier qualifier(id);

                std::ostringstream out;

                out << "Buying " << ChatHelper::formatItem(qualifier, count) << " ";
                out << ItemUsageValue::ReasonForNeed(usage, qualifier, count, bot);
                ai->TellPlayer(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
            }
        }
    }

    return result;
}

bool BuyAction::BuyItem(Player* requester, Creature* vendor, VendorItemData const* tItems, ObjectGuid vendorguid, const ItemTemplate* proto, UsageBoughtList& bought, ItemUsage usage)
{
    uint32 oldCount = AI_VALUE2(uint32, "item count", proto->GetDefaultLocaleName());

    if (!tItems)
        return false;

    uint32 itemId = proto->GetId();
    for (uint32 slot = 0; slot < tItems->GetItemCount(); slot++)
    {
        if (tItems->GetItem(slot)->item == itemId)
        {
            if (!tbhost::town::CheckVendorItemAllowed(bot, vendor, *tItems->GetItem(slot)))
                return false;

            uint32 botMoney = bot->GetMoney();
            if (ai->HasCheat(BotCheatMask::gold))
            {
                bot->SetMoney(10000000);
            }

            tbhost::town::BuyItemFromVendorSlot(bot, vendor, slot, itemId, 1);
            if (ai->HasCheat(BotCheatMask::gold))
            {
                bot->SetMoney(botMoney);
            }

            if (oldCount < AI_VALUE2(uint32, "item count", proto->GetDefaultLocaleName())) //BuyItem Always returns false (unless unique) so we have to check the item counts.
            {
                sPlayerbotAIConfig.logEvent(ai, "BuyAction", proto->GetDefaultLocaleName(), std::to_string(proto->GetId()));

                if (usage == ItemUsage::ITEM_USAGE_NONE)
                {

                    std::ostringstream out; out << "Buying " << ChatHelper::formatItem(proto);
                    ai->TellPlayer(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                }
                else if (usage == ItemUsage::ITEM_USAGE_EQUIP) //We need to put these here since we are only buying 1 (hopefully) and need to report ReasonForNeed with old item still equiped.
                {
                    ItemQualifier qualifier(proto->GetId());

                    std::ostringstream out;

                    out << "Buying " << ChatHelper::formatItem(qualifier) << " ";
                    out << ItemUsageValue::ReasonForNeed(usage, qualifier, 1, bot);
                    ai->TellPlayer(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
                }
                else
                {
                    bought[usage][proto->GetId()]++;
                }
                return true;
            }

            return false;
        }
    }

    return false;
}

bool BuyBackAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    std::string text = event.GetParam();

    std::list<Item*> found = ai->InventoryParseItems(text, IterateItemsMask::ITERATE_ITEMS_IN_BUYBACK);

    //Sort items on itemLevel descending.
    found.sort([](Item* i, Item* j) {return i->GetTemplate()->GetBaseItemLevel() > j->GetTemplate()->GetBaseItemLevel(); });

    if (found.empty())
    {
        ai->TellError(requester, "No buyback items found");
        return false;
    }

    bool hasVendor = false;
    //Find vendor to interact with.
    ObjectGuid vendorguid;

    std::list<ObjectGuid> vendors = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest npcs")->Get();
    for (std::list<ObjectGuid>::iterator i = vendors.begin(); i != vendors.end(); ++i)
    {
        vendorguid = *i;
        Creature* pCreature = tbhost::town::NpcIfCanInteract(bot, vendorguid, UNIT_NPC_FLAG_VENDOR);
        if (!pCreature)
            continue;
        if (!SellAction::HasVendorStock(pCreature))
            continue;

        hasVendor = true;
        sServerFacade.SetFacingTo(bot, pCreature);
        break;
    }

    if (!hasVendor)
    {
        ai->TellError(requester, "There are no vendors nearby");
        return false;
    }

    bool result = false;

    for (auto& item : found)
    {
        uint32 slot = BUYBACK_SLOT_START;

        while (slot < BUYBACK_SLOT_END && bot->GetItemFromBuyBackSlot(slot) != item)
            slot++;

        if (slot == BUYBACK_SLOT_END)
            continue;

        uint32 price = (bot)->m_activePlayerData->BuybackPrice[slot - BUYBACK_SLOT_START];
        if (bot->GetMoney() < price)
            continue;

        tbhost::town::BuyBackItem(bot, vendorguid, slot);
        if (bot->GetItemFromBuyBackSlot(slot) == nullptr)
            result = true;
    }

    return result;
}
