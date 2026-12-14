// #1248: the host's own navmesh question for the floor-fall teleport: does the member stand on the walkable mesh at all? The
// core's PathGenerator cannot say (its INCOMPLETE and NOPATH results do not tell a ruled-out route from a limit or a missing
// tile), and a no-route answer over a mesh with unloaded tiles proved nothing, so no route is searched for here: only a member
// standing off the mesh is a proof (facts::NavProbe). The decision on top of it is pure:
// facts::ClassifyMemberWay (TbRunFactsPure.h, table-tested by tools/test_dungeon_run_policy.cpp) and
// DungeonRun::FellTeleportAuthorized.
#pragma once

#include "host/run/TbRunFactsPure.h"

#include <cstdint>

namespace TortoiseBots
{
namespace run
{
namespace navprobe
{
// The answer for the map instance's mesh, member at (ax,ay,az) and lead bot at (bx,by,bz), both in world coordinates:
//  * NotRun: no mesh for the map, or the query could not be set up;
//  * TileMissing: a navmesh tile under the member's picking box or the lead bot is not loaded (the mesh says nothing there);
//  * MemberOffMesh: THE proof: every tile of the member's box is loaded and no polygon lies within it (3 yd across, 5 yd up
//    and down, the core's own first picking box), while the lead bot stands on a polygon and both polygon sets are complete;
//  * MemberOnMesh: the member stands on a polygon: nothing is proven either way (no route is searched for);
//  * LeadOffMesh: the lead bot stands on no polygon;
//  * Failed: a Detour call failed, took invalid input, or a polygon set is incomplete (query overflow, the candidate cap).
facts::NavProbe ProbeRoute(std::uint32_t mapId, std::uint32_t instanceId, float ax, float ay, float az, float bx, float by,
    float bz);
} // namespace navprobe
} // namespace run
} // namespace TortoiseBots
