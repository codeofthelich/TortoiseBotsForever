#pragma once

#include <string>
#include <vector>

// Warlock curse slot: `.bot choice curse` and the manual curse panel rows.
//   - one order per slot: the core keeps one Curse slot and one Bane slot per
//     warlock, so a saved order and a manual row can only name one curse in a
//     slot. The saved order wins and the stale row stands down, while a row in
//     the other slot is a separate order;
//   - a player's ordered curse replaces this caster's own curse in the same
//     slot, so the order goes through even at the debuff cap: the swap keeps
//     the count flat;
//   - an automatic pick leaves the running curse alone and stays capped.
// Pure functions of already-read facts, unit-tested on their own
// (tools/test_warlock_curse_slot_policy.cpp).

namespace TortoiseBots
{

// Panel rows that select this curse without a saved order; the merged
// Elements curse answers to the `curse shadow` alias too.
inline std::vector<std::string> WarlockCurseManualStrategies(std::string const& curseSpell)
{
    if (curseSpell == "curse of the elements")
        return { "curse elements", "curse shadow" };
    if (curseSpell == "curse of agony")
        return { "curse agony" };
    if (curseSpell == "curse of doom")
        return { "curse doom" };
    if (curseSpell == "curse of recklessness")
        return { "curse recklessness" };
    if (curseSpell == "curse of weakness")
        return { "curse weakness" };
    if (curseSpell == "curse of tongues")
        return { "curse tongues" };
    if (curseSpell == "curse of exhaustion")
        return { "curse exhaustion" };
    return {};
}

// The core keeps one Curse slot and one Bane slot per warlock on a target
// (SpellInfo::IsAuraExclusiveBySpecificPerCasterWith): Agony and Doom are
// Banes there, every other curse is a Curse, and the two slots stand side by
// side.
inline bool WarlockCurseIsBane(std::string const& curseSpell)
{
    return curseSpell == "curse of agony" || curseSpell == "curse of doom";
}

// Does this exact cast carry the effective player order? A saved `.bot choice`
// word and a manual row in the same slot are two orders for one aura: the
// saved order wins, so the stale row cannot swap the aura back every cast. A
// manual row in the other slot (a Bane beside a Curse) is its own order and
// still selects its cast. An automatic pick is no order.
inline bool WarlockCurseIsPlayerOrdered(std::string const& orderedCurse, std::string const& castCurse, bool manualRow)
{
    if (castCurse.empty())
        return false;
    if (orderedCurse.empty())
        return manualRow;
    if (orderedCurse == castCurse)
        return true;
    return manualRow && WarlockCurseIsBane(orderedCurse) != WarlockCurseIsBane(castCurse);
}

// May this ordered cast replace the running curse in its slot? A saved order
// has already beaten a stale row for the slot; two orders of the same rank
// (two manual rows) do not fight, so the one already up keeps the aura. An
// automatic pick replaces nothing.
inline bool WarlockCurseSwapsRunning(bool castPlayerOrdered, bool runningPlayerOrdered)
{
    return castPlayerOrdered && !runningPlayerOrdered;
}

// May a curse spread row cast on a secondary target? With no order at all the
// automatic row may (today's behaviour); with an order set, only the curse
// that order makes effective: a stale manual row must not overwrite the saved
// order's aura on a target the bot switched away from.
inline bool WarlockCurseSpreadCasts(bool anyOrder, bool castPlayerOrdered)
{
    return !anyOrder || castPlayerOrdered;
}

// At the debuff cap only a cast that replaces this caster's own curse in the
// same slot gets through: the core swaps that aura, so the count does not
// grow. A cast into the other slot adds a debuff and stays capped.
inline bool WarlockCurseReplacesAtCap(bool playerOrdered, bool ownCurseInSameSlot)
{
    return playerOrdered && ownCurseInSameSlot;
}

}  // namespace TortoiseBots
