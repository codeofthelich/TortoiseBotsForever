#include "playerbot/playerbot.h"
#include "PriestMultipliers.h"
#include "DisciplinePriestStrategy.h"

using namespace ai;

class DisciplinePriestStrategyActionNodeFactory : public NamedObjectFactory<ActionNode>
{
public:
    DisciplinePriestStrategyActionNodeFactory()
    {

    }

private:

};

DisciplinePriestStrategy::DisciplinePriestStrategy(PlayerbotAI* ai) : PriestStrategy(ai)
{
    actionNodeFactories.Add(std::make_unique<DisciplinePriestStrategyActionNodeFactory>());
}


void DisciplinePriestStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestStrategy::InitCombatTriggers(triggers);

    triggers.push_back(new TriggerNode(
        "party member critical health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_CRITICAL_HEAL + 1),
                             new NextAction("penance on party", ACTION_CRITICAL_HEAL + 0.5f),
                             new NextAction("flash heal on party", ACTION_CRITICAL_HEAL), NULL)));

    // Shields sit above Inner Focus (MEDIUM+3) so the order is shield,
    // then Inner Focus, then the direct heal the buff applies to.
    // Fallback ranks for the levels before Greater Heal: the engine tries
    // the alternatives only when the named spell is not possible, so the
    // band would idle without Heal/Lesser Heal behind it.
    triggers.push_back(new TriggerNode(
        "party member low health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_MEDIUM_HEAL + 4),
                             new NextAction("penance on party", ACTION_MEDIUM_HEAL + 2),
                             new NextAction("greater heal on party", ACTION_MEDIUM_HEAL + 1),
                             new NextAction("heal on party", ACTION_MEDIUM_HEAL),
                             new NextAction("lesser heal on party", ACTION_MEDIUM_HEAL - 1), NULL)));

    // Fast damage with enough healer mana: flash heal lands before the bar
    // runs into the critical band. Both band rows sit below, so the pick
    // cannot downgrade to a slow cast as the bar crosses the band line.
    // Untrained flash heal falls through to those rows.
    triggers.push_back(new TriggerNode(
        "party member fast damage",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_MEDIUM_HEAL + 4),
                             new NextAction("flash heal on party", ACTION_MEDIUM_HEAL + 2), NULL)));

    // Slow or stable damage keeps the efficient greater heal here, and so
    // does a healer low on mana - flash heal is then kept for a member
    // predicted to reach the critical line before the slow cast lands.
    triggers.push_back(new TriggerNode(
        "party member medium health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_MEDIUM_HEAL + 4),
                             new NextAction("greater heal on party", ACTION_MEDIUM_HEAL),
                             new NextAction("heal on party", ACTION_MEDIUM_HEAL - 1),
                             new NextAction("lesser heal on party", ACTION_MEDIUM_HEAL - 2), NULL)));

    // Owner-approved (2026-10-14): Flash Heal just above Greater Heal while
    // the tank does not hold the pack (see HolyPriestStrategy).
    triggers.push_back(new TriggerNode(
        "party member low health loose pack",
        NextAction::array(0, new NextAction("flash heal on party", ACTION_MEDIUM_HEAL + 1.5f), NULL)));

    triggers.push_back(new TriggerNode(
        "party member medium health loose pack",
        NextAction::array(0, new NextAction("flash heal on party", ACTION_MEDIUM_HEAL + 0.5f), NULL)));

    triggers.push_back(new TriggerNode(
        "party member almost full health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_LIGHT_HEAL + 3),
                             new NextAction("renew on party", ACTION_LIGHT_HEAL), NULL)));

    // The two Forever heal rows: the prayer lands on the tank as an instant
    // heal waiting for the next hit, and Renew covers the tank while the
    // party HoT row above follows somebody more wounded.
    triggers.push_back(new TriggerNode(
        "prayer of mending",
        NextAction::array(0, new NextAction("prayer of mending on tank", ACTION_LIGHT_HEAL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "tank needs renew",
        NextAction::array(0, new NextAction("renew on tank", ACTION_LIGHT_HEAL - 1), NULL)));

    // Pre-cast above the heal rows so the next heal crits; the trigger
    // self-gates on the trained spell, the cooldown, mana and a target.
    triggers.push_back(new TriggerNode(
        "inner focus for heal",
        NextAction::array(0, new NextAction("inner focus", ACTION_MEDIUM_HEAL + 3), NULL)));

    triggers.push_back(new TriggerNode(
        "party member to heal out of spell range",
        NextAction::array(0, new NextAction("reach party member to heal", ACTION_CRITICAL_HEAL + 2), NULL)));

    // The same ladder for the priest's own health. The party rows above shield
    // first, but the base self bands go straight to the cast-time heal while
    // the only self shield row ("target of attacker") sits at ACTION_HIGH,
    // below every heal. The shield is instant and an absorbed hit causes no
    // pushback, so a solo healer under two mobs shields before it heals
    // instead of starting Greater Heal into the damage.
    triggers.push_back(new TriggerNode(
        "critical health",
        NextAction::array(0, new NextAction("power word: shield", ACTION_CRITICAL_HEAL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "low health",
        NextAction::array(0, new NextAction("power word: shield", ACTION_MEDIUM_HEAL + 4), NULL)));
}

void DisciplinePriestStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestStrategy::InitNonCombatTriggers(triggers);

    // mod-playerbots parity (PRI-12): disc had no non-combat heals at all —
    // only the reach row. Shield-first ladder mirroring the combat kit.
    triggers.push_back(new TriggerNode(
        "party member critical health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_MOVE + 1),
            new NextAction("flash heal on party", ACTION_MOVE), NULL)));

    triggers.push_back(new TriggerNode(
        "party member low health",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_HIGH + 2),
            new NextAction("penance on party", ACTION_HIGH + 1.5f),
            new NextAction("greater heal on party", ACTION_HIGH + 1),
            new NextAction("heal on party", ACTION_HIGH),
            new NextAction("lesser heal on party", ACTION_HIGH - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "party member medium health",
        NextAction::array(0, new NextAction("greater heal on party", ACTION_HIGH),
            new NextAction("heal on party", ACTION_HIGH - 1),
            new NextAction("lesser heal on party", ACTION_HIGH - 2), NULL)));

    triggers.push_back(new TriggerNode(
        "party member almost full health",
        NextAction::array(0, new NextAction("renew on party", ACTION_NORMAL), NULL)));

    triggers.push_back(new TriggerNode(
        "prayer of mending",
        NextAction::array(0, new NextAction("prayer of mending on tank", ACTION_NORMAL + 1), NULL)));

    triggers.push_back(new TriggerNode(
        "tank needs renew",
        NextAction::array(0, new NextAction("renew on tank", ACTION_NORMAL - 1), NULL)));

    triggers.push_back(new TriggerNode(
        "party member to heal out of spell range",
        NextAction::array(0, new NextAction("reach party member to heal", ACTION_HIGH + 3), NULL)));
}

void DisciplinePriestStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    PriestStrategy::InitReactionTriggers(triggers);
}

void DisciplinePriestStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    PriestStrategy::InitDeadTriggers(triggers);
}

void DisciplinePriestPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitCombatTriggers(triggers);
    PriestPveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitNonCombatTriggers(triggers);
    PriestPveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestPveStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitReactionTriggers(triggers);
    PriestPveStrategy::InitReactionTriggers(triggers);
}

void DisciplinePriestPveStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitDeadTriggers(triggers);
    PriestPveStrategy::InitDeadTriggers(triggers);
}

void DisciplinePriestPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitCombatTriggers(triggers);
    PriestPvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitNonCombatTriggers(triggers);
    PriestPvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestPvpStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitReactionTriggers(triggers);
    PriestPvpStrategy::InitReactionTriggers(triggers);
}

void DisciplinePriestPvpStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitDeadTriggers(triggers);
    PriestPvpStrategy::InitDeadTriggers(triggers);
}

void DisciplinePriestRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitCombatTriggers(triggers);
    PriestRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitNonCombatTriggers(triggers);
    PriestRaidStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestRaidStrategy::InitReactionTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitReactionTriggers(triggers);
    PriestRaidStrategy::InitReactionTriggers(triggers);
}

void DisciplinePriestRaidStrategy::InitDeadTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestStrategy::InitDeadTriggers(triggers);
    PriestRaidStrategy::InitDeadTriggers(triggers);
}

void DisciplinePriestAoeStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestAoeStrategy::InitCombatTriggers(triggers);

    // Prayer of Healing targets the caster's party, so it queues on the
    // subgroup count (3+ hurt within 30 yd), not the raid-wide aoe value.

    triggers.push_back(new TriggerNode(
        "prayer of healing party",
        NextAction::array(0, new NextAction("prayer of healing", ACTION_MEDIUM_HEAL + 5), NULL)));

    // Group-size-scaled gates (mod-playerbots parity, HEAL-1): shields on
    // the almost-full band, and on the medium band via the subgroup trigger
    // (the shield refuses a rage tank above the critical band, P1).
    triggers.push_back(new TriggerNode(
        "group heal setting",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_MEDIUM_HEAL + 7), NULL)));

    triggers.push_back(new TriggerNode(
        "medium group heal setting",
        NextAction::array(0, new NextAction("power word: shield on party", ACTION_CRITICAL_HEAL + 5), NULL)));
}

void DisciplinePriestAoeStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestAoeStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestAoePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitCombatTriggers(triggers);
    PriestAoePveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestAoePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitNonCombatTriggers(triggers);
    PriestAoePveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestAoePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitCombatTriggers(triggers);
    PriestAoePvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestAoePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitNonCombatTriggers(triggers);
    PriestAoePvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestAoeRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitCombatTriggers(triggers);
    PriestAoeRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestAoeRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestAoeStrategy::InitNonCombatTriggers(triggers);
    PriestAoeRaidStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBuffStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestBuffStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBuffStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestBuffStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBuffPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitCombatTriggers(triggers);
    PriestBuffPveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBuffPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitNonCombatTriggers(triggers);
    PriestBuffPveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBuffPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitCombatTriggers(triggers);
    PriestBuffPvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBuffPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitNonCombatTriggers(triggers);
    PriestBuffPvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBuffRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitCombatTriggers(triggers);
    PriestBuffRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBuffRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBuffStrategy::InitNonCombatTriggers(triggers);
    PriestBuffRaidStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBoostStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestBoostStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBoostStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestBoostStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBoostPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitCombatTriggers(triggers);
    PriestBoostPveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBoostPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitNonCombatTriggers(triggers);
    PriestBoostPveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBoostPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitCombatTriggers(triggers);
    PriestBoostPvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBoostPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitNonCombatTriggers(triggers);
    PriestBoostPvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestBoostRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitCombatTriggers(triggers);
    PriestBoostRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestBoostRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestBoostStrategy::InitNonCombatTriggers(triggers);
    PriestBoostRaidStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCcStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestCcStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCcStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestCcStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCcPveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitCombatTriggers(triggers);
    PriestCcPveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCcPveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitNonCombatTriggers(triggers);
    PriestCcPveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCcPvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitCombatTriggers(triggers);
    PriestCcPvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCcPvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitNonCombatTriggers(triggers);
    PriestCcPvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCcRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitCombatTriggers(triggers);
    PriestCcRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCcRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCcStrategy::InitNonCombatTriggers(triggers);
    PriestCcRaidStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCureStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestCureStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCureStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    PriestCureStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCurePveStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitCombatTriggers(triggers);
    PriestCurePveStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCurePveStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitNonCombatTriggers(triggers);
    PriestCurePveStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCurePvpStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitCombatTriggers(triggers);
    PriestCurePvpStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCurePvpStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitNonCombatTriggers(triggers);
    PriestCurePvpStrategy::InitNonCombatTriggers(triggers);
}

void DisciplinePriestCureRaidStrategy::InitCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitCombatTriggers(triggers);
    PriestCureRaidStrategy::InitCombatTriggers(triggers);
}

void DisciplinePriestCureRaidStrategy::InitNonCombatTriggers(std::list<TriggerNode*>& triggers)
{
    DisciplinePriestCureStrategy::InitNonCombatTriggers(triggers);
    PriestCureRaidStrategy::InitNonCombatTriggers(triggers);
}
