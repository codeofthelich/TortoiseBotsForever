#pragma once
#include <cstdint>

#include "LootSpecPriorityPolicy.h"

// Pure rule for loot-roll need eligibility by class/role/spec (issue #1284).
//
// A bot may roll NEED only on gear its class and spec actually use well.
// The item's primary stat family comes from DeriveItemStatFamily and the
// bot's from its weight-scale spec family. A caster/healer spec (Spell)
// never NEEDs a physical item; a physical or tank spec never NEEDs a caster
// item; the class must be able to use the stat family at all. Items with no
// clear primary stat fall back to the existing class/spec/item-usage gates.
// Anything that fails here is GREED (the call site demotes the vote).
//
// Core-free so the standalone g++ test can include it directly.

namespace ai
{
    inline bool LootRollNeedFitsRole(ItemStatFamily itemFamily, ItemStatFamily botFamily,
        uint32_t botClass)
    {
        if (itemFamily == ItemStatFamily::None || botFamily == ItemStatFamily::None)
            return true;
        if (!PlayerClassMayUseStatFamily(botClass, itemFamily))
            return false;
        if (botFamily == ItemStatFamily::Spell)
            return itemFamily == ItemStatFamily::Spell;
        return itemFamily != ItemStatFamily::Spell;
    }
}
