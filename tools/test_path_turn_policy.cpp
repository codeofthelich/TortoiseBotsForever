#include "../ai/playerbot/policy/move/PathTurnSmoothingPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using ai::PathTurnCorner;
using ai::PathTurnPoint;
using ai::RoundPathTurn;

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

    // Straight path: no rounding.
    {
        PathTurnPoint a{0, 0, 0}, b{5, 0, 0}, c{10, 0, 0};
        Check(!RoundPathTurn(a, b, c, 2.0f).rounded, "straight line does not round");
        ++checks;
    }

    // 90-degree left turn, radius 2: tangent length ~2, arc stays inside the corner box and is ~2 yd from the centre.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{10, 10, 0};
        PathTurnCorner r = RoundPathTurn(a, b, c, 2.0f);
        Check(r.rounded, "90-degree corner rounds");
        Check(r.points.size() >= 4, "corner emits an arc");
        Check(std::fabs(r.points.front().x - 8.0f) < 0.01f && std::fabs(r.points.front().y) < 0.01f, "start tangent on incoming leg");
        Check(std::fabs(r.points.back().x - 10.0f) < 0.01f && std::fabs(r.points.back().y - 2.0f) < 0.01f, "end tangent on outgoing leg");
        float const cx = 8.0f, cy = 2.0f;
        for (PathTurnPoint const& p : r.points)
            Check(std::fabs(std::hypot(p.x - cx, p.y - cy) - 2.0f) < 0.01f, "arc points lie on the turn circle");
        ++checks;
    }

    // 90-degree right turn mirrors the left one.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{10, -10, 0};
        PathTurnCorner r = RoundPathTurn(a, b, c, 2.0f);
        Check(r.rounded, "right turn rounds");
        Check(std::fabs(r.points.front().x - 8.0f) < 0.01f && std::fabs(r.points.front().y) < 0.01f, "right start tangent");
        Check(std::fabs(r.points.back().x - 10.0f) < 0.01f && std::fabs(r.points.back().y + 2.0f) < 0.01f, "right end tangent");
        ++checks;
    }

    // Short segments cap the tangent to 40% of each leg so adjacent corners cannot overlap.
    {
        PathTurnPoint a{0, 0, 0}, b{1, 0, 0}, c{1, 1, 0};
        PathTurnCorner r = RoundPathTurn(a, b, c, 2.0f);
        Check(r.rounded, "short corner rounds");
        Check(std::fabs(r.points.front().x - 0.6f) < 0.01f, "tangent capped at 40% of the short leg");
        Check(std::fabs(r.points.front().y) < 0.01f && std::fabs(r.points.back().x - 1.0f) < 0.01f, "capped tangents stay on their legs");
        ++checks;
    }

    // Height follows the legs at the tangent points.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 5}, c{10, 10, 5};
        PathTurnCorner r = RoundPathTurn(a, b, c, 2.0f);
        Check(r.rounded && std::fabs(r.points.front().z - 4.0f) < 0.01f && std::fabs(r.points.back().z - 5.0f) < 0.01f,
            "z interpolates along the adjacent legs");
        ++checks;
    }

    // Near-straight and reversal corners are left alone.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{20, 0.1f, 0};
        Check(!RoundPathTurn(a, b, c, 2.0f).rounded, "nearly straight corner stays as is");
        PathTurnPoint back{0, 0, 0};
        Check(!RoundPathTurn(a, b, back, 2.0f).rounded, "reversal stays as is");
        ++checks;
    }

    std::printf("PASS: test_path_turn_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
