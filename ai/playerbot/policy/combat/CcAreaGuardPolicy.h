#pragma once

// The enemy-area scan both crowd-control area guards read: the cast-start guard
// (GenericSpellActions.cpp BreaksCcInArea) and the running channel or ground
// effect's cancel (CcGuard::CcInRunningArea). A crowd-controlled unit attacks
// nobody, so it carries no threat on this bot and never enters "attackers":
// a sheep placed before this bot touched the pack was invisible to the start
// guard while the channel check found it, and the area spell was cast,
// cancelled and cast again. Both now read the same "possible targets no los"
// list through this scan.
//
// Plain candidates and callables only: the callers own the game state (unit
// lookup, aliveness, map, the area shape, the damage-breakable CC test), so
// tools/test_cc_area_guard_policy.cpp compiles the real rule.

#include <cstdint>
#include <list>

namespace ai
{
    // The core's enemy-area shape (WorldObjectSpellAreaTargetCheck): horizontal
    // reach and vertical separation are tested separately, i.e. a cylinder. A
    // mob on stairs or a slope can be inside both while its straight-line
    // distance from the blast centre exceeds the radius, so the scan must not
    // judge candidates by one 3D distance. `horizontalReach` is the unit's
    // combat reach, which WorldObject::IsInRange2d adds to the radius.
    inline bool CcAreaCylinderContains(float horizontalDistance, float heightDifference, float radius,
        float horizontalReach = 0.0f)
    {
        return radius > 0.0f && horizontalDistance <= radius + horizontalReach &&
            heightDifference >= -radius && heightDifference <= radius;
    }

    // True when a candidate `getUnit` resolves stands alive on `mapId`, inside
    // the area, and `breakableCc` judges it damage-breakable crowd control.
    // `inArea(unit, x, y, z, radius)` is the area test of the spell that is
    // about to run (production: the cylinder above, from the unit's exact 2D
    // distance and combat reach).
    template <typename Guid, typename GetUnit, typename Alive, typename SameMap, typename InArea,
        typename BreakableCc>
    inline bool AnyBreakableCcInArea(std::list<Guid> const& candidates, GetUnit getUnit, Alive alive,
        SameMap sameMap, InArea inArea, BreakableCc breakableCc, std::uint32_t mapId, float x, float y, float z,
        float radius)
    {
        for (Guid const& guid : candidates)
        {
            auto* const unit = getUnit(guid);
            if (!unit || !alive(unit) || !sameMap(unit, mapId))
                continue;
            if (!inArea(unit, x, y, z, radius))
                continue;
            if (breakableCc(unit))
                return true;
        }
        return false;
    }
}
