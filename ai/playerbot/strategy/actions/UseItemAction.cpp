
#include "playerbot/strategy/ItemVisitors.h"
#include "host/TbItemCast.h"
#include "playerbot/playerbot.h"
#include "FankrissFocusActions.h"
#include "PatchwerkSoakerActions.h"
#include "UseItemAction.h"
#include "UseItemNamePolicy.h"
#include "host/TbBehaviourStats.h"
#include "host/text/TbBotTexts.h"
#include "host/text/TbBotTextsPure.h"
#include "playerbot/DoorLockPolicy.h"
#include <sstream>
// Trail (mage-mana-2): item-cast outcome logging needs the AI handle and
// the action log; both already used the same way from Engine.cpp.
#include "playerbot/BotActionLog.h"
#include "../../runtime/PlayerbotAIStorage.h"

#include "playerbot/PlayerbotAIConfig.h"
#include "DB2Store.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/TravelMgr.h"
#include "CheckMountStateAction.h"
#include "TellLosAction.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/strategy/values/ItemCountValue.h"
#include "playerbot/ProtectionPotionPolicy.h"
#include "playerbot/policy/gear/TrinketUsePolicy.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/TravelMgr.h"

// The "opening object/lock" spell target flag in this core; the shim's old 0x100 was TARGET_FLAG_UNIT_UNK.
static_assert(TARGET_FLAG_GAMEOBJECT_ITEM == 0x4000, "TARGET_FLAG_LOCKED must be the core's lock-opening flag (0x4000)");

using namespace ai;

constexpr std::string_view LOS_GOS_PARAM = "los gos";

bool IsFoodOrDrink(const ItemTemplate* proto, uint32 spellCategory)
{
    return proto &&
           proto->GetClass() == ITEM_CLASS_CONSUMABLE &&
           (proto->GetSubClass() == ITEM_SUBCLASS_FOOD_DRINK || proto->GetSubClass() == ITEM_SUBCLASS_CONSUMABLE) &&
           tbhost::GetItemEffectCategory(tbhost::GetItemEffectBySlot(proto, 0)) == spellCategory;
}

bool IsFood(const ItemTemplate* proto)
{
    return IsFoodOrDrink(proto, 11);
}

bool IsDrink(const ItemTemplate* proto)
{
    return IsFoodOrDrink(proto, 59);
}

bool RequiresItemToUse(const ItemTemplate* itemProto, PlayerbotAI* ai, Player* bot)
{
    // If no item cheat
    if (!ai->HasCheat(BotCheatMask::item))
        return true;

    // Exception items                                  Jujus                                            Holy water
    const std::unordered_set<uint32> itemExceptions = { 12450, 12451, 12455, 12457, 12458, 12459, 12460, 13180, 7189 };
    if (itemExceptions.find(itemProto->GetId()) != itemExceptions.end())
        return false;

    // The classic hearthstone must remain available even when the item-cheat
    // shortcut is enabled.
    const std::unordered_set<uint32> itemsRequired = { 6948 };
    if (itemsRequired.find(itemProto->GetId()) != itemsRequired.end())
        return true;

    // If item must be equipped
    if (itemProto->GetInventoryType() != INVTYPE_NON_EQUIP)
        return true;

    // If item starts quest
    if (itemProto->GetStartQuest() > 0)
        return true;

    // Quest related items
    if (itemProto->GetClass() == ITEM_CLASS_QUEST)
        return true;


    return false;
}

// A use with no item in the bags (item cheat) only gets the spell's own
// cooldown from the core, which is often far shorter than the item's
// (Major Healing Potion: 10 s instead of 2 min). Keep the item's cooldowns
// ourselves, per item and per shared category, as a player would get them.
static std::string CheatItemCooldownKey(bool category, uint32 id)
{
    return std::string(category ? "cheat item category cd " : "cheat item cd ") + std::to_string(id);
}

static bool CheatItemCooldownRunning(AiObjectContext* context, bool category, uint32 id)
{
    uint32 const readyMs = (uint32)context->GetValue<int32>("manual int", CheatItemCooldownKey(category, id))->Get();
    return readyMs && int32(readyMs - WorldTimer::getMSTime()) > 0;
}

static void StartCheatItemCooldowns(AiObjectContext* context, ItemTemplate const* proto)
{
    uint32 const now = WorldTimer::getMSTime();
    for (ItemEffectEntry const* effect : proto->Effects)
    {
        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
        if (!spellId)
            continue;
        if (effect->CoolDownMSec > 0)
            context->GetValue<int32>("manual int", CheatItemCooldownKey(false, proto->GetId()))->Set(int32(now + effect->CoolDownMSec));
        uint32 const category = tbhost::GetItemEffectCategory(effect);
        if (category && effect->CategoryCoolDownMSec > 0)
            context->GetValue<int32>("manual int", CheatItemCooldownKey(true, category))->Set(int32(now + effect->CategoryCoolDownMSec));
    }
}

bool UseAction::Execute(Event& event)
{
    Player* requester = event.GetOwner();
    std::string useName = event.GetParam();

    if (useName.empty())
    {
        useName = getQualifier();
    }

    if (useName.empty())
    {
        useName = name;
    }

    MakeVerbose(requester != nullptr);

    uint32 itemID = 0;
    Item* targetItem = nullptr;
    GameObject* targetGameObject = nullptr;

    if (useName == "go")
    {
        float closest = 9999.0f;
        std::list<ObjectGuid> nearestGOs = AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los");
        for (const ObjectGuid& goGUID : nearestGOs)
        {
            GameObject* go = ai->GetGameObject(goGUID);
            if (go)
            {
                const float distance = bot->GetDistance(go);
                if (distance < closest)
                {
                    targetGameObject = go;
                    closest = distance;
                }
            }
        }
    }
    else if (useName.find(LOS_GOS_PARAM) == 0)
    {
       std::list<GameObject*> gos;
       std::vector<LosModifierStruct> mods = TellLosAction::ParseLosModifiers(useName.substr(LOS_GOS_PARAM.size()));
       gos = TellLosAction::FilterGameObjects(requester, TellLosAction::GoGuidListToObjList(ai, AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los")), mods);

       for (GameObject* go : gos)
       {
          if (go)
          {
             targetGameObject = go;
             break;
          }
       }
    }
    else
    {
        std::vector<uint32> items = chat->parseItemsUnordered(useName, false);
        if (items.empty())
        {
            std::list<Item*> inventoryItems = AI_VALUE2(std::list<Item*>, "inventory items", useName);
            for (Item* inventoryItem : inventoryItems)
                if (inventoryItem)
                {
                    items.push_back(inventoryItem->GetEntry());
                    break;
                }
        }

        if (!items.empty())
        {
            itemID = items[0];
            if (items.size() > 1)
            {
                targetItem = (bot ? (bot)->GetItemByEntry(items[1], ItemSearchLocation::Inventory) : nullptr);
            }
        }

        std::list<ObjectGuid> gos = chat->parseGameobjects(useName);
        if (!gos.empty())
        {
            targetGameObject = ai->GetGameObject(*gos.begin());
        }

        float closest = 9999.0f;
        std::list<ObjectGuid> nearestGOs = AI_VALUE(std::list<ObjectGuid>, "nearest game objects no los");
        for (const ObjectGuid& goGUID : nearestGOs)
        {
            GameObject* go = ai->GetGameObject(goGUID);
            if (go && UseNameMatchesObject(std::string(go->GetName()), useName))
            {
                const float distance = bot->GetDistance(go);
                if (distance < closest)
                {
                    targetGameObject = go;
                    closest = distance;
                }
            }
        }
    }

    // A key used on nothing in particular (TBM's Use button, "u [key]") is meant for the
    // lock it opens: walk up to the nearest one and open it as a player's click does.
    if (itemID && !targetGameObject && !targetItem)
    {
        if (GameObject* lock = NearestLockFor(itemID))
        {
            if (bot->GetDistance(lock) <= INTERACTION_DISTANCE)
                return UseGameObject(requester, event, lock);

            std::string const link = chat->formatGameobject(lock);
            if (!ai->DoSpecificAction("go", Event("use key", link, requester), true))
                return false;
            float const seconds = bot->GetDistance(lock) / std::max(1.0f, bot->GetSpeed(MOVE_RUN));
            ai->QueueChatCommand("u " + link, requester, time(0) + static_cast<time_t>(seconds) + 2);
            return true;
        }
    }

    if (targetGameObject != nullptr)
    {
        if (itemID != 0)
        {
            return UseItem(requester, itemID, targetGameObject);
        }
        else
        {
            return UseGameObject(requester, event, targetGameObject);
        }
    }
    else
    {
        if (itemID != 0)
        {
            if (targetItem)
            {
                return UseItem(requester, itemID, targetItem);
            }
            else
            {
                Unit* target = nullptr;
                if (requester && ai->HasActivePlayerMaster() && !requester->GetTarget().IsEmpty())
                {
                    target = ai->GetUnit(requester->GetTarget());
                }

                return UseItem(requester, itemID, target);
            }
        }
    }

    ai->TellPlayerNoFacing(requester, "No items or game objects available");
    return false;
}

GameObject* UseAction::NearestLockFor(uint32 keyItemId)
{
    // Opening a lock with a key means using a game object, which ForeverCore does not do for a bot: there is no lock to walk to.
    (void)keyItemId;
    return nullptr;
}

bool CommanderUseAction::Execute(Event& event)
{
    Player* requester = event.GetOwner();
    std::istringstream in(event.GetParam());
    uint32 itemId = 0;
    std::string kind;
    uint64 raw = 0;
    in >> itemId >> kind >> raw;
    if (in.fail())
        return false;

    MakeVerbose(false);
    ObjectGuid const guid = GuidFromRawCompat(raw);
    if (kind == "go")
    {
        GameObject* go = ai->GetGameObject(guid);
        if (!go)
            return false;
        return itemId ? UseItem(requester, itemId, go) : UseGameObject(requester, event, go);
    }
    if (kind == "unit")
    {
        Unit* unit = ai->GetUnit(guid);
        return unit && itemId && UseItem(requester, itemId, unit);
    }
    return itemId && UseItem(requester, itemId, static_cast<Unit*>(nullptr));
}

bool UseAction::UseItem(Player* requester, uint32 itemId, Unit* target)
{
    return UseItemInternal(requester, itemId, target, nullptr, nullptr);
}

bool UseAction::UseItem(Player* requester, uint32 itemId, GameObject* target)
{
    return UseItemInternal(requester, itemId, nullptr, target, nullptr);
}

bool UseAction::UseItem(Player* requester, uint32 itemId, Item* target)
{
    return UseItemInternal(requester, itemId, nullptr, nullptr, target);
}

bool UseAction::UseItemSpell(Player* requester, uint32 itemId, uint32 spellId)
{
    return UseItemInternal(requester, itemId, nullptr, nullptr, nullptr, spellId);
}

bool UseAction::UseItemInternal(Player* requester, uint32 itemId, Unit* unit, GameObject* gameObject, Item* item, uint32 onlySpellId)
{
    // Check for valid item ID
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (!proto)
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = itemId;
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_invalid_item", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    if (proto->HasFlag(ITEM_FLAG_HAS_LOOT))
    {
        std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", ChatHelper::formatQItem(itemId));
        if (!items.empty())
        {
            return OpenItem(requester, items.front());
        }
    }

    // The core's item cast takes an owned Item* even when the item cheat waives ownership
    // (TbItemCast.h: a cast with no cast item is not ported), and without one it cannot start.
    // Look the copy up either way; only fail here when the item is required and missing.
    Item* itemUsed = nullptr;
    std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", ChatHelper::formatQItem(itemId));
    if (!items.empty())
    {
        itemUsed = items.front();
    }
    else if (RequiresItemToUse(proto, ai, bot))
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = ChatHelper::formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_not_owned", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    // Check for items that give quests on use (must have item in inventory)
    if (proto->GetStartQuest() > 0)
    {
        return UseQuestGiverItem(requester, itemUsed);
    }


    // Check for item equipped, skip exceptions listed in RequiresItemToUse
    if (proto->GetInventoryType() != INVTYPE_NON_EQUIP && itemUsed && !itemUsed->IsEquipped())
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = chat->formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_error", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    // Check for item usable
    InventoryResult invResult = bot->CanUseItem(proto);
    if (invResult != EQUIP_ERR_OK)
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = chat->formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_error", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    // Check for trade
    if (itemUsed && itemUsed->IsInTrade())
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = chat->formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_error", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    // Check for item cooldown
    if (HasItemCooldown(itemId))
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = chat->formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_cooldown", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        return false;
    }

    Unit* unitTarget = nullptr;
    Item* itemTarget = nullptr;
    GameObject* gameObjectTarget = nullptr;

    uint8 successCasts = 0;
    // The remaining-count reply needs what the bags held before this use: a cast with a cast time takes the item when the bar
    // lands, so the count after the loop still holds the one being used.
    bool const countStack = itemUsed && tbhost::GetItemStackable(proto) > 1;
    uint32 const countBeforeUse = countStack ? bot->GetItemCount(itemId) : 0;
    for (ItemEffectEntry const* effect : proto->Effects)
    {
        // No spell
        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
        if (!spellId)
        {
            continue;
        }

        // Wrong triggering type
        if (effect->TriggerType != ITEM_SPELLTRIGGER_ON_USE && effect->TriggerType != ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
        {
            continue;
        }

        if (!ItemEffectSpellWanted(onlySpellId, spellId))
            continue;

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!spellInfo)
        {
            continue;
        }

        if (FankrissBlocksAoe(ai, spellInfo->Id) || PatchwerkOpeningBlocksSpell(ai, spellInfo->Id, nullptr) ||
            CharmedAllyBlocksSpell(ai, spellInfo->Id, unit))
            continue;

        if (spellInfo->HasAttribute(SPELL_ATTR0_NOT_IN_COMBAT_ONLY_PEACEFUL) && bot->IsInCombat())
        {
            continue;
        }

        // One on-use spell of the item. T builds the targets and a BotUseItemSpell of its own for every kind of target (the loop body,
        // moved word for word into cmangos-compat-s2i.h); F casts an owned item's on-use spell through the core's own item cast with
        // self, unit or item targets and answers "did not start" for a game-object target or an item without an owned Item* (TbCompat_I2.h,
        // feature "item use on a game object, openable items and a cast with no bot session").
        tbhost::itemcast::ItemSpellUse use = tbhost::itemcast::CastItemSpell(ai, bot, spellId, itemId, successCasts,
            itemUsed, unit, gameObject, item, IsFood(proto) || IsDrink(proto));

        if (use.unit)
            unitTarget = use.unit;
        if (use.item)
            itemTarget = use.item;
        if (use.gameObject)
            gameObjectTarget = use.gameObject;

        if (use.skipped)
            continue;

        if (use.cast)
        {
            // NOTE: no manual cooldown on the item-cheat path. The core
            // applies spell + category cooldowns itself in
            // Spell::SendSpellCooldown, after the cast passes validation.
            // Pre-applying them here poisoned the deferred SpellEvent:
            // prepare() only queues it, and the re-validation in cast()
            // then saw our own cooldown (NOT_READY) and cancelled the cast
            // it had just started (e.g. every healthstone use failed).
            // Our own record (HasItemCooldown) is not read by the core.
            if (!itemUsed && successCasts == 0)
                StartCheatItemCooldowns(context, proto);

            SetDuration(use.castDuration);
            if (IsFood(proto) || IsDrink(proto))
                ai->NoteMealSleep(use.castDuration);

            ++successCasts;
        }
        else
        {
            if (itemId == 13446 || itemId == 118)
                sLog.outDebug("healing potion UseItemInternal failed bot=%s itemId=%u spellId=%u", std::string(bot->GetName()).c_str(), itemId, spellId);
            break;
        }
    }

    if (successCasts > 0)
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%target"] = chat->formatItem(proto);
            std::ostringstream replyStr; replyStr << BOT_TEXT("use_command");

            // Target
            if (itemTarget)
            {
                replyArgs["%item"] = chat->formatItem(itemTarget);
                replyStr << " " << BOT_TEXT("command_target_item");
            }
            else if (unitTarget)
            {
                replyArgs["%unit"] = unitTarget->GetName();
                replyStr << " " << BOT_TEXT("command_target_unit");
            }
            else if (gameObjectTarget)
            {
                replyArgs["%gameobject"] = chat->formatGameobject(gameObjectTarget);
                replyStr << " " << BOT_TEXT("command_target_go");
            }
            else
            {
                replyStr << " " << BOT_TEXT("command_target_self");
            }

            if (countStack)
            {
                // What is left after this use, not the raw bag count: an instant use already took its item, a cast still in
                // the air has not, so one less than before is the honest answer there. Only zero left is "the last one".
                uint32 const countAfterUse = bot->GetItemCount(itemId);
                uint32 const remaining = countAfterUse < countBeforeUse ? countAfterUse : (countBeforeUse > 0 ? countBeforeUse - 1 : 0);
                if (remaining > 0)
                {
                    replyArgs["%amount"] = std::to_string(remaining);
                    replyStr << " " << BOT_TEXT("use_command_remaining");
                }
                else
                {
                    replyStr << " " << BOT_TEXT("use_command_last");
                }
            }

            ai->TellPlayerNoFacing(requester, BOT_TEXT2(replyStr.str(), replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }

        bool const counted = !ai->HasActivePlayerMaster() && !bot->InBattleground();
        tbhost::behaviour::NoteItem(counted,
            { proto->GetClass(), proto->GetSubClass(), IsFood(proto), IsDrink(proto), getName() });

        RESET_AI_VALUE2(uint32, "item count", itemId);

        return true;
    }
    else
    {
        if (verbose)
        {
            std::map<std::string, std::string> replyArgs;
            replyArgs["%item"] = chat->formatItem(proto);
            ai->TellPlayerNoFacing(requester, BOT_TEXT2("use_command_item_error", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        }
    }

    return false;
}

bool UseAction::UseGameObject(Player* requester, Event& event, GameObject* gameObject)
{
    (void)event;
    if (gameObject == nullptr)
    {
        ai->TellPlayerNoFacing(requester, "Invalid game object", PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
        return false;
    }

    // ForeverCore has no plain game-object use for a bot: the object is not used.
    std::ostringstream out; out << "I can't use " << chat->formatGameobject(gameObject);
    ai->TellPlayerNoFacing(requester, out.str(), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);
    return false;
}

bool UseAction::UseQuestGiverItem(Player* requester, Item* item)
{
    if (!item)
        return false;

    ItemTemplate const* proto = item->GetTemplate();
    if (!proto || !proto->GetStartQuest())
        return false;

    const Quest* quest = sObjectMgr->GetQuestTemplate(proto->GetStartQuest());
    if (!quest)
        return false;

    if (!bot->CanTakeQuest(quest, false))
        return false;

    if (item->GetOwnerGUID() != bot->GetGUID())
        return false;

    if (!bot->HasItemCount(proto->GetId(), 1))
        return false;

    Item* validItem = bot->GetItemByGuid(item->GetGUID());
    if (!validItem || validItem != item)
        return false;

    if (!bot->CanAddQuest(quest, true))
        return false;

    bot->AddQuest(quest, nullptr);

    if (bot->CanCompleteQuest(quest->GetQuestId()))
        bot->CompleteQuest(quest->GetQuestId());

    bot->DestroyItemCount(proto->GetId(), 1, true);

    if (verbose)
    {
        std::map<std::string, std::string> replyArgs;
        replyArgs["%quest"] = chat->formatQuest(quest);
        ai->TellPlayerNoFacing(requester, BOT_TEXT2("quest_accepted", replyArgs), PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL,
            TortoiseBots::bottexts::QuestAcceptIsPrivate(true, TortoiseBots::bottexts::Enabled()));
    }

    return true;
}

bool UseAction::OpenItem(Player* requester, Item* item)
{
    if (!item)
        return false;

    uint32 spellId = 0;
    ItemTemplate const* proto = item->GetTemplate();
    for (ItemEffectEntry const* effect : proto->Effects)
    {
        uint32 const effectSpellId = tbhost::GetItemEffectSpellId(effect);
        if (effectSpellId > 0)
        {
            spellId = effectSpellId;
            break;
        }
    }

    if (spellId)
        return false;

    if (!proto->HasFlag(ITEM_FLAG_HAS_LOOT))
        return false;

        // An openable item in the inventory (e.g. Gnarlpine necklace, containing Tallonkai's Jewel) is not opened.
        return false;
}


bool UseAction::HasItemCooldown(uint32 itemId) const
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (proto)
    {
        if (CheatItemCooldownRunning(context, false, itemId))
            return true;
        for (ItemEffectEntry const* effect : proto->Effects)
        {
            uint32 const category = tbhost::GetItemEffectCategory(effect);
            if (tbhost::GetItemEffectSpellId(effect) && category &&
                CheatItemCooldownRunning(context, true, category))
                return true;
        }

        uint32 spellId = 0;
        for (ItemEffectEntry const* effect : proto->Effects)
        {
            // Same trigger set as isPossible and UseItemInternal: usable
            // spells fire on use or on no-delay use.
            if (effect->TriggerType != ITEM_SPELLTRIGGER_ON_USE &&
                effect->TriggerType != ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
            {
                continue;
            }

            spellId = tbhost::GetItemEffectSpellId(effect);
            if (spellId > 0)
            {
                if (!sServerFacade.IsSpellReady(bot, spellId))
                    return true;

                if (!sServerFacade.IsSpellReady(bot, spellId, itemId))
                    return true;

                // The core also gates the cast on the spell's own category
                // (healthstone, mana gem and Dark Rune share one), which an
                // item-free use starts instead of the item's.
                SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
                if (spellInfo && spellInfo->GetCategory() && bot->GetSpellHistory()->GetRemainingCategoryCooldown(spellInfo->GetCategory()) > SpellHistory::Duration::zero())
                    return true;
            }
        }
    }

    return false;
}


bool UseItemIdAction::Execute(Event& event)
{
    Player* requester = event.GetOwner();
    MakeVerbose(requester != nullptr);

    uint32 itemId = 0;
    Unit* unitTarget = nullptr;
    GameObject* gameObjectTarget = nullptr;

    if (getQualifier().empty())
    {
        itemId = GetItemId();
        unitTarget = GetTarget();
        std::string params = event.GetParam();
        std::list<ObjectGuid> gos = chat->parseGameobjects(params);
        if (!gos.empty())
        {
            gameObjectTarget = ai->GetGameObject(*gos.begin());
        }
    }
    else
    {
        std::vector<std::string> params = getMultiQualifiers(getQualifier(), ",");
        itemId = stoi(params[0]);
        if (params.size() > 1)
        {
            std::list<GuidPosition> guidPs = AI_VALUE(std::list<GuidPosition>, params[1]);
            if (!guidPs.empty())
            {
                GuidPosition guidP = *guidPs.begin();
                if (guidP.IsGameObject())
                {
                    gameObjectTarget = guidP.GetGameObject(bot->GetInstanceId());
                }
                else
                {
                    unitTarget = guidP.GetUnit(bot->GetInstanceId());
                }
            }
        }
    }

    if (gameObjectTarget)
    {
        return UseItem(requester, itemId, gameObjectTarget);
    }
    else
    {
        return UseItem(requester, itemId, unitTarget);
    }
}

bool UseItemIdAction::isPossible()
{
    uint32 itemId = GetItemId();
    if (!itemId)
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (!proto)
        return false;

    if (HasItemCooldown(itemId))
    {
        if (getName() == "healing potion")
            sLog.outDebug("healing potion isPossible=false (cooldown) bot=%s itemId=%u", std::string(bot->GetName()).c_str(), itemId);
        return false;
    }

    // Execute casts through the core's item cast, which needs an owned Item* (the item
    // cheat cannot supply one), so ownership is what makes the use possible, cheat or not.
    if (!bot->HasItemCount(itemId, 1))
    {
        if (getName() == "healing potion")
            sLog.outDebug("healing potion isPossible=false (no item count) bot=%s itemId=%u", std::string(bot->GetName()).c_str(), itemId);
        return false;
    }

    // Level and skill (engineering, first aid) as for a player. Checked here,
    // not only at use: a reaction that is possible but then fails cut the
    // bot's cast on every tick.
    InventoryResult canUse = bot->CanUseItem(proto);
    if (canUse != EQUIP_ERR_OK)
    {
        if (getName() == "healing potion")
            sLog.outDebug("healing potion isPossible=false (CanUseItem=%d) bot=%s itemId=%u", int(canUse), std::string(bot->GetName()).c_str(), itemId);
        return false;
    }


    uint32 spellCount = 0;

    for (ItemEffectEntry const* effect : proto->Effects)
    {
        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);

        // no spell
        if (!spellId)
            continue;

        // wrong triggering type
        if (effect->TriggerType != ITEM_SPELLTRIGGER_ON_USE && effect->TriggerType != ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
            continue;

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (!spellInfo)
        {
            continue;
        }

        spellCount++;
    }

    return spellCount;
}

bool UseItemIdAction::isUseful()
{
    // Never use order stock: the order item, the supply item, or any reagent
    // of a craft order's known-recipe tree (e.g. rocket boots used as boots).
    if (bot->GetGuildId() && GuildOrderConsumesItem(bot, GetItemId()))
        return false;
    if (!getQualifier().empty() && (getMultiQualifierStr(getQualifier(), 0, ",").find_first_not_of("0123456789") != std::string::npos))
    {
        sLog.outError("UseItemIdAction::isUseful with qualifier %s, should be number.", getQualifier().c_str());
        return false;
    }

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(GetItemId());
    if (proto)
    {
        std::set<uint32>& skipSpells = AI_VALUE(std::set<uint32>&, "skip spells list");
        if(!skipSpells.empty())
        {
            for (ItemEffectEntry const* effect : proto->Effects)
            {
                uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
                if (spellId)
                {
                    if (skipSpells.find(spellId) != skipSpells.end())
                    {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    return false;
}

uint32 ai::FindListedBossProtectionPotion(PlayerbotAI* ai, uint32* buffSpellId)
{
    // The bot's own cached attacker list: a listed boss only shows up once
    // its pull has started, so trash pulls never spend the potion. The entry
    // table only: a spread row's potion is not a listed boss's, and the legacy
    // trigger that reads this carries no row health rule.
    AiObjectContext* context = ai->GetAiObjectContext();
    const std::list<ObjectGuid> attackers = AI_VALUE(std::list<ObjectGuid>, "attackers");
    for (const ObjectGuid& attackerGuid : attackers)
    {
        Unit* attacker = ai->GetUnit(attackerGuid);
        if (!attacker || !sServerFacade.IsAlive(attacker))
            continue;

        const ProtectionPotion potion = BossProtectionPotion(attacker->GetEntry());
        if (potion.itemId)
        {
            if (buffSpellId)
                *buffSpellId = potion.buffSpellId;
            return potion.itemId;
        }
    }

    return 0;
}

uint32 ai::FindBossProtectionPotion(PlayerbotAI* ai, uint32* buffSpellId, bool* fromRow)
{
    // `fromRow` tells the caller that a spread row, not the entry table, named the potion, so only the row's own
    // health rule is applied to it.
    if (fromRow)
        *fromRow = false;

    const uint32 listed = FindListedBossProtectionPotion(ai, buffSpellId);
    if (listed)
        return listed;

    // No listed boss among the attackers: a live spread row can name the school for its own boss and the roles that
    // drink it (DungeonRunBossProtectionPotion). The table answers first, so a listed boss never changes.
    const ProtectionPotion row = BossRowProtectionPotion(ai, ai->GetBot());
    if (row.itemId)
    {
        if (buffSpellId)
            *buffSpellId = row.buffSpellId;
        if (fromRow)
            *fromRow = true;
        return row.itemId;
    }

    return 0;
}

bool UseBossProtectionPotionAction::isUseful()
{
    // All three Greater Protection Potions need level 48 (same gate as the
    // fire potion action above).
    if (bot->GetLevel() < 48)
        return false;

    uint32 buffSpellId = 0;
    bool fromRow = false;
    const uint32 itemId = FindBossProtectionPotion(ai, &buffSpellId, &fromRow);
    if (!itemId)
        return false;

    // The row potion's own health rule, re-read at execution time: the trigger may have picked it above the low line
    // and the bot can drop below it before the action runs, where a healing potion comes first. A listed boss's potion
    // never reads it (fromRow false), so the entry table behaves exactly as before.
    const ProtectionPotion rowPotion = { itemId, buffSpellId };
    if (fromRow && !BossRowPotionDue(rowPotion, bot->HasAura(buffSpellId),
            static_cast<std::uint8_t>(bot->GetHealthPct()),
            static_cast<std::uint8_t>(sPlayerbotAIConfig.lowHealth), bot->GetLevel()))
        return false;

    return UseItemIdAction::isUseful() && !bot->HasAura(buffSpellId);
}

bool UseSpellItemAction::isUseful()
{
   return AI_VALUE2(bool, "spell cast useful", getName());
}

bool UseHearthStoneAction::Execute(Event& event)
{
    if ((bot && bot->isMoving()))
    {
        ai->StopMoving();
    }

    if (AI_VALUE2(uint32, "current mount speed", "self target"))
    {
        if (bot->IsFlying() && WorldPosition(bot).currentHeight() > 10.0f)
            return false;

        ai->Unmount();
    }

    ai->RemoveShapeshift();

    if (!bot->HasItemCount(6948, 1)) // Hearthstone
        return false;

    const bool used = UseAction::Execute(event);
    if (used)
    {
        sPlayerbotAIConfig.logEvent(ai, "UseHearthStoneAction", event.GetParam(), event.getSource());
        // The cast has started; a fight that interrupts it is not subtracted (the csv counts hearthed trips too).
        bool const counted = !ai->HasActivePlayerMaster() && !bot->InBattleground();
        tbhost::behaviour::NoteTrip(counted, tbhost::behaviour::THearth);
        RESET_AI_VALUE(bool, "combat::self target");

        // Do NOT reset "current position" here. This line runs when the cast *starts*;
        // the teleport (if any) only lands 10 s later, so resetting the value restarted
        // its "time since last change" clock for a move the bot had not made yet. A cast
        // interrupted by the fight therefore handed the bot a fresh 10 minutes of grace
        // and the "move long stuck" rescue fired again, and again: it hearhed to a spot a
        // few hundred yards from its own homebind, walked back, stood still (478 hearths
        // in 100 min, 95% of them within 300 yd of the bot's own homebind, 2026-09-29).
        // A hearth that does land teleports the bot and the position value sees that on
        // its own; RepopAction resets this same value because it teleports in the same
        // call. Record where the attempt started instead, so UnstuckAction can tell a
        // hearth that moved the bot from one that left it standing.
        SET_AI_VALUE2(WorldPosition, "custom position", "hearth attempt anchor", WorldPosition(bot));
    }

    return used;
}

bool UseHearthStoneAction::isUseful()
{
    if (!bot->HasItemCount(6948, 1)) // Hearthstone
        return false;

    if (ai->IsInBotLedBotParty())
        return false;

    uint32 spellId = 8690;

    if (!ai->HasActivePlayerMaster() && ai->IsGroupLeader()) //Only hearthstone if entire group can use it.
    {
        if (AI_VALUE2(bool, "group or", "not::spell ready::" + std::to_string(spellId)))
            return false;
    }
    else if (!AI_VALUE2(bool, "spell ready", spellId))
        return false;

    if (bot->InBattleground())
        return false;

    Player* master = ai->GetMaster();

    //Do not HS in dungeons when master is inside the dungeon or dead.
    if (master && master != bot && !WorldPosition(bot).isOverworld() && (bot->GetMapId() == master->GetMapId() || !master->IsAlive()))
        return false;

    if (bot->IsFlying() && WorldPosition(bot).currentHeight() > 10.0f)
        return false;

    return true;
}

bool UseRandomRecipeAction::isUseful()
{
    // The slice adds the maintenance strategy to every bot, while TB only adds it without a real
    // player master; a commanded bot must not learn the recipes its player wanted to sell.
   return !ai->HasRealPlayerMaster() && !bot->IsInCombat() && !bot->InBattleground();
}

bool UseRandomRecipeAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

    std::list<Item*> recipes = AI_VALUE2(std::list<Item*>, "inventory items", "recipe");

    std::string recipeName = "";
    for (auto& recipe : recipes)
    {
        if (bot->HasSpell(ItemUsageValue::GetRecipeSpell(recipe->GetTemplate())))
            continue;

        recipeName = chat->formatItem(recipe);
        if (!urand(0, 10))
            break;
    }

    if (recipeName.empty())
        return false;

    if ((bot && bot->isMoving()))
    {
        ai->StopMoving();
    }

    Event rEvent = Event(name, recipeName);

    bool didUse = UseAction::Execute(rEvent);

    if (didUse && bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
        ai->TellPlayerNoFacing(requester, "Learning " + recipeName, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);

    return didUse;
}

bool OpenRandomItemAction::isUseful()
{
    return !bot->IsInCombat() && !ai->HasActivePlayerMaster() && !bot->InBattleground();
}

bool OpenRandomItemAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();

    std::list<Item*> items = AI_VALUE2(std::list<Item*>, "inventory items", "open");

    std::string itemName = "";
    for (auto& item : items)
    {
        if (!urand(0, 10))
            break;

        itemName = chat->formatItem(item);
    }

    if (itemName.empty())
        return false;

    if ((bot && bot->isMoving()))
    {
        ai->StopMoving();
    }

    Event rEvent = Event(name, itemName);

    bool didUse = UseAction::Execute(rEvent);

    if (didUse)
        ai->TellPlayerNoFacing(requester, "Opening " + itemName, PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false);

    return didUse;
}


bool UseRandomQuestItemAction::isUseful()
{
    return !ai->HasActivePlayerMaster() && !bot->InBattleground() && !bot->IsInFlight();
}

bool UseRandomQuestItemAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    Unit* unitTarget = nullptr;
    GameObject* goTarget = nullptr;

    std::list<Item*> questItems = AI_VALUE2(std::list<Item*>, "inventory items", "quest");
    if (questItems.empty())
        return false;

    Item* item = nullptr;
    for (uint8 i = 0; i< 5;i++)
    {
        auto itr = questItems.begin();
        std::advance(itr, urand(0, questItems.size()- 1));
        Item* questItem = *itr;

        ItemTemplate const* proto = questItem->GetTemplate();
        if (proto->GetStartQuest())
        {
            Quest const* qInfo = sObjectMgr->GetQuestTemplate(proto->GetStartQuest());
            if (!qInfo)
                continue;
            if (bot->CanTakeQuest(qInfo, false))
            {
                item = questItem;
                break;
            }
        }
        /*
        uint32 spellId = proto->Spells[0].SpellId;
        if (spellId)
        {
            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);

            std::list<ObjectGuid> npcs = AI_VALUE(std::list<ObjectGuid>, ("nearest npcs"));
            for (auto& npc : npcs)
            {
                Unit* unit = ai->GetUnit(npc);
                if (ai->CanCastSpell(spellId, unit, 0, false))
                {
                    item = questItem;
                    unitTarget = unit;
                    break;
                }
            }

            std::list<ObjectGuid> gos = AI_VALUE(std::list<ObjectGuid>, ("nearest game objects no los"));
            for (auto& go : gos)
            {
                GameObject* gameObject = ai->GetGameObject(go);
                GameObjectInfo const* goInfo = gameObject->GetGOInfo();
                if (!goInfo->GetLockId())
                    continue;

                LockEntry const* lock = sLockStore.LookupEntry(goInfo->GetLockId());

                for (uint8 i = 0; i < MAX_LOCK_CASE; ++i)
                {
                    if (!lock->Type[i])
                        continue;
                    if (lock->Type[i] != LOCK_KEY_ITEM)
                        continue;

                    if (lock->Index[i] == proto->ItemId)
                    {
                        item = questItem;
                        goTarget = go;
                        unitTarget = nullptr;
                        break;
                    }
                }
            }
        }
        */
    }

    bool success = false;
    if (item)
    {
        if (goTarget)
        {
            success = UseItem(requester, item->GetEntry(), goTarget);
        }
        else
        {
            success = UseItem(requester, item->GetEntry(), unitTarget);
        }
    }

    if (success)
    {
        SetDuration(sPlayerbotAIConfig.globalCoolDown);
    }

    return success;
}
