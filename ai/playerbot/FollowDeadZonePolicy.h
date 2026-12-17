#pragma once

// One dead zone shared by every follow mover ("update follow", formation
// station, dungeon pack hold and the stall rescue). A follower that stands
// inside it is in place: no system starts a move, and no two systems can pull
// the bot back and forth between different tolerances.
//
// The floor is "update follow"'s historic 5 yd from the leader. A configured
// wider follow range raises the zone to that range, so a wide leash is not
// overridden by a short catch-up walk.
//
// No core includes; tested in tools/test_follow_dead_zone_policy.cpp.

#include <cmath>

namespace ai
{
    constexpr float kFollowDeadZoneYd = 5.0f;

    inline float FollowDeadZoneForRange(float followRangeYd)
    {
        if (!std::isfinite(followRangeYd) || followRangeYd <= kFollowDeadZoneYd)
            return kFollowDeadZoneYd;
        return followRangeYd;
    }

    inline bool FollowWithinDeadZone(float distanceYd, float followRangeYd)
    {
        if (!std::isfinite(distanceYd) || !std::isfinite(followRangeYd))
            return false;
        return distanceYd <= FollowDeadZoneForRange(followRangeYd);
    }

    // "update follow" measures its dead zone from the formation slot when
    // one is known (a slot can stand outside 5 yd of the leader in a wide
    // formation or in a dungeon), else from the leader.
    inline bool FollowInPlace(float botToLeaderYd, float botToSlotYd, bool hasSlot, float followRangeYd)
    {
        if (!std::isfinite(botToLeaderYd) || !std::isfinite(followRangeYd))
            return false;
        if (hasSlot && std::isfinite(botToSlotYd))
            return FollowWithinDeadZone(botToSlotYd, followRangeYd);
        return FollowWithinDeadZone(botToLeaderYd, followRangeYd);
    }
}
