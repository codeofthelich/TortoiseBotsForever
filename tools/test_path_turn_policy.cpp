#include "../ai/playerbot/policy/move/PathTurnSmoothingPolicy.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using ai::ChaikinCornerCut;
using ai::PathTurnCut;
using ai::PathTurnPoint;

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

    // 90-degree left turn: the cut points sit a quarter of the way back along the incoming leg and out along the
    // outgoing leg, so the direction change spreads across the segment between them instead of snapping at the corner.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{10, 10, 0};
        PathTurnCut r = ChaikinCornerCut(a, b, c);
        Check(r.cut, "90-degree corner is cut");
        Check(std::fabs(r.incoming.x - 7.5f) < 0.01f && std::fabs(r.incoming.y) < 0.01f, "incoming point on the incoming leg");
        Check(std::fabs(r.outgoing.x - 10.0f) < 0.01f && std::fabs(r.outgoing.y - 2.5f) < 0.01f, "outgoing point on the outgoing leg");
        ++checks;
    }

    // 90-degree right turn mirrors the left one.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{10, -10, 0};
        PathTurnCut r = ChaikinCornerCut(a, b, c);
        Check(r.cut, "right turn is cut");
        Check(std::fabs(r.incoming.x - 7.5f) < 0.01f && std::fabs(r.incoming.y) < 0.01f, "right incoming point");
        Check(std::fabs(r.outgoing.x - 10.0f) < 0.01f && std::fabs(r.outgoing.y + 2.5f) < 0.01f, "right outgoing point");
        ++checks;
    }

    // Short legs are cut by the same fraction, never more than half of either leg.
    {
        PathTurnPoint a{0, 0, 0}, b{1, 0, 0}, c{1, 1, 0};
        PathTurnCut r = ChaikinCornerCut(a, b, c);
        Check(r.cut, "short corner is cut");
        Check(std::fabs(r.incoming.x - 0.75f) < 0.01f && std::fabs(r.incoming.y) < 0.01f, "short incoming point");
        Check(std::fabs(r.outgoing.x - 1.0f) < 0.01f && std::fabs(r.outgoing.y - 0.25f) < 0.01f, "short outgoing point");
        ++checks;
    }

    // Height follows the legs at the cut points.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 5}, c{10, 10, 5};
        PathTurnCut r = ChaikinCornerCut(a, b, c);
        Check(r.cut && std::fabs(r.incoming.z - 3.75f) < 0.01f && std::fabs(r.outgoing.z - 5.0f) < 0.01f,
            "z interpolates along the adjacent legs");
        ++checks;
    }

    // Nearly straight points and reversals are left alone; degenerate legs never cut.
    {
        PathTurnPoint a{0, 0, 0}, b{10, 0, 0}, c{20, 0.1f, 0};
        Check(!ChaikinCornerCut(a, b, c).cut, "nearly straight corner stays as is");
        PathTurnPoint back{0, 0, 0};
        Check(!ChaikinCornerCut(a, b, back).cut, "reversal stays as is");
        PathTurnPoint same{0, 0, 0};
        Check(!ChaikinCornerCut(same, b, c).cut, "degenerate incoming leg never cuts");
        ++checks;
    }

    std::printf("PASS: test_path_turn_policy (%d checks, 0 failed)\n", checks);
    return 0;
}
