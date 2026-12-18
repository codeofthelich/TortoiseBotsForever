
#include "playerbot/playerbot.h"
#include "ClassStrategy.h"
#include "playerbot/WandPolicy.h"
#include "playerbot/strategy/actions/GenericSpellActions.h"
#include "playerbot/strategy/triggers/GenericTriggers.h"
#include "playerbot/ServerFacade.h"
#include "host/TbSpellHelpers.h"
#include "SpellMgr.h"

using namespace ai;

namespace
{
bool WandCanShootTarget(PlayerbotAI* ai, Player* bot, Unit* target)
{
    if (!ai || !bot || !target || target == bot || !target->IsAlive() || target->GetMapId() != bot->GetMapId())
        return false;
    if (!HasWandEquipped(bot))
        return false;
    SpellInfo const* const info = sSpellMgr->GetSpellInfo(WAND_SHOOT_SPELL_ID, DIFFICULTY_NONE);
    if (!info)
        return false;
    float range = ai->GetRange("spell");
    float spellRange = 0.0f;
    if (ai->GetSpellRange("shoot", &spellRange))
        range = spellRange;
    bool const inReach = SpellInCastReach(ai, bot, target, "shoot", range, info);
    return WandCanShoot(true, true, sServerFacade.IsWithinLOSInMap(bot, target), inReach);
}

bool ManaDamageSpell(Player* bot, SpellInfo const* info)
{
    if (!bot || !info || TbSpellHelpers::PowerType(info) != POWER_MANA ||
        TbSpellHelpers::PowerCost(info, bot) == 0)
        return false;
    for (size_t i = 0; i < std::min<size_t>(MAX_EFFECT_INDEX, info->GetEffects().size()); ++i)
    {
        SpellEffectInfo const& eff = info->GetEffects()[i];
        if (eff.Effect == SPELL_EFFECT_SCHOOL_DAMAGE)
            return true;
        if (eff.Effect == SPELL_EFFECT_APPLY_AURA && eff.ApplyAuraName == SPELL_AURA_PERIODIC_DAMAGE)
            return true;
    }
    return false;
}
}

float WandManaMultiplier::GetValue(Action* action)
{
    if (!action)
        return 1.0f;
    Player* const bot = ai->GetBot();
    if (!bot || !IsWandCasterClass(bot->GetClass()))
        return 1.0f;
    CastSpellAction* const cast = dynamic_cast<CastSpellAction*>(action);
    if (!cast || dynamic_cast<CastHealingSpellAction*>(action) || dynamic_cast<CastShootAction*>(action))
        return 1.0f;
    SpellInfo const* const info = sSpellMgr->GetSpellInfo(cast->GetSpellID(), DIFFICULTY_NONE);
    if (!ManaDamageSpell(bot, info) || !HasWandEquipped(bot))
        return 1.0f;

    bool const hasMana = bot->GetMaxPower(POWER_MANA) > 0;
    bool const healer = ai->ContainsStrategy(STRATEGY_TYPE_HEAL);
    bool const lowMana = WandLowMana(hasMana, AI_VALUE2(uint8, "mana", "self target"), healer,
        sPlayerbotAIConfig.lowMana, sPlayerbotAIConfig.healerWandManaPct);
    bool finish = false;
    Unit* const current = AI_VALUE(Unit*, "current target");
    if (current && current->IsAlive() && !bot->GetGroup())
        finish = FinishWithWand(true, current->GetHealth(), WandAverageDamage(bot));
    if (!lowMana && !finish)
        return 1.0f;
    if (finish && !lowMana)
    {
        Unit* const target = action->GetTarget();   // Action::GetTarget is public; CastSpellAction narrows it to protected
        if (target && target != current)
            return 1.0f;
    }
    // A wand that really cannot shoot (no usable wand, live target, line of
    // sight or reach) must not veto the nuke. Do not ask the shoot action's
    // cast probe here: it answers NOT_READY during the bot's own GCD and
    // would hand the turn to a mana nuke at low mana for a GCD after every cast.
    bool const wandCanShoot = WandCanShootTarget(ai, bot, current);
    return WandSuppressesNuke(lowMana, finish, true, wandCanShoot) ? 0.0f : 1.0f;
}


void ClassStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    // Every class rotation carries this strategy, so any bot actually swinging
    // in melee (melee kit, hunter close mode, a caster out of mana) turns in
    // place when its armed swing target slips behind it. The trigger gates on
    // an armed melee swing on the current target, alive and in melee reach,
    // and the action stays below the normal cast rows.
    triggers.push_back(new TriggerNode(
        "not facing target",
        NextAction::array(0, new NextAction("set facing", ACTION_NORMAL - 2), NULL)));

    // The damage memory outranks the normal rotation and the reselect row: a bot
    // hit by a unit no target chain resolved (unseen, unreachable, dropped by
    // possible attack targets) answers it here instead of standing targetless
    // until it dies. It only fires when no other live fight is held, so the
    // combat rotation is not interrupted.
    triggers.push_back(new TriggerNode(
        "self defence needed",
        NextAction::array(0, new NextAction("defend self", ACTION_EMERGENCY + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "invalid target",
        NextAction::array(0, new NextAction("select new target", ACTION_EMERGENCY),
            new NextAction("reach leader", ACTION_EMERGENCY - 1.0f), NULL)));

    triggers.push_back(new TriggerNode(
        "mounted",
        NextAction::array(0, new NextAction("check mount state", ACTION_EMERGENCY), NULL)));

    triggers.push_back(new TriggerNode(
        "very often",
        NextAction::array(0, new NextAction("use lightwell", ACTION_LIGHT_HEAL), NULL)));

    triggers.push_back(new TriggerNode(
        "combat long stuck",
        NextAction::array(0, new NextAction("unstuck", ACTION_IDLE + 0.1f), NULL)));

    triggers.push_back(new TriggerNode(
        "combat stuck",
        NextAction::array(0, new NextAction("unstuck", ACTION_IDLE), NULL)));
}

void ClassStrategy::InitCombatMultipliers(std::list<Multiplier*>& multipliers)
{
    multipliers.push_back(new WandManaMultiplier(ai));
}

void ClassStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    // A travelling bot is hit as often as a fighting one. The grind row that
    // carries revenge sits at 5.0 and loses to every travel request (6.3-6.99);
    // this order wins instead, and answers a unit that hit the bot or is
    // fighting the bot's totem/pet (neither enters the bot's attacker set).
    triggers.push_back(new TriggerNode(
        "self defence needed",
        NextAction::array(0, new NextAction("defend self", ACTION_EMERGENCY + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "very often",
        NextAction::array(0, new NextAction("check mount state", ACTION_IDLE), new NextAction("check values", 0.5f), NULL)));
}

void ClassStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "combat start",
        NextAction::array(0, new NextAction("set combat state", ACTION_PASSTROUGH + 10), NULL)));

    triggers.push_back(new TriggerNode(
        "combat end",
        NextAction::array(0, new NextAction("set non combat state", ACTION_PASSTROUGH + 10), NULL)));

    triggers.push_back(new TriggerNode(
        "death",
        NextAction::array(0, new NextAction("set dead state", ACTION_PASSTROUGH + 10), NULL)));

    triggers.push_back(new TriggerNode(
        "resurrect",
        NextAction::array(0, new NextAction("set non combat state", ACTION_PASSTROUGH + 10), NULL)));
}

void ClassStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "random",
        NextAction::array(0, new NextAction("free action potion", ACTION_HIGH), NULL)));
}

void ClassPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPvpStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPvpStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPveStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassPveStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassRaidStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{

}

void ClassRaidStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoeStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "melee very high aoe",
        NextAction::array(0, new NextAction("goblin sapper", ACTION_HIGH + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "ranged medium aoe",
        NextAction::array(0, new NextAction("throw grenade", ACTION_HIGH), NULL)));
}

void AoeStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoeRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void AoeRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CureStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CureStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CurePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CurePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CurePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CurePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CureRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CureRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void CcRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BuffRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "often",
        NextAction::array(0, new NextAction("use trinket", ACTION_HIGH), NULL)));
}

void BoostStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void BoostRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void StealthRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffhealRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    // Every damage spell of the kit can be refused at the same target (a
    // cast blocked by movement, line of sight, a locked spell school) while
    // the fight goes on. A solo healer still has its weapon, and this row
    // swings it instead of standing in a fight that never ends; a grouped
    // healer never runs it (ArmsMeleeSwing leaves the swing off).
    triggers.push_back(new TriggerNode(
        "healer should attack",
        NextAction::array(0, new NextAction("melee", ACTION_IDLE), NULL)));
}

void OffdpsStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{

}

void OffdpsRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{

}



void SpecPlaceholderStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "in pve",
        NextAction::array(0, new NextAction("update pve strats", ACTION_PASSTROUGH), NULL)));

    triggers.push_back(new TriggerNode(
        "in pvp",
        NextAction::array(0, new NextAction("update pvp strats", ACTION_PASSTROUGH), NULL)));

    triggers.push_back(new TriggerNode(
        "in raid fight",
        NextAction::array(0, new NextAction("update raid strats", ACTION_PASSTROUGH), NULL)));
}

void SpecPlaceholderStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode(
        "in pve",
        NextAction::array(0, new NextAction("update pve strats", ACTION_PASSTROUGH), NULL)));

    triggers.push_back(new TriggerNode(
        "in pvp",
        NextAction::array(0, new NextAction("update pvp strats", ACTION_PASSTROUGH), NULL)));

    triggers.push_back(new TriggerNode(
        "in raid fight",
        NextAction::array(0, new NextAction("update raid strats", ACTION_PASSTROUGH), NULL)));
}
