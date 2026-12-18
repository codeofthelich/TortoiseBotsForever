#pragma once
#include "PathGenerator.h"

class WorldObject;

namespace ai
{
    // PathGenerator WaterRouteAdjust hook: a pet of a bot following across water polygons swims at its own float depth
    // instead of riding the navmesh's water surface and diving back at every repath.
    void AdjustPetWaterRoute(WorldObject const* source, Movement::PointsArray& path);

}
