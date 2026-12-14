#pragma once

#include <cstddef>
#include <cstdint>

// Pure accounting for the area-heal reach gates. An area heal reaches
// allies around its own centre, never around the bot:
//
//   - Chain Heal starts at the primary target and jumps to allies within the
//     core chain-jump radius (CHAIN_SPELL_JUMP_RADIUS, 10 yd); cast on a party
//     member it only jumps to that member's party.
//   - Wild Growth heals allies within 15 yd of the target.
//   - Prayer of Healing heals the target's party within 40 yd of the target
//     (Forever 1.60: 40 yd range, "Party members must be within 40 yards of
//     target").
//
// Counting hurt allies within 30 yd of the bot (or anywhere in the raid)
// armed these casts on allies the spell could not reach. The caller measures
// each member once (distance to the spell's centre, health percent, alive)
// and this header owns the gate, so the radius/health boundaries are testable
// in tools/test_aoe_heal_reach_policy.cpp without the server.

namespace ai
{
    struct AoeAllyReach
    {
        float distanceYd;   // from the spell's centre
        float healthPct;
        bool alive;
    };

    inline bool IsHurtInAoeReach(AoeAllyReach const& ally, float radiusYd, float maxHealthPct)
    {
        return ally.alive && ally.distanceYd <= radiusYd && ally.healthPct <= maxHealthPct;
    }

    inline std::uint8_t CountHurtAlliesInReach(AoeAllyReach const* allies, std::size_t count,
                                               float radiusYd, float maxHealthPct)
    {
        std::uint8_t hurt = 0;
        for (std::size_t i = 0; i < count; ++i)
            if (IsHurtInAoeReach(allies[i], radiusYd, maxHealthPct))
                ++hurt;
        return hurt;
    }
}
