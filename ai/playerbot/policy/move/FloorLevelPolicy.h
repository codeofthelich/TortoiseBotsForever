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
    // Raycasts start just above the reference elevation so gentle ramps and
    // stair steps match without catching doorways, lintels or upper walkways.
    constexpr float kFloorSearchHeadroomYd = 2.0f;

    // Normal walkable step-up / head clearance above refZ. Hits <= refZ + kFloorStepUpMaxYd
    // are stepped onto directly; only hits above this threshold are treated as potential
    // overhead ceilings/walkways when a caller supplies larger headroom.
    constexpr float kFloorStepUpMaxYd = 2.0f;

    // Maximum vertical separation between a reference elevation (the bot's or
    // target's feet) and a nearby candidate point's floor. Matches the 5 yd
    // shaft threshold and navmesh nearest-polygon height window.
    constexpr float kFloorMaxStepYd = 5.0f;

    // Maximum vertical-to-horizontal slope ratio (1:1 = 45 deg) allowed when
    // validating long-radius flee and revive-escape landings on hillsides/ramps.
    constexpr float kFloorMaxSlopeRatio = 1.0f;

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

    // Vertical allowance that scales with horizontal travel distance along a
    // walkable slope so 16-60 yd flee/revive candidates can land on hillsides.
    inline float FloorMaxStepForDistance(float horizontalDistYd,
        float maxSlope = kFloorMaxSlopeRatio, float baseStepYd = kFloorMaxStepYd)
    {
        float const sloped = (horizontalDistYd > 0.0f ? horizontalDistYd : 0.0f) * maxSlope;
        return sloped > baseStepYd ? sloped : baseStepYd;
    }

    inline float FloorSearchStartZ(float refZ, float headroomYd = kFloorSearchHeadroomYd)
    {
        return refZ + headroomYd;
    }

    inline float FloorSearchMaxDist(float headroomYd = kFloorSearchHeadroomYd, float maxStepYd = kFloorMaxStepYd)
    {
        return headroomYd + maxStepYd;
    }

    // Queries the floor at (x, y) on refZ's own level via `heightAt(x, y, startZ, maxDist)`.
    // Hits within a normal walkable step (<= refZ + kFloorStepUpMaxYd) are accepted directly
    // so raised stairs above a lower floor are not pulled down. Only hits clearly above
    // head height (> refZ + kFloorStepUpMaxYd, possible when headroomYd exceeds it) trigger
    // a secondary probe from refZ + kFloorStepUpMaxYd, preferring any valid floor beneath.
    template <typename HeightAt>
    inline bool ResolveFloorHeightAtLevel(float refZ, float x, float y, float& outZ, HeightAt&& heightAt,
        float headroomYd = kFloorSearchHeadroomYd, float maxStepYd = kFloorMaxStepYd)
    {
        if (!FloorHeightValid(refZ))
            return false;
        float const h1 = heightAt(x, y, FloorSearchStartZ(refZ, headroomYd), FloorSearchMaxDist(headroomYd, maxStepYd));
        if (!FloorHeightValid(h1) || h1 <= refZ + kFloorStepUpMaxYd)
        {
            if (!FloorHeightOnSameLevel(refZ, h1, maxStepYd))
                return false;
            outZ = h1;
            return true;
        }
        float const h2 = heightAt(x, y, refZ + kFloorStepUpMaxYd, kFloorStepUpMaxYd + maxStepYd);
        if (FloorHeightOnSameLevel(refZ, h2, maxStepYd))
        {
            outZ = h2;
            return true;
        }
        if (FloorHeightOnSameLevel(refZ, h1, maxStepYd))
        {
            outZ = h1;
            return true;
        }
        return false;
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
