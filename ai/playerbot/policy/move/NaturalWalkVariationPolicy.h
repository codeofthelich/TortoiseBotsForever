#pragma once

#include "PathTurnSmoothingPolicy.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Pure policy: add natural walking variation to the long straight segments of a ground path. A real player rarely holds
// one exact line: they drift a little left and right, sometimes stay straight, and change direction at irregular
// intervals. Every original waypoint (and every path corner) is kept; only the interiors of segments at least
// minSegmentYd long receive a few lateral points. The caller still checks each point on the navmesh and keeps the
// original path when any point leaves it.
namespace ai
{
    inline std::uint32_t NextNaturalWalkRandom(std::uint32_t& state)
    {
        if (!state)
            state = 0x6d2b79f5u;
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    inline float NaturalWalkUnit(std::uint32_t& state)
    {
        return static_cast<float>(NextNaturalWalkRandom(state) & 0x00FFFFFFu) / 16777216.0f;
    }

    inline std::vector<PathTurnPoint> VaryNaturalWalkPath(std::vector<PathTurnPoint> const& path, std::uint32_t seed,
        float minStepYd = 4.0f, float maxStepYd = 9.0f, float minOffsetYd = 0.4f, float maxOffsetYd = 1.5f,
        float endClearanceYd = 3.0f, float cornerClearanceYd = 1.0f, float minSegmentYd = 6.0f)
    {
        if (path.size() < 2 || maxStepYd < minStepYd || maxOffsetYd < minOffsetYd)
            return path;

        std::uint32_t state = seed ? seed : 0x9e3779b9u;
        std::vector<PathTurnPoint> out;
        out.reserve(path.size() + 4);
        out.push_back(path.front());
        int lastSide = 0;

        for (std::size_t i = 0; i + 1 < path.size(); ++i)
        {
            PathTurnPoint const& a = path[i];
            PathTurnPoint const& b = path[i + 1];
            float const dx = b.x - a.x;
            float const dy = b.y - a.y;
            float const length = std::hypot(dx, dy);
            bool const lastSegment = (i + 2 == path.size());
            float const clearStart = cornerClearanceYd;
            float const clearEnd = lastSegment ? std::max(cornerClearanceYd, endClearanceYd) : cornerClearanceYd;

            if (length >= minSegmentYd && length > clearStart + clearEnd + 1.0f)
            {
                float const ux = dx / length;
                float const uy = dy / length;
                float pos = clearStart + minStepYd * 0.5f + NaturalWalkUnit(state) * (maxStepYd - minStepYd);
                float const limit = length - clearEnd;
                while (pos <= limit)
                {
                    float const frac = pos / length;
                    bool const skip = NaturalWalkUnit(state) < 0.15f;
                    if (!skip)
                    {
                        float const strength = minOffsetYd + NaturalWalkUnit(state) * (maxOffsetYd - minOffsetYd);
                        int side = NaturalWalkUnit(state) < 0.5f ? -1 : 1;
                        if (lastSide != 0 && NaturalWalkUnit(state) < 0.70f)
                            side = -lastSide;
                        lastSide = side;
                        PathTurnPoint p;
                        p.x = a.x + dx * frac + (-uy) * strength * static_cast<float>(side);
                        p.y = a.y + dy * frac + ux * strength * static_cast<float>(side);
                        p.z = a.z + (b.z - a.z) * frac;
                        out.push_back(p);
                    }
                    pos += minStepYd + NaturalWalkUnit(state) * (maxStepYd - minStepYd);
                }
            }
            out.push_back(b);
        }
        return out;
    }
}
