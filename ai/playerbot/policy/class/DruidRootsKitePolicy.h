#pragma once

// Pure decision rule for the druid's entangling-roots kite:
// - no core includes, so tools/test_druid_roots_kite_policy.cpp can test it
//   standalone.

#include <cstdint>

namespace ai
{
    // Kiting keeps a mob off the bot itself. A root on the tank's target
    // breaks on the tank's next hit and re-arms the trigger, spamming roots
    // and wasting mana and global cooldowns, so only a mob whose current
    // victim is the bot is eligible. The other gates match the shipped trigger.
    inline bool RootsKiteAllowed(bool targetHitsMe, uint8_t attackersCount,
        bool targetUsesMana, bool hasOwnRootsOnAttacker, bool hasMaxDebuffs)
    {
        if (!targetHitsMe)
            return false;
        if (attackersCount > 3)
            return false;
        if (!targetUsesMana)
            return false;
        if (hasOwnRootsOnAttacker)
            return false;
        if (hasMaxDebuffs)
            return false;
        return true;
    }
}
