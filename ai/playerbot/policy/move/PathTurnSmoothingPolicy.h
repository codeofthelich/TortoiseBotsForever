#pragma once

#include <algorithm>
#include <cmath>

// Pure policy: cut a walking path's corners the way a player does when changing direction while moving forward:
// instead of reaching the waypoint and snapping to the new direction there, the turn is spread over the segments
// before and after it. Each corner is replaced by two points on its own legs (Chaikin corner cutting): one a
// fraction of the way back along the incoming leg, one the same fraction out along the outgoing leg. The segment
// between them turns gradually while the bot advances, instead of rotating at the waypoint. Nearly straight
// points (under about 2.6 degrees) and reversals are not cut — the caller keeps the original point there. The
// caller still checks every cut point and segment on the navmesh and keeps the original corner when any leaves it.
namespace ai
{
    struct PathTurnPoint
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    struct PathTurnCut
    {
        bool cut = false;
        // On the incoming segment (a fraction back from the corner), then on the outgoing segment. Empty when not cut.
        PathTurnPoint incoming;
        PathTurnPoint outgoing;
    };

    inline PathTurnCut ChaikinCornerCut(PathTurnPoint const& prev, PathTurnPoint const& corner, PathTurnPoint const& next,
        float cutFraction = 0.25f)
    {
        PathTurnCut result;
        float const inX = corner.x - prev.x;
        float const inY = corner.y - prev.y;
        float const outX = next.x - corner.x;
        float const outY = next.y - corner.y;
        float const inLen = std::hypot(inX, inY);
        float const outLen = std::hypot(outX, outY);
        if (inLen < 0.05f || outLen < 0.05f || cutFraction <= 0.0f || cutFraction >= 0.5f)
            return result;

        float const dot = (inX * outX + inY * outY) / (inLen * outLen);
        if (dot > 0.999f || dot < -0.87f)
            return result;

        result.incoming = PathTurnPoint{ corner.x - inX * cutFraction, corner.y - inY * cutFraction,
            corner.z + (prev.z - corner.z) * cutFraction };
        result.outgoing = PathTurnPoint{ corner.x + outX * cutFraction, corner.y + outY * cutFraction,
            corner.z + (next.z - corner.z) * cutFraction };
        result.cut = true;
        return result;
    }
}
