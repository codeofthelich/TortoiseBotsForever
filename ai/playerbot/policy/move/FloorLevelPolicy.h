#pragma once

// Pure policy: same-level floor height resolution and vertical step checks
// for movement destinations.
//
// In multi-level dungeons and buildings (such as Shadowfang Keep's upper
// walkways above terrain and water), a downward raycast that misses an upper
// floor or retries with a 10,000 yd range returns the terrain or water bed
// far below. Callers that pick a nearby point on the bot's or target's own
// level must search down only from just above the reference height, without
// an unbounded retry, and reject any floor that differs by more than a step.
//
// Tested in tools/test_floor_level_policy.cpp. No core includes.

#include <cmath>

namespace ai
{
    // Raycasts start this far above the reference elevation so uphill stair
    // steps behind or beside the mover are still hit without snapping to an
    // overhang or roof high overhead.
    constexpr float kFloorSearchHeadroomYd = 4.0f;

    // Maximum vertical separation between a reference elevation (the bot's or
    // target's feet) and a nearby candidate point's floor. Matches the 5 yd
    // shaft threshold and navmesh nearest-polygon height window.
    constexpr float kFloorMaxStepYd = 5.0f;

    // Total downward raycast length from refZ + kFloorSearchHeadroomYd,
    // covering [refZ - kFloorMaxStepYd, refZ + kFloorSearchHeadroomYd].
    constexpr float kFloorSearchDistYd = kFloorSearchHeadroomYd + kFloorMaxStepYd;

    // Maximum downward adjustment allowed from UpdateGroundPositionZ or
    // UpdateAllowedPositionZ before treating the clamp as a missed WMO floor
    // that fell through to subterranean terrain.
    constexpr float kFloorClampDropMaxYd = 4.0f;

    // Sentinel threshold for missing map heights (INVALID_HEIGHT is -200000,
    // VMAP_INVALID_HEIGHT_VALUE is -100000).
    constexpr float kFloorInvalidHeight = -100000.0f;

    inline bool FloorHeightValid(float z)
    {
        return z == z && z > kFloorInvalidHeight;
    }

    inline bool FloorHeightOnSameLevel(float refZ, float candidateZ, float maxStepYd = kFloorMaxStepYd)
    {
        if (!FloorHeightValid(refZ) || !FloorHeightValid(candidateZ))
            return false;
        return std::fabs(candidateZ - refZ) <= maxStepYd;
    }

    inline float FloorSearchStartZ(float refZ, float headroomYd = kFloorSearchHeadroomYd)
    {
        return refZ + headroomYd;
    }

    inline float FloorSearchMaxDist(float headroomYd = kFloorSearchHeadroomYd, float maxStepYd = kFloorMaxStepYd)
    {
        return headroomYd + maxStepYd;
    }

    // Queries the floor at (x, y) on refZ's own level via `heightAt(x, y,
    // startZ, maxDist)`. Sets `outZ` and returns true only when a valid floor
    // lies within `maxStepYd` of `refZ`.
    template <typename HeightAt>
    inline bool ResolveFloorHeightAtLevel(float refZ, float x, float y, float& outZ, HeightAt&& heightAt,
        float headroomYd = kFloorSearchHeadroomYd, float maxStepYd = kFloorMaxStepYd)
    {
        if (!FloorHeightValid(refZ))
            return false;
        float const h = heightAt(x, y, FloorSearchStartZ(refZ, headroomYd), FloorSearchMaxDist(headroomYd, maxStepYd));
        if (!FloorHeightOnSameLevel(refZ, h, maxStepYd))
            return false;
        outZ = h;
        return true;
    }

    // Checks whether a core ground clamp kept the point within a walkable step
    // of `refZ` rather than falling through to terrain below.
    inline bool FloorClampWithinStep(float refZ, float clampedZ,
        float maxDropYd = kFloorClampDropMaxYd, float maxRiseYd = kFloorMaxStepYd)
    {
        if (!FloorHeightValid(refZ) || !FloorHeightValid(clampedZ))
            return false;
        return clampedZ >= refZ - maxDropYd && clampedZ <= refZ + maxRiseYd;
    }
}
