#pragma once
#include "playerbot/playerbot.h"
#include "../generic/ClassChoicePolicy.h"
#include "../../policy/class/WarlockHavocPolicy.h"
#include "../../../../runtime/policy/class/WarlockCurseSlotPolicy.h"

namespace ai
{
// The curse the saved `.bot choice curse` order wants, as its spell name; empty
// on auto or when the bot no longer knows it (respec falls back to auto).
// Doom keeps no sanity rules here: if ordered, it is cast.
inline std::string OrderedCurseFor(PlayerbotAI* ai)
{
    std::string const stored =
        ai->GetAiObjectContext()->GetValue<std::string>("manual saved string", "choice curse")->Get();
    // The one word-to-spell resolver the command and the addon validate with,
    // so a saved "shadow" casts the same merged Forever curse a new order does.
    std::string const want = ChoiceSpell(CHOICE_CURSE, stored);
    if (want.empty())
        return std::string();
    return ai->HasSpell(want) ? want : std::string();
}

// Does a curse panel row select this curse for the player? Rows come from the
// panel or `.tb strategy`; the merged Elements curse has the `curse shadow`
// alias row too.
inline bool CurseManualRowActive(PlayerbotAI* ai, std::string const& spell)
{
    for (std::string const& row : TortoiseBots::WarlockCurseManualStrategies(spell))
        if (ai->HasStrategy(row, BotState::BOT_STATE_COMBAT))
            return true;
    return false;
}

// The player's manual Curse of the Elements row(s). `curse shadow` is the
// alias for the curse Forever merged into Elements (Curse of Shadow): it
// registers the same trigger and action names, so every gate that lifts the
// automatic curse rules for `curse elements` has to lift them for the alias
// too. Whether the row is the effective order is CurseElementsOrdered's call.
inline bool CurseElementsManual(PlayerbotAI* ai)
{
    return CurseManualRowActive(ai, "curse of the elements");
}

// The caster's own curse on the target, in either slot: the core keeps one
// curse per warlock per slot, so a second warlock may hold a different one
// beside it.
inline bool HasMyCurseOn(PlayerbotAI* ai, Unit* target)
{
    if (!target)
        return false;
    static const char* const curses[] = {
        "curse of agony", "curse of doom", "curse of recklessness",
        "curse of the elements", "curse of weakness", "curse of tongues",
        "curse of exhaustion"
    };
    for (const char* curse : curses)
        if (ai->HasAura(curse, target, false, true))
            return true;
    return false;
}

// The caster's own curse in the slot this cast lands in (Curse or Bane): only
// that one is swapped by the cast, so only that one keeps the debuff count
// flat at the cap.
inline bool HasMyCurseInSlot(PlayerbotAI* ai, Unit* target, std::string const& castSpell)
{
    if (!target)
        return false;
    if (TortoiseBots::WarlockCurseIsBane(castSpell))
        return ai->HasAura("curse of agony", target, false, true) ||
               ai->HasAura("curse of doom", target, false, true) ||
               // Bane of Havoc fills the Bane slot beside Agony and Doom.
               ai->HasAura(HAVOC_AURA_ID, target, true);
    return ai->HasAura("curse of the elements", target, false, true) ||
           ai->HasAura("curse of weakness", target, false, true) ||
           ai->HasAura("curse of tongues", target, false, true) ||
           ai->HasAura("curse of recklessness", target, false, true) ||
           ai->HasAura("curse of exhaustion", target, false, true);
}

// Is this exact cast the player's effective order? A saved `.bot choice curse`
// word or the curse's own manual row counts; a saved word in the same slot
// wins over the row, so the two cannot swap one aura back and forth. The
// automatic pick does not count.
inline bool CurseCastPlayerOrdered(PlayerbotAI* ai, std::string const& spell)
{
    return TortoiseBots::WarlockCurseIsPlayerOrdered(OrderedCurseFor(ai), spell, CurseManualRowActive(ai, spell));
}

// The player asked for the merged curse: a saved `.bot choice` order, or its
// manual row (the `curse shadow` alias too) when no saved order overrides it.
// The trigger and the cast both ask this, so they always resolve the same
// target and the same slot rule.
inline bool CurseElementsOrdered(PlayerbotAI* ai)
{
    return CurseCastPlayerOrdered(ai, "curse of the elements");
}

// May this curse's spread row cast on a secondary target? With no order the
// automatic row may; with an order set only the curse that order makes
// effective can spread, so a stale manual row cannot overwrite the saved
// order's aura on an enemy the bot switched away from.
inline bool CurseSpreadCastAllowed(PlayerbotAI* ai, std::string const& spell)
{
    return TortoiseBots::WarlockCurseSpreadCasts(!OrderedCurseFor(ai).empty(),
                                                CurseCastPlayerOrdered(ai, spell));
}

// The order replaces this caster's own curse in the cast's slot, so the debuff
// cap must not hold the cast back while the spell is trained and the target is
// alive.
inline bool CurseOrderReplacesOwnCurse(PlayerbotAI* ai, std::string const& spell, Unit* target)
{
    if (!target || !target->IsAlive() || !ai->HasSpell(spell))
        return false;
    return TortoiseBots::WarlockCurseReplacesAtCap(CurseCastPlayerOrdered(ai, spell),
                                                   HasMyCurseInSlot(ai, target, spell));
}
}
