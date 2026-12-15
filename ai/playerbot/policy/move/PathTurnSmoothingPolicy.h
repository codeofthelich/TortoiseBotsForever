#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Pure policy: round a sharp corner of a walking path into a small circular arc, the way a player's body turns while
// moving forward instead of snapping to the new direction at a waypoint. The radius comes from the unit's movement
// speed and MOVE_TURN_RATE (the core's 180 deg/s turn speed): a bot running at 7 yd/s turns with about a 2.2 yd
// radius. Tangent lengths are capped to a share of the adjacent segments so neighbouring corners cannot overlap.
namespace ai
{
    struct PathTurnPoint
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    struct PathTurnCorner
    {
        bool rounded = false;
        // S (on the incoming segment), the interior arc points, then E (on the outgoing segment). Empty when not rounded.
        std::vector<PathTurnPoint> points;
    };

    inline PathTurnCorner RoundPathTurn(PathTurnPoint const& prev, PathTurnPoint const& corner, PathTurnPoint const& next,
        float turnRadiusYd, float maxSegmentFraction = 0.4f, float minTurnRadians = 0.08f, float maxTurnRadians = 2.6f,
        float maxArcStepRadians = 0.26f)
    {
        PathTurnCorner result;
        float const inX = corner.x - prev.x;
        float const inY = corner.y - prev.y;
        float const outX = next.x - corner.x;
        float const outY = next.y - corner.y;
        float const inLen = std::hypot(inX, inY);
        float const outLen = std::hypot(outX, outY);
        if (inLen < 0.05f || outLen < 0.05f || turnRadiusYd <= 0.0f)
            return result;

        float const d1x = inX / inLen;
        float const d1y = inY / inLen;
        float const d2x = outX / outLen;
        float const d2y = outY / outLen;
        float const dot = std::clamp(d1x * d2x + d1y * d2y, -1.0f, 1.0f);
        float const turnAngle = std::acos(dot);
        if (turnAngle < minTurnRadians || turnAngle > maxTurnRadians)
            return result;
        float const cross = d1x * d2y - d1y * d2x;
        if (std::fabs(cross) < 0.0001f)
            return result;

        float const tanHalf = std::tan(turnAngle * 0.5f);
        if (!(tanHalf > 0.0001f))
            return result;
        float const desired = turnRadiusYd * tanHalf;
        float const maxTangent = maxSegmentFraction * std::min(inLen, outLen);
        float const tangent = std::min(desired, maxTangent);
        if (tangent < 0.12f)
            return result;
        float const radius = tangent / tanHalf;
        if (!(radius > 0.05f))
            return result;

        PathTurnPoint start;
        start.x = corner.x - d1x * tangent;
        start.y = corner.y - d1y * tangent;
        start.z = corner.z + (prev.z - corner.z) * (tangent / inLen);
        PathTurnPoint end;
        end.x = corner.x + d2x * tangent;
        end.y = corner.y + d2y * tangent;
        end.z = corner.z + (next.z - corner.z) * (tangent / outLen);

        float const side = cross > 0.0f ? 1.0f : -1.0f;
        float const centerX = start.x + side * (-d1y) * radius;
        float const centerY = start.y + side * d1x * radius;
        float const startAngle = std::atan2(start.y - centerY, start.x - centerX);
        int const steps = std::clamp(static_cast<int>(std::ceil(turnAngle / maxArcStepRadians)), 2, 10);

        result.points.reserve(static_cast<std::size_t>(steps) + 1);
        result.points.push_back(start);
        for (int step = 1; step < steps; ++step)
        {
            float const frac = static_cast<float>(step) / static_cast<float>(steps);
            float const angle = startAngle + side * turnAngle * frac;
            PathTurnPoint point;
            point.x = centerX + std::cos(angle) * radius;
            point.y = centerY + std::sin(angle) * radius;
            point.z = start.z + (end.z - start.z) * frac;
            result.points.push_back(point);
        }
        result.points.push_back(end);
        result.rounded = true;
        return result;
    }
}
