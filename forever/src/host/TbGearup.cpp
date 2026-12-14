// `.tb gearup`: a level-appropriate dungeon set for a test character or a party of host bots. The item pool is the module's own gear
// index (host/gear/TbGearGen.cpp), the class/level/proficiency gate is the gear passes' policy, and the choice itself is the pure
// host/cmd/TbGearupPure.h (role weights, weapon damage and implicit caster power, blue before green, item-level/item-id tie-breaks).
//
// Nothing is written to the database from here: the pieces are granted through the same Player::StoreNewItemInBestSlots path `.tb additem`
// uses (host/TbTestKitItems.h), then the core's own Player::CanEquipItem/Player::SwapItem move the instance onto the body and the displaced
// piece into the bags (the calls a client's equip click makes). A refused slot leaves the character exactly as it was: the granted instance
// is destroyed again. With `replace` the displaced piece is destroyed too, on a test or run bot on a pool or test account only (DestroyReplaced;
// a real player's bot keeps it). Engine-facing like the other test-kit commands, so the option-OFF build answers through TbH3Off.cpp.
#include "host/TbH3.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbLootHelpers.h"
#include "host/TbPetFactory.h"
#include "host/TbTestKitItems.h"
#include "host/cmd/TbGearupPure.h"
#include "host/cmd/TbReplacePure.h"
#include "host/gear/TbGearGen.h"
#include "TbBotMgr.h"
#include "runtime/ClaimLifecycle.h"
#include "runtime/HireLifecycle.h"

#include "Chat.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1
// The account rule (`.tb create`, PoolRegistryPolicy.h) and the config it reads: only the slice-1 code below uses them, and the option-OFF
// build has no playerbot include path, so they are included here and not above.
#include "AccountMgr.h"
#include "Config.h"
#include "WorldSession.h"
#include "playerbot/AiFactory.h"
#include "playerbot/PlayerbotAI.h"
#include "runtime/PlayerbotAIStorage.h"
#include "playerbot/policy/world/PoolRegistryPolicy.h"

namespace TortoiseBots
{
namespace h3
{
namespace
{
bool ParseLevelWord(std::string const& word, uint32& level)
{
    if (word.empty() || word.size() > 2)
        return false;
    for (char c : word)
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    uint32 const value = uint32(std::strtoul(word.c_str(), nullptr, 10));
    if (value < 1 || value > 60)
        return false;
    level = value;
    return true;
}

std::string ItemName(uint32 itemId)
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    return proto ? proto->GetName(LOCALE_enUS) : std::string();
}

// The role weights read armour, weapon damage and the at-most-ten stat pairs; the core's template gives the values.
gearup::ItemFacts FactsOf(ItemTemplate const* proto)
{
    gearup::ItemFacts facts;
    if (!proto)
        return facts;
    if (proto->GetClass() == ITEM_CLASS_ARMOR)
    {
        facts.armour = proto->GetArmor(proto->GetBaseItemLevel());
        if (proto->GetSubClass() == ITEM_SUBCLASS_ARMOR_SHIELD)
            facts.blockValue = sObjectMgr->GetItemClassicBlock(proto->GetId());
    }
    if (proto->IsWeapon())
    {
        facts.rangedWeapon = proto->IsRangedWeapon();
        float minDamage = 0.0f;
        float maxDamage = 0.0f;
        if (tbhost::GetSafeItemDamage(proto, minDamage, maxDamage) && maxDamage > 0.0f && proto->GetDelay() > 0)
            facts.weaponDps = uint32((minDamage + maxDamage) / (proto->GetDelay() / 1000.0f) / 2.0f);
        proto->GetClassicCasterPower(proto->GetBaseItemLevel(), facts.spellPower, facts.spellHealing, facts.spellDamage);
    }
    for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
    {
        int32 const type = proto->GetStatModifierBonusStat(i);
        if (type < 0)
            continue;
        int32 const value = tbhost::GetBaseStatValue(proto, i);
        if (value == 0)
            continue;
        facts.Add(uint8(type), value);
    }
    return facts;
}

// The spec tab the combat kit plays the bot with (AiFactory::GetKitSpecTab: an ordered spec, else the tab with the most points, a forced
// tank/healer role folded in), or -1 for a character with no talents and no ordered spec: it has no spec to read, so gearup falls back
// to the class default instead of the kit's placeholder tab.
int KitSpecTab(Player* target)
{
    bool talented = false;
    for (auto const& tab : AiFactory::GetPlayerSpecTabs(target))
        if (tab.second > 0)
            talented = true;
    if (!talented && PlayerbotAIStorage::Instance().GetPlayerForcedSpecTab(target->GetGUID()) < 0)
        return -1;
    return AiFactory::GetKitSpecTab(target, PlayerbotAIStorage::Instance().GetAI(target));
}

int32 ScoreItem(uint32 itemId, gearup::Role role, Player* target, int specTab)
{
    return gearup::ScoreItem(FactsOf(sObjectMgr->GetItemTemplate(itemId)), role, uint8(target->GetClass()), specTab);
}

// The role the character is geared for: the word the command named (`dps` and `ranged` read per class), else the forced role (the stored
// forced role first, as the combat AI reads it, else the `.tb` role order; a hired companion's role is stored), else the combat kit's spec
// tab (the talent tree with the most points or an ordered spec), else the class default (TbGearupPure.h ResolveRole).
gearup::Role RoleFor(Player* target, gearup::Role asked)
{
    // An ordered role, a stored forced role, or the druid bear kit (AiFactory::BuildsBearKit: a feral druid the combat factory plays as a bear,
    // in any form). Never PlayerbotAI::IsTank: it also reads a shield or the group's substitute tank as a tank, and gearing on that feeds itself.
    bool const bearKit = AiFactory::BuildsBearKit(target, PlayerbotAIStorage::Instance().GetAI(target));
    uint8 const storedRole = PlayerbotAIStorage::Instance().GetPlayerForcedRole(target->GetGUID());
    gearup::Role const forced = gearup::OrderedRoleFor(gearup::GearupRoleCode(storedRole, WantedRole(target->GetGUID()), bearKit), bearKit);
    return gearup::ResolveRole(uint8(target->GetClass()), asked, forced, KitSpecTab(target));
}

// The granted instance is the only thing this slot may leave behind; a refusal takes it out again.
void DestroyGranted(Player* target, ObjectGuid guid)
{
    if (Item* item = target->GetItemByGuid(guid))
        if (Player::IsInventoryPos(item->GetBagSlot(), item->GetSlot()))
            target->DestroyItem(item->GetBagSlot(), item->GetSlot(), true);
}

struct EquipAnswer
{
    bool equipped = false;
    uint8 slot = 0;
    uint32 replaced = 0;
    ObjectGuid displaced;   // the piece the swap put in the bags (empty when the slot was free or the bags took none)
    std::string why;
};

std::string EquipFailureName(InventoryResult result)
{
    switch (result)
    {
    case EQUIP_ERR_CANT_EQUIP_LEVEL_I: return "level";
    case EQUIP_ERR_CANT_EQUIP_SKILL: return "skill";
    case EQUIP_ERR_CLIENT_LOCKED_OUT: return "busy";   // mid-cast: the core refuses an equip a casting character asks for
    case EQUIP_ERR_PLAYER_DEAD: return "dead";
    case EQUIP_ERR_CANT_EQUIP_EVER:
    case EQUIP_ERR_PROFICIENCY_NEEDED: return "proficiency";
    case EQUIP_ERR_NOT_EQUIPPABLE: return "not-equippable";
    case EQUIP_ERR_INV_FULL:
    case EQUIP_ERR_BAG_FULL:
    case EQUIP_ERR_NO_SLOT_AVAILABLE:
    case EQUIP_ERR_CANT_SWAP: return "bags-full";
    default: return "inventory-result-" + std::to_string(unsigned(result));
    }
}

// Gear stacks one deep, so two pieces cannot share a bag position: a shared position means the swap has room for one of them,
// not both.
bool BagRoomsOverlap(ItemPosCountVec const& first, ItemPosCountVec const& second)
{
    for (ItemPosCount const& a : first)
        for (ItemPosCount const& b : second)
            if (a.pos == b.pos)
                return true;
    return false;
}

// Grants the piece (the additem path), then puts that instance on the slot it was chosen for through the core's own checks and swap. The
// exact slot is passed on: with two rings or two trinkets worn, the core would otherwise pick the lower item-level one and could undo a
// slot this command meant to keep. A displaced piece rides the swap into the bags; a two-hander's off hand is moved by the core's own
// AutoUnequipOffhandIfNeed. When the bags cannot take what the swap would displace, nothing moves and the granted instance is destroyed again.
bool EquipGranted(Player* target, uint32 itemId, uint8 wantedSlot, EquipAnswer& answer)
{
    bool stored = false;
    std::vector<uint64> const created = items::Grant(target, itemId, 1, ItemContext::NONE, stored);
    if (created.empty())
    {
        answer.why = "not-stored";
        return false;
    }
    ObjectGuid const guid = ObjectGuid::Create<HighGuid::Item>(created.front());
    Item* fresh = target->GetItemByGuid(guid);
    if (!fresh)
    {
        answer.why = "not-stored";
        return false;
    }
    // A free slot of the item's type is equipped by the grant itself; it only ever takes an empty one, so nothing is displaced. It can
    // still land on the other hand of a dual wielder when the chosen slot is occupied. Put it on the chosen slot when the core will
    // trade the two (two rings, two trinkets); otherwise stage it in the bags and let the checked move below carry it to the slot the
    // command chose, with the displaced piece going into the slot it leaves.
    bool onBody = Player::IsEquipmentPos(fresh->GetBagSlot(), fresh->GetSlot());
    if (onBody && fresh->GetSlot() != wantedSlot)
    {
        if (Item* const wantedCurrent = target->GetItemByPos(INVENTORY_SLOT_BAG_0, wantedSlot))
        {
            uint32 const oldEntry = wantedCurrent->GetEntry();
            uint16 const wantedPos = uint16((INVENTORY_SLOT_BAG_0 << 8) | wantedSlot);
            target->SwapItem(fresh->GetPos(), wantedPos);
            Item* const after = target->GetItemByPos(INVENTORY_SLOT_BAG_0, wantedSlot);
            if (after && after->GetGUID() == guid)
            {
                answer.equipped = true;
                answer.slot = wantedSlot;
                answer.replaced = oldEntry;
                return true;
            }
        }
        ItemPosCountVec storeRoom;
        if (target->CanStoreItem(NULL_BAG, NULL_SLOT, storeRoom, fresh, false) == EQUIP_ERR_OK && !storeRoom.empty())
        {
            target->SwapItem(fresh->GetPos(), storeRoom.front().pos);
            fresh = target->GetItemByGuid(guid);
            onBody = fresh && Player::IsEquipmentPos(fresh->GetBagSlot(), fresh->GetSlot());
        }
        if (onBody || !fresh)
        {
            // The grant is stuck on the wrong body slot and the bags cannot take it either: undo it and refuse the slot.
            if (fresh)
                target->DestroyItem(fresh->GetBagSlot(), fresh->GetSlot(), true);
            answer.why = "wrong-slot";
            return false;
        }
    }
    if (onBody)
    {
        answer.equipped = true;
        answer.slot = fresh->GetSlot();
        return true;
    }

    uint16 dest = 0;
    InventoryResult const result = target->CanEquipItem(wantedSlot, dest, fresh, true);
    if (result != EQUIP_ERR_OK)
    {
        DestroyGranted(target, guid);
        answer.why = EquipFailureName(result);
        return false;
    }
    uint8 const slot = uint8(dest & 255);
    Item* const displaced = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    ObjectGuid const displacedGuid = displaced ? displaced->GetGUID() : ObjectGuid::Empty;
    // The pieces the swap moves off the body into the bags must fit before anything moves: the destination slot's piece (with the
    // slot the incoming piece leaves counted as free) and, for a two-hander onto the main hand, the off hand the core's
    // AutoUnequipOffhandIfNeed moves too (it mails the piece when the bags are full). The two may not claim the same position.
    Item* const offhand = gearup::OffhandMovesForSwap(slot, fresh->GetTemplate()->GetInventoryType(), target->CanTitanGrip(fresh))
        ? target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND)
        : nullptr;
    ItemPosCountVec displacedRoom;
    ItemPosCountVec offhandRoom;
    InventoryResult fits = EQUIP_ERR_OK;
    if (displaced)
        fits = target->CanStoreItem(fresh->GetBagSlot(), fresh->GetSlot(), displacedRoom, displaced, true);
    if (fits == EQUIP_ERR_OK && offhand)
        fits = target->CanStoreItem(NULL_BAG, NULL_SLOT, offhandRoom, offhand, false);
    if (fits == EQUIP_ERR_OK && displaced && offhand && BagRoomsOverlap(displacedRoom, offhandRoom))
        fits = EQUIP_ERR_INV_FULL;
    if (fits != EQUIP_ERR_OK)
    {
        DestroyGranted(target, guid);
        answer.why = EquipFailureName(fits);
        return false;
    }
    target->SwapItem(fresh->GetPos(), dest);
    Item* const worn = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    if (!worn || worn->GetGUID() != guid)
    {
        DestroyGranted(target, guid);
        answer.why = "swap-failed";
        return false;
    }
    answer.equipped = true;
    answer.slot = slot;
    if (!displacedGuid.IsEmpty())
    {
        // Re-resolved after the swap: a merged stack keeps the old instance, a moved one is found by GUID.
        if (Item* const moved = target->GetItemByGuid(displacedGuid))
            answer.replaced = moved->GetEntry();
        tbhost::loot::NoteBagItem(target, displacedGuid);   // the host's move, not a pickup: no equip upgrade on it
    }
    answer.displaced = displacedGuid;
    return true;
}

// The item objectives of every quest still in the character's log (incomplete, complete, failed): the items `replace` may not destroy.
// The same rule as `.tb equip replace` (TbTestKit.cpp ActiveItemObjectives); the quest log is the core's own map.
std::vector<replace::ActiveObjective> ActiveItemObjectives(Player* player)
{
    std::vector<replace::ActiveObjective> objectives;
    for (auto const& logged : player->getQuestStatusMap())
    {
        QuestStatus const status = logged.second.Status;
        if (status != QUEST_STATUS_INCOMPLETE && status != QUEST_STATUS_COMPLETE && status != QUEST_STATUS_FAILED)
            continue;
        Quest const* quest = sObjectMgr->GetQuestTemplate(logged.first);
        if (!quest)
            continue;
        for (QuestObjective const& objective : quest->GetObjectives())
            if (objective.Type == QUEST_OBJECTIVE_ITEM)
                objectives.push_back({int(objective.Type), objective.ObjectID});
    }
    return objectives;
}

// The account rule of `.tb create` (world::CreateAccountAllowed, PoolRegistryPolicy.h) on the account the character is on: a pool account
// (TBPOOL<nnnn>) or a test account that TortoiseBots.Create.TestAccounts names. `.tb login` takes a character from ANY account, so a real
// player's alt that a GM logs in is not a test or run bot. An account that cannot be named is refused (fail closed).
bool ReplacedPieceAccountAllowed(Player* target)
{
    WorldSession* const session = target->GetSession();
    std::string accountName;
    if (!session || !AccountMgr::GetName(session->GetAccountId(), accountName))
        return false;
    return TortoiseBots::world::CreateAccountAllowed(accountName, sConfigMgr->GetStringDefault("TortoiseBots.Create.TestAccounts", ""));
}

// `replace` destroys the piece the swap put in the bags, when TbGearupPure.h DestroysReplacedPiece says so: a test or run bot on a pool or test
// account, never the sender's own character, never a real player's bot (an owner's alt, a hire, a claim), never a quest item. Only the displaced
// piece is passed in, never the off hand a two-hander moves. The piece is re-resolved by GUID after the swap (a merged stack is gone, a worn one
// is not in the bags), it must be a single item in the bags, and the core's own rules hold: not in a trade, not protected from a player's destroy.
// Returns true when destroyed. `keptWhy` is set to `account-not-allowed` when the account is the only reason a piece the rule would destroy stays.
bool DestroyReplaced(Player* target, ObjectGuid const& guid, bool replace, Player* sender, std::string& keptWhy)
{
    Item* const piece = target->GetItemByGuid(guid);
    if (!piece || !Player::IsInventoryPos(piece->GetBagSlot(), piece->GetSlot()))
        return false;
    ItemTemplate const* const proto = piece->GetTemplate();
    if (!proto)
        return false;
    ObjectGuid const botGuid = target->GetGUID();
    bool const playerOwned = BotMgr::Instance().IsOwnedBot(botGuid) ||
        HireLifecycle::Instance().IsHired(botGuid) ||
        ClaimLifecycle::Instance().IsClaimed(uint32(botGuid.GetCounter()));
    bool const questItem = replace::IsQuestItem(piece->GetEntry(), proto->GetClass() == ITEM_CLASS_QUEST,
        proto->GetBonding() == BIND_QUEST, proto->GetStartQuest() != 0, ActiveItemObjectives(target));
    bool const hostBot = IsHostBot(target);
    bool const senderIsTarget = sender == target;
    // The account is read only when the rest of the rule asks for a destroy.
    bool const destroyIgnoringAccount = gearup::DestroysReplacedPiece(replace, hostBot, senderIsTarget, playerOwned, questItem, true);
    bool const accountAllowed = !destroyIgnoringAccount || ReplacedPieceAccountAllowed(target);
    if (!gearup::DestroysReplacedPiece(replace, hostBot, senderIsTarget, playerOwned, questItem, accountAllowed))
    {
        if (destroyIgnoringAccount)
            keptWhy = "account-not-allowed";
        return false;
    }
    if (piece->IsInTrade() || target->GetTradeData() || piece->IsNotEmptyBag() || piece->GetCount() != 1 ||
        proto->HasFlag(ITEM_FLAG_NO_USER_DESTROY))
        return false;
    // One durable line per destroy: what left the character, whose it was, and why (a replaced piece of a test or run bot).
    TC_LOG_INFO("tortoisebots", "TestKit: .tb gearup destroyed {} ({}) of {} ({}): the replaced piece of a test or run bot",
        piece->GetEntry(), piece->GetGUID().ToString(), target->GetName(), botGuid.ToString());
    target->DestroyItem(piece->GetBagSlot(), piece->GetSlot(), true);
    return true;
}

struct Tally
{
    uint32 equipped = 0;
    uint32 replaced = 0;
    uint32 destroyed = 0;
    uint32 kept = 0;
    uint32 none = 0;
    uint32 refused = 0;
};

void GearUpTarget(Reply& reply, Player* target, gearup::Role role, uint32 level, bool replace, Player* sender, Tally& tally)
{
    int const specTab = KitSpecTab(target);
    bool const canDualWield = target->CanDualWield();
    bool mainHandIsTwoHanded = false;
    if (Item* const mainHand = target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND))
        if (ItemTemplate const* const proto = mainHand->GetTemplate())
            mainHandIsTwoHanded = proto->GetInventoryType() == INVTYPE_2HWEAPON;

    std::vector<uint32> picked;
    for (uint8 slot : ai::GearSetSlotOrder())
    {
        if (slot == EQUIPMENT_SLOT_OFFHAND && mainHandIsTwoHanded)
            continue;

        Item* const current = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        ItemTemplate const* const currentProto = current ? current->GetTemplate() : nullptr;
        uint32 const wornEntry = current ? current->GetEntry() : 0;
        uint8 const pairedSlot = gearup::PairedSlot(slot);
        Item* const paired = pairedSlot != 255 ? target->GetItemByPos(INVENTORY_SLOT_BAG_0, pairedSlot) : nullptr;
        uint32 const pairedEntry = paired ? paired->GetEntry() : 0;
        // A two-hander onto the main hand also takes the worn off hand: without `replace` it must improve the whole weapon setup,
        // not just the main-hand slot, so a two-hander that loses to the worn pair never enters the pool (a one-hander can still win).
        Item* const wornOffhand = target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        bool const gateTwoHand = !replace && slot == EQUIPMENT_SLOT_MAINHAND && wornOffhand != nullptr;
        int32 const wornMainScore = current ? ScoreItem(wornEntry, role, target, specTab) : 0;
        int32 const wornOffhandScore = wornOffhand ? ScoreItem(wornOffhand->GetEntry(), role, target, specTab) : 0;

        std::vector<gearup::Candidate> pool;
        for (ai::GearItemCandidate const& candidate : gear::SlotCandidates(slot))
        {
            if (!gearup::QualityAllowed(candidate.quality))
                continue;
            if (!gearup::LevelAllows(gearup::Candidate{ candidate.itemId, candidate.requiredExpansion,
                    candidate.randomBonusListTemplateId, candidate.allowableClass, candidate.itemLevel,
                    candidate.requiredLevel, candidate.quality, candidate.inventoryType, candidate.itemClass,
                    candidate.subClass, 0 }, level))
                continue;
            int32 const candidateScore = ScoreItem(candidate.itemId, role, target, specTab);
            if (gateTwoHand && candidate.inventoryType == INVTYPE_2HWEAPON &&
                !gearup::TwoHandBeatsPair(candidateScore, wornMainScore, wornOffhandScore))
                continue;
            // The piece already worn in the other finger or trinket slot is never granted again: a second copy would displace it
            // for no gain (two slots holding one entry is not an upgrade).
            if (gearup::DuplicatesPairedSlot(candidate.itemId, wornEntry, pairedEntry))
                continue;
            // A unique piece the character already owns cannot be granted again. The one it is already wearing counts as owned, and
            // the attempt filter never grants a worn piece anyway (it cannot beat itself).
            if (candidate.unique && target->HasItemCount(candidate.itemId, 1, true))
                continue;
            if (std::find(picked.begin(), picked.end(), candidate.itemId) != picked.end())
                continue;
            // The class, level and armour rules above are head knowledge; the core also checks the live character (weapon skill,
            // unique-equip and level, the two-hand and off-hand state). A candidate it would refuse is not a candidate: dropping it
            // here means the slot does not spend one of its attempts on a piece the character can never wear (four untrained weapon
            // skills must not hide a usable fifth piece).
            if (candidate.itemId != wornEntry)
            {
                uint16 probe = 0;
                if (target->CanEquipNewItem(slot, probe, candidate.itemId, true) != EQUIP_ERR_OK)
                    continue;
            }

            gearup::Candidate entry;
            entry.itemId = candidate.itemId;
            entry.requiredExpansion = candidate.requiredExpansion;
            entry.randomBonusListTemplateId = candidate.randomBonusListTemplateId;
            entry.allowableClass = candidate.allowableClass;
            entry.itemLevel = candidate.itemLevel;
            entry.requiredLevel = candidate.requiredLevel;
            entry.quality = candidate.quality;
            entry.inventoryType = candidate.inventoryType;
            entry.itemClass = candidate.itemClass;
            entry.subClass = candidate.subClass;
            entry.score = candidateScore;
            entry.armourRank = gearup::ArmourRank(entry.itemClass, entry.subClass, uint8(target->GetClass()), level);
            pool.push_back(entry);
        }

        gearup::Context context;
        context.playerClass = target->GetClass();
        context.role = role;
        context.specTab = specTab;
        context.level = level;
        context.slot = slot;
        context.canDualWield = canDualWield;
        context.mainHandIsTwoHanded = mainHandIsTwoHanded;

        // A worn piece restricts the attempts to real improvements, in both modes: with `replace` the pool is ranked whole, so the
        // worn piece and every weaker piece are in the list, and a lesser fallback must not be equipped over a better worn one.
        gearup::Candidate worn;
        bool const hasWorn = current && currentProto;
        if (hasWorn)
        {
            worn.itemId = wornEntry;
            worn.itemLevel = static_cast<uint16>(currentProto->GetBaseItemLevel());
            worn.quality = static_cast<uint8>(currentProto->GetQuality());
            worn.score = ScoreItem(wornEntry, role, target, specTab);
            worn.armourRank = gearup::ArmourRank(uint8(currentProto->GetClass()), uint8(currentProto->GetSubClass()),
                uint8(target->GetClass()), level);
        }
        auto const say = [&](char const* result, uint32 itemId, int32 score, std::string const& why = {}, uint32 replaced = 0,
                             uint32 candidateId = 0, int reportSlot = -1, bool destroyed = false)
        {
            Rec rec("gearup");
            rec.S("bot", target->GetName()).N("slot", reportSlot < 0 ? slot : reportSlot).S("result", result);
            if (itemId)
                rec.N("item", itemId).S("name", ItemName(itemId));
            if (score)
                rec.N("score", score);
            if (replaced)
                rec.N("replaced", replaced);
            if (destroyed)
                rec.N("destroyed", 1);
            if (candidateId)
                rec.N("candidate", candidateId);
            if (!why.empty())
                rec.S("why", why);
            reply.Line(rec);
        };

        // Every wearable piece for the slot in the order the command picks by, the spec's own armour type first and the lower armour
        // type the class can still wear after it. A slot is attempted down this list: one piece the core refuses (a full backpack, a
        // busy character, an item its unique count rejects) must not leave the slot empty while the next piece would fit.
        std::vector<gearup::Candidate> attempts;
        for (bool armorFallback : { false, true })
        {
            std::vector<gearup::Candidate> part;
            for (gearup::Candidate const& candidate : pool)
                if (gearup::Eligible(candidate, context, armorFallback) &&
                    (!armorFallback || !gearup::Eligible(candidate, context, false)))
                    part.push_back(candidate);
            gearup::OrderCandidates(part);
            attempts.insert(attempts.end(), part.begin(), part.end());
        }
        if (hasWorn)
            attempts = gearup::GrantableAttempts(std::move(attempts), &worn);

        if (attempts.empty())
        {
            if (current)
            {
                ++tally.kept;
                gearup::ReserveSlot(current->GetEntry(), picked);
                say("kept", current->GetEntry(), currentProto ? ScoreItem(current->GetEntry(), role, target, specTab) : 0);
            }
            else
            {
                ++tally.none;
                say("none", 0, 0);
            }
            continue;
        }

        // Four pieces are enough to tell "the core refuses this slot" from "the best pick was unlucky": a slot with more than four
        // refusals ends the same way, and every refused grant is created and undone again. The probe above already dropped the pieces
        // the character can never wear, so only a grant or a swap can spend a try here.
        constexpr size_t kMaxAttempts = 4;
        uint32 const firstCandidate = attempts.front().itemId;
        int32 const firstScore = ScoreItem(firstCandidate, role, target, specTab);
        std::string firstWhy;
        uint32 chosen = 0;
        int32 chosenScore = 0;
        for (size_t attempt = 0; attempt < attempts.size() && attempt < kMaxAttempts; ++attempt)
        {
            uint32 const itemId = attempts[attempt].itemId;
            EquipAnswer answer;
            if (!EquipGranted(target, itemId, slot, answer))
            {
                if (firstWhy.empty())
                    firstWhy = answer.why;
                continue;
            }
            chosen = itemId;
            chosenScore = ScoreItem(itemId, role, target, specTab);
            ++tally.equipped;
            if (answer.replaced)
                ++tally.replaced;
            std::string keptWhy;
            bool const destroyed = !answer.displaced.IsEmpty() && DestroyReplaced(target, answer.displaced, replace, sender, keptWhy);
            if (destroyed)
                ++tally.destroyed;
            gearup::ReserveSlot(itemId, picked);
            if (answer.slot == EQUIPMENT_SLOT_MAINHAND)
            {
                ItemTemplate const* const wornProto = sObjectMgr->GetItemTemplate(itemId);
                mainHandIsTwoHanded = wornProto && wornProto->GetInventoryType() == INVTYPE_2HWEAPON;
            }
            say("equipped", itemId, chosenScore, keptWhy, answer.replaced, 0, answer.slot, destroyed);
            break;
        }
        if (!chosen)
        {
            // Nothing the core accepted beat the worn piece: it stays, and `replace` has nothing to destroy. An empty slot that
            // refused every piece keeps the `refused` answer.
            if (hasWorn)
            {
                ++tally.kept;
                gearup::ReserveSlot(wornEntry, picked);
                say("kept", wornEntry, ScoreItem(wornEntry, role, target, specTab));
            }
            else
            {
                ++tally.refused;
                say("refused", firstCandidate, firstScore, firstWhy);
            }
        }
    }
}
} // namespace

// ---- `.tb gearup <character> [level] [role] [replace] | .tb gearup party [#token]` ----
// The target rule is the test kit's (TB-1): a host bot or the sender's own character, never another real player. Every slot takes the best
// rare, else the best uncommon, the character can wear at the level; a slot is left alone when its worn piece is at least as good, unless
// `replace` asks for the best set, and then the piece it displaces is destroyed on a test or run bot on a pool or test account (DestroyReplaced;
// a real player's bot keeps it, and so does a character on any other account: its record says `why=account-not-allowed`). One record per
// equipment slot (slot, item, name, result), one end record with the counts.
bool HandleGearup(ChatHandler* handler, Trinity::ChatCommands::Tail tail)
{
    Words const args = Split(tail);
    if (!RequireBuilt(handler, args, "gearup"))
        return false;
    if (args.w.empty())
        return Fail(handler, args, "gearup", "missing-target",
            ".tb gearup <character> [level] [role] [replace] | .tb gearup party");

    size_t pos = 0;
    Address const who = ResolveAddress(args, pos, SenderPlayer(handler), false, true);
    if (!who.ok())
        return Fail(handler, args, "gearup", who.code, who.detail);
    bool const isParty = Lower(args.w[0]) == "party";

    uint32 requestedLevel = 0;
    gearup::Role requestedRole = gearup::Role::None;
    bool replace = false;
    if (isParty)
    {
        if (pos < args.w.size())
            return Fail(handler, args, "gearup", "unexpected-argument", args.w[pos]);
    }
    else
    {
        while (pos < args.w.size())
        {
            std::string const& word = args.w[pos++];
            if (Lower(word) == "replace")
            {
                if (replace)
                    return Fail(handler, args, "gearup", "unexpected-argument", word);
                replace = true;
                continue;
            }
            gearup::Role parsed = gearup::Role::None;
            if (gearup::ParseRole(word, parsed))
            {
                if (requestedRole != gearup::Role::None)
                    return Fail(handler, args, "gearup", "unexpected-argument", word);
                requestedRole = parsed;
                continue;
            }
            uint32 level = 0;
            if (ParseLevelWord(word, level))
            {
                if (requestedLevel)
                    return Fail(handler, args, "gearup", "unexpected-argument", word);
                requestedLevel = level;
                continue;
            }
            return Fail(handler, args, "gearup", "unexpected-argument", word);
        }
    }

    // Refuse before changing anyone: combat blocks an equip, a dead character cannot be equipped at all (the core's own SwapItem refuses
    // it, and a piece placed anyway would carry no stats until it was worn again), and a level above the character cannot be worn.
    for (Player* target : who.bots)
    {
        if (target->IsInCombat())
            return Fail(handler, args, "gearup", "in-combat", target->GetName() + " is in combat");
        if (!target->IsAlive())
            return Fail(handler, args, "gearup", "dead", target->GetName() + " is dead: revive it first");
        if (requestedLevel && requestedLevel > target->GetLevel())
            return Fail(handler, args, "gearup", "level-above-character",
                target->GetName() + " is level " + std::to_string(target->GetLevel()));
    }

    Reply reply(handler, args, "gearup");
    reply.Begin();
    Player* const sender = SenderPlayer(handler);
    Tally total;
    for (Player* target : who.bots)
    {
        gearup::Role const role = RoleFor(target, requestedRole);
        uint32 const level = requestedLevel ? requestedLevel : target->GetLevel();
        Tally tally;
        GearUpTarget(reply, target, role, level, replace, sender, tally);
        // A bow, gun or crossbow from the set (or kept) needs ammo of its kind in the bags and selected.
        p11::EnsureHunterStarterAmmo(target);
        total.equipped += tally.equipped;
        total.replaced += tally.replaced;
        total.destroyed += tally.destroyed;
        total.kept += tally.kept;
        total.none += tally.none;
        total.refused += tally.refused;
    }
    Rec end("gearup");
    end.P("target", LabelParts(who.label)).N("bots", who.bots.size())
       .N("equipped", total.equipped).N("replaced", total.replaced).N("kept", total.kept).N("none", total.none)
       .N("refused", total.refused).N("destroyed", total.destroyed);
    if (requestedLevel)
        end.N("level", requestedLevel);
    reply.End(end);
    return true;
}
} // namespace h3
} // namespace TortoiseBots
#endif
