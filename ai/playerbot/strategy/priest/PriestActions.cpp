
#include "playerbot/playerbot.h"
#include "Unit.h"
#include "PriestActions.h"
#include "playerbot/strategy/values/HealerCoverage.h"

using namespace ai;

bool ai::PriestShadowformHealGateOpen(PlayerbotAI* ai, std::string const& spell, Unit* target)
{
    Player* bot = ai->GetBot();
    if (!ai->HasAura("shadowform", bot))
        return true;
    if (!target)
        return false;

    uint32 spellId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", spell)->Get();
    SpellInfo const* spellInfo = spellId ? sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE) : nullptr;
    if (!spellInfo)
        return false;

    SpellCastResult result = SPELL_CAST_OK;
    bool const castable = ai->CanCastSpell(spell, target, 0, nullptr, true, false, false, &result);
    SpellCastResult const formError = spellInfo->CheckShapeshift(bot->GetShapeshiftForm());
    bool const formOnly = !castable && result == formError && formError != SPELL_CAST_OK;
    FormHealProbe const probe = ClassifyFormHealProbe(castable, formOnly);

    bool blocked = false;
    if (spellInfo->PreventionType == SPELL_PREVENTION_TYPE_SILENCE &&
        bot->HasAuraType(SPELL_AURA_MOD_SILENCE))
        blocked = true;
    if (ai->SpellGlobalCooldownRemainingMs() > 0)
        blocked = true;

    return ShadowformHealGateOpen(true, probe, blocked);
}

bool CastRenewOnPartyAction::isUseful()
{
    Unit* target = GetTarget();
    if (target && ShadowformOffhealYields(ai->HasAura("shadowform", ai->GetBot()),
        ai->ContainsStrategy(STRATEGY_TYPE_HEAL),
        target->GetHealthPct() < sPlayerbotAIConfig.lowHealth,
        AnotherHealerCoversAlly(ai, target, HealReachLimit(ai))))
        return false;
    return PriestFormGatedHeal<CastRenewOnPartyActionBase>::isUseful();
}
