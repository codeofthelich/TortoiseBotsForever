#include "playerbot/strategy/actions/ViscidusActions.h"
#include "playerbot/playerbot.h"
#include "PlayerbotAI.h"
#include "host/TbGuidKey.h"
#include "PetPackets.h"
#include "playerbot/strategy/actions/FankrissFocusActions.h"
#include "playerbot/strategy/actions/PatchwerkSoakerActions.h"
#include "playerbot/GroupMembers.h"
#include "../../runtime/RemoteCommanderTasks.h"
#include "playerbot/InterruptCastingPolicy.h"
#include "playerbot/CastCancelLog.h"
#include "playerbot/AiFactory.h"
#include "playerbot/DungeonPlanMgr.h"
#include "playerbot/policy/combat/TargetFacingPolicy.h"
#include "playerbot/policy/combat/SpellReflectPolicy.h"
#include "playerbot/SchoolSwitchCast.h"
#include "playerbot/WandPolicy.h"
#include "host/TbSchool.h"
#include "strategy/values/LastMovementValue.h"
#include "strategy/values/LastSpellCastValue.h"
#include "strategy/values/PositionValue.h"
#include "LootObjectStack.h"
#include "BotActionLog.h"
#include "SpellMgr.h"
#include "host/TbItemTemplateHelpers.h"
#include "host/TbSpellHelpers.h"
#include "host/TbSpellChains.h"
#include <algorithm>
#include "playerbot/strategy/values/MountValues.h"
#include "playerbot/MountDismountPolicy.h"
#include "strategy/actions/BossTacticsActions.h"
#include "playerbot/policy/combat/CcPermissionPolicy.h"
#include "forever/src/host/TbSpellTargetingPure.h"
#include <shared_mutex>
#include <unordered_map>

using namespace ai;

namespace
{
// A wand in the ranged slot that is not broken can start Shoot (5019); the
// core's ClassicAutoShot wind-up gate is bypassed only for this weapon.
bool HasUsableWand(Player* bot)
{
    if (!bot)
        return false;
    Item const* ranged = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    return ranged && ranged->GetTemplate() &&
        ranged->GetTemplate()->GetSubClass() == ITEM_SUBCLASS_WEAPON_WAND && !ranged->IsBroken();
}

// Would Spell::prepare() refuse this cast for lack of power?
//
// The throwaway Spell the CanCastSpell probes build never runs prepare(), and
// m_powerCost is documented as "initialized only in Spell::prepare"
// (Spells/Spell.h), so CheckCast(true) approves every power-starved cast. The
// action was then selected, executed and refused by prepare() with
// SPELL_FAILED_NO_POWER - 88k of 190k live cast failures over 47 minutes, and
// nearly all of them rogue energy for Sinister Strike/Eviscerate. This mirrors
// the core's own gate (Spell::CheckPower) for the probe, so the AI picks
// something else instead of burning the attempt on a cast that cannot start.
//
// The cost is deliberately computed without caster spellmods: ApplySpellMod()
// spends mod charges (Player::DropModCharge) and a probe must not consume the
// charge the real cast needs. Cost-reduction procs (Clearcasting and the like)
// are therefore not priced in, so such a cast waits until the bot could pay
// the full price anyway; the probe never approves a cast the core will refuse.
SpellCastResult CheckSpellPower(SpellInfo const* info, Unit* caster, Item* castItem)
{
    // Item casts pay no power (Spell::CheckPower).
    if (!info || !caster || castItem || !info->PowerCosts[0])
        return SPELL_CAST_OK;

    // POWER_HEALTH sits outside MAX_POWERS and needs health, not power, so it
    // is the one "invalid" power type that must still be measured.
    Powers const powerType = Powers(info->PowerCosts[0]->PowerType);
    if (powerType != POWER_HEALTH && (powerType < 0 || powerType >= MAX_POWERS))
        return SPELL_CAST_OK;

    Optional<SpellPowerCost> cost = info->CalcPowerCost(powerType, false, caster, info->GetSchoolMask());
    uint32 const costValue = cost ? uint32(cost->Amount) : 0u;
    if (powerType == POWER_HEALTH)
        return caster->GetHealth() > costValue ? SPELL_CAST_OK : SPELL_FAILED_CASTER_AURASTATE;

    return caster->GetPower(powerType) < costValue ? SPELL_FAILED_NO_POWER : SPELL_CAST_OK;
}

// The diminishing groups a stun lands in (SpellInfo::GetDiminishingReturnsGroupForSpell).
bool IsStunDiminishingGroup(DiminishingGroup group)
{
    return group == DIMINISHING_STUN || group == DIMINISHING_TRIGGER_STUN ||
        group == DIMINISHING_KIDNEY_SHOT;
}

// The target's stun diminishing return is at immune: a stun there lands for
// nothing, so it is no interrupt either. GetDiminishing is an in-memory scan
// of the unit's few DR slots, cheap enough for this path.
bool StunDiminished(Unit* target, SpellInfo const* stunSpell, bool triggered)
{
    DiminishingGroup const group = stunSpell->GetDiminishingReturnsGroupForSpell();
    return IsStunDiminishingGroup(group) && target->GetDiminishing(group) == DIMINISHING_LEVEL_IMMUNE;
}

// The core answers immunity from the caster (its immunity-ignoring auras, dispel rules); `castOnSelf` says the caster is the target.
bool SpellImmune(Unit const* target, SpellInfo const* info, bool castOnSelf, WorldObject const* caster)
{
    return TbSpellHelpers::IsImmuneToSpell(target, info, castOnSelf, caster);
}

bool SpellEffectImmune(Unit const* target, SpellInfo const* info, uint32 effectIndex, bool castOnSelf, WorldObject const* caster)
{
    return TbSpellHelpers::IsImmuneToSpellEffect(target, info, effectIndex, castOnSelf, caster);
}
} // namespace

bool IsRealAura(Player* bot, Aura const* aura, Unit* unit)
{
    if (!aura)
        return false;

    if (!sServerFacade.IsHostileTo(unit, bot))
        return true;

    SpellInfo const* spellInfo = aura->GetSpellInfo();
    if (!spellInfo)
        return false;

    uint32 stacks = aura->GetStackAmount();
    if (stacks >= spellInfo->StackAmount)
        return true;

    if (aura->GetCaster() == bot || spellInfo->IsPositive() || spellInfo->HasAreaAuraEffect())
        return true;

    return false;
}


bool PlayerbotAI::HasAura(std::string name, Unit* unit, bool maxStack, bool checkIsOwner, int maxAuraAmount, bool hasMyAura, int minDuration, int auraTypeId)
{
    if (!unit)
        return false;

    std::wstring wnamepart;

    std::vector<uint32> ids = chatHelper.SpellIds(name);

    if (ids.empty())
    {
        //sLog.outError("Please add %s to spell list", name.c_str());
        if (!Utf8toWStr(name, wnamepart))
            return 0;

        wstrToLower(wnamepart);
    }

    int auraAmount = 0;

	for (uint32 auraType = SPELL_AURA_BIND_SIGHT; auraType < TOTAL_AURAS; auraType++)
	{
        if (auraTypeId != TOTAL_AURAS && auraType != auraTypeId)
            continue;

		if (unit->GetAuraEffectsByType((AuraType)auraType).empty())
			continue;

        for (AuraEffect const* effect : unit->GetAuraEffectsByType((AuraType)auraType))
        {
            Aura* aura = effect->GetBase();
            if (!aura)
                continue;

            SpellInfo const* auraInfo = aura->GetSpellInfo();
            if (!auraInfo)
                continue;

            if (ids.empty())
            {
                const std::string auraName = TbSpellHelpers::SpellName(auraInfo);
                if (auraName.empty() || auraName.length() != wnamepart.length() || !Utf8FitTo(auraName, wnamepart))
                    continue;
            }
            else
            {
                if (std::find(ids.begin(), ids.end(), auraInfo->Id) == ids.end())
                    continue;
            }

			if (IsRealAura(bot, aura, unit))
            {
                if (hasMyAura)
                {
                    if (aura->GetCasterGUID() == bot->GetGUID())
                        return true;
                    else
                        continue;
                }

                if (checkIsOwner)
                {
                    if (aura->GetCasterGUID() != bot->GetGUID())
                        continue;
                }

                uint32 maxStackAmount = auraInfo->StackAmount;
                uint32 maxProcCharges = auraInfo->ProcCharges;

                if (maxStack)
                {
                    if (maxStackAmount && aura->GetStackAmount() >= maxStackAmount)
                        auraAmount++;

                    if (maxProcCharges && aura->GetCharges() >= maxProcCharges)
                        auraAmount++;
                }
                else
                    auraAmount++;

                bool minDurationPassed = true;

                if (minDuration > 0)
                {
                    int32 auraDuration = aura->GetDuration();
                    minDurationPassed = minDuration <= auraDuration;
                }

                if (maxAuraAmount < 0 && minDurationPassed)
                    return auraAmount > 0;
            }
		}
    }

    if (maxAuraAmount >= 0)
    {
        return auraAmount == maxAuraAmount || (auraAmount > 0 && auraAmount <= maxAuraAmount);
    }

    return false;
}

bool PlayerbotAI::HasAura(uint32 spellId, Unit* unit, bool checkOwner)
{
    Aura* aura = GetAura(spellId, unit, checkOwner);
    return aura != nullptr;
}

Aura* PlayerbotAI::GetAura(uint32 spellId, Unit* unit, bool checkIsOwner)
{
    Aura* aura = nullptr;
    if (spellId != 0 && unit)
    {
        for (uint32 effect = EFFECT_0; effect <= EFFECT_2; effect++)
        {
            AuraEffect* auraEffect = unit->GetAuraEffect(spellId, uint8(effect));
            Aura* auraTmp = auraEffect ? auraEffect->GetBase() : nullptr;
            if (IsRealAura(bot, auraTmp, (Unit*)unit))
            {
                if (checkIsOwner)
                {
                    if (auraTmp && auraTmp->GetCasterGUID() == bot->GetGUID())
                    {
                        aura = auraTmp;
                        break;
                    }
                }
                else
                {
                    aura = auraTmp;
                    break;
                }
            }
        }
    }

    return aura;
}

Aura* PlayerbotAI::GetAura(std::string name, Unit* unit, bool checkIsOwner)
{
    if (!name.empty() && unit)
    {
        std::wstring wnamepart;
        std::vector<uint32> ids = chatHelper.SpellIds(name);

        if (ids.empty())
        {
            //sLog.outError("Please add %s to spell list", name.c_str());
            if (!Utf8toWStr(name, wnamepart))
                return 0;

            wstrToLower(wnamepart);
        }

        for (uint32 auraType = SPELL_AURA_BIND_SIGHT; auraType < TOTAL_AURAS; auraType++)
        {
            if (unit->GetAuraEffectsByType((AuraType)auraType).empty())
                continue;

            for (AuraEffect const* effect : unit->GetAuraEffectsByType((AuraType)auraType))
            {
                Aura* aura = effect->GetBase();
                if (!aura)
                    continue;

                SpellInfo const* auraInfo = aura->GetSpellInfo();
                if (!auraInfo)
                    continue;

                if (ids.empty())
                {
                    const std::string auraName = TbSpellHelpers::SpellName(auraInfo);
                    if (auraName.empty() || auraName.length() != wnamepart.length() || !Utf8FitTo(auraName, wnamepart))
                        continue;
                }
                else
                {
                    if (std::find(ids.begin(), ids.end(), auraInfo->Id) == ids.end())
                        continue;
                }

                if (IsRealAura(bot, aura, unit))
                {
                    if (checkIsOwner)
                    {
                        if (aura->GetCasterGUID() == bot->GetGUID())
                        {
                            return aura;
                        }
                    }
                    else
                    {
                        return aura;
                    }
                }
            }
        }
    }

    return nullptr;
}

std::vector<Aura*> PlayerbotAI::GetAuras(Unit* unit, bool allAuras, bool positive)
{
    std::vector<Aura*> outAuras;
    for (uint32 auraType = SPELL_AURA_BIND_SIGHT; auraType < TOTAL_AURAS; auraType++)
    {
        if (unit->GetAuraEffectsByType((AuraType)auraType).empty())
            continue;

        for (AuraEffect const* effect : unit->GetAuraEffectsByType((AuraType)auraType))
        {
            Aura* aura = effect->GetBase();
            if (aura)
            {
                if (allAuras || (positive && aura->GetSpellInfo()->IsPositive()) || (!positive && !aura->GetSpellInfo()->IsPositive()))
                {
                    outAuras.push_back(aura);
                }
            }
        }
    }

    return outAuras;
}

bool PlayerbotAI::HasAnyAuraOf(Unit* player, ...)
{
    if (!player)
        return false;

    va_list vl;
    va_start(vl, player);

    const char* cur;
    do {
        cur = va_arg(vl, const char*);
        if (cur && HasAura(cur, player)) {
            va_end(vl);
            return true;
        }
    }
    while (cur);

    va_end(vl);
    return false;
}

bool PlayerbotAI::GetSpellRange(std::string name, float* maxRange, float* minRange)
{
    // Copied from Spell::GetMinMaxRange
    const uint32 spellId = aiObjectContext->GetValue<uint32>("spell id", name)->Get();
    if(spellId)
    {
        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (spellInfo)
        {
            const SpellRangeEntry* spellRangeEntry = spellInfo->RangeEntry;
            if (spellRangeEntry)
            {
                float spellMinRange = 0.0f, spellMaxRange = 0.0f, rangeMod = 0.0f;
                if (spellRangeEntry->ID == SPELL_RANGE_IDX_COMBAT)
                    rangeMod = bot->GetCombatReach();
                else
                {
                    spellMinRange = spellRangeEntry->RangeMin[0];
                    spellMaxRange = spellRangeEntry->RangeMax[0];
                }

                if (spellInfo->Attributes & SPELL_ATTR0_IS_ABILITY)
                {
                    if (Item* rangedWeapon = bot->GetWeaponForAttack(RANGED_ATTACK))
                    {
                        if (ItemTemplate const* tpl = rangedWeapon->GetTemplate())
                            spellMaxRange *= tpl->GetRangedModRange() * 0.01f;
                    }
                }

                if (Player* modOwner = bot->GetSpellModOwner())
                {
                    modOwner->ApplySpellMod(spellInfo, SpellModOp::Range, spellMaxRange);
                }

                spellMaxRange += rangeMod;

                if(maxRange)
                {
                    *maxRange = spellMaxRange;
                }

                if(minRange)
                {
                    *minRange = spellMinRange;
                }

                return true;
            }
        }
    }

    return false;
}

uint32 PlayerbotAI::GetSpellCastDuration(Spell* spell)
{
    uint32 spellDuration = 0;
    if (spell && spell->m_spellInfo)
    {
        SpellInfo const* const pSpellInfo = spell->m_spellInfo;
        spellDuration = spell->GetCastTime();
        if (pSpellInfo->IsChanneled())
        {
            int32 duration = pSpellInfo->GetDuration();
            if (duration > 0)
            {
                spellDuration += duration;
            }
        }

        spellDuration = ceil(spellDuration);

        // fix Feign Death
        if (pSpellInfo->Id == 5384)
        {
            spellDuration = 1000;
        }
        // fix cannibalize
        else if (pSpellInfo->Id == 20577)
        {
            spellDuration = 10000;
        }

        uint32 globalCooldown = CalculateGlobalCooldown(pSpellInfo->Id);
        if (spellDuration < (int32)globalCooldown)
        {
            spellDuration = globalCooldown;
        }
    }

    return spellDuration + sPlayerbotAIConfig.reactDelay;
}

bool PlayerbotAI::HasSpell(std::string name) const
{
    return HasSpell(aiObjectContext->GetValue<uint32>("spell id", name)->Get());
}

bool PlayerbotAI::HasSpell(uint32 spellid) const
{
    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellid))
    {
        return true;
    }
    else if (bot->HasSpell(spellid))
    {
        return true;
    }

    return false;
}

SpellCastResult PlayerbotAI::CheckSpellTargetAlignment(SpellInfo const* spellInfo, Unit* target)
{
    // Consider neutral spells (spells that are neither positive or negative (e.g. feign death, hunter traps, ...)
    const std::list<uint32> neutralSpells = { 1499, 5384, 13795, 13809, 13813, 14302, 14303, 14304, 14305, 14310, 14311, 14316, 14317 };
    const bool neutralSpell = std::find(neutralSpells.begin(), neutralSpells.end(), spellInfo->Id) != neutralSpells.end();
    if (neutralSpell)
        return SPELL_CAST_OK;

    const bool positiveSpell = !TortoiseBots::spelltarget::TargetsEnemy(spellInfo->Id, spellInfo->IsPositive());
    if (positiveSpell && sServerFacade.IsHostileTo(bot, target))
        return SPELL_FAILED_TARGET_ENEMY;

    if (!positiveSpell && sServerFacade.IsFriendlyTo(bot, target))
        return SPELL_FAILED_TARGET_FRIENDLY;

    return SPELL_CAST_OK;
}

namespace
{
// A denied crowd-control kind refuses the cast before any other check, so the
// rotation moves on to its next spell. The mask is 0 unless the host pushed
// an order, which keeps this free for every bot that has no setting.
bool CcKindDenied(PlayerbotAI* ai, std::uint32_t kind, SpellCastResult* checkResult)
{
    if (!ai || kind == 0 || (ai->GetCcDeniedMask() & kind) == 0)
        return false;
    if (checkResult)
        *checkResult = SPELL_FAILED_NOT_READY;
    return true;
}

// Spell reflect (#1077): the schools the unit's reflect auras cover, 0 when it has none. SPELL_AURA_REFLECT_SPELLS covers every
// school; SPELL_AURA_REFLECT_SPELLS_SCHOOL covers the schools in its misc value (ForeverCore SpellAuraEffects.cpp).
uint32 ReflectSchoolMaskOf(Unit const* unit)
{
    uint32 mask = 0;
    if (!unit->GetAuraEffectsByType(SPELL_AURA_REFLECT_SPELLS).empty())
        mask |= SPELL_SCHOOL_MASK_ALL;
    for (AuraEffect const* effect : unit->GetAuraEffectsByType(SPELL_AURA_REFLECT_SPELLS_SCHOOL))
        mask |= uint32(effect->GetMiscValue());
    return mask;
}
} // namespace

bool PlayerbotAI::CanCastSpell(std::string name, Unit* target, uint8 effectMask, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)
{
    if (GetCcDeniedMask() != 0 && CcKindDenied(this, CcPermissions::KindFromSpellName(name), checkResult))
        return false;
    return CanCastSpell(aiObjectContext->GetValue<uint32>("spell id", name)->Get(), target, 0, true, itemTarget, ignoreRange, ignoreInCombat, ignoreMount, checkResult);
}

bool PlayerbotAI::CanCastSpell(uint32 spellid, Unit* target, uint8 effectMask, bool checkHasSpell, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)
{
    if (checkResult)
        return CheckCanCastSpell(spellid, target, effectMask, checkHasSpell, itemTarget, ignoreRange, ignoreInCombat, ignoreMount, checkResult);

    // Callers that ask for no result: remember why the check failed, only when it did fail (a result the check
    // lets through, such as MOVING or an ignored range, is not a reason), for the remote commander's feed.
    SpellCastResult localCheck = SPELL_CAST_OK;
    bool const canCast = CheckCanCastSpell(spellid, target, effectMask, checkHasSpell, itemTarget, ignoreRange, ignoreInCombat, ignoreMount, &localCheck);
    if (!canCast && localCheck != SPELL_CAST_OK)
        NoteCastCheckFail(localCheck);
    return canCast;
}


bool PlayerbotAI::CheckCanCastSpell(uint32 spellid, Unit* target, uint8 effectMask, bool checkHasSpell, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)
{
    // Denied crowd-control kinds first: before the pet bypass below (a
    // succubus casts Seduction through its own spellbook) and before any
    // other check. The name comes from the template, so its case varies.
    if (GetCcDeniedMask() != 0 && spellid)
    {
        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
        if (spellInfo && CcKindDenied(this, CcPermissions::KindFromSpellName(TbSpellHelpers::SpellName(spellInfo)), checkResult))
            return false;
    }
    // An opted-in Fankriss DPS casts no area, chain or swing-copy spell
    // while the boss is engaged.
    if (ViscidusBlocksSpell(this, spellid, target) || FankrissBlocksAoe(this, spellid) ||
        PatchwerkOpeningBlocksSpell(this, spellid, target))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_NOT_READY;
        return false;
    }
    if (CharmedAllyBlocksSpell(this, spellid, target))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_BAD_TARGETS;
        return false;
    }

    if (!spellid)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellid) && !pet->GetSpellHistory()->HasCooldown(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_CAST_OK;
        }

        return true;
    }

    if (bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
    {
        // Spells that can be casted while out of control
        const std::list<uint32> ignoreOutOfControllSpells = { 642, 1020, 1499, 1953, 7744, 11958, 13795, 13809, 13813, 14302, 14303, 14304, 14305, 14310, 14311, 14316, 14317, 18499 };
        if (std::find(ignoreOutOfControllSpells.begin(), ignoreOutOfControllSpells.end(), spellid) == ignoreOutOfControllSpells.end())
        {
            if (checkResult)
            {
                *checkResult = SPELL_FAILED_NOT_IN_CONTROL;
            }

            return false;
        }
    }

    if (!target)
        target = bot;

    if (checkHasSpell && !HasSpell(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    if (!sServerFacade.IsSpellReady(bot, spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_READY;
        }

        return false;
    }

	SpellInfo const *spellInfo = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
	if (!spellInfo)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    // A mounted travelling bot must not start an out-of-combat cast the core
    // would strip its mount for (issue #1097: a Blessing of Wisdom refresh
    // every few seconds kept a paladin dismounting and re-mounting in place
    // for 30+ min). Every bot spell cast on a unit passes here, so the buff
    // waits for the next dismounted stop. Combat casts, mount spells (incl.
    // travel form / ghost wolf), ride-safe spells and callers that pass
    // ignoreMount (reach probes) are not affected; loot/gather and commanded
    // casts dismount first, so the mounted check lets them through.
    if (!ignoreMount && bot->IsMounted() &&
        !(spellInfo->Attributes & SPELL_ATTR0_ALLOW_WHILE_MOUNTED) &&
        !MountValue::IsMountSpell(spellid) && aiObjectContext &&
        !ai::MountedTravelCastAllowed(bot->IsInCombat(),
            aiObjectContext->GetValue<bool>("travel target traveling")->Get()))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_NOT_MOUNTED;
        return false;
    }

    // Spell::prepare() refuses a new cast while another non-melee spell is
    // still being cast, and that is where SPELL_FAILED_SPELL_IN_PROGRESS comes
    // from. CheckCast(true) alone does not cover it, so without the same gate
    // here the AI re-attempted the spell every tick from the moment the cast
    // bar ended until the server's spell state cleared - 98k of 190k live cast
    // failures over 47 minutes (Smite, Shadow Bolt, Fireball, heals). The
    // expression is spelled exactly as Spell::prepare() spells it: channeled
    // and auto-repeat spells are not "in progress" for this purpose.
    if (bot->IsNonMeleeSpellCast(false, true, true) ||
        TortoiseBots::RemoteCommander::RitualHolds().Holds(tbhost::GuidKey(bot->GetGUID())))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_SPELL_IN_PROGRESS;
        }

        return false;
    }

    // Spell::prepare() also refuses a cast the caster cannot pay for, but only
    // because it is the one place that fills in m_powerCost; this probe never
    // runs prepare(), so CheckCast(true) approved power-starved casts.
    Item* castItem = itemTarget ? itemTarget : aiObjectContext->GetValue<Item*>("item for spell", spellid)->Get();
    // An item-targeted spell (weapon imbues) takes "item for spell" as its
    // TARGET, not as the item that casts it: as a cast item the core found no
    // item target (SPELL_FAILED_ITEM_GONE) and charged no mana. Same split in
    // CastSpell below.
    Item* spellItemTarget = nullptr;
    if (!itemTarget && (spellInfo->Targets & TARGET_FLAG_ITEM))
    {
        spellItemTarget = castItem;
        castItem = nullptr;
    }
    SpellCastResult powerResult = CheckSpellPower(spellInfo, bot, castItem);
    if (powerResult != SPELL_CAST_OK)
    {
        if (checkResult)
        {
            *checkResult = powerResult;
        }

        return false;
    }

    // already active next melee swing spell
    if (spellInfo->IsNextMeleeSwingSpell())
    {
        Spell* autorepeatSpell = bot->GetCurrentSpell(CURRENT_MELEE_SPELL);
        if (autorepeatSpell)
        {
            if (autorepeatSpell->m_spellInfo && autorepeatSpell->m_spellInfo->Id == spellInfo->Id)
            {
                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_SPELL_IN_PROGRESS;
                }

                return false;
            }
        }
    }

	if (!itemTarget)
	{
        // Consider neutral spells (spells that are neither positive or negative (e.g. feign death, hunter traps, ...)
        const std::list<uint32> neutralSpells = { 1499, 5384, 13795, 13809, 13813, 14302, 14303, 14304, 14305, 14310, 14311, 14316, 14317 };
        const bool neutralSpell = std::find(neutralSpells.begin(), neutralSpells.end(), spellid) != neutralSpells.end();
        if(!neutralSpell)
        {
            const bool positiveSpell = !TortoiseBots::spelltarget::TargetsEnemy(spellInfo->Id, spellInfo->IsPositive());
            if (positiveSpell && sServerFacade.IsHostileTo(bot, target))
            {
                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_TARGET_ENEMY;
                }

                return false;
            }

            if (!positiveSpell && sServerFacade.IsFriendlyTo(bot, target))
            {
                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_TARGET_FRIENDLY;
                }

                return false;
            }
        }

        // Spell reflect (#1077): a harmful spell into a unit that reflects it hits the caster (the Mana Wraith's
        // Reflection Field 1303458 reflects every school). Refused here, so the rotation falls through to the next spell.
        bool const harmful = TortoiseBots::spelltarget::TargetsEnemy(spellInfo->Id, spellInfo->IsPositive());
        if (target != bot && harmful && sServerFacade.IsHostileTo(bot, target))
        {
            uint32 const reflectMask = ReflectSchoolMaskOf(target);
            bool const canReflect = ai::SpellCanBeReflected(spellInfo->DmgClass == SPELL_DAMAGE_CLASS_MAGIC,
                spellInfo->HasAttribute(SPELL_ATTR0_IS_ABILITY), spellInfo->HasAttribute(SPELL_ATTR7_ALLOW_SPELL_REFLECTION),
                spellInfo->HasAttribute(SPELL_ATTR1_NO_REFLECTION), spellInfo->HasAttribute(SPELL_ATTR0_NO_IMMUNITIES),
                spellInfo->IsPassive());
            if (ai::WouldBeReflected(reflectMask != 0, reflectMask, uint32(spellInfo->GetSchoolMask()), canReflect))
            {
                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_IMMUNE;
                }

                return false;
            }
        }

        bool damage = false;
        for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, spellInfo->GetEffects().size()); i++)
        {
            SpellEffectInfo const& eff = spellInfo->GetEffects()[i];
            // direct damage
            if (eff.Effect == SPELL_EFFECT_SCHOOL_DAMAGE)
            {
                damage = true;
                break;
            }
            // periodic damage
            if (eff.Effect == SPELL_EFFECT_APPLY_AURA && TbSpellHelpers::EffectBasePoints(spellInfo, uint32(i)) >= 0)
            {
                if (eff.ApplyAuraName == SPELL_AURA_PERIODIC_DAMAGE)
                {
                    damage = true;
                    break;
                }
            }
        }

        if (damage)
        {
            // Damage spells skip the per-effect check below (mechanic/effect immunities do not stop damage),
            // but a school or damage immunity (fire elementals, Ice Block) makes the cast do nothing: report it
            // as not castable so the rotation falls through to the next row (e.g. Frostbolt).
            if (target->IsImmunedToDamage(bot, spellInfo) ||
                SpellImmune(target, spellInfo, bot == target, bot))
            {
                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_IMMUNE;
                }

                return false;
            }
        }
        else
        {
            for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, spellInfo->GetEffects().size()); i++)
            {
                bool immune = SpellEffectImmune(target, spellInfo, uint32(i), false, bot);
                if (immune)
                {
                    if (checkResult)
                    {
                        *checkResult = SPELL_FAILED_IMMUNE;
                    }

                    return false;
                }
            }
        }

        // Issue #903 (donor mod-playerbots @ 79bd4281,
        // src/Bot/PlayerbotAI.cpp:3459-3466): a cast-time cast started while
        // the bot is still moving is cancelled on the first movement packet,
        // so it only burns the GCD and logs an interrupt. Refuse it here so
        // the trigger falls through to instant casts instead of firing the
        // doomed cast. Same cast-time shape as CastSpell below; a spline
        // still in flight counts as moving (GO-overload clause).
        // Only real motion counts here, not isMoving(): a chase keeps its
        // "moving" unit state while the bot stands at its spot, and this
        // refusal comes before CastSpell's StopMoving that would end the
        // chase, so a Balance druid chasing a pet-tanked mob never cast Wrath.
        {
            uint32 castTime = spellInfo->CalcCastTime();
            bool spellNeedsStandStill = castTime > 0 ||
                (spellInfo->IsChanneled() && spellInfo->GetDuration() > 0);
            if (ai::CastStartBlockedByMove(bot->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_MASK_MOVING),
                !bot->movespline->Finalized(), spellNeedsStandStill))
            {
                // A bot with no player master has nobody to end its movement
                // for it. A chase or walk whose spline never finalizes keeps
                // this refusal coming every tick, while the instant casts (a
                // shield, a buff) keep working - a healer then stands in a
                // fight for minutes, self-buffed, dealing nothing. CastSpell's
                // own StopMoving is never reached for a free bot because this
                // probe refuses first. Stand it for a combat cast; the next
                // tick's cast passes the gate.
                if (!HasActivePlayerMaster() && sServerFacade.IsInCombat(bot) && bot->GetVictim())
                    bot->StopMoving();

                if (checkResult)
                {
                    *checkResult = SPELL_FAILED_MOVING;
                }

                return false;
            }
        }

        if (!ignoreRange && bot != target && sServerFacade.GetDistance2d(bot, target) > sPlayerbotAIConfig.sightDistance)
        {
            if (checkResult)
            {
                *checkResult = SPELL_FAILED_OUT_OF_RANGE;
            }

            return false;
        }
	}

    // A cast the target's facing refuses (Gouge from behind, Backstab from the front) can never succeed, and no turn
    // of the bot fixes it. CheckCast below answers it with SPELL_FAILED_NOT_INFRONT / NOT_BEHIND after broadcasting a
    // spell failure to every client nearby, and NOT_INFRONT even reads as castable below, so a `behind` rogue probed
    // Gouge about 20 times a second. With AiPlayerbot.SpellFacingPrecheck on, refuse it here without the probe
    // (TargetFacingPolicy.h mirrors the core's two checks).
    if (sPlayerbotAIConfig.spellFacingPrecheck)
    {
        bool const fromBehindOnly = spellInfo->HasAttribute(SPELL_ATTR0_CU_REQ_CASTER_BEHIND_TARGET);
        // Only the two facing rules read the arc; every other spell skips the angle math.
        bool const facingMatters = fromBehindOnly || spellInfo->Attributes == ai::kTargetMustFaceCasterAttributes;
        bool const targetFacesCaster = facingMatters && target->HasInArc(M_PI_F, bot);
        if (facingMatters && ai::TargetFacingRefuses(spellInfo->Attributes, fromBehindOnly, targetFacesCaster))
        {
            if (checkResult)
            {
                *checkResult = fromBehindOnly && targetFacesCaster ? SPELL_FAILED_NOT_BEHIND : SPELL_FAILED_NOT_INFRONT;
            }

            return false;
        }
    }

	ObjectGuid oldSel = bot->GetTarget();
	//bot->SetSelectionGuid(target->getObjectGuid());
	Spell *spell = new Spell(bot, spellInfo, TRIGGERED_NONE);

    spell->m_targets.SetUnitTarget(target);
    spell->m_CastItem = castItem;
    spell->m_targets.SetItemTarget(spell->m_targets.GetItemTarget());
    spell->m_targets.SetItemTarget(spellItemTarget);

    SpellCastResult result = spell->CheckCast(true);
    delete spell;
    // ClassicAutoShot: the probe is not the running repeat, so the wind-up
    // gate answers DONT_REPORT for every first Shoot. The core still queues
    // the repeat on prepare, so accept the start when the wand is usable.
    if (ai::WandShootStartAccepted(spellid, HasUsableWand(bot), spellInfo->IsAutoRepeatRangedSpell(),
            result == SPELL_FAILED_DONT_REPORT) &&
        target && target->IsAlive() && sServerFacade.IsWithinLOSInMap(bot, target))
    {
        result = SPELL_CAST_OK;
    }
	//if (!oldSel.IsEmpty())
	//	bot->SetSelectionGuid(oldSel);

    if (checkResult)
    {
        *checkResult = result;
    }

    switch (result)
    {
        case SPELL_FAILED_NOT_INFRONT:
        case SPELL_FAILED_NOT_STANDING:
        case SPELL_FAILED_UNIT_NOT_INFRONT:
        case SPELL_FAILED_MOVING:
        case SPELL_FAILED_TRY_AGAIN:
        case SPELL_CAST_OK:
            return true;
        case SPELL_FAILED_OUT_OF_RANGE:
        case SPELL_FAILED_LINE_OF_SIGHT:
            return ignoreRange;
        case SPELL_FAILED_AFFECTING_COMBAT:
            return ignoreInCombat;
        case SPELL_FAILED_NOT_MOUNTED:
            return ignoreMount;
        default:
            return false;
    }
}

bool PlayerbotAI::CanCastSpell(uint32 spellid, GameObject* goTarget, uint8 effectMask, bool checkHasSpell, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)
{
    // An opted-in Fankriss DPS casts no area, chain or swing-copy spell
    // while the boss is engaged.
    if (FankrissBlocksAoe(this, spellid) || PatchwerkOpeningBlocksSpell(this, spellid, nullptr))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_NOT_READY;
        return false;
    }
    if (CharmedAllyBlocksSpell(this, spellid, nullptr))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_BAD_TARGETS;
        return false;
    }

    if (!spellid)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellid) && !pet->GetSpellHistory()->HasCooldown(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_CAST_OK;
        }

        return true;
    }

    if (bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
    {
        // Spells that can be casted while out of control
        const std::list<uint32> ignoreOutOfControllSpells = { 642, 1020, 1499, 1953, 7744, 11958, 13795, 13809, 13813, 14302, 14303, 14304, 14305, 14310, 14311, 14316, 14317, 18499 };
        if (std::find(ignoreOutOfControllSpells.begin(), ignoreOutOfControllSpells.end(), spellid) == ignoreOutOfControllSpells.end())
        {
            if (checkResult)
            {
                *checkResult = SPELL_FAILED_NOT_IN_CONTROL;
            }

            return false;
        }
    }

    if (checkHasSpell && !HasSpell(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    if (!sServerFacade.IsSpellReady(bot, spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_READY;
        }

        return false;
    }

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
    if (!spellInfo)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    if (sServerFacade.GetDistance2d(bot, goTarget) > sPlayerbotAIConfig.sightDistance)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_OUT_OF_RANGE;
        }

        return false;
    }

    //ObjectGuid oldSel = bot->GetSelectionGuid();
    bot->SetSelection(goTarget->GetGUID());
    Spell* spell = new Spell(bot, spellInfo, TRIGGERED_NONE);

    spell->m_targets.SetGOTarget(goTarget);
    spell->m_CastItem = aiObjectContext->GetValue<Item*>("item for spell", spellid)->Get();
    spell->m_targets.SetItemTarget(spell->m_targets.GetItemTarget());

    SpellCastResult result = spell->CheckCast(true);
    delete spell;
    //if (!oldSel.IsEmpty())
    //    bot->SetSelectionGuid(oldSel);

    if (checkResult)
    {
        *checkResult = result;
    }

    switch (result)
    {
        case SPELL_FAILED_NOT_INFRONT:
        case SPELL_FAILED_NOT_STANDING:
        case SPELL_FAILED_UNIT_NOT_INFRONT:
        case SPELL_FAILED_MOVING:
        case SPELL_FAILED_TRY_AGAIN:
        case SPELL_CAST_OK:
            return true;
        case SPELL_FAILED_OUT_OF_RANGE:
            return ignoreRange;
        case SPELL_FAILED_AFFECTING_COMBAT:
            return ignoreInCombat;
        case SPELL_FAILED_NOT_MOUNTED:
            return ignoreMount;
        default:
            return false;
    }
}

bool PlayerbotAI::CanCastSpell(uint32 spellid, float x, float y, float z, uint8 effectMask, bool checkHasSpell, Item* itemTarget, bool ignoreRange, bool ignoreInCombat, bool ignoreMount, SpellCastResult* checkResult)
{
    // An opted-in Fankriss DPS casts no area, chain or swing-copy spell
    // while the boss is engaged.
    if (FankrissBlocksAoe(this, spellid) || PatchwerkOpeningBlocksSpell(this, spellid, nullptr))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_NOT_READY;
        return false;
    }
    if (CharmedAllyBlocksAreaSpell(this, spellid, x, y, z))
    {
        if (checkResult)
            *checkResult = SPELL_FAILED_BAD_TARGETS;
        return false;
    }

    if (!spellid)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellid) && !pet->GetSpellHistory()->HasCooldown(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_CAST_OK;
        }

        return true;
    }

    if (bot->HasUnitState(UNIT_STAT_CAN_NOT_REACT_OR_LOST_CONTROL))
    {
        // Spells that can be casted while out of control
        const std::list<uint32> ignoreOutOfControllSpells = { 642, 1020, 1499, 1953, 7744, 11958, 13795, 13809, 13813, 14302, 14303, 14304, 14305, 14310, 14311, 14316, 14317, 18499 };
        if (std::find(ignoreOutOfControllSpells.begin(), ignoreOutOfControllSpells.end(), spellid) == ignoreOutOfControllSpells.end())
        {
            if (checkResult)
            {
                *checkResult = SPELL_FAILED_NOT_IN_CONTROL;
            }

            return false;
        }
    }

    if (checkHasSpell && !HasSpell(spellid))
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
    if (!spellInfo)
    {
        if (checkResult)
        {
            *checkResult = SPELL_FAILED_NOT_KNOWN;
        }

        return false;
    }

    if (!itemTarget)
    {
        if (bot->GetDistance(x, y, z) > sPlayerbotAIConfig.sightDistance)
        {
            if (checkResult)
            {
                *checkResult = SPELL_FAILED_OUT_OF_RANGE;
            }

            return false;
        }
    }

    Spell* spell = new Spell(bot, spellInfo, TRIGGERED_NONE);

    spell->m_targets.SetDst(x, y, z, 0.0f);
    spell->m_CastItem = itemTarget ? itemTarget : aiObjectContext->GetValue<Item*>("item for spell", spellid)->Get();
    spell->m_targets.SetItemTarget(spell->m_targets.GetItemTarget());

    SpellCastResult result = spell->CheckCast(true);
    delete spell;

    if (checkResult)
    {
        *checkResult = result;
    }

    switch (result)
    {
        case SPELL_FAILED_NOT_INFRONT:
        case SPELL_FAILED_NOT_STANDING:
        case SPELL_FAILED_UNIT_NOT_INFRONT:
        case SPELL_FAILED_MOVING:
        case SPELL_FAILED_TRY_AGAIN:
        case SPELL_CAST_OK:
            return true;
        case SPELL_FAILED_OUT_OF_RANGE:
            return ignoreRange;
        case SPELL_FAILED_AFFECTING_COMBAT:
            return ignoreInCombat;
        case SPELL_FAILED_NOT_MOUNTED:
            return ignoreMount;
        default:
            return false;
    }
}

uint8 PlayerbotAI::GetHealthPct(const Unit& target) const
{
   return (static_cast<float>(target.GetHealth()) / target.GetMaxHealth()) * 100;
}

uint8 PlayerbotAI::GetHealthPct() const
{
   return GetHealthPct(*bot);
}

uint8 PlayerbotAI::GetManaPercent(const Unit& target) const
{
   return (static_cast<float>(target.GetPower(POWER_MANA)) / target.GetMaxPower(POWER_MANA)) * 100;
}

uint8 PlayerbotAI::GetManaPercent() const
{
   return GetManaPercent(*bot);
}

bool PlayerbotAI::CastSpell(std::string name, Unit* target, Item* itemTarget, bool waitForSpell, uint32* outSpellDuration)
{
    bool result = CastSpell(aiObjectContext->GetValue<uint32>("spell id", name)->Get(), target, itemTarget, waitForSpell, outSpellDuration);
    if (result)
    {
        aiObjectContext->GetValue<time_t>("last spell cast time", name)->Set(time(0));
    }

    return result;
}

bool PlayerbotAI::CastSpell(uint32 spellId, Unit* target, Item* itemTarget, bool waitForSpell, uint32* outSpellDuration)
{
    if (ViscidusBlocksSpell(this, spellId, target) || FankrissBlocksAoe(this, spellId) ||
        PatchwerkOpeningBlocksSpell(this, spellId, target) || CharmedAllyBlocksSpell(this, spellId, target))
        return false;

    if (!spellId)
        return false;

    if (!target)
        target = bot;

    // Catches both "no target given" (defaulted to self above) and "current target"
    // having already resolved to the bot's own Unit* before CastSpell was ever called -
    // the latter sailed past the old !target-only check with a perfectly valid non-null
    // pointer that just happened to be self, so a harmful spell like Fireball could still
    // land on the caster.
    if (target == bot)
    {
        SpellInfo const* fallbackSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
        if (fallbackSpellInfo && CheckSpellTargetAlignment(fallbackSpellInfo, bot) != SPELL_CAST_OK)
        {
            sLog.outDetail("PlayerbotAI::CastSpell: %s target resolved to self for harmful spell %u - refusing to self-cast", bot->GetName().c_str(), spellId);
            botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=self-harmful-refused", spellId, target->GetGUID().ToString().c_str());
            return false;
        }
    }

    // A cure picked a moment ago can strip a protected aura the target gained since the action was chosen, and the
    // core resolves the type of a Cure cast at random, so the hold is judged again here, at the last gate.
    if (DispelCastBlocked(this, target, spellId))
    {
        botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=dispel-hold", spellId, target->GetGUID().ToString().c_str());
        return false;
    }

    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellId))
    {
        // M1 trail: pet-owned ability leaves the unit-cast path here; the
        // pet overload owns the actual attempt/result from this point.
        botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=pet-redirect", spellId, target->GetGUID().ToString().c_str());
        return CastPetSpell(spellId, target);
    }

    // Spell::prepare() refuses a second non-melee cast while one is still running, and that is
    // where SPELL_FAILED_SPELL_IN_PROGRESS comes from. CanCastSpell() mirrors the gate for every
    // caller that asks before casting (CastSpellAction::isPossible and the cast triggers), but the
    // loot chain calls this overload directly: OpenLootAction::DoLoot starts Skinning / Herb
    // Gathering / Mining and the opening spells from its own action. While the 2s gather cast ran,
    // "can loot" stayed true - the loot target is still valid until the cast completes and the
    // corpse is skinned - so the chain re-issued the cast every tick and the server refused each
    // one. Live: 545 of the 750 SPELL_IN_PROGRESS refusals in a 47-minute window were Skinning,
    // plus the herb/ore/opening spells of the same path. Same expression as prepare(): a channeled
    // or auto-repeat spell does not count as "in progress".
    if (bot->IsNonMeleeSpellCast(false, true, true) ||
        TortoiseBots::RemoteCommander::RitualHolds().Holds(tbhost::GuidKey(bot->GetGUID())))
    {
        botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=cast-in-progress", spellId, target->GetGUID().ToString().c_str());
        NoteCastCheckFail(SPELL_FAILED_SPELL_IN_PROGRESS);
        return false;
    }

    aiObjectContext->GetValue<LastMovement&>("last movement")->Get().Set(NULL);
    aiObjectContext->GetValue<time_t>("stay time")->Set(0);

    MotionMaster &mm = *bot->GetMotionMaster();

    if (bot->IsFlying() || bot->IsInFlight())
    {
        botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=flying", spellId, target->GetGUID().ToString().c_str());
        return false;
    }

	//bot->ClearUnitState(UNIT_STAT_CHASE);
	//bot->ClearUnitState(UNIT_STAT_FOLLOW);

	bool failWithDelay = false;
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
    {
        bot->SetStandState(UNIT_STAND_STATE_STAND);
        failWithDelay = true;
    }

	ObjectGuid oldSel = bot->GetTarget();
	bot->SetSelection(target->GetGUID());

    WorldObject* faceTo = target;
    // A self-cast (Evocation, Combustion, Ice Block, ...) needs no facing; a bot is never "in
    // front" of itself, so the check below deferred every self-cast while the bot moved.
    if (target != bot && !sServerFacade.isInFront(bot, faceTo, sPlayerbotAIConfig.sightDistance, CAST_ANGLE_IN_FRONT))
    {
        sServerFacade.SetFacingTo(bot, faceTo);
        // ServerFacade::SetFacingTo only turns instantly (Unit::SetOrientation) while the bot
        // is stationary; while moving it's a spline-based turn that takes real time to finish,
        // which is what this GCD-delay-and-retry was guarding against. For a stationary bot
        // the facing was just corrected synchronously above, so proceed with this same cast
        // attempt instead of deferring - deferring here against a moving target (wandering
        // wildlife, etc.) meant the target had already drifted again by the retry, so the bot
        // never actually caught up and stayed stuck failing to cast indefinitely.
        if (!HasRealPlayerMaster() && !bot->IsStopped())
            failWithDelay = true;
    }

    if (failWithDelay)
    {
        if(waitForSpell)
        {
            SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
        }

        if(outSpellDuration)
        {
            *outSpellDuration = sPlayerbotAIConfig.globalCoolDown;
        }

        botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=stand-or-facing-delay stand=%u stopped=%u realMaster=%u motion=%u", spellId, target->GetGUID().ToString().c_str(),
            (uint32)bot->GetStandState(), (uint32)bot->IsStopped(), (uint32)HasRealPlayerMaster(), (uint32)mm.GetCurrentMovementGeneratorType());
        return false;
    }

    SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    Spell *spell = new Spell(bot, pSpellInfo, TRIGGERED_NONE);

    SpellCastTargets targets;
    if ((pSpellInfo->Targets & TARGET_FLAG_ITEM) || spellId == 1804)
    {
        // Crash guard (core SIGSEGV in Spell::cast via SpellEvent::Execute):
        // the core keeps a raw m_CastItem pointer with no lifetime check. If
        // the item left the bot's inventory between pick and cast (sold,
        // consumed, moved by another tick), the core dereferences a dangling
        // pointer. Validate ownership here; on mismatch cast without the item
        // instead of crashing. The core has no such check, so this stays.
        Item* castItem = itemTarget ? itemTarget : aiObjectContext->GetValue<Item*>("item for spell", spellId)->Get();
        if (castItem && bot->GetItemByGuid(castItem->GetGUID()) != castItem)
            castItem = nullptr;
        // "item for spell" is the spell's item target (weapon imbues), not
        // its cast item: as a cast item the imbue failed with ITEM_GONE every
        // time. An explicit itemTarget keeps the cast-item meaning (custom
        // casts from bag items).
        if (!itemTarget && (pSpellInfo->Targets & TARGET_FLAG_ITEM))
        {
            targets.SetItemTarget(castItem);
            castItem = nullptr;
        }
        spell->m_CastItem = castItem;
        targets.SetItemTarget(spell->m_targets.GetItemTarget());

        if (bot->GetTradeData())
        {
            bot->GetTradeData()->SetSpell(spellId);
			delete spell;
            return true;
        }
    }
    else if (pSpellInfo->Targets & TARGET_FLAG_DEST_LOCATION)
    {
        WorldPosition aoe = aiObjectContext->GetValue<WorldPosition>("aoe position")->Get();
        if (aoe.x != 0)
            targets.SetDst(aoe.x, aoe.y, aoe.z, 0.0f);
        else if (target && target->GetGUID() != bot->GetGUID())
            targets.SetDst(target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), 0.0f);
    }
    else if (pSpellInfo->Targets & TARGET_FLAG_SOURCE_LOCATION)
    {
        targets.SetDst(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), 0.0f);
    }
    else
    {
        targets.SetUnitTarget(target);
    }

    if (spellId == 1953) // simulate blink coordinates
    {
        float angle = bot->GetOrientation();
        float distance = 20.0f;
        float fx = bot->GetPositionX() + cos(angle) * distance;
        float fy = bot->GetPositionY() + sin(angle) * distance;
        float fz = bot->GetPositionZ();

        bot->UpdateAllowedPositionZ(fx, fy, fz);
        targets.SetDst(fx, fy, fz, 0.0f);
    }

    if (!pSpellInfo->GetEffects().empty() &&
        (pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_OPEN_LOCK ||
         pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_SKINNING))
    {
        LootObject loot = *aiObjectContext->GetValue<LootObject>("loot target");
        GameObject* go = GetGameObject(loot.guid);
        if (go && sServerFacade.isSpawned(go))
        {
            targets.SetGOTarget(go);
            faceTo = go;
        }
        else
        {
            Unit* creature = GetUnit(loot.guid);
            if (creature)
            {
                targets.SetUnitTarget(creature);
                faceTo = creature;
            }
        }
    }

    // Fail the cast if the bot is moving and the spell is a casting/channeled spell
    // (#903: CastStartBlockedByMove - the probe above already refused this
    // case, this is the direct-call backstop for callers that skip it).
    if (ai::CastStartBlockedByMove(sServerFacade.isMoving(bot), false,
        (pSpellInfo->CalcCastTime(spell) > 0) || (pSpellInfo->IsChanneled() && (pSpellInfo->GetDuration() > 0))))
    {
        // always fail when jumping
        if (IsJumping() || bot->IsFalling())
        {
            spell->cancel();
            botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=moving-jump-fall", spellId, target->GetGUID().ToString().c_str());
            NoteCastCheckFail(SPELL_FAILED_MOVING);
            return false;
        }

        StopMoving();

        // fail if not with real player to avoid movement glitches
        if (!HasActivePlayerMaster())
        {
            if (waitForSpell)
            {
                SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
            }

            spell->cancel();
            botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=moving-no-master", spellId, target->GetGUID().ToString().c_str());
            NoteCastCheckFail(SPELL_FAILED_MOVING);
            return false;
        }
    }

    // A summon-object slot this bot does not own is stale: effect 104 is the only one that reaches slot 0.
    if (pSpellInfo->HasEffect(SPELL_EFFECT_SUMMON_OBJECT_SLOT1))
    {
        ObjectGuid& slot = bot->m_ObjectSlot[0];
        if (!slot.IsEmpty())
        {
            GameObject* obj = bot->GetMap()->GetGameObject(slot);
            if (obj && obj->GetOwnerGUID() != bot->GetGUID())
                slot.Clear();
        }
    }

    // M1 trail: attempt plus native preparation result. PREPARE ok means the
    // core accepted the cast, not that effects landed — no module-visible
    // completion signal exists yet (see M1 findings in docs/migration).
    botdiag::BotActionLog::LogCastStart(this, spellId, target->GetGUID(), (uint32)pSpellInfo->CalcCastTime(spell));
    SpellCastResult spellSuccess = spell->prepare(targets);
    // ClassicAutoShot: the first Shoot prepare answers DONT_REPORT from the
    // wind-up gate but has already installed the repeat and started its
    // 500 ms wind-up; _UpdateAutoRepeatSpell fires the shot from there.
    bool const wandShootQueued =
        ai::WandShootStartAccepted(spellId, HasUsableWand(bot), pSpellInfo->IsAutoRepeatRangedSpell(),
            spellSuccess == SPELL_FAILED_DONT_REPORT) &&
        bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL) &&
        bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL)->m_spellInfo &&
        bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL)->m_spellInfo->Id == spellId;
    botdiag::BotActionLog::LogCastResult(this, spellId, wandShootQueued ? SPELL_CAST_OK : spellSuccess, "PREPARE");

    if (!pSpellInfo->GetEffects().empty() &&
        (pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_OPEN_LOCK ||
         pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_SKINNING))
    {
        if (!spell->m_targets.GetItemTarget())
        {
            LootObject loot = *aiObjectContext->GetValue<LootObject>("loot target");
            if (!loot.IsLootPossible(bot))
            {
                spell->cancel();
                botdiag::BotActionLog::Write(this, "CAST_GATE", "spell=%u targetGuid=%s reason=loot-impossible", spellId, target->GetGUID().ToString().c_str());
                //delete spell;
                return false;
            }
        }
    }

    if (spellSuccess != SPELL_CAST_OK && !wandShootQueued)
    {
        // The core's own refusal, kept for the caller (the remote commander's open order).
        NoteCastCheckFail(spellSuccess);
        return false;
    }
    // The queued first Shoot skipped TriggerGlobalCooldown in prepare; the
    // repeat's shots ignore the GCD anyway.
    if (!wandShootQueued)
        NoteSpellGlobalCooldown(pSpellInfo);
    if (sPlayerbotAIConfig.castEvents)
        NoteCastEvent(pSpellInfo, target);
    if (sPlayerbotAIConfig.reactionMetrics)
        NoteReactionMetricCast(pSpellInfo, std::max<int32>(int32(pSpellInfo->CalcCastTime(spell)),
            (pSpellInfo->IsChanneled() && pSpellInfo->GetDuration() > 0) ? pSpellInfo->GetDuration() : 0));

    PlayAttackEmote(6);

    if(waitForSpell)
    {
        WaitForSpellCast(spell);
    }

    if(outSpellDuration)
    {
        *outSpellDuration = GetSpellCastDuration(spell);
    }

    if (spell->GetCastTime() || (pSpellInfo->IsChanneled() && pSpellInfo->GetDuration() > 0))
        aiObjectContext->GetValue<LastSpellCast&>("last spell cast")->Get().Set(spellId, target->GetGUID(), time(0));

    aiObjectContext->GetValue<ai::PositionMap&>("position")->Get()["random"].Reset();

    if (!oldSel.IsEmpty())
        bot->SetSelection(oldSel);

    if (HasStrategy("debug spell", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Casting " <<ChatHelper::formatSpell(pSpellInfo);
        TellPlayerNoFacing(GetMaster() ? GetMaster() : bot, out);
    }

    return true;
}

bool PlayerbotAI::CastSpell(uint32 spellId, GameObject* goTarget, Item* itemTarget, bool waitForSpell, uint32* outSpellDuration)
{
    if (FankrissBlocksAoe(this, spellId) || PatchwerkOpeningBlocksSpell(this, spellId, nullptr) ||
        CharmedAllyBlocksSpell(this, spellId, nullptr))
        return false;

    if (!spellId)
        return false;

    aiObjectContext->GetValue<LastMovement&>("last movement")->Get().Set(NULL);
    aiObjectContext->GetValue<time_t>("stay time")->Set(0);

    MotionMaster& mm = *bot->GetMotionMaster();

    if (bot->IsFlying() || bot->IsInFlight())
        return false;

    //bot->ClearUnitState(UNIT_STAT_CHASE);
    //bot->ClearUnitState(UNIT_STAT_FOLLOW);

    bool failWithDelay = false;
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
    {
        bot->SetStandState(UNIT_STAND_STATE_STAND);
        failWithDelay = true;
    }

    WorldObject* faceTo = goTarget;
    if (!sServerFacade.isInFront(bot, faceTo, sPlayerbotAIConfig.sightDistance, CAST_ANGLE_IN_FRONT))
    {
        sServerFacade.SetFacingTo(bot, faceTo);
        //failWithDelay = true;
    }

    if (failWithDelay)
    {
        if (waitForSpell)
        {
            SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
        }

        if (outSpellDuration)
        {
            *outSpellDuration = sPlayerbotAIConfig.globalCoolDown;
        }

        return false;
    }

    SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    Spell* spell = new Spell(bot, pSpellInfo, TRIGGERED_NONE);

    SpellCastTargets targets;
    if (pSpellInfo->Targets & TARGET_FLAG_DEST_LOCATION)
    {
        WorldPosition aoe = aiObjectContext->GetValue<WorldPosition>("aoe position")->Get();
        if (aoe.x != 0)
            targets.SetDst(aoe.x, aoe.y, aoe.z, 0.0f);
        else if (goTarget && goTarget->GetGUID() != bot->GetGUID())
            targets.SetDst(goTarget->GetPositionX(), goTarget->GetPositionY(), goTarget->GetPositionZ(), 0.0f);
    }
    else if (pSpellInfo->Targets & TARGET_FLAG_SOURCE_LOCATION)
    {
        targets.SetDst(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), 0.0f);
    }

    spell->m_targets.SetGOTarget(goTarget);
    spell->m_CastItem = itemTarget ? itemTarget : aiObjectContext->GetValue<Item*>("item for spell", spellId)->Get();
    targets.SetItemTarget(spell->m_targets.GetItemTarget());

    if (goTarget->GetGoType() == GAMEOBJECT_TYPE_CHEST)
    {
        auto context = GetAiObjectContext();
        AI_VALUE(LootObjectStack*, "available loot")->Add(goTarget->GetGUID());
    }

    if (spellId == 1953) // simulate blink coordinates
    {
        float angle = bot->GetOrientation();
        float distance = 20.0f;
        float fx = bot->GetPositionX() + cos(angle) * distance;
        float fy = bot->GetPositionY() + sin(angle) * distance;
        float fz = bot->GetPositionZ();

        bot->UpdateAllowedPositionZ(fx, fy, fz);
        targets.SetDst(fx, fy, fz, 0.0f);
    }

    // Fail the cast if the bot is moving and the spell is a casting/channeled spell.
    // A server spline still in flight counts as moving although the movement flags
    // are clear (MotionMaster::Clear leaves it running): the Opening cast of a
    // chest broke after 0.2 s on the bot's own last 0.9 yd.
    if ((sServerFacade.isMoving(bot) || !bot->movespline->Finalized()) && ((pSpellInfo->CalcCastTime(spell) > 0) || (pSpellInfo->IsChanneled() && (pSpellInfo->GetDuration() > 0))))
    {
        // always fail when jumping
        if (IsJumping() || bot->IsFalling())
        {
            spell->cancel();
            return false;
        }

        StopMoving();

        // fail if not with real player to avoid movement glitches
        if (!HasActivePlayerMaster())
        {
            if (waitForSpell)
            {
                SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
            }

            spell->cancel();
            return false;
        }
    }

    botdiag::BotActionLog::LogCastStart(this, spellId, goTarget->GetGUID(), (uint32)pSpellInfo->CalcCastTime(spell));
    SpellCastResult spellSuccess = spell->prepare(targets);
    botdiag::BotActionLog::LogCastResult(this, spellId, spellSuccess, "PREPARE-go");
    if (spellSuccess != SPELL_CAST_OK)
        return false;
    NoteSpellGlobalCooldown(pSpellInfo);
    if (sPlayerbotAIConfig.castEvents)
        NoteCastEvent(pSpellInfo, nullptr);
    if (sPlayerbotAIConfig.reactionMetrics)
        NoteReactionMetricCast(pSpellInfo, std::max<int32>(int32(pSpellInfo->CalcCastTime(spell)),
            (pSpellInfo->IsChanneled() && pSpellInfo->GetDuration() > 0) ? pSpellInfo->GetDuration() : 0));

    PlayAttackEmote(6);

    if (waitForSpell)
    {
        WaitForSpellCast(spell);
    }

    if (outSpellDuration)
    {
        *outSpellDuration = GetSpellCastDuration(spell);
    }

    if (spell->GetCastTime() || (pSpellInfo->IsChanneled() && pSpellInfo->GetDuration() > 0))
        aiObjectContext->GetValue<LastSpellCast&>("last spell cast")->Get().Set(spellId, goTarget->GetGUID(), time(0));

    aiObjectContext->GetValue<ai::PositionMap&>("position")->Get()["random"].Reset();

    if (HasStrategy("debug spell", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Casting " << ChatHelper::formatSpell(pSpellInfo);
        TellPlayerNoFacing(GetMaster() ? GetMaster() : bot, out);
    }

    return true;
}

bool PlayerbotAI::CastSpell(uint32 spellId, float x, float y, float z, Item* itemTarget, bool waitForSpell, uint32* outSpellDuration)
{
    if (FankrissBlocksAoe(this, spellId) || PatchwerkOpeningBlocksSpell(this, spellId, nullptr) ||
        CharmedAllyBlocksAreaSpell(this, spellId, x, y, z))
        return false;

    if (!spellId)
        return false;

    Pet* pet = bot->GetPet();
    if (pet && pet->HasSpell(spellId))
    {
        return CastPetSpell(spellId, nullptr);
    }

    aiObjectContext->GetValue<LastMovement&>("last movement")->Get().Set(NULL);
    aiObjectContext->GetValue<time_t>("stay time")->Set(0);

    MotionMaster& mm = *bot->GetMotionMaster();

    if (bot->IsFlying() || bot->IsInFlight())
        return false;

    bot->ClearUnitState(UNIT_STATE_CHASE);
    bot->ClearUnitState(UNIT_STATE_FOLLOW);

    bool failWithDelay = false;
    if (bot->GetStandState() != UNIT_STAND_STATE_STAND)
    {
        bot->SetStandState(UNIT_STAND_STATE_STAND);
        failWithDelay = true;
    }

    ObjectGuid oldSel = bot->GetTarget();

    if (!sServerFacade.isMoving(bot)) sServerFacade.SetFacingTo(bot, std::atan2(y - bot->GetPositionY(), x - bot->GetPositionX()));

    if (failWithDelay)
    {
        if (waitForSpell)
        {
            SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
        }

        if (outSpellDuration)
        {
            *outSpellDuration = sPlayerbotAIConfig.globalCoolDown;
        }

        return false;
    }

    SpellInfo const* pSpellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    Spell* spell = new Spell(bot, pSpellInfo, TRIGGERED_NONE);

    SpellCastTargets targets;
    if ((pSpellInfo->Targets & TARGET_FLAG_ITEM) || spellId == 1804)
    {
        spell->m_CastItem = itemTarget ? itemTarget : aiObjectContext->GetValue<Item*>("item for spell", spellId)->Get();
        targets.SetItemTarget(spell->m_targets.GetItemTarget());

        if (bot->GetTradeData())
        {
            bot->GetTradeData()->SetSpell(spellId);
            delete spell;
            return true;
        }
    }
    else if (pSpellInfo->Targets & TARGET_FLAG_DEST_LOCATION)
    {
        WorldPosition aoe = aiObjectContext->GetValue<WorldPosition>("aoe position")->Get();
        targets.SetDst(x, y, z, 0.0f);
    }
    else if (pSpellInfo->Targets & TARGET_FLAG_SOURCE_LOCATION)
    {
        targets.SetDst(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), 0.0f);
    }
    else
    {
        return false;
    }

    if (!pSpellInfo->GetEffects().empty() &&
        (pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_OPEN_LOCK ||
         pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_SKINNING))
    {
        return false;
    }

    // Fail the cast if the bot is moving and the spell is a casting/channeled spell
    if (sServerFacade.isMoving(bot) && ((pSpellInfo->CalcCastTime(spell) > 0) || (pSpellInfo->IsChanneled() && (pSpellInfo->GetDuration() > 0))))
    {
        // always fail when jumping
        if (IsJumping() || bot->IsFalling())
        {
            spell->cancel();
            return false;
        }

        StopMoving();

        // fail if not with real player to avoid movement glitches
        if (!HasActivePlayerMaster())
        {
            if (waitForSpell)
            {
                SetAIInternalUpdateDelay(sPlayerbotAIConfig.globalCoolDown);
            }

            spell->cancel();
            return false;
        }
    }
    // M3 outcome contract: a rejected ground cast is a failed action, matching
    // the unit/GO overloads. Callers (CastCustomSpellAction) fall through to
    // their fallbacks instead of announcing a phantom cast.
    botdiag::BotActionLog::LogCastStart(this, spellId, bot->GetGUID(), (uint32)pSpellInfo->CalcCastTime(spell));
    SpellCastResult coordPrep = spell->prepare(targets);
    botdiag::BotActionLog::LogCastResult(this, spellId, coordPrep, "PREPARE-coord");
    if (coordPrep != SPELL_CAST_OK)
        return false;
    NoteSpellGlobalCooldown(pSpellInfo);
    if (sPlayerbotAIConfig.castEvents)
        NoteCastEvent(pSpellInfo, nullptr);
    if (sPlayerbotAIConfig.reactionMetrics)
        NoteReactionMetricCast(pSpellInfo, std::max<int32>(int32(pSpellInfo->CalcCastTime(spell)),
            (pSpellInfo->IsChanneled() && pSpellInfo->GetDuration() > 0) ? pSpellInfo->GetDuration() : 0));

    if (!pSpellInfo->GetEffects().empty() &&
        (pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_OPEN_LOCK ||
         pSpellInfo->GetEffects()[0].Effect == SPELL_EFFECT_SKINNING))
    {
        if (!spell->m_targets.GetItemTarget())
        {
            LootObject loot = *aiObjectContext->GetValue<LootObject>("loot target");
            if (!loot.IsLootPossible(bot))
            {
                spell->cancel();
                //delete spell;
                return false;
            }
        }
    }

    if (waitForSpell)
    {
        WaitForSpellCast(spell);
    }

    if (outSpellDuration)
    {
        *outSpellDuration = GetSpellCastDuration(spell);
    }

    aiObjectContext->GetValue<LastSpellCast&>("last spell cast")->Get().Set(spellId, bot->GetGUID(), time(0));
    aiObjectContext->GetValue<ai::PositionMap&>("position")->Get()["random"].Reset();

    if (!oldSel.IsEmpty())
        bot->SetSelection(oldSel);

    if (HasStrategy("debug spell", BotState::BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "Casting " << ChatHelper::formatSpell(pSpellInfo);
        TellPlayerNoFacing(GetMaster() ? GetMaster() : bot, out);
    }

    return true;
}

bool PlayerbotAI::CastPetSpell(uint32 spellId, Unit* target)
{
    if (ViscidusBlocksSpell(this, spellId, target) || FankrissBlocksAoe(this, spellId) ||
        PatchwerkOpeningBlocksSpell(this, spellId, target) || CharmedAllyBlocksSpell(this, spellId, target))
        return false;

    Pet* pet = bot->GetPet();
    if (pet && spellId && pet->HasSpell(spellId))
    {
        auto IsAutocastActive = [&pet, &spellId]() -> bool
        {
            for (AutoSpellList::iterator i = pet->m_autospells.begin(); i != pet->m_autospells.end(); ++i)
            {
                if (*i == spellId)
                {
                    return true;
                }
            }

            return false;
        };

        // Send pet spell action packet
        uint8 flag = ACT_PASSIVE;
        if (TbSpellHelpers::IsAutocastable(spellId))
        {
            flag = IsAutocastActive() ? ACT_ENABLED : ACT_DISABLED;
        }

        uint32 command = (flag << 24) | spellId;

        WorldPackets::Pet::PetAction packet{ WorldPacket(CMSG_PET_ACTION) };
        packet.PetGUID = pet->GetGUID();
        packet.Action = command;
        packet.TargetGUID = target ? target->GetGUID() : ObjectGuid();
        bot->GetSession()->HandlePetAction(packet);
        return true;
    }

    return false;
}

void PlayerbotAI::WaitForSpellCast(Spell *spell)
{
    SetAIInternalUpdateDelay(GetSpellCastDuration(spell));
    channelWaitSpellId = (spell && spell->m_spellInfo && spell->m_spellInfo->IsChanneled()) ? spell->m_spellInfo->Id : 0;
}

void PlayerbotAI::InterruptSpell(bool withMeleeAndAuto, const char* site, float movedYd)
{
    for (int type = CURRENT_MELEE_SPELL; type < CURRENT_CHANNELED_SPELL; type++)
    {
        if (!withMeleeAndAuto)
        {
            if (type == CURRENT_MELEE_SPELL || type == CURRENT_AUTOREPEAT_SPELL)
                continue;
        }
        Spell* currentSpell = bot->GetCurrentSpell((CurrentSpellTypes)type);
        if (currentSpell && currentSpell->m_spellInfo && (currentSpell->m_spellInfo->InterruptFlags.AsUnderlyingType() & SPELL_INTERRUPT_FLAG_INTERRUPT))
        {
            // The CastCancel row: this is the one choke point every ai->InterruptSpell() caller's cancel goes through
            // (the reaction engine, movement, target picks), so a cast lost here is named even when the caller is not.
            // The slot is the one about to be interrupted, never whichever cast happens to be live first.
            LogCastCancel(this, site ? site : "ai", (CurrentSpellTypes)type, movedYd);
            bot->InterruptSpell((CurrentSpellTypes)type);
            SpellInterrupted(currentSpell->m_spellInfo->Id);
        }
    }
}

bool PlayerbotAI::InterruptMoveBreakingChannel(const char* site, float movedYd)
{
    Spell* channel = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
    if (!channel || !channel->m_spellInfo || !channel->m_spellInfo->HasChannelInterruptFlag(SpellAuraInterruptFlags::Moving))
        return false;

    LogCastCancel(this, site ? site : "move", CURRENT_CHANNELED_SPELL, movedYd);
    uint32 const spellId = channel->m_spellInfo->Id;
    bot->InterruptSpell(CURRENT_CHANNELED_SPELL);
    SpellInterrupted(spellId);
    return true;
}

bool PlayerbotAI::RemoveAura(const std::string& name)
{
    const Aura* aura = GetAura(name, bot);
    if (aura && aura->GetSpellInfo())
    {
        const uint32 spellId = aura->GetSpellInfo()->Id;
        if (spellId > 0)
        {
            bot->RemoveAurasDueToSpell(spellId);
            return true;
        }
    }

    return false;
}

bool PlayerbotAI::IsInterruptableSpellCasting(Unit* target, std::string spell, uint8 effectMask)
{
    if (!target)
        return false;
    uint32 spellid = aiObjectContext->GetValue<uint32>("spell id", spell)->Get();
    if (!spellid)
        return false;

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
    if (!spellInfo)
        return false;

    // The victim's cast, read off the core spell slots (ai/playerbot/
    // InterruptCastingPolicy.h owns the verdict): only a generic spell
    // still on its bar or channeling, or a channeled spell in flight,
    // counts. The old IsNonMeleeSpellCasted(true) probe also fired on
    // DELAYED instants (missile in flight, nothing on a bar) and the
    // autorepeat slot, so melee bosses read as "casting" and Pummel/Kick
    // fired on cooldown into thin air.
    auto ReadSlot = [target](CurrentSpellTypes type, bool channeledSlot, ai::InterruptTargetSpell& out) -> ai::InterruptTargetSpell const*
    {
        Spell* current = target->GetCurrentSpell(type);
        if (!current || !current->m_spellInfo)
            return nullptr;
        out.spell = current;
        out.channeledSlot = channeledSlot;
        out.state = current->getState() == SPELL_STATE_PREPARING ? 1 : current->getState() == SPELL_STATE_CHANNELING ? 2 : 0;
        out.castTime = current->GetCastTime();
        out.preventionType = current->m_spellInfo->PreventionType;
        out.interruptFlags = current->m_spellInfo->InterruptFlags.AsUnderlyingType();
        out.channelInterruptFlags = current->m_spellInfo->ChannelInterruptFlags.AsUnderlyingType();
        return &out;
    };
    ai::InterruptTargetSpell generic{}, channeled{};
    ai::InterruptTargetSpell const* genericSlot = ReadSlot(CURRENT_GENERIC_SPELL, false, generic);
    ai::InterruptTargetSpell const* channeledSlot = ReadSlot(CURRENT_CHANNELED_SPELL, true, channeled);

    ai::InterruptSpellInfo interrupt;
    interrupt.interruptFlags = spellInfo->InterruptFlags.AsUnderlyingType();
    interrupt.preventionType = spellInfo->PreventionType;
    bool const allowStun = sPlayerbotAIConfig.interruptAllowStun;
    if (allowStun)
    {
        // IsImmuneToSpellEffect is not enough to say a target can be stunned:
        // it reads the effect's mechanic, and Bash/Hammer of Justice carry
        // STUN as the spell's Mechanic with an empty effect mechanic. Ask the
        // spell-level check too, and read the creature's raw mask. Bosses are
        // treated as unstunnable without the bit: they are the fights where a
        // wasted 60 s stun cooldown hurts most.
        ai::InterruptStunImmunity& stunImmunity = interrupt.stunImmunity;
        stunImmunity.spellImmune = SpellImmune(target, spellInfo, false, bot);
        stunImmunity.alreadyStunned = !target->GetAuraEffectsByType(SPELL_AURA_MOD_STUN).empty();
        stunImmunity.stunDiminished = StunDiminished(target, spellInfo, false);
        if (target->IsCreature())
        {
            Creature* const creature = static_cast<Creature*>(target);
            CreatureTemplate const* const info = creature->GetCreatureTemplate();
            CreatureImmunities const* const immunities = info ? SpellMgr::GetCreatureImmunities(info->CreatureImmunitiesId) : nullptr;
            uint32 mechanicMask = 0;
            if (immunities)
                for (std::size_t mechanic = 1; mechanic < immunities->Mechanic.size() && mechanic <= 32; ++mechanic)
                    if (immunities->Mechanic[mechanic])
                        mechanicMask |= 1u << (mechanic - 1);
            stunImmunity.stunMechanicImmune = ai::StunMechanicImmune(mechanicMask);
            stunImmunity.boss = creature->isWorldBoss() ||
                ai::DungeonPlanSnapshot()->IsBossEntry(creature->GetMapId(), creature->GetEntry());
        }
    }
    for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, spellInfo->GetEffects().size()) && i < ai::InterruptSpellInfo::MAX_EFFECTS; ++i)
    {
        SpellEffectInfo const& eff = spellInfo->GetEffects()[i];
        interrupt.effect[i] = eff.Effect;
        interrupt.effectAura[i] = eff.ApplyAuraName;
        interrupt.effectImmune[i] = SpellEffectImmune(target, spellInfo, uint32(i), true, bot);
        // Intercept's stun is one level away: its charge triggers 20253, which
        // is the MOD_STUN aura. Follow the trigger once, and take the immunity
        // answer from the triggered spell's own spell and effect, so a
        // stun-immune target still refuses.
        if (allowStun && eff.Effect == SPELL_EFFECT_TRIGGER_SPELL)
        {
            SpellInfo const* triggered = sSpellMgr->GetSpellInfo(eff.TriggerSpell, DIFFICULTY_NONE);
            if (triggered && !SpellImmune(target, triggered, false, bot) &&
                !StunDiminished(target, triggered, true))
            {
                for (size_t j = 0; j < std::min<size_t>(MAX_EFFECT_INDEX, triggered->GetEffects().size()); ++j)
                {
                    SpellEffectInfo const& trigEff = triggered->GetEffects()[j];
                    if (trigEff.Effect == SPELL_EFFECT_APPLY_AURA &&
                        trigEff.ApplyAuraName == SPELL_AURA_MOD_STUN &&
                        !SpellEffectImmune(target, triggered, uint32(j), true, bot))
                    {
                        interrupt.effectTriggeredStun[i] = true;
                        break;
                    }
                }
            }
        }
    }
    (void)effectMask;
    return ai::ShouldInterruptTargetCasting(genericSlot, channeledSlot, interrupt, allowStun);
}

namespace
{
DispelSpellInput ToDispelSpellInput(SpellInfo const* entry)
{
    DispelSpellInput input;
    if (!entry)
        return input;
    input.spellId = entry->Id;
    input.dispelType = entry->Dispel;
    input.isPositive = entry->IsPositive();
    size_t const count = std::min<size_t>(MAX_EFFECT_INDEX, entry->GetEffects().size());
    input.effects.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        SpellEffectInfo const& src = entry->GetEffects()[i];
        DispelSpellEffectInput eff;
        eff.effect = src.Effect;
        eff.auraName = src.ApplyAuraName;
        eff.triggerSpellId = src.TriggerSpell;
        eff.implicitTargetA = src.TargetA.GetTarget();
        eff.implicitTargetB = src.TargetB.GetTarget();
        eff.radiusIndex = src.TargetARadiusEntry ? src.TargetARadiusEntry->ID : 0;
        input.effects.push_back(eff);
    }
    return input;
}
}

bool PlayerbotAI::IsSpreadingAura(SpellInfo const* entry)
{
    if (!entry)
        return false;

    static std::shared_mutex sCacheMutex;
    static std::unordered_map<uint32, bool> sSpreadingCache;

    {
        std::shared_lock<std::shared_mutex> lock(sCacheMutex);
        auto it = sSpreadingCache.find(entry->Id);
        if (it != sSpreadingCache.end())
            return it->second;
    }

    DispelSpellInput const input = ToDispelSpellInput(entry);
    bool const spreading = IsSpreadingAuraSpell(input, [](std::uint32_t trigId, DispelSpellInput& out) -> bool {
        SpellInfo const* trigEntry = sSpellMgr->GetSpellInfo(trigId, DIFFICULTY_NONE);
        if (!trigEntry)
            return false;
        out = ToDispelSpellInput(trigEntry);
        return true;
    });

    std::unique_lock<std::shared_mutex> lock(sCacheMutex);
    sSpreadingCache[entry->Id] = spreading;
    return spreading;
}

bool PlayerbotAI::HasAuraToDispel(Unit* target, uint32 dispelType, const DispelOverride* override)
{
    return HasAuraToDispel(target, dispelType, override, nullptr);
}

bool PlayerbotAI::HasAuraToDispel(Unit* target, uint32 dispelType, const DispelOverride* override, bool* outHasSpreading)
{
    if (outHasSpreading)
        *outHasSpreading = false;

    bool found = false;
    bool isFriend = sServerFacade.IsFriendlyTo(bot, target);
	for (uint32 type = SPELL_AURA_NONE; type < TOTAL_AURAS; ++type)
	{
		for (AuraEffect const* effect : target->GetAuraEffectsByType((AuraType)type))
		{
			const Aura* aura = effect->GetBase();
			SpellInfo const* entry = aura->GetSpellInfo();
			if (!entry)
				continue;
			uint32 spellId = entry->Id;

			bool isPositiveSpell = entry->IsPositive();
			if (isPositiveSpell && isFriend)
				continue;

			if (!isPositiveSpell && !isFriend)
				continue;

			if (!canDispel(entry, dispelType, override))
				continue;

			bool const isSpreading = isFriend && IsSpreadingAura(entry);
			bool isDangerous = false;
			if (isFriend && !isSpreading)
			{
				DispelDebuffInput debuff;
				debuff.mechanic = entry->Mechanic;
				debuff.allMechanicMask = uint32(entry->GetAllEffectsMechanicMask() >> 1);
				for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, entry->GetEffects().size()); ++i)
				{
					SpellEffectInfo const& eff = entry->GetEffects()[i];
					if (eff.ApplyAuraName)
						debuff.effects.push_back({ eff.ApplyAuraName, TbSpellHelpers::EffectSimpleValue(entry, uint32(i)) });
				}
				isDangerous = IsDangerousDispelDebuff(debuff);
			}

			DispelWorthInput worth;
			worth.isFriendlyTarget = isFriend;
			worth.isDangerous = isDangerous;
			worth.isSpreading = isSpreading;
			worth.remainingDurationMs = aura->GetDuration();
			worth.minDurationMs = sPlayerbotAIConfig.dispelAuraDuration;
			worth.casterHasMana = bot->GetMaxPower(POWER_MANA) > 0;
			worth.casterManaPct = worth.casterHasMana ? GetManaPercent(*bot) : 100;
			worth.minManaPct = static_cast<uint8>(std::min<uint32>(sPlayerbotAIConfig.dispelMinMana, 100u));
			if (!IsDispelWorthMana(worth))
				continue;

			if (!outHasSpreading)
				return true;

			found = true;
			if (isSpreading)
			{
				*outHasSpreading = true;
				return true;
			}
		}
	}
	return found;
}

#ifndef WIN32
inline int strcmpi(const char* s1, const char* s2)
{
    for (; *s1 && *s2 && (toupper(*s1) == toupper(*s2)); ++s1, ++s2);
    return *s1 - *s2;
}
#endif

bool PlayerbotAI::IsNeverDispelSpell(uint32 spellId)
{
    return IsNeverDispelSpellId(spellId);
}

bool PlayerbotAI::canDispel(SpellInfo const* entry, uint32 dispelType, const DispelOverride* override)
{
    if (!entry || entry->Dispel != dispelType)
        return false;

    // A dispel_priority verdict may release a hard never-dispel aura (a `clear` row with the carrier clear) or veto one
    // the hard list allows. Without an override the hard list alone decides, exactly as before the rows.
    if (override)
    {
        if (DispelOverrideContains(override->deny, entry->Id))
            return false;
        if (IsNeverDispelSpell(entry->Id) && !DispelOverrideContains(override->allow, entry->Id))
            return false;
    }
    else if (IsNeverDispelSpell(entry->Id))
        return false;

    char const* spellName = TbSpellHelpers::SpellName(entry);
    return !*spellName ||
        (strcmpi(spellName, "demon skin") &&
        strcmpi(spellName, "mage armor") &&
        strcmpi(spellName, "frost armor") &&
        strcmpi(spellName, "wavering will") &&
        strcmpi(spellName, "chilled") &&
        strcmpi(spellName, "mana tap") &&
        strcmpi(spellName, "ice armor"));
}

bool PlayerbotAI::IsHealSpell(SpellInfo const* spell)
{
    // The icon-id test for Holy Light/Flash of Light has no source on this core.
    if (!spell)
        return false;

    for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, spell->GetEffects().size()); ++i)
    {
        SpellEffectInfo const& eff = spell->GetEffects()[i];
        switch (eff.Effect)
        {
            case SPELL_EFFECT_HEAL:
            case SPELL_EFFECT_HEAL_MAX_HEALTH:
                return true;
            case SPELL_EFFECT_APPLY_AURA:
            case SPELL_EFFECT_APPLY_AREA_AURA_FRIEND:
            case SPELL_EFFECT_APPLY_AREA_AURA_PARTY:
            case SPELL_EFFECT_APPLY_AREA_AURA_PET:
            {
                switch (eff.ApplyAuraName)
                {
                    case SPELL_AURA_PERIODIC_HEAL:
                        return true;
                }
                break;
            }
        }
    }
    return false;
}

bool PlayerbotAI::IsMiningNode(const GameObject* go)
{
    if (go)
    {
        const GameObjectTemplate* goInfo = go->GetGOInfo();
        if (goInfo)
        {
            const LockEntry* lockInfo = sLockStore.LookupEntry(goInfo->GetLockId());
            if (lockInfo)
            {
                for (int i = 0; i < 8; ++i)
                {
                    if (lockInfo->Type[i] == LOCK_KEY_SKILL)
                    {
                        const uint32 skillId = SkillByLockType(LockType(lockInfo->Index[i]));
                        if (skillId == SKILL_MINING)
                        {
                            return true;
                        }
                    }
                }
            }
        }
    }

    return false;
}

bool PlayerbotAI::IsHerb(const GameObject* go)
{
    if (go)
    {
        const GameObjectTemplate* goInfo = go->GetGOInfo();
        if (goInfo)
        {
            const LockEntry* lockInfo = sLockStore.LookupEntry(goInfo->GetLockId());
            if (lockInfo)
            {
                for (int i = 0; i < 8; ++i)
                {
                    if (lockInfo->Type[i] == LOCK_KEY_SKILL)
                    {
                        const uint32 skillId = SkillByLockType(LockType(lockInfo->Index[i]));
                        if (skillId == SKILL_HERBALISM)
                        {
                            return true;
                        }
                    }
                }
            }
        }
    }

    return false;
}

bool PlayerbotAI::HasSpellItems(uint32 spellId, const Item* castItem) const
{
    SpellInfo const* spellEntry = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (spellEntry)
    {
        if (HasCheat(BotCheatMask::item))
        {
            return true;
        }
        else
        {
            if (!false)
            {
                for (uint32 i = 0; i < MAX_SPELL_REAGENTS; ++i)
                {
                    if (spellEntry->Reagent[i] <= 0 || spellEntry->ReagentCount[i] <= 0)
                    {
                        continue;
                    }

                    uint32 itemid = uint32(spellEntry->Reagent[i]);
                    uint32 itemcount = uint32(spellEntry->ReagentCount[i]);

                    // if CastItem is also spell reagent
                    if (castItem && castItem->GetEntry() == itemid)
                    {
                        if (!castItem->GetTemplate())
                            return false;

                        for (ItemEffectEntry const* effect : castItem->GetEffects())
                        {
                            // CastItem will be used up and does not count as reagent
                            if (effect && effect->LegacySlotIndex < tbhost::MAX_ITEM_EFFECT_SLOTS &&
                                effect->Charges < 0 && abs(castItem->GetSpellCharges(effect)) < 2)
                            {
                                ++itemcount;
                                break;
                            }
                        }
                    }

                    if (!bot->HasItemCount(itemid, itemcount))
                    {
                        return false;
                    }
                }
            }

            // check totem-item requirements (items presence in inventory)
            uint32 totems = MAX_SPELL_TOTEMS;
            for (int32 i : spellEntry->Totem)
            {
                if (i > 0)
                {
                    if (bot->HasItemCount(uint32(i), 1))
                    {
                        totems -= 1;
                    }
                }
                else
                {
                    totems -= 1;
                }
            }

            if (totems != 0)
            {
                return false;
            }
        }
    }

    return false;
}


uint32 PlayerbotAI::GetBuffedCount(Player* player, std::string spellname)
{
    Group* group = bot->GetGroup();
    uint32 bcount = 0;

    if (group)
    {
        for (Player* member : LiveGroupMembers(group))
        {
            if (!member || !member->IsInWorld() && member->GetMapId() != bot->GetMapId())
                continue;

            if (!IsInGroup_Helper(member, player, true))
                continue;

            if (HasAura(spellname, member))
                bcount++;
        }
    }
    return bcount;
}

namespace ai
{
SchoolCast SchoolSwitchCasts(PlayerbotAI* ai, Unit* target, std::string const& spellName, std::string& fallback)
{
    fallback.clear();
    if (!ai || !target || spellName.empty())
        return kSchoolCastMain;
    Player* bot = ai->GetBot();
    // The cached talent spec value, not GetPlayerSpecTab: this runs on a bot tick and the talent scan is a store walk.
    int const talentSpec = int(ai->GetTalentSpec());
    if (!TortoiseBots::school::IsMainNuke(bot, spellName.c_str(), talentSpec))
        return kSchoolCastMain;
    std::string const pick = TortoiseBots::school::PickSpellName(bot, target, talentSpec);
    bool castable = false;
    if (!pick.empty())
    {
        // "Castable now" is the ordinary cast question, asked of the picked spell: the engine's best rank of it, its power,
        // cooldown, range, reach and the target's immunity. A pick that cannot take this tick leaves the main nuke in place, so
        // the switch never costs the slot a cast (a fallback on cooldown or out of mana must not idle the bot). The probe asks
        // for its own result and neither logs nor feeds the commander's failure feed.
        SpellCastResult probe = SPELL_CAST_OK;
        castable = ai->CanCastSpell(pick, target, 0, nullptr, false, false, false, &probe);
    }
    SchoolCast const cast = CastChoice(TortoiseBots::school::MainSchoolImmune(bot, target, talentSpec), castable);
    if (cast == kSchoolCastFallback)
        fallback = pick;
    return cast;
}

bool SchoolSwitchOn()
{
    return TortoiseBots::school::Enabled();
}
}

namespace
{
// A spell that wears a stance or form: the "Cast" row for a core-applied one is a form the bot runs in, not an upkeep
// buff (a stance replaces its shape, so the aura itself is the cast).
bool AppliesShapeShiftForm(SpellInfo const* info)
{
    if (!info)
        return false;
    for (SpellEffectInfo const& effect : info->GetEffects())
        if (effect.ApplyAuraName == SPELL_AURA_MOD_SHAPESHIFT)
            return true;
    return false;
}
}

void PlayerbotAI::NoteCurrentShapeShift()
{
    if (!sPlayerbotAIConfig.castEvents)
        return;
    for (AuraEffect const* effect : bot->GetAuraEffectsByType(SPELL_AURA_MOD_SHAPESHIFT))
    {
        SpellInfo const* info = sSpellMgr->GetSpellInfo(effect->GetId(), DIFFICULTY_NONE);
        if (info)
            NoteCastEvent(info, bot);
    }
}

void PlayerbotAI::NoteCoreShapeShiftCast(SpellInfo const* info)
{
    if (!sPlayerbotAIConfig.castEvents || !AppliesShapeShiftForm(info))
        return;
    NoteCastEvent(info, bot);
}

void PlayerbotAI::NoteCastEvent(SpellInfo const* info, Unit* unitTarget)
{
    if (!info || !sPlayerbotAIConfig.hasLog("bot_events.csv"))
        return;
    // Opening a lock and skinning are interactions with an object or a corpse, not spells a spec casts.
    if (!info->GetEffects().empty() &&
        (info->GetEffects()[0].Effect == SPELL_EFFECT_OPEN_LOCK || info->GetEffects()[0].Effect == SPELL_EFFECT_SKINNING))
        return;

    castevent::CastKey key;
    key.spellId = info->Id;
    key.rank = uint8(std::min<uint32>(TortoiseBots::spells::RankOf(info->Id), 255));
    key.target = castevent::ClassifyTarget((info->Targets & TARGET_FLAG_DEST_LOCATION) != 0,
        (info->Targets & TARGET_FLAG_SOURCE_LOCATION) != 0, unitTarget != nullptr, unitTarget == bot,
        unitTarget && unitTarget != bot && bot->IsFriendlyTo(unitTarget));
    key.inCombat = bot->IsInCombat();

    // The forced role closes the open window when it changes. Role and talent tree are read once, when a window opens.
    castevent::CastWho who;
    who.forcedRole = GetForcedRole();

    std::vector<castevent::CastRow> closed;
    m_castTally.Note(key, who, uint64(time(0)), CastEventWindow(), closed, [this] {
        castevent::CastLabels labels;
        labels.role = IsTank(bot) ? castevent::Role::Tank : IsHeal(bot) ? castevent::Role::Healer : castevent::Role::Dps;
        labels.tree = AiFactory::GetKitSpecTab(bot, this);
        return labels;
    });
    WriteCastRows(closed);
}

void PlayerbotAI::TickCastEvents()
{
    if (m_castTally.Empty())
        return;
    if (!sPlayerbotAIConfig.castEvents)
    {
        m_castTally.Clear();
        return;
    }

    std::vector<castevent::CastRow> closed;
    m_castTally.Tick(uint64(time(0)), CastEventWindow(), closed);
    WriteCastRows(closed);
}

// The kit is about to be rebuilt (a respec, a role order, a new master): casts after it belong to another kit.
void PlayerbotAI::CloseCastEvents()
{
    if (m_castTally.Empty())
        return;
    std::vector<castevent::CastRow> closed;
    m_castTally.Drain(closed);
    WriteCastRows(closed);
}

uint32 PlayerbotAI::CastEventWindow() const
{
    return castevent::WindowForBot(sPlayerbotAIConfig.castEventWindowSeconds, bot->GetGUID().GetCounter());
}

void PlayerbotAI::WriteCastRows(std::vector<castevent::CastRow> const& rows)
{
    if (rows.empty())
        return;

    std::vector<std::array<std::string, 5>> lines;
    lines.reserve(rows.size());
    for (castevent::CastRow const& row : rows)
    {
        SpellInfo const* info = sSpellMgr->GetSpellInfo(row.key.spellId, DIFFICULTY_NONE);
        lines.push_back({
            info ? TbSpellHelpers::SpellName(info) : "?",
            std::to_string(row.key.spellId),
            "rank=" + std::to_string(row.key.rank) + " target=" + castevent::TargetKindName(row.key.target) +
                " combat=" + (row.key.inCombat ? "1" : "0"),
            std::string("role=") + castevent::RoleName(row.labels.role) + " spec=" +
                castevent::SpecWord(bot->GetClass(), row.labels.tree),
            "count=" + std::to_string(row.count) });
    }
    // One lock and one flush for the whole window.
    sPlayerbotAIConfig.logEventRows(this, "Cast", lines);
}

void PlayerbotAI::NoteReactionMetricCast(SpellInfo const* info, int32 castOrChannelMs)
{
    if (!info)
        return;
    uint32 const busyMs = ai::reaction::EffectiveBusyMs(
        info->StartRecoveryCategory, info->StartRecoveryTime, *bot->m_unitData->ModCastingSpeed, castOrChannelMs);
    if (!busyMs)
        return;
    ai::reaction::Role const role = IsTank(bot) ? ai::reaction::Role::Tank
        : (IsHeal(bot) ? ai::reaction::Role::Healer : ai::reaction::Role::Dps);
    m_reactionGcd.OnCastAccepted(WorldTimer::getMSTime(), bot->IsInCombat(), busyMs, role,
        ai::reaction::GlobalReactionAggregator());
}
