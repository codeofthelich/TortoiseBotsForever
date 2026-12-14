#pragma once

#include <cstdint>

class PlayerbotAI;
class Unit;

namespace ai
{
    // Count living members of the bot's group within radiusYd of `centre`
    // (2D, same map) at or below maxHealthPct. With sameSubGroupAsCentre the
    // centre must be a player and only its party counts (Prayer of Healing's
    // target party, Chain Heal's party-only jumps). Group slots only: no grid
    // scan, no DB. The gate itself is AoeHealReachPolicy.h.
    std::uint8_t CountHurtGroupMembersInReach(PlayerbotAI* ai, Unit* centre, float radiusYd,
                                              float maxHealthPct, bool sameSubGroupAsCentre = false);
}
