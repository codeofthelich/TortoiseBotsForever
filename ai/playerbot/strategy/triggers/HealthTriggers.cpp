
#include "playerbot/playerbot.h"
#include "HealthTriggers.h"

#include <algorithm>
#include "ObjectAccessor.h"
#include "playerbot/policy/heal/HealingCastPolicy.h"
#include "playerbot/policy/heal/HealPacePolicy.h"
#include "playerbot/policy/heal/GroupHealPolicy.h"
#include "playerbot/policy/heal/HealerRestPolicy.h"
#include "playerbot/SurvivePolicy.h"
#include "playerbot/policy/combat/MealGatePolicy.h"
#include "playerbot/GroupMembers.h"
#include "playerbot/strategy/values/AoeHealReach.h"
#include "playerbot/strategy/actions/BossTacticsActions.h"

using namespace ai;

namespace
{
// What one effect of a cast would do to its target, as the cast computes it for the spell's own effect row; an effect
// index the spell does not have does nothing.
int32 SpellEffectDamage(Spell* spell, uint32 effect, Unit* target)
{
    SpellInfo const* info = spell->GetSpellInfo();
    if (!info || effect >= info->GetEffects().size())
        return 0;
    return static_cast<int32>(spell->CalculateDamage(info->GetEffect(static_cast<SpellEffIndex>(effect)), target));
}

// The mana a cast costs: the mana entry among the spell's power costs.
uint32 SpellManaCost(Spell const* spell)
{
    uint32 mana = 0;
    for (SpellPowerCost const& cost : spell->GetPowerCost())
        if (cost.Power == POWER_MANA && cost.Amount > 0)
            mana += static_cast<uint32>(cost.Amount);
    return mana;
}

// Any live party member (or the bot itself) in the danger band: a top-up
// must never wait behind a drink while somebody is below the low-health line.
bool PartyMemberBelowLowHealth(Player* bot)
{
    if (!bot)
        return false;
    if (bot->GetHealthPct() < sPlayerbotAIConfig.lowHealth)
        return true;

    Group* const group = bot->GetGroup();
    if (!group)
        return false;

    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || !member->IsInWorld() || !member->IsAlive() ||
            member->GetMapId() != bot->GetMapId())
            continue;
        if (member->GetHealthPct() < sPlayerbotAIConfig.lowHealth)
            return true;
    }
    return false;
}

// A real fight (combat flag with a victim or an attacker, the same test as
// IsGroupMemberNearInCombat) on any same-map party member blocks the rest-first
// deferral, so a distant pulled member is still healed by the far-row heals.
bool PartyMemberInRealCombat(Player* bot)
{
    if (!bot || sServerFacade.IsInCombat(bot))
        return true;

    Group* const group = bot->GetGroup();
    if (!group)
        return false;

    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || !member->IsInWorld() || !member->IsAlive() ||
            member->GetMapId() != bot->GetMapId())
            continue;
        if (sServerFacade.IsInCombat(member) && (member->GetVictim() || !member->getAttackers().empty()))
            return true;
    }
    return false;
}

// #1296: a live attacker has a same-map party member (or that member's pet) as its victim. Unlike the combat flags
// this ignores a mob that keeps the party in combat without fighting anybody (a water mob that cannot reach them).
bool PartyUnderAttack(Player* bot)
{
    auto attacked = [](Unit* unit) -> bool
    {
        if (!unit || !unit->IsInWorld() || !unit->IsAlive())
            return false;
        for (Unit* attacker : unit->getAttackers())
            if (attacker && attacker->IsAlive() && attacker->GetVictim() == unit)
                return true;
        return false;
    };
    if (!bot)
        return false;
    if (attacked(bot) || attacked(bot->GetPet()))
        return true;
    Group* const group = bot->GetGroup();
    if (!group)
        return false;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || member == bot || member->GetMapId() != bot->GetMapId())
            continue;
        if (attacked(member) || attacked(member->GetPet()))
            return true;
    }
    return false;
}

// Mirrors DrinkAction/EatAction's GroupIsFighting gate (MealGatePolicy.h):
// has attackers, a near member in a real fight, or the run's fight mark.
bool MealGateHolds(PlayerbotAI* ai)
{
    AiObjectContext* const context = ai->GetAiObjectContext();
    return MealBlocked(
        context->GetValue<bool>("has attackers")->Get(),
        ai->IsGroupMemberNearInCombat(),
        (uint32)context->GetValue<int32>("manual int", "run fight until ms")->Get(),
        WorldTimer::getMSTime());
}
}  // namespace

bool ai::HealerRestDefersTopUp(PlayerbotAI* ai)
{
    if (!ai || !ai->GetBot())
        return false;

    Player* const bot = ai->GetBot();
    bool const healer = ai->ContainsStrategy(STRATEGY_TYPE_HEAL);
    bool const usesMana = bot->GetMaxPower(POWER_MANA) > 0;
    if (!healer || !usesMana)
        return false;

    AiObjectContext* const context = ai->GetAiObjectContext();
    uint8 const manaNow = context->GetValue<uint8>("mana", "self target")->Get();
    // #1296 safety net (HealerDryHold): nearly dry and nobody is being hit, so the top-ups wait for mana.
    {
        Value<bool>* const dry = context->GetValue<bool>("manual bool", "healer dry hold");
        bool const was = dry->Get();
        bool const hold = (manaNow < HealerDryResumePct || was) &&
            HealerDryHold(PartyUnderAttack(bot), manaNow, was);
        if (hold != was)
            dry->Set(hold);
        if (hold)
            return true;
    }

    HealerRestState state{};
    state.healer = healer;
    state.usesMana = usesMana;
    state.manaPct = context->GetValue<uint8>("mana", "self target")->Get();
    state.drinkingNow = ai->HasSeatedMeal(true);
    state.drinkUnfinished = context->GetValue<bool>("drink unfinished")->Get();
    state.drinkStopPct = (uint8)(context->GetValue<bool>("rest to full")->Get() ? 100 :
        DrinkStopManaPct(ai->HasCheat(BotCheatMask::item), sPlayerbotAIConfig.almostFullHealth));
    state.drinkStartPct = HealerRestStartManaPct;
    if (!HealerRestWanted(state.manaPct, state.drinkStartPct, state.drinkStopPct,
            state.drinkingNow, state.drinkUnfinished))
        return false;

    bool const mealBlocked = MealGateHolds(ai);
    state.anyoneInCombat = sServerFacade.IsInCombat(bot) || mealBlocked || PartyMemberInRealCombat(bot);
    if (state.anyoneInCombat)
        return false;
    state.anyoneBelowLowHealth = PartyMemberBelowLowHealth(bot);
    if (state.anyoneBelowLowHealth)
        return false;
    state.canDrinkNow = !mealBlocked && context->GetValue<bool>("should drink")->Get();
    state.hasDrink = state.drinkingNow || ai->HasCheat(BotCheatMask::item) ||
        !context->GetValue<std::list<Item*>>("inventory items", "drink")->Get().empty();
    return HealerShouldRestBeforeTopUp(state);
}

float HealthInRangeTrigger::GetValue()
{
    return AI_VALUE2(uint8, "health", GetTargetName());
}

bool HealthInRangeTrigger::IsActive()
{
    bool healthCheck = false;
    if (ai->HasStrategy("preheal", BotState::BOT_STATE_COMBAT))
    {
        Unit* target = GetTarget();
        if (target)
        {
            uint32 incDmg = AI_VALUE2(uint32, "incoming damage", GetTargetName());
            if (incDmg)
            {
                float healthPercent = GetValue();
                float incDmgPercent = float(float(incDmg) / float(target->GetMaxHealth())) * 100;
                float healthPredict = healthPercent;
                if (incDmgPercent >= healthPercent)
                    healthPredict = 0.f;
                else
                    healthPredict = healthPercent - incDmgPercent;

                healthCheck = healthPredict < maxValue && healthPredict >= minValue;
                if (healthCheck && ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
                {
                    std::string msg = GetTargetName() + " hp: " + std::to_string(healthPercent) + ", predicted: " + std::to_string(healthPredict);
                    ai->TellPlayerNoFacing(GetMaster(), msg);
                }
            }
            else
                healthCheck = ValueInRangeTrigger::IsActive();
        }
    }
    else
        healthCheck = ValueInRangeTrigger::IsActive();

    return healthCheck
        && !AI_VALUE2(bool, "dead", GetTargetName())
        && (!isTankRequired || (GetTarget()->IsPlayer() && ai->IsTank((Player*)GetTarget(), false)));
}

// The medium and almost-full bands are top-ups, not danger heals: out of
// combat, while nobody is in combat and nobody is below the low-health line,
// a low-mana healer drinks first (HealerRestPolicy.h). Critical and low
// triggers stay untouched, so danger always heals immediately.
bool MediumHealthTrigger::IsActive()
{
    return HealthInRangeTrigger::IsActive() && !HealerRestDefersTopUp(ai);
}

bool AlmostFullHealthTrigger::IsActive()
{
    return HealthInRangeTrigger::IsActive() && !HealerRestDefersTopUp(ai);
}

bool PartyMemberMediumHealthTrigger::IsActive()
{
    return PartyMemberLowHealthTrigger::IsActive() && !HealerRestDefersTopUp(ai);
}

// This is the top-up tier - a party member between mediumHealth and
// almostFullHealth, so between 70 and 90 percent by default. It is the tier that
// fires most often by a wide margin, and a heal cast at 85 percent costs the same
// mana as the one that saves somebody at 20. Once the healer's own mana is no
// longer comfortable, that trade stops being worth making: skip the tier and keep
// what is left for the ones below it, which are deliberately untouched and will
// still fire at any mana level. The mana rule itself is HealTopUpAllowedFor: today
// it is `mediumMana`; a live `heal_reserve` boss row (DungeonRunHealReserve) raises
// it to the row's percent outside the row's release window.
bool PartyMemberAlmostFullHealthTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (!HealTopUpAllowedFor(ai, bot, target))
        return false;

    return PartyMemberLowHealthTrigger::IsActive() && !HealerRestDefersTopUp(ai);
}

bool FastDamageHealTrigger::IsActive()
{
    Unit* target = GetTarget();
    if (!target || AI_VALUE2(bool, "dead", GetTargetName()))
        return false;
    if (checkTopUp && !HealTopUpAllowedFor(ai, bot, target))
        return false;
    float const healthPercent = GetValue();
    if (healthPercent >= maxValue || healthPercent < minValue)
        return false;
    if (!target->GetMaxHealth())
        return false;
    uint32 const incDmg = AI_VALUE2(uint32, "incoming damage", GetTargetName());
    HealPaceState const state{
        healthPercent,
        float(incDmg) / float(target->GetMaxHealth()) * 100.0f,
        slowCastSeconds,
        float(AI_VALUE2(uint8, "mana", "self target")),
        float(sPlayerbotAIConfig.mediumMana),
        float(sPlayerbotAIConfig.lowHealth),
        float(sPlayerbotAIConfig.criticalHealth),
        float(sPlayerbotAIConfig.mediumHealth)};
    return PickPacedHeal(state) == HealPaceChoice::Flash;
}

bool PartyMemberDeadTrigger::IsActive()
{
	return GetTarget();
}

bool DeadTrigger::IsActive()
{
    return AI_VALUE2(bool, "dead", GetTargetName());
}

bool AoeHealTrigger::IsActive()
{
    return AI_VALUE2(uint8, "aoe heal", type) >= count;
}

bool AoeHealInReachTrigger::IsActive()
{
    Unit* centre = aroundSelf ? (Unit*)bot : AI_VALUE(Unit*, "party member to heal");
    if (!centre)
        return false;
    return CountHurtGroupMembersInReach(ai, centre, radiusYd, maxHealthPct, sameSubGroupAsCentre) >= minHurt;
}

bool AoeInGroupTrigger::IsActive()
{
    Group* group = bot->GetGroup();
    if (!group)
        return false;

    // Near count on the same 30y heal radius the AoeHealValue scans, so a
    // far-away raid subgroup cannot arm the gate for a 5-man clump.
    // LiveGroupMembers resolves through the ObjectAccessor (never a stale
    // GroupReference pointer), matching our other group scans.
    uint32 nearMembers = 0;
    for (Player* member : LiveGroupMembers(group))
    {
        if (!member || !member->IsInWorld() || member->GetMapId() != bot->GetMapId())
            continue;
        if (sServerFacade.GetDistance2d(bot, member) > 30.0f)
            continue;
        ++nearMembers;
    }

    uint8 hurt = AI_VALUE2(uint8, "aoe heal", type);
    return ShouldGroupHeal(nearMembers, hurt);
}

bool HealTargetFullHealthTrigger::IsActive()
{
    Spell* currentSpell = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    // Native Spell::Update counts down normal cast bars in PREPARING. CASTING
    // is the channel phase, after mana was spent; the old check missed normal heals.
    if (!currentSpell || currentSpell->getState() != SPELL_STATE_PREPARING || !currentSpell->GetTimer())
        return false;

    SpellInfo const* info = currentSpell->m_spellInfo;
    if (!info || info->IsChanneled() || info->IsAffectingArea())
        return false;

    bool directHeal = false;
    for (size_t effect = 0, n = std::min<size_t>(3, info->GetEffects().size()); effect < n; ++effect)
    {
        SpellEffectInfo const& eff = info->GetEffects()[effect];
        if (!eff.Effect)
            continue;
        if (eff.ChainTargets > 1 ||
            (eff.Effect != SPELL_EFFECT_HEAL &&
             eff.Effect != SPELL_EFFECT_HEAL_MAX_HEALTH &&
             eff.Effect != SPELL_EFFECT_HEAL_MECHANICAL))
            return false;
        directHeal = true;
    }
    // Hybrid heals such as Regrowth may still supply a wanted HoT at full health.
    if (!directHeal)
        return false;

    // The cast's cached unit-target pointer is refreshed only in the bot's next Spell::update, and the map frees a unit
    // removed in this tick, so resolve the guid the cast holds: a target that left the world reads none.
    ObjectGuid const targetGuid = currentSpell->m_targets.GetUnitTargetGUID();
    Unit* target = !targetGuid.IsEmpty() ? ObjectAccessor::GetUnit(*bot, targetGuid) : nullptr;
    if (!target || !target->IsInWorld() || !target->IsAlive() || target->GetMap() != bot->GetMap())
        return false;

    if (target->GetHealthPct() <= 90.0f)
        return false;

    uint64 incomingDamage = 0;
    if (ai->HasStrategy("preheal", BotState::BOT_STATE_COMBAT))
    {
        // Use the actual in-flight target, not the selector's next cached target.
        for (Unit* attacker : target->getAttackers())
            if (attacker->IsWithinMeleeRange(target))
                incomingDamage += uint32((attacker->GetWeaponDamageRange(BASE_ATTACK, MINDAMAGE) +
                    attacker->GetWeaponDamageRange(BASE_ATTACK, MAXDAMAGE)) / 2);
    }

    uint64 healValue = 0;
    if (target->GetHealth() < target->GetMaxHealth() || incomingDamage)
    {
        for (size_t effect = 0, n = std::min<size_t>(3, info->GetEffects().size()); effect < n; ++effect)
        {
            if (!info->GetEffects()[effect].Effect)
                continue;
            int32 const amount = SpellEffectDamage(currentSpell, effect, target);
            if (amount > 0)
                healValue += static_cast<uint32>(amount);
        }
    }

    HealingCastState const cast{true, directHeal, currentSpell->GetTimer(),
        target->GetHealth(), target->GetMaxHealth(), incomingDamage, healValue};
    if (!ShouldCancelWastefulHeal(cast))
        return false;
    if (ai->HasStrategy("debug", BotState::BOT_STATE_NON_COMBAT))
    {
        std::string msg = "target healed, can save " + std::to_string(SpellManaCost(currentSpell)) +
            " mana, cast left: " + std::to_string(currentSpell->GetTimer()) + "ms";
        ai->TellPlayerNoFacing(GetMaster(), msg);
    }
    return true;
}
