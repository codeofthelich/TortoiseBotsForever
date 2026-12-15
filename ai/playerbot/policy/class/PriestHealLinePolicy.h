#pragma once

#include <cstdint>

namespace ai
{
    // Pure gate for the priest Lesser Heal suppression. The bot reads live
    // state (spellbook, mana) into these plain inputs, so the rule stays
    // testable in tools/test_priest_heal_line_policy.cpp without the server.
    //
    // Automatic selection drops Lesser Heal while the bot both knows any
    // Heal rank (rank 1 at level 16: 2054, then 2055/6063/6064) and has the
    // mana for the CHEAPEST Heal rank it knows (PriestProbedHealAffordable):
    // the heal action cuts its rank ladder at the mana on hand before the
    // cast check,
    // on the party and self rows alike, so any payable rank means the line
    // can cast. Pricing only the top rank (the workaround from before that
    // cut existed) let Lesser Heal through in the whole band between the
    // cheapest and the top rank: live 5-man, a level-60 priest paid 75 for
    // Lesser Heal rank 3 while Heal rank 1 (155) was affordable, because
    // rank 4 (305) was not. Mana only: a cast in progress or a cooldown on
    // Heal (walk 55: Durgrim cast Lesser Heal 13 and 6 times with Heal
    // known) does not let Lesser Heal through. A priest that cannot pay even
    // the cheapest Heal rank keeps Lesser Heal as its low-mana fallback.
    // Explicit player orders are untouched (multipliers only shape
    // automatic selection).
    inline bool PriestSuppressLesserHeal(bool knowsHeal, bool healAffordable)
    {
        return knowsHeal && healAffordable;
    }

    // Whether the bot can pay the cheapest Heal rank it knows. `probedCost` is that rank's mana cost, as
    // Spell::CalculatePowerCost prices it with no spell object: the flat school modifier, the percent-of-base-mana part
    // and the aura cost multiplier are counted, but SPELLMOD_COST (Improved Healing, Inner Focus) is not, the same as
    // the cast probe's own check. The price is therefore a little high, which leans toward letting Lesser Heal through.
    // `mana` is the bot's current mana. The core refuses a cast only when mana < cost.
    inline bool PriestProbedHealAffordable(std::uint32_t probedCost, std::uint32_t mana)
    {
        return probedCost <= mana;
    }

    // The spell the wand probe tries for the slow heal: "heal" while Lesser Heal is suppressed (the probe then tells the
    // wand to stop for a castable Heal), "lesser heal" otherwise. It reads the same suppression the multiplier does, so
    // below the cheapest Heal rank's price the probe asks for Lesser Heal, the heal the bot will cast.
    inline const char* PriestSlowHealProbeSpell(bool lesserHealSuppressed)
    {
        return lesserHealSuppressed ? "heal" : "lesser heal";
    }
}
