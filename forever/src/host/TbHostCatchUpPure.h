// The host's convenience catch-up: a bot bound to a master is teleported next to it when it is far away and out
// of sight (BotMgr::Think). Core-free, so forever/tools/test_host_catch_up.cpp compiles it with a bare g++.
//
// An open guild order is the player's own command (farm, deliver, buy) and owns the bot's walk until the row
// ends. Pulling the bot back to the master mid-trip undoes the trip: a grouped companion given a farm order was
// teleported home every 30 s, so its travel target never got closer and it never left the player. Only the
// same-map catch-up stands down; reuniting a bot with a master on another map still needs the host teleport.
#pragma once

#include <cmath>

namespace tbhost
{
namespace catchup
{

inline bool CatchUpMayPullBot(bool sameMap, bool hasOpenOrder)
{
    return !sameMap || !hasOpenOrder;
}

// The catch-up teleport lands the bot beside its master. Try the master's own
// spot first, then a ring of nearby offsets so a master standing against a wall
// or on a narrow ledge still has a clear landing on the same floor.
struct CatchUpLandingOffset
{
    float dx = 0.0f;
    float dy = 0.0f;
};

inline int CatchUpLandingCandidateCount()
{
    return 9;
}

inline bool CatchUpLandingOffsetAt(int index, float& dx, float& dy)
{
    static CatchUpLandingOffset const kOffsets[] = {
        { 0.0f, 0.0f },
        { 2.0f, 0.0f }, { 1.5f, 1.5f }, { 0.0f, 2.0f }, { -1.5f, 1.5f },
        { -2.0f, 0.0f }, { -1.5f, -1.5f }, { 0.0f, -2.0f }, { 1.5f, -1.5f },
    };
    if (index < 0 || index >= CatchUpLandingCandidateCount())
        return false;
    dx = kOffsets[index].dx;
    dy = kOffsets[index].dy;
    return true;
}

// The landing must have a known floor within a walkable step of the master's
// own feet, never a lower floor through a hole or a balcony edge.
constexpr float kCatchUpLandingMaxStepYd = 4.0f;

inline bool CatchUpLandingFloorOk(bool floorKnown, float floorZ, float masterZ, float maxStepYd = kCatchUpLandingMaxStepYd)
{
    if (!floorKnown || !std::isfinite(floorZ) || !std::isfinite(masterZ))
        return false;
    if (floorZ <= -100000.0f)
        return false;
    return std::fabs(floorZ - masterZ) <= maxStepYd;
}

// A nearby candidate must also be in sight of the master at landing height
// (not through or inside a wall). The master's own spot needs no sight test:
// the master already occupies it.
inline bool CatchUpLandingOk(bool floorKnown, float floorZ, float masterZ, bool seesMaster, bool isMasterSpot)
{
    if (!CatchUpLandingFloorOk(floorKnown, floorZ, masterZ))
        return false;
    return isMasterSpot || seesMaster;
}

} // namespace catchup
} // namespace tbhost
