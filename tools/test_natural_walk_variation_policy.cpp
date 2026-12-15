#include "../ai/playerbot/policy/move/NaturalWalkVariationPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using ai::PathTurnPoint;
using ai::VaryNaturalWalkPath;

static void Check(bool ok, char const* what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

int main()
{
    int checks = 0;

    // Short paths stay untouched.
    {
        std::vector<PathTurnPoint> path{ {0, 0, 0}, {3, 0, 0} };
        auto out = VaryNaturalWalkPath(path, 42);
        Check(out.size() == 2 && out.front().x == 0 && out.back().x == 3, "short path unchanged");
        ++checks;
    }

    // A long straight segment gets lateral variation, keeps its endpoints, stays within the offset band and leaves the
    // end clearance clear.
    {
        std::vector<PathTurnPoint> path{ {0, 0, 0}, {40, 0, 0} };
        auto out = VaryNaturalWalkPath(path, 12345);
        Check(out.size() > 3, "long path receives intermediate points");
        Check(out.front().x == 0 && out.back().x == 40 && out.back().y == 0, "endpoints unchanged");
        bool sawLeft = false, sawRight = false;
        float previousX = 0.0f;
        for (std::size_t i = 1; i + 1 < out.size(); ++i)
        {
            PathTurnPoint const& p = out[i];
            Check(p.x > previousX, "points advance along the path");
            previousX = p.x;
            Check(p.x <= 40.0f - 3.0f + 0.001f, "no variation inside the end clearance");
            float const offset = std::fabs(p.y);
            Check(offset >= 0.4f - 0.001f && offset <= 1.5f + 0.001f, "lateral offset stays in the configured band");
            if (p.y > 0.0f) sawLeft = true;
            if (p.y < 0.0f) sawRight = true;
        }
        Check(sawLeft && sawRight, "path moves both left and right");
        ++checks;
    }

    // Same seed is deterministic; different seeds vary.
    {
        std::vector<PathTurnPoint> path{ {0, 0, 0}, {40, 0, 0} };
        auto a = VaryNaturalWalkPath(path, 7);
        auto b = VaryNaturalWalkPath(path, 7);
        auto c = VaryNaturalWalkPath(path, 8);
        Check(a.size() == b.size(), "same seed same size");
        bool same = true;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].z != b[i].z)
                same = false;
        Check(same, "same seed same points");
        bool differs = a.size() != c.size();
        if (!differs)
            for (std::size_t i = 0; i < a.size(); ++i)
                if (a[i].x != c[i].x || a[i].y != c[i].y)
                    differs = true;
        Check(differs, "different seed varies the path");
        ++checks;
    }

    // Corners (original waypoints) are kept and z follows the segment.
    {
        std::vector<PathTurnPoint> path{ {0, 0, 0}, {30, 0, 10}, {30, 30, 10} };
        auto out = VaryNaturalWalkPath(path, 99);
        bool hasCorner = false;
        for (PathTurnPoint const& p : out)
            if (p.x == 30.0f && p.y == 0.0f && p.z == 10.0f)
                hasCorner = true;
        Check(hasCorner, "original corner waypoint kept");
        for (PathTurnPoint const& p : out)
            Check(p.z >= -0.001f && p.z <= 10.001f, "height stays in the segment range");
        ++checks;
    }

    std::printf("PASS: test_natural_walk_variation_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
