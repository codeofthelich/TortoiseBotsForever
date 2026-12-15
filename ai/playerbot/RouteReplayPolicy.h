// Pure policy: how a dispatched travel leg replays its stored route over
// the live navmesh (MovementAction::DispatchMovement, multi-point branch).
//
// A stored leg (ai_playerbot_travelnode_path, shipped data computed on
// another server's mesh) goes straight into one spline today, so corners cut
// through walls and points float off the mesh. The replay asks this server's
// navmesh for a path from the bot to a stored point ahead and walks the
// mesh's answer instead, so the stored route only says where to go.
//
// Tested in tools/test_route_replay_policy.cpp.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ai
{
    // How the goal is picked when the full stretch cannot be replayed: halve
    // the index into the leg a bounded number of times and try each nearer
    // stored point. The stretch's tail halves toward the head, so the first
    // fallback goal still covers most of the leg.
    constexpr std::uint32_t kRouteReplayHalvings = 2;

    // A mesh answer far longer than the stored stretch means the mesh goes
    // around something the stored route crosses (a jump down, a gap): walk
    // the stored stretch as it is instead of the detour.
    constexpr float kRouteReplayDetourRatio = 3.0f;

    // How far above the ground or water under it a stored route point may lie
    // before the point counts as floating. A ledge, a bridge or a stair reads
    // well under this; a bad travel point thousands of yards up does not.
    constexpr float kStoredLegMaxAirYd = 15.0f;

    // Whether a stored route point hangs in the air. `surfaceZ` is
    // Map::GetWaterOrGroundLevel at the point. A map with no static sample
    // there (a dock, pier or water gap answers INVALID_HEIGHT, -100000) proves
    // nothing about the point's height, so it is never refused as floating:
    // treating the missing sample as ground far below refused a taxi-landed
    // bot standing on Rut'theran's dock on every tick. NaN is a missed
    // lookup too, not a height.
    inline bool StoredLegHangsInTheAir(float pointZ, float surfaceZ)
    {
        if (pointZ != pointZ || surfaceZ != surfaceZ)
            return false;
        if (surfaceZ <= -100000.0f)
            return false;
        return pointZ - surfaceZ > kStoredLegMaxAirYd;
    }

    // Whether a dispatched walk point hangs in the air. Flying bots and
    // transport passengers are exempt; a point confirmed by a walkable navmesh
    // polygon at its own height (a WMO deck or bridge whose static surface
    // lookup missed) is a real floor, not empty sky.
    inline bool DispatchPointHangsInTheAir(bool botFlying, bool onTransport,
        float pointZ, float surfaceZ, bool hasNavmeshFloor)
    {
        if (botFlying || onTransport || hasNavmeshFloor)
            return false;
        return StoredLegHangsInTheAir(pointZ, surfaceZ);
    }

    // Where a multi-point dispatch cuts its path: the first point past the
    // head that hangs in the air, or `pointCount` when every point is
    // walkable. Points are asked in path order, so a lower floating point
    // ahead of a higher one is cut too: the walked prefix never keeps an
    // airborne point a highest-point check would miss. The head is where the
    // bot stands, so it is never asked.
    template <typename Airborne>
    std::size_t FirstAirborneIndex(std::size_t pointCount, Airborne&& airborne)
    {
        for (std::size_t i = 1; i < pointCount; ++i)
            if (airborne(i))
                return i;
        return pointCount;
    }

    // A segment no walker can take: a sheer climb or drop (more than 5 yd up or down, at least
    // twice as steep as it is long). Stored legs recorded along a lift shaft carry them: walked as
    // a spline, the bot slid straight down the Undercity lift hub from the Ruins (z 61 -> -25)
    // instead of riding a car. Stairs and walkable ramps stay under the ratio.
    //
    // A live navmesh path (PathGenerator) only connects across walkable polygons, so short steep
    // stair chords (such as spiral staircases, e.g. z 87.5 -> 94.0 over a tight turn) pass up to
    // kNavmeshStairMaxDzYd while sheer floor drops (76.2 -> 0.0) and stored lift shafts still stop.
    inline constexpr float kShaftSegmentMinDropYd = 5.0f;
    inline constexpr float kNavmeshStairMaxDzYd = 10.0f;
    inline constexpr float kShaftSegmentSteepness = 2.0f;
    inline bool SegmentIsShaft(float ax, float ay, float az, float bx, float by, float bz, bool navmeshPath)
    {
        float const dz = std::fabs(bz - az);
        float const horizontal = std::hypot(bx - ax, by - ay);
        float const minDrop = navmeshPath ? kNavmeshStairMaxDzYd : kShaftSegmentMinDropYd;
        return dz > minDrop && dz > kShaftSegmentSteepness * horizontal;
    }
    inline bool SegmentIsShaft(float ax, float ay, float az, float bx, float by, float bz)
    {
        return SegmentIsShaft(ax, ay, az, bx, by, bz, false);
    }

    // Where a multi-point dispatch cuts its path at a shaft: the end point of the first sheer
    // segment (so the walked prefix stops at its top or bottom), or `pointCount` when none.
    // `at(i, x, y, z)` reads point i; points with index < `navmeshPointCount` came from a live
    // navmesh query and allow short stair segments up to kNavmeshStairMaxDzYd.
    template <typename At>
    std::size_t FirstShaftIndex(std::size_t pointCount, At&& at, std::size_t navmeshPointCount = 0)
    {
        float px = 0.0f, py = 0.0f, pz = 0.0f;
        for (std::size_t i = 0; i < pointCount; ++i)
        {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            at(i, x, y, z);
            if (i && SegmentIsShaft(px, py, pz, x, y, z, i < navmeshPointCount))
                return i;
            px = x;
            py = y;
            pz = z;
        }
        return pointCount;
    }

    // Per-bot memory of the last move refused at a shaft: repeating the exact
    // same refused move from the same origin cell backs off for kShaftRefusalMs
    // instead of clearing motion and re-pathing every tick.
    inline constexpr std::uint32_t kShaftRefusalMs = 5000;
    inline constexpr float kShaftRefusalGridYd = 2.0f;

    struct ShaftRefusal
    {
        bool set = false;
        std::uint32_t mapId = 0;
        std::int32_t cellX = 0, cellY = 0, cellZ = 0;
        std::int32_t originX = 0, originY = 0, originZ = 0;
        std::uint32_t sinceMs = 0;
    };

    inline std::int32_t ShaftRefusalCell(float v)
    {
        if (v != v)
            return 0;
        return static_cast<std::int32_t>(std::floor(v / kShaftRefusalGridYd));
    }

    inline ShaftRefusal ShaftRefusalFor(std::uint32_t mapId, float x, float y, float z,
        float fromX, float fromY, float fromZ, std::uint32_t nowMs)
    {
        ShaftRefusal r;
        r.set = true;
        r.mapId = mapId;
        r.cellX = ShaftRefusalCell(x);
        r.cellY = ShaftRefusalCell(y);
        r.cellZ = ShaftRefusalCell(z);
        r.originX = ShaftRefusalCell(fromX);
        r.originY = ShaftRefusalCell(fromY);
        r.originZ = ShaftRefusalCell(fromZ);
        r.sinceMs = nowMs;
        return r;
    }

    inline bool ShaftRefusalActive(ShaftRefusal const& r, std::uint32_t mapId, float x, float y, float z,
        float fromX, float fromY, float fromZ, std::uint32_t nowMs)
    {
        if (!r.set || static_cast<std::uint32_t>(nowMs - r.sinceMs) >= kShaftRefusalMs)
            return false;
        return r.mapId == mapId &&
            r.cellX == ShaftRefusalCell(x) && r.cellY == ShaftRefusalCell(y) && r.cellZ == ShaftRefusalCell(z) &&
            r.originX == ShaftRefusalCell(fromX) && r.originY == ShaftRefusalCell(fromY) && r.originZ == ShaftRefusalCell(fromZ);
    }

    // What the leg replay decided (RouteReplayDecide).
    enum class RouteReplayVerdict : std::uint8_t
    {
        WalkMeshPath = 0, // a goal ahead is reachable: walk the mesh's path
        WalkStored = 1,   // no goal ahead is reachable: keep today's behaviour
    };

    // A mesh goal answer the dispatch measured (RouteReplayDecide).
    struct RouteReplayProbe
    {
        bool reachable = false; // the mesh path reaches the goal
        float meshLengthYd = 0.0f; // the mesh path's own length
        float storedLengthYd = 0.0f; // bot to the goal along the stored points
        bool lastPoint = false; // the answer concerns the leg's first goal
    };

    // A goal ahead is kept when the mesh reaches it and the answer is not an
    // absurd detour around the stored stretch (a jump down, a gap): the
    // player-like walk holds the stored line, not the mesh around it.
    inline bool RouteReplayAcceptsProbe(RouteReplayProbe const& probe)
    {
        if (!probe.reachable || probe.meshLengthYd <= 0.0f || probe.storedLengthYd <= 0.0f)
            return false;
        return probe.meshLengthYd <= kRouteReplayDetourRatio * probe.storedLengthYd;
    }

    // Which points to ask the mesh about, longest stretch first: the leg's
    // last point, then the index halved toward the head, kRouteReplayHalvings
    // times. Skips the head point (the bot stands on it). Returns leg indices
    // into the dispatched points (past the bot).
    inline std::vector<std::size_t> RouteReplayGoals(std::size_t pointCount)
    {
        std::vector<std::size_t> goals;
        if (pointCount < 2)
            return goals;
        std::size_t goal = pointCount - 1;
        for (std::uint32_t tried = 0; tried <= kRouteReplayHalvings; ++tried)
        {
            if (goal < 1)
                break;
            goals.push_back(goal);
            goal /= 2;
        }
        return goals;
    }

    // Whether the leg may be replayed at all: a route the hazards rewrote
    // keeps its own bent shape, and a mesh answer over a water or missing
    // leg must never replace the stored points (legs through water, over
    // missing mesh, special legs).
    inline bool RouteReplayApplies(bool hazardRewrotePath, bool botInWater)
    {
        return !hazardRewrotePath && !botInWater;
    }
}
