
#include "playerbot/playerbot.h"
#include "AttackerWithoutAuraTargetValue.h"
#include "TargetValue.h"
#include "CcMarkHoldPolicy.h"
#include "playerbot/PlayerbotAIConfig.h"
#include "playerbot/strategy/warlock/WarlockSpreadTargeting.h"
#include "playerbot/policy/class/WarlockHavocPolicy.h"

using namespace ai;

Unit* WarlockSpreadAttackerTargetValue::Calculate()
{
    return ai::warlock::WarlockSpreadAttackerTarget(ai, qualifier, auraCheckIsOwner, capCheckIsOwner,
                                                    raidUtility, ignoreHealth);
}

namespace ai
{
bool DotTargetBlockedByCc(PlayerbotAI* botAi, Unit* unit)
{
    CcGuard ccGuard(botAi);
    bool const autoCcRule = sPlayerbotAIConfig.dungeonRunAutoCc ||
        botAi->HasStrategy("auto cc", BotState::BOT_STATE_COMBAT);
    bool const ccMarkOrControlled = ccGuard.IsCcMarkedUnit(unit) ||
        FindNonCcTargetStrategy::SkipsCrowdControlledTarget(botAi, unit);
    return !CcDotTargetAllowed(autoCcRule, ccGuard.IsHeldCcMark(unit), ccMarkOrControlled);
}
}

Unit* BaneOfHavocTargetValue::Calculate()
{
    std::list<ObjectGuid> attackers = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();
    Unit* target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();

    std::vector<HavocCandidate> candidates;
    std::vector<Unit*> units;
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || unit == target || !unit->IsAlive())
            continue;
        if (bot->GetDistance(unit) > ai->GetRange("spell"))
            continue;

        HavocCandidate candidate;
        // Both cores' ObjectGuid answer GetCounter() as the numeric id; GetRawValue()
        // is a byte span on one of them.
        candidate.guid = unit->GetGUID().GetCounter();
        candidate.healthPct = int(unit->GetHealthPct());
        candidate.ccBlocked = DotTargetBlockedByCc(ai, unit);
        candidate.hasOwnBane = ai->HasAura("curse of agony", unit, false, true) ||
                               ai->HasAura("curse of doom", unit, false, true);
        candidates.push_back(candidate);
        units.push_back(unit);
    }

    int const best = PickHavocCandidate(candidates);
    return best >= 0 ? units[size_t(best)] : NULL;
}

Unit* AttackerWithoutAuraTargetValue::Calculate()
{
    std::list<ObjectGuid> attackers = ai->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("possible attack targets")->Get();
    Unit* target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    for (std::list<ObjectGuid>::iterator i = attackers.begin(); i != attackers.end(); ++i)
    {
        Unit* unit = ai->GetUnit(*i);
        if (!unit || unit == target)
            continue;

        // Curse of Agony and Bane of Havoc share the one curse slot: the Agony
        // spread must not pick a mob this warlock's Bane already holds.
        if (qualifier == "curse of agony" && ai->HasAura(HAVOC_AURA_ID, unit, true))
            continue;

        // DoT spreading skips a held CC mark: the DoT ticks would break
        // the sheep the moment it lands. With the run's automatic crowd
        // control on, no DoT goes on a CC mark or a unit already under
        // damage-breakable CC either (CcDotTargetAllowed).
        if (DotTargetBlockedByCc(ai, unit))
            continue;

        if (bot->GetDistance(unit) > ai->GetRange("spell"))
            continue;

        if (!ai->HasAura(qualifier, unit, false, checkIsOwner))
            return unit;
    }

    return NULL;
}
