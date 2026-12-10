
#include "playerbot/playerbot.h"
#include "host/TbSpellHelpers.h"
#include "playerbot/policy/class/ArcaneRupturePolicy.h"
#include "playerbot/policy/class/FlamestrikeWindowPolicy.h"
#include "playerbot/policy/class/MageAoeSafetyPolicy.h"
#include "playerbot/strategy/values/LastSpellCastValue.h"
#include "playerbot/policy/class/HeatingUpPolicy.h"
#include "playerbot/policy/class/HotStreakPolicy.h"
#include "playerbot/strategy/values/AoeValues.h"
#include "playerbot/strategy/values/TargetValue.h"
#include "MageTriggers.h"
#include "MageActions.h"

using namespace ai;

bool BlinkBackTrigger::IsActive()
{
    // Blink spell id 1953; ready check keeps the escape for when it can run.
    if (!sServerFacade.IsSpellReady(bot, 1953))
        return false;
    // Rooted/stunned handled by the plain blink node above (EMERGENCY).
    if (bot->HasAuraType(SPELL_AURA_MOD_ROOT) || bot->HasAuraType(SPELL_AURA_MOD_STUN))
        return false;
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
        return false;
    // Only a mob that is attacking the mage is a kiting threat. A target
    // the tank holds can come within 8 yd while the mage walks up to cast;
    // blinking away from it lands the mage out of cast (and CC) reach.
    if (target->GetVictim() != bot)
        return false;
    // Inside ~8 yd melee reach of the bot: blink away, then resume nuking.
    return sServerFacade.GetDistance2d(bot, target) <= 8.0f;
}

namespace
{
// Forever proc auras. Both talents name their passive and their proc aura
// alike, so a name check would read the permanent passive instead.
uint32 const MISSILE_BARRAGE_PROC = 400589;  // Missile Barrage talent, 15 s
uint32 const FINGERS_OF_FROST_PROC = 400669; // Fingers of Frost talent, 15 s
// Too little mana for this nuke (NukeUnaffordable, WandPolicy.h); false for
// a spell the bot does not know or one that costs no mana.
bool ManaShortForNuke(PlayerbotAI* ai, Player* bot, std::string const& nuke)
{
    // A mana pool, whatever is left of it (0 included).
    if (nuke.empty() || bot->GetMaxPower(POWER_MANA) == 0)
        return false;
    uint32 const spellId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", nuke)->Get();
    if (!spellId)
        return false;
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!spellInfo || TbSpellHelpers::PowerType(spellInfo) != POWER_MANA)
        return false;
    uint32 const cost = TbSpellHelpers::PowerCost(spellInfo, bot);
    return NukeUnaffordable(true, bot->GetPower(POWER_MANA), cost);
}

// True when casting this nuke at the target is refused as IMMUNE, which is
// what the reflect guard answers for a spell the unit reflects
// (PlayerbotAISpells.cpp, SpellReflectPolicy.h). False without a target or a
// spell the bot knows. The probe ignores range, combat and mount like the
// wand stop's own spell probe, so only the target's immunity answers.
bool NukeImmuneOn(PlayerbotAI* ai, std::string const& nuke, Unit* target)
{
    if (!target)
        return false;
    uint32 const spellId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", nuke)->Get();
    if (!spellId)
        return false;
    SpellCastResult r = SPELL_CAST_OK;
    ai->CanCastSpell(nuke, target, 0, nullptr, false, false, false, &r);
    return r == SPELL_FAILED_IMMUNE;
}

// The filler (default action) of the mage's spec placeholder strategy.
std::string SpecFillerNuke(PlayerbotAI* ai)
{
    if (ai->HasStrategy("arcane", BotState::BOT_STATE_COMBAT))
        return "arcane missiles";
    if (ai->HasStrategy("fire", BotState::BOT_STATE_COMBAT))
        return "fireball";
    if (ai->HasStrategy("frost", BotState::BOT_STATE_COMBAT))
        return "frostbolt";
    return "";
}
}

bool WandBlocksNukeTrigger::IsActive()
{
    if (!IsWanding())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
        return false;

    // The raid strategy wands on purpose while the mage holds aggro
    // ("has aggro" -> shoot, MageRaidStrategy); leave that wand alone.
    bool const keepWandForThreat = RaidAggroWand();
    if (keepWandForThreat)
        return false;

    // Below 5% mana the "no mana" -> shoot row (MageStrategy) wands on purpose.
    bool const noManaRowActive = NoManaRowActive();
    if (noManaRowActive)
        return false;

    // Near the tank's threat the "threat" multiplier vetoes the nukes, so
    // stopping a running wand would only leave the mage idle. The veto no
    // longer starts the wand (the nukes have no "shoot" fallback).
    bool const nukeThreatVetoed = ThreatVetoesNuke();
    if (nukeThreatVetoed)
        return false;

    WandState state{
        true,
        BetterWandSpellProbe(ProbeSpell("frostbolt", target), ProbeSpell("fireball", target)),
        keepWandForThreat,
        noManaRowActive,
        WandSpellProbe::Blocked,
        nukeThreatVetoed};
    // The "<filler> unaffordable" row owns this wand: too little mana for
    // the filler, or an immune filler (the reflect guard's answer). Arcane/
    // fire fall back to Frostbolt before the wand, so the immune side owns
    // the wand only while Frostbolt is refused the same way; frost's filler
    // is Frostbolt already.
    std::string const filler = SpecFillerNuke(ai);
    state.manaShortRowActive = ManaShortForNuke(ai, bot, filler) &&
        (filler == "frostbolt" || ManaShortForNuke(ai, bot, "frostbolt"));
    state.manaShortRowActive = state.manaShortRowActive || ai::ImmuneRowOwnsWand(NukeImmuneOn(ai, filler, target), NukeImmuneOn(ai, "frostbolt", target), filler == "frostbolt");
    return ShouldStopWandToCast(state);
}

bool NukeUnaffordableTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    return ai::WandForUnusableNuke(ManaShortForNuke(ai, bot, nuke), NukeImmuneOn(ai, nuke, target));
}

bool AnyMageArmorTrigger::IsActive()
{
    if (ai::BuffTriggerMountGated(bot, ai))
        return false;
    Unit* target = GetTarget();
    return !ai->HasAura("ice armor", target) &&
           !ai->HasAura("frost armor", target) &&
           !ai->HasAura("mage armor", target);
}

bool MageArmorTrigger::IsActive()
{
    if (ai::BuffTriggerMountGated(bot, ai))
        return false;
    Unit* target = GetTarget();
    return !ai->HasAura("mage armor", target);
}

bool IceArmorTrigger::IsActive()
{
    if (ai::BuffTriggerMountGated(bot, ai))
        return false;
    Unit* target = GetTarget();
    return !ai->HasAura("ice armor", target) &&
           !ai->HasAura("frost armor", target);
}

bool ManaShieldTrigger::IsActive()
{
    if (!ai->HasSpell("mana shield"))
        return false;

    return !ai->HasAura("mana shield", bot) && AI_VALUE2(uint8, "mana", "self target") > sPlayerbotAIConfig.mediumMana;
}

bool MissileBarrageTrigger::IsActive()
{
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive() || !ai->HasSpell("arcane missiles"))
        return false;
    return ai->HasAura(MISSILE_BARRAGE_PROC, bot);
}

bool IceLanceTrigger::IsActive()
{
    if (!SpellCanBeCastedTrigger::IsActive())
        return false;

    Unit* target = GetTarget();
    if (!target || !target->IsAlive())
        return false;
    return sServerFacade.IsFrozen(target) || ai->HasAura(FINGERS_OF_FROST_PROC, bot);
}

bool HotStreakTrigger::IsActive()
{
    // Proc auras only (51930/51931): the talent auras 51927/51928 share
    // the "Hot Streak" name and sit on the bot permanently, so a
    // name-based HasAura check would fire on every tick for any talented
    // bot. Turtle's proc stacks cast-time reduction (5 stacks ≈ instant);
    // fire only at full stacks so a 1-stack proc is not spent early.
    HotStreakState state{false, 0, false, 0};
    if (Aura* aura = ai->GetAura(HOT_STREAK_PROC_RANK_1, bot))
    {
        state.hasProcRank1 = true;
        state.procRank1Stacks = aura->GetStackAmount();
    }
    if (Aura* aura = ai->GetAura(HOT_STREAK_PROC_RANK_2, bot))
    {
        state.hasProcRank2 = true;
        state.procRank2Stacks = aura->GetStackAmount();
    }
    return ShouldCastHotStreakPyroblast(state);
}

bool HeatingUpTrigger::IsActive()
{
    // The Pyroblast lands on the current target; this trigger's own target is
    // the bot, so it cannot answer whether there is something to hit.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
        return false;
    if (!ai->HasSpell("pyroblast"))
        return false;

    // Own aura only: the proc is the bot's charge, not something another
    // mage's crit put there.
    Aura* aura = ai->GetAura(HEATING_UP_PROC, bot);
    if (!aura)
        return false;

    // The stack cap is the spell's own StackAmount (CumulativeAura, 3 on 70959); a store without the row
    // (0) accepts any stack rather than never firing. A partial stack is spent once the aura is about to
    // expire, which is the branch that makes the row fire at the bots' crit rate.
    SpellInfo const* proc = aura->GetSpellInfo();
    HeatingUpState state{true, aura->GetStackAmount(), aura->GetDuration()};
    return ShouldCastHeatingUpPyroblast(state, proc ? proc->StackAmount : 0);
}

bool NoImprovedScorchDebuffTrigger::IsActive()
{
    // Fire Vulnerability talent ranks (Turtle ids, same set as
    // NoFireVulnerabilityTrigger).
    if (!bot->HasSpell(11095) && !bot->HasSpell(12872) && !bot->HasSpell(12873) && !bot->HasSpell(12874) && !bot->HasSpell(12875))
        return false;

    Unit* target = GetTarget();
    if (!target || !target->IsAlive() || target->IsPlayer())
        return false;

    // Fire Vulnerability debuff (22959) missing: open with Scorch. Stack and
    // refresh upkeep stays with NoFireVulnerabilityTrigger.
    return ai->GetAura(22959, target) == nullptr;
}

bool ArcanePowerTrigger::IsActive()
{
    // Tortoise 1.18.1 Arcane Power (12042) drains max mana every second for its
    // full duration and kills the caster below 10% mana. The aura has
    // SPELL_ATTR_CANT_CANCEL ("cannot be cancelled"), so no ongoing rescue by
    // aura removal is possible. Gate activation conservatively; the action
    // repeats the same mana floor as defense in depth.
    if (!BuffTrigger::IsActive())
        return false;

    if (!ai->IsStateActive(BotState::BOT_STATE_COMBAT))
        return false;

    // Require a live enemy target so the risk buys damage, not idle drain.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
        return false;

    // 20s duration at ~1% max mana/s drain = ~20% plus cast costs under
    // reduced regen. 70% start keeps the bot above the 10% lethal floor
    // through a normal burst window. Revisit only with measured mana data.
    if (!AI_VALUE2(bool, "has mana", "self target"))
        return false;

    return AI_VALUE2(uint8, "mana", "self target") >= 70;
}

bool IciclesTrigger::IsActive()
{
    // Tortoise 52516 (ranks 52516/51991/51995/51997) roots the caster while
    // channeling icicle bolts at the target; incoming damage shatters the
    // prison 75% of the time for 30% of base health (spell_mage.cpp
    // spell_mage_icicles_root). Only start the channel on a durable target
    // while nothing is attacking the bot and health leaves shatter margin.
    if (!SpellCanBeCastedTrigger::IsActive())
        return false;

    Unit* target = GetTarget();
    if (!target || !target->IsAlive())
        return false;

    if (AI_VALUE2(uint8, "health", "current target") <= 30)
        return false;

    if (AI_VALUE2(uint8, "health", "self target") < 60)
        return false;

    return AI_VALUE(uint8, "my attacker count") == 0;
}

bool IciclesChannelCheckTrigger::IsActive()
{
    if (Spell* spell = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
    {
        if (spell->m_spellInfo)
        {
            uint32 id = spell->m_spellInfo->Id;
            if (id == 52516 || id == 51991 || id == 51995 || id == 51997)
            {
                Unit* target = AI_VALUE(Unit*, "current target");
                return !target || !target->IsAlive();
            }
        }
    }
    return false;
}

bool EvocationChannelCheckTrigger::IsActive()
{
    if (Spell* spell = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
    {
        if (spell->m_spellInfo && spell->m_spellInfo->Id == 12051)
        {
            // Evocation restores mana; channeling at full mana wastes the
            // vulnerable window. Target-death does not apply (self channel).
            if (!AI_VALUE2(bool, "has mana", "self target"))
                return false;
            return AI_VALUE2(uint8, "mana", "self target") >= 95;
        }
    }
    return false;
}

bool ArcaneRuptureTrigger::IsActive()
{
    // Cheap gates first: known spell, then the self-buff aura check.
    if (!ai->HasSpell("arcane rupture"))
        return false;
    // 15s category cooldown (category 1013) outlives the 8s self buff, so
    // without a readiness gate the trigger would sit active-but-uncastable
    // most of each cycle. ColdSnapTrigger in this file is the precedent.
    uint32 ruptureId = AI_VALUE2(uint32, "spell id", "arcane rupture");
    if (!ruptureId || !sServerFacade.IsSpellReady(bot, ruptureId))
        return false;
    // Rupture targets an enemy; refuse without a live one.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->IsAlive())
        return false;
    ArcaneRuptureState state{false, true, false};
    state.hasRuptureBuff = ai->HasAura(52502, bot) || ai->HasAura(52588, bot);
    return ShouldCastArcaneRupture(state);
}
bool FlamestrikeWindowTrigger::IsActive()
{
    // Cheap checks first: last cast must be our flamestrike, then the
    // pack-density scan. Mirrors donor ordering (blizzard-on-active above
    // the plain medium-aoe rows); the pack check reuses the medium-aoe
    // trigger so CC interlock and density stay identical.
    LastSpellCast& lastSpell = AI_VALUE(LastSpellCast&, "last spell cast");
    FlamestrikeWindowState state{lastSpell.id, lastSpell.time, time(0), false};
    if (!IsFlamestrikeCastId(state.lastCastSpellId))
        return false;
    if (state.now < state.lastCastTime)
        return false;
    if ((state.now - state.lastCastTime) > FLAMESTRIKE_WINDOW_SECONDS)
        return false;

    Trigger* mediumAoe = ai->GetAiObjectContext()->GetTrigger("ranged medium aoe");
    state.packStillGrouped = mediumAoe && mediumAoe->IsActive();
    return ShouldBlizzardAfterFlamestrike(state);
}

bool ArcaneExplosionWindowTrigger::IsActive()
{
    // Density + breakable-CC interlock from the shared AoeTrigger family,
    // at Arcane Explosion's 10yd radius instead of the 40yd ranged scan.
    bool const aoeInterlockSafe = AoeTrigger::IsActive();

    // Same cluster the base just accepted; re-derived because AoeTrigger
    // keeps no state. Triggers on this interval run every 2s.
    std::list<ObjectGuid> splash = AoeCountValue::FindMaxDensity(bot, 10.0f);
    bool safeSplash = true;
    for (std::list<ObjectGuid>::iterator i = splash.begin(); i != splash.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit)
            continue;

        // Splash threat rides on whoever holds the mob: only a mob on a
        // tank or already on the mage is safe to burst.
        Unit* victim = unit->GetVictim();
        Player* victimPlayer = victim ? victim->ToPlayer() : nullptr;
        bool const victimIsTank = victimPlayer && ai->IsTank(victimPlayer);
        bool const victimIsBot = victim == bot;
        if (!IsSplashSafeForExplosion(ClassifyMobHolder(victim != nullptr, victimIsTank, victimIsBot)))
        {
            safeSplash = false;
            break;
        }
    }

    ArcaneExplosionGate gate;
    gate.mobsInSplash = splash.size();
    gate.minMobs = amount;
    gate.aoeInterlockSafe = aoeInterlockSafe;
    gate.safeSplash = safeSplash;
    return ShouldArcaneExplosion(gate);
}

bool FrostNovaWindowTrigger::IsActive()
{
    // Only a mob attacking the mage itself is worth the emergency root
    // (BlinkBackTrigger's read); the tank's held pack must not burn the
    // cooldown.
    std::list<ObjectGuid> attackers = AI_VALUE(std::list<ObjectGuid>, "attackers");
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || !unit->IsAlive())
            continue;

        // Nova reaches 10yd; a mob beyond it cannot be rooted by this cast.
        if (!sServerFacade.IsDistanceLessOrEqualThan(sServerFacade.GetDistance2d(bot, unit), 10.0f))
            continue;

        if (unit->GetVictim() == bot)
            return true;
    }
    return false;
}

bool BlizzardChannelCheckTrigger::IsActive()
{
    if (Spell* spell = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
    {
        if (spell->m_spellInfo)
        {
            // Per-rank Blizzard channel ids (effect spells): 10 rank 1,
            // 6141 rank 2, 8427 rank 3, 10185/10186/10187 ranks 4-6.
            // Matches mod-playerbots BlizzardChannelCheckTrigger ids.
            uint32 id = spell->m_spellInfo->Id;
            if (id == 10 || id == 6141 || id == 8427 ||
                id == 10185 || id == 10186 || id == 10187)
            {
                // A unit under our crowd control inside the blizzard breaks
                // the hold on its next tick: stop the channel at once.
                CcGuard ccGuard(ai);
                if (ccGuard.CcInRunningArea(spell))
                    return true;
                // Pack thinned below a blizzard's worth: stop channeling.
                // NOTE: the donor reads singular "attacker count", which is
                // NOT registered here (only "attackers count" plural is) —
                // the singular name null-derefs in AI_VALUE. Do not "fix"
                // this back to the donor spelling.
                return AI_VALUE(uint8, "attackers count") < 2;
            }
        }
    }
    return false;
}
