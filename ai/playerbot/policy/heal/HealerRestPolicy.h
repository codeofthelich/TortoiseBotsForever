#pragma once

#include <cstdint>

// Pure decision rule for the out-of-combat healer rest-first order.
//
// A healing bot that is low on mana used to keep topping up a medium or
// almost-full member with a cheap heal (the priest's Lesser Heal and kin)
// instead of sitting down to drink: every non-combat heal band outranks the
// drink trigger (ACTION_HIGH / ACTION_LIGHT_HEAL against relevance 6.0), and
// once mana was below the cheapest efficient heal the cheap fallback kept
// firing. The rule here is the single gate the top-up health bands and the
// non-danger heal-over-time rows read: while nobody is in combat and nobody
// is below the low-health line, a mana-using healer whose mana is under the
// drink start line (or that is still drinking / resuming a drink below the
// stop line) rests first, and only then tops the party up.
//
// Critical and low health are not gated: danger always heals immediately.
// A healer with no usable drink (no water in the bags and no item cheat) is
// not gated either, so it falls back to healing instead of idling. The
// in-combat engines also see anyoneInCombat = true here, so combat is
// unchanged.
//
// No core includes: callers in strategy/ translate game state into plain
// inputs, so the rule stays testable in tools/test_healer_rest_policy.cpp
// without the server.

namespace ai
{
    // The mana line HighManaTrigger ("high mana") opens the drink at. Shared
    // with the healer rest rule so the two cannot drift apart.
    inline constexpr std::uint8_t HealerRestStartManaPct = 65;

    struct HealerRestState
    {
        bool healer = false;              // the bot carries a heal-spec strategy
        bool usesMana = false;            // has a mana pool to refill
        bool anyoneInCombat = false;      // the bot or a party member is fighting
        bool anyoneBelowLowHealth = false; // self or a party member below the low-health line
        bool hasDrink = false;            // usable drink in the bags, or the item cheat
        bool canDrinkNow = false;         // should-drink gate open and the meal gate not holding
        bool drinkingNow = false;         // a seated drink aura is active
        bool drinkUnfinished = false;     // a drink was started and cut short
        std::uint8_t manaPct = 100;       // current mana percent
        std::uint8_t drinkStartPct = HealerRestStartManaPct; // HighManaTrigger's drink start line
        std::uint8_t drinkStopPct = 85;   // DrinkStopManaPct stop line
    };

    // The part of the rule that only looks at the healer's own mana state:
    // a fresh drink is wanted under the start line, and an already running or
    // interrupted drink is finished to the stop line before any top-up.
    inline bool HealerRestWanted(std::uint8_t manaPct, std::uint8_t drinkStartPct,
        std::uint8_t drinkStopPct, bool drinkingNow, bool drinkUnfinished)
    {
        if (drinkingNow)
            return manaPct < drinkStopPct;
        if (drinkUnfinished && manaPct < drinkStopPct)
            return true;
        return manaPct < drinkStartPct;
    }

    // True when a non-danger top-up heal must wait for the healer's drink.
    // drinkingNow holds even if the start gate is closed (the bot is already
    // seated; a new action is not needed to keep it there until the stop
    // line). Every other rest start needs canDrinkNow, so the healer never
    // defers a heal to a drink the follow-first or meal gate would refuse.
    inline bool HealerShouldRestBeforeTopUp(HealerRestState const& state)
    {
        if (!state.healer || !state.usesMana)
            return false;
        if (state.anyoneInCombat || state.anyoneBelowLowHealth)
            return false;
        // Drinking the last ration empties the bag list while the seated aura
        // is still running: an active drink is itself proof of a drink.
        if (!state.hasDrink && !state.drinkingNow)
            return false;
        if (!HealerRestWanted(state.manaPct, state.drinkStartPct, state.drinkStopPct,
                state.drinkingNow, state.drinkUnfinished))
            return false;
        if (state.drinkingNow)
            return true;
        return state.canDrinkNow;
    }

    // #1296 safety net: with no real fight (no live attacker has a party member or pet as its victim) a healer that
    // is nearly dry stops its light and medium heals until it has mana again, drink or no drink, combat flag or not.
    // A mob nobody fights kept the party flagged in combat, the drink was refused, and the priest cast rank-1 Lesser
    // Heal on every spirit tick: each cast restarted the five-second rule, so it stayed near 0 % for minutes.
    // Critical and low health rows are not gated (they never call this), and a real fight lifts the hold at once.
    inline constexpr std::uint8_t HealerDryManaPct = 30;     // the hold starts below this
    inline constexpr std::uint8_t HealerDryResumePct = 50;   // ... and lasts until this
    // The new hold state; `holding` is the previous one.
    inline bool HealerDryHold(bool realFight, std::uint8_t manaPct, bool holding)
    {
        if (realFight)
            return false;
        if (manaPct < HealerDryManaPct)
            return true;
        return holding && manaPct < HealerDryResumePct;
    }
}
