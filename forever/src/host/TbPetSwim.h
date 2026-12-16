#pragma once
#include "PathGenerator.h"

class WorldObject;

namespace ai
{
    // PathGenerator WaterRouteAdjust hook: a pet of a bot following across water polygons swims at its own float depth
    // instead of riding the navmesh's water surface and diving back at every repath.
    void AdjustPetWaterRoute(WorldObject const* source, Movement::PointsArray& path);

    // PathGenerator LiquidRouteCheck hook: the same pet water-depth lowering for routes the WaterRouteAdjust hook never
    // sees (a route on a single water polygon, or a straight shortcut over water). Always false: no source is routed
    // around liquid, so the pathfinding result is unchanged.
    bool PetWaterLiquidRouteCheck(WorldObject const* source, Movement::PointsArray const& path, bool waterPolys);
}
