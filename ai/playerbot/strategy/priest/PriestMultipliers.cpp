
#include "playerbot/playerbot.h"
#include "PriestMultipliers.h"
#include "PriestActions.h"
#include "host/TbSpellChains.h"
#include "host/TbSpellHelpers.h"

using namespace ai;

namespace
{
    // Every Heal rank (rank 1 at level 16: 2054, then 2055/6063/6064):
    // the proper Heal line is preferred over Lesser Heal as soon as any
    // rank is known and the cheapest known rank is affordable. Lesser Heal
    // stays the fallback when Heal is not known or cannot be paid.
    constexpr uint32 kHealRanks[] = {2054, 2055, 6063, 6064};

    // The cheapest rank of the Heal line the bot knows, priced by the same
    // core calculation the cast check charges. The Heal action now cuts its
    // rank ladder at the mana on hand before isPossible (party and self rows
    // alike), so any payable rank means the line can cast; the cheapest one
    // is the first to become payable. `false` when the chain or the spell
    // data is unavailable (caller keeps the probed top rank's price).
    bool CheapestKnownHealRankCost(Player* bot, uint32 topId, uint32& cost)
    {
        cost = 0;
        bool found = false;
        uint32 id = TortoiseBots::spells::FirstRank(topId);
        // A rank the chain table does not know: price the resolved id below.
        // The bound is a safety net; a well-formed chain ends at the top rank.
        for (uint32 steps = 0; id && steps < 32; ++steps)
        {
            if (bot->HasSpell(id))
            {
                if (SpellInfo const* info = sSpellMgr->GetSpellInfo(id, DIFFICULTY_NONE))
                {
                    uint32 const rankCost = TbSpellHelpers::PowerCost(info, bot);
                    if (!found || rankCost < cost)
                    {
                        cost = rankCost;
                        found = true;
                    }
                }
            }
            if (id == topId)
                break;
            id = TortoiseBots::spells::NextRank(id);
        }
        return found;
    }
}

bool ai::PriestShouldSuppressLesserHeal(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!bot)
        return false;
    bool knowsHeal = false;
    for (uint32 spellId : kHealRanks)
        knowsHeal = knowsHeal || bot->HasSpell(spellId);
    if (!knowsHeal)
        return false;
    // Price the cheapest Heal rank the bot knows, not the top rank "heal"
    // resolves to. The heal action cuts the line's rank ladder at the mana on
    // hand before the cast check, so Heal rank 1 (155 mana) is castable while
    // rank 4 (305) is not; pricing rank 4 let Lesser Heal rank 3 (75) win
    // that whole band. Mana only: a cast in progress or a cooldown on Heal
    // does not let Lesser Heal through (walk 55, Durgrim), but a priest that
    // cannot pay even the cheapest rank keeps Lesser Heal as its low-mana
    // fallback.
    uint32 const probedId = ai->GetAiObjectContext()->GetValue<uint32>("spell id", "heal")->Get();
    SpellInfo const* spellInfo = probedId ? sSpellMgr->GetSpellInfo(probedId, DIFFICULTY_NONE) : nullptr;
    if (!spellInfo)
        return false;
    uint32 cost = 0;
    if (!CheapestKnownHealRankCost(bot, probedId, cost))
        cost = TbSpellHelpers::PowerCost(spellInfo, bot);
    return PriestSuppressLesserHeal(true, PriestProbedHealAffordable(cost, bot->GetPower(POWER_MANA)));
}

float PriestLesserHealMultiplier::GetValue(Action* action)
{
    if (!action)
        return 1.0f;
    std::string const& actionName = action->getName();
    if (actionName != "lesser heal" && actionName != "lesser heal on party")
        return 1.0f;
    return PriestShouldSuppressLesserHeal(ai) ? 0.0f : 1.0f;
}
