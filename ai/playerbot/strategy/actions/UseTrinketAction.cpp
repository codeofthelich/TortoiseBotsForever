
#include "playerbot/playerbot.h"
#include "host/TbItemTemplateHelpers.h"
#include "playerbot/policy/gear/TrinketUsePolicy.h"
#include "UseTrinketAction.h"

using namespace ai;

namespace
{
    bool IsManaRestoreEffect1_12(SpellInfo const* spellInfo, uint32 effect)
    {
        SpellEffectInfo const& eff = spellInfo->GetEffects()[effect];
        if (eff.Effect == SPELL_EFFECT_ENERGIZE &&
            eff.MiscValue == POWER_MANA)
            return true;
        return eff.Effect == SPELL_EFFECT_APPLY_AURA &&
            eff.ApplyAuraName == SPELL_AURA_PERIODIC_ENERGIZE &&
            eff.MiscValue == POWER_MANA;
    }

    bool IsManaEfficiencyEffect1_12(SpellInfo const* spellInfo, uint32 effect)
    {
        SpellEffectInfo const& eff = spellInfo->GetEffects()[effect];
        if (eff.Effect != SPELL_EFFECT_APPLY_AURA)
            return false;
        uint32 aura = eff.ApplyAuraName;
        if ((aura == SPELL_AURA_MOD_POWER_REGEN || aura == SPELL_AURA_MOD_POWER_REGEN_PERCENT) &&
            eff.MiscValue == POWER_MANA)
            return true;
        return aura == SPELL_AURA_MOD_POWER_COST_SCHOOL ||
            aura == SPELL_AURA_MOD_POWER_COST_SCHOOL_PCT ||
            aura == SPELL_AURA_MOD_MANA_REGEN_INTERRUPT;
    }

    bool IsDefensiveTankEffect1_12(SpellInfo const* spellInfo, uint32 effect)
    {
        SpellEffectInfo const& eff = spellInfo->GetEffects()[effect];
        if (eff.Effect != SPELL_EFFECT_APPLY_AURA)
            return false;
        switch (eff.ApplyAuraName)
        {
            case SPELL_AURA_MOD_RESISTANCE:
                // Matches the donor: armor counts, other schools do not.
                return (eff.MiscValue & SPELL_SCHOOL_MASK_NORMAL) != 0;
            case SPELL_AURA_MOD_INCREASE_HEALTH:
            case SPELL_AURA_MOD_INCREASE_HEALTH_PERCENT:
            case SPELL_AURA_MOD_PARRY_PERCENT:
            case SPELL_AURA_MOD_DODGE_PERCENT:
            case SPELL_AURA_MOD_BLOCK_PERCENT:
            case SPELL_AURA_MOD_DAMAGE_PERCENT_TAKEN:
                return true;
            default:
                return false;
        }
    }
} // namespace

TrinketEffectClass UseTrinketAction::ClassifyTrinketSpell(SpellInfo const* spellInfo)
{
    bool aura = false, restore = false, efficiency = false, defensive = false;
    bool sight = false;
    auto const& effects = spellInfo->GetEffects();
    size_t const effectCount = std::min<size_t>(MAX_EFFECT_INDEX, effects.size());
    for (uint32 effect = 0; effect < effectCount; ++effect)
    {
        if (!effects[effect].Effect)
            continue;
        if (effects[effect].Effect == SPELL_EFFECT_ADD_FARSIGHT)
            sight = true;
        if (effects[effect].Effect == SPELL_EFFECT_APPLY_AURA)
        {
            aura = true;
            if (effects[effect].ApplyAuraName == SPELL_AURA_BIND_SIGHT)
                sight = true;
        }
        restore = restore || IsManaRestoreEffect1_12(spellInfo, effect);
        efficiency = efficiency || IsManaEfficiencyEffect1_12(spellInfo, effect);
        defensive = defensive || IsDefensiveTankEffect1_12(spellInfo, effect);
    }
    // Sight utilities (farsight, bind sight) are never a combat trinket use.
    if (sight)
        return TrinketEffectClass::None;

    // Priority mirrors the donor gates: restore first (mana gate below),
    // then defensive (health gate), then efficiency (high-mana gate), then
    // plain aura. Donor treats efficiency as an orthogonal flag alongside
    // applyAura; restore+efficiency collapses to restore since both gates
    // share the mana path.
    if (restore)
        return TrinketEffectClass::ManaRestore;
    if (defensive)
        return TrinketEffectClass::Defensive;
    if (efficiency)
        return TrinketEffectClass::ManaEfficiency;
    if (aura)
        return TrinketEffectClass::Aura;
    return TrinketEffectClass::None;
}

bool UseTrinketAction::UseTrinket(Player* requester, Item* item)
{
    ItemTemplate const* proto = item->GetTemplate();
    if (!proto || proto->GetInventoryType() != INVTYPE_TRINKET || !item->IsEquipped())
        return false;
    if (bot->CanUseItem(item) != EQUIP_ERR_OK || item->IsInTrade())
        return false;

    uint32 spellId = 0;
    int32 itemCooldown = 0;
    uint32 itemCategory = 0;
    int32 itemCategoryCooldown = 0;
    for (ItemEffectEntry const* effect : proto->Effects)
    {
        if (!effect)
            continue;
        uint32 const effectSpellId = tbhost::GetItemEffectSpellId(effect);
        if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE && effectSpellId > 0)
        {
            spellId = effectSpellId;
            itemCooldown = effect->CoolDownMSec;
            itemCategory = tbhost::GetItemEffectCategory(effect);
            itemCategoryCooldown = effect->CategoryCoolDownMSec;
            break;
        }
    }
    if (!spellId)
        return false;

    // Donor per-item + per-category cooldown memory (1.12 DB values are ms).
    uint32 nowMs = WorldTimer::getMSTime();
    std::pair<uint32, uint32> itemKey(item->GetEntry(), spellId);
    auto itemIt = itemCooldownExpiries.find(itemKey);
    bool itemCooling = itemIt != itemCooldownExpiries.end() &&
        (itemIt->second > nowMs ? true : (itemCooldownExpiries.erase(itemIt), false));
    auto catIt = categoryCooldownExpiries.find(itemCategory);
    bool catCooling = itemCategory && itemCategoryCooldown > 0 && catIt != categoryCooldownExpiries.end() &&
        (catIt->second > nowMs ? true : (categoryCooldownExpiries.erase(catIt), false));
    if (!TrinketCooldownAllowed(itemCooling, catCooling))
        return false;

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!spellInfo || !TrinketSpellAllowed(spellInfo->IsPositive()))
        return false;
    if (!TrinketCastTimeAllowed(spellInfo->CalcCastTime()))
        return false;

    TrinketEffectClass effect = ClassifyTrinketSpell(spellInfo);
    if (!TrinketEffectAllowed(effect))
        return false;

    // Donor mana/health gates (restore: medium mana; efficiency: high mana;
    // defensive: low health).
    uint8 manaPct = AI_VALUE2(uint8, "mana", "self target");
    bool hasMana = AI_VALUE2(bool, "has mana", "self target");
    if (!TrinketManaAllowed(effect, hasMana, manaPct, sPlayerbotAIConfig.mediumMana))
        return false;
    uint8 healthPct = AI_VALUE2(uint8, "health", "self target");
    if (!TrinketHealthAllowed(effect, healthPct, sPlayerbotAIConfig.lowHealth))
        return false;

    if (!UseItemSpell(requester, item->GetEntry(), spellId))
        return false;

    if (itemCooldown > 0)
        itemCooldownExpiries[itemKey] = nowMs + uint32(itemCooldown);
    if (itemCategory && itemCategoryCooldown > 0)
        categoryCooldownExpiries[itemCategory] = nowMs + uint32(itemCategoryCooldown);
    return true;
}

bool UseTrinketAction::Execute(Event& event)
{
	Player* requester = event.GetOwner();
	std::list<Item*> trinkets = AI_VALUE(std::list<Item*>, "trinkets on use");
	for (Item* item : trinkets)
	{
		if (UseTrinket(requester, item))
			return true;
	}

    return false;
}

bool UseTrinketAction::isPossible()
{
	return !AI_VALUE(std::list<Item*>, "trinkets on use").empty();
}
