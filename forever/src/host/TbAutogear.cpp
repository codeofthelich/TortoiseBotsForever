#include "host/TbCoreGlue.h"
#include "host/TbBackpackSlots.h"
#include "host/TbAutogear.h"
#include "host/TbAutogearPure.h"
#include "host/player/TbPlayerAuthPure.h"
#include "host/player/TbPlayerCmd.h"

#if defined(TORTOISEBOTS_SLICE1) && TORTOISEBOTS_SLICE1

#include "TbBotMgr.h"
#include "host/TbEngineBrain.h"
#include "host/gear/TbGearGen.h"
#include "host/gear/TbGearMode.h"
#include "host/gear/TbGearPoolPure.h"
#include "host/gear/TbGearSourceTier.h"
#include "host/gear/TbGearVarietyPure.h"
#include "host/hire/TbHire.h"
#include "host/run/TbRunHooks.h"
#include "runtime/HireLifecycle.h"
#include "runtime/ReplacedGear.h"

#include "Bag.h"
#include "CharacterCache.h"
#include "Chat.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "RBAC.h"
#include "ScriptMgr.h"
#include "WorldSession.h"

namespace
{
inline void LogPlayerAutogear(std::string const& line)
{
    TC_LOG_INFO("server.worldserver", "{}", line);
}
} // namespace

#include "ItemTemplate.h"
#include "ObjectMgr.h"
#include "World.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/RandomItemMgr.h"
#include "playerbot/policy/item/GearSetPolicy.h"
#include "runtime/GearItemLevelCapPolicy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace TortoiseBots
{
namespace autogear
{
namespace
{

struct AutogearUpgrade
{
    uint8 slot = 0;
    uint32 oldItemId = 0;
    uint32 newItemId = 0;
    bool mailed = false;
};

void Say(Player* player, std::string const& text)
{
    if (player::CaptureReply(text))
        return;
    if (!player || !player->GetSession())
        return;
    ChatHandler handler(player->GetSession());
    handler.SendSysMessage(text);
}

bool HasAmmoInBagsFor(Player* target, uint32 weaponSubClass, bool& outHasArrows, bool& outHasBullets)
{
    outHasArrows = false;
    outHasBullets = false;
    if (!target)
        return false;

    auto checkItem = [&](Item* item)
    {
        if (!item)
            return;
        ItemTemplate const* tpl = item->GetTemplate();
        if (!tpl || tpl->GetClass() != ITEM_CLASS_PROJECTILE)
            return;
        if (tpl->GetSubClass() == ITEM_SUBCLASS_ARROW)
            outHasArrows = true;
        else if (tpl->GetSubClass() == ITEM_SUBCLASS_BULLET)
            outHasBullets = true;
    };

    for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
    {
        Bag* bagItem = target->GetBagByPos(bag);
        if (!bagItem)
            continue;
        for (uint32 slot = 0; slot < bagItem->GetBagSize(); ++slot)
            checkItem(bagItem->GetItemByPos(slot));
    }
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < TortoiseBots::BackpackSlotEnd(target); ++slot)
        checkItem(target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));

    if (weaponSubClass == ITEM_SUBCLASS_WEAPON_GUN)
        return outHasBullets;
    if (weaponSubClass == ITEM_SUBCLASS_WEAPON_BOW || weaponSubClass == ITEM_SUBCLASS_WEAPON_CROSSBOW)
        return outHasArrows;
    return true;
}

RangedAmmoKind RangedKindOf(uint32 itemClass, uint32 subClass)
{
    if (itemClass != ITEM_CLASS_WEAPON)
        return RangedAmmoKind::NoAmmo;
    if (subClass == ITEM_SUBCLASS_WEAPON_BOW || subClass == ITEM_SUBCLASS_WEAPON_CROSSBOW)
        return RangedAmmoKind::Arrow;
    if (subClass == ITEM_SUBCLASS_WEAPON_GUN)
        return RangedAmmoKind::Bullet;
    return RangedAmmoKind::NoAmmo;
}

bool EquipUpgradeInSlot(Player* target, uint8 slot, uint32 itemId, AutogearUpgrade& outUpgrade)
{
    Item* existing = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    if (existing && existing->GetEntry() == itemId)
        return false;

    uint16 dest = 0;
    if (!existing)
    {
        if (target->CanEquipNewItem(slot, dest, itemId, false) != EQUIP_ERR_OK)
            return false;
        Item* worn = target->EquipNewItem(dest, itemId, ItemContext::NONE, true);
        Item* check = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (!worn || !check || check->GetEntry() != itemId)
            return false;
        gear::ApplyBotGearEnchant(target, check, slot);
        outUpgrade = { slot, 0, itemId, false };
        return true;
    }

    // A main-hand two-hander displaces the off hand; the core asks for bag space for it before it will pass the swap,
    // so the piece is released first (bags, then mailbox) and the check retried. Any other refusal costs nothing.
    ItemTemplate const* candidate = sObjectMgr->GetItemTemplate(itemId);
    bool const mainHandTwoHander = candidate && candidate->GetInventoryType() == INVTYPE_2HWEAPON &&
        slot == EQUIPMENT_SLOT_MAINHAND;
    InventoryResult res = target->CanEquipNewItem(slot, dest, itemId, true);
    if (res == EQUIP_ERR_CANT_SWAP && mainHandTwoHander)
    {
        if (Item* off = target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND))
            TortoiseBots::ReleaseReplacedItem(target, off);
        res = target->CanEquipNewItem(slot, dest, itemId, true);
    }
    if (res != EQUIP_ERR_OK)
        return false;

    uint32 const oldId = existing->GetEntry();
    bool const mailed =
        TortoiseBots::ReleaseReplacedItem(target, existing) == TortoiseBots::ReplacedGearOutcome::Mailed;

    Item* worn = target->EquipNewItem(dest, itemId, ItemContext::NONE, true);
    Item* check = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    if (!worn || !check || check->GetEntry() != itemId)
        return false;

    gear::ApplyBotGearEnchant(target, check, slot);
    outUpgrade = { slot, oldId, itemId, mailed };
    return true;
}

uint32 ScoreEquippedSlot(Player* target, uint8 playerClass, uint32 specId, uint8 slot)
{
    Item* existing = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
    if (!existing)
        return 0;
    ItemTemplate const* tpl = existing->GetTemplate();
    if (!tpl)
        return 0;
    ItemSpecType itSpec;
    return sRandomItemMgr.CalculateStatWeight(playerClass, static_cast<uint8>(specId), tpl, itSpec);
}

void RunAutogearPass(Player* target,
                     uint32 specId,
                     std::string const& canonicalSpec,
                     uint32 maxQuality,
                     uint32 ilvlCap,
                     bool ammoAwareRanged,
                     std::vector<AutogearUpgrade>& outUpgrades,
                     gear::VarietyContext const& variety = {},
                     uint32 slotMask = gear::kGearAllSlots)
{
    outUpgrades.clear();
    gear::InitGearIndex();

    uint8 const playerClass = target->GetClass();
    uint32 const level = std::clamp<uint32>(target->GetLevel(), 1, 60);
    bool const canDualWield = target->CanDualWield();

    bool hasArrows = false;
    bool hasBullets = false;
    if (ammoAwareRanged)
        HasAmmoInBagsFor(target, 0, hasArrows, hasBullets);

    bool mainHandIsTwoHanded = false;
    std::vector<uint32> alreadyPicked;
    gear::VarietyBudget varietyBudget;

    for (uint8 slot : ai::GearSetSlotOrder())
    {
        // A slot the tier kit owns is the kit's: a pool pass there would file the kit piece in the bags and equip a
        // duplicate, so the caller masks it out.
        if ((slotMask & (1u << slot)) == 0)
            continue;
        if (slot == EQUIPMENT_SLOT_OFFHAND && mainHandIsTwoHanded)
        {
            if (Item* oldOh = target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND))
            {
                uint32 const oldId = oldOh->GetEntry();
                bool const mailed =
                    TortoiseBots::ReleaseReplacedItem(target, oldOh) == TortoiseBots::ReplacedGearOutcome::Mailed;
                outUpgrades.push_back({ slot, oldId, 0, mailed });
            }
            continue;
        }

        Item* existing = target->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        ItemTemplate const* curTpl = existing ? existing->GetTemplate() : nullptr;
        uint32 const currentScore = ScoreEquippedSlot(target, playerClass, specId, slot);
        RangedAmmoKind const currentRanged = curTpl ? RangedKindOf(curTpl->GetClass(), curTpl->GetSubClass()) : RangedAmmoKind::Empty;

        std::vector<ai::GearItemCandidate> candidates;
        for (ai::GearItemCandidate const& c : gear::SlotCandidates(slot))
        {
            if (!CandidateFitsAutogearCaps(c.quality, c.itemLevel, maxQuality, ilvlCap))
                continue;
            if (!ai::CandidateFitsSlotPolicy(c, playerClass, canonicalSpec, level, slot, static_cast<uint8>(maxQuality), canDualWield, mainHandIsTwoHanded))
                continue;
            if (!gear::SourceGateAllowsAtLevel(c.itemId, level))
                continue;
            if (std::find(alreadyPicked.begin(), alreadyPicked.end(), c.itemId) != alreadyPicked.end())
                continue;
            if (c.unique && target->HasItemCount(c.itemId, 1, true))
                continue;
            candidates.push_back(c);
        }

        for (ai::GearItemCandidate& c : candidates)
        {
            if (ItemTemplate const* tpl = sObjectMgr->GetItemTemplate(c.itemId))
            {
                ItemSpecType itSpec;
                c.score = sRandomItemMgr.CalculateStatWeight(playerClass, static_cast<uint8>(specId), tpl, itSpec);
            }
        }
        ai::SortCandidatesForSlot(candidates);

        // Varied companion gear (issue #26): take a hashed pick from the pieces as good as the best one, then let the
        // automatic (or regear) swap rule decide once. A "no" ends the slot: walking on to a better candidate would
        // undo the variety.
        std::vector<gear::VarietyItem> varietyItems;
        uint32 varietyBestScore = 0;
        if (variety.on && !candidates.empty())
        {
            varietyItems.reserve(candidates.size());
            for (ai::GearItemCandidate const& c : candidates)
            {
                ItemTemplate const* tpl = sObjectMgr->GetItemTemplate(c.itemId);
                varietyItems.push_back({ c.itemId, c.score, c.itemLevel, c.quality, tpl && tpl->GetItemSet() != 0 });
            }
            varietyBestScore = varietyItems[0].score;
            std::vector<size_t> const set = gear::VarietyCandidateSet(varietyItems, gear::kVarietyIlvlBand,
                gear::kVarietyScorePercent, false);
            size_t const pick = gear::ChooseVaried(varietyItems, set, target->GetGUID().GetCounter(), slot,
                variety.salt, varietyBudget);
            if (pick > 0)
                std::rotate(candidates.begin(), candidates.begin() + std::ptrdiff_t(pick),
                    candidates.begin() + std::ptrdiff_t(pick + 1));
        }

        bool const isRanged = (slot == EQUIPMENT_SLOT_RANGED);
        bool const slotOccupied = existing != nullptr;
        uint32 const wornEntry = existing ? existing->GetEntry() : 0;
        for (ai::GearItemCandidate const& cand : candidates)
        {
            RangedAmmoKind const candRanged = RangedKindOf(cand.itemClass, cand.subClass);
            if (variety.on)
            {
                // A bow or gun the bags cannot feed is skipped; it never ends the slot's search.
                if (ammoAwareRanged && isRanged &&
                    !OwnedBotAcceptRangedPick(currentRanged, currentScore, candRanged, cand.score, hasArrows, hasBullets))
                    continue;
                bool const want = variety.regear
                    ? gear::RegearReplaces(slotOccupied, wornEntry, currentScore, varietyBestScore, cand.itemId)
                    : gear::AutoPassSwap(slotOccupied, currentScore, cand.score);
                if (!want)
                    break;
            }
            else if (ammoAwareRanged)
            {
                if (!ShouldEquipAutogearUpgrade(existing != nullptr, currentScore, cand.score, isRanged, currentRanged, candRanged, hasArrows, hasBullets))
                    continue;
            }
            else
            {
                if (!ShouldEquipAutogearUpgrade(existing != nullptr, currentScore, cand.score, false, RangedAmmoKind::Empty, RangedAmmoKind::Empty, false, false))
                    continue;
            }

            AutogearUpgrade upgrade;
            if (EquipUpgradeInSlot(target, slot, cand.itemId, upgrade))
            {
                outUpgrades.push_back(upgrade);
                alreadyPicked.push_back(cand.itemId);
                if (slot == EQUIPMENT_SLOT_MAINHAND && cand.inventoryType == INVTYPE_2HWEAPON)
                    mainHandIsTwoHanded = true;
                if (variety.on && !varietyItems.empty())
                {
                    gear::VarietyItem picked = varietyItems[0];
                    for (gear::VarietyItem const& vi : varietyItems)
                        if (vi.itemId == cand.itemId)
                        {
                            picked = vi;
                            break;
                        }
                    gear::VarietyCommit(varietyBudget, varietyItems[0], picked);
                }
                break;
            }
        }
    }

    if (!outUpgrades.empty())
        target->SaveToDB();
}

// After a capped pass, a still-worn weapon or armour above the cap leaves under the replaced-gear rule (the bags, then
// the bot's own mailbox); a full bag no longer pins it on. The pin then stops it being re-equipped on the next pass.
uint32 MoveAboveCapWorn(Player* bot, uint32 cap)
{
    if (!bot || !cap)
        return 0;
    uint32 moved = 0;
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        // Cosmetics are not gear: a cap never takes a shirt or tabard off the bot.
        if (slot == EQUIPMENT_SLOT_BODY || slot == EQUIPMENT_SLOT_TABARD)
            continue;
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        ItemTemplate const* proto = item ? item->GetTemplate() : nullptr;
        if (!proto)
            continue;
        if (proto->GetClass() != ITEM_CLASS_WEAPON && proto->GetClass() != ITEM_CLASS_ARMOR)
            continue;
        if (proto->GetBaseItemLevel() <= cap)
            continue;
        TortoiseBots::ReleaseReplacedItem(bot, item);
        ++moved;
    }
    return moved;
}

void WarnMissingRangedAmmo(Player* caller, Player* target, bool ownedBot)
{
    Item const* ranged = target->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    ItemTemplate const* rangedTpl = ranged ? ranged->GetTemplate() : nullptr;
    if (!rangedTpl || rangedTpl->GetClass() != ITEM_CLASS_WEAPON)
        return;

    bool hasArrows = false;
    bool hasBullets = false;
    if (HasAmmoInBagsFor(target, rangedTpl->GetSubClass(), hasArrows, hasBullets))
        return;

    bool const gun = (rangedTpl->GetSubClass() == ITEM_SUBCLASS_WEAPON_GUN);
    std::string const ammoWord = gun ? "bullets" : "arrows";
    if (ownedBot)
    {
        Say(caller, "Warning: " + target->GetName() + " has " + rangedTpl->GetName(sWorld->GetDefaultDbcLocale()) + " equipped but no " + ammoWord +
                        " in the bags - auto shot will not fire until " + target->GetName() +
                        " gets some (owned-bot maintenance or hand them over).");
    }
    else
    {
        Say(caller, "Warning: " + target->GetName() + " has " + rangedTpl->GetName(sWorld->GetDefaultDbcLocale()) + " equipped but no " + ammoWord +
                        " in the bags - auto shot will not fire until they get some.");
    }
}

bool HandlePlayerAutogear(Player* caller, std::string_view rest)
{
    if (!caller)
        return false;

    std::vector<std::string> const tokens = SplitWords(rest);
    if (tokens.empty())
    {
        Say(caller, "Usage: .autogear [player name] <spec> [ilvl]");
        return true;
    }

    std::string nameToken;
    std::string specToken;
    uint32 requestedIlvl = 0;
    if (!ParsePlayerAutogearArgs(tokens, nameToken, specToken, requestedIlvl))
    {
        Say(caller, "Usage: .autogear [player name] <spec> [ilvl]");
        return true;
    }

    Player* target = nullptr;
    if (!nameToken.empty())
    {
        std::string normalized = nameToken;
        if (normalizePlayerName(normalized))
        {
            if (ObjectGuid guid = sCharacterCache->GetCharacterGuidByName(normalized); !guid.IsEmpty())
                target = ObjectAccessor::FindConnectedPlayer(guid);
        }
        if (!target || !target->IsInWorld())
        {
            Say(caller, "Player '" + nameToken + "' is not online.");
            return true;
        }
    }
    else
    {
        Unit* selected = caller->GetSelectedUnit();
        target = selected ? selected->ToPlayer() : nullptr;
        if (!target)
            target = caller;
    }

    if (BotMgr::Instance().IsBot(target->GetGUID()))
    {
        Say(caller, "'" + target->GetName() + "' is a bot - owned bots are geared with .bot autogear.");
        return true;
    }

    bool const shapeshifted = (target->GetClass() == CLASS_DRUID && target->GetShapeshiftForm() != FORM_NONE);
    switch (DecidePlayerAutogearTargetState(target->IsAlive(), target->IsInCombat(), shapeshifted))
    {
        case PlayerAutogearTargetState::Dead:
            Say(caller, "'" + target->GetName() + "' must be alive.");
            return true;
        case PlayerAutogearTargetState::InCombat:
            Say(caller, "'" + target->GetName() + "' must be out of combat.");
            return true;
        case PlayerAutogearTargetState::Shapeshifted:
            Say(caller, "'" + target->GetName() + "' must leave the shapeshift form first.");
            return true;
        case PlayerAutogearTargetState::Ready:
            break;
    }

    bool const callerIsGm = caller->GetSession() && caller->GetSession()->HasPermission(rbac::RBAC_PERM_COMMAND_GM);
    switch (DecidePlayerAutogearPermission(callerIsGm, sPlayerbotAIConfig.playerAutogearForAll, target == caller, false))
    {
        case PlayerAutogearPermission::Allowed:
            break;
        case PlayerAutogearPermission::GmOnly:
            Say(caller, "Autogear is GM-only (AiPlayerbot.PlayerAutogearForAll = 1 lets every player gear themselves).");
            return true;
        case PlayerAutogearPermission::NotSelf:
            Say(caller, "You may only gear yourself with .autogear.");
            return true;
        case PlayerAutogearPermission::ChallengeGmOnly:
            Say(caller, "'" + target->GetName() + "' is on a challenge mode - only a GM may gear that character.");
            return true;
    }

    uint8 const classId = target->GetClass();
    std::string const scale = MatchAutogearSpec(classId, specToken);
    bool const shamanTankBlocked = (classId == CLASS_SHAMAN && scale == "shamantank" && !sPlayerbotAIConfig.shamanTankEnabled);
    uint32 const specId = (scale.empty() || shamanTankBlocked) ? 0 : sRandomItemMgr.GetSpecIdFor(classId, scale);
    if (!specId)
    {
        std::string const valid = ListAutogearSpecs(classId);
        Say(caller, "Unknown spec '" + specToken + "'" + (target == caller ? "" : " for that class") +
                        ". Valid specs: " + (valid.empty() ? "none for this class" : valid));
        return true;
    }

    uint32 const defaultCeiling = GearItemLevelCap(target->GetLevel(),
        sPlayerbotAIConfig.randomGearMaxItemLevelAboveLevel, sPlayerbotAIConfig.randomGearMaxLevel);
    PlayerAutogearIlvl const ilvl = ResolvePlayerAutogearIlvl(target->GetLevel(), kAutogearMaxLevel, requestedIlvl, defaultCeiling);
    if (ilvl.clamped)
    {
        Say(caller, "Item level " + std::to_string(requestedIlvl) + " is above the ceiling for level " +
                        std::to_string(target->GetLevel()) + "; using " + std::to_string(defaultCeiling) + ".");
    }

    bool const raisedCeiling = (ilvl.effective > defaultCeiling);
    uint32 const maxQuality = AutogearMaxQuality(target->GetLevel(), kAutogearMaxLevel, raisedCeiling);

    std::vector<AutogearUpgrade> upgrades;
    RunAutogearPass(target, specId, ai::CanonicalSpecName(classId, scale), maxQuality, ilvl.effective, false, upgrades);

    WarnMissingRangedAmmo(caller, target, false);

    PlayerAutogearRunCounts counts;
    for (AutogearUpgrade const& u : upgrades)
        CountPlayerAutogearRecord(counts, u.oldItemId, u.newItemId, u.mailed);

    if (upgrades.empty())
    {
        Say(caller, "No upgrades for " + target->GetName() + " (" + specToken + ") at item level " +
                        std::to_string(ilvl.effective) + " - nothing changed.");
    }
    else
    {
        Say(caller, "Geared " + target->GetName() + " as '" + specToken + "': " +
                        std::to_string(counts.slotsEquipped) + " slot(s) equipped, " +
                        std::to_string(counts.replaced - counts.mailed) + " replaced item(s) to the bags, " +
                        std::to_string(counts.mailed) + " mailed.");
    }

    std::ostringstream logLine;
    logLine << "PlayerAutogear: caller=" << caller->GetName() << " target=" << target->GetName()
            << " spec=" << scale << " ilvl=" << ilvl.effective;
    for (AutogearUpgrade const& u : upgrades)
        logLine << " [" << uint32(u.slot) << "] " << u.oldItemId << "->" << u.newItemId
                << (u.mailed ? " (mailed)" : "");
    LogPlayerAutogear(logLine.str());
    return true;
}

class tortoisebots_autogear_cmd : public PlayerScript
{
public:
    tortoisebots_autogear_cmd() : PlayerScript("tortoisebots_autogear_cmd") { }

    bool OnCommand(Player* player, std::string_view command) override
    {
        std::string_view rest;
        if (!ClaimsAutogearCommand(command, rest))
            return false;
        if (!BotMgr::Instance().Enabled() || !engine::Built())
            return false;
        return HandlePlayerAutogear(player, rest);
    }
};

} // namespace

bool HandleBotAutogear(Player* caller, bool callerGm, player::OwnerScope const& scope, std::string_view tail)
{
    if (!caller)
        return false;

    std::string botToken;
    OwnedBotAutogearRequest parsed;
    ParseBotAutogearTail(tail, sPlayerbotAIConfig.ownedBotAutogearQualityCap, sPlayerbotAIConfig.ownedBotAutogearIlvlCap, botToken, parsed);

    if (botToken.empty())
    {
        Say(caller, "Usage: .bot autogear <online bot name> [quality|ilvl] (same account only)");
        return true;
    }

    std::string normalized = botToken;
    if (!normalizePlayerName(normalized))
    {
        Say(caller, "Usage: .bot autogear <online bot name> [quality|ilvl] (same account only)");
        return true;
    }

    CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByName(normalized);
    Player* bot = entry ? ObjectAccessor::FindConnectedPlayer(entry->Guid) : nullptr;
    if (!bot || !bot->IsInWorld() || !BotMgr::Instance().IsBot(bot->GetGUID()))
    {
        Say(caller, "Usage: .bot autogear <online bot name> [quality|ilvl] (same account only)");
        return true;
    }

    if (run::BotInRunningRun(bot))
    {
        Say(caller, "TortoiseBots: autogear: refused in-run: bot is in an active dungeon run.");
        return true;
    }

    if (!callerGm && !player::OwnsGameAccount(scope, entry->AccountId))
    {
        Say(caller, "TortoiseBots: autogear: refused not-yours: you may only autogear your own bots.");
        return true;
    }

    if (BotMgr::Instance().IsPoolBot(bot->GetGUID()))
    {
        Say(caller, "'" + bot->GetName() + "' is a pool bot and keeps progressing organically.");
        return true;
    }

    if (!sPlayerbotAIConfig.ownedBotAutogearEnabled)
    {
        Say(caller, "Owned-bot autogear is disabled (AiPlayerbot.OwnedBotAutogearEnabled = 0).");
        return true;
    }

    if (!bot->IsAlive())
    {
        Say(caller, "Bot '" + bot->GetName() + "' must be alive.");
        return true;
    }

    if (!parsed.ok)
    {
        Say(caller, "Unknown autogear option. Use a quality (white, green, blue, purple) or an item level number.");
        return true;
    }

    uint8 const classId = bot->GetClass();
    uint32 specId = sRandomItemMgr.GetPlayerSpecId(bot);
    if (!specId)
        specId = sRandomItemMgr.GetFallbackSpecId(classId);
    std::string const canonicalSpec = ai::CanonicalSpecName(classId, sRandomItemMgr.GetSpecName(specId));

    // A kitted hire keeps its kit slots: the pool pass may only fill what the kit leaves alone.
    uint8 const tier = HireLifecycle::Instance().GearTier(bot->GetGUID());
    uint32 const slotMask = tier > 0
        ? hire::TierKitPoolFillMask(bot, tier, -1, parsed.ilvlCap)
        : gear::kGearAllSlots;

    std::vector<AutogearUpgrade> upgrades;
    if (slotMask)
        RunAutogearPass(bot, specId, canonicalSpec, parsed.quality, parsed.ilvlCap, true, upgrades,
            gear::VarietyContext{ sPlayerbotAIConfig.variedCompanionGear, 0, false }, slotMask);
    if (parsed.ilvlCap && MoveAboveCapWorn(bot, parsed.ilvlCap) > 0)
        bot->SaveToDB();
    gear::RememberGearMode(uint32(bot->GetGUID().GetCounter()), GearMode{ tier, parsed.ilvlCap });

    Say(caller, "Re-geared " + bot->GetName() + " within the configured caps.");
    WarnMissingRangedAmmo(caller, bot, true);
    return true;
}

namespace
{
// `.bot regear` waits are per bot and in this process only, like the summon stamps: a chat opcode runs on the world
// thread, and a restart forgetting the waits is right for a courtesy cooldown.
std::unordered_map<uint64, uint64>& RegearStamps()
{
    static std::unordered_map<uint64, uint64> stamps;
    return stamps;
}

uint64 RegearStampOf(uint64 guid)
{
    auto const it = RegearStamps().find(guid);
    return it == RegearStamps().end() ? 0 : it->second;
}

// The sequence half of the regear salt: a GameMaster is exempt from the wait, so two `.bot regear` calls in one second
// must still draw differently.
uint32 NextRegearSequence()
{
    static uint32 sequence = 0;
    return ++sequence;
}

// The worn kit's mean item level x10: the slots 0-17 except shirt and tabard, the shared metric of `.tb gear show`.
uint32 KitAverageX10(Player* bot)
{
    std::array<uint16, EQUIPMENT_SLOT_END> ilvls{};
    size_t worn = 0;
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        if (slot == EQUIPMENT_SLOT_BODY || slot == EQUIPMENT_SLOT_TABARD)
            continue;
        if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            if (ItemTemplate const* tpl = sObjectMgr->GetItemTemplate(item->GetEntry()))
                ilvls[worn++] = static_cast<uint16>(tpl->GetBaseItemLevel());
    }
    return gear::MeanItemLevelX10(ilvls.data(), worn);
}

std::string ItemLevelText(uint32 x10)
{
    return std::to_string(x10 / 10) + "." + std::to_string(x10 % 10);
}

std::string LowerWord(std::string text)
{
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
} // namespace

bool HandleBotRegear(Player* caller, bool callerGm, player::OwnerScope const& scope, std::string_view tail)
{
    if (!caller)
        return false;
    if (!sPlayerbotAIConfig.variedCompanionGear)
    {
        Say(caller, "Varied companion gear is off (AiPlayerbot.VariedCompanionGear = 0).");
        return true;
    }

    std::vector<std::string> const tokens = SplitWords(tail);
    if (tokens.size() != 1)
    {
        Say(caller, "Usage: .bot regear <online bot name|all>");
        return true;
    }

    std::vector<Player*> bots;
    if (LowerWord(tokens[0]) == "all")
        bots = BotMgr::Instance().BotsOfMaster(caller->GetGUID());
    else
    {
        std::string normalized = tokens[0];
        CharacterCacheEntry const* entry = normalizePlayerName(normalized)
            ? sCharacterCache->GetCharacterCacheByName(normalized) : nullptr;
        Player* bot = entry ? ObjectAccessor::FindConnectedPlayer(entry->Guid) : nullptr;
        if (!bot || !bot->IsInWorld() || !BotMgr::Instance().IsBot(bot->GetGUID()))
        {
            Say(caller, "'" + tokens[0] + "' is not an online bot.");
            return true;
        }
        bots.push_back(bot);
    }
    if (bots.empty())
    {
        Say(caller, "You have no online bots to re-gear.");
        return true;
    }

    uint64 const nowMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    uint32 const salt = gear::RegearSalt(static_cast<uint32>(GameTime::GetGameTime()), NextRegearSequence());

    for (Player* bot : bots)
    {
        std::string reason;
        bool const hired = HireLifecycle::Instance().IsHired(bot->GetGUID());
        if (BotMgr::Instance().IsPoolBot(bot->GetGUID()))
            reason = "pool bots keep progressing organically";
        else if (!callerGm)
        {
            bool owns = hired && HireLifecycle::Instance().GetMaster(bot->GetGUID()) == caller->GetGUID();
            if (!owns)
            {
                CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(bot->GetGUID());
                owns = entry && player::OwnsGameAccount(scope, entry->AccountId);
            }
            if (!owns)
                reason = "not yours";
        }
        if (reason.empty() && !hired && !sPlayerbotAIConfig.ownedBotAutogearEnabled)
            reason = "owned-bot autogear is off (AiPlayerbot.OwnedBotAutogearEnabled = 0)";
        if (reason.empty() && run::BotInRunningRun(bot))
            reason = "in an active dungeon run";
        if (reason.empty() && !bot->IsAlive())
            reason = "dead";
        if (reason.empty() && bot->IsInCombat())
            reason = "in combat";
        uint32 left = 0;
        if (reason.empty() && player::SummonCooldownLeft(nowMs, RegearStampOf(bot->GetGUID().GetCounter()),
                sPlayerbotAIConfig.companionRegearCooldown, callerGm, left))
            reason = "on cooldown (" + std::to_string(left) + " s left)";
        if (!reason.empty())
        {
            Say(caller, "Skipped " + bot->GetName() + ": " + reason + ".");
            continue;
        }

        uint32 const beforeX10 = KitAverageX10(bot);
        std::array<uint32, EQUIPMENT_SLOT_END> entriesBefore{};
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                entriesBefore[slot] = item->GetEntry();

        if (hired)
        {
            // A contract set replaces each piece in place, so a refused piece never costs the worn one. The slots the set
            // cannot fill (no row for them, or an item this server's level rules refuse) are the hire's levelled kit:
            // a regear redraws those too, or they would never change.
            gear::VarietyContext const variety{ true, salt, true };
            uint8 const tier = HireLifecycle::Instance().GearTier(bot->GetGUID());
            uint32 ownedSlots = 0;
            if (tier == 0 || !hire::EquipTierSet(bot, tier, -1, variety, &ownedSlots, true))
                ownedSlots = 0;
            uint32 const levelledSlots = gear::kGearAllSlots & ~ownedSlots;
            if (levelledSlots)
                gear::SetGearForTarget(bot, "", bot->GetLevel(), -1, variety, levelledSlots);
        }
        else
        {
            uint8 const classId = bot->GetClass();
            uint32 specId = sRandomItemMgr.GetPlayerSpecId(bot);
            if (!specId)
                specId = sRandomItemMgr.GetFallbackSpecId(classId);
            std::string const canonicalSpec = ai::CanonicalSpecName(classId, sRandomItemMgr.GetSpecName(specId));
            std::vector<AutogearUpgrade> upgrades;
            RunAutogearPass(bot, specId, canonicalSpec, sPlayerbotAIConfig.ownedBotAutogearQualityCap,
                sPlayerbotAIConfig.ownedBotAutogearIlvlCap, true, upgrades,
                gear::VarietyContext{ true, salt, true });
        }

        uint32 changed = 0;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            uint32 const entry = item ? item->GetEntry() : 0;
            if (entry != entriesBefore[slot])
                ++changed;
        }

        uint32 const afterX10 = KitAverageX10(bot);
        if (changed > 0)
            bot->SaveToDB();
        if (!callerGm)
            RegearStamps()[bot->GetGUID().GetCounter()] = nowMs;

        std::string line = "Re-geared " + bot->GetName() + ": " + std::to_string(changed) +
            " slot(s) changed, average item level " + ItemLevelText(afterX10) +
            " (was " + ItemLevelText(beforeX10) + ").";
        Say(caller, line);

        std::ostringstream logLine;
        logLine << "RegearCompanion: caller=" << caller->GetName() << " bot=" << bot->GetName()
                << " salt=" << salt << " changed=" << changed
                << " avg_ilvl10=" << beforeX10 << "->" << afterX10;
        LogPlayerAutogear(logLine.str());
    }
    return true;
}

void AddScripts()
{
    new tortoisebots_autogear_cmd();
}

// An explicit spec or talent change refits the mode the bot was last geared in: the same tier kit, or a pool pass under
// the recorded cap. A bot with no record keeps the old behaviour (only a random-pool bot is re-geared).
void RefitRecordedGearMode(Player* bot)
{
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsInCombat())
        return;
    uint32 const guidLow = uint32(bot->GetGUID().GetCounter());
    GearMode mode = gear::GearModeOf(guidLow);
    bool hasMode = gear::HasGearMode(guidLow);
    if (!hasMode)
    {
        // Hires provisioned before the mode table existed carry their tier in the ledger.
        uint8 const tier = HireLifecycle::Instance().GearTier(bot->GetGUID());
        if (tier)
        {
            mode.tier = tier;
            hasMode = true;
        }
    }
    GearRefit const refit = DecideGearRefit(true, BotMgr::Instance().IsPoolBot(bot->GetGUID()), hasMode, mode);
    if (refit == GearRefit::None)
        return;

    uint8 const classId = bot->GetClass();
    uint32 specId = sRandomItemMgr.GetPlayerSpecId(bot);
    if (!specId)
        specId = sRandomItemMgr.GetFallbackSpecId(classId);
    std::string const canonicalSpec = ai::CanonicalSpecName(classId, sRandomItemMgr.GetSpecName(specId));

    if (refit == GearRefit::Kit)
    {
        uint32 const poolSlots = hire::TierKitPoolFillMask(bot, mode.tier, -1, mode.ilvlCap);
        std::vector<AutogearUpgrade> backfill;
        if (mode.ilvlCap && poolSlots)
            RunAutogearPass(bot, specId, canonicalSpec, ITEM_QUALITY_EPIC, mode.ilvlCap, true, backfill,
                gear::VarietyContext{}, poolSlots);
        if (!hire::EquipTierSet(bot, mode.tier, -1, gear::VarietyContext{}, nullptr, true, mode.ilvlCap))
            return;
        if (mode.ilvlCap)
            MoveAboveCapWorn(bot, mode.ilvlCap);
        bot->SaveToDB();
        return;
    }

    uint32 const cap = refit == GearRefit::PoolWithCap ? mode.ilvlCap : 0;
    std::vector<AutogearUpgrade> upgrades;
    RunAutogearPass(bot, specId, canonicalSpec, ITEM_QUALITY_EPIC, cap, true, upgrades);
    if (cap && MoveAboveCapWorn(bot, cap) > 0)
        bot->SaveToDB();
}

bool IsEnabled()
{
    return sPlayerbotAIConfig.ownedBotAutogearEnabled;
}

} // namespace autogear
} // namespace TortoiseBots

#else

namespace TortoiseBots
{
namespace autogear
{

bool IsEnabled() { return false; }
bool HandleBotAutogear(Player*, bool, player::OwnerScope const&, std::string_view) { return false; }
bool HandleBotRegear(Player*, bool, player::OwnerScope const&, std::string_view) { return false; }
void RefitRecordedGearMode(Player*) { }
void AddScripts() { }

} // namespace autogear
} // namespace TortoiseBots

#endif
