
#include "playerbot/playerbot.h"
#include "DB2Stores.h"
#include "host/TbBackpackSlots.h"
#include "host/TbSpellHelpers.h"
#include "LootRollAction.h"
#include "LootAddonPush.h"
#include "../../policy/loot/LootHistoryPolicy.h"
#include "../../policy/loot/LootRollPolicy.h"
#include "../../policy/loot/LootSpecPriorityPolicy.h"
#include "../../policy/loot/LootRollNeedFitPolicy.h"
#include "../../policy/world/PoolRegistryPolicy.h"
#include "AccountMgr.h"
#include "Config.h"
#include "../../policy/quest/QuestLogPolicy.h"
#include "playerbot/strategy/values/ItemUsageValue.h"
#include "playerbot/RandomItemMgr.h"
#include "playerbot/strategy/values/LootValues.h"
#include "playerbot/strategy/ItemVisitors.h"
#include "../../../runtime/HireLifecycle.h"
#include "../../../runtime/policy/hire/HireLootPolicy.h"
#include "../../../../runtime/AltBotService.h"
#include "../../../../runtime/AltBotPolicy.h"
#include "../../../../runtime/policy/provision/GatherToolPolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/LootObjectStack.h"
#include "Group.h"
#include "Map.h"
#include "TradeData.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbAltBotHelpers.h"

#include <algorithm>
#include <ctime>

using namespace ai;

static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_NONE) == 0, "ItemUsage::ITEM_USAGE_NONE drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_AH) == 9, "ItemUsage::ITEM_USAGE_AH drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_BROKEN_AH) == 10, "ItemUsage::ITEM_USAGE_BROKEN_AH drifted from LootRollPolicy");
static_assert(static_cast<uint8>(ItemUsage::ITEM_USAGE_VENDOR) == 12, "ItemUsage::ITEM_USAGE_VENDOR drifted from LootRollPolicy");

namespace
{
    std::string RollVoteName(BotRollVote vote)
    {
        switch (vote)
        {
        case ROLL_NEED:
            return "need";
        case ROLL_GREED:
            return "greed";
        case ROLL_DISENCHANT:
            return "disenchant";
        default:
            return "pass";
        }
    }

    void LogLootRoll(PlayerbotAI* ai, ItemQualifier& itemQualifier, BotRollVote vote, std::string const& reason)
    {
        ItemTemplate const* proto = itemQualifier.GetTemplate();
        std::string itemName = proto ? proto->GetDefaultLocaleName() : "unknown item";
        std::string info2 = RollVoteName(vote) + ":" + std::to_string(itemQualifier.GetId()) + ":" + reason;
        if (sPlayerbotAIConfig.hasLog("bot_events.csv"))
            sPlayerbotAIConfig.logEvent(ai, "LootRoll", itemName, info2);

        TortoiseBots::lootlog::LootWireRow wire;
        wire.event = "LootRoll";
        wire.info2 = info2;
        wire.item = itemName;
        PushLootAddonRow(ai, std::move(wire));
    }

    ai::ItemStatSummary SummarizeItemStats(ItemTemplate const* proto)
    {
        ai::ItemStatSummary summary;
        if (!proto)
            return summary;

        for (uint32 j = 0; j < MAX_ITEM_PROTO_STATS; ++j)
        {
            uint32 statType = uint32(proto->GetStatModifierBonusStat(j));
            int32 val = tbhost::GetBaseStatValue(proto, j);
            if (val <= 0)
                continue;

            switch (statType)
            {
            case ITEM_MOD_AGILITY:
                summary.agility += val;
                break;
            case ITEM_MOD_STRENGTH:
                summary.strength += val;
                break;
            case ITEM_MOD_INTELLECT:
            case ITEM_MOD_SPIRIT:
                summary.spell += val;
                break;
            case ITEM_MOD_STAMINA:
                summary.stamina += val;
                break;
            default:
                break;
            }
        }

        uint32 const block = sObjectMgr->GetItemClassicBlock(proto->GetId());
        if (block > 0)
            summary.tank += block;

        for (ItemEffectEntry const* effect : proto->Effects)
        {
            uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
            if (!spellId)
                continue;
            if (!(effect->TriggerType == ITEM_SPELLTRIGGER_ON_EQUIP ||
                  (!proto->IsWeapon() && proto->GetInventoryType() != INVTYPE_HOLDABLE &&
                   (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE || effect->TriggerType == ITEM_SPELLTRIGGER_ON_PROC))))
                continue;

            SpellInfo const* spellproto = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
            if (!spellproto)
                continue;

            auto const& effects = spellproto->GetEffects();
            size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
            for (size_t j = 0; j < effectCount; ++j)
            {
                int32 const basePoints = TbSpellHelpers::EffectBasePoints(spellproto, j);
                if (effects[j].Effect != SPELL_EFFECT_APPLY_AURA || basePoints < 0)
                    continue;

                uint32 points = uint32(basePoints + 1);
                uint32 auraName = effects[j].ApplyAuraName;

                if (auraName == SPELL_AURA_MOD_DAMAGE_DONE ||
                    auraName == SPELL_AURA_MOD_HEALING_DONE ||
                    auraName == SPELL_AURA_MOD_SPELL_HIT_CHANCE ||
                    auraName == SPELL_AURA_MOD_SPELL_CRIT_CHANCE ||
                    auraName == SPELL_AURA_MOD_SPELL_CRIT_CHANCE ||
                    auraName == SPELL_AURA_MOD_TARGET_RESISTANCE)
                {
                    summary.spell += points;
                }
                else if (auraName == SPELL_AURA_MOD_SHIELD_BLOCKVALUE_PCT ||
                         auraName == SPELL_AURA_MOD_PARRY_PERCENT ||
                         auraName == SPELL_AURA_MOD_DODGE_PERCENT ||
                         auraName == SPELL_AURA_MOD_BLOCK_PERCENT)
                {
                    summary.tank += points;
                }
            }
        }

        return summary;
    }
}

bool LootStartRollAction::Execute(Event& event)
{
    WorldPacket p(event.GetPacket()); //WorldPacket packet for CMSG_LOOT_ROLL, (8+4+1)
    ObjectGuid creatureGuid;
    uint32 itemSlot;
    uint32 itemId;
    uint32 randomSuffix;
    int32 randomPropertyId;
    uint32 timeout;

    p.rpos(0); //reset packet pointer
    p >> creatureGuid; //creature guid what we're looting
    p >> itemSlot; // the itemEntryId for the item that shall be rolled for
    p >> itemId; // the itemEntryId for the item that shall be rolled for
    p >> randomSuffix; // randomSuffix
    p >> randomPropertyId; // item random property ID
    p >> timeout;  // the countdown time to choose "need" or "greed"

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    if (!bot->GetGroup())
        return false;

    // One packet is sent per item, so remember exactly this slot. The old
    // code walked every loot slot through Loot::GetRollForSlot and found
    // nothing, and bailed out entirely once the creature was known - which
    // would have dropped the second item of any corpse anyway.
    bool known = false;
    auto range = lootRolls.equal_range(creatureGuid);
    for (auto itr = range.first; itr != range.second; ++itr)
    {
        if (itr->second == itemSlot)
        {
            known = true;
            break;
        }
    }

    // Prune vote sightings for rolls that already resolved (#967): match the
    // exact (guid, slot) pair against the pre-insert state, so a stale entry
    // for this same pair (same mob respawned, same slot rolling again) can
    // never demote the fresh roll. Runs BEFORE the insert for that reason.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    for (auto itr = seenVotes.begin(); itr != seenVotes.end();)
    {
        bool alive = false;
        auto range = lootRolls.equal_range(std::get<0>(itr->first));
        for (auto roll = range.first; roll != range.second; ++roll)
        {
            if (roll->second == std::get<1>(itr->first))
            {
                alive = true;
                break;
            }
        }
        if (!alive)
            itr = seenVotes.erase(itr);
        else
            ++itr;
    }
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    if (!known)
        lootRolls.insert({ creatureGuid, itemSlot });

    ActiveRolls::CleanUp(bot, lootRolls);

    SET_AI_VALUE(LootRollMap, "active rolls", lootRolls);

    return false;
}

bool LootVoteAction::Execute(Event& event)
{
    WorldPacket p(event.GetPacket()); //WorldPacket packet for SMSG_LOOT_ROLL, (8+4+8+4+4+4+1+1)
    ObjectGuid lootGuid;
    uint32 itemSlot;
    ObjectGuid voterGuid;
    uint32 itemId;
    p.rpos(0); //reset packet pointer
    p >> lootGuid; //creature guid what we're looting
    p >> itemSlot; // the loot slot rolled for
    p >> voterGuid; // who voted
    p >> itemId; // the itemEntryId voted on
    p.read_skip<uint32>(); // randomSuffix, unused
    uint32 randomPropertyId = 0;
    p >> randomPropertyId;
    uint8 rollNumber = 0;
    p >> rollNumber;
    uint8 rollType = ROLL_PASS;
    p >> rollType;

    // Core wire format (Group::CountRollVote): a live vote is (number 0,
    // type 0) for NEED, (128, 2) for GREED, (128, 128) for PASS. Anything
    // else carries a real roll number and is a post-resolution echo
    // (CountTheRoll) - the roll is already decided, ignore it.
    if (ai::LootVoteIsEcho(rollNumber, rollType))
        return false;
    ai::LootRollVote liveVote = ai::LootWireVote(rollNumber, rollType);

    if (voterGuid == bot->GetGUID())
        return false;

    Player* voter = ObjectAccessor::FindPlayer(voterGuid);
    if (!voter || !ai->IsRealPlayer(voter))
        return false;

    // Only while the bot is still holding this roll: late duplicates and
    // echoes for an already-voted slot never land.
    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");
    bool active = false;
    auto range = lootRolls.equal_range(lootGuid);
    for (auto roll = range.first; roll != range.second; ++roll)
    {
        if (roll->second == itemSlot)
        {
            active = true;
            break;
        }
    }
    if (!active)
        return false;

    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    seenVotes[{ lootGuid, itemSlot, voterGuid }] = (uint8)liveVote;
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    return true;
}

bool RollAction::Execute(Event& event)
{
    Player* requester = event.GetOwner() ? event.GetOwner() : GetMaster();
    std::string text = event.GetParam();

    if (text.empty())
    {
        ai->TellPlayerNoFacing(requester, "Please give a roll type or item. See " + ChatHelper::formatValue("help", "action:roll", "roll help") + " for more information.");
        return false;
    }

    ItemIds ids = ChatHelper::parseItems(text);

    std::string type = "auto";
    if (ids.empty())
        type = text;
    else
        type = text.substr(0, text.find(" "));

    if (type == "emote")
    {
        std::vector<std::string> args = ChatHelper::splitString(text, " ");

        if (args.size() == 2)
            args = { args[0], "1", args[1] };
        if (args.size() == 1)
            args = { args[0], "1", "100" };

        for (char& d : args[1]) //Check if itemId contains only numbers
            if (!isdigit(d))
                return false;

        for (char& d : args[2]) //Check if itemId contains only numbers
            if (!isdigit(d))
                return false;

        tbhost::loot::RandomRoll(bot, stoi(args[1]), stoi(args[2]));

        return true;
    }

    bool rollFeedback = AI_VALUE2(bool, "manual bool", "roll feedback");

    if (type == "feedback")
    {
        rollFeedback = !rollFeedback;

        if (!rollFeedback)
            ai->TellPlayerNoFacing(requester, "Roll feedback disabled.");
        else
            ai->TellPlayerNoFacing(requester, "Roll feedback enabled.");

        SET_AI_VALUE2(bool, "manual bool", "roll feedback", rollFeedback);

        return true;
    }

    if (!bot->GetGroup())
        return false;

    if (AI_VALUE(LootRollMap, "active rolls").empty())
        return false;

    if (AI_VALUE(uint8, "bag space") >= 100)
        return false;

    if (type != "need" && type != "greed" && type != "pass" && type != "auto")
    {
        ai->TellPlayerNoFacing(requester, "Please give a correct roll type. need, greed, pass or auto. See " + ChatHelper::formatValue("help", "action:roll", "roll help") + " for more information.");
        return false;
    }

    BotRollVote vote = MAX_ROLL_TYPE;

    if (type.find("need") == 0)
        vote = ROLL_NEED;
    else if (type.find("greed") == 0)
        vote = ROLL_GREED;
    else if (type.find("pass") == 0)
        vote = ROLL_PASS;

    uint32 rolledItems = 0;

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    for (auto roll : lootRolls)
    {
        ItemQualifier itemQualifier = GetRollItem(roll.first, roll.second);

        if (!itemQualifier.GetId())
            continue;

        if (!ids.empty() && ids.find(itemQualifier.GetId()) == ids.end())
            continue;

        BotRollVote doVote = vote;
        if (doVote == MAX_ROLL_TYPE) //Auto
        {
            rolledItems += RollWithEtiquette(roll.first, roll.second);
            continue;
        }
        else
        {
            std::string orderReason = std::string("ordered by ") + (requester ? requester->GetName() : "?");
            if (!StoreLootAction::IsLootAllowed(itemQualifier, PlayerbotAIStorage::Instance().GetAI(bot)))
                orderReason += " (can not be looted)";
            LogLootRoll(ai, itemQualifier, doVote, orderReason);
        }

        rolledItems += RollOnItemInSlot(doVote, roll.first, roll.second);
    }

    return rolledItems;
}

ItemQualifier RollAction::GetRollItem(ObjectGuid lootGuid, uint32 slot)
{
    if (Loot* loot = LootOfGuidCompat(bot, lootGuid))
        if (LootItem* item = tbhost::loot::ItemOfSlot(loot, slot))
            return ItemQualifier(item);

    // The core keeps active roll state private; do not infer an item or vote.
    return ItemQualifier();
}

BotRollVote RollAction::CalculateRollVote(ItemQualifier& itemQualifier, BotRollVote* finalVote, std::string* reasonOut, bool log)
{
    ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", itemQualifier.GetQualifier());

    BotRollVote needVote = ROLL_PASS;
    switch (usage)
    {
    case ItemUsage::ITEM_USAGE_EQUIP:
    case ItemUsage::ITEM_USAGE_GUILD_TASK:
    case ItemUsage::ITEM_USAGE_FORCE_NEED:
        needVote = ROLL_NEED;
        break;
    case ItemUsage::ITEM_USAGE_SKILL:
    case ItemUsage::ITEM_USAGE_USE:
    case ItemUsage::ITEM_USAGE_AH:
    case ItemUsage::ITEM_USAGE_BROKEN_AH:
    case ItemUsage::ITEM_USAGE_VENDOR:
    case ItemUsage::ITEM_USAGE_FORCE_GREED:
        needVote = ROLL_GREED;
        break;
    case ItemUsage::ITEM_USAGE_DISENCHANT:
        needVote = ROLL_GREED;
        break;
    }

    // Gear the bot will wear once it levels up is still an upgrade for it.
    bool const futureUpgrade = needVote != ROLL_NEED && usage != ItemUsage::ITEM_USAGE_FORCE_GREED &&
        ItemUsageValue::IsFutureUpgrade(itemQualifier, bot, ai);
    if (futureUpgrade)
        needVote = ROLL_NEED;

    // special case for bad equip
    if (usage == ItemUsage::ITEM_USAGE_BAD_EQUIP)
    {
        bool shouldEquipBadItems = sPlayerbotAIConfig.rollBadItemsWithPlayer || !ai->HasRealPlayerMaster();
        if (shouldEquipBadItems)
            needVote = ROLL_NEED;
        else
            needVote = ROLL_GREED;
    }
    Group* group = bot->GetGroup();
    Map* map = bot->GetMap();
    const ItemTemplate* itemProto = itemQualifier.GetTemplate();
    bool sharedLoot = group && (group->GetLootMethod() == GROUP_LOOT || group->GetLootMethod() == NEED_BEFORE_GREED);
    bool groupLootContext = sharedLoot || (map && (map->IsDungeon() || map->IsRaid()));
    uint32 specId = sRandomItemMgr.GetPlayerSpecId(bot, ai);
    if (!specId)
        specId = sRandomItemMgr.GetFallbackSpecId(bot->GetClass());

    if (usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        itemProto && itemProto->GetClass() == ITEM_CLASS_ARMOR &&
        groupLootContext &&
        !sRandomItemMgr.ShouldEquipArmorForSpec(bot->GetClass(), specId, itemProto))
    {
        needVote = ROLL_GREED;
    }
    // Issue #189 Phase 2: roll weapons the same way the bot would wear them.
    if (usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        itemProto && itemProto->GetClass() == ITEM_CLASS_WEAPON &&
        groupLootContext &&
        !sRandomItemMgr.ShouldEquipWeaponForSpec(bot, bot->GetClass(), specId, itemProto, bot->CanDualWield()))
    {
        needVote = ROLL_GREED;
    }

    // Issue #1284: NEED only gear this class/role/spec actually uses well.
    // A healer must not NEED a strength two-hander made for warriors; the
    // item's primary stat family is checked against the spec's stat family
    // (pure policy in LootRollNeedFitPolicy.h), and a mismatch steps down to
    // GREED. An explicit FORCE_NEED order still wins.
    bool roleMismatch = false;
    if (usage != ItemUsage::ITEM_USAGE_FORCE_NEED && needVote == ROLL_NEED &&
        itemProto && (itemProto->GetClass() == ITEM_CLASS_ARMOR ||
                      itemProto->GetClass() == ITEM_CLASS_WEAPON))
    {
        ai::ItemStatSummary const itemStats = SummarizeItemStats(itemProto);
        ai::ItemStatFamily const itemFamily = ai::DeriveItemStatFamily(itemStats);
        ai::ItemStatFamily botFamily = sRandomItemMgr.GetSpecStatFamily(specId);
        if (botFamily == ai::ItemStatFamily::None)
            botFamily = ai::GetFallbackClassStatFamily(bot->GetClass());
        if (!ai::LootRollNeedFitsRole(itemFamily, botFamily, bot->GetClass()))
        {
            needVote = ROLL_GREED;
            roleMismatch = true;
        }
    }

    // Donor-parity vote gates (mod-playerbots LootRollAction::Execute,
    // CanBotUseToken, RollUniqueCheck; E08). All three apply only to the
    // plain auto vote: an explicit FORCE_NEED / FORCE_GREED from the
    // player (or the bad-equip rule above) is a direct order and wins.
    // Pool bots only for recipe/token (no competing player rolls against
    // them); the duplicate-unique demotion applies to every bot because
    // the core refuses a second unique copy anyway.
    bool poolRoll = !ai->HasRealPlayerMaster();
    if (itemProto && usage != ItemUsage::ITEM_USAGE_FORCE_NEED &&
        usage != ItemUsage::ITEM_USAGE_FORCE_GREED)
    {
        Group* rollGroup = bot->GetGroup();
        if (rollGroup && !ai::LootMethodTakesRolls((int)rollGroup->GetLootMethod()))
        {
            std::string lootMethodReason = "because the group's loot method takes no rolls.";
            if (finalVote)
                *finalVote = ROLL_PASS;
            if (reasonOut)
                *reasonOut = lootMethodReason;
            if (log)
                LogLootRoll(ai, itemQualifier, ROLL_PASS, lootMethodReason);
            return ROLL_PASS;
        }

        // Recipe gate: SKILL usage on a recipe is already the learned-state
        // verdict (ItemUsageValue: known recipes fall to KEEP/NONE, unknown
        // + usable ones read SKILL) - NEED it when learnable, PASS a
        // soulbound one it cannot use, GREED a tradeable one for the AH.
        if (poolRoll && itemProto->GetClass() == ITEM_CLASS_RECIPE)
        {
            bool canLearn = usage == ItemUsage::ITEM_USAGE_SKILL;
            if (usage == ItemUsage::ITEM_USAGE_SKILL || usage == ItemUsage::ITEM_USAGE_KEEP ||
                usage == ItemUsage::ITEM_USAGE_NONE)
            {
                ai::LootRollVote recipeVote = ai::RecipeRollVote(canLearn,
                    itemProto->GetBonding() == BIND_ON_ACQUIRE);
                needVote = recipeVote == ai::LootRollVote::Need ? ROLL_NEED :
                    recipeVote == ai::LootRollVote::Greed ? ROLL_GREED : ROLL_PASS;
            }
        }
        // Class-token gate: epic junk-class tokens are NEEDed only by a
        // class in their AllowableClass mask (donor CanBotUseToken; empty
        // mask is unrestricted).
        else if (poolRoll && itemProto->GetClass() == ITEM_CLASS_MISCELLANEOUS &&
            itemProto->GetQuality() == ITEM_QUALITY_EPIC)
        {
            needVote = ai::TokenUsableByClass(uint32(itemProto->GetAllowableClass()), bot->GetClassMask()) ?
                ROLL_NEED : ROLL_GREED;
        }

        // Duplicate-unique gate (donor RollUniqueCheck at the default
        // NEED-becomes-GREED level): a UNIQUE_EQUIPPED item already worn,
        // or a stack already at MaxCount, cannot be looted again.
        if (needVote == ROLL_NEED && itemProto->GetMaxCount() > 0 &&
            bot->GetItemCount(itemProto->GetId(), false) >= itemProto->GetMaxCount())
            needVote = ROLL_GREED;
        if (needVote == ROLL_NEED && itemProto->HasFlag(ITEM_FLAG_UNIQUE_EQUIPPABLE))
        {
            bool equipped = false;
            for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
                if (Item* worn = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    if (worn->GetEntry() == itemProto->GetId())
                    {
                        equipped = true;
                        break;
                    }
            if (equipped && ai::UniqueCopyOwned(true, true, 1, 1))
                needVote = ROLL_GREED;
        }
    }


    bool canLoot = StoreLootAction::IsLootAllowed(itemQualifier, PlayerbotAIStorage::Instance().GetAI(bot));

    std::string reason = "because it can not be looted.";
    if (canLoot)
        reason = roleMismatch ? "because it does not fit the bot's class, role and spec stats." :
            futureUpgrade && itemQualifier.GetTemplate() ?
                "as a future upgrade (requires level " + std::to_string(tbhost::GetItemRequiredLevel(itemQualifier.GetTemplate())) + ")." :
                ItemUsageValue::ReasonForNeed(usage, itemQualifier, 1, bot);

    if (AI_VALUE2(bool, "manual bool", "roll feedback"))
    {
        std::string voteName = "Passing";
        if (needVote == ROLL_GREED)
            voteName = "Rolling greed";
        else if (needVote == ROLL_NEED)
            voteName = "Rolling need";
        else if (needVote == ROLL_DISENCHANT)
            voteName = "Rolling disenchant";

        ai->TellPlayerNoFacing(ai->GetMaster(), voteName + " on " + ChatHelper::formatItem(itemQualifier) + " " + reason);
    }

    // Issue #872: an autonomous alt rolls Greed or Pass, never Need (C).
    if (needVote == ROLL_NEED &&
        TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        needVote = ROLL_GREED;

    BotRollVote decision = canLoot ? needVote : ROLL_PASS;
    if (finalVote)
        *finalVote = decision;
    if (reasonOut)
        *reasonOut = reason;
    if (log)
        LogLootRoll(ai, itemQualifier, decision, reason);

    return decision;
}

bool RollAction::RollOnItemInSlot(BotRollVote vote, ObjectGuid lootGuid, uint32 slot)
{
    Group* group = bot->GetGroup();
    if (!group)
        return false;

    if (vote != ROLL_NEED && vote != ROLL_GREED && vote != ROLL_PASS)
        vote = ROLL_PASS;

    // Same entry point the client uses via CMSG_LOOT_ROLL. The core checks
    // eligibility and resolves the roll once everyone has voted.
    if (!tbhost::loot::CastRollVote(bot, lootGuid, slot, vote))
        return false;

    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");

    ActiveRolls::CleanUp(bot, lootRolls, lootGuid, slot);

    SET_AI_VALUE(LootRollMap, "active rolls", lootRolls);

    // The bot voted: its decision for this slot is final, so drop the vote
    // sightings with it. A later roll on the same pair starts untainted.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    for (auto itr = seenVotes.begin(); itr != seenVotes.end();)
    {
        if (std::get<0>(itr->first) == lootGuid && std::get<1>(itr->first) == slot)
            itr = seenVotes.erase(itr);
        else
            ++itr;
    }
    SET_AI_VALUE(LootVoteMap, "seen need rolls", seenVotes);

    return true;
}

// Would rolling need on this item take it from a real player? Every real
// player in the group who is in this roll counts (same map, inside the
// core's loot distance of the corpse). seenVoter/seenVote carry the one
// vote the bot knows: its owner's own CMSG_LOOT_ROLL that woke "delayed
// roll". The core keeps the other votes private, so an unseen player's bare
// "can use it" only competes for a hired companion grouped with its master
// (#967): alts wait like pool bots instead.
bool RollAction::RealPlayerMayNeed(ObjectGuid lootGuid, ItemQualifier& itemQualifier, ObjectGuid seenVoter, uint8 seenVote)
{
    const ItemTemplate* proto = itemQualifier.GetTemplate();
    if (!proto || !bot->GetGroup() || !bot->GetMap())
        return false;

    Creature* lootTarget = bot->GetMap()->GetCreature(lootGuid);

    bool const yieldUnseenUsable = TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) &&
        ai->HasRealPlayerMaster();
    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !tbhost::loot::MemberInLootRange(member, lootTarget))
            continue;

        bool voteSeen = !seenVoter.IsEmpty() && member->GetGUID() == seenVoter && seenVote < MAX_ROLL_FROM_CLIENT;
        ai::LootRollVote vote = voteSeen ? ai::LootRollVote(seenVote) : ai::LootRollVote::Pass;
        bool canUse = member->CanUseItem(proto) == EQUIP_ERR_OK;

        if (ai::RealPlayerCompetes(voteSeen, vote, canUse, yieldUnseenUsable))
            return true;
    }

    return false;
}

// True while this bot must hold its vote on this roll: a pool bot (or alt)
// in a group with real players waits so the humans get the whole window,
// voting ~15 s before it ends or as soon as every real roller has voted
// (#967). Hired companions grouped with their master never wait (they keep
// the old yield-on-usable behaviour); bot-only groups vote at once.
bool RollAction::ShouldWaitForPlayers(ObjectGuid lootGuid, uint32 slot)
{
    Group* group = bot->GetGroup();
    if (!group || !bot->GetMap())
        return false;

    if (TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) && ai->HasRealPlayerMaster())
        return false;

    bool anyRealPlayer = false;
    Creature* lootTarget = bot->GetMap()->GetCreature(lootGuid);
    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !tbhost::loot::MemberInLootRange(member, lootTarget))
            continue;

        anyRealPlayer = true;
        break;
    }

    if (!anyRealPlayer)
        return false;

    // A NEED the bot already saw ends the wait on its own: the vote is
    // decided (step down to GREED), so cast it now.
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
    bool seenNeed = false;
    for (auto const& entry : seenVotes)
    {
        if (std::get<0>(entry.first) == lootGuid && std::get<1>(entry.first) == slot &&
            (ai::LootRollVote)entry.second == ai::LootRollVote::Need)
        {
            seenNeed = true;
            break;
        }
    }
    if (seenNeed)
        return false;

    // The core counts down from LOOT_ROLL_TIMEOUT (60 s); a zero timer means
    // the window already resolved - vote now rather than hold forever.
    uint32 remainingMs = lootTarget ? 0 : 0;
    if (!remainingMs)
        return false;

    return !ai::RollWaitElapsed(remainingMs, AllRealRollersVoted(lootGuid, slot));
}
// True when every real player in this roll already voted: each eligible
// roller (same map, loot distance, CanUseItem OK, AllowedForPlayer) has a
// recorded live vote for this (guid, slot) - need, greed or pass. The
// recorder only stores packets for active rolls, so an entry here is fresh
// by construction. Cheap on purpose: one short member walk over the group
// (usually 5), no world scan, no DB.
bool RollAction::AllRealRollersVoted(ObjectGuid lootGuid, uint32 slot)
{
    ItemQualifier itemQualifier = GetRollItem(lootGuid, slot);
    const ItemTemplate* proto = itemQualifier.GetTemplate();
    if (!proto)
        return false;

    Loot* loot = LootOfGuidCompat(bot, lootGuid);
    LootItem* item = tbhost::loot::ItemAtIndex(loot, slot);

    Creature* lootTarget = bot->GetMap() ? bot->GetMap()->GetCreature(lootGuid) : nullptr;
    LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");

    for (Player* member : ai->GetPlayersInGroup())
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !tbhost::loot::MemberInLootRange(member, lootTarget))
            continue;

        if (member->CanUseItem(proto) != EQUIP_ERR_OK)
            continue;

        if (item && !tbhost::loot::ItemAllowedFor(item, member, loot))
            continue;

        if (seenVotes.find({ lootGuid, slot, member->GetGUID() }) == seenVotes.end())
            return false;
    }

    return true;
}

// Find a group member whose spec fits the item better than this bot.
Player* RollAction::FindBetterFittingMember(ObjectGuid lootGuid, uint32 slot, ItemQualifier& itemQualifier, ObjectGuid seenVoter, uint8 seenVote)
{
    Group* group = bot->GetGroup();
    Map* map = bot->GetMap();
    const ItemTemplate* itemProto = itemQualifier.GetTemplate();
    if (!group || !map || !itemProto)
        return nullptr;

    bool sharedLoot = (group->GetLootMethod() == GROUP_LOOT || group->GetLootMethod() == NEED_BEFORE_GREED);
    bool groupLootContext = sharedLoot || map->IsDungeon() || map->IsRaid();
    if (!groupLootContext)
        return nullptr;

    ai::ItemStatSummary itemStats = SummarizeItemStats(itemProto);
    ai::ItemStatFamily itemFamily = ai::DeriveItemStatFamily(itemStats);
    if (itemFamily == ai::ItemStatFamily::None)
        return nullptr;

    uint32 botSpecId = sRandomItemMgr.GetPlayerSpecId(bot, ai);
    if (!botSpecId)
        botSpecId = sRandomItemMgr.GetFallbackSpecId(bot->GetClass());
    std::string botSpecName = sRandomItemMgr.GetSpecName(botSpecId);
    ai::ItemStatFamily botFamily = sRandomItemMgr.GetSpecStatFamily(botSpecId);
    if (botFamily == ai::ItemStatFamily::None)
        botFamily = ai::GetFallbackClassStatFamily(bot->GetClass());

    Creature* lootTarget = map->GetCreature(lootGuid);
    bool isWeapon = itemProto->GetClass() == ITEM_CLASS_WEAPON;
    bool isRangedWeapon = isWeapon && itemProto->IsRangedWeapon();

    Loot* loot = LootOfGuidCompat(bot, lootGuid);
    LootItem* item = tbhost::loot::ItemAtIndex(loot, slot);

    bool const hiredYieldsToPlayers = TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()) &&
        ai->HasRealPlayerMaster();

    // Every member, bots included: GetPlayersInGroup() lists real players only.
    for (Player* member : LiveGroupMembers(group))
    {
        if (member == bot || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;

        if (lootTarget && !tbhost::loot::MemberInLootRange(member, lootTarget))
            continue;

        PlayerbotAI* memberAi = PlayerbotAIStorage::Instance().GetAI(member);
        bool isMemberBot = memberAi && !memberAi->IsRealPlayer();

        // A bot that only lacks the level still counts: it wants it as a future upgrade.
        if (member->CanUseItem(itemProto) != EQUIP_ERR_OK &&
            !(isMemberBot && ItemUsageValue::IsFutureUpgrade(itemQualifier, member, memberAi)))
            continue;

        if (isMemberBot)
        {
            uint32 memberSpecId = sRandomItemMgr.GetPlayerSpecId(member, memberAi);
            if (!memberSpecId)
                memberSpecId = sRandomItemMgr.GetFallbackSpecId(member->GetClass());
            std::string memberSpecName = sRandomItemMgr.GetSpecName(memberSpecId);

            if (itemProto->GetClass() == ITEM_CLASS_ARMOR &&
                !sRandomItemMgr.ShouldEquipArmorForSpec(member->GetClass(), memberSpecId, itemProto))
                continue;

            if (itemProto->GetClass() == ITEM_CLASS_WEAPON &&
                !sRandomItemMgr.ShouldEquipWeaponForSpec(member, member->GetClass(), memberSpecId, itemProto, member->CanDualWield()))
                continue;

            ItemUsage memberUsage = memberAi->GetAiObjectContext()->GetValue<ItemUsage>("item usage", itemQualifier.GetQualifier())->Get();
            if (memberUsage != ItemUsage::ITEM_USAGE_EQUIP && !ItemUsageValue::IsFutureUpgrade(itemQualifier, member, memberAi))
                continue;

            // A member that cannot take it (unique already owned, loot rules) leaves it to the others.
            if (!StoreLootAction::IsLootAllowed(itemQualifier, memberAi))
                continue;

            ai::ItemStatFamily memberFamily = sRandomItemMgr.GetSpecStatFamily(memberSpecId);
            if (memberFamily == ai::ItemStatFamily::None)
                memberFamily = ai::GetFallbackClassStatFamily(member->GetClass());

            if (ai::MemberFitsBetter(botFamily, bot->GetClass(), botSpecName,
                                     memberFamily, member->GetClass(), memberSpecName,
                                     itemFamily, isWeapon, isRangedWeapon, false))
            {
                return member;
            }
        }
        else
        {
            // A real player gets the whole roll window (the bot waits for it)
            // and competes only by rolling need, which RealPlayerMayNeed sees.
            // Only a hired companion still yields to a player it guesses fits.
            if (!hiredYieldsToPlayers)
                continue;

            if (item && !tbhost::loot::ItemAllowedFor(item, member, loot))
                continue;

            // A player who already greeded or passed leaves the item to the others.
            bool voteSeen = false;
            ai::LootRollVote knownVote = ai::LootRollVote::Pass;
            if (!seenVoter.IsEmpty() && member->GetGUID() == seenVoter && seenVote < MAX_ROLL_FROM_CLIENT)
            {
                voteSeen = true;
                knownVote = (ai::LootRollVote)seenVote;
            }
            else
            {
                LootVoteMap seenVotes = AI_VALUE(LootVoteMap, "seen need rolls");
                auto itr = seenVotes.find({ lootGuid, slot, member->GetGUID() });
                if (itr != seenVotes.end())
                {
                    voteSeen = true;
                    knownVote = (ai::LootRollVote)itr->second;
                }
            }

            if (voteSeen && (knownVote == ai::LootRollVote::Greed || knownVote == ai::LootRollVote::Pass))
                continue;

            if (ai::MemberFitsBetter(botFamily, bot->GetClass(), botSpecName,
                                     ai::ItemStatFamily::None, member->GetClass(), "",
                                     itemFamily, isWeapon, isRangedWeapon, true))
            {
                return member;
            }
        }
    }

    return nullptr;
}

// Vote on one item the polite way: never roll need against a real player.
bool RollAction::RollWithEtiquette(ObjectGuid lootGuid, uint32 slot, ObjectGuid seenVoter, uint8 seenVote)
{
    ItemQualifier itemQualifier = GetRollItem(lootGuid, slot);
    if (!itemQualifier.GetId())
        return false;

    if (!TortoiseBots::HireMayLoot(TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()),
            sPlayerbotAIConfig.hireLoot))
    {
        LogLootRoll(ai, itemQualifier, ROLL_PASS, "because hired companion loot is off.");
        return RollOnItemInSlot(ROLL_PASS, lootGuid, slot);
    }

    std::string reason;
    BotRollVote vote = CalculateRollVote(itemQualifier, nullptr, &reason, false);

    if (vote == ROLL_NEED)
    {
        // A FORCE_NEED usage is the player's own order and still needs.
        bool forcedNeed = AI_VALUE2(ItemUsage, "item usage", itemQualifier.GetQualifier()) == ItemUsage::ITEM_USAGE_FORCE_NEED;
        bool seenNeed = false;
        LootVoteMap seen = AI_VALUE(LootVoteMap, "seen need rolls");
        for (auto const& entry : seen)
        {
            if (std::get<0>(entry.first) == lootGuid && std::get<1>(entry.first) == slot &&
                (ai::LootRollVote)entry.second == ai::LootRollVote::Need)
            {
                seenNeed = true;
                break;
            }
        }
        bool competes = !forcedNeed && (RealPlayerMayNeed(lootGuid, itemQualifier, seenVoter, seenVote) || seenNeed);
        if (ai::PoliteRollVote(ai::LootRollVote::Need, competes, forcedNeed) == ai::LootRollVote::Greed)
        {
            vote = ROLL_GREED;

            if (AI_VALUE2(bool, "manual bool", "roll feedback"))
                ai->TellPlayerNoFacing(ai->GetMaster(), "Rolling greed on " + ChatHelper::formatItem(itemQualifier) + " instead: a player in the group may need it.");

            LogLootRoll(ai, itemQualifier, vote, reason + " Stepped down to greed: a player in the group may need it.");
            return RollOnItemInSlot(vote, lootGuid, slot);
        }

        // Another group member whose spec the item is made for goes first.
        if (!forcedNeed)
        {
            Player* betterMember = FindBetterFittingMember(lootGuid, slot, itemQualifier, seenVoter, seenVote);
            if (betterMember)
            {
                vote = ROLL_GREED;

                if (AI_VALUE2(bool, "manual bool", "roll feedback"))
                    ai->TellPlayerNoFacing(ai->GetMaster(), "Rolling greed on " + ChatHelper::formatItem(itemQualifier) + " instead: " + betterMember->GetName() + " fits it better.");

                LogLootRoll(ai, itemQualifier, vote, reason + " Stepped down to greed: " + betterMember->GetName() + " fits it better.");
                return RollOnItemInSlot(vote, lootGuid, slot);
            }
        }
    }

    LogLootRoll(ai, itemQualifier, vote, reason);

    return RollOnItemInSlot(vote, lootGuid, slot);
}

bool LootRollAction::Execute(Event& event)
{
    Player* bot = QueryItemUsageAction::ai->GetBot();

    WorldPacket p(event.GetPacket()); //WorldPacket packet for CMSG_LOOT_ROLL, (8+4+1)
    ObjectGuid guid;
    uint32 slot;
    uint8 rollType;
    p.rpos(0); //reset packet pointer
    p >> guid; //guid of the item rolled
    p >> slot; //number of players invited to roll
    p >> rollType; //need,greed or pass on roll

    // The packet is the owner's own vote: when they passed or greeded, the
    // bot may need without competing with them.
    Player* voter = GetMaster();
    return RollWithEtiquette(guid, slot, voter ? voter->GetGUID() : ObjectGuid(), rollType);
}

bool AutoLootRollAction::Execute(Event& event)
{
    LootRollMap lootRolls = AI_VALUE(LootRollMap, "active rolls");
    if (lootRolls.empty())
        return false;

    // Vote every roll whose wait elapsed in this tick: waiting synchronises
    // votes near the deadline, so one random roll per tick would drain N
    // simultaneous rolls over ~N ticks (#967 S1). Rolls still waiting stay
    // in "active rolls" for the next tick.
    uint32 voted = 0;
    for (auto const& roll : lootRolls)
    {
        if (ShouldWaitForPlayers(roll.first, roll.second))
            continue;

        if (RollWithEtiquette(roll.first, roll.second))
            ++voted;
    }

    return voted > 0;
}

bool AutoLootRollAction::isPossible()
{
    return bot->GetGroup() && !AI_VALUE(LootRollMap, "active rolls").empty() && AI_VALUE(uint8, "bag space") < 100;
}

bool RollWonLogAction::Execute(Event& event)
{
    // SMSG_LOOT_ROLL_WON layout (Group::SendLootRollWon): [looted guid][slot]
    // [item id][randomSuffix:0][randomPropertyId][winner guid][roll][type].
    // It reaches every roller, so only the winner acts. The core stores the item
    // in the winner's bags before this packet goes out, and when the bags cannot
    // hold it the slot stays on the corpse or chest reserved to the winner: that
    // case is recorded as pending won loot, made room for and re-looted.
    WorldPacket p(event.GetPacket());
    p.rpos(0);
    ObjectGuid lootGuid;
    uint32 slot;
    uint32 itemId;
    p >> lootGuid;
    p >> slot;
    p >> itemId;
    p.read_skip<uint32>(); // randomSuffix, unused
    uint32 randomPropertyId = 0;
    p >> randomPropertyId;
    ObjectGuid winner;
    p >> winner;

    if (winner != bot->GetGUID())
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (!proto)
        return false;

    ItemQualifier itemQualifier(itemId, (int32)randomPropertyId);
    // The roll resolved with this bot as winner. The core stores the item at once unless the
    // bags are full, and then keeps the slot on the corpse or chest for the winner until the
    // pending pass makes room and re-loots it. Log the two apart: a RollWon row means the item
    // reached the bags, the bags-full win stays RollWonPending until its pickup.
    LootItem const* wonItem = tbhost::loot::WonLootOnSource(bot, lootGuid, slot);
    sPlayerbotAIConfig.logEvent(ai, wonItem ? "RollWonPending" : "RollWon",
        proto->GetDefaultLocaleName(), std::to_string(itemId));

    if (wonItem)
    {
        PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
        bool found = false;
        for (PendingWonLootEntry& entry : pending)
        {
            if (entry.lootGuid == lootGuid && entry.slot == slot)
            {
                entry.itemId = itemId;
                entry.itemCount = wonItem->count ? wonItem->count : 1;
                entry.wonAt = time(nullptr);
                entry.queuedForLoot = false;
                found = true;
                break;
            }
        }
        if (!found)
        {
            PendingWonLootEntry entry;
            entry.lootGuid = lootGuid;
            entry.slot = slot;
            entry.itemId = itemId;
            entry.itemCount = wonItem->count ? wonItem->count : 1;
            entry.wonAt = time(nullptr);
            pending.push_back(entry);
        }
        SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
        ai::ServicePendingWonLoot(ai, false);
    }

    return true;
}

namespace
{
    bool IsProfessionToolForRelief(PlayerbotAI* ai, ItemTemplate const* proto)
    {
        if (!proto)
            return false;

        uint32 const itemId = proto->GetId();
        if (ItemUsageValue::IsCraftingTool(itemId))
            return true;

        if (proto->GetClass() == ITEM_CLASS_WEAPON && proto->GetSubClass() == ITEM_SUBCLASS_WEAPON_FISHING_POLE)
            return ai->HasSkill(SKILL_FISHING);

        if (TortoiseBots::HasAnyTool([itemId](uint32 id) { return id == itemId; }, TortoiseBots::kMiningPickIds) ||
            TortoiseBots::HasAnyTool([itemId](uint32 id) { return id == itemId; }, TortoiseBots::kSkinningKnifeIds))
            return true;

        switch (itemId)
        {
        case 2901:  // Mining Pick
        case 5956:  // Blacksmith Hammer
        case 6219:  // Arclight Spanner
        case 6218:  // Runed Copper Rod
        case 6339:  // Runed Silver Rod
        case 11130: // Runed Golden Rod
        case 11145: // Runed Truesilver Rod
        case 16207: // Runed Arcanite Rod
        case 7005:  // Skinning Knife
        case 4471:  // Flint and Tinder
        case 4470:  // Simple Wood
        case 6256:  // Fishing Pole
        case 5060:  // Thieves' Tools
        case 9149:  // Philosopher's Stone
            return true;
        default:
            return false;
        }
    }

    bool HasAnyItemEffectSpell(ItemTemplate const* proto)
    {
        for (ItemEffectEntry const* effect : proto->Effects)
            if (tbhost::GetItemEffectSpellId(effect) > 0)
                return true;
        return false;
    }

    bool IsUsedByBotProfessionsOrClass(PlayerbotAI* ai, Player* bot, ItemTemplate const* proto)
    {
        if (!ItemUsageValue::SpellsUsingItem(proto->GetId(), bot).empty())
            return true;
        if (bot->GetClass() == CLASS_WARLOCK && proto->GetId() == 6265)
            return true;
        if (proto->GetClass() == ITEM_CLASS_TRADE_GOODS ||
            proto->GetClass() == ITEM_CLASS_MISCELLANEOUS ||
            proto->GetClass() == ITEM_CLASS_REAGENT)
        {
            static uint32 const kProfessionSkills[] = {
                SKILL_TAILORING, SKILL_LEATHERWORKING, SKILL_ENGINEERING, SKILL_BLACKSMITHING,
                SKILL_ALCHEMY, SKILL_ENCHANTING, SKILL_FISHING, SKILL_FIRST_AID, SKILL_COOKING,
                SKILL_MINING, SKILL_SKINNING, SKILL_HERBALISM
            };
            for (uint32 skill : kProfessionSkills)
                if (ai->HasSkill((SkillType)skill) && ItemUsageValue::IsItemUsedBySkill(proto, skill))
                    return true;
        }
        return false;
    }

    WonLootReliefCandidate BuildReliefCandidate(PlayerbotAI* ai, Player* bot, Item* item, bool bagFitsWonItem)
    {
        WonLootReliefCandidate c;
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
        if (!proto)
            return c;

        AiObjectContext* context = ai->GetAiObjectContext();
        ItemQualifier qualifier(item);
        ItemUsage const usage = AI_VALUE2(ItemUsage, "item usage", qualifier.GetQualifier());
        ForceItemUsage const forceUsage = AI_VALUE2_EXISTS(ForceItemUsage, "force item usage", proto->GetId(), ForceItemUsage::FORCE_USAGE_NONE);

        c.bag = item->GetBagSlot();
        c.slot = item->GetSlot();
        c.itemId = proto->GetId();
        c.quality = proto->GetQuality();
        c.stackSellValue = proto->GetSellPrice() * item->GetCount();
        c.usage = static_cast<uint8>(usage);
        c.bagFitsWonItem = bagFitsWonItem;
        c.hasForceUsage = HAS_AI_VALUE2("force item usage", proto->GetId()) && forceUsage != ForceItemUsage::FORCE_USAGE_NONE;
        c.isGuildOrderStock = bot->GetGuildId() != 0 && GuildOrderConsumesItem(bot, proto->GetId());
        c.isQuestItem = proto->GetId() != kBoneChewToyItemId &&
            (proto->GetClass() == ITEM_CLASS_QUEST || proto->GetStartQuest() != 0 ||
             proto->GetBonding() == BIND_QUEST ||
             ItemUsageValue::IsNeededForQuest(bot, proto->GetId(), true) ||
             (ai->GetMaster() && sPlayerbotAIConfig.syncQuestWithPlayer &&
              ItemUsageValue::IsNeededForQuest(ai->GetMaster(), proto->GetId(), true)));
        c.isBag = proto->GetClass() == ITEM_CLASS_CONTAINER || proto->GetClass() == ITEM_CLASS_QUIVER;
        c.isAmmo = proto->GetClass() == ITEM_CLASS_PROJECTILE ||
            (proto->GetClass() == ITEM_CLASS_WEAPON && proto->GetSubClass() == ITEM_SUBCLASS_WEAPON_THROWN);
        c.isKey = proto->GetClass() == ITEM_CLASS_KEY || (proto->GetBagFamily() & BAG_FAMILY_MASK_KEYS) != 0;
        c.isHearthstone = proto->GetId() == 6948;
        c.isNoUserDestroy = proto->HasFlag(ITEM_FLAG_NO_USER_DESTROY);
        c.isSoulbound = item->IsSoulBound();
        c.isEquippable = proto->GetClass() == ITEM_CLASS_ARMOR ||
            proto->GetClass() == ITEM_CLASS_WEAPON ||
            proto->GetInventoryType() != INVTYPE_NON_EQUIP;
        bool const tradeOrTrashClass = proto->GetClass() == ITEM_CLASS_TRADE_GOODS ||
            (proto->GetClass() == ITEM_CLASS_MISCELLANEOUS &&
             !proto->HasFlag(ITEM_FLAG_HAS_LOOT) &&
             !HasAnyItemEffectSpell(proto));
        c.isNonTrashWhite = proto->GetQuality() >= ITEM_QUALITY_NORMAL &&
            (!tradeOrTrashClass || IsUsedByBotProfessionsOrClass(ai, bot, proto));
        c.isProfessionTool = IsProfessionToolForRelief(ai, proto);
        c.isReagentOrConsumableUsed =
            usage == ItemUsage::ITEM_USAGE_USE ||
            usage == ItemUsage::ITEM_USAGE_KEEP ||
            usage == ItemUsage::ITEM_USAGE_SKILL ||
            (proto->GetClass() == ITEM_CLASS_REAGENT && !ItemUsageValue::SpellsUsingItem(proto->GetId(), bot).empty());
        return c;
    }
}

namespace
{
    // Only a genuine "no room" may cost bag items: a unique or MaxCount refusal ("You can't carry any
    // more of those") would throw junk out and still fail, so it stops before touching a bag.
    bool StoreFailureIsNoRoom(InventoryResult result)
    {
        return result == EQUIP_ERR_INV_FULL;
    }

    void CollectWonLootReliefCandidates(PlayerbotAI* ai, Player* bot, uint32 itemId,
        std::vector<WonLootReliefCandidate>& candidates, uint32& partialFit, uint32 maxStack)
    {
        candidates.clear();
        partialFit = 0;

        auto visitItem = [&](Item* item, bool bagFits)
        {
            ItemTemplate const* itemProto = item ? item->GetTemplate() : nullptr;
            if (!itemProto)
                return;
            if (itemProto->GetId() == itemId)
            {
                if (maxStack > 1 && item->GetCount() < maxStack)
                    partialFit += (maxStack - item->GetCount());
                return;
            }
            if (itemProto->GetQuality() > ITEM_QUALITY_NORMAL || item->IsSoulBound())
                return;
            candidates.push_back(BuildReliefCandidate(ai, bot, item, bagFits));
        };

        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
            visitItem(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot), true);

        for (int bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
        {
            Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
            ItemTemplate const* bagProto = bag ? bag->GetTemplate() : nullptr;
            if (!bag || !bagProto)
                continue;
            // Only a generic bag's free slot helps: a specialty bag holds its
            // own kind, and those are reagents or ammo the picks keep anyway.
            bool const bagFits = bagProto->GetBagFamily() == 0;
            for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
                visitItem(bag->GetItemByPos(slot), bagFits);
        }
    }

    // Destroys grey or white junk until `itemId` fits, or nothing may go. An autonomous alt owns
    // nothing it may throw out (issue #872: it rolls Greed or Pass), so a won roll frees no room
    // for it either.
    bool MakeRoomForItem(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count, bool refuseAutonomousAlt)
    {
        if (!ai || !bot || !itemId)
            return false;

        uint32 const wantCount = count ? count : 1;
        // A fresh dest each time: CanStoreNewItem appends to it, and a filled
        // dest makes the next check fail even after a slot was freed.
        auto canStore = [&](InventoryResult& result)
        {
            ItemPosCountVec dest;
            result = bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, wantCount);
            return result == EQUIP_ERR_OK;
        };
        InventoryResult storeResult = EQUIP_ERR_OK;
        if (canStore(storeResult))
            return true;
        if (!StoreFailureIsNoRoom(storeResult))
            return false;
        bool const ownedAlt = TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID());
        if (refuseAutonomousAlt && ownedAlt)
            return false;

        ItemQualifier wantedQualifier(itemId, 0);

        // Grey or white junk only: green and better, quest items, tools, ammo,
        // reagents a spell uses, keys, the hearthstone and order stock stay.
        while (!canStore(storeResult))
        {
            // A MaxCount / item-limit refusal survives a free slot: the core reports it only
            // after the storable part fits (CanStoreItem subtracts it and returns
            // ITEM_MAX_COUNT last), so without this check the loop would destroy every
            // eligible grey and white item and still fail. Only a genuine no-room may cost
            // bag items.
            if (!StoreFailureIsNoRoom(storeResult))
                return false;
            std::vector<WonLootReliefCandidate> candidates;
            uint32 unusedPartialFit = 0;
            CollectWonLootReliefCandidates(ai, bot, itemId, candidates, unusedPartialFit, 1);

            int const pick = SelectWonLootReliefIndex(candidates.data(), candidates.size(), false);
            if (pick < 0)
                return false;

            WonLootReliefCandidate const& chosen = candidates[pick];
            Item* toDestroy = bot->GetItemByPos(chosen.bag, chosen.slot);
            if (!toDestroy)
                return false;

            ItemQualifier destroyedQualifier(toDestroy);
            bot->DestroyItem(chosen.bag, chosen.slot, true);
            AiObjectContext* context = ai->GetAiObjectContext();
            RESET_AI_VALUE(uint8, "bag space");

            std::string const note = "Destroyed " + ChatHelper::formatItem(destroyedQualifier) +
                " to make room for " + ChatHelper::formatItem(wantedQualifier);
            if (ownedAlt)
                TortoiseBots::AltBotService::Instance().TellOwner(uint32_t(bot->GetGUID().GetCounter()),
                    std::string(bot->GetName()) + ": " + note);
            else
                ai->TellPlayerNoFacing(ai->GetMaster() ? ai->GetMaster() : bot, note,
                    PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
        }

        return true;
    }
}

namespace
{
    // A slot the run's floor counts: the backpack, or a plain container (the core's ItemCanGoIntoBag rule). A quiver,
    // an ammo pouch and every profession bag accept their own kind only, whatever their family mask says.
    bool ItemInPlainBag(Player* bot, Item* item)
    {
        if (!item)
            return false;
        uint8 const bagSlot = item->GetBagSlot();
        if (bagSlot == INVENTORY_SLOT_BAG_0)
            return true;
        Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
        ItemTemplate const* proto = bag ? bag->GetTemplate() : nullptr;
        return proto && proto->GetClass() == ITEM_CLASS_CONTAINER && proto->GetSubClass() == ITEM_SUBCLASS_CONTAINER;
    }

    // The picks of one bag walk, already filtered by the run's rule (a disposable item it does not need, never a
    // protected id, one the core refuses a player's own destroy, one sitting in an open trade, or one whose bag
    // holds none of the run's ordinary loot).
    std::vector<WonLootReliefCandidate> RunBagCandidates(PlayerbotAI* ai, Player* bot, std::vector<uint32> const& protectedItems)
    {
        std::vector<WonLootReliefCandidate> candidates;
        uint32 unusedPartialFit = 0;
        CollectWonLootReliefCandidates(ai, bot, 0, candidates, unusedPartialFit, 1);
        TradeData* trade = bot->GetTradeData();
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
            [&](WonLootReliefCandidate const& candidate)
            {
                Item* item = bot->GetItemByPos(candidate.bag, candidate.slot);
                if (!item || !ItemInPlainBag(bot, item) || (trade && trade->HasItem(item->GetGUID())))
                    return true;
                return !IsRunBagReliefEligible(candidate, false, protectedItems.data(), protectedItems.size());
            }),
            candidates.end());
        return candidates;
    }

    // The bot's own account is one `.tb create` and `.tb gearup` may use: a pool account (TBPOOL<nnnn>) or one named in
    // TortoiseBots.Create.TestAccounts. The master does not matter (a run's commander is a connected client); a real
    // player's own alt sits on the player's account and keeps its gear.
    bool BotOnTestOrPoolAccount(Player* bot)
    {
        WorldSession* session = bot ? bot->GetSession() : nullptr;
        std::string accountName;
        if (!session || !AccountMgr::GetName(session->GetAccountId(), accountName))
            return false;
        return TortoiseBots::world::CreateAccountAllowed(accountName, sConfigMgr->GetStringDefault("TortoiseBots.Create.TestAccounts", ""));
    }

    // How many copies of `itemId` the bot may wear at once: two rings, two trinkets, two one-handers when it dual wields.
    uint32 WearableCopies(Player* bot, ItemTemplate const* proto)
    {
        switch (proto->GetInventoryType())
        {
        case INVTYPE_FINGER:
        case INVTYPE_TRINKET:
            return 2;
        case INVTYPE_WEAPON:
            return bot->CanDualWield() ? 2 : 1;
        default:
            return 1;
        }
    }

    // The second tier's candidate: the ordinary relief facts plus whether the bot can use the piece of gear and
    // whether it already wears every copy it could. The caller reads the bot's account once (onTestOrPoolAccount).
    WonLootReliefCandidate BuildRunGearCandidate(PlayerbotAI* ai, Player* bot, Item* item, bool onTestOrPoolAccount)
    {
        WonLootReliefCandidate c = BuildReliefCandidate(ai, bot, item, true);
        ItemTemplate const* proto = item->GetTemplate();
        if (!proto)
            return c;
        // A bind-on-pickup or quest-bound item is soulbound for this purpose even if the flag has not been set yet.
        c.isSoulbound = c.isSoulbound || proto->GetBonding() == BIND_ON_ACQUIRE || proto->GetBonding() == BIND_QUEST;
        c.isEquipped = item->IsEquipped();
        c.onTestOrPoolAccount = onTestOrPoolAccount;
        // The item's own required level (instance bonuses included), the one the core checks when it equips the piece.
        c.requiresHigherLevel = item->GetRequiredLevel() > int32(bot->GetLevel());
        // The equip refusal facts (permanent and recoverable), shared with the automatic vendor.
        EquipRefusalFacts const refusal = EquipRefusalOf(bot, item);
        c.cannotUse = refusal.permanent;
        c.recoverableBlock = refusal.recoverable;
        uint32 worn = 0;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item* equipped = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                if (equipped->GetEntry() == proto->GetId())
                    ++worn;
        c.duplicateOfWorn = worn > 0 && worn >= WearableCopies(bot, proto);
        return c;
    }

    // The spare green and blue gear of the bags, filtered by the run's rule like the junk picks. The caller reads the
    // bot's account once for the walk (a synchronous login-database read), never per item.
    std::vector<WonLootReliefCandidate> RunGearCandidates(PlayerbotAI* ai, Player* bot, std::vector<uint32> const& protectedItems,
        bool onTestOrPoolAccount)
    {
        std::vector<WonLootReliefCandidate> candidates;
        TradeData* trade = bot->GetTradeData();
        auto visit = [&](Item* item)
        {
            ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
            if (!proto || (proto->GetQuality() != ITEM_QUALITY_UNCOMMON && proto->GetQuality() != ITEM_QUALITY_RARE))
                return;
            if (!ItemInPlainBag(bot, item) || (trade && trade->HasItem(item->GetGUID())))
                return;
            WonLootReliefCandidate const candidate = BuildRunGearCandidate(ai, bot, item, onTestOrPoolAccount);
            if (IsRunGearReliefEligible(candidate, false, protectedItems.data(), protectedItems.size()))
                candidates.push_back(candidate);
        };
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
            visit(bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        for (int bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
        {
            Bag* bag = (Bag*)bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
            if (!bag || !bag->GetTemplate())
                continue;
            for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
                visit(bag->GetItemByPos(slot));
        }
        return candidates;
    }

    bool RunBagItemEligible(PlayerbotAI* ai, Player* bot, Item* item, std::vector<uint32> const& protectedItems, bool gear,
        bool onTestOrPoolAccount)
    {
        if (!item || !item->GetTemplate() || !ItemInPlainBag(bot, item))
            return false;
        TradeData* trade = bot->GetTradeData();
        if (trade && trade->HasItem(item->GetGUID()))
            return false;
        if (gear)
        {
            WonLootReliefCandidate const candidate = BuildRunGearCandidate(ai, bot, item, onTestOrPoolAccount);
            return IsRunGearReliefEligible(candidate, false, protectedItems.data(), protectedItems.size());
        }
        WonLootReliefCandidate const candidate = BuildReliefCandidate(ai, bot, item, true);
        return IsRunBagReliefEligible(candidate, false, protectedItems.data(), protectedItems.size());
    }
}

// The template overload is asked without its level check (the level is a tier of its own). The core's class, race and
// faction refusal is for good; a skill rank, a spell, a reputation or a holiday can still be lifted, and EQUIP_ERR_NONE
// (a recipe already learned) blocks nothing. The skill decides the armour and weapon proficiency the overload skips: a
// proficiency the class never learns (a mage's mail) is for good, one it learns later (a hunter's mail at 40) is not.
ai::EquipRefusalFacts ai::EquipRefusalOf(Player* bot, Item* item)
{
    ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
    if (!bot || !proto)
        return {};
    InventoryResult const refusal = bot->CanUseItem(proto, true);
    uint32 const itemSkill = item->GetSkill();
    uint32 const botSkillValue = itemSkill ? uint32(bot->GetSkillValue(itemSkill)) : 0u;
    bool const skillNeverLearned = itemSkill != 0 && !sDB2Manager.GetSkillRaceClassInfo(itemSkill, bot->GetRace(), bot->GetClass());
    return ClassifyEquipRefusal(refusal == EQUIP_ERR_OK, refusal == EQUIP_ERR_NONE, refusal == EQUIP_ERR_CANT_EQUIP_EVER,
        itemSkill, botSkillValue, skillNeverLearned);
}

uint32 ai::FreePlainBagSlots(Player* bot)
{
    if (!bot)
        return 0;
    uint32 freeSlots = 0;
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(bot); ++slot)
        if (!bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            ++freeSlots;
    for (uint8 bagSlot = INVENTORY_SLOT_BAG_START; bagSlot < INVENTORY_SLOT_BAG_END; ++bagSlot)
    {
        Bag* bag = bot->GetBagByPos(bagSlot);
        ItemTemplate const* proto = bag ? bag->GetTemplate() : nullptr;
        if (!proto || proto->GetClass() != ITEM_CLASS_CONTAINER || proto->GetSubClass() != ITEM_SUBCLASS_CONTAINER)
            continue;
        for (uint32 slot = 0; slot < bag->GetBagSize(); ++slot)
            if (!bag->GetItemByPos(slot))
                ++freeSlots;
    }
    return freeSlots;
}

std::vector<ai::RunBagPick> ai::SelectRunBagRoom(PlayerbotAI* ai, Player* bot, uint32 slotsNeeded, std::vector<uint32> const& protectedItems)
{
    std::vector<RunBagPick> picks;
    if (!ai || !bot || !slotsNeeded || TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return picks;

    std::vector<WonLootReliefCandidate> candidates = RunBagCandidates(ai, bot, protectedItems);
    while (picks.size() < slotsNeeded)
    {
        int const pick = SelectWonLootReliefIndex(candidates.data(), candidates.size(), false);
        if (pick < 0)
            break;
        WonLootReliefCandidate const& chosen = candidates[pick];
        if (Item* item = bot->GetItemByPos(chosen.bag, chosen.slot))
            picks.push_back({ item->GetGUID(), chosen.itemId });
        candidates.erase(candidates.begin() + pick);
    }
    // The junk cannot reach the floor: spare green/blue gear the bot cannot use or already wears goes too, the
    // unusable before the duplicates, cheapest vendor value first.
    if (picks.size() < slotsNeeded)
    {
        // The account is read once for this walk over the bags; the gear picks keep the answer for the cleanup pass.
        bool const onTestOrPoolAccount = BotOnTestOrPoolAccount(bot);
        std::vector<WonLootReliefCandidate> gear = RunGearCandidates(ai, bot, protectedItems, onTestOrPoolAccount);
        while (picks.size() < slotsNeeded)
        {
            int const pick = SelectRunGearReliefIndex(gear.data(), gear.size(), false, protectedItems.data(), protectedItems.size());
            if (pick < 0)
                break;
            WonLootReliefCandidate const& chosen = gear[pick];
            if (Item* item = bot->GetItemByPos(chosen.bag, chosen.slot))
                picks.push_back({ item->GetGUID(), chosen.itemId, uint8(RunGearReliefReasonFor(chosen)), onTestOrPoolAccount });
            gear.erase(gear.begin() + pick);
        }
    }
    return picks;
}

uint32 ai::DestroyRunBagPicks(PlayerbotAI* ai, Player* bot, std::vector<RunBagPick> const& picks, uint32 slotsToFree, std::vector<uint32> const& protectedItems,
    std::vector<RunBagDestroyed>* destroyedOut)
{
    if (!ai || !bot || TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID()))
        return 0;

    AiObjectContext* context = ai->GetAiObjectContext();
    uint32 destroyed = 0;
    for (RunBagPick const& pick : picks)
    {
        // One pick is one general-purpose slot, so the stacks destroy-count the floor's shortfall.
        if (destroyed >= slotsToFree)
            break;
        Item* item = bot->GetItemByGuid(pick.guid);
        if (!item || item->GetEntry() != pick.itemId ||
            !RunBagItemEligible(ai, bot, item, protectedItems, pick.gearReason != 0, pick.onTestOrPoolAccount))
            continue;
        if (destroyedOut)
        {
            ItemTemplate const* proto = item->GetTemplate();
            RunBagDestroyed record;
            record.name = proto->GetName(LOCALE_enUS);
            record.quality = proto->GetQuality();
            record.reason = pick.gearReason ? RunGearReliefReasonText(RunGearReliefReason(pick.gearReason))
                                            : (proto->GetQuality() == ITEM_QUALITY_POOR ? "grey vendor junk" : "white vendor trash");
            destroyedOut->push_back(std::move(record));
        }
        bot->DestroyItem(item->GetBagSlot(), item->GetSlot(), true);
        RESET_AI_VALUE(uint8, "bag space");
        ++destroyed;
    }
    if (!destroyed)
        return 0;

    std::string const note = std::string(bot->GetName()) + ": destroyed " + std::to_string(destroyed) +
        (destroyed == 1 ? " junk or spare item" : " junk or spare items") + " to make room for the dungeon run";
    ai->TellPlayerNoFacing(ai->GetMaster() ? ai->GetMaster() : bot, note,
        PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
    sLog.outDetail("[BOT BAGS] %s", note.c_str());
    return destroyed;
}

bool ai::MakeRoomForGuildOrderLoot(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count)
{
    return MakeRoomForItem(ai, bot, itemId, count, false);
}

bool ai::MakeRoomForWonLoot(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count)
{
    return MakeRoomForItem(ai, bot, itemId, count, true);
}

bool ai::CanMakeRoomForWonLoot(PlayerbotAI* ai, Player* bot, uint32 itemId, uint32 count)
{
    if (!ai || !bot || !itemId)
        return false;

    uint32 const wantCount = count ? count : 1;
    ItemPosCountVec dest;
    InventoryResult const first = bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, wantCount);
    if (first == EQUIP_ERR_OK)
        return true;
    if (!StoreFailureIsNoRoom(first))
        return false;

    ItemTemplate const* wantedProto = sObjectMgr->GetItemTemplate(itemId);
    if (!wantedProto)
        return false;

    bool const isAutonomousAlt = TortoiseBots::AltBotService::Instance().IsAutonomous(bot->GetGUID());
    uint32 const maxStack = std::max<uint32>(1, tbhost::GetItemStackable(wantedProto));
    std::vector<WonLootReliefCandidate> candidates;
    uint32 partialFit = 0;
    CollectWonLootReliefCandidates(ai, bot, itemId, candidates, partialFit, maxStack);

    uint32 const needRemainder = wantCount > partialFit ? (wantCount - partialFit) : 0;
    std::size_t const slotsNeeded = std::max<std::size_t>(1, (needRemainder + maxStack - 1) / maxStack);
    return ai::HasWonLootReliefCapacity(candidates.data(), candidates.size(), slotsNeeded, isAutonomousAlt);
}

bool ai::ServicePendingWonLoot(PlayerbotAI* ai, bool explicitPlayerOrder)
{
    if (!ai)
        return false;

    Player* bot = ai->GetBot();
    if (!bot)
        return false;

    AiObjectContext* context = ai->GetAiObjectContext();
    PendingWonLootList pending = AI_VALUE(PendingWonLootList, "pending won loot");
    if (pending.empty())
        return false;

    time_t const now = time(nullptr);
    bool queuedAny = false;

    for (auto itr = pending.begin(); itr != pending.end();)
    {
        if (ai::WonLootPendingExpired(itr->wonAt, now))
        {
            itr = pending.erase(itr);
            continue;
        }

        // The loot itself is the ground truth: only this bot may take a resolved roll's slot, and
        // the corpse need not be open (or ever have been). A taken or despawned slot ends the entry.
        LootItem const* wonItem = tbhost::loot::WonLootOnSource(bot, itr->lootGuid, itr->slot);
        if (!wonItem || wonItem->itemid != itr->itemId)
        {
            itr = pending.erase(itr);
            continue;
        }
        itr->itemCount = wonItem->count ? wonItem->count : 1;

        if (!ai::CanMakeRoomForWonLoot(ai, bot, itr->itemId, itr->itemCount))
        {
            if (!itr->announcedFullBags)
            {
                ItemQualifier wonQualifier(itr->itemId, 0);
                Player* recipient = ai->GetMaster() ? ai->GetMaster() : bot;
                ai->TellPlayerNoFacing(recipient,
                    "I won " + ChatHelper::formatItem(wonQualifier) + " but my bags can not hold it - make room and tell me to loot",
                    PlayerbotSecurityLevel::PLAYERBOT_SECURITY_ALLOW_ALL, false, false);
                itr->announcedFullBags = true;
            }
            ++itr;
            continue;
        }

        LootObjectStack* lootStack = AI_VALUE(LootObjectStack*, "available loot");
        if (!lootStack)
        {
            ++itr;
            continue;
        }

        // Queue and approach without destroying inventory first: bag space is freed only after the
        // core opens the window and StoreLootAction revalidates this exact slot.
        bool const hireMayLoot = TortoiseBots::HireMayLoot(
            TortoiseBots::HireLifecycle::Instance().IsHired(bot->GetGUID()),
            sPlayerbotAIConfig.hireLoot);
        if (hireMayLoot && (!itr->queuedForLoot || explicitPlayerOrder))
            lootStack->NotePlayerOrder(itr->lootGuid);

        bool const added = lootStack->Add(itr->lootGuid, true);
        if (!added && !lootStack->Contains(itr->lootGuid))
        {
            ++itr;
            continue;
        }
        itr->queuedForLoot = true;

        RESET_AI_VALUE(uint8, "bag space");
        RESET_AI_VALUE2(uint32, "stack space for item", std::to_string(itr->itemId));
        RESET_AI_VALUE2(bool, "should loot object", GuidQualifierCompat(itr->lootGuid));
        RESET_AI_VALUE(bool, "has available loot");
        RESET_AI_VALUE(bool, "can loot");
        queuedAny = true;
        ++itr;
    }

    SET_AI_VALUE(PendingWonLootList, "pending won loot", pending);
    return queuedAny;
}
