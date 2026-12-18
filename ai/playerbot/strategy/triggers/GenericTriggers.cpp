#include "playerbot/playerbot.h"
#include "../../../../runtime/WhyTrace.h"
#include "host/TbItemTemplateHelpers.h"
#include "playerbot/CastCancelLog.h"
#include "playerbot/strategy/actions/FankrissFocusActions.h"
#include "playerbot/RaidTankHealing.h"
#include "playerbot/strategy/actions/PatchwerkSoakerActions.h"
#include "playerbot/BoostReadinessPolicy.h"
#include "playerbot/BossTacticsMgr.h"
#include "playerbot/ThreatCapPolicy.h"
#include "playerbot/strategy/values/ThreatValues.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/GroupBuffPolicy.h"
#include "playerbot/HealerManaPolicy.h"
#include "playerbot/policy/heal/HealerRestPolicy.h"
#include "playerbot/MainTankPolicy.h"
#include "playerbot/TankAddPickupPolicy.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"
#include "playerbot/policy/combat/LoseAggroPolicy.h"
#include "playerbot/policy/combat/MeleeFacingPolicy.h"
#include "playerbot/ServerFacade.h"
#include "playerbot/policy/travel/MountFollowPolicy.h"
#include "playerbot/policy/travel/PointDangerPolicy.h"
#include "playerbot/ReadyRebuffPolicy.h"
#include "playerbot/SurvivePolicy.h"
#include "playerbot/ForceRebuffPolicy.h"
#include "GenericTriggers.h"
#include "playerbot/strategy/actions/MovementActions.h"
#include "playerbot/strategy/actions/SellAction.h"
#include "playerbot/strategy/generic/ThreatStrategy.h"
#include "playerbot/LootObjectStack.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/strategy/generic/PullStrategy.h"
#include "playerbot/strategy/values/PositionValue.h"
#include "playerbot/strategy/values/AoeValues.h"
#include "playerbot/FourHorsemenRotationPolicy.h"
#include "playerbot/strategy/actions/AttackAction.h"
#include "playerbot/strategy/actions/GenericSpellActions.h"
#include "playerbot/strategy/values/PossibleAttackTargetsValue.h"
#include "playerbot/strategy/values/PossibleTargetsValue.h"
#include "playerbot/strategy/values/HazardsValue.h"
#include "playerbot/strategy/values/NearestGameObjects.h"
#include "playerbot/strategy/actions/PositionAction.h"
#include "playerbot/AvoidAoePolicy.h"
#include "../../../../runtime/CcOrderFamily.h"
#include "../../../../runtime/CommandedGroupQuery.h"

#include <regex>

using namespace ai;

namespace
{
// Recovery rows (mana gem, mana potion, evocation, innervate) must fire at
// exactly 0 power too: that is when the bot needs them most. The shared
// "has mana" value reads CURRENT power, so it is false at 0 and would gate
// them off. A mana pool (max power) means the bot is a mana user regardless
// of the current level; rage/energy classes have no mana pool and stay out.
bool HasManaPool(Player* bot)
{
    return bot && bot->GetMaxPower(POWER_MANA) > 0;
}

// The group's main tank: ForeverCore carries the raid's main tank as a member flag, and the first slot that holds it
// is the one main tank (the flag is removed from its previous holder when it moves).
ObjectGuid MainTankGuid(Group const* group)
{
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (slot.flags & MEMBER_FLAG_MAINTANK)
            return slot.guid;
    return ObjectGuid::Empty;
}
}  // namespace

bool NoManaTrigger::IsActive()
{
    return HasManaPool(bot) && AI_VALUE2(uint8, "mana", "self target") < 5;
}

bool LowManaTrigger::IsActive()
{
    return HasManaPool(bot) && AI_VALUE2(uint8, "mana", "self target") < sPlayerbotAIConfig.lowMana;
}

bool WandLowManaTrigger::IsActive()
{
    if (!HasWandEquipped(bot) || !HasManaPool(bot))
        return false;
    bool const healer = ai->ContainsStrategy(STRATEGY_TYPE_HEAL);
    bool const wandMode = WandLowMana(true, AI_VALUE2(uint8, "mana", "self target"), healer,
        sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct);
    return WandShouldStartShoot(wandMode, true, IsWandAutoRepeatRunning(bot));
}

bool FinishWithWandTrigger::IsActive()
{
    if (bot->GetGroup() || !HasWandEquipped(bot))
        return false;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || target == bot || !target->IsAlive())
        return false;
    bool const wandMode = FinishWithWand(true, target->GetHealth(), WandAverageDamage(bot));
    return WandShouldStartShoot(wandMode, true, IsWandAutoRepeatRunning(bot));
}

bool MediumManaTrigger::IsActive()
{
    return HasManaPool(bot) && AI_VALUE2(uint8, "mana", "self target") < sPlayerbotAIConfig.mediumMana;
}

bool HealerLowManaTrigger::IsActive()
{
    // Pure donor check (HealthTriggers.cpp:25-32): the "healer low mana"
    // value picks the lowest-mana alive group healer; fire while that
    // healer sits below the low-mana line. No Innervate guards here: those
    // live in the druid action (spell known/ready, range, aura), so shaman
    // Mana Tide rows and future batteries can share this trigger.
    Unit* target = GetTarget();
    if (!target || !target->GetMaxPower(POWER_MANA))
        return false;

    return ai->GetManaPercent(*target) < sPlayerbotAIConfig.lowMana;
}

bool HighManaTrigger::IsActive()
{
    // Refill-wanted line (mana below the high-water mark): same 0-power
    // trap as LowManaTrigger above, fixed the same way. Shared with the
    // healer rest-first rule so the drink trigger and the top-up deferral
    // read the same line.
    return HasManaPool(bot) && AI_VALUE2(uint8, "mana", "self target") < HealerRestStartManaPct;
}

bool ResumeDrinkTrigger::IsActive()
{
    if (!AI_VALUE(bool, "drink unfinished"))
        return false;
    uint32 const stop = AI_VALUE(bool, "rest to full") ? 100 :
        DrinkStopManaPct(ai->HasCheat(BotCheatMask::item), sPlayerbotAIConfig.almostFullHealth);
    uint8 const mana = AI_VALUE2(uint8, "mana", "self target");
    if (!ShouldDrinkAtManaPct(HasManaPool(bot), mana, stop))
    {
        SET_AI_VALUE(bool, "drink unfinished", false);
        return false;
    }
    return ShouldResumeDrink(true, true, mana, stop, ai->HasAura("drink", bot));
}

// The food side of a rest order: one 30 s meal may not fill the health bar.
// The order ends here once both bars are full.
bool ResumeEatTrigger::IsActive()
{
    if (!AI_VALUE(bool, "rest to full"))
        return false;
    bool const healthFull = bot->GetHealth() >= bot->GetMaxHealth();
    if (healthFull && (!HasManaPool(bot) || bot->GetPower(POWER_MANA) >= bot->GetMaxPower(POWER_MANA)))
    {
        SET_AI_VALUE(bool, "rest to full", false);
        return false;
    }
    return !healthFull && !ai->HasSeatedMeal(false);
}

bool EnoughManaTrigger::IsActive()
{
    return AI_VALUE2(bool, "has mana", "self target") && AI_VALUE2(uint8, "mana", "self target") > 65;
}

bool ai::TargetFightsGroup(Player* bot, Unit* target)
{
    if (!bot || !target || !target->IsAlive())
        return false;
    Unit* const victim = target->GetVictim();
    if (!victim)
        return false;
    if (victim == bot)
        return true;
    Player* const victimPlayer = victim->GetCharmerOrOwnerPlayerOrPlayerItself();
    return victimPlayer && bot->IsInSameRaidWith(victimPlayer);
}

bool ai::NoGroupMemberNear(Player* bot)
{
    Group* const group = bot ? bot->GetGroup() : nullptr;
    if (!group)
        return true;
    for (Player* member : LiveGroupMembers(group))
    {
        if (member && member != bot && member->IsInWorld() && member->IsAlive() &&
            member->GetMapId() == bot->GetMapId() &&
            sServerFacade.GetDistance2d(bot, member) <= sPlayerbotAIConfig.sightDistance)
            return false;
    }
    return true;
}

bool ai::IsGroupedHealer(PlayerbotAI* ai)
{
    return ai->GetBot()->GetGroup() && ai->ContainsStrategy(STRATEGY_TYPE_HEAL);
}

bool ai::HasWandEquipped(Player* bot)
{
    if (!bot)
        return false;
    Item const* ranged = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    return ranged && ranged->GetTemplate() && ranged->GetTemplate()->GetSubClass() == ITEM_SUBCLASS_WEAPON_WAND &&
        !ranged->IsBroken();
}

bool ai::IsWandAutoRepeatRunning(Player* bot)
{
    Spell* autoRepeat = bot ? bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL) : nullptr;
    return autoRepeat && autoRepeat->m_spellInfo && autoRepeat->m_spellInfo->Id == WAND_SHOOT_SPELL_ID;
}

uint32 ai::WandAverageDamage(Player* bot)
{
    if (!bot)
        return 0;
    Item const* ranged = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_RANGED);
    ItemTemplate const* proto = ranged ? ranged->GetTemplate() : nullptr;
    if (!proto || proto->GetSubClass() != ITEM_SUBCLASS_WEAPON_WAND)
        return 0;
    float minDamage = bot->GetWeaponDamageRange(RANGED_ATTACK, MINDAMAGE);
    float maxDamage = bot->GetWeaponDamageRange(RANGED_ATTACK, MAXDAMAGE);
    if (minDamage <= 0.0f && maxDamage <= 0.0f)
        tbhost::GetSafeItemDamage(proto, minDamage, maxDamage);
    float const average = (std::max(0.0f, minDamage) + std::max(0.0f, maxDamage)) * 0.5f;
    return average > 0.0f ? uint32(average) : 0;
}

bool ai::HealerWandAllowed(PlayerbotAI* ai, Unit* target)
{
    Player* const bot = ai->GetBot();
    Group* const group = bot->GetGroup();
    HealerWandGate gate;
    gate.groupedHealer = IsGroupedHealer(ai);
    if (!gate.groupedHealer)
        return true;

    AiObjectContext* const context = ai->GetAiObjectContext();
    gate.targetEngaged = TargetFightsGroup(bot, target);
    gate.aloneNear = NoGroupMemberNear(bot);
    ObjectGuid const ordered = context->GetValue<ObjectGuid>("explicit attack target")->Get();
    gate.explicitOrder = target && !ordered.IsEmpty() && ordered == target->GetGUID();
    gate.healOnly = ai->RunHealOnly();
    gate.noMana = WandLowMana(bot->GetMaxPower(POWER_MANA) > 0,
        context->GetValue<uint8>("mana", "self target")->Get(), true,
        sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct);
    gate.pullHold = ai->HasPullWindow() && !gate.explicitOrder;

    // The heal rows' own lines: the party below almost full (the "healer
    // should wand" line), the healer itself below low health (its self-heal
    // rows). Members in the "party member to heal" candidate reach only
    // (twice the heal range, PartyMemberToHeal::Check).
    gate.memberNeedsHeal = bot->GetHealthPct() < sPlayerbotAIConfig.lowHealth;
    float const reach = 2.0f * (bot->InBattleground() ? sPlayerbotAIConfig.healDistanceBg : ai->GetRange("heal"));
    for (Player* member : LiveGroupMembers(group))
    {
        if (gate.memberNeedsHeal)
            break;
        if (!member || member == bot || !member->IsInWorld() || !member->IsAlive() ||
            member->GetMapId() != bot->GetMapId() || sServerFacade.GetDistance2d(bot, member) > reach)
            continue;
        gate.memberNeedsHeal = member->GetHealthPct() < sPlayerbotAIConfig.almostFullHealth;
    }

    return HealerMayWand(gate);
}

bool HealerShouldAttackTrigger::IsActive()
{
    if (bot->GetMapId() == 533 && RaidHealerShouldHoldDamage(ai))
        return false;

    if (!bot->GetGroup())
        return true;

    // Ordered pull hold: while the pull's own join window runs, the healer
    // heals but never opens fire (a pullback parks the party at the anchor
    // while the tank walks the mob in). A player-placed "wait for attack"
    // without a pull window still allows damage, as before.
    if (ai->HasPullWindow())
        return false;

    // Donor escape (mod-playerbots GenericTriggers.cpp:348): nobody of the
    // group near, the healer fights like a solo bot.
    if (NoGroupMemberNear(bot))
        return true;

    // The run leader's healer heals and casts no damage spell (Holy Fire,
    // Smite, Mind Blast, the wand; PlayerbotAI::RunHealOnly).
    if (ai->RunHealOnly())
        return false;

    if (AI_VALUE2(uint8, "health", "party member to heal") < sPlayerbotAIConfig.almostFullHealth)
        return false;

    // Never open on a fresh mob (HealerManaPolicy.h): the healer pulls it.
    // An explicit attack order on that mob (`cmd attack <guid> <Healer>`)
    // counts as engaged: player control first.
    Unit* const target = AI_VALUE(Unit*, "current target");
    ObjectGuid const ordered = AI_VALUE(ObjectGuid, "explicit attack target");
    bool const engaged = TargetFightsGroup(bot, target) ||
        (target && !ordered.IsEmpty() && ordered == target->GetGUID());
    if (!HealerDamageTargetAllowed(true, target != nullptr, engaged))
        return false;

    if (!checkMana)
        return true;

    // Balance-scaled reserve (HealerManaPolicy.h): hard fights (low balance)
    // keep 85 %, even and easy ones 70 % - deliberately above the donor's
    // 65 % / 40 % (owner decision 2026-10-12). Raids keep 95 %: a
    // minutes-long mana burn with no drink break must not spend healer
    // mana on shocks and bolts (live Patchwerk 2026-10-14: resto at
    // 4-9 % while the gate kept firing).
    if (bot->GetGroup()->isRaidGroup())
        return !AI_VALUE2(bool, "has mana", "self target") ||
            AI_VALUE2(uint8, "mana", "self target") >= HealerDpsManaFloorRaid();
    return HealerDpsManaAllows(AI_VALUE2(bool, "has mana", "self target"),
        AI_VALUE2(uint8, "mana", "self target"), AI_VALUE(uint8, "balance"));
}

bool WandBlocksCastTrigger::IsWanding()
{
    Spell* autoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
    return autoRepeat && autoRepeat->m_spellInfo && autoRepeat->m_spellInfo->Id == WAND_SHOOT_SPELL_ID;
}

WandSpellProbe WandBlocksCastTrigger::ProbeSpell(std::string const& spell, Unit* target, bool checkForm)
{
    SpellCastResult result = SPELL_FAILED_DONT_REPORT;
    bool const castable = ai->CanCastSpell(spell, target, 0, nullptr, true, false, false, &result);
    bool const notReady = !castable && result == SPELL_FAILED_NOT_READY;
    if (!castable && !notReady)
        return WandSpellProbe::Blocked;
    return ClassifyWandSpellProbe(castable, notReady, CastBlockers(spell, target, checkForm));
}

WandCastBlockers WandBlocksCastTrigger::CastBlockers(std::string const& spell, Unit* target, bool checkForm)
{
    WandCastBlockers blockers;
    uint32 const spellId = AI_VALUE2(uint32, "spell id", spell);
    SpellInfo const* spellInfo = spellId ? sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE) : nullptr;
    if (!spellInfo)
        return blockers;

    // Spell::CheckCasterAuras: silence and the school lockout of a
    // Counterspell-like interrupt (Unit::IsSpellProhibited), pacify.
    if (spellInfo->PreventionType == SPELL_PREVENTION_TYPE_SILENCE)
    {
        blockers.silenced = bot->HasAuraType(SPELL_AURA_MOD_SILENCE);
        blockers.lockedOut = bot->GetSpellHistory()->IsSchoolLocked(spellInfo->GetSchoolMask());
    }
    else if (spellInfo->PreventionType == SPELL_PREVENTION_TYPE_PACIFY)
        blockers.silenced = bot->HasUnitFlag(UNIT_FLAG_PACIFIED);

    // Player::ProhibitSpellSchool puts every spell of the school on its own
    // cooldown, and the bot-side check reports that as NOT_READY too. The
    // GCD is kept apart (GlobalCooldownMgr), so this is never the wand.
    if (bot->GetSpellHistory()->HasCooldown(spellId))
        blockers.lockedOut = true;

    // Spell::CheckCast form check (e.g. Smite and heals in Shadowform).
    if (checkForm)
        blockers.wrongForm = spellInfo->CheckShapeshift(bot->GetShapeshiftForm()) != SPELL_CAST_OK;

    // Spell::CheckCast line-of-sight check, for a target other than the caster.
    if (target && target != bot && !(spellInfo->AttributesEx2 & SPELL_ATTR2_IGNORE_LINE_OF_SIGHT))
        blockers.noLineOfSight = !sServerFacade.IsWithinLOSInMap(bot, target);

    return blockers;
}

bool WandBlocksCastTrigger::NoManaRowActive()
{
    if (!HasManaPool(bot))
        return false;
    return WandLowMana(true, AI_VALUE2(uint8, "mana", "self target"),
        ai->ContainsStrategy(STRATEGY_TYPE_HEAL),
        sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct);
}

bool WandBlocksCastTrigger::RaidAggroWand()
{
    if (FankrissBurnSpawn(ai, AI_VALUE(Unit*, "current target"))) return false;
    Group* group = bot->GetGroup();
    return RaidAggroWandRow(group && group->isRaidGroup(), AI_VALUE2(bool, "has aggro", "current target"));
}

bool WandBlocksCastTrigger::ThreatVetoesNuke()
{
    if (FankrissBurnSpawn(ai, AI_VALUE(Unit*, "current target"))) return false;
    // Mirrors ThreatMultiplier::GetValue (ThreatStrategy.cpp) for a
    // single-target damage spell.
    if (!ai->HasStrategy("threat", BotState::BOT_STATE_COMBAT))
        return false;
    if (AI_VALUE(bool, "neglect threat") || !AI_VALUE(bool, "group"))
        return false;
    return AI_VALUE2(bool, "trigger active", "high threat");
}

bool AlmostFullManaTrigger::IsActive()
{
    return AI_VALUE2(bool, "has mana", "self target") && AI_VALUE2(uint8, "mana", "self target") > 85;
}

bool RageAvailable::IsActive()
{
    return AI_VALUE2(uint8, "rage", "self target") >= amount;
}

bool EnergyAvailable::IsActive()
{
	return AI_VALUE2(uint8, "energy", "self target") >= amount;
}

bool ComboPointsAvailableTrigger::IsActive()
{
    return AI_VALUE2(uint8, "combo", "current target") >= amount;
}

bool LoseAggroTrigger::IsActive()
{
    // Players have no threat list: against an enemy player `has aggro` is
    // always false, so without this guard the trigger is spuriously active
    // in PvP and taunt-grade rows would outbid real interrupts for zero
    // effect (donor GenericTriggers.cpp guards the same way).
    Unit* target = AI_VALUE(Unit*, "current target");
    if (target && target->IsPlayer())
        return false;

    // An assigned Patchwerk soaker never takes the boss back: a soaker taunt
    // keeps Patchwerk off the main tank.
    if (target && target->GetEntry() == 16028 &&
        ai->HasStrategy("patchwerk soak", BotState::BOT_STATE_COMBAT))
        return false;

    if(!AI_VALUE2(bool, "has aggro", "current target"))
    {
        // Check if the aggro has been taken by another tank. A mob with no
        // victim yet (a fresh refill mob before its first swing) is not
        // held by anyone: stay quiet, the mob picks a victim within a tick
        // and the rules below then decide (LoseAggroPolicy.h).
        if(ai->IsTank(bot))
        {
            Unit* target = AI_VALUE(Unit*, "current target");
            if(target && !target->IsPlayer())
            {
                Unit* targetsTarget = target->GetVictim();
                LoseAggroSeen seen;
                seen.victimExists = targetsTarget != nullptr;
                seen.victimIsPlayer = targetsTarget && targetsTarget->IsPlayer();
                seen.victimIsTank = seen.victimIsPlayer && ai->IsTank((Player*)targetsTarget);
                seen.petHoldsMob = PlayerbotAI::UpdatePetHoldForTank(bot, target);
                return LoseAggroTankBranch(seen);
            }
        }

        return true;
    }

    return false;
}

bool LooseAddsNearTrigger::IsActive()
{
    return AoeTauntStillNeeded(ai, bot);
}

bool HasAggroTrigger::IsActive()
{
    return AI_VALUE2(bool, "has aggro", "current target");
}

bool HasAggroInRaidGroupTrigger::IsActive()
{
    if (FankrissBurnSpawn(ai, AI_VALUE(Unit*, "current target"))) return false;
    // Same test as WandBlocksCastTrigger::RaidAggroWand, so the stop never
    // fights this row.
    Group* group = bot->GetGroup();
    return RaidAggroWandRow(group && group->isRaidGroup(), HasAggroTrigger::IsActive());
}

bool PanicTrigger::IsActive()
{
    // Cheap gates first (perf): health/mana are scalar value reads, while
    // IsInPvp walks the enemy-player grid scan. Same && verdict, only
    // reordered: a bot above critical health, or with mana to fight on,
    // refuses whatever the PvP scan finds.
    if (AI_VALUE2(uint8, "health", "self target") >= sPlayerbotAIConfig.criticalHealth)
        return false;
    if (AI_VALUE2(bool, "has mana", "self target") &&
        AI_VALUE2(uint8, "mana", "self target") >= sPlayerbotAIConfig.lowMana)
        return false;
    // A run's tank holds its ground; the flee would walk it off the pack.
    // The run answers for its own tank (a stored tank role on a class that
    // cannot tank is no tank) and only inside the run's instance; outside it
    // the bot fights alone and keeps the flee.
    if (TortoiseBots::BotCommands::IsRunTankInInstance(bot))
        return false;
    return !ai->IsInPvp();
}

bool CriticalHealthNoMasterTrigger::IsActive()
{
    // Pool-only: a real player master (owned/hired bots, dungeon/raid
    // groups) decides movement itself. Never in PvP either, like Panic.
    if (!ShouldFleeAtCriticalHealth(ai->HasRealPlayerMaster()))
        return false;
    if (AI_VALUE2(uint8, "health", "self target") >= sPlayerbotAIConfig.criticalHealth)
        return false;
    // Same hold as PanicTrigger, before the PvP grid scan: the run's own tank
    // does not run at critical health either, and only inside its instance.
    if (TortoiseBots::BotCommands::IsRunTankInInstance(bot))
        return false;
    return !ai->IsInPvp();
}

bool OutNumberedTrigger::IsActive()
{
    // Below level 10, Hunter has no viable kiting toolkit (ranged abilities have an 8yd
    // minimum range, no traps yet, only Concussive Shot to slow) - fleeing mid-fight can't
    // actually create distance, it just eats time while still taking hits. The correct
    // pre-10 Hunter playbook is: burst at range, then fight it out in melee once the mob
    // closes. Don't fire this trigger for low-level Hunters at all; PanicTrigger (separate,
    // narrower - critical health AND low/no mana) is untouched, so a genuine near-death
    // escape attempt still fires.
    if (bot->GetClass() == CLASS_HUNTER && bot->GetLevel() < 10)
        return false;

    // Druid has Rejuvenation/Healing Touch as a genuine pre-10 self-sufficiency fallback -
    // no need to preserve a flee/retreat option here either. Same reasoning as Hunter above,
    // different tool (self-heal instead of "no viable kiting toolkit").
    if (bot->GetClass() == CLASS_DRUID && bot->GetLevel() < 10)
        return false;

    // Mage has no kiting toolkit pre-10 either (Frost Nova is level 10, Blink is level 22) -
    // same reasoning as Hunter: fleeing can't create real distance yet, so don't bother.
    if (bot->GetClass() == CLASS_MAGE && bot->GetLevel() < 10)
        return false;

    // Priest gets real self-healing from level 1 (Renew, Heal), so the pre-10 case is the
    // same "self-sufficiency beats fleeing" reasoning as Druid. Additionally, when playing
    // solo (no group to preserve healing capacity for), that reasoning holds at any level -
    // there's no one else depending on this bot surviving longer by running instead of
    // healing through it.
    if (bot->GetClass() == CLASS_PRIEST && (bot->GetLevel() < 10 || !bot->GetGroup()))
        return false;

    // Shaman, paladin and druid self-heal from level 1 too (Healing Wave, Holy
    // Light, Healing Touch / Regrowth rows in their combat strategies), so the solo
    // priest reasoning above holds for them - as long as they have the mana to
    // heal. Without this a solo shaman at full mana ran from two mobs at 70%
    // health and died (58% of shaman deaths, Oct 2026 pool poll; solo priests
    // 0%). Out of mana they keep the flee; panic and critical health stay.
    uint8 const botClass = bot->GetClass();
    if ((botClass == CLASS_SHAMAN || botClass == CLASS_PALADIN || botClass == CLASS_DRUID) &&
        ShouldSelfHealerHoldGround(true, bot->GetGroup() != nullptr,
            AI_VALUE2(bool, "has mana", "self target"),
            AI_VALUE2(uint8, "mana", "self target"), sPlayerbotAIConfig.lowMana))
        return false;

    // Don't trigger if the bot is a dungeon or raid
    if (!bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetMap()->IsDungeon() || bot->GetMap()->IsRaid())
        return false;

    // Don't trigger if the bot is in a raid group
    if (bot->GetGroup() && bot->GetGroup()->isRaidGroup())
        return false;

    // Don't trigger if the bot is in a group with a real player
    if (bot->GetGroup() && ai->HasRealPlayerMaster())
        return false;

    // Being outmatched on paper is not by itself an emergency. The comparison
    // below weighs levels and headcount, and `dLevel * 200` overtakes the
    // friendly side as soon as a single opponent is two levels up - so a solo
    // bot at full health broke off from one mob before a blow had landed. That
    // is also the least useful moment to run: nothing has gone wrong yet, and
    // the fight may well have been winnable. Engage first and let this decide
    // whether to disengage once the fight has actually turned; at mediumHealth
    // there is still enough left to get away. PanicTrigger covers the genuine
    // near-death case separately, and it is deliberately narrower (critical
    // health *and* no mana). Tunable via AiPlayerbot.MediumHealth.
    //
    // R3 (fair-fight losses): cloth (mage/priest/warlock) takes the second
    // attacker's burst at full cloth mitigation, so a two-on-one that a
    // plate wearer rides to 70% kills the cloth set first — the fair-fight
    // death rate is 2-3.6x plate's. Cloth starts weighing the disengage at
    // 85%: still swinging above it, running with 85% of the bar to spend on
    // the way out. Everyone else keeps the 70% line.
    uint8 const outnumberedHealthLine = ai::OutnumberedFleeHealthLine(
        bot->GetClass() == CLASS_MAGE || bot->GetClass() == CLASS_PRIEST || bot->GetClass() == CLASS_WARLOCK,
        sPlayerbotAIConfig.mediumHealth);
    if (AI_VALUE2(uint8, "health", "self target") >= outnumberedHealthLine)
        return false;

    int32 botLevel = bot->GetLevel();
    float healthMod = bot->GetHealthPct() / 100.0f;
    uint32 friendPower = 100 + 100 * healthMod, foePower = 0;
    // Only mobs actually fighting this bot count, like the donor (mod-playerbots
    // weighs "attackers"). The old loop weighed every hostile in "possible attack
    // targets", so idle mobs standing near a fair one-on-one fight made a pool
    // bot under 70% health "outnumbered": it stopped swinging to flee, covered
    // no ground (median 0 yd) and died - 76% of deaths had a flee in their last
    // 30 s (Oct 2026 roster poll, 571 deaths). bot->GetAttackers() rather than
    // the "attackers" value, which also shares nearby players' targets.
    uint32 attackerCount = 0;
    bool hopelessSingle = false;
    for (Unit* attacker : bot->getAttackers())
    {
        Creature* creature = attacker ? attacker->ToCreature() : nullptr;
        if (!creature)
            continue;

        if (!creature->IsHostileTo(bot))
            continue;

        int32 dLevel = creature->GetLevel() - botLevel;

        healthMod = creature->GetHealthPct() / 100.0f;

        if(dLevel > -10)
        {
            foePower += std::max(100 + 10 * dLevel, dLevel * 200) * healthMod;
            ++attackerCount;
        }
        // A lone mob far above the bot is a lost fight however it started
        // (revenge answers it uncapped): count it as outnumbered so the flee
        // below fires instead of fighting to the death. Players excluded.
        if (ai::IsHopelessSingleAttacker(false, creature->GetLevel(), botLevel))
            hopelessSingle = true;
    }

    // Outnumbered means more than one, or one hopeless one: a pool bot's flee
    // cannot outpace a fair mob (median 0 yd covered, Oct 2026 poll), but
    // against a +6 mob standing still to fight is certain death while running
    // at least trades on the mob's leash and nearby guards. Breaking off a
    // fair one-on-one still only stops the swings - the weights above made
    // any mob two levels up "outnumber" a bot under 70% health.
    // The genuine near-death escape stays with the panic / critical health
    // triggers.
    if (!foePower || (attackerCount < 2 && !hopelessSingle))
        return false;
    for (auto & helper : ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid> >("nearest friendly players")->Get())
    {
        Unit* player = ai->GetUnit(helper);

        if (!player || player == bot)
            continue;

        int32 dLevel = player->GetLevel() - botLevel;

        healthMod = player->GetHealthPct() / 100.0f;

        if (dLevel > -10 && sServerFacade.GetDistance2d(bot, player) < 10.0f)
            friendPower += std::max(200 + 20 * dLevel, dLevel * 200)* healthMod;
    }

    return friendPower < foePower;
}

bool ai::BuffTriggerMountGated(Player* bot, PlayerbotAI* ai)
{
    // A mounted bot must not queue an out-of-combat buff the core would
    // strip its mount for: without this the trigger stays active every
    // tick while mounted and CheckCanCastSpell refuses each attempt with
    // SPELL_FAILED_NOT_MOUNTED (~78k refusals / 474 bots on 2026-11-01,
    // one pair every ~4-5 s for whole trips). Combat casts keep firing
    // (the combat engine owns that decision); travel forms and the other
    // ride-safe lines keep theirs (cast gate still decides ride-safety,
    // this only stops the trigger queueing a doomed attempt). Also defer
    // routine buffs while following a mounted, moving leader so followers
    // do not dismount mid-ride.
    if (!bot || bot->IsInCombat())
        return false;
    bool const botMounted = bot->IsMounted() || bot->GetMountDisplayId() != 0;
    if (!botMounted)
        return false;
    AiObjectContext* context = ai ? ai->GetAiObjectContext() : nullptr;
    if (!context)
        return false;
    bool const traveling = context->GetValue<bool>("travel target traveling")->Get();
    bool const followsLeader = ai->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) ||
        ai->HasStrategy("wander", BotState::BOT_STATE_NON_COMBAT);
    Unit* leader = nullptr;
    Unit* masterUnit = nullptr;
    if (followsLeader)
    {
        masterUnit = context->GetValue<Unit*>("master target")->Get();
        leader = (masterUnit && masterUnit != bot) ? masterUnit : ai->GetGroupMaster();
    }
    bool const hasOtherLeader = leader && leader != bot;
    bool const leaderMounted = hasOtherLeader &&
        (leader->IsMounted() || (leader == masterUnit &&
            context->GetValue<uint32>("current mount speed", "master target")->Get() > 0));
    bool const leaderOrBotMoving = hasOtherLeader &&
        (sServerFacade.isMoving(leader) || sServerFacade.isMoving(bot));
    return ai::DeferBuffWhileMounted(bot->IsInCombat(), botMounted, traveling,
        hasOtherLeader && followsLeader, leaderMounted, leaderOrBotMoving);
}

bool BuffTrigger::IsActive()
{
    // Cheap gates first (perf): the old order ran GetTarget (a "self target"
    // unit value read) before the two O(1) refuses. HasSpell is a spellbook
    // hit, the claim is two map lookups under one short lock; both are
    // cheaper than resolving and liveness-checking the target, and the aura
    // scan below is the most expensive step. Same verdict, only reordered:
    // a missing spell or a live claim refuses whatever the target is, and
    // IsTargetClaimedByOther already returns false for a null target.
    // A buff that was never trained can never appear as an aura, so without
    // this the trigger stays active forever and the cast fails every tick
    // (observed ACTION_LOOPs: inner fire / lightning shield / aspect of the
    // hawk on level 1-2 bots). No donor equivalent; native hardening for a
    // pool that starts at level 1 (donor bots are max-level, never affected).
    if (!ai->HasSpell(spell))
        return false;

    if (ai::BuffTriggerMountGated(bot, ai))
        return false;

    // Issue #T7: another bot is already casting this spell on the target (or, for
    // the area buffs, on the whole group). Stay inactive this tick rather than
    // pick the next member - that would re-create the same race for the others.
    if (BuffClaimRegistry::IsTargetClaimedByOther(bot, GetTarget(), spell))
        return false;

    Unit* target = GetTarget();
    if (!target || !target->IsAlive())
        return false;

    // Force-rebuff top-off pass (mod-playerbots parity, BUFF-1): while a
    // rebuff window is pending out of combat, a LONG buff counts as missing
    // when remaining + margin < max (donor ForceRebuff margin rule), so the
    // pass tops it up instead of letting it drop mid-fight. Outside the
    // window the normal refresh rule applies. Buff triggers also bypass the
    // check interval while pending (Trigger::needCheck) so the pass
    // evaluates every tick until the window closes.
    if (!bot->IsInCombat())
    {
        AiObjectContext* rebuffContext = ai->GetAiObjectContext();
        uint32 beginMs = rebuffContext->GetValue<int32>("manual int", "force rebuff begin ms")->Get();
        uint32 nowMs = WorldTimer::getMSTime();
        if (beginMs && ai::ForceRebuffPending(beginMs, nowMs))
        {
            Aura* aura = ai->GetAura(spell, target, checkIsOwner);
            if (ai::ForceRebuffBelowTarget(aura != nullptr, aura ? aura->GetDuration() : 0,
                aura ? aura->GetMaxDuration() : 0, beginMs, nowMs))
            {
                // No "proposed" mark here (donor Engine.cpp:488-489 marks only
                // when a trigger fires): subclasses add post-gates below
                // (greater-aura vetoes) that can still refuse, and a mark here
                // would veto heals / hold the ready reply with no buff work.
                // Engine::ProcessTriggers marks on fire instead.
                return true;
            }
        }
    }

    // Issue #468 (donor BuffBelowRefreshTarget): a LONG aura expiring inside
    // the refresh window counts as missing, so the buff is topped up on the
    // last out-of-combat tick instead of dropping mid-fight. Short combat
    // buffs (max < 5 min) only re-arm on fall-off, as before.
    Aura* aura = ai->GetAura(spell, target, checkIsOwner);
    return ai::BuffNeedsRefresh(aura != nullptr, aura ? aura->GetDuration() : 0,
        aura ? aura->GetMaxDuration() : 0);
}

bool MyBuffTrigger::IsActive()
{
    if (ai::BuffTriggerMountGated(bot, ai))
        return false;
    Unit* target = GetTarget();
    if (!ai->HasSpell(spell))
        return false;
    return target && !ai->HasMyAura(spell, target);
}

Value<Unit*>* BuffOnPartyTrigger::GetTargetValue()
{
    const std::string qualifier = spell + "-" + (ignoreTanks ? "1" : "0");
	return context->GetValue<Unit*>("party member without aura", qualifier);
}

Value<Unit*>* GreaterBuffOnPartyTrigger::GetTargetValue()
{
    // The greater buff only pays off for a member that still lacks the lower
    // single-target buff too: with the lower spell alone in the qualifier a
    // member that already has it (e.g. Power Word: Fortitude) would be picked,
    // the trigger would then fail its own lower-aura check, and the group
    // version would never be cast for the rest of the session (issue #378).
    // Spelled exactly like GreaterBuffOnPartyAction::GetTargetQualifier(), so the
    // trigger and the action always resolve the same target.
    const std::string qualifier = PartyMemberAuraQualifier(spell + (lowerSpell.empty() ? "" : "," + lowerSpell), ignoreTanks, true);
    return context->GetValue<Unit*>("party member without aura", qualifier);
}

Value<Unit*>* MyBuffOnPartyTrigger::GetTargetValue()
{
    const std::string qualifier = spell + "-" + (ignoreTanks ? "1" : "0");
    return context->GetValue<Unit*>("party member without my aura", qualifier);
}

ai::Value<Unit*>* BuffOnTankTrigger::GetTargetValue()
{
    return context->GetValue<Unit*>("party tank without aura", spell);
}

Value<Unit*>* DebuffOnAttackerTrigger::GetTargetValue()
{
	return context->GetValue<Unit*>(checkIsOwner ? "attacker without my aura" : "attacker without aura", spell);
}

bool NoAttackersTrigger::IsActive()
{
    return !AI_VALUE(Unit*, "current target") && AI_VALUE(uint8, "my attacker count") > 0;
}

bool InvalidTargetTrigger::IsActive()
{
    return AI_VALUE2(bool, "invalid target", "current target");
}

bool NoTargetTrigger::IsActive()
{
	// A unit that damaged the bot inside ai::AttackerAnswerWindowMs is a target of
	// its own even while a live "current target" exists: without this the only
	// non-combat attack row ("attack anything" under this trigger) never ran, and
	// the bot kept its back turned to the mob hitting it.
	return !AI_VALUE(Unit*, "current target") || AI_VALUE2(bool, "invalid target", "current target") ||
		ai->RecentHostileDamager() != nullptr;
}

bool SelfDefenceNeededTrigger::IsActive()
{
    if (!bot || !bot->IsInWorld() || !bot->IsAlive())
        return false;

    Unit* damager = ai->SelfDefenceTarget();
    if (!damager || FindNonCcTargetStrategy::SkipsCrowdControlledTarget(ai, damager))
        return false;

    // A bot already fighting somebody else keeps that fight: switching between
    // two attackers spreads the damage and kills neither. The core victim is
    // the fight actually in progress; a held "current target" the bot cannot
    // act on (the unreachable/LoS anomaly, or a mob walking home in evade) is
    // not one, so it must not veto the answer. A live attack order elsewhere
    // does count - it is a deliberate order the bot is walking to.
    auto fightingElsewhere = [&](Unit* unit)
    {
        if (!unit || unit == bot || unit == damager || !unit->IsInWorld() || !unit->IsAlive() ||
            sServerFacade.IsFriendlyTo(bot, unit))
            return false;
        if (unit->IsCreature())
        {
            Creature* creature = static_cast<Creature*>(unit);
            if (creature->IsInEvadeMode() || creature->CanNotReachTarget())
                return false;
        }
        return true;
    };

    Unit* victim = bot->GetVictim();
    ObjectGuid attackGuid = AI_VALUE(ObjectGuid, "attack target");
    Unit* attackTarget = attackGuid.IsEmpty() ? nullptr : ai->GetUnit(attackGuid);
    bool const fightingSomebodyElse = fightingElsewhere(victim) || fightingElsewhere(attackTarget);

    return ai::SelfDefenceOrderDue(true, damager->IsPlayer(), victim == damager, fightingSomebodyElse);
}

bool MasterTargetActiveTrigger::IsActive()
{
    // The follow strategy uses this to decide when to dps-assist the master.
    // "master target" is the master player (MasterTargetValue); active means
    // the master is alive and engaged with a live victim.
    Unit* master = AI_VALUE(Unit*, "master target");
    if (!master || !master->IsAlive())
        return false;

    Unit* victim = master->GetVictim();
    if (victim && victim->IsAlive())
        return true;

    // GetVictim is the melee swing target only: a master who opens with a
    // spell or a shot never has one, so the companions stood idle until the
    // mob reached them. Count the master's selected enemy too, once it is
    // fighting the master or someone in the master's group.
    if (master == bot || master->GetTypeId() != TYPEID_PLAYER || !master->IsInCombat())
        return false;
    Unit* selected = ai->GetUnit(static_cast<Player*>(master)->GetTarget());
    if (!selected || selected == bot || !selected->IsAlive() || !selected->IsInCombat() || !master->IsHostileTo(selected))
        return false;
    Unit* selectedVictim = selected->GetVictim();
    return selectedVictim && master->IsInRaidWith(selectedVictim);
}

bool MyAttackerCountTrigger::IsActive()
{
    return AI_VALUE2(bool, "combat", "self target") && AI_VALUE(uint8, "my attacker count") >= amount;
}

bool HighThreatTrigger::IsActive()
{
    Unit* const target = AI_VALUE(Unit*, "current target");
    if (FankrissBurnSpawn(ai, target)) return false;
    uint8 relativeThreat = AI_VALUE2(uint8, "threat", "current target");

    if (relativeThreat >= kThreatHighLinePct)
    {
        // AiPlayerbot.DungeonRunThreatSuccessorStrict: on a boss whose `threat_successor` row carries `strict` the 5 s
        // projection escape is off, so the 80 % line binds (ThreatCapPolicy.h HighThreatProjectionEscapes). A successor
        // row without the opt-in keeps the escape. The row is read only with the key on.
        const bool strict = sPlayerbotAIConfig.dungeonRunThreatSuccessorStrict;
        const bool successorTarget = StrictSuccessorTarget(strict, strict && StrictThreatSuccessorRow(target));

        //Watch delta.
        uint32 lastTime = MEM_AI_VALUE(float, "my threat::current target")->GetLastTime();

        if (lastTime < time(0))
        {
            float deltaThreat = LOG_AI_VALUE(float, "my threat::current target")->GetDelta(5.0f);
            float currentThreat = AI_VALUE2(float, "my threat", "current target");

            if (deltaThreat > 0)
            {
                float tankThreat = AI_VALUE2(float, "tank threat", "current target");

                //No agro in 5 seconds.
                if (HighThreatProjectionEscapes(successorTarget, strict, currentThreat, deltaThreat, tankThreat))
                    return false;
            }
        }

        return true;
    }

    return false;
}

bool MediumThreatTrigger::IsActive()
{
    if (FankrissBurnSpawn(ai, AI_VALUE(Unit*, "current target"))) return false;
    if (AI_VALUE2(uint8, "threat", "current target") >= 60)
        return true;

    return false;
}

// The successor white-damage stop (AiPlayerbot.DungeonRunThreatSuccessorStrict). The melee swing and the auto-repeat
// (wand Shoot, Auto Shot) keep running once started, so over 92 % of the successor reference this trigger stops them on
// the spot, in the engine's trigger pass at the start of the decision cycle (ThreatCapPolicy.h SuccessorWhiteStopNow):
// a queued stop action could lose the cycle to any higher action (a heal, a move, an emergency) while the swing went on.
// It stops them again on every pass while the latch holds (another attack action may restart the swing), and the
// threat multiplier keeps the white-damage actions from starting until the threat is under 85 %. The trigger itself
// never fires an action. Tanks are never stopped, a target without a `strict` successor row clears the latch, and a 0 reference (a tank
// Hex) leaves the white damage running. Key off: returns at once and the latch is never read.
bool SuccessorWhiteCapTrigger::IsActive()
{
    if (!sPlayerbotAIConfig.dungeonRunThreatSuccessorStrict) return false;
    Unit* const target = AI_VALUE(Unit*, "current target");
    if (FankrissBurnSpawn(ai, target)) return false;
    if (!AI_VALUE(bool, "group")) return false;
    if (AI_VALUE(bool, "neglect threat")) return false;
    // The row decides before the percentage is read: a trash target never pays for the tank scan the threat value costs.
    // Only a `threat_successor` row carrying `strict` latches; a plain successor row (Hakkar) clears it like trash.
    if (!StrictSuccessorTarget(sPlayerbotAIConfig.dungeonRunThreatSuccessorStrict, StrictThreatSuccessorRow(target)))
    {
        ai->SuccessorWhiteCap().Update(false, false, 0);
        return false;
    }
    // Only white damage on the successor itself is stopped: a swing or shot an action put on a Shade or an add is left alone.
    // Each attack mode is judged on its own target (SuccessorWhiteStopsOf): melee on the boss with the wand on an add stops
    // the swing only, and the reverse interrupts the auto-repeat only.
    Spell* const autoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
    const bool repeating = autoRepeat && autoRepeat->m_spellInfo;
    const bool meleeOnSuccessor = bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING) && bot->GetVictim() == target;
    // Compare the guid the cast holds: its cached unit-target pointer can point at a unit the map freed this tick.
    const bool autoRepeatOnSuccessor = repeating && autoRepeat->m_targets.GetUnitTargetGUID() == target->GetGUID();
    const bool whiteRunning = SuccessorWhiteOnTarget(meleeOnSuccessor, true, autoRepeatOnSuccessor, true);
    const bool refZero = AI_VALUE2(float, "tank threat", "current target") == 0.0f;
    const SuccessorWhiteStops stops = SuccessorWhiteStopsOf(SuccessorWhiteStopNow(ai->SuccessorWhiteCap(), true,
            PlayerbotAI::IsTank(bot), AI_VALUE2(uint8, "threat", "current target"), refZero, whiteRunning),
        meleeOnSuccessor, autoRepeatOnSuccessor);
    if (stops.melee)
        bot->AttackStop();
    if (stops.autoRepeat)
    {
        ai::LogCastCancel(ai, "successor_white", CURRENT_AUTOREPEAT_SPELL);
        bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
    }
    return false;
}

// The reset-window white stop (AiPlayerbot.DungeonRunThreatResetWindow). The same trigger-pass shape as the successor
// white stop: a swing or auto-repeat aimed at the boss stops on the spot while the hold against the best non-holding
// tank fires, and it stops them again on the next pass while the hold lasts. The target is never cleared (walk 57's
// target strip cost about 3 points) and the trigger never queues an action. Key off: returns at once.
bool ThreatResetWhiteStopTrigger::IsActive()
{
    if (!sPlayerbotAIConfig.dungeonRunThreatResetWindow)
        return false;
    Unit* const target = AI_VALUE(Unit*, "current target");
    if (!target || target->IsPlayer())
        return false;
    if (!AI_VALUE(bool, "group"))
        return false;
    if (AI_VALUE(bool, "neglect threat"))
        return false;
    if (!ThreatResetHolds(ai, bot, target))
        return false;
    Spell* const autoRepeat = bot->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL);
    const bool repeating = autoRepeat && autoRepeat->m_spellInfo;
    const bool meleeOnTarget = bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING) && bot->GetVictim() == target;
    // Compare the guid the cast holds: its cached unit-target pointer can point at a unit the map freed this tick.
    const bool autoRepeatOnTarget = repeating && autoRepeat->m_targets.GetUnitTargetGUID() == target->GetGUID();
    const SuccessorWhiteStops stops = SuccessorWhiteStopsOf(true, meleeOnTarget, autoRepeatOnTarget);
    if (stops.melee)
        bot->AttackStop();
    if (stops.autoRepeat)
    {
        ai::LogCastCancel(ai, "reset_white", CURRENT_AUTOREPEAT_SPELL);
        bot->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
    }
    return false;
}

bool LowTankThreatTrigger::IsActive()
{
    Unit* currentTarget = AI_VALUE(Unit*, "current target");
    if (!currentTarget || currentTarget->IsPlayer())
        return false;

    Unit* mainTank = AI_VALUE(Unit*, "main tank");
    if (!mainTank || mainTank == bot)
        return false;

    float threat = sServerFacade.GetThreatManager(currentTarget).GetThreat(bot);
    float tankThreat = sServerFacade.GetThreatManager(currentTarget).GetThreat(mainTank);
    return LowTankThreatFires(false, threat, tankThreat);
}

bool SomeThreatTrigger::IsActive()
{
    if (AI_VALUE2(uint8, "threat", "current target") >= 25)
        return true;

    return false;
}

bool NoThreatTrigger::IsActive()
{
    if (SomeThreatTrigger::IsActive())
        return false;

    return true;
}

bool AoeTrigger::IsActive()
{
    std::list<ObjectGuid> aoeEnemies = AoeCountValue::FindMaxDensity(bot, range);
    if (aoeEnemies.size() < (size_t)amount)
        return false;

    // CC interlock: never AoE a pack holding a breakable CC (sheep/sap/trap).
    // Unbreakable CC (stun/fear/roots) survives damage, so only breakable
    // blocks. Skull-marked mobs opted out of CC protection (HasIgnoreCCRti).
    // Splash counts too: a CCed mob beside the cluster still eats the blast.
    for (std::list<ObjectGuid>::iterator i = aoeEnemies.begin(); i != aoeEnemies.end(); ++i)
    {
        if (PossibleAttackTargetsValue::HoldsBreakableCc(ai, ai->GetUnit(*i), bot))
            return false;
    }
    std::list<ObjectGuid> attackers = AI_VALUE(std::list<ObjectGuid>, "attackers");
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!PossibleAttackTargetsValue::HoldsBreakableCc(ai, unit, bot))
            continue;
        for (std::list<ObjectGuid>::iterator j = aoeEnemies.begin(); j != aoeEnemies.end(); ++j)
        {
            Unit* member = ai->GetUnit(*j);
            if (member && sServerFacade.IsDistanceLessOrEqualThan(
                sServerFacade.GetDistance2d(unit, member), sPlayerbotAIConfig.aoeRadius))
                return false;
        }
    }

    return true;
}

bool DebuffTrigger::IsActive()
{
    if (!ai->HasSpell(spell))
        return false;

    Unit* target = GetTarget();
    if(target && target->IsAlive())
    {
        if (!ai->HasAura(spell, target, false, checkIsOwner))
        {
            return !HasMaxDebuffs() || IgnoresDebuffCap();
        }
    }

    return false;
}

bool DebuffOnBossTrigger::IsActive()
{
    // No IsDungeonBoss on this core: world boss only, matching the donor
    // world-boss arm exactly. Elites-in-dungeon would open the gate to all
    // trash and defeat the conservation intent; dungeon-boss coverage waits
    // on a real boss flag.
    if (!DebuffTrigger::IsActive())
        return false;
    Unit* target = GetTarget();
    Creature* creature = target ? dynamic_cast<Creature*>(target) : nullptr;
    return creature && creature->isWorldBoss();
}

bool DebuffTrigger::HasMaxDebuffs()
{
    Unit* target = GetTarget();
    if(target)
    {
        constexpr uint32 debuffLimit = 16;

        return ai->GetAuras(target, false, false).size() >= debuffLimit;
    }

    return false;
}

bool SpellTrigger::IsActive()
{
	return GetTarget();
}

bool SpellCanBeCastedTrigger::IsActive()
{
	Unit* target = GetTarget();
	// Ignore range/LOS here so this only gates on real cast-blockers (cooldown, mana,
	// proc/aura-state requirements). The action's own "reach spell" prerequisite is what
	// handles closing distance - if range were checked here too, the trigger would never
	// fire while out of range, so the reach step it depends on would never get a chance to run.
	return target && ai->CanCastSpell(spell, target, true, nullptr, true);
}

bool SpellNoCooldownTrigger::IsActive()
{
    uint32 spellId = AI_VALUE2(uint32, "spell id", name);
    if (!spellId)
        return false;

    return sServerFacade.IsSpellReady(bot, spellId);
}

bool RandomTrigger::IsActive()
{
    if (time(0) - lastCheck < sPlayerbotAIConfig.repeatDelay / 1000)
        return false;

    lastCheck = time(0);
    int k = (int)(probability / sPlayerbotAIConfig.randomChangeMultiplier);
    if (k < 1) k = 1;
    return (rand() % k) == 0;
}

bool AndTrigger::IsActive()
{
    std::vector<std::string> tnames = getMultiQualifiers(getQualifier(), ",");

    for (auto tname : tnames)
    {
        Trigger* trigger1 = ai->GetAiObjectContext()->GetTrigger(tname);
        if (!trigger1 || !trigger1->IsActive())
            return false;
    }

    return true;
}

std::string AndTrigger::getName()
{
    std::string name;
    std::vector<std::string> tnames = getMultiQualifiers(getQualifier(), ",");

    for (auto tname : tnames)
    {
        if (!name.empty())
            name += " and ";
        name += tname;
    }

    return name;
}

bool OrTrigger::IsActive()
{
    std::vector<std::string> tnames = getMultiQualifiers(getQualifier(), ",");

    for (auto tname : tnames)
    {
        Trigger* trigger1 = ai->GetAiObjectContext()->GetTrigger(tname);
        if (trigger1 && trigger1->IsActive())
            return true;
    }

    return false;
}

std::string OrTrigger::getName()
{
    std::string name;
    std::vector<std::string> tnames = getMultiQualifiers(getQualifier(), ",");

    for (auto tname : tnames)
    {
        if (!name.empty())
            name += " or ";
        name += tname;
    }

    return name;
}

bool TwoTriggers::IsActive()
{
    if (name1.empty() || name2.empty())
        return false;

    Trigger* trigger1 = ai->GetAiObjectContext()->GetTrigger(name1);
    Trigger* trigger2 = ai->GetAiObjectContext()->GetTrigger(name2);

    if (!trigger1 || !trigger2)
        return false;

    return trigger1->IsActive() && trigger2->IsActive();
}

std::string TwoTriggers::getName()
{
    std::string name;
    name = name1 + " and " + name2;
    return name;
}

bool BoostTrigger::IsActive()
{
    if (ai->IsStateActive(BotState::BOT_STATE_COMBAT) && BuffTrigger::IsActive())
    {
        // BuffTrigger proves the spell is trained, not that it is ready:
        // while the cooldown runs the aura is always missing, so the row
        // would be armed (and the cast refused) every tick without this.
        uint32 spellId = AI_VALUE2(uint32, "spell id", spell);
        if (!ai::BoostReady(spellId != 0, spellId && sServerFacade.IsSpellReady(bot, spellId)))
            return false;

        if (!ai->HasRealPlayerMaster())
        {
            return AI_VALUE(uint8, "balance") <= balance;
        }
        else
        {
            return true;
        }
    }

    return false;
}

bool GenericBoostTrigger::IsActive()
{
    if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT))
        return false;

    // The row is armed for every class, but a bot trained in neither spell -
    // or with its racial on cooldown - would queue an impossible cast per
    // tick; arm only when one of the pair is castable now.
    auto castable = [this](std::string const& candidate)
    {
        uint32 spellId = AI_VALUE2(uint32, "spell id", candidate);
        return ai::BoostReady(spellId != 0, spellId && sServerFacade.IsSpellReady(bot, spellId));
    };
    if (!ai::RacialBoostReady(castable(firstSpell), castable(secondSpell)))
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    return ai::RacialBoostSituationReady(
        target && target->IsPlayer(),
        ai->HasRealPlayerMaster(),
        AI_VALUE(uint8, "balance"),
        AI_VALUE2(uint8, "health", "self target"));
}

bool ItemCountTrigger::IsActive()
{
	return AI_VALUE2(uint32, "item count", item) < uint32(count);
}

bool InterruptSpellTrigger::IsActive()
{
	return SpellTrigger::IsActive() && ai->IsInterruptableSpellCasting(GetTarget(), getName(), true);
}

bool DeflectSpellTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (!target)
        return false;

    if (!target->IsNonMeleeSpellCast(true))
        return false;

    if (target->GetTarget() != bot->GetGUID())
        return false;

    uint32 spellid = context->GetValue<uint32>("spell id", spell)->Get();
    if (!spellid)
        return false;

    SpellInfo const *deflectSpell = sSpellMgr->GetSpellInfo(spellid, DIFFICULTY_NONE);
    if (!deflectSpell)
        return false;

    // human priest feedback
    if (spell == "feedback")
        return true;

    int32 const miscValue0 = deflectSpell->GetEffects().empty() ? 0 : deflectSpell->GetEffects()[0].MiscValue;
    SpellSchoolMask deflectSchool = SpellSchoolMask(miscValue0);
    SpellSchoolMask attackSchool = SPELL_SCHOOL_MASK_NONE;

    Spell* spell = target->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (spell)
    {
        SpellInfo const* tarSpellInfo = spell->m_spellInfo;
        if (tarSpellInfo)
        {
            attackSchool = tarSpellInfo->GetSchoolMask();
            if (deflectSchool == attackSchool)
                return true;
        }
    }
    return false;
}

bool HasAuraTrigger::IsActive()
{
   if (!name.empty())
	{
      return ai->HasAura(name, GetTarget(), false, false, -1, false, 0, auraTypeId);
   }

   std::string str = getQualifier();
   std::regex pattern(R"(spellid::(\d+)::([^:]*)::(\d+))");
   std::smatch match;

   if (std::regex_search(str, match, pattern) && match.size() == 4)
   {
      uint32 spell_id = atoi(match[1].str().c_str());

      if (Aura* aura = ai->GetAura(spell_id, GetTarget()))
      {
         uint32 count = atoi(match[3].str().c_str());
         uint32 stack_size = aura->GetStackAmount();
         std::string comp_symb = match[2].str();

         if (comp_symb == "equal")
         {
            return stack_size == count;
         }
         else if (comp_symb == "greater or equal")
         {
            return stack_size >= count;
         }
         else if (comp_symb == "lesser or equal")
         {
            return stack_size <= count;
         }
         else if (comp_symb == "greater")
         {
            return stack_size > count;
         }
         else if (comp_symb == "lesser")
         {
            return stack_size < count;
         }
         else
         {
            return false;
         }
      }
   };

   pattern = R"(spellid::(\d+))";

   if (std::regex_search(str, match, pattern) && match.size() == 2)
   {

      uint32 spell_id = atoi(match[1].str().c_str());
      return ai->HasAura(spell_id, GetTarget());
   }

   return false;
}

std::string HasAuraTrigger::getName()
{
   if (!name.empty())
   {
      return name;
   }

   std::ostringstream ss;
   ss << "has aura with " << getQualifier();
   return ss.str();
}


bool HasNoAuraTrigger::IsActive()
{
    return !ai->HasAura(getName(), GetTarget());
}

bool TankAssistTrigger::IsActive()
{
    if (!AI_VALUE(bool, "has attackers"))
        return false;

    // A Four Horsemen mark carrier holds its rotated horseman: assisting
    // the group tank's target would drag it back into the mark it just
    // left. TankTargetValue already returns that horseman; veto the assist
    // while the stored choice holds so the two agree.
    if (bot->GetMapId() == 533)
    {
        AiObjectContext* context = ai->GetAiObjectContext();
        const int fromIdx = context->GetValue<int32>("manual int", kFourHorsemenFromKey)->Get() - 1;
        const int toIdx = context->GetValue<int32>("manual int", kFourHorsemenToKey)->Get() - 1;
        auto getStacks = [&](uint32 markSpell) -> uint32
        {
            Aura* aura = ai->GetAura(markSpell, bot);
            return aura ? aura->GetStackAmount() : 0;
        };
        auto findHorseman = [&](int idx) -> Unit*
        {
            for (ObjectGuid const& guid : context->GetValue<std::list<ObjectGuid>>("attackers")->Get())
            {
                Unit* unit = ai->GetUnit(guid);
                if (unit && unit->IsAlive() && unit->GetEntry() == kFourHorsemenEntries[idx])
                    return unit;
            }
            return nullptr;
        };
        if (FourHorsemenRotationTargetRaw<Unit>(fromIdx, toIdx, getStacks, findHorseman,
            ai->HasStrategy("stay", BotState::BOT_STATE_COMBAT)))
            return false;
    }

    Unit* currentTarget = AI_VALUE(Unit*, "current target");
    if (!currentTarget)
        return true;

    // do not switch if enemy target
    Unit* enemy = AI_VALUE(Unit*, "enemy player target");
    if (enemy)
    {
        return currentTarget != enemy;
    }

    Unit* tankTarget = AI_VALUE(Unit*, "tank target");
    if (!tankTarget || currentTarget == tankTarget)
        return false;

    // mod-playerbots TankAssistTrigger semantics: switch only while the tank
    // still holds its current target. A loose add is picked up while the
    // current mob is held, and the tank can switch back to finish it later.
    // The old victim check forbade returning to a mob on the tank (one-way
    // door). Holding follows the donor multi-tank rule (HasAggro: victim is
    // the bot, or — anyone but the explicit main tank — another tank), so
    // an off-tank parked on the main tank's skull still counts as holding
    // it and peels to loose adds; the pure rule is TankAddPickupPolicy.h.
    Unit* victim = currentTarget->GetVictim();
    Player* victimPlayer = victim ? dynamic_cast<Player*>(victim) : nullptr;
    Group* group = bot->GetGroup();
    ObjectGuid const mainTank = group ? MainTankGuid(group) : ObjectGuid();
    bool const isExplicitMainTank = group && !mainTank.IsEmpty() && mainTank == bot->GetGUID();
    bool holdsCurrent = TankHoldsCurrentTarget(victim == bot,
        victimPlayer && ai->IsTank(victimPlayer), isExplicitMainTank);
    // Finish a held mob that is already low before peeling a loose add; the
    // add waits a few seconds, a half-dead mob left behind waits forever.
    return TankPeelsToLooseAdd(holdsCurrent, currentTarget->GetHealthPct(), sPlayerbotAIConfig.lowHealth);
}

bool IsBehindTargetTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    return target && AI_VALUE2(bool, "behind", "current target");
}

bool IsNotBehindTargetTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    return target && !AI_VALUE2(bool, "behind", "current target");
}

bool RearFlankNeededTrigger::IsActive()
{
    // Front-arc-only (no tail clause): set-behind's destination is the
    // exact rear, and firing there would ping-pong flank→rear→flank
    // against the higher-priority flank row every tick. Tanks holding the
    // mob keep the tank-face path, never flank off it. Explicit holds
    // (stay/wait-for-attack) veto; settled-behind bots hold position.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsCreature() || !sServerFacade.IsAlive(target))
        return false;
    if (target->GetVictim() && target->GetVictim()->GetGUID() == bot->GetGUID())
        return false;
    if (ai->HasStrategy("stay", BotState::BOT_STATE_COMBAT) ||
        ai->HasStrategy("wait for attack", BotState::BOT_STATE_COMBAT))
        return false;
    if (bot->GetDistance(target) > 15.0f)
        return false;
    if (AI_VALUE2(bool, "behind", "current target"))
        return false;
    return target->HasInArc(2.0f * (float)M_PI / 2.0f, bot);
}

Event IsNotFacingTargetTrigger::Check()
{
    std::uint32_t const now = WorldTimer::getMSTime();
    if (!IsAlreadyTriggered() && !melee_facing::TurnDue(turnThrottle, now))
        return Event();
    Event event = Trigger::Check();
    if (!event)
        return event;
    melee_facing::NoteTurn(turnThrottle, now);
    return event;
}

bool IsNotFacingTargetTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        return false;
    bool const autoAttacking = bot->HasUnitState(UNIT_STATE_MELEE_ATTACKING) && bot->GetVictim() == target;
    bool const casting = bot->IsNonMeleeSpellCast(false) ||
        bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL) != nullptr;
    bool const turnInProgress = bot->movespline && !bot->movespline->Finalized();
    return melee_facing::NeedsTurn(sServerFacade.IsAlive(target),
        bot->IsWithinMeleeRange(target), AI_VALUE2(bool, "facing", "current target"), autoAttacking,
        casting, bot->IsStopped(), turnInProgress);
}

bool TankFaceNeededTrigger::IsActive()
{
    return TankFaceAwayNeeded(ai);
}

bool HasCcTargetTrigger::IsActive()
{
    uint32 spellid = AI_VALUE2(uint32, "spell id", getName());
    bool const ready = spellid && sServerFacade.IsSpellReady(bot, spellid);
    bool const active = ready && CcTargetPending();
    if (bot->IsInCombat() && TortoiseBots::WhyTraceService::Instance().Traces(ai))
        TortoiseBots::WhyTraceService::Instance().Note(ai, "cc-trigger", getName() + " spell=" + std::to_string(spellid) +
            " ready=" + (ready ? "1" : "0") + " active=" + (active ? "1" : "0"));
    return active;
}

bool HasCcTargetTrigger::CcTargetPending()
{
    // The run's automatic cc order names the family it picked. Only that
    // class row fires on its mark: a Seduction order must not turn into the
    // warlock's higher-priority Fear, which runs the mob into other packs.
    // A hand-written order carries no family and leaves every row as it was;
    // outside a running run the stored family is not consulted, so a finished
    // run leaves the bot's own choices behind.
    if (TortoiseBots::BotCommands::IsInRunningDungeonRun(bot) &&
        !TortoiseBots::DungeonRun::CcOrderFamilyAllows(AI_VALUE(std::string, "run cc family"), getName()))
        return false;

    // mod-playerbots d9ee5198/#2648: inside a non-raid dungeon the generic
    // CC never fires on a free pick — only on this bot's assigned raid
    // mark ("rti cc target"). Open world keeps today's free CC; raids
    // keep it too (marks are advisory there, packs are scripted).
    // Bypass: the "auto cc" strategy (default on for a real player's party
    // in a 5-man dungeon, toggleable via `.bot action auto cc [on|off]`)
    // lets the bot CC its own smart pick (a loose add on any non-tank group
    // member that the tank is not on, above 80% health and undotted) in
    // dungeons. Explicit marks still win: CcTargetValue returns the assigned
    // target first, so an assigned bot never falls through to its auto pick.
    if (!ai->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT) &&
        bot->IsInWorld() && bot->GetMap() && bot->GetMap()->IsDungeon() && !bot->GetMap()->IsRaid())
    {
        Unit* rtiCcTarget = AI_VALUE(Unit*, "rti cc target");
        if (!rtiCcTarget)
            return false;
        Unit* ccTarget = AI_VALUE2(Unit*, "cc target", getName());
        if (!ccTarget || ccTarget != rtiCcTarget)
            return false;
    }
    return AI_VALUE2(Unit*, "cc target", getName()) && !AI_VALUE2(Unit*, "current cc target", getName());
}

bool WandBlocksCcTrigger::IsActive()
{
    return IsWanding() && CcCastWaiting();
}

bool WandBlocksCcTrigger::CcCastWaiting()
{
    uint32 const nowMs = WorldTimer::getMSTime();
    if (waitingCheckMs && WorldTimer::getMSTimeDiff(waitingCheckMs, nowMs) < 1000)
        return waitingCached;

    waitingCheckMs = nowMs ? nowMs : 1;
    waitingCached = ComputeCcCastWaiting();
    return waitingCached;
}

bool WandBlocksCcTrigger::ComputeCcCastWaiting()
{
    // The CC rows live in the "cc" strategy; without it nothing waits.
    if (!ai->HasStrategy("cc", BotState::BOT_STATE_COMBAT))
        return false;

    // Same wand-on-purpose rows as the nuke triggers: the raid "has aggro"
    // wand and the "wand low mana" wand stay up.
    bool const keepWandForThreat = RaidAggroWand();
    if (keepWandForThreat)
        return false;
    bool const noManaRowActive = NoManaRowActive();
    if (noManaRowActive)
        return false;

    for (std::string const& spell : ccSpells)
    {
        // The class's own CC trigger decides whether a target waits (mark
        // gating, Fear's mark-only rule); only the "spell ready" part is
        // left out. "cc target" is a cached value, and the cast probe below
        // only runs when a target is pending.
        HasCcTargetTrigger* ccTrigger = dynamic_cast<HasCcTargetTrigger*>(context->GetTrigger(spell));
        if (!ccTrigger || !ccTrigger->CcTargetPending())
            continue;

        Unit* target = AI_VALUE2(Unit*, "cc target", spell);
        if (!target || !target->IsAlive())
            continue;

        // The probe ignores range. Only a target already in cast range
        // counts: one the bot cannot reach (a stay order, a root, no path)
        // would otherwise keep the wand off while the CC never goes out.
        uint32 const spellId = AI_VALUE2(uint32, "spell id", spell);
        SpellInfo const* spellInfo = spellId ? sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE) : nullptr;
        SpellRangeEntry const* rangeEntry = spellInfo ? spellInfo->RangeEntry : nullptr;
        if (!rangeEntry)
            continue;
        float maxRange = SpellRangeMax(rangeEntry);
        bot->ApplySpellMod(spellInfo, SpellModOp::Range, maxRange);
        if (bot->GetDistance(target) > maxRange)
            continue;

        WandState const state{true, ProbeSpell(spell, target), keepWandForThreat, noManaRowActive};
        if (ShouldStopWandToCast(state))
            return true;
    }

    return false;
}

bool NoMovementTrigger::IsActive()
{
	return !AI_VALUE2(bool, "moving", "self target");
}

bool NoPossibleTargetsTrigger::IsActive()
{
    std::list<ObjectGuid> targets = AI_VALUE(std::list<ObjectGuid>, "possible targets");
    return !targets.size();
}

bool PossibleAddsTrigger::IsActive()
{
    return AI_VALUE(bool, "possible adds") && !AI_VALUE(ObjectGuid, "attack target");
}

bool NotDpsTargetActiveTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (target)
    {
        if (target->IsPlayer())
        {
            return false;
        }

        if(sServerFacade.IsAlive(target))
        {
            // do not switch if enemy target (read first, unchanged: a hostile player always wins over the hold)
            Unit* enemy = AI_VALUE(Unit*, "enemy player target");

            // AiPlayerbot.DungeonRunCarrierHold: a Delusions carrier on its Shade keeps it; "dps assist" would pull it
            // to the skull (Jin'do). It suppresses only the dps-target comparison below. Key off, or not a
            // needs_aura subject the bot carries the aura for: as before.
            bool holdsCurrent = false;
            if (!enemy && sPlayerbotAIConfig.dungeonRunCarrierHold)
            {
                std::uint32_t const requiredAura = GetBossTactics().RequiredAura(bot->GetMapId(), target->GetEntry());
                holdsCurrent = CarrierHoldsCurrent(sPlayerbotAIConfig.dungeonRunCarrierHold, requiredAura != 0,
                    requiredAura != 0 && bot->HasAura(requiredAura));
            }

            Unit* dps = (!enemy && !holdsCurrent) ? AI_VALUE(Unit*, "dps target") : nullptr;
            return NotDpsTargetFires(enemy != nullptr, target == enemy, holdsCurrent, dps != nullptr, target == dps);
        }
    }

    return false;
}

bool NotDpsAoeTargetActiveTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (target)
    {
        if (target->IsPlayer())
        {
            return false;
        }

        if (sServerFacade.IsAlive(target))
        {
            // do not switch if enemy target
            Unit* enemy = AI_VALUE(Unit*, "enemy player target");
            if (enemy)
            {
                return target != enemy;
            }

            Unit* dps = AI_VALUE(Unit*, "dps aoe target");
            if (dps)
            {
                return target != dps;
            }
        }
    }

    return false;
}

bool IsSwimmingTrigger::IsActive()
{
    return AI_VALUE2(bool, "swimming", "self target");
}

bool HasNearestAddsTrigger::IsActive()
{
    std::list<ObjectGuid> targets = AI_VALUE(std::list<ObjectGuid>, "nearest adds");
    return targets.size();
}

bool HasItemForSpellTrigger::IsActive()
{
    std::string spell = getName();
    uint32 spellId = AI_VALUE2(uint32, "spell id", spell);
    return spellId && AI_VALUE2(Item*, "item for spell", spellId);
}


bool TargetChangedTrigger::IsActive()
{
    Unit* oldTarget = context->GetValue<Unit*>("old target")->Get();
    Unit* target = context->GetValue<Unit*>("current target")->Get();
    return target && oldTarget != target;
}

Value<Unit*>* InterruptEnemyHealerTrigger::GetTargetValue()
{
    return context->GetValue<Unit*>("enemy healer target", spell);
}

Value<Unit*>* SnareTargetTrigger::GetTargetValue()
{
    return context->GetValue<Unit*>("snare target", spell);
}

bool StayTimeTrigger::IsActive()
{
    time_t stayTime = AI_VALUE(time_t, "stay time");
    time_t now = time(0);
    return delay && stayTime && now > stayTime + 2 * delay / 1000;
}

bool IsMountedTrigger::IsActive()
{
    return AI_VALUE2(bool, "mounted", "self target");
}

bool CorpseNearTrigger::IsActive()
{
    return bot->GetCorpse() && bot->GetCorpse()->IsWithinDistInMap(bot, CORPSE_RECLAIM_RADIUS, true);
}

bool IsFallingTrigger::IsActive()
{
    return bot->HasUnitMovementFlag(MOVEMENTFLAG_FALLING);
}

bool IsFallingFarTrigger::IsActive()
{
    return bot->HasUnitMovementFlag(MOVEMENTFLAG_FALLING_FAR);
}

bool HasAreaDebuffTrigger::IsActive()
{
    return AI_VALUE2(bool, "has area debuff", "self target");
}

bool AoeThreatNearbyTrigger::IsActive()
{
    if (!bot->IsInWorld() || bot->IsBeingTeleported() || !sServerFacade.IsAlive(bot))
        return false;
    // Creature aura keep-out (AiPlayerbot.AvoidCreatureAuras): register each
    // listed creature in the cached 15yd trigger list as a short-lived
    // movement hazard, so chase, follow and position moves keep their end
    // points and paths outside it (MovementAction hazard checks). Re-added
    // every tick while near (the expiry is refreshed, so it never flickers
    // while the creature is near and alive); it lapses a few seconds after
    // the creature dies or the bot moves on. The creature the
    // player ordered this bot to attack is not registered.
    // A tank in combat is exempt from the rows that give tanks a pass (it may
    // stand in the sludge's ring to hold mobs; not in Living Poison's). The
    // current target is registered too when it is itself a listed creature,
    // so a chase from beyond the 15 yd list is bent before it gets close.
    if (sPlayerbotAIConfig.avoidCreatureAuras)
    {
        ObjectGuid const explicitTarget = AI_VALUE(ObjectGuid, "explicit attack target");
        std::list<ObjectGuid> keepouts = AI_VALUE(std::list<ObjectGuid>, "possible triggers");
        if (Unit* current = AI_VALUE(Unit*, "current target"))
        {
            if (PossibleTriggersValue::KeepoutFor(current))
            {
                keepouts.remove(current->GetGUID());
                keepouts.push_back(current->GetGUID());
            }
        }
        for (ObjectGuid const& guid : keepouts)
        {
            // A listed proximity mine (#1080): registered like a keep-out creature for every role that steps out of it (a tank
            // too, once the mine is armed or its arming aura has less than the lead time left), so a chase or a follow does not
            // walk the bot back into the ring it just left (the mine blows on the first player in range once armed).
            Unit* const listed = ai->GetUnit(guid);
            if (ProximityMine const* mine = listed && listed->IsCreature() ? FindProximityMine(listed->GetMapId(), listed->GetEntry()) : nullptr)
            {
                bool armed = true;
                std::int32_t armingLeftMs = 0;
                if (mine->armingAura)
                    if (Aura* const arming = listed->GetAura(mine->armingAura))
                    {
                        armed = false;
                        armingLeftMs = arming->GetDuration();
                    }
                float const ringYd = ProximityMineRingYd(*mine, listed->GetCombatReach(), bot->GetCombatReach());
                if (ProximityMineAvoidedBy(true, sServerFacade.IsAlive(listed), sServerFacade.IsHostileTo(listed, bot),
                        PlayerbotAI::IsTank(bot), bot->IsInCombat(), armed, armingLeftMs,
                        ProximityMineLeadTimeMs(ringYd, bot->GetSpeed(MOVE_RUN))))
                {
                    // A registered ring the bot already stands in clips the
                    // step-out itself (ClipPath cuts the route at its first
                    // waypoint, inside the hazard), so the hazard may only block
                    // re-entry: skip it while the bot is still inside the radius
                    // the hazard is registered with, not the tighter detonation
                    // ring (an escape landing in the one yard between them would
                    // otherwise stall every ordinary move from that spot).
                    float const hazardYd = ProximityMineHazardYd(*mine, listed->GetCombatReach(), bot->GetCombatReach());
                    AoeHazardCircle const hazardRing{ listed->GetPositionX(), listed->GetPositionY(),
                        listed->GetPositionZ(), hazardYd };
                    if (InsideAoeHazard(hazardRing, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
                        continue;
                    Hazard hazard(guid, kCreatureAuraHazardSeconds, hazardYd);
                    hazard.SetRefreshOnReAdd();
                    SET_AI_VALUE(Hazard, "add hazard", std::move(hazard));
                }
                continue;
            }
            CreatureAuraKeepout const* row = PossibleTriggersValue::KeepoutFor(ai->GetUnit(guid));
            if (!CreatureAuraKeepoutApplies(true, row, true, true, guid == explicitTarget))
                continue;
            // A tank in combat is exempt from the rows that give tanks a pass.
            if (CreatureAuraCombatExempt(*row, PlayerbotAI::IsTank(bot), bot->IsInCombat()))
                continue;
            Hazard hazard(guid, kCreatureAuraHazardSeconds, CreatureAuraHazardRadius(*row));
            hazard.SetRefreshOnReAdd();
            SET_AI_VALUE(Hazard, "add hazard", std::move(hazard));
        }
    }
    // Any one sensor firing is enough; each read is value-cached (dynobj scan,
    // dynobj aura check, 30yd trap scan, 15yd trigger scan).
    // The cloud's own centre test, ahead of the aura check: the step must fire
    // as the cloud forms, before its first 1 s tick lands. Creature-cast clouds
    // only, the same sensor the step-out uses, so the open world and PvP
    // against players are unchanged.
    std::vector<AoeHazardCircle> clouds;
    CollectDamagingDynObjHazards(ai, bot, clouds, true);
    for (AoeHazardCircle const& cloud : clouds)
    {
        if (InsideAoeHazard(cloud, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            return true;
    }
    if (AI_VALUE2(bool, "has area debuff", "self target"))
        return true;
    if (!AI_VALUE(std::list<ObjectGuid>, "nearest damaging traps").empty())
        return true;
    return !AI_VALUE(std::list<ObjectGuid>, "possible triggers").empty();
}

bool ReturnToStayPositionTrigger::IsActive()
{
    PositionEntry stayPosition = EffectiveStayPoint(ai, AI_VALUE(PositionMap&, "position")["stay"]);
    if (stayPosition.isSet() && stayPosition.mapId == bot->GetMapId())
    {
        // The walk's own question (StayWalkDueNow, PositionAction.cpp: the shared 3D rule and
        // back-off): the trigger and the action cannot disagree.
        return StayWalkDueNow(ai, bot, stayPosition);
    }

    return false;
}

bool ReturnToPullPositionTrigger::IsActive()
{
    PullStrategy const* strategy = PullStrategy::Get(ai);
    if (!strategy || !strategy->HasPullActionCompleted())
        return false;
    // Only a pull whose recorded intent is a return (a pullback command, or
    // the tank's own "pull back" for an automatic pull) sends the tank back.
    if (!strategy->IsPullBackIntent())
        return false;

    PositionMap& posMap = AI_VALUE(PositionMap&, "position");
    PositionEntry pullPosition = posMap["pull"];
    return pullPosition.isSet() && pullPosition.mapId == bot->GetMapId() &&
           bot->GetDistance(pullPosition.x, pullPosition.y, pullPosition.z) > sPlayerbotAIConfig.followDistance;
}

bool NoBuffAndComboPointsAvailableTrigger::IsActive()
{
    if (BuffTrigger::IsActive())
    {
        return AI_VALUE2(uint8, "combo", GetComboPointsTargetName()) >= comboPoints;
    }

    return false;
}

bool InPvpTrigger::IsActive()
{
    return ai->IsInPvp();
}

bool InPveTrigger::IsActive()
{
    return ai->IsInPve();
}

bool InRaidFightTrigger::IsActive()
{
    return ai->IsInRaid();
}

bool GreaterBuffOnPartyTrigger::IsActive()
{
    Unit* target = GetTarget();
    Player* targetPlayer = dynamic_cast<Player*>(target);
    if (!targetPlayer || !IsInGroup_Helper(bot, targetPlayer))
        return false;
    // The group cast must actually land on this member: without the reagent
    // (or the training) the cast fails and the 60 s group retry starts, so a
    // member the area buff can never cover would block its single buff too.
    // Donor UpgradeToGroupIfAppropriate checks the same two facts per cast.
    if (!ai->HasSpell(spell) || AI_VALUE2(uint32, "has reagents for", AI_VALUE2(uint32, "spell id", spell)) == 0)
        return false;
    if (!BuffOnPartyTrigger::IsActive())
        return false;
    // Issue #468: the group buff only pays off while the member lacks the
    // lower single-target buff too - unless that LONG one is expiring inside
    // the refresh window, in which case the group cast tops up both at once.
    // Force-rebuff pass: while a rebuff window is pending OOC, the LOWER
    // aura uses the window margin rule, not the 15 s refresh rule. The
    // predicate ("party member without aura" margin site) already selects a
    // member whose single is below margin; without this the trigger rejects
    // that member (single still above 15 s) while the single trigger is
    // blocked by group presence, so Prayer/GOTW/AB never top off in-window.
    // Donor has no greater trigger (upgrades at cast time via
    // UpgradeToGroupIfAppropriate); locally both levels exist, so the lower
    // check must match the margin rule that selected the member.
    if (lowerSpell.empty())
        return true;
    Aura* lower = ai->GetAura(lowerSpell, target, checkIsOwner);
    if (!bot->IsInCombat())
    {
        AiObjectContext* rebuffContext = ai->GetAiObjectContext();
        uint32 beginMs = rebuffContext->GetValue<int32>("manual int", "force rebuff begin ms")->Get();
        uint32 nowMs = WorldTimer::getMSTime();
        if (beginMs && ai::ForceRebuffPending(beginMs, nowMs))
            return ai::ForceRebuffBelowTarget(lower != nullptr, lower ? lower->GetDuration() : 0,
                lower ? lower->GetMaxDuration() : 0, beginMs, nowMs);
    }
    return ai::BuffNeedsRefresh(lower != nullptr, lower ? lower->GetDuration() : 0,
        lower ? lower->GetMaxDuration() : 0);
}

bool TargetOfAttacker::IsActive()
{
    return !AI_VALUE(std::list<ObjectGuid>, "attackers targeting me").empty();
}

bool TargetOfAttackerInRange::IsActive()
{
    const Unit* closestAttacker = AI_VALUE(Unit*, "closest attacker targeting me");
    return closestAttacker && bot->GetDistance(closestAttacker) <= (distance - sPlayerbotAIConfig.contactDistance);
}

bool TargetOfCastedAuraTypeTrigger::IsActive()
{
    const std::list<ObjectGuid>& attackers = AI_VALUE(std::list<ObjectGuid>, "attackers");
    for (const ObjectGuid& attackerGuid : attackers)
    {
        // Check against the given creature id
        Unit* attacker = ai->GetUnit(attackerGuid);
        if (attacker)
        {
            auto hasAuraType = [this](Spell const* s) {
                SpellInfo const* spellInfo = s ? s->m_spellInfo : nullptr;
                if (!spellInfo)
                    return false;
                for (size_t i = 0, n = std::min<size_t>(3, spellInfo->GetEffects().size()); i < n; ++i)
                {
                    SpellEffectInfo const& eff = spellInfo->GetEffects()[i];
                    if (eff.Effect == SPELL_EFFECT_APPLY_AURA && eff.ApplyAuraName == auraType)
                        return true;
                }
                return false;
            };
            const Spell* auraTypeSpell = nullptr;
            if (const Spell* genericSpell = attacker->GetCurrentSpell(CurrentSpellTypes::CURRENT_GENERIC_SPELL))
                if (hasAuraType(genericSpell))
                    auraTypeSpell = genericSpell;
            if (!auraTypeSpell)
                if (const Spell* channeledSpell = attacker->GetCurrentSpell(CurrentSpellTypes::CURRENT_CHANNELED_SPELL))
                    if (hasAuraType(channeledSpell))
                        auraTypeSpell = channeledSpell;

            if (auraTypeSpell)
            {
                // Compare the guid the cast holds: an attacker's cached unit-target pointer can point at a unit the map
                // freed this tick, and the bot itself is never freed while it reads.
                if (auraTypeSpell->m_targets.GetUnitTargetGUID() == bot->GetGUID())
                {
                    return true;
                }
            }
        }
    }

    return false;
}

bool BuffOnTargetTrigger::IsActive()
{
    const Unit* target = GetTarget();
    return target && target->HasAura(buffID);
}

bool DispelOnTargetTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (target)
    {
        const uint32 dispelMask = SpellInfo::GetDispelMask(dispelType);
        const std::vector<Aura*> auras = ai->GetAuras(target);
        for (const Aura* aura : auras)
        {
            SpellInfo const* spellInfo = aura->GetSpellInfo();
            if (spellInfo && ((1 << spellInfo->Dispel) & dispelMask))
            {
                return true;
            }
        }
    }

    return false;
}

bool SpellTargetTrigger::IsActive()
{
    if (IsSpellReady())
    {
        // Check for assigned targets
        const std::list<ObjectGuid>& possibleTargets = AI_VALUE(std::list<ObjectGuid>, targetsValue);
        if (!possibleTargets.empty())
        {
            for (const ObjectGuid& possibleTargetGuid : possibleTargets)
            {
                if (IsTargetValid(ai->GetUnit(possibleTargetGuid)))
                {
                    return true;
                }
            }
        }
        else
        {
            // Check for the default target
            if (IsTargetValid(GetTarget()))
            {
                return true;
            }
        }
    }

    return false;
}

bool SpellTargetTrigger::IsTargetValid(Unit* target)
{
    Player* targetPlayer = dynamic_cast<Player*>(target);
    return target &&
           ai->IsSafe(target) &&
           (bot == target || sServerFacade.GetDistance2d(bot, target) < sPlayerbotAIConfig.sightDistance) &&
           (targetPlayer && IsInGroup_Helper(bot, targetPlayer)) &&
           (!aliveCheck || !target->isDead()) &&
           (!auraCheck || !ai->HasAura(spell, target));
}

bool SpellTargetTrigger::IsSpellReady()
{
    uint32 spellId = AI_VALUE2(uint32, "spell id", spell);
    return spellId && sServerFacade.IsSpellReady(bot, spellId);
}

bool ItemTargetTrigger::IsTargetValid(Unit* target)
{
    if (SpellTargetTrigger::IsTargetValid(target))
    {
        if (itemAuraCheck)
        {
            const uint32 itemId = GetItemId();
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
            if (proto)
            {
                for (ItemEffectEntry const* effect : proto->Effects)
                {
                    if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE || effect->TriggerType == ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
                    {
                        uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
                        if (spellId > 0 && ai->HasAura(spellId, target))
                        {
                            return false;
                        }
                    }
                }

                return true;
            }
        }
        else
        {
            return true;
        }
    }

    return false;
}

bool ItemTargetTrigger::IsSpellReady()
{
    const uint32 itemId = GetItemId();
    if (!ai->HasCheat(BotCheatMask::item) && !bot->HasItemCount(itemId, 1))
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (proto)
    {
        for (ItemEffectEntry const* effect : proto->Effects)
        {
            if (effect->TriggerType == ITEM_SPELLTRIGGER_ON_USE || effect->TriggerType == ITEM_SPELLTRIGGER_ON_NO_DELAY_USE)
            {
                uint32 const spellId = tbhost::GetItemEffectSpellId(effect);
                if (spellId > 0)
                {
                    if (!sServerFacade.IsSpellReady(bot, spellId) ||
                        !sServerFacade.IsSpellReady(bot, spellId, itemId))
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

bool AtWarTrigger::IsActive()
{
    ReputationMgr& mgr = bot->GetReputationMgr();

    for (uint32 id = 0; id < sFactionStore.GetNumRows(); ++id)
    {
        const FactionEntry* factionEntry = sFactionStore.LookupEntry(id);

        if (!factionEntry)
            continue;

        FactionState const* repState = mgr.GetState(factionEntry);

        if (!repState)
            continue;

        if (!(repState->Flags.HasFlag(ReputationFlags::Visible)))
            continue;

        if (repState->Flags.HasFlag(ReputationFlags::Hidden))
            continue;

        if (repState->Flags.HasFlag(ReputationFlags::Header))
            continue;

        if (repState->Flags.HasFlag(ReputationFlags::Peaceful))
            continue;

        if (!(repState->Flags.HasFlag(ReputationFlags::AtWar)))
            continue;

        if (mgr.GetRank(factionEntry) < REP_HOSTILE)
            continue;

        return true;
    }

    return false;
}

// Deferred ready-check confirm is waiting (SOC-S5). Cheap first: config
// gate and anchor read only; no aura scans. The due verdict itself
// (grace/cap/casting) lives in the action's isUseful, so this trigger only
// says "a confirm is held". An anchor held past cap + slack (e.g. through
// combat, when this trigger stays quiet) is a dead check: clear it here so
// no stale confirm goes out when combat ends minutes later.
bool ForceRebuffPendingTrigger::IsActive()
{
    if (!sPlayerbotAIConfig.forceRebuffOnReadyCheck || bot->IsInCombat())
        return false;

    time_t anchor = context->GetValue<time_t>("manual time", ai::ReadyRebuffAnchorKey())->Get();
    if (anchor == time_t(0))
        return false;

    if (time(0) - anchor > ai::ReadyRebuffCapSec() + ai::ReadyRebuffExpirySlackSec())
    {
        context->GetValue<time_t>("manual time", ai::ReadyRebuffAnchorKey())->Set(time_t(0));
        return false;
    }
    return true;
}

// One-shot per pet identity (E01): ported from mod-playerbots NewPetTrigger,
// adapted to this core (only GetPet() exists — no GetGuardianPet, grep
// verified). Fires once per main-pet GUID change; an empty slot resets the
// latch so the next summon re-fires exactly once.
bool NewPetTrigger::IsActive()
{
    ObjectGuid current;
    if (Pet* pet = bot->GetPet())
        current = pet->GetGUID();

    if (current != lastPetGuid)
    {
        lastPetGuid = current;
        fired = false;
    }

    if (!current.IsEmpty() && !fired)
    {
        fired = true;
        return true;
    }

    return false;
}

bool PetAttackTrigger::IsActive()
{
    Pet* pet = bot->GetPet();
    Unit* target = PetAttackTarget(ai);
    if (!AttackAction::CanPetAttack(ai, pet, target))
        return false;

    // A channeling pet holds its spell (e.g. the succubus's Seduction):
    // re-ordering it to the DPS target moves it and breaks the channel.
    if (pet->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
        return false;

    if (pet->GetVictim() == target && pet->GetCharmInfo() && pet->GetCharmInfo()->IsCommandAttack())
        return false;

    return true;
}

bool DangerousEliteNearTrigger::IsActive()
{
    // Standing elites are already kept out of grind and travel picks by their
    // spawn point; only one that walks around comes to the bot.
    Creature* elite = dynamic_cast<Creature*>(AI_VALUE(Unit*, "dangerous elite"));
    return elite && elite->GetDefaultMovementType() != IDLE_MOTION_TYPE &&
        bot->IsWithinDist(elite, ai::ROAMING_ELITE_AVOID_YD);
}

bool VendorBetweenRunsTrigger::IsActive()
{
    return SellAction::BetweenRunsVendorEnabled() && SellAction::BetweenRunsVendorReady(ai);
}
