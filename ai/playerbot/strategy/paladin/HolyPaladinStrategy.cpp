
#include "playerbot/playerbot.h"
#include "PaladinMultipliers.h"
#include "HolyPaladinStrategy.h"

using namespace ai;


void HolyPaladinStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinStrategy::InitCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "party member to heal out of spell range",
        NextAction::array(0, new NextAction("reach party member to heal", ACTION_CRITICAL_HEAL + 1), NULL)));

    // Lay on Hands is the emergency; once it is spent the fast Flash of
    // Light lands before the slow Holy Light. The critical band is not
    // covered by the low-band row, so it needs the direct fallbacks here.
    triggers.push_back(new TriggerNode(
        "party member critical health",
        NextAction::array(0, new NextAction("lay on hands on party", ACTION_CRITICAL_HEAL),
                             new NextAction("flash of light on party", ACTION_CRITICAL_HEAL - 1),
                             new NextAction("holy light on party", ACTION_CRITICAL_HEAL - 2), NULL)));

    // Holy Shock is the instant opener; Flash of Light is the fast fallback
    // while it is on cooldown, and Holy Light the efficient slow heal.
    triggers.push_back(new TriggerNode(
        "party member low health",
        NextAction::array(0, new NextAction("holy shock on party", ACTION_MEDIUM_HEAL + 5),
                             new NextAction("flash of light on party", ACTION_MEDIUM_HEAL + 4),
                             new NextAction("holy light on party", ACTION_MEDIUM_HEAL + 3), NULL)));

    triggers.push_back(new TriggerNode(
        "low health",
        NextAction::array(0, new NextAction("holy shock on self", ACTION_MEDIUM_HEAL + 2),
                             new NextAction("flash of light", ACTION_MEDIUM_HEAL + 1),
                             new NextAction("holy light", ACTION_MEDIUM_HEAL), NULL)));

    triggers.push_back(new TriggerNode(
        "critical health",
        NextAction::array(0, new NextAction("divine shield", ACTION_EMERGENCY + 1),
                             new NextAction("flash of light", ACTION_EMERGENCY),
                             new NextAction("holy light", ACTION_EMERGENCY - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "low health",
        NextAction::array(0, new NextAction("holy light", ACTION_MEDIUM_HEAL), NULL)));

    triggers.push_back(new TriggerNode(
        "party member low health",
        NextAction::array(0, new NextAction("holy light on party", ACTION_MEDIUM_HEAL), NULL)));

    // Medium band (50-70%): symmetric self and party — slow damage casts
    // downranked Holy Light, fast damage switches to Flash of Light.
    triggers.push_back(new TriggerNode(
        "medium fast damage",
        NextAction::array(0, new NextAction("flash of light", ACTION_MEDIUM_HEAL + 0.5f), NULL)));

    triggers.push_back(new TriggerNode(
        "party member medium fast damage",
        NextAction::array(0, new NextAction("flash of light on party", ACTION_MEDIUM_HEAL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "medium health",
        NextAction::array(0, new NextAction("holy light", ACTION_MEDIUM_HEAL), NULL)));

    triggers.push_back(new TriggerNode(
        "party member medium health",
        NextAction::array(0, new NextAction("holy light on party", ACTION_MEDIUM_HEAL), NULL)));

    // Top-up band (70-90%): cheap fitting Holy Light rank on slow damage,
    // Flash of Light when fast. Flash sits as fallback below Holy Light so
    // ShouldStartHeal vetoing an un-downrankable Holy Light above
    // mediumHealth never lets the band idle.
    triggers.push_back(new TriggerNode(
        "almost full fast damage",
        NextAction::array(0, new NextAction("flash of light", ACTION_LIGHT_HEAL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "party member almost full fast damage",
        NextAction::array(0, new NextAction("flash of light on party", ACTION_LIGHT_HEAL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "almost full health",
        NextAction::array(0, new NextAction("holy light", ACTION_LIGHT_HEAL),
                             new NextAction("flash of light", ACTION_LIGHT_HEAL - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "party member almost full health",
        NextAction::array(0, new NextAction("holy light on party", ACTION_LIGHT_HEAL),
                             new NextAction("flash of light on party", ACTION_LIGHT_HEAL - 1), NULL)));

    // Tortoise build override: Seal of Wisdom over Seal of Light
    // (party mana-regen utility via Judgement of Wisdom; Seal of Light's
    // direct heal-on-swing is redundant with our 5 healing buttons)
    triggers.push_back(new TriggerNode(
        "seal in melee",
        NextAction::array(0, new NextAction("seal of wisdom", ACTION_NORMAL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "enemy is close",
        NextAction::array(0, new NextAction("judgement", ACTION_NORMAL), NULL)));

    // Melee-weave (AiPlayerbot.HolyPaladinMeleeWeave): while nobody in the
    // group needs more than the light-heal band, walk into melee of the
    // current target, keep Seal of Wisdom up and swing. Holy Strike is the
    // only strike: Forever paladins never learn Crusader Strike, so the old
    // in-reach row (and its off-state) would be inert and is gone.
    if (sPlayerbotAIConfig.holyPaladinMeleeWeave)
    {
        triggers.push_back(new TriggerNode(
            "holy melee weave reach",
            NextAction::array(0, new NextAction("reach melee", ACTION_MOVE), NULL)));

        triggers.push_back(new TriggerNode(
            "holy melee weave attack",
            NextAction::array(0, new NextAction("holy melee attack", ACTION_NORMAL + 1), NULL)));

        triggers.push_back(new TriggerNode(
            "holy strike",
            NextAction::array(0, new NextAction("holy strike in reach", ACTION_NORMAL + 5), NULL)));
    }

    // Caster interrupt: Hammer of Justice (60-sec CD, 6-sec stun)
    triggers.push_back(new TriggerNode(
        "hammer of justice interrupt",
        NextAction::array(0, new NextAction("hammer of justice", ACTION_INTERRUPT), NULL)));

    // Holy setup casts on the group's tank: Light's Vigil (the next Holy Shock
    // on that ally costs no cooldown) sits below every real heal and below the
    // rescue cast on a rooted tank, so either still takes the tick; Oath of
    // Light (stronger Holy Light / Flash of Light on the sworn ally) in the
    // buff band.
    triggers.push_back(new TriggerNode(
        "light's vigil on tank",
        NextAction::array(0, new NextAction("light's vigil on tank", ACTION_LIGHT_HEAL - 2), NULL)));

    triggers.push_back(new TriggerNode(
        "oath of light on tank",
        NextAction::array(0, new NextAction("oath of light on tank", ACTION_HIGH + 1), NULL)));
}

void HolyPaladinStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinStrategy::InitNonCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "party member to heal out of spell range",
        NextAction::array(0, new NextAction("reach party member to heal", ACTION_CRITICAL_HEAL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "low health",
        NextAction::array(0, new NextAction("holy light", ACTION_HIGH), NULL)));

    triggers.push_back(new TriggerNode(
        "party member low health",
        NextAction::array(0, new NextAction("holy light on party", ACTION_HIGH), NULL)));

    // Between pulls there is no incoming damage to race: the efficient
    // Holy Light tops a medium target up first, with Flash of Light as the
    // fallback when the slow heal cannot cast (matching the combat band's
    // efficiency choice and the priest's Heal-over-Lesser-Heal order).
    triggers.push_back(new TriggerNode(
        "medium health",
        NextAction::array(0, new NextAction("holy light", ACTION_HIGH),
                             new NextAction("flash of light", ACTION_HIGH - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "party member medium health",
        NextAction::array(0, new NextAction("holy light on party", ACTION_HIGH),
                             new NextAction("flash of light on party", ACTION_HIGH - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "almost full health",
        NextAction::array(0, new NextAction("flash of light", ACTION_NORMAL), NULL)));

    triggers.push_back(new TriggerNode(
        "party member almost full health",
        NextAction::array(0, new NextAction("flash of light on party", ACTION_NORMAL), NULL)));

    triggers.push_back(new TriggerNode(
        "oath of light on tank",
        NextAction::array(0, new NextAction("oath of light on tank", ACTION_NORMAL), NULL)));
}

void HolyPaladinStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinStrategy::InitReactionTriggers(triggers);
}

void HolyPaladinStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinStrategy::InitDeadTriggers(triggers);
}

void HolyPaladinPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitCombatTriggers(triggers);
    PaladinPveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitNonCombatTriggers(triggers);
    PaladinPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinPveStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitReactionTriggers(triggers);
    PaladinPveStrategy::InitReactionTriggers(triggers);
}

void HolyPaladinPveStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitDeadTriggers(triggers);
    PaladinPveStrategy::InitDeadTriggers(triggers);
}

void HolyPaladinPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitCombatTriggers(triggers);
    PaladinPvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitNonCombatTriggers(triggers);
    PaladinPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinPvpStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitReactionTriggers(triggers);
    PaladinPvpStrategy::InitReactionTriggers(triggers);
}

void HolyPaladinPvpStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitDeadTriggers(triggers);
    PaladinPvpStrategy::InitDeadTriggers(triggers);
}

void HolyPaladinRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitCombatTriggers(triggers);
    PaladinRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitNonCombatTriggers(triggers);
    PaladinRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinRaidStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitReactionTriggers(triggers);
    PaladinRaidStrategy::InitReactionTriggers(triggers);
}

void HolyPaladinRaidStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinStrategy::InitDeadTriggers(triggers);
    PaladinRaidStrategy::InitDeadTriggers(triggers);
}

void HolyPaladinAoeStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinAoeStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAoeStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinAoeStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAoePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitCombatTriggers(triggers);
    PaladinAoePveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAoePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitNonCombatTriggers(triggers);
    PaladinAoePveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAoePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitCombatTriggers(triggers);
    PaladinAoePvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAoePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitNonCombatTriggers(triggers);
    PaladinAoePvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAoeRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitCombatTriggers(triggers);
    PaladinAoeRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAoeRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAoeStrategy::InitNonCombatTriggers(triggers);
    PaladinAoeRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBuffStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBuffStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBuffStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBuffStrategy::InitNonCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "often",
        NextAction::array(0, new NextAction("apply oil", ACTION_NORMAL), NULL)));
}

void HolyPaladinBuffPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitCombatTriggers(triggers);
    PaladinBuffPveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBuffPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitNonCombatTriggers(triggers);
    PaladinBuffPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBuffPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitCombatTriggers(triggers);
    PaladinBuffPvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBuffPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitNonCombatTriggers(triggers);
    PaladinBuffPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBuffRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitCombatTriggers(triggers);
    PaladinBuffRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBuffRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBuffStrategy::InitNonCombatTriggers(triggers);
    PaladinBuffRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBoostStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBoostStrategy::InitCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "divine favor",
        NextAction::array(0, new NextAction("divine favor", ACTION_HIGH), NULL)));
}

void HolyPaladinBoostStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBoostStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBoostPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitCombatTriggers(triggers);
    PaladinBoostPveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBoostPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitNonCombatTriggers(triggers);
    PaladinBoostPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBoostPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitCombatTriggers(triggers);
    PaladinBoostPvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBoostPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitNonCombatTriggers(triggers);
    PaladinBoostPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBoostRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitCombatTriggers(triggers);
    PaladinBoostRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBoostRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBoostStrategy::InitNonCombatTriggers(triggers);
    PaladinBoostRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCcStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinCcStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCcStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinCcStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCcPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitCombatTriggers(triggers);
    PaladinCcPveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCcPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitNonCombatTriggers(triggers);
    PaladinCcPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCcPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitCombatTriggers(triggers);
    PaladinCcPvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCcPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitNonCombatTriggers(triggers);
    PaladinCcPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCcRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitCombatTriggers(triggers);
    PaladinCcRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCcRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCcStrategy::InitNonCombatTriggers(triggers);
    PaladinCcRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCureStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    CureStrategy::InitCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "rooted",
        NextAction::array(0, new NextAction("blessing of freedom", ACTION_DISPEL), NULL)));

    triggers.push_back(new TriggerNode(
        "tank rooted",
        NextAction::array(0, new NextAction("blessing of freedom on tank", ACTION_LIGHT_HEAL - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse cure disease",
        NextAction::array(0, new NextAction("cleanse disease", ACTION_DISPEL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse party member cure disease",
        NextAction::array(0, new NextAction("cleanse disease on party", ACTION_DISPEL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse cure poison",
        NextAction::array(0, new NextAction("cleanse poison", ACTION_DISPEL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse party member cure poison",
        NextAction::array(0, new NextAction("cleanse poison on party", ACTION_DISPEL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse cure magic",
        NextAction::array(0, new NextAction("cleanse magic", ACTION_DISPEL + 2), NULL)));

    triggers.push_back(new TriggerNode(
        "cleanse party member cure magic",
        NextAction::array(0, new NextAction("cleanse magic on party", ACTION_DISPEL + 1), NULL)));
}

void HolyPaladinCureStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinCureStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCurePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitCombatTriggers(triggers);
    PaladinCurePveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCurePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitNonCombatTriggers(triggers);
    PaladinCurePveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCurePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitCombatTriggers(triggers);
    PaladinCurePvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCurePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitNonCombatTriggers(triggers);
    PaladinCurePvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinCureRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitCombatTriggers(triggers);
    PaladinCureRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinCureRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinCureStrategy::InitNonCombatTriggers(triggers);
    PaladinCureRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAuraStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinAuraStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAuraStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinAuraStrategy::InitNonCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "no paladin aura",
        NextAction::array(0, new NextAction("concentration aura", ACTION_NORMAL + 1), NULL)));
}

void HolyPaladinAuraPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitCombatTriggers(triggers);
    PaladinAuraPveStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAuraPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitNonCombatTriggers(triggers);
    PaladinAuraPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAuraPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitCombatTriggers(triggers);
    PaladinAuraPvpStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAuraPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitNonCombatTriggers(triggers);
    PaladinAuraPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinAuraRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitCombatTriggers(triggers);
    PaladinAuraRaidStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinAuraRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinAuraStrategy::InitNonCombatTriggers(triggers);
    PaladinAuraRaidStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBlessingStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBlessingStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBlessingStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PaladinBlessingStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBlessingPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBlessingPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitNonCombatTriggers(triggers);
    PaladinBlessingPveStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBlessingPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBlessingPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitNonCombatTriggers(triggers);
    PaladinBlessingPvpStrategy::InitNonCombatTriggers(triggers);
}

void HolyPaladinBlessingRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitCombatTriggers(triggers);
}

void HolyPaladinBlessingRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    HolyPaladinBlessingStrategy::InitNonCombatTriggers(triggers);
    PaladinBlessingRaidStrategy::InitNonCombatTriggers(triggers);
}
