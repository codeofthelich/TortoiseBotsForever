#pragma once

#include <cstdint>

// Which Conjure Food / Conjure Water rank a mage casts.
//
// A conjure spell creates basePoints + pointsPerLevel * (min(casterLevel, maxLevel) - spellLevel) items, so a rank
// makes its fewest items on the level it is learned and its most just before the next rank replaces it. On Forever
// Conjure Water rank 6 (10139, spell level 50) makes 2 items for a level 50 mage while rank 5 (10138, capped at level
// 49) still makes 20; Conjure Food rank 6 (10145, spell level 52) against rank 5 (10144) the same way. Picking the
// highest rank left a level 50 party with two drinks per 585-mana cast and every full rest short of mana
// (maro-full13-1456: 90 casts, 172 drinks, nothing left at the next rest).
//
// Rule: the highest rank that makes at least kConjureEnoughItems items; below that the rank that makes the most.
// Pure rule. The world side (forever/ai GenericSpellActions.cpp, CastSpellAction::Execute) reads each known rank's
// effect value for the casting bot and hands the numbers here, so the standalone test never links the server.
namespace ai
{
    struct ConjureCandidate
    {
        uint32_t spellId = 0;
        int32_t items = 0;   // items one cast makes, already clamped to the created item's stack size
    };

    // A stack worth casting for: a party's full rest drinks about this many (a mage with fewer casts for them again).
    inline constexpr int32_t kConjureEnoughItems = 10;

    // The highest rank that makes enough items per cast. When no rank does, the one that makes the most (the higher spell
    // id on a tie). A higher rank holds a better item, so the rule only steps down while the newest rank is still on its
    // first levels. 0 when there is no candidate.
    inline uint32_t PickConjureSpell(ConjureCandidate const* candidates, uint32_t count)
    {
        int32_t most = 0;
        for (uint32_t i = 0; i < count; ++i)
            if (candidates[i].items > most)
                most = candidates[i].items;
        int32_t const need = most < kConjureEnoughItems ? most : kConjureEnoughItems;

        ConjureCandidate const* best = nullptr;
        for (uint32_t i = 0; i < count; ++i)
        {
            ConjureCandidate const& c = candidates[i];
            if (c.items >= need && (!best || c.spellId > best->spellId))
                best = &c;
        }
        return best ? best->spellId : 0;
    }

    // The items one cast makes: the effect value, at least 1, at most the item's stack size (Spell::DoCreateItem).
    inline int32_t ConjureItemsPerCast(int32_t effectValue, uint32_t maxStack)
    {
        int32_t const cap = maxStack > 0 ? int32_t(maxStack) : 1;
        if (effectValue < 1)
            return 1;
        return effectValue > cap ? cap : effectValue;
    }
}
